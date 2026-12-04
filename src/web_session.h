/**
 * @file src/web_session.h
 * @brief Declarations for the saved logins of the Web UI.
 */
#pragma once

// standard includes
#include <chrono>
#include <string>

/**
 * @brief Saved logins of the Web UI, one for each browser.
 *
 * The browser keeps a random token. The host keeps only its hash, mixed with the hash of the current
 * password, so that a new password invalidates every earlier token.
 */
namespace web_session {
  constexpr std::chrono::seconds LIFETIME = std::chrono::days {400};  ///< Time that an unused login stays saved.

  /**
   * @brief Check whether a token belongs to a saved login.
   *
   * @param token Token sent by the browser.
   * @return True when the token is known, not expired, and issued for the current password.
   */
  bool is_valid(const std::string &token);

  /**
   * @brief Extend a saved login, or save a new one when the token is not valid.
   *
   * @param token Token sent by the browser, or an empty string.
   * @return Token that the browser must keep, or an empty string when the login could not be saved.
   */
  std::string renew(const std::string &token);

  /**
   * @brief Forget a saved login.
   *
   * @param token Token sent by the browser.
   */
  void remove(const std::string &token);
}  // namespace web_session
