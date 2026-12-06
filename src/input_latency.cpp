/**
 * @file src/input_latency.cpp
 * @brief Definitions for input latency marks.
 */
// standard includes
#include <algorithm>
#include <limits>

// local includes
#include "input_latency.h"

namespace input_latency {
  namespace {
    /**
     * @brief Microseconds of a duration, clamped to the report's field.
     *
     * @param duration Duration to convert.
     * @return 0 for a negative duration, at most the largest uint32.
     */
    std::uint32_t micros(tracker_t::clock::duration duration) {
      const auto us = std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
      return static_cast<std::uint32_t>(std::clamp<decltype(us)>(us, 0, std::numeric_limits<std::uint32_t>::max()));
    }
  }  // namespace

  void tracker_t::mark(std::uint64_t mark, clock::time_point arrival) {
    std::scoped_lock lock {mutex};
    pending = std::make_pair(mark, arrival);
  }

  void tracker_t::frame_sent(std::uint32_t frame_index, std::optional<clock::time_point> presented, clock::time_point sent) {
    std::scoped_lock lock {mutex};
    if (!pending || !presented || *presented < pending->second) {
      return;
    }
    if (reports.size() >= max_reports) {
      reports.erase(reports.begin());
    }
    reports.push_back({pending->first, frame_index, micros(*presented - pending->second), micros(sent - *presented)});
    pending.reset();
  }

  std::vector<report_t> tracker_t::take_reports() {
    std::scoped_lock lock {mutex};
    return std::exchange(reports, {});
  }
}  // namespace input_latency
