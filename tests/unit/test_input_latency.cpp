/**
 * @file tests/unit/test_input_latency.cpp
 * @brief Test src/input_latency.* functions.
 */
// test includes
#include "../tests_common.h"

// standard includes
#include <chrono>

// local includes
#include <src/input_latency.h>

using namespace std::chrono_literals;
using input_latency::tracker_t;

namespace {
  const tracker_t::clock::time_point t0 {1s};  ///< Arbitrary start time.
}

/**
 * @brief The first frame presented after the mark is reported with the host's wait and send times.
 */
TEST(InputLatencyTest, ReportsFirstFramePresentedAfterMark) {
  tracker_t tracker;
  tracker.mark(7, t0);
  tracker.frame_sent(41, t0 - 2ms, t0 + 1ms);  // presented before the mark
  tracker.frame_sent(42, t0 + 5ms, t0 + 9ms);
  tracker.frame_sent(43, t0 + 21ms, t0 + 25ms);

  const auto reports = tracker.take_reports();
  ASSERT_EQ(reports.size(), 1u);
  EXPECT_EQ(reports[0].mark, 7u);
  EXPECT_EQ(reports[0].frame_index, 42u);
  EXPECT_EQ(reports[0].host_wait_us, 5000u);
  EXPECT_EQ(reports[0].capture_to_send_us, 4000u);
  EXPECT_TRUE(tracker.take_reports().empty());
}

/**
 * @brief Repeated frames have no present time and never close a mark; a newer mark replaces a waiting one.
 */
TEST(InputLatencyTest, SkipsRepeatedFramesAndKeepsNewestMark) {
  tracker_t tracker;
  tracker.mark(1, t0);
  tracker.frame_sent(10, std::nullopt, t0 + 3ms);
  tracker.mark(2, t0 + 4ms);
  tracker.frame_sent(11, t0 + 6ms, t0 + 8ms);

  const auto reports = tracker.take_reports();
  ASSERT_EQ(reports.size(), 1u);
  EXPECT_EQ(reports[0].mark, 2u);
  EXPECT_EQ(reports[0].frame_index, 11u);
  EXPECT_EQ(reports[0].host_wait_us, 2000u);
}

/**
 * @brief Without a mark nothing is reported, and only the newest reports are kept.
 */
TEST(InputLatencyTest, KeepsAtMostMaxReports) {
  tracker_t tracker;
  tracker.frame_sent(1, t0, t0);
  EXPECT_TRUE(tracker.take_reports().empty());

  for (std::uint32_t i = 0; i < input_latency::max_reports + 3; ++i) {
    tracker.mark(i, t0);
    tracker.frame_sent(100 + i, t0, t0 - 1ms);  // sent before present clamps to 0
  }
  const auto reports = tracker.take_reports();
  ASSERT_EQ(reports.size(), input_latency::max_reports);
  EXPECT_EQ(reports.front().mark, 3u);
  EXPECT_EQ(reports.back().mark, input_latency::max_reports + 2);
  EXPECT_EQ(reports.back().capture_to_send_us, 0u);
}
