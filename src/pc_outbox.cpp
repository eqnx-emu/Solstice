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
#include <memory>
#include <random>
#include <thread>

// lib includes
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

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

    // Empty when the path is not valid Unicode.
    std::string path_utf8(const fs::path &path) {
      try {
        const auto text = path.u8string();
        std::string out(text.begin(), text.end());
        return pc_saves::valid_utf8(out) ? out : std::string {};
      } catch (const std::exception &) {
        return {};
      }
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
    std::atomic<bool> signed_out_for_tests {false};

    bool as_user(const std::function<void()> &work) {
      if (signed_out_for_tests) {
        return false;
      }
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

    // `text` as valid UTF-8, invalid bytes replaced, cut to at most `max` bytes without splitting a character.
    std::string short_text(std::string_view text, std::size_t max) {
      auto out = pc_saves::valid_utf8(text) ? std::string(text) : json::parse(json(std::string(text)).dump(-1, ' ', false, json::error_handler_t::replace)).get<std::string>();
      if (out.size() > max) {
        auto end = max;
        while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0) == 0x80) {
          --end;
        }
        out.resize(end);
      }
      return out;
    }

    // SHA-256 of a file in lowercase hex; empty when it can't be read or `stop` turned true.
    std::string hash_file(const fs::path &file, const std::atomic<bool> &stop) {
      std::ifstream in(file, std::ios::binary);
      if (!in) {
        return {};
      }
      std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
      if (!ctx || !EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr)) {
        return {};
      }
      std::vector<char> buffer(1024 * 1024);
      while (in) {
        if (stop) {
          return {};
        }
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        if (const auto got = in.gcount(); got > 0 && !EVP_DigestUpdate(ctx.get(), buffer.data(), static_cast<std::size_t>(got))) {
          return {};
        }
      }
      std::array<unsigned char, EVP_MAX_MD_SIZE> digest {};
      unsigned int size = 0;
      if (!in.eof() || !EVP_DigestFinal_ex(ctx.get(), digest.data(), &size)) {
        return {};
      }
      std::string out;
      for (unsigned int i = 0; i < size; ++i) {
        out += std::format("{:02x}", digest[i]);
      }
      return out;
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

  int http_status(status_e status) {
    switch (status) {
      case status_e::ok:
        return 200;
      case status_e::bad_request:
      case status_e::ambiguous:
        return 400;
      case status_e::not_found:
        return 404;
      case status_e::changed:
      case status_e::denied:
        return 412;
      case status_e::busy:
        return 503;
      case status_e::io_error:
        break;
    }
    return 500;
  }

  void pretend_signed_out(bool signed_out) {
    signed_out_for_tests = signed_out;
  }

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
      if (!pc_saves::valid_console(console.slug) || console.name.empty() || console.name.size() > 64 || !pc_saves::valid_utf8(console.name)) {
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

  queue_t::~queue_t() {
    stopping_ = true;
    wait_prepared();
  }

  void queue_t::wait_prepared() {
    std::unique_lock lock {mutex_};
    prepared_.wait(lock, [this] {
      return preparing_ == 0;
    });
  }

  void queue_t::prepare(std::string id, fs::path file) {
    std::string sha;
    as_user([&] {
      sha = hash_file(file, stopping_);
    });
    {
      std::lock_guard lock {mutex_};
      const auto it = std::ranges::find_if(items_, [&](const item_t &i) {
        return i.id == id;
      });
      // Gone when the user took it out meanwhile; left `preparing` when this queue stops, see load.
      if (it != items_.end() && it->state == "preparing" && !stopping_) {
        auto items = items_;
        auto &item = items[static_cast<std::size_t>(it - items_.begin())];
        if (sha.empty()) {
          item.state = "failed";
          item.message = "Cannot read the file";
        } else {
          item.state = "queued";
          item.sha256 = std::move(sha);
        }
        // Kept even when the disk refuses the write: the hash is right, and the next write saves it.
        save_locked(items, consoles_);
        items_ = std::move(items);
      }
      --preparing_;
    }
    prepared_.notify_all();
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
          // Its hash stopped with the previous run.
          if (items_.back().state == "preparing") {
            items_.back().state = "failed";
            items_.back().message = "Interrupted: queue the file again";
          }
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

  bool queue_t::save_locked(const std::vector<item_t> &items_to_save, const consoles_list_t &consoles_to_save) {
    json items = json::array();
    for (const auto &item : items_to_save) {
      items.push_back(to_json(item));
    }
    json clients = json::object();
    for (const auto &[client, consoles] : consoles_to_save) {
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
      // Texts are checked when they come in; a byte that slipped through never makes the dump throw.
      out << json {{"items", items}, {"consoles", clients}}.dump(1, ' ', false, json::error_handler_t::replace);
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
    if (item.file.empty() || item.name.empty() || item.name.size() > max_name) {
      return status_e::bad_request;
    }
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
      // Hashed on its own thread: a large ROM takes a while, and the web UI waits for this answer.
      item.state = "preparing";
    }
    item.added = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    item.id = new_id();

    std::lock_guard lock {mutex_};
    load();
    if (stopping_) {
      return status_e::io_error;
    }
    items_.push_back(item);
    if (!save_locked(items_, consoles_)) {
      items_.pop_back();
      return status_e::io_error;
    }
    if (item.state == "preparing") {
      ++preparing_;
      std::thread([this, id = item.id, file] {
        prepare(id, file);
      }).detach();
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
    // Nobody signed in (the PC restarted, say): not the file's fault, the client tries again later.
    return ran ? status : status_e::busy;
  }

  status_e queue_t::finish(const std::string &client, const std::string &id, bool ok, const std::string &message) {
    std::lock_guard lock {mutex_};
    load();
    auto items = items_;
    const auto it = std::ranges::find_if(items, [&](const item_t &i) {
      return i.id == id && i.client == client;
    });
    if (it == items.end()) {
      return status_e::not_found;
    }
    it->state = ok ? "done" : "failed";
    it->message = ok ? std::string {} : short_text(message, max_message);
    // Keeps the newest finished items of the client, for the web UI.
    std::size_t finished = 0;
    for (auto i = items.size(); i-- > 0;) {
      if (items[i].client == client && items[i].state != "queued" && ++finished > max_finished) {
        items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
      }
    }
    if (!save_locked(items, consoles_)) {
      return status_e::io_error;
    }
    items_ = std::move(items);
    return status_e::ok;
  }

  status_e queue_t::remove(const std::string &id) {
    std::lock_guard lock {mutex_};
    load();
    auto items = items_;
    const auto it = std::ranges::find_if(items, [&](const item_t &i) {
      return i.id == id;
    });
    if (it == items.end()) {
      return status_e::not_found;
    }
    items.erase(it);
    if (!save_locked(items, consoles_)) {
      return status_e::io_error;
    }
    items_ = std::move(items);
    return status_e::ok;
  }

  bool queue_t::set_consoles(const std::string &client, std::vector<console_t> consoles) {
    std::lock_guard lock {mutex_};
    load();
    auto list = consoles_;
    const auto it = std::ranges::find_if(list, [&](const auto &entry) {
      return entry.first == client;
    });
    if (it != list.end()) {
      it->second = std::move(consoles);
    } else {
      list.emplace_back(client, std::move(consoles));
    }
    if (!save_locked(items_, list)) {
      return false;
    }
    consoles_ = std::move(list);
    return true;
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
    auto items = items_;
    auto list = consoles_;
    const auto kept_under = [&](const std::string &client) {
      return std::ranges::find_if(list, [&](const auto &entry) {
        return entry.first == client;
      });
    };
    bool moved = false;
    for (auto &item : items) {
      if (item.client == from) {
        item.client = to;
        moved = true;
      }
    }
    if (const auto old = kept_under(from); old != list.end()) {
      moved = true;
      // The consoles the client gave under its new key are newer.
      if (kept_under(to) == list.end()) {
        old->first = to;
      } else {
        list.erase(old);
      }
    }
    if (!moved) {
      return true;
    }
    if (!save_locked(items, list)) {
      return false;
    }
    items_ = std::move(items);
    consoles_ = std::move(list);
    return true;
  }

  queue_t &queue() {
    static queue_t instance(fs::path(config::sunshine.config_file).parent_path() / "outbox.json");
    return instance;
  }
}  // namespace pc_outbox
