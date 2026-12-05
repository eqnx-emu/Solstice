/**
 * @file tests/unit/test_live_bitrate.cpp
 * @brief Test the live video bitrate change requested by a client during a stream.
 */

// test includes
#include "../tests_common.h"

// standard includes
#include <optional>
#include <string>
#include <utility>

// local includes
#include <src/config.h>
#include <src/nvhttp.h>
#include <src/rtsp.h>
#include <src/stream.h>

namespace {
  /**
   * @brief Allocate a stream session owned by a client certificate, without starting it.
   *
   * @param cert PEM certificate of the owning client.
   * @param launch_kbps Bitrate the stream is launched with.
   * @return Allocated session.
   */
  std::shared_ptr<stream::session_t> make_session(const std::string &cert, int launch_kbps) {
    stream::config_t config {};
    config.monitor.bitrate = launch_kbps;
    rtsp_stream::launch_session_t launch_session {};
    launch_session.client_cert = cert;
    launch_session.gcm_key = crypto::aes_t(16);
    launch_session.iv = crypto::aes_t(16);
    return stream::session::alloc(config, launch_session);
  }

  /**
   * @brief Restore the host bitrate limit after a test changes it.
   */
  class LiveBitrateSessionTest: public BaseTest {
  protected:
    /**
     * @brief Clear the host bitrate limit.
     */
    void SetUp() override {
      BaseTest::SetUp();
      original_max_bitrate = config::video.max_bitrate;
      config::video.max_bitrate = 0;
    }

    /**
     * @brief Restore the host bitrate limit.
     */
    void TearDown() override {
      config::video.max_bitrate = original_max_bitrate;
      BaseTest::TearDown();
    }

  private:
    int original_max_bitrate = 0;  ///< Host bitrate limit before the test.
  };
}  // namespace

TEST(LiveBitrateClampTests, KeepsRequestWithinRange) {
  EXPECT_EQ(stream::clamp_bitrate(8000, 20000, 0), 8000);
  EXPECT_EQ(stream::clamp_bitrate(500, 20000, 0), 500);
  EXPECT_EQ(stream::clamp_bitrate(20000, 20000, 0), 20000);
}

TEST(LiveBitrateClampTests, RaisesRequestToFloor) {
  EXPECT_EQ(stream::clamp_bitrate(100, 20000, 0), stream::MIN_LIVE_BITRATE_KBPS);
  EXPECT_EQ(stream::clamp_bitrate(-1, 20000, 0), stream::MIN_LIVE_BITRATE_KBPS);
}

TEST(LiveBitrateClampTests, NeverExceedsLaunchBitrate) {
  EXPECT_EQ(stream::clamp_bitrate(50000, 20000, 0), 20000);
}

TEST(LiveBitrateClampTests, HonoursHostMaximum) {
  EXPECT_EQ(stream::clamp_bitrate(50000, 20000, 15000), 15000);
  EXPECT_EQ(stream::clamp_bitrate(50000, 20000, 30000), 20000);
  EXPECT_EQ(stream::clamp_bitrate(10000, 20000, 15000), 10000);
}

TEST(LiveBitrateClampTests, CeilingWinsOverFloor) {
  EXPECT_EQ(stream::clamp_bitrate(100, 300, 0), 300);
  EXPECT_EQ(stream::clamp_bitrate(8000, 20000, 400), 400);
}

TEST_F(LiveBitrateSessionTest, IgnoresStreamOfAnotherClient) {
  const auto session = make_session("client-a", 20000);
  EXPECT_EQ(stream::session::change_bitrate(*session, "client-b", 8000), std::nullopt);
  EXPECT_EQ(stream::session::change_bitrate(*session, "", 8000), std::nullopt);
}

TEST_F(LiveBitrateSessionTest, IgnoresStreamWithoutCertificate) {
  const auto session = make_session("", 20000);
  EXPECT_EQ(stream::session::change_bitrate(*session, "", 8000), std::nullopt);
}

TEST_F(LiveBitrateSessionTest, ChangesOwnStreamAndReportsPreviousBitrate) {
  const auto session = make_session("client-a", 20000);
  EXPECT_EQ(stream::session::change_bitrate(*session, "client-a", 8000), std::make_pair(20000, 8000));
  EXPECT_EQ(stream::session::change_bitrate(*session, "client-a", 50000), std::make_pair(8000, 20000));
  EXPECT_EQ(stream::session::change_bitrate(*session, "client-a", 1), std::make_pair(20000, 500));
}

TEST_F(LiveBitrateSessionTest, HonoursHostMaximumForOwnStream) {
  config::video.max_bitrate = 15000;
  const auto session = make_session("client-a", 20000);
  EXPECT_EQ(stream::session::change_bitrate(*session, "client-a", 50000), std::make_pair(20000, 15000));
}

TEST(LiveBitrateReplyTests, RejectsBadKbps) {
  bool called = false;
  const auto change = [&called](int) -> std::optional<int> {
    called = true;
    return 1000;
  };
  for (const auto *kbps : {"", "abc", "0", "-5", "12x", " 800", "99999999999"}) {
    SCOPED_TRACE(kbps);
    const auto xml = nvhttp::test_support::bitrate_reply_xml(kbps, true, change);
    EXPECT_NE(xml.find(R"(status_code="400")"), std::string::npos) << xml;
    EXPECT_EQ(xml.find("kbps=\""), std::string::npos) << xml;
  }
  EXPECT_FALSE(called);
}

TEST(LiveBitrateReplyTests, ReportsEncoderWithoutLiveBitrate) {
  bool called = false;
  const auto xml = nvhttp::test_support::bitrate_reply_xml("8000", false, [&called](int) -> std::optional<int> {
    called = true;
    return 8000;
  });
  EXPECT_NE(xml.find(R"(status_code="501")"), std::string::npos) << xml;
  EXPECT_FALSE(called);
}

TEST(LiveBitrateReplyTests, ReportsClientWithoutStream) {
  const auto xml = nvhttp::test_support::bitrate_reply_xml("8000", true, [](int) -> std::optional<int> {
    return std::nullopt;
  });
  EXPECT_NE(xml.find(R"(status_code="409")"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("kbps=\""), std::string::npos) << xml;
}

TEST(LiveBitrateReplyTests, ReportsAppliedBitrate) {
  int requested = 0;
  const auto xml = nvhttp::test_support::bitrate_reply_xml("50000", true, [&requested](int kbps) -> std::optional<int> {
    requested = kbps;
    return 20000;
  });
  EXPECT_EQ(requested, 50000);
  EXPECT_NE(xml.find(R"(<root status_code="200" kbps="20000"/>)"), std::string::npos) << xml;
}

TEST(LiveBitrateReplyTests, ClientWithoutStreamGetsConflict) {
  const auto xml = nvhttp::test_support::bitrate_reply_xml("8000", true, [](int kbps) -> std::optional<int> {
    const auto changes = rtsp_stream::change_bitrate_by_cert("client-without-stream", kbps);
    return changes.empty() ? std::nullopt : std::optional<int> {changes.back().second};
  });
  EXPECT_NE(xml.find(R"(status_code="409")"), std::string::npos) << xml;
}
