/**
 * @file src/pc_saves.cpp
 * @brief Definitions for the save backups that Equinox clients keep on this PC.
 */
// standard includes
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <ctime>
#include <format>
#include <fstream>

// lib includes
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>

// local includes
#include "config.h"
#include "pc_saves.h"

using namespace std::literals;
namespace fs = std::filesystem;

namespace pc_saves {
  namespace {
    using json = nlohmann::json;

    constexpr auto devices_file = "devices.json"sv;  // certificate fingerprint (older: uuid) -> folder name
    constexpr auto index_file = ".index.json"sv;  // "kind/console/path" -> size, mtime, sha256, ftime; "kind/console/path\n" -> sha256 of each version
    constexpr auto versions_dir = ".versions"sv;
    constexpr auto incoming_dir = ".incoming"sv;
    constexpr auto stale_incoming = std::chrono::hours(24);  // a file that was never committed

    fs::path utf8_path(std::string_view text) {
      return fs::path(std::u8string(text.begin(), text.end()));
    }

    std::string path_utf8(const fs::path &path) {
      const auto text = path.generic_u8string();
      return std::string(text.begin(), text.end());
    }

    json read_json(const fs::path &file) {
      std::ifstream in(file, std::ios::binary);
      if (!in) {
        return json::object();
      }
      auto value = json::parse(in, nullptr, false);
      return value.is_object() ? value : json::object();
    }

    bool write_json(const fs::path &file, const json &value) {
      std::error_code ec;
      fs::create_directories(file.parent_path(), ec);
      const auto temp = fs::path(file).concat(".tmp");
      {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
          return false;
        }
        // Never throws on text that is not UTF-8: such bytes become U+FFFD.
        out << value.dump(1, ' ', false, json::error_handler_t::replace);
        if (!out.flush()) {
          return false;
        }
      }
      fs::rename(temp, file, ec);
      return !ec;
    }

    std::int64_t file_time(const fs::path &file) {
      std::error_code ec;
      const auto time = fs::last_write_time(file, ec);
      return ec ? 0 : static_cast<std::int64_t>(time.time_since_epoch().count());
    }

    std::string hex(const unsigned char *data, std::size_t size) {
      static constexpr auto digits = "0123456789abcdef"sv;
      std::string out;
      out.reserve(size * 2);
      for (std::size_t i = 0; i < size; ++i) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 0xF];
      }
      return out;
    }

    std::string sha256_hex(std::string_view data, std::size_t bytes = 32) {
      std::array<unsigned char, EVP_MAX_MD_SIZE> digest {};
      unsigned int size = 0;
      EVP_Digest(data.data(), data.size(), digest.data(), &size, EVP_sha256(), nullptr);
      return hex(digest.data(), std::min<std::size_t>(size, bytes));
    }

    // Name of the bytes received for one file, the same for every chunk.
    std::string incoming_name(std::string_view key) {
      return sha256_hex(key, 16) + ".part";
    }

    // A Windows device name, with any extension and in any case: the file would be the device.
    bool reserved_name(std::string_view part) {
      std::string stem(part.substr(0, part.find('.')));
      while (!stem.empty() && stem.back() == ' ') {
        stem.pop_back();
      }
      std::ranges::transform(stem, stem.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
      });
      static constexpr std::array devices {"CON"sv, "PRN"sv, "AUX"sv, "NUL"sv, "CONIN$"sv, "CONOUT$"sv};
      const bool numbered = stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && std::isdigit(static_cast<unsigned char>(stem[3]));
      return numbered || std::ranges::find(devices, stem) != devices.end();
    }

    bool valid_component(std::string_view part, std::size_t max) {
      if (part.empty() || part == "."sv || part == ".."sv || part.size() > max) {
        return false;
      }
      if (part.back() == ' ' || part.back() == '.') {
        return false;  // Windows drops them, so two names would meet in one file.
      }
      for (const unsigned char c : part) {
        if (c < 0x20 || c == 0x7F || "\\:<>\"|?*"sv.find(static_cast<char>(c)) != std::string_view::npos) {
          return false;
        }
      }
      return !reserved_name(part);
    }

    // A folder name the store made: one component, not hidden.
    bool valid_folder(std::string_view folder) {
      return !folder.starts_with('.') && folder.find('/') == std::string_view::npos && valid_path(folder);
    }

    // A version name: one component, longer than a path's by its date and digest.
    bool valid_version(std::string_view version) {
      return version.find('/') == std::string_view::npos && valid_utf8(version) && valid_component(version, 255);
    }

    // Drop the received bytes of files that were never committed.
    void sweep_incoming(const fs::path &dir) {
      const auto oldest = fs::file_time_type::clock::now() - stale_incoming;
      std::error_code ec;
      for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code file_ec;
        if (it->path().extension() == ".part" && it->is_regular_file(file_ec) && it->last_write_time(file_ec) < oldest && !file_ec) {
          fs::remove(it->path(), file_ec);
        }
      }
    }

    // SHA-256 of the current file, from the index when the file did not change since.
    std::string current_sha256(const json &index, const std::string &key, const fs::path &file) {
      std::error_code ec;
      const auto size = fs::file_size(file, ec);
      if (const auto it = index.find(key); !ec && it != index.end() && it->is_object() && it->value("size", std::uint64_t {0}) == size && it->value("ftime", std::int64_t {0}) == file_time(file)) {
        if (auto sha = it->value("sha256", ""s); valid_sha256(sha)) {
          return sha;
        }
      }
      return file_sha256(file);
    }

    std::string key_of(std::string_view kind, std::string_view console, std::string_view path) {
      return std::format("{}/{}/{}", kind, console, path);
    }

    bool valid_target(std::string_view kind, std::string_view console, std::string_view path) {
      return valid_kind(kind) && valid_console(console) && valid_path(path);
    }

    // Versions of a file, newest first.
    std::vector<fs::path> version_files(const fs::path &dir) {
      std::vector<fs::path> files;
      std::error_code ec;
      for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
          files.push_back(it->path());
        }
      }
      std::ranges::sort(files, std::greater<>());
      return files;
    }

    // The extension a version keeps (".srm"), or none when it is long or odd.
    std::string version_extension(const fs::path &file) {
      const auto ext = path_utf8(file.extension());
      if (ext.size() < 2 || ext.size() > 16) {
        return {};
      }
      for (const char c : ext.substr(1)) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') {
          return {};
        }
      }
      return ext;
    }

    std::string utc_stamp() {
      const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
      return std::format("{:%Y%m%d-%H%M%S}", now);
    }
  }  // namespace

  bool valid_utf8(std::string_view text) {
    static constexpr std::array<std::uint32_t, 4> smallest {0, 0x80, 0x800, 0x10000};
    for (std::size_t i = 0; i < text.size();) {
      const auto lead = static_cast<unsigned char>(text[i]);
      std::size_t more = 0;
      std::uint32_t point = 0;
      if (lead < 0x80) {
        ++i;
        continue;
      } else if ((lead & 0xE0) == 0xC0) {
        more = 1;
        point = lead & 0x1F;
      } else if ((lead & 0xF0) == 0xE0) {
        more = 2;
        point = lead & 0x0F;
      } else if ((lead & 0xF8) == 0xF0) {
        more = 3;
        point = lead & 0x07;
      } else {
        return false;
      }
      if (text.size() - i <= more) {
        return false;
      }
      for (std::size_t k = 1; k <= more; ++k) {
        const auto next = static_cast<unsigned char>(text[i + k]);
        if ((next & 0xC0) != 0x80) {
          return false;
        }
        point = (point << 6) | (next & 0x3F);
      }
      if (point < smallest[more] || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF)) {
        return false;
      }
      i += more + 1;
    }
    return true;
  }

  bool valid_kind(std::string_view kind) {
    return kind == "saves"sv || kind == "states"sv;
  }

  bool valid_console(std::string_view console) {
    return !console.empty() && console.size() <= 32 && std::ranges::all_of(console, [](unsigned char c) {
             return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
           });
  }

  bool valid_path(std::string_view path) {
    if (path.empty() || path.size() > 512 || !valid_utf8(path)) {
      return false;
    }
    int components = 0;
    while (true) {
      const auto end = path.find('/');
      if (!valid_component(path.substr(0, end), max_component) || ++components > 8) {
        return false;
      }
      if (end == std::string_view::npos) {
        return true;
      }
      path.remove_prefix(end + 1);
    }
  }

  bool valid_sha256(std::string_view sha256) {
    return sha256.size() == 64 && std::ranges::all_of(sha256, [](unsigned char c) {
             return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
  }

  std::string folder_name(std::string_view name) {
    std::string out;
    for (const unsigned char c : name) {
      out += std::isalnum(c) || c == ' ' || c == '-' || c == '_' || c == '.' ? static_cast<char>(c) : '_';
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
      out.pop_back();
    }
    while (!out.empty() && (out.front() == ' ' || out.front() == '.')) {
      out.erase(out.begin());
    }
    if (out.size() > 64) {
      out.resize(64);
      while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
      }
    }
    if (out.empty()) {
      return "Switch"s;
    }
    return reserved_name(out) ? "_" + out : out;
  }

  std::string cert_fingerprint(std::string_view pem) {
    if (pem.empty()) {
      return {};
    }
    std::string der;
    if (BIO *bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()))) {
      if (X509 *cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr)) {
        if (const int size = i2d_X509(cert, nullptr); size > 0) {
          der.resize(static_cast<std::size_t>(size));
          auto *out = reinterpret_cast<unsigned char *>(der.data());
          i2d_X509(cert, &out);
        }
        X509_free(cert);
      }
      BIO_free(bio);
    }
    return sha256_hex(der.empty() ? pem : std::string_view(der));
  }

  std::string file_sha256(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
      return {};
    }
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (!ctx || !EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr)) {
      EVP_MD_CTX_free(ctx);
      return {};
    }
    std::vector<char> buffer(64 * 1024);
    bool ok = true;
    while (in) {
      in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
      if (const auto got = in.gcount(); got > 0 && !EVP_DigestUpdate(ctx, buffer.data(), static_cast<std::size_t>(got))) {
        ok = false;
        break;
      }
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest {};
    unsigned int size = 0;
    ok = ok && in.eof() && EVP_DigestFinal_ex(ctx, digest.data(), &size);
    EVP_MD_CTX_free(ctx);
    return ok ? hex(digest.data(), size) : std::string {};
  }

  store_t::store_t(fs::path root):
      root_(std::move(root)) {
  }

  fs::path store_t::client_dir(const client_t &client) {
    std::lock_guard lock {mutex_};
    return client_dir_locked(client);
  }

  fs::path store_t::client_dir_locked(const client_t &client) {
    if (client.id.empty()) {
      return {};
    }
    const auto devices_path = root_ / devices_file;
    auto devices = read_json(devices_path);
    if (const auto it = devices.find(client.id); it != devices.end() && it->is_string()) {
      return root_ / utf8_path(it->get<std::string>());
    }
    // A folder remembered under the uuid of the pairing, before folders followed the certificate.
    if (const auto it = client.uuid.empty() ? devices.end() : devices.find(client.uuid); it != devices.end() && it->is_string()) {
      const auto folder = it->get<std::string>();
      devices.erase(it);
      devices[client.id] = folder;
      write_json(devices_path, devices);
      return root_ / utf8_path(folder);
    }
    // A new client: its name, with a number when another client took it.
    const auto base = folder_name(client.name);
    auto folder = base;
    for (int n = 2;; ++n) {
      const bool taken = std::ranges::any_of(devices.items(), [&folder](const auto &item) {
        return item.value().is_string() && item.value().template get<std::string>() == folder;
      });
      std::error_code ec;
      if (!taken && !fs::exists(root_ / utf8_path(folder), ec)) {
        break;
      }
      folder = std::format("{} ({})", base, n);
    }
    devices[client.id] = folder;
    // Unremembered, the files would go to a new folder next time: refuse them instead.
    if (!write_json(devices_path, devices)) {
      return {};
    }
    return root_ / utf8_path(folder);
  }

  std::vector<folder_t> store_t::folders() {
    std::lock_guard lock {mutex_};
    const auto devices = read_json(root_ / devices_file);
    std::vector<folder_t> out;
    std::error_code ec;
    for (fs::directory_iterator it(root_, ec), end; !ec && it != end; it.increment(ec)) {
      const auto name = path_utf8(it->path().filename());
      if (!it->is_directory(ec) || !valid_folder(name)) {
        continue;
      }
      folder_t folder {name, {}};
      for (const auto &[id, value] : devices.items()) {
        if (value.is_string() && value.get<std::string>() == name) {
          folder.ids.push_back(id);
        }
      }
      out.push_back(std::move(folder));
    }
    std::ranges::sort(out, {}, &folder_t::name);
    return out;
  }

  status_e store_t::adopt(std::string_view id, std::string_view folder) {
    if (id.empty() || !valid_folder(folder)) {
      return status_e::bad_request;
    }
    std::lock_guard lock {mutex_};
    std::error_code ec;
    if (!fs::is_directory(root_ / utf8_path(folder), ec)) {
      return status_e::not_found;
    }
    const auto devices_path = root_ / devices_file;
    auto devices = read_json(devices_path);
    for (auto it = devices.begin(); it != devices.end();) {
      it = it->is_string() && it->get<std::string>() == folder ? devices.erase(it) : std::next(it);
    }
    devices[std::string(id)] = std::string(folder);
    return write_json(devices_path, devices) ? status_e::ok : status_e::io_error;
  }

  status_e store_t::list(const client_t &client, std::string_view kind, std::string_view console, std::vector<file_t> &out) {
    out.clear();
    if (!valid_kind(kind) || !valid_console(console)) {
      return status_e::bad_request;
    }
    std::lock_guard lock {mutex_};
    const auto dir = client_dir_locked(client);
    if (dir.empty()) {
      return status_e::io_error;
    }
    const auto base = dir / utf8_path(kind) / utf8_path(console);
    const auto index_path = dir / index_file;
    auto index = read_json(index_path);
    bool index_changed = false;

    std::error_code ec;
    for (fs::recursive_directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
      if (!it->is_regular_file(ec)) {
        continue;
      }
      const auto relative = path_utf8(fs::relative(it->path(), base, ec));
      if (ec || !valid_path(relative)) {
        ec.clear();
        continue;
      }
      file_t file;
      file.path = relative;
      file.size = it->file_size(ec);
      const auto key = key_of(kind, console, relative);
      const auto ftime = file_time(it->path());
      auto &entry = index[key];
      // Someone may have put or changed the file by hand: its digest is computed again.
      if (!entry.is_object() || entry.value("size", std::uint64_t {0}) != file.size || entry.value("ftime", std::int64_t {0}) != ftime || !valid_sha256(entry.value("sha256", ""s))) {
        entry = {{"size", file.size}, {"mtime", entry.is_object() ? entry.value("mtime", std::int64_t {0}) : 0}, {"sha256", file_sha256(it->path())}, {"ftime", ftime}};
        index_changed = true;
      }
      file.mtime = entry.value("mtime", std::int64_t {0});
      file.sha256 = entry.value("sha256", ""s);
      file.versions = static_cast<int>(version_files(dir / versions_dir / utf8_path(kind) / utf8_path(console) / utf8_path(relative)).size());
      out.push_back(std::move(file));
    }
    if (index_changed) {
      write_json(index_path, index);  // Only a cache: the digests are computed again next time.
    }
    std::ranges::sort(out, {}, &file_t::path);
    return status_e::ok;
  }

  status_e store_t::put(const client_t &client, std::string_view kind, std::string_view console, std::string_view path, std::uint64_t offset, std::string_view chunk, std::uint64_t &received) {
    received = 0;
    if (!valid_target(kind, console, path)) {
      return status_e::bad_request;
    }
    if (chunk.size() > max_chunk || offset + chunk.size() > max_file) {
      return status_e::too_large;
    }
    std::lock_guard lock {mutex_};
    const auto client_dir = client_dir_locked(client);
    if (client_dir.empty()) {
      return status_e::io_error;
    }
    const auto dir = client_dir / incoming_dir;
    const auto part = dir / incoming_name(key_of(kind, console, path));
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (offset == 0) {
      sweep_incoming(dir);
    } else {
      const auto size = fs::file_size(part, ec);
      received = ec ? 0 : size;
      if (received != offset) {
        return status_e::out_of_order;
      }
    }
    std::ofstream out(part, std::ios::binary | (offset == 0 ? std::ios::trunc : std::ios::app));
    if (!out || !out.write(chunk.data(), static_cast<std::streamsize>(chunk.size())) || !out.flush()) {
      return status_e::io_error;
    }
    received = offset + chunk.size();
    return status_e::ok;
  }

  status_e store_t::commit(const client_t &client, std::string_view kind, std::string_view console, std::string_view path, std::uint64_t size, std::string_view sha256, std::int64_t mtime, bool &changed) {
    changed = false;
    if (!valid_target(kind, console, path) || !valid_sha256(sha256)) {
      return status_e::bad_request;
    }
    if (size > max_file) {
      return status_e::too_large;
    }
    std::lock_guard lock {mutex_};
    const auto dir = client_dir_locked(client);
    if (dir.empty()) {
      return status_e::io_error;
    }
    const auto key = key_of(kind, console, path);
    const auto part = dir / incoming_dir / incoming_name(key);
    std::error_code ec;
    // An empty file needs no chunk.
    if (size == 0 && !fs::exists(part, ec)) {
      fs::create_directories(part.parent_path(), ec);
      std::ofstream {part, std::ios::binary};
    }
    const auto got = fs::file_size(part, ec);
    if (ec) {
      return status_e::not_found;
    }
    if (got != size || file_sha256(part) != sha256) {
      fs::remove(part, ec);
      return status_e::mismatch;
    }

    const auto current = dir / utf8_path(kind) / utf8_path(console) / utf8_path(path);
    const auto index_path = dir / index_file;
    auto index = read_json(index_path);
    const bool exists = fs::is_regular_file(current, ec);
    const auto old_sha = exists ? current_sha256(index, key, current) : std::string {};
    if (exists && old_sha == sha256) {
      fs::remove(part, ec);
    } else {
      fs::create_directories(current.parent_path(), ec);
      if (exists) {
        // The previous file becomes a version: date and start of its digest, plus its extension. Its folder
        // already holds the name, and Windows paths stop at 260 characters (MAX_PATH): the name is not repeated.
        // Versions an older build kept as "<stamp>-<sha8>-<name>" sort, list and read the same.
        const auto vdir = dir / versions_dir / utf8_path(kind) / utf8_path(console) / utf8_path(path);
        fs::create_directories(vdir, ec);
        const auto ext = version_extension(current);
        const auto stamp = utc_stamp();
        auto target = vdir / utf8_path(std::format("{}-{}{}", stamp, old_sha.substr(0, 8), ext));
        for (int n = 2; fs::exists(target, ec); ++n) {
          target = vdir / utf8_path(std::format("{}-{}-{}{}", stamp, old_sha.substr(0, 8), n, ext));
        }
        fs::rename(current, target, ec);
        if (ec) {
          return status_e::io_error;
        }
        auto kept = version_files(vdir);
        for (std::size_t i = kept_versions; i < kept.size(); ++i) {
          fs::remove(kept[i], ec);
        }
        if (valid_sha256(old_sha)) {
          auto &cache = index[key + "\n"];
          if (!cache.is_object() || !cache["sha256"].is_object()) {
            cache = {{"sha256", json::object()}};
          }
          cache["sha256"][path_utf8(target.filename())] = old_sha;
        }
      }
      fs::rename(part, current, ec);
      if (ec) {
        return status_e::io_error;
      }
      changed = true;
    }
    index[key] = {{"size", size}, {"mtime", mtime}, {"sha256", std::string(sha256)}, {"ftime", file_time(current)}};
    // The file is in place; without its index entry the client's mtime is lost, so it should commit again.
    return write_json(index_path, index) ? status_e::ok : status_e::io_error;
  }

  status_e store_t::versions(const client_t &client, std::string_view kind, std::string_view console, std::string_view path, std::vector<version_t> &out) {
    out.clear();
    if (!valid_target(kind, console, path)) {
      return status_e::bad_request;
    }
    std::lock_guard lock {mutex_};
    const auto dir = client_dir_locked(client);
    if (dir.empty()) {
      return status_e::io_error;
    }
    const auto vdir = dir / versions_dir / utf8_path(kind) / utf8_path(console) / utf8_path(path);
    // Digests of the versions, kept in the index under "kind/console/path\n" and computed when missing.
    const auto index_path = dir / index_file;
    auto index = read_json(index_path);
    const auto key = key_of(kind, console, path) + "\n";
    const auto known = index.contains(key) && index[key].is_object() && index[key].contains("sha256") && index[key]["sha256"].is_object() ? index[key]["sha256"] : json::object();
    auto shas = json::object();
    for (const auto &file : version_files(vdir)) {
      std::error_code ec;
      auto id = path_utf8(file.filename());
      const auto cached = known.find(id);
      auto sha = cached != known.end() && cached->is_string() ? cached->get<std::string>() : ""s;
      if (!valid_sha256(sha)) {
        sha = file_sha256(file);
      }
      if (!sha.empty()) {
        shas[id] = sha;
      }
      out.push_back({std::move(id), fs::file_size(file, ec), std::move(sha)});
    }
    if (shas != known) {
      if (shas.empty()) {
        index.erase(key);
      } else {
        index[key] = {{"sha256", shas}};
      }
      write_json(index_path, index);  // Only a cache.
    }
    return status_e::ok;
  }

  status_e store_t::read(const client_t &client, std::string_view kind, std::string_view console, std::string_view path, std::string_view version, std::uint64_t offset, std::string &out, std::uint64_t &total) {
    out.clear();
    total = 0;
    if (!valid_target(kind, console, path) || (!version.empty() && !valid_version(version))) {
      return status_e::bad_request;
    }
    std::lock_guard lock {mutex_};
    const auto dir = client_dir_locked(client);
    if (dir.empty()) {
      return status_e::io_error;
    }
    const auto file = version.empty() ? dir / utf8_path(kind) / utf8_path(console) / utf8_path(path) : dir / versions_dir / utf8_path(kind) / utf8_path(console) / utf8_path(path) / utf8_path(version);
    std::error_code ec;
    total = fs::file_size(file, ec);
    if (ec || !fs::is_regular_file(file, ec)) {
      total = 0;
      return status_e::not_found;
    }
    if (offset > total) {
      return status_e::bad_request;
    }
    std::ifstream in(file, std::ios::binary);
    out.resize(static_cast<std::size_t>(std::min<std::uint64_t>(max_chunk, total - offset)));
    if (!in || !in.seekg(static_cast<std::streamoff>(offset)) || !in.read(out.data(), static_cast<std::streamsize>(out.size()))) {
      out.clear();
      return status_e::io_error;
    }
    return status_e::ok;
  }

  store_t &store() {
    static store_t instance(fs::path(config::sunshine.config_file).parent_path() / "saves");
    return instance;
  }
}  // namespace pc_saves
