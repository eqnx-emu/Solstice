/**
 * @file src/pc_outbox.cpp
 * @brief Definitions for the files this PC sends to its paired Equinox clients.
 */
// standard includes
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <format>
#include <fstream>
#include <functional>
#include <random>

// lib includes
#include <nlohmann/json.hpp>

// local includes
#include "config.h"
#include "pc_outbox.h"
#include "pc_saves.h"

#ifdef _WIN32
  // platform includes
  #include "platform/windows/misc.h"
#endif

using namespace std::literals;
namespace fs = std::filesystem;

namespace pc_outbox {
  namespace {
    using json = nlohmann::json;

    // Extensions that more than one console reads: the user always picks the console.
    constexpr std::array ambiguous_extensions {".bin"sv, ".iso"sv, ".chd"sv, ".zip"sv, ".7z"sv, ".cue"sv, ".img"sv};

    std::string lower(std::string_view text) {
      std::string out(text);
      std::ranges::transform(out, out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
      return out;
    }

    // ".sfc" of "Game.SFC"; empty without a dot.
    std::string extension_of(std::string_view name) {
      const auto dot = name.rfind('.');
      return dot == std::string_view::npos ? std::string {} : lower(name.substr(dot));
    }

    std::string path_utf8(const fs::path &path) {
      const auto text = path.u8string();
      return std::string(text.begin(), text.end());
    }

    fs::path utf8_path(std::string_view text) {
      return fs::path(std::u8string(text.begin(), text.end()));
    }

    std::int64_t file_stamp(const fs::path &file, std::error_code &ec) {
      const auto time = fs::last_write_time(file, ec);
      return ec ? 0 : static_cast<std::int64_t>(time.time_since_epoch().count());
    }

    /**
     * Runs `work` with the rights of the user signed in to this PC, when the service runs as SYSTEM; as this
     * process otherwise. False when nobody is signed in, or the impersonation failed: `work` did not run then.
     */
    bool as_user(const std::function<void()> &work) {
#ifdef _WIN32
      if (platf::is_running_as_system()) {
        HANDLE token = platf::retrieve_users_token(false);
        if (!token) {
          return false;
        }
        const auto ec = platf::impersonate_current_user(token, work);
        CloseHandle(token);
        return !ec;
      }
#endif
      work();
      return true;
    }

    std::string new_id() {
      std::random_device device;
      std::mt19937_64 engine(((std::uint64_t) device() << 32) ^ device());
      return std::format("{:016x}", engine());
    }

    json to_json(const item_t &item) {
      return {
        {"id", item.id},
        {"client", item.client},
        {"file", item.file},
        {"name", item.name},
        {"size", item.size},
        {"stamp", item.stamp},
        {"kind", item.kind},
        {"console", item.console},
        {"sha256", item.sha256},
        {"state", item.state},
        {"message", item.message},
        {"added", item.added},
      };
    }

    item_t from_json(const json &value) {
      item_t item;
      item.id = value.value("id", "");
      item.client = value.value("client", "");
      item.file = value.value("file", "");
      item.name = value.value("name", "");
      item.size = value.value("size", std::uint64_t {0});
      item.stamp = value.value("stamp", std::int64_t {0});
      item.kind = value.value("kind", "");
      item.console = value.value("console", "");
      item.sha256 = value.value("sha256", "");
      item.state = value.value("state", "queued");
      item.message = value.value("message", "");
      item.added = value.value("added", std::int64_t {0});
      return item;
    }
  }  // namespace

  bool local_path(const fs::path &file) {
    const auto text = path_utf8(file);
    const auto slash = [](char c) {
      return c == '\\' || c == '/';
    };
    if (text.size() >= 2 && slash(text[0]) && slash(text[1])) {
      return false;
    }
    return file.is_absolute();
  }

  bool is_package(std::string_view name) {
    const auto ext = extension_of(name);
    return ext == ".nsp" || ext == ".nsz";
  }

  std::string guess_console(const std::vector<console_t> &consoles, std::string_view name) {
    const auto ext = extension_of(name);
    if (ext.empty() || std::ranges::find(ambiguous_extensions, ext) != ambiguous_extensions.end()) {
      return {};
    }
    std::string found;
    for (const auto &console : consoles) {
      if (std::ranges::find(console.extensions, ext) == console.extensions.end()) {
        continue;
      }
      if (!found.empty()) {
        return {};
      }
      found = console.slug;
    }
    return found;
  }

  std::vector<console_t> parse_consoles(std::string_view body) {
    std::vector<console_t> out;
    while (!body.empty()) {
      const auto end = body.find('\n');
      auto line = body.substr(0, end);
      body = end == std::string_view::npos ? std::string_view {} : body.substr(end + 1);
      if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
      }
      const auto tab1 = line.find('\t');
      const auto tab2 = tab1 == std::string_view::npos ? tab1 : line.find('\t', tab1 + 1);
      if (tab2 == std::string_view::npos) {
        continue;
      }
      console_t console;
      console.slug = std::string(line.substr(0, tab1));
      console.name = std::string(line.substr(tab1 + 1, tab2 - tab1 - 1));
      if (!pc_saves::valid_console(console.slug) || console.name.empty() || console.name.size() > 64) {
        continue;
      }
      auto exts = line.substr(tab2 + 1);
      while (!exts.empty()) {
        const auto comma = exts.find(',');
        const auto ext = lower(exts.substr(0, comma));
        exts = comma == std::string_view::npos ? std::string_view {} : exts.substr(comma + 1);
        if (ext.size() >= 2 && ext.size() <= 8 && ext[0] == '.' && std::ranges::all_of(ext.substr(1), [](unsigned char c) {
              return std::isalnum(c) != 0;
            })) {
          console.extensions.push_back(ext);
        }
      }
      out.push_back(std::move(console));
    }
    return out;
  }

  queue_t::queue_t(fs::path file):
      file_(std::move(file)) {
  }

  void queue_t::load() {
    if (loaded_) {
      return;
    }
    loaded_ = true;
    std::ifstream in(file_, std::ios::binary);
    if (!in) {
      return;
    }
    const auto value = json::parse(in, nullptr, false);
    if (!value.is_object()) {
      return;
    }
    if (const auto items = value.find("items"); items != value.end() && items->is_array()) {
      for (const auto &item : *items) {
        if (item.is_object()) {
          items_.push_back(from_json(item));
        }
      }
    }
    if (const auto clients = value.find("consoles"); clients != value.end() && clients->is_object()) {
      for (const auto &[client, list] : clients->items()) {
        std::vector<console_t> consoles;
        for (const auto &entry : list) {
          if (!entry.is_object()) {
            continue;
          }
          console_t console;
          console.slug = entry.value("slug", "");
          console.name = entry.value("name", "");
          console.extensions = entry.value("extensions", std::vector<std::string> {});
          consoles.push_back(std::move(console));
        }
        consoles_.emplace_back(client, std::move(consoles));
      }
    }
  }

  bool queue_t::save_locked() {
    json items = json::array();
    for (const auto &item : items_) {
      items.push_back(to_json(item));
    }
    json clients = json::object();
    for (const auto &[client, consoles] : consoles_) {
      json list = json::array();
      for (const auto &console : consoles) {
        list.push_back({{"slug", console.slug}, {"name", console.name}, {"extensions", console.extensions}});
      }
      clients[client] = std::move(list);
    }
    std::error_code ec;
    fs::create_directories(file_.parent_path(), ec);
    const auto temp = fs::path(file_).concat(".tmp");
    {
      std::ofstream out(temp, std::ios::binary | std::ios::trunc);
      if (!out) {
        return false;
      }
      out << json {{"items", items}, {"consoles", clients}}.dump(1);
      if (!out.flush()) {
        return false;
      }
    }
    fs::rename(temp, file_, ec);
    return !ec;
  }

  status_e queue_t::add(const std::string &client, const fs::path &file, const std::string &console, item_t &out) {
    if (client.empty() || !local_path(file) || (!console.empty() && !pc_saves::valid_console(console))) {
      return status_e::bad_request;
    }
    item_t item;
    item.client = client;
    item.file = path_utf8(file);
    item.name = path_utf8(file.filename());
    auto status = status_e::ok;
    const bool ran = as_user([&] {
      std::error_code ec;
      if (!fs::is_regular_file(file, ec)) {
        status = ec && ec != std::errc::no_such_file_or_directory ? status_e::denied : status_e::not_found;
        return;
      }
      item.size = fs::file_size(file, ec);
      item.stamp = ec ? 0 : file_stamp(file, ec);
      if (ec) {
        status = status_e::io_error;
        return;
      }
      if (!std::ifstream(file, std::ios::binary)) {
        status = status_e::denied;
      }
    });
    if (!ran) {
      return status_e::denied;
    }
    if (status != status_e::ok) {
      return status;
    }
    if (is_package(item.name)) {
      item.kind = "package";
      item.console = "switch";
    } else {
      item.kind = "rom";
      item.console = console.empty() ? guess_console(consoles(client), item.name) : console;
      if (item.console.empty()) {
        return status_e::ambiguous;
      }
      // Hashed outside the lock: a large ROM takes seconds.
      as_user([&] {
        item.sha256 = pc_saves::file_sha256(file);
      });
      if (item.sha256.empty()) {
        return status_e::io_error;
      }
    }
    item.added = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    item.id = new_id();

    std::lock_guard lock {mutex_};
    load();
    items_.push_back(item);
    if (!save_locked()) {
      items_.pop_back();
      return status_e::io_error;
    }
    out = std::move(item);
    return status_e::ok;
  }

  std::vector<item_t> queue_t::pending(const std::string &client) {
    std::lock_guard lock {mutex_};
    load();
    std::vector<item_t> out;
    for (const auto &item : items_) {
      if (item.client == client && item.state == "queued") {
        out.push_back(item);
      }
    }
    return out;
  }

  std::vector<item_t> queue_t::all() {
    std::lock_guard lock {mutex_};
    load();
    return items_;
  }

  status_e queue_t::read(const std::string &client, const std::string &id, std::uint64_t offset, std::size_t max, std::string &out, std::uint64_t &total) {
    item_t item;
    {
      std::lock_guard lock {mutex_};
      load();
      const auto it = std::ranges::find_if(items_, [&](const item_t &i) {
        return i.id == id && i.client == client;
      });
      if (it == items_.end() || it->state != "queued") {
        return status_e::not_found;
      }
      item = *it;
    }
    const auto file = utf8_path(item.file);
    if (!local_path(file)) {
      return status_e::changed;
    }
    auto status = status_e::ok;
    const bool ran = as_user([&] {
      std::error_code ec;
      if (!fs::is_regular_file(file, ec)) {
        status = status_e::changed;
        return;
      }
      const auto size = fs::file_size(file, ec);
      const auto stamp = ec ? 0 : file_stamp(file, ec);
      if (ec || size != item.size || stamp != item.stamp) {
        status = status_e::changed;
        return;
      }
      total = size;
      if (offset > size) {
        status = status_e::bad_request;
        return;
      }
      const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(std::min(max, max_chunk), size - offset));
      std::ifstream in(file, std::ios::binary);
      if (!in) {
        // The user can no longer read it.
        status = status_e::changed;
        return;
      }
      if (!in.seekg(static_cast<std::streamoff>(offset))) {
        status = status_e::io_error;
        return;
      }
      out.resize(count);
      if (count > 0 && !in.read(out.data(), static_cast<std::streamsize>(count))) {
        out.clear();
        status = status_e::io_error;
      }
    });
    // Nobody signed in: the client tries again later.
    return ran ? status : status_e::io_error;
  }

  status_e queue_t::finish(const std::string &client, const std::string &id, bool ok, const std::string &message) {
    std::lock_guard lock {mutex_};
    load();
    const auto it = std::ranges::find_if(items_, [&](const item_t &i) {
      return i.id == id && i.client == client;
    });
    if (it == items_.end()) {
      return status_e::not_found;
    }
    it->state = ok ? "done" : "failed";
    it->message = ok ? std::string {} : message.substr(0, 200);
    // Keeps the newest finished items of the client, for the web UI.
    std::size_t finished = 0;
    for (auto i = items_.size(); i-- > 0;) {
      if (items_[i].client == client && items_[i].state != "queued" && ++finished > max_finished) {
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));
      }
    }
    return save_locked() ? status_e::ok : status_e::io_error;
  }

  status_e queue_t::remove(const std::string &id) {
    std::lock_guard lock {mutex_};
    load();
    const auto it = std::ranges::find_if(items_, [&](const item_t &i) {
      return i.id == id;
    });
    if (it == items_.end()) {
      return status_e::not_found;
    }
    items_.erase(it);
    return save_locked() ? status_e::ok : status_e::io_error;
  }

  void queue_t::set_consoles(const std::string &client, std::vector<console_t> consoles) {
    std::lock_guard lock {mutex_};
    load();
    const auto it = std::ranges::find_if(consoles_, [&](const auto &entry) {
      return entry.first == client;
    });
    if (it != consoles_.end()) {
      it->second = std::move(consoles);
    } else {
      consoles_.emplace_back(client, std::move(consoles));
    }
    save_locked();
  }

  std::vector<console_t> queue_t::consoles(const std::string &client) {
    std::lock_guard lock {mutex_};
    load();
    const auto it = std::ranges::find_if(consoles_, [&](const auto &entry) {
      return entry.first == client;
    });
    return it == consoles_.end() ? std::vector<console_t> {} : it->second;
  }

  bool queue_t::rekey(const std::string &from, const std::string &to) {
    if (from.empty() || to.empty() || from == to) {
      return true;
    }
    std::lock_guard lock {mutex_};
    load();
    const auto kept_under = [&](const std::string &client) {
      return std::ranges::find_if(consoles_, [&](const auto &entry) {
        return entry.first == client;
      });
    };
    const bool has_items = std::ranges::any_of(items_, [&](const item_t &item) {
      return item.client == from;
    });
    if (!has_items && kept_under(from) == consoles_.end()) {
      return true;
    }
    const auto items = items_;
    const auto consoles = consoles_;
    for (auto &item : items_) {
      if (item.client == from) {
        item.client = to;
      }
    }
    if (const auto old = kept_under(from); old != consoles_.end()) {
      // The consoles the client gave under its new key are newer.
      if (kept_under(to) == consoles_.end()) {
        old->first = to;
      } else {
        consoles_.erase(old);
      }
    }
    if (!save_locked()) {
      items_ = items;
      consoles_ = consoles;
      return false;
    }
    return true;
  }

  queue_t &queue() {
    static queue_t instance(fs::path(config::sunshine.config_file).parent_path() / "outbox.json");
    return instance;
  }
}  // namespace pc_outbox
