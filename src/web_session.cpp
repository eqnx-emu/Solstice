/**
 * @file src/web_session.cpp
 * @brief Definitions for the saved logins of the Web UI.
 */

// standard includes
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string_view>

// lib includes
#include <nlohmann/json.hpp>

// local includes
#include "config.h"
#include "crypto.h"
#include "file_handler.h"
#include "logging.h"
#include "utility.h"
#include "web_session.h"

using namespace std::literals;

namespace web_session {
  namespace {
    std::mutex file_mutex;  ///< Serializes access to the saved logins file.

    /**
     * @brief Get the path of the saved logins file.
     *
     * The credentials file can also hold the paired clients, so saved logins never share it.
     *
     * @return Path next to the credentials file.
     */
    std::string file_path() {
      return config::sunshine.credentials_file + ".sessions";
    }

    /**
     * @brief Get the current time.
     *
     * @return Seconds since the epoch.
     */
    std::int64_t now() {
      return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    /**
     * @brief Get the name under which a token is saved.
     *
     * @param token Token sent by the browser.
     * @return Hash of the token and the current password hash.
     */
    std::string key(const std::string &token) {
      return util::hex(crypto::hash(token + config::sunshine.password)).to_string();
    }

    /**
     * @brief Read the saved logins that have not expired.
     *
     * @return Expiration time of each login, by key.
     */
    nlohmann::json load() {
      auto logins = nlohmann::json::object();
      if (!std::filesystem::exists(file_path())) {
        return logins;
      }

      const auto saved = nlohmann::json::parse(file_handler::read_file(file_path().c_str()), nullptr, false);
      for (const auto &[name, expiration] : saved.items()) {
        if (expiration.is_number_integer() && expiration > now()) {
          logins[name] = expiration;
        }
      }
      return logins;
    }

    /**
     * @brief Replace the saved logins file.
     *
     * @param logins Expiration time of each login, by key.
     * @return True when the file was written.
     */
    bool save(const nlohmann::json &logins) {
      const auto temporary = file_path() + ".tmp";
      std::error_code failure = std::make_error_code(std::errc::io_error);
      if (file_handler::write_file(temporary.c_str(), logins.dump()) == 0) {
        std::filesystem::rename(temporary, file_path(), failure);
      }
      if (failure) {
        BOOST_LOG(error) << "Couldn't write "sv << file_path();
      }
      return !failure;
    }
  }  // namespace

  bool is_valid(const std::string &token) {
    std::scoped_lock lock(file_mutex);
    return !token.empty() && load().contains(key(token));
  }

  std::string renew(const std::string &token) {
    std::scoped_lock lock(file_mutex);
    auto logins = load();
    const auto current = logins.contains(key(token)) ? token : crypto::rand_alphabet(48, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"sv);
    logins[key(current)] = now() + LIFETIME.count();
    return save(logins) ? current : "";
  }

  void remove(const std::string &token) {
    std::scoped_lock lock(file_mutex);
    auto logins = load();
    if (logins.erase(key(token))) {
      save(logins);
    }
  }
}  // namespace web_session
