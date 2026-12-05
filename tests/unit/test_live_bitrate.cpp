/**
 * @file tests/unit/test_live_bitrate.cpp
 * @brief Test the live video bitrate change requested by a client during a stream.
 */

// test includes
#include "../tests_common.h"

// standard includes
#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// local includes
#include <src/config.h>
#include <src/globals.h>
#include <src/nvhttp.h>
#include <src/rtsp.h>
#include <src/stream.h>
#include <src/video.h>

using namespace std::literals;

namespace stream::session {
  safe::mail_t test_mail(session_t &session);
}  // namespace stream::session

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
   * @brief Stand-in for the encode thread of a session that answers its bitrate requests.
   */
  class fake_encode_thread_t {
  public:
    /**
     * @brief Start answering the bitrate requests of a session.
     *
     * @param session Session whose requests are answered.
     * @param accept Whether the encoder accepts the requests.
     */
    fake_encode_thread_t(stream::session_t &session, bool accept):
        events {stream::session::test_mail(session)->event<video::bitrate_request_t>(mail::bitrate)},
        thread {[this, accept](std::stop_token stop) {
          while (!stop.stop_requested()) {
            if (auto request = events->pop(10ms)) {
              if (accept) {
                applied_kbps = request->kbps;
              }
              request->applied->set_value(accept);
            }
          }
        }} {
    }

    safe::mail_raw_t::event_t<video::bitrate_request_t> events;  ///< Bitrate requests of the session.
    std::atomic<int> applied_kbps {0};  ///< Last bitrate the fake encoder applied.
    std::jthread thread;  ///< Thread answering the requests.
  };

  /**
   * @brief Encode session that records bitrate changes.
   */
  struct fake_encode_session_t: video::encode_session_t {
    int convert(platf::img_t &) override {
      return 0;
    }

    void request_idr_frame() override {
      // Not used by bitrate changes.
    }

    void request_normal_frame() override {
      // Not used by bitrate changes.
    }

    void invalidate_ref_frames(int64_t, int64_t) override {
      // Not used by bitrate changes.
    }

    bool set_bitrate(int kbps) override {
      ++calls;
      return accept;
    }

    bool accept = true;  ///< Whether set_bitrate() succeeds.
    int calls = 0;  ///< Number of set_bitrate() calls.
  };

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

  /**
   * @brief Build a successful bitrate change outcome.
   *
   * @param kbps Applied bitrate.
   * @param applied Whether the encoder confirmed it.
   * @return Outcome list with one stream.
   */
  std::vector<stream::bitrate_change_t> one_change(int kbps, bool applied) {
    return {stream::bitrate_change_t {20000, kbps, applied}};
  }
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
  EXPECT_FALSE(stream::session::change_bitrate(*session, "client-b", 8000, 10ms));
  EXPECT_FALSE(stream::session::change_bitrate(*session, "", 8000, 10ms));
}

TEST_F(LiveBitrateSessionTest, IgnoresStreamWithoutCertificate) {
  const auto session = make_session("", 20000);
  EXPECT_FALSE(stream::session::change_bitrate(*session, "", 8000, 10ms));
}

TEST_F(LiveBitrateSessionTest, ChangesOwnStreamOnceEncoderConfirms) {
  const auto session = make_session("client-a", 20000);
  fake_encode_thread_t encoder {*session, true};

  auto change = stream::session::change_bitrate(*session, "client-a", 8000);
  ASSERT_TRUE(change);
  EXPECT_TRUE(change->applied);
  EXPECT_EQ(change->old_kbps, 20000);
  EXPECT_EQ(change->new_kbps, 8000);
  EXPECT_EQ(encoder.applied_kbps, 8000);

  change = stream::session::change_bitrate(*session, "client-a", 50000);
  ASSERT_TRUE(change);
  EXPECT_TRUE(change->applied);
  EXPECT_EQ(change->old_kbps, 8000);
  EXPECT_EQ(change->new_kbps, 20000);

  change = stream::session::change_bitrate(*session, "client-a", 1);
  ASSERT_TRUE(change);
  EXPECT_EQ(change->new_kbps, 500);
}

TEST_F(LiveBitrateSessionTest, EncoderFailureKeepsBitrate) {
  const auto session = make_session("client-a", 20000);
  {
    fake_encode_thread_t encoder {*session, false};
    const auto change = stream::session::change_bitrate(*session, "client-a", 8000);
    ASSERT_TRUE(change);
    EXPECT_FALSE(change->applied);
  }

  fake_encode_thread_t encoder {*session, true};
  const auto change = stream::session::change_bitrate(*session, "client-a", 9000);
  ASSERT_TRUE(change);
  EXPECT_EQ(change->old_kbps, 20000);
}

TEST_F(LiveBitrateSessionTest, UnansweredRequestIsWithdrawn) {
  const auto session = make_session("client-a", 20000);
  const auto change = stream::session::change_bitrate(*session, "client-a", 8000, 20ms);
  ASSERT_TRUE(change);
  EXPECT_FALSE(change->applied);
  EXPECT_FALSE(stream::session::test_mail(*session)->event<video::bitrate_request_t>(mail::bitrate)->peek());

  fake_encode_thread_t encoder {*session, true};
  const auto next = stream::session::change_bitrate(*session, "client-a", 9000);
  ASSERT_TRUE(next);
  EXPECT_EQ(next->old_kbps, 20000);
}

TEST_F(LiveBitrateSessionTest, ConcurrentRequestsKeepBitrateInSyncWithEncoder) {
  const auto session = make_session("client-a", 20000);
  fake_encode_thread_t encoder {*session, true};

  std::atomic<int> applied {0};
  {
    std::vector<std::jthread> clients;
    for (int client = 0; client < 4; ++client) {
      clients.emplace_back([&session, &applied, client]() {
        for (int request = 0; request < 10; ++request) {
          const auto change = stream::session::change_bitrate(*session, "client-a", 1000 + client * 100 + request);
          if (change && change->applied) {
            ++applied;
          }
        }
      });
    }
  }

  EXPECT_EQ(applied, 40);
  const int encoder_kbps = encoder.applied_kbps;
  const auto change = stream::session::change_bitrate(*session, "client-a", 600);
  ASSERT_TRUE(change);
  EXPECT_EQ(change->old_kbps, encoder_kbps);
}

TEST_F(LiveBitrateSessionTest, ClientWithoutStreamHasNoChanges) {
  EXPECT_TRUE(rtsp_stream::change_bitrate_by_cert("client-without-stream", 8000).empty());
}

TEST(LiveBitrateEncoderTests, AppliesRequestAndConfirms) {
  fake_encode_session_t encoder;
  video::config_t config {};
  config.bitrate = 20000;
  auto promise = std::make_shared<std::promise<bool>>();
  auto confirmation = promise->get_future();

  video::apply_bitrate_request(encoder, config, {8000, promise});

  EXPECT_EQ(encoder.calls, 1);
  EXPECT_EQ(config.bitrate, 8000);
  EXPECT_TRUE(confirmation.get());
}

TEST(LiveBitrateEncoderTests, FailureKeepsConfigAndReportsIt) {
  fake_encode_session_t encoder;
  encoder.accept = false;
  video::config_t config {};
  config.bitrate = 20000;
  auto promise = std::make_shared<std::promise<bool>>();
  auto confirmation = promise->get_future();

  video::apply_bitrate_request(encoder, config, {8000, promise});

  EXPECT_EQ(config.bitrate, 20000);
  EXPECT_FALSE(confirmation.get());
}

TEST(LiveBitrateEncoderTests, SameBitrateNeedsNoReconfigure) {
  fake_encode_session_t encoder;
  video::config_t config {};
  config.bitrate = 20000;
  auto promise = std::make_shared<std::promise<bool>>();
  auto confirmation = promise->get_future();

  video::apply_bitrate_request(encoder, config, {20000, promise});

  EXPECT_EQ(encoder.calls, 0);
  EXPECT_TRUE(confirmation.get());
}

TEST(LiveBitrateReplyTests, RejectsBadKbps) {
  bool called = false;
  const auto change = [&called](int kbps) {
    called = true;
    return one_change(kbps, true);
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
  const auto xml = nvhttp::test_support::bitrate_reply_xml("8000", false, [&called](int kbps) {
    called = true;
    return one_change(kbps, true);
  });
  EXPECT_NE(xml.find(R"(status_code="501")"), std::string::npos) << xml;
  EXPECT_FALSE(called);
}

TEST(LiveBitrateReplyTests, ReportsClientWithoutStream) {
  const auto xml = nvhttp::test_support::bitrate_reply_xml("8000", true, [](int) {
    return std::vector<stream::bitrate_change_t> {};
  });
  EXPECT_NE(xml.find(R"(status_code="409")"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("kbps=\""), std::string::npos) << xml;
}

TEST(LiveBitrateReplyTests, ReportsUnconfirmedChange) {
  const auto xml = nvhttp::test_support::bitrate_reply_xml("8000", true, [](int kbps) {
    auto changes = one_change(kbps, true);
    changes.push_back({20000, kbps, false});
    return changes;
  });
  EXPECT_NE(xml.find(R"(status_code="503")"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("kbps=\""), std::string::npos) << xml;
}

TEST(LiveBitrateReplyTests, ReportsAppliedBitrate) {
  int requested = 0;
  const auto xml = nvhttp::test_support::bitrate_reply_xml("50000", true, [&requested](int kbps) {
    requested = kbps;
    return one_change(20000, true);
  });
  EXPECT_EQ(requested, 50000);
  EXPECT_NE(xml.find(R"(<root status_code="200" kbps="20000"/>)"), std::string::npos) << xml;
}
