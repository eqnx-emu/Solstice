/**
 * @file src/debug_sessions.h
 * @brief Declarations for the debug sessions recorded from Equinox clients.
 * @details A client in debug mode posts one sample per second; each session is stored as JSON lines next to
 * sunshine.conf, with host samples (`h` lines) added at the same times. The format is the Equinox debug format v1.
 */
#pragma once

// standard includes
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// lib includes
#include <nlohmann/json.hpp>

namespace debug_sessions {
  constexpr std::size_t max_body_size = 256 * 1024;  ///< Largest request body accepted from a client.
  constexpr std::uintmax_t max_session_size = 20 * 1024 * 1024;  ///< Largest file of one session.
  constexpr std::uintmax_t stream_reserve = 64 * 1024;  ///< End of max_session_size kept for `stream_start` and `stream_end`, so a full session still tells how its streams ended.
  constexpr std::uintmax_t max_total_size = 200 * 1024 * 1024;  ///< Largest size of all session files together.

  /**
   * @brief Check a session id: 1 to 64 letters, digits or dashes, so it is always a plain file name.
   *
   * @param session Session id sent by the client.
   * @return True when the id can name a session file.
   */
  bool valid_session_id(std::string_view session);

  /**
   * @brief Check one line sent by a client: a JSON object with a string `k` that is not `h`.
   *
   * @param line One line of the request body, without its line break.
   * @return True when the line may be stored.
   */
  bool valid_line(std::string_view line);

  /**
   * @brief Folder holding the session files, next to sunshine.conf.
   *
   * @return Path of the debug folder.
   */
  std::filesystem::path directory();

  /**
   * @brief Count of lines kept and dropped by append().
   */
  struct append_result_t {
    std::size_t kept = 0;  ///< Lines written to the session file.
    std::size_t dropped = 0;  ///< Lines that were not JSON objects or did not fit in the session limit.
    std::optional<std::int64_t> latest;  ///< Largest `t` of the kept lines.
  };

  /**
   * @brief Append the valid lines of a request body to a session file and enforce the size limits.
   * @details A new file starts with an `h` line naming the client and the Solstice version. Lines that would take the session past
   * max_session_size minus stream_reserve are dropped, except `stream_start` and `stream_end` events, which may use the reserve; then the oldest other sessions are removed until all fit in max_total_size.
   *
   * @param dir Debug folder.
   * @param session Valid session id.
   * @param body JSON lines from the client.
   * @param client Name of the paired client.
   * @param now Unix time in milliseconds for the first line of a new file.
   * @return Count of kept and dropped lines.
   */
  append_result_t append(const std::filesystem::path &dir, std::string_view session, std::string_view body, std::string_view client, std::int64_t now);

  /**
   * @brief Keep a client's post: store it, and mark the session as active for host samples when its newest line
   * is less than a minute away from the host's clock.
   *
   * @param session Valid session id.
   * @param body JSON lines from the client.
   * @param client Name of the paired client.
   * @return Count of kept and dropped lines.
   */
  append_result_t receive(std::string_view session, std::string_view body, std::string_view client);

  /**
   * @brief Delete a session file, and ignore what its console still sends until Solstice restarts.
   *
   * @param session Valid session id.
   * @return True when the file was removed.
   */
  bool remove(std::string_view session);

  /**
   * @brief Count one encoded frame for the host samples.
   * @details Called by the encoder: a few relaxed atomic additions, no lock.
   *
   * @param captured When the frame was captured; empty for a repeated frame.
   * @param encode_start When the encoder received the frame.
   * @param encode_end When the encoder returned.
   */
  void record_encode(std::optional<std::chrono::steady_clock::time_point> captured, std::chrono::steady_clock::time_point encode_start, std::chrono::steady_clock::time_point encode_end);

  /**
   * @brief Count one video frame sent to a client.
   */
  void record_sent();

  /**
   * @brief Start the thread that writes one `h` line per second to every active session posted in the last 10 seconds.
   *
   * @return The thread; destroying it stops it.
   */
  std::jthread start_recorder();

  /**
   * @brief Tell whether the host received a post for a session in the last 30 seconds, so its console may still be
   * sending it. Measured on the host's steady clock, from receive(); a session not posted since Solstice started is
   * not receiving.
   *
   * @param session Session id.
   * @param now Time to measure from; a time before the last post counts as not receiving.
   * @return True when the last post came less than 30 seconds before `now`.
   */
  bool receiving(std::string_view session, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

  /**
   * @brief Sessions stored in a folder, newest first.
   *
   * @param dir Debug folder.
   * @return One object per session: `id`, `client`, `start`, `end` (Unix ms or null), `size` (bytes) and `unclosed`
   * (as in summarize()). Lines without a positive `t` are not used for times; without any, `start` comes from the
   * `YYYYMMDD-HHMMSS` in the session id (local time), else the file's first host line, else its modification time. Each file is read again only when its size or modification time changed.
   */
  nlohmann::json list(const std::filesystem::path &dir);

  /**
   * @brief Parse the lines of a session, skipping the ones that are not JSON objects.
   *
   * @param text Content of a session file.
   * @return Array of the line objects.
   */
  nlohmann::json parse_lines(std::string_view text);

  /**
   * @brief Find the worst moments of a session and what changed around each.
   * @details Up to three moments each for the highest `total_ms`, the lowest `shown_fps`, the highest `gap_ms` and
   * the highest loss, at least 10 seconds apart; equal values less than 10 seconds apart join one moment. Only samples
   * inside a stream count, and not those within 3 seconds after its start or before its end (its last sample when it
   * has no `stream_end`). Each moment has the sample's `gap_ms` when sent, the
   * events within 10 seconds and the console, network, video and host fields that differ from 10 seconds before.
   *
   * @param lines Line objects of one session, from parse_lines().
   * @param session Session id, to tell whether it is still receiving().
   * @return Object with `duration_s`, averages, counts, `unclosed` (a `stream_start` without its `stream_end`, in a
   * session that is not receiving()) and `worst` (array of moments).
   */
  nlohmann::json summarize(const nlohmann::json &lines, std::string_view session);
}  // namespace debug_sessions
