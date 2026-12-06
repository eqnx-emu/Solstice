/**
 * @file src/input_latency.h
 * @brief Input latency marks: the host's share of the delay from a client command to a frame that shows it.
 * @details Equinox extension. A client that finds `feature_flag` in `x-ss-general.featureFlags` sends a mark (its
 * own send time) right after a gamepad state change. The first frame the game presents after the mark arrives is
 * reported back with the mark, the time the host waited for it and the time it took to send it; the client adds the network,
 * decoding and display. Clients and hosts without the extension never send these messages.
 */
#pragma once

// standard includes
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace input_latency {
  constexpr std::uint32_t feature_flag = 0x80000000;  ///< Bit of `x-ss-general.featureFlags`, high to stay clear of upstream flags.
  constexpr std::uint16_t mark_type = 0x5580;  ///< Control message from the client: a little-endian uint64, its send time.
  constexpr std::uint16_t report_type = 0x5581;  ///< Control message to the client: a `report_t`, little-endian, packed.
  constexpr std::size_t max_reports = 16;  ///< Reports kept for the control thread; older ones are dropped.

  /**
   * @brief The host's share of the delay of one mark.
   */
  struct report_t {
    std::uint64_t mark;  ///< The mark as the client sent it.
    std::uint32_t frame_index;  ///< Frame index as the client sees it in its decode unit.
    std::uint32_t host_wait_us;  ///< From the mark's arrival to the game presenting the frame.
    std::uint32_t capture_to_send_us;  ///< From the frame's present to its last packet sent.
  };

  /**
   * @brief Pairs the last mark of a session with the first frame presented after it.
   *
   * `mark()` runs on the control thread, `frame_sent()` on the video thread, `take_reports()` on the control thread.
   */
  class tracker_t {
  public:
    using clock = std::chrono::steady_clock;  ///< Clock of capture timestamps.

    /**
     * @brief Remember a mark; it replaces one still waiting for a frame.
     *
     * @param mark The mark as the client sent it.
     * @param arrival When the control thread received the mark.
     */
    void mark(std::uint64_t mark, clock::time_point arrival);

    /**
     * @brief Report the waiting mark if this frame was presented after it arrived.
     *
     * @param frame_index Frame index sent to the client.
     * @param presented When the game presented the frame; repeated frames have none and are skipped.
     * @param sent When the frame's last packet was sent.
     */
    void frame_sent(std::uint32_t frame_index, std::optional<clock::time_point> presented, clock::time_point sent);

    /**
     * @brief Take the reports waiting to be sent.
     *
     * @return Reports in the order they were made.
     */
    std::vector<report_t> take_reports();

  private:
    std::mutex mutex;  ///< Guards the members below.
    std::optional<std::pair<std::uint64_t, clock::time_point>> pending;  ///< Mark waiting for a frame.
    std::vector<report_t> reports;  ///< Reports not yet taken.
  };
}  // namespace input_latency
