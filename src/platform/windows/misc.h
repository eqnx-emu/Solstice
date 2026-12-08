/**
 * @file src/platform/windows/misc.h
 * @brief Miscellaneous declarations for Windows.
 */
#pragma once

// standard includes
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>

// platform includes
#include <Windows.h>
#include <winnt.h>

namespace platf {
  /**
   * @brief Write status details to the log.
   *
   * @param prefix Text prefix used when formatting the message.
   * @param status Native status code returned by the platform API.
   */
  void print_status(const std::string_view &prefix, HRESULT status);
  /**
   * @brief Synchronize thread desktop.
   *
   * @return true when the thread desktop was synchronized successfully.
   */
  HDESK syncThreadDesktop();

  /**
   * @brief Build a command that delegates URL activation to the Windows shell.
   *
   * @param command_processor Absolute path to the system command processor.
   * @param url URL to pass unchanged to the shell's default protocol handler.
   * @return Command line suitable for CreateProcessW().
   */
  std::wstring make_url_launch_command(const std::wstring &command_processor, const std::wstring &url);

  /**
   * @brief Read the current Windows high-resolution performance counter.
   *
   * @return Raw QPC tick value from `QueryPerformanceCounter`.
   */
  int64_t qpc_counter();

  /**
   * @brief Convert the difference between two QPC readings to nanoseconds.
   *
   * @param performance_counter1 Newer performance-counter reading.
   * @param performance_counter2 Older performance-counter reading.
   * @return Duration represented by the difference between two QPC values.
   */
  std::chrono::nanoseconds qpc_time_difference(int64_t performance_counter1, int64_t performance_counter2);

  /**
   * @brief Get file version information from a Windows executable or driver file.
   * @param file_path Path to the file to query.
   * @param version_str Output parameter for version string in format "major.minor.build.revision".
   * @return true if version info was successfully extracted, false otherwise.
   */
  bool getFileVersionInfo(const std::filesystem::path &file_path, std::string &version_str);

  /**
   * @brief Whether this process runs as the SYSTEM account, as the service does.
   */
  bool is_running_as_system();

  /**
   * @brief Primary token of the user of the active console session.
   *
   * @param elevated Whether to take the elevated token when the user is an administrator.
   * @return The token, to close with CloseHandle; `nullptr` when nobody is signed in.
   */
  HANDLE retrieve_users_token(bool elevated);

  /**
   * @brief Run a callback with the rights of a user, on the calling thread.
   *
   * @param user_token Token of the user, see retrieve_users_token.
   * @param callback Work to do as the user.
   * @return An error when the impersonation failed; the callback did not run then.
   */
  std::error_code impersonate_current_user(HANDLE user_token, std::function<void()> callback);
}  // namespace platf
