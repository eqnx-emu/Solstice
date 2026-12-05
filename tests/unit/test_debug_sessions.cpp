/**
 * @file tests/unit/test_debug_sessions.cpp
 * @brief Test src/debug_sessions.* functions.
 */
// test includes
#include "../tests_common.h"

// standard includes
#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>

// local includes
#include <src/config.h>
#include <src/debug_sessions.h>
#include <src/file_handler.h>

namespace fs = std::filesystem;
using namespace std::literals;
using json = nlohmann::json;

namespace {
  class DebugSessionsTest: public ::testing::Test {
  protected:
    fs::path dir;

    void SetUp() override {
      dir = fs::temp_directory_path() / "sunshine_test_debug_sessions";  // NOSONAR(cpp:S5443): safe for tests
      fs::remove_all(dir);
      fs::create_directories(dir);
    }

    void TearDown() override {
      std::error_code ec;
      fs::remove_all(dir, ec);
    }

    json read(const std::string &session) const {
      return debug_sessions::parse_lines(file_handler::read_file((dir / (session + ".jsonl")).string().c_str()));
    }
  };

  json sample(std::int64_t t, double total_ms, double shown_fps, double loss_pct, bool docked) {
    return {{"t", t}, {"k", "s"}, {"total_ms", total_ms}, {"shown_fps", shown_fps}, {"loss_pct", loss_pct}, {"docked", docked}, {"net", "wifi"}, {"net_lost", loss_pct > 0 ? 2 : 0}};
  }
}  // namespace

TEST(DebugSessions, AcceptsClientAndRunnerSessionIds) {
  EXPECT_TRUE(debug_sessions::valid_session_id("20261205-101010-a1b2"));
  EXPECT_TRUE(debug_sessions::valid_session_id("runner-20261205-101010-pcsx-rearmed"));
  EXPECT_TRUE(debug_sessions::valid_session_id(std::string(64, 'a')));
}

TEST(DebugSessions, RejectsSessionIdsThatAreNotPlainFileNames) {
  EXPECT_FALSE(debug_sessions::valid_session_id(""));
  EXPECT_FALSE(debug_sessions::valid_session_id(std::string(65, 'a')));
  EXPECT_FALSE(debug_sessions::valid_session_id("../sunshine"));
  EXPECT_FALSE(debug_sessions::valid_session_id("a/b"));
  EXPECT_FALSE(debug_sessions::valid_session_id("a\\b"));
  EXPECT_FALSE(debug_sessions::valid_session_id("a.b"));
  EXPECT_FALSE(debug_sessions::valid_session_id("a b"));
  EXPECT_FALSE(debug_sessions::valid_session_id("nul"));
  EXPECT_FALSE(debug_sessions::valid_session_id("COM1"));
  EXPECT_TRUE(debug_sessions::valid_session_id("COM10"));
}

TEST(DebugSessions, AcceptsOnlyClientJsonObjects) {
  EXPECT_TRUE(debug_sessions::valid_line(R"({"t":1,"k":"s","rx_fps":60})"));
  EXPECT_TRUE(debug_sessions::valid_line(R"({"t":1,"k":"e","ev":"mark"})"));
  EXPECT_FALSE(debug_sessions::valid_line(R"({"t":1,"k":"h","cap_ms":1})"));
  EXPECT_FALSE(debug_sessions::valid_line(R"({"t":1})"));
  EXPECT_FALSE(debug_sessions::valid_line(R"({"t":1,"k":3})"));
  EXPECT_FALSE(debug_sessions::valid_line(R"([1,2])"));
  EXPECT_FALSE(debug_sessions::valid_line(R"({"t":1,"k":"s")"));
  EXPECT_FALSE(debug_sessions::valid_line("not json"));
  EXPECT_FALSE(debug_sessions::valid_line(R"({"t":1,"k":"e","ev":3})"));
  EXPECT_FALSE(debug_sessions::valid_line(R"({"t":1,"k":"e","ev":"error","msg":{}})"));
}

TEST_F(DebugSessionsTest, AppendsValidLinesAfterAClientHeader) {
  const auto result = debug_sessions::append(dir, "20261205-101010-a1b2", "{\"t\":1,\"k\":\"info\"}\r\nnot json\n\n{\"t\":2,\"k\":\"s\"}", "Switch", 5);
  EXPECT_EQ(result.kept, 2u);
  EXPECT_EQ(result.dropped, 1u);
  EXPECT_EQ(result.latest, 2);

  debug_sessions::append(dir, "20261205-101010-a1b2", "{\"t\":3,\"k\":\"s\"}\n", "Switch", 9);
  const auto lines = read("20261205-101010-a1b2");
  ASSERT_EQ(lines.size(), 4u);
  EXPECT_EQ(lines[0], json({{"t", 5}, {"k", "h"}, {"client", "Switch"}, {"solstice", PROJECT_VERSION}}));
  EXPECT_EQ(lines[1]["k"], "info");
  EXPECT_EQ(lines[3]["t"], 3);
}

TEST_F(DebugSessionsTest, CreatesNoFileWithoutValidLines) {
  const auto result = debug_sessions::append(dir, "empty", "nothing\n{\"k\":\"h\"}", "Switch", 1);
  EXPECT_EQ(result.kept, 0u);
  EXPECT_EQ(result.dropped, 2u);
  EXPECT_FALSE(fs::exists(dir / "empty.jsonl"));
}

TEST_F(DebugSessionsTest, DropsLinesPastTheSessionLimit) {
  const auto file = dir / "full.jsonl";
  std::ofstream(file) << "{\"t\":1,\"k\":\"info\"}\n";
  fs::resize_file(file, debug_sessions::max_session_size - debug_sessions::stream_reserve - 30);

  const auto result = debug_sessions::append(dir, "full", "{\"t\":2,\"k\":\"s\",\"rx_fps\":60,\"dec_fps\":60}\n{\"t\":3,\"k\":\"s\"}\n", "Switch", 1);
  EXPECT_EQ(result.kept, 1u);
  EXPECT_EQ(result.dropped, 1u);
  EXPECT_LE(fs::file_size(file), debug_sessions::max_session_size - debug_sessions::stream_reserve);
}

TEST_F(DebugSessionsTest, AFullSessionStillKeepsHowItsStreamsEnded) {
  const auto file = dir / "full.jsonl";
  std::ofstream(file) << "{\"t\":1,\"k\":\"e\",\"ev\":\"stream_start\"}\n";
  fs::resize_file(file, debug_sessions::max_session_size - debug_sessions::stream_reserve);
  std::ofstream(file, std::ios::app) << "\n";

  const auto result = debug_sessions::append(dir, "full", "{\"t\":2,\"k\":\"s\"}\n{\"t\":3,\"k\":\"e\",\"ev\":\"mark\"}\n{\"t\":4,\"k\":\"e\",\"ev\":\"stream_end\"}\n", "Switch", 1);
  EXPECT_EQ(result.kept, 1u);
  EXPECT_EQ(result.dropped, 2u);
  EXPECT_LE(fs::file_size(file), debug_sessions::max_session_size);

  fs::last_write_time(file, fs::file_time_type::clock::now() - 1min);
  const auto sessions = debug_sessions::list(dir);
  ASSERT_EQ(sessions.size(), 1u);
  EXPECT_FALSE(sessions[0]["unclosed"]);
}

TEST_F(DebugSessionsTest, RemovesTheOldestSessionsPastTheTotalLimit) {
  const auto now = fs::file_time_type::clock::now();
  for (int i = 0; i < 10; ++i) {
    const auto file = dir / ("old-" + std::to_string(i) + ".jsonl");
    std::ofstream(file) << "{\"t\":1,\"k\":\"info\"}\n";
    fs::resize_file(file, debug_sessions::max_session_size - 1000);
    fs::last_write_time(file, now - std::chrono::hours(20 - i));
  }

  debug_sessions::append(dir, "new", std::string("{\"t\":1,\"k\":\"s\",\"pad\":\"") + std::string(2 * 1024 * 1024, 'x') + "\"}\n", "Switch", 1);

  EXPECT_FALSE(fs::exists(dir / "old-0.jsonl"));
  EXPECT_TRUE(fs::exists(dir / "old-1.jsonl"));
  EXPECT_TRUE(fs::exists(dir / "new.jsonl"));
}

TEST_F(DebugSessionsTest, ListsSessionsWithClientAndTimes) {
  debug_sessions::append(dir, "20261205-101010-a1b2", "{\"t\":1000,\"k\":\"info\",\"client\":\"Console\"}\n{\"t\":61000,\"k\":\"s\"}\n", "", 900);
  std::ofstream(dir / "bad.name.jsonl") << "{}\n";

  const auto sessions = debug_sessions::list(dir);
  ASSERT_EQ(sessions.size(), 1u);
  EXPECT_EQ(sessions[0]["id"], "20261205-101010-a1b2");
  EXPECT_EQ(sessions[0]["client"], "Console");
  EXPECT_EQ(sessions[0]["start"], 1000);
  EXPECT_EQ(sessions[0]["end"], 61000);
  EXPECT_EQ(sessions[0]["size"], fs::file_size(dir / "20261205-101010-a1b2.jsonl"));
}

TEST_F(DebugSessionsTest, ListsSessionsSentLateByTheirOwnStart) {
  debug_sessions::append(dir, "new", "{\"t\":5000,\"k\":\"s\"}\n", "", 5000);
  debug_sessions::append(dir, "old", "{\"t\":1000,\"k\":\"s\"}\n", "", 9000);

  const auto sessions = debug_sessions::list(dir);
  ASSERT_EQ(sessions.size(), 2u);
  EXPECT_EQ(sessions[0]["id"], "new");
  EXPECT_EQ(sessions[1]["id"], "old");
  EXPECT_EQ(sessions[1]["start"], 1000);
}

TEST_F(DebugSessionsTest, ListsSessionsWithoutTimesByTheirNameOrFileTime) {
  std::ofstream(dir / "runner-20261205-101010-pcsx-rearmed.jsonl") << "{\"k\":\"info\",\"core\":\"pcsx-rearmed\"}\n{\"t\":0,\"k\":\"r\"}\n";
  std::ofstream(dir / "untimed.jsonl") << "{\"k\":\"info\"}\n";
  const auto modified = fs::file_time_type::clock::now() - 1h;
  fs::last_write_time(dir / "untimed.jsonl", modified);

  std::tm named {};
  named.tm_year = 2026 - 1900;
  named.tm_mon = 11;
  named.tm_mday = 5;
  named.tm_hour = 10;
  named.tm_min = 10;
  named.tm_sec = 10;
  named.tm_isdst = -1;
  const auto named_ms = static_cast<std::int64_t>(std::mktime(&named)) * 1000;
  const auto modified_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::clock_cast<std::chrono::system_clock>(modified).time_since_epoch()).count();

  const auto sessions = debug_sessions::list(dir);
  ASSERT_EQ(sessions.size(), 2u);
  for (const auto &session : sessions) {
    if (session["id"] == "untimed") {
      EXPECT_NEAR(session["start"].get<double>(), modified_ms, 1000);
    } else {
      EXPECT_EQ(session["start"], named_ms);
    }
    EXPECT_TRUE(session["end"].is_null());
  }
}

TEST_F(DebugSessionsTest, ListsSessionsThatEndedWithoutClosingOnceTheyStopReceiving) {
  const auto config_file = config::sunshine.config_file;
  config::sunshine.config_file = (dir / "sunshine.conf").string();
  const auto debug_dir = debug_sessions::directory();
  const auto before = std::chrono::steady_clock::now();
  debug_sessions::receive("posting", "{\"t\":1,\"k\":\"e\",\"ev\":\"stream_start\"}\n", "Switch");
  config::sunshine.config_file = config_file;
  debug_sessions::append(debug_dir, "crashed", "{\"t\":1,\"k\":\"e\",\"ev\":\"stream_start\"}\n{\"t\":2,\"k\":\"s\"}\n", "", 1);
  debug_sessions::append(debug_dir, "closed", "{\"t\":1,\"k\":\"e\",\"ev\": \"stream_start\"}\n{\"t\":2,\"k\":\"e\",\"ev\": \"stream_end\"}\n", "", 1);
  debug_sessions::append(debug_dir, "no-stream", "{\"t\":1,\"k\":\"s\"}\n", "", 1);

  const auto unclosed = [&debug_dir](const std::string &id) {
    for (const auto &session : debug_sessions::list(debug_dir)) {
      if (session["id"] == id) {
        return session["unclosed"].get<bool>();
      }
    }
    throw std::runtime_error("missing session");
  };
  EXPECT_TRUE(debug_sessions::receiving("posting"));
  EXPECT_FALSE(unclosed("posting"));
  EXPECT_FALSE(debug_sessions::receiving("posting", std::chrono::steady_clock::now() + 31s));
  EXPECT_FALSE(debug_sessions::receiving("posting", before - 1h));
  EXPECT_FALSE(debug_sessions::receiving("crashed"));
  EXPECT_TRUE(unclosed("crashed"));
  EXPECT_FALSE(unclosed("closed"));
  EXPECT_FALSE(unclosed("no-stream"));
}

TEST_F(DebugSessionsTest, ListReadsOnlyWhatWasAddedToAFile) {
  const auto file = dir / "growing.jsonl";
  const auto add = [&file](const std::string &text) {
    std::ofstream(file, std::ios::binary | std::ios::app) << text;
  };
  const auto rewrite = [&file](const std::string &from, const std::string &to) {
    auto text = file_handler::read_file(file.string().c_str());
    text.replace(text.find(from), from.size(), to);
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
  };
  const auto listed = [this]() {
    return debug_sessions::list(dir)[0]["unclosed"].get<bool>();
  };
  const auto full_read = [&file]() {
    return debug_sessions::summarize(debug_sessions::parse_lines(file_handler::read_file(file.string().c_str())), "growing")["unclosed"].get<bool>();
  };

  add("{\"t\":1,\"k\":\"e\",\"ev\":\"stream_start\"}\n");
  EXPECT_TRUE(listed());
  EXPECT_EQ(listed(), full_read());
  add("{\"t\":2,\"k\":\"e\",\"ev\":\"stream_e");
  EXPECT_TRUE(listed());
  EXPECT_EQ(listed(), full_read());
  add("nd\"}\n");
  EXPECT_FALSE(listed());
  EXPECT_EQ(listed(), full_read());

  // Only what was added is read: a change before it is not seen.
  rewrite("stream_end", "stream_eNd");
  add("{\"t\":3,\"k\":\"s\"}\n");
  EXPECT_FALSE(listed());
  EXPECT_TRUE(full_read());

  // A file that got smaller, or older, is read again from the start.
  std::ofstream(file, std::ios::binary | std::ios::trunc) << "{\"t\":1,\"k\":\"e\",\"ev\":\"stream_start\"}\n";
  EXPECT_TRUE(listed());
  EXPECT_EQ(listed(), full_read());
  const auto written = fs::last_write_time(file);
  rewrite("stream_start", "stream_sTart");
  add("{\"t\":5,\"k\":\"e\",\"ev\":\"mark\"}\n");
  fs::last_write_time(file, written - 1h);
  EXPECT_FALSE(listed());
  EXPECT_EQ(listed(), full_read());

  // Smaller but still past the complete lines read: also from the start.
  const std::string start = "{\"t\":1,\"k\":\"e\",\"ev\":\"stream_start\"}\n";
  const std::string closed = start + "{\"t\":2,\"k\":\"e\",\"ev\":\"stream_end\"}\n";
  std::ofstream(file, std::ios::binary | std::ios::trunc) << closed << "{\"t\":3,\"k\":\"s\",\"pad\":\"" << std::string(40, 'x');
  EXPECT_FALSE(listed());
  const std::string open = start + "{\"t\":3,\"k\":\"s\",\"pad\":\"" + std::string(closed.size() + 10 - start.size(), 'x') + "\"}\n";
  std::ofstream(file, std::ios::binary | std::ios::trunc) << open;
  EXPECT_TRUE(listed());
  EXPECT_EQ(listed(), full_read());
}

TEST_F(DebugSessionsTest, DeletedSessionsStayDeleted) {
  const auto config_file = config::sunshine.config_file;
  config::sunshine.config_file = (dir / "sunshine.conf").string();
  const auto file = debug_sessions::directory() / "gone.jsonl";

  debug_sessions::receive("gone", "{\"t\":1,\"k\":\"s\"}\n", "Switch");
  EXPECT_TRUE(debug_sessions::remove("gone"));
  EXPECT_EQ(debug_sessions::receive("gone", "{\"t\":2,\"k\":\"s\"}\n", "Switch").kept, 0u);
  config::sunshine.config_file = config_file;

  EXPECT_FALSE(fs::exists(file));
}

TEST_F(DebugSessionsTest, RecorderAddsHostSamplesToActiveSessions) {
  const auto config_file = config::sunshine.config_file;
  config::sunshine.config_file = (dir / "sunshine.conf").string();
  const auto debug_dir = debug_sessions::directory();

  const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
  debug_sessions::receive("live", std::format("{{\"t\":{},\"k\":\"s\"}}\n", now), "Switch");
  debug_sessions::receive("sent-later", "{\"t\":1,\"k\":\"s\"}\n", "Switch");
  {
    auto recorder = debug_sessions::start_recorder();
    for (int i = 0; i < 25; ++i) {
      const auto now = std::chrono::steady_clock::now();
      debug_sessions::record_encode(now - 4ms, now, now + 2ms);
      debug_sessions::record_sent();
      std::this_thread::sleep_for(100ms);
    }
  }
  config::sunshine.config_file = config_file;

  EXPECT_EQ(debug_sessions::parse_lines(file_handler::read_file((debug_dir / "sent-later.jsonl").string().c_str())).size(), 2u);

  const auto lines = debug_sessions::parse_lines(file_handler::read_file((debug_dir / "live.jsonl").string().c_str()));
  // The first host sample may also count frames encoded before the test.
  ASSERT_GE(lines.size(), 4u);
  const auto &host = lines.back();
  EXPECT_EQ(host["k"], "h");
  EXPECT_GT(host["cap_fps"].get<double>(), 0);
  EXPECT_GT(host["sent_fps"].get<double>(), 0);
  EXPECT_NEAR(host["cap_ms"].get<double>(), 4, 0.5);
  EXPECT_NEAR(host["enc_ms"].get<double>(), 2, 0.5);
  EXPECT_TRUE(host["game_fps"].is_null());
  EXPECT_TRUE(host.contains("gpu_pct"));
}

TEST(DebugSessions, ParsesLinesSkippingBrokenOnes) {
  const auto lines = debug_sessions::parse_lines("{\"t\":1,\"k\":\"s\"}\n{\"t\":2,\n[1]\n{\"t\":3,\"k\":\"e\"}");
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[1]["t"], 3);
}

TEST(DebugSessions, SummaryFindsWorstMomentsAndWhatChanged) {
  json lines = json::array();
  lines.push_back({{"t", 0}, {"k", "info"}});
  for (std::int64_t t = 1000; t <= 60000; t += 1000) {
    const bool docked = t >= 28000;
    double total_ms = 40;
    double shown_fps = 60;
    double loss_pct = 0;
    if (t == 30000) {
      total_ms = 120;
    }
    if (t == 31000) {
      total_ms = 110;  // Too close to the worst one to be listed again.
    }
    if (t == 50000) {
      total_ms = 80;
      shown_fps = 31;
      loss_pct = 12;
    }
    lines.push_back(sample(t, total_ms, shown_fps, loss_pct, docked));
    lines.push_back({{"t", t + 10}, {"k", "h"}, {"enc_ms", t == 30000 ? 12.0 : 3.0}});
  }
  lines.push_back({{"t", 29500}, {"k", "e"}, {"ev", "docked"}});
  lines.push_back({{"t", 31000}, {"k", "e"}, {"ev", "mark"}, {"msg", "stutter"}});

  const auto summary = debug_sessions::summarize(lines, "test");
  EXPECT_EQ(summary["duration_s"], 59);  // the line at t 0 has no time
  EXPECT_EQ(summary["samples"], 60);
  EXPECT_EQ(summary["events"], 2);
  EXPECT_EQ(summary["marks"], 1);
  EXPECT_EQ(summary["net_lost"], 2);

  const auto &worst = summary["worst"];
  ASSERT_GE(worst.size(), 3u);
  EXPECT_EQ(worst[0]["field"], "total_ms");
  EXPECT_EQ(worst[0]["t"], 30000);
  EXPECT_EQ(worst[0]["value"], 120);
  EXPECT_EQ(worst[1]["field"], "total_ms");
  EXPECT_EQ(worst[1]["t"], 50000);

  const auto &changes = worst[0]["changes"];
  const auto has = [&changes](const json &change) {
    return std::find(changes.begin(), changes.end(), change) != changes.end();
  };
  EXPECT_TRUE(has({{"event", "docked"}, {"msg", ""}, {"t", 29500}}));
  EXPECT_TRUE(has({{"event", "mark"}, {"msg", "stutter"}, {"t", 31000}}));
  EXPECT_TRUE(has({{"field", "docked"}, {"from", false}, {"to", true}}));
  EXPECT_TRUE(has({{"field", "enc_ms"}, {"from", 3.0}, {"to", 12.0}}));
  EXPECT_EQ(std::count_if(changes.begin(), changes.end(), [](const json &change) {
              return change.value("field", "") == "net";
            }),
            0);

  const auto lowest_fps = std::find_if(worst.begin(), worst.end(), [](const json &moment) {
    return moment["field"] == "shown_fps";
  });
  ASSERT_NE(lowest_fps, worst.end());
  EXPECT_EQ((*lowest_fps)["t"], 50000);
  const auto loss = std::find_if(worst.begin(), worst.end(), [](const json &moment) {
    return moment["field"] == "loss_pct";
  });
  ASSERT_NE(loss, worst.end());
  EXPECT_EQ((*loss)["value"], 12);
  EXPECT_EQ(std::count_if(worst.begin(), worst.end(), [](const json &moment) {
              return moment["field"] == "loss_pct";
            }),
            1);
}

TEST(DebugSessions, SummarySkipsStreamEdgesAndOutsideStreams) {
  json lines = json::array();
  lines.push_back({{"t", 0}, {"k", "e"}, {"ev", "stream_start"}});
  for (std::int64_t t = 1000; t <= 20000; t += 1000) {
    json line = sample(t, 40, 60, 0, false);
    if (t == 1000) {
      line["shown_fps"] = 0;
      line["total_ms"] = 300;
    }
    if (t == 8000 || t == 9000 || t == 17000) {
      line["total_ms"] = 143.6;
      line["gap_ms"] = 95;
    }
    if (t == 12000) {
      line["shown_fps"] = 45;
      line["gap_ms"] = 180;
    }
    if (t == 19000) {
      line["total_ms"] = 250;
    }
    lines.push_back(line);
  }
  lines.push_back({{"t", 20500}, {"k", "e"}, {"ev", "stream_end"}});
  for (std::int64_t t = 21000; t <= 24000; t += 1000) {
    lines.push_back(sample(t, 999, 1, 0, false));
  }
  lines.push_back({{"t", 25000}, {"k", "e"}, {"ev", "stream_start"}});
  for (std::int64_t t = 26000; t <= 45000; t += 1000) {
    json line = sample(t, t == 35000 ? 143.6 : 40, 60, 0, false);
    if (t == 27000 || t == 43000) {
      line["total_ms"] = 200;
    }
    lines.push_back(line);
  }

  const auto summary = debug_sessions::summarize(lines, "test");
  EXPECT_TRUE(summary["unclosed"]);
  const auto &worst = summary["worst"];
  const auto moments = [&worst](const char *field) {
    std::vector<json> found;
    std::copy_if(worst.begin(), worst.end(), std::back_inserter(found), [field](const json &moment) {
      return moment["field"] == field;
    });
    return found;
  };

  const auto total = moments("total_ms");
  ASSERT_EQ(total.size(), 2u);
  EXPECT_EQ(total[0]["t"], 8000);
  EXPECT_EQ(total[0]["value"], 143.6);
  EXPECT_EQ(total[0]["gap_ms"], 95);
  EXPECT_EQ(total[1]["t"], 35000);
  EXPECT_EQ(total[1]["value"], 143.6);
  EXPECT_FALSE(total[1].contains("gap_ms"));

  const auto fps = moments("shown_fps");
  ASSERT_FALSE(fps.empty());
  EXPECT_EQ(fps[0]["t"], 12000);
  EXPECT_EQ(fps[0]["value"], 45);

  const auto gap = moments("gap_ms");
  ASSERT_EQ(gap.size(), 1u);
  EXPECT_EQ(gap[0]["value"], 180);
}

TEST(DebugSessions, SummarySkipsExactlyThreeSecondsAtBothEdges) {
  const json lines = {
    {{"t", 0}, {"k", "e"}, {"ev", "stream_start"}},
    sample(3000, 500, 60, 0, false),
    sample(3001, 400, 60, 0, false),
    sample(6999, 300, 60, 0, false),
    sample(7000, 600, 60, 0, false),
    {{"t", 10000}, {"k", "e"}, {"ev", "stream_end"}},
  };
  const auto worst = debug_sessions::summarize(lines, "test")["worst"];
  ASSERT_FALSE(worst.empty());
  EXPECT_EQ(worst[0]["field"], "total_ms");
  EXPECT_EQ(worst[0]["t"], 3001);
  for (const auto &moment : worst) {
    EXPECT_NE(moment["t"], 3000);
    EXPECT_NE(moment["t"], 7000);
  }
}

TEST(DebugSessions, SummaryOfAClosedStream) {
  const json lines = {
    {{"t", 0}, {"k", "e"}, {"ev", "stream_start"}},
    {{"t", 1000}, {"k", "e"}, {"ev", "stream_end"}},
    {{"t", 2000}, {"k", "e"}, {"ev", "mark"}},
  };
  EXPECT_FALSE(debug_sessions::summarize(lines, "test")["unclosed"]);
}

TEST(DebugSessions, SummaryOfAnEmptySession) {
  const auto summary = debug_sessions::summarize(json::array(), "test");
  EXPECT_EQ(summary["duration_s"], 0);
  EXPECT_TRUE(summary["avg_total_ms"].is_null());
  EXPECT_TRUE(summary["worst"].empty());
}
