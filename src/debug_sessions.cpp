/**
 * @file src/debug_sessions.cpp
 * @brief Definitions for the debug sessions recorded from Equinox clients.
 */
// standard includes
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <ctime>
#include <fstream>
#include <map>
#include <mutex>
#include <set>

// local includes
#include "config.h"
#include "debug_sessions.h"
#include "logging.h"
#include "platform/common.h"

// platform includes (after the local ones: boost.asio must see winsock2.h first)
#ifdef _WIN32
  #include <windows.h>
#endif

using namespace std::literals;
namespace fs = std::filesystem;

namespace debug_sessions {
  namespace {
    using json = nlohmann::json;

    std::mutex files_mutex;  // Session files, the active sessions and the deleted ones.
    std::map<std::string, std::chrono::steady_clock::time_point, std::less<>> active;
    std::set<std::string, std::less<>> deleted;  // A console still streaming would bring them back.
    std::map<std::string, std::chrono::steady_clock::time_point, std::less<>> received;  // Last post of each session.

    struct counters_t {
      std::atomic<std::uint64_t> captured;
      std::atomic<std::uint64_t> encoded;
      std::atomic<std::uint64_t> sent;
      std::atomic<std::uint64_t> cap_us;
      std::atomic<std::uint64_t> enc_us;
    } counters;

    std::int64_t unix_ms() {
      return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::string dump(const json &value) {
      return value.dump(-1, ' ', false, json::error_handler_t::replace);
    }

    fs::path session_file(const fs::path &dir, std::string_view session) {
      return dir / (std::string(session) + ".jsonl");
    }

    bool client_line(const json &value) {
      if (!value.is_object()) {
        return false;
      }
      const auto kind = value.find("k");
      const auto text_or_missing = [&value](const char *key) {
        const auto field = value.find(key);
        return field == value.end() || field->is_string();
      };
      return kind != value.end() && kind->is_string() && *kind != "h" && text_or_missing("ev") && text_or_missing("msg");
    }

    std::uintmax_t size_of(const fs::path &file) {
      std::error_code ec;
      const auto size = fs::file_size(file, ec);
      return ec ? 0 : size;
    }

    /**
     * @brief Remove the oldest session files, except `keep`, until all fit in max_total_size.
     */
    void trim_total(const fs::path &dir, const fs::path &keep) {
      struct entry_t {
        fs::file_time_type time;
        fs::path path;
        std::uintmax_t size;
      };

      std::vector<entry_t> files;
      std::uintmax_t total = 0;
      std::error_code ec;
      for (const auto &entry : fs::directory_iterator(dir, ec)) {
        if (entry.path().extension() != ".jsonl" || !entry.is_regular_file(ec)) {
          continue;
        }
        files.push_back({entry.last_write_time(ec), entry.path(), size_of(entry.path())});
        total += files.back().size;
      }

      std::ranges::sort(files, {}, &entry_t::time);
      for (const auto &file : files) {
        if (total <= max_total_size) {
          break;
        }
        if (file.path == keep || !fs::remove(file.path, ec)) {
          continue;
        }
        BOOST_LOG(info) << "Debug sessions: removed "sv << file.path.filename().string() << " to stay under the size limit"sv;
        total -= file.size;
      }
    }

    void write(const fs::path &dir, const fs::path &file, const std::string &out) {
      std::ofstream(file, std::ios::binary | std::ios::app) << out;
      trim_total(dir, file);
    }

    double rounded(double value) {
      return std::round(value * 10) / 10;
    }

    json optional_json(std::optional<double> value) {
      return value ? json(*value) : json(nullptr);
    }

#ifdef _WIN32
    /**
     * @brief NVIDIA Management Library, loaded only when the driver installed it.
     */
    class nvml_t {
    public:
      std::optional<double> gpu_pct;
      std::optional<double> enc_pct;

      void sample() {
        gpu_pct.reset();
        enc_pct.reset();
        if (!load()) {
          return;
        }
        std::array<unsigned int, 2> utilization {};  // nvmlUtilization_t: gpu, memory
        if (get_utilization(device, utilization.data()) == 0) {
          gpu_pct = utilization[0];
        }
        unsigned int encoder = 0;
        unsigned int period = 0;
        if (get_encoder(device, &encoder, &period) == 0) {
          enc_pct = encoder;
        }
      }

    private:
      bool tried = false;
      void *device = nullptr;
      int (*get_utilization)(void *, unsigned int *) = nullptr;
      int (*get_encoder)(void *, unsigned int *, unsigned int *) = nullptr;

      bool load() {
        if (tried) {
          return device != nullptr;
        }
        tried = true;
        const auto dll = LoadLibraryExA("nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) {
          return false;
        }
        const auto init = reinterpret_cast<int (*)()>(GetProcAddress(dll, "nvmlInit_v2"));
        const auto get_handle = reinterpret_cast<int (*)(unsigned int, void **)>(GetProcAddress(dll, "nvmlDeviceGetHandleByIndex_v2"));
        get_utilization = reinterpret_cast<decltype(get_utilization)>(GetProcAddress(dll, "nvmlDeviceGetUtilizationRates"));
        get_encoder = reinterpret_cast<decltype(get_encoder)>(GetProcAddress(dll, "nvmlDeviceGetEncoderUtilization"));
        if (!init || !get_handle || !get_utilization || !get_encoder || init() != 0 || get_handle(0, &device) != 0) {
          device = nullptr;
          FreeLibrary(dll);
          return false;
        }
        BOOST_LOG(info) << "Debug sessions: reading GPU use from NVML"sv;
        return true;
      }
    };
#else
    /**
     * @brief GPU use is only read through NVML on Windows.
     */
    struct nvml_t {
      std::optional<double> gpu_pct;
      std::optional<double> enc_pct;

      void sample() {
        // Not read on this platform.
      }
    };
#endif

    json host_sample(double seconds, nvml_t &nvml) {
      const auto captured = counters.captured.exchange(0, std::memory_order_relaxed);
      const auto encoded = counters.encoded.exchange(0, std::memory_order_relaxed);
      const auto sent = counters.sent.exchange(0, std::memory_order_relaxed);
      const auto cap_us = counters.cap_us.exchange(0, std::memory_order_relaxed);
      const auto enc_us = counters.enc_us.exchange(0, std::memory_order_relaxed);
      nvml.sample();

      return {
        {"t", unix_ms()},
        {"k", "h"},
        {"cap_ms", captured ? json(rounded(cap_us / 1000.0 / captured)) : json(nullptr)},
        {"enc_ms", encoded ? json(rounded(enc_us / 1000.0 / encoded)) : json(nullptr)},
        {"cap_fps", rounded(captured / seconds)},
        {"sent_fps", rounded(sent / seconds)},
        {"gpu_pct", optional_json(nvml.gpu_pct)},
        {"enc_pct", optional_json(nvml.enc_pct)},
        {"game_fps", nullptr},
      };
    }

    void record(std::stop_token stop) {
      platf::set_thread_name("debug_sessions");
      nvml_t nvml;
      std::mutex wait_mutex;
      std::condition_variable_any wake;
      auto last = std::chrono::steady_clock::now();
      while (true) {
        {
          std::unique_lock lock {wait_mutex};
          wake.wait_for(lock, stop, 1s, [] {
            return false;
          });
          if (stop.stop_requested()) {
            return;
          }
        }

        const auto now = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(now - last).count();
        last = now;

        std::vector<std::string> sessions;
        {
          std::scoped_lock lock {files_mutex};
          std::erase_if(active, [&now](const auto &entry) {
            return now - entry.second > 10s;
          });
          for (const auto &[session, time] : active) {
            sessions.push_back(session);
          }
        }
        if (sessions.empty()) {
          for (auto *counter : {&counters.captured, &counters.encoded, &counters.sent, &counters.cap_us, &counters.enc_us}) {
            counter->store(0, std::memory_order_relaxed);
          }
          continue;
        }

        const auto line = dump(host_sample(seconds, nvml)) + '\n';
        const auto dir = directory();
        std::scoped_lock lock {files_mutex};
        for (const auto &session : sessions) {
          const auto file = session_file(dir, session);
          const auto size = size_of(file);
          // A session deleted from the web UI is not created again by the host.
          if (size > 0 && size + line.size() <= max_session_size - stream_reserve) {
            write(dir, file, line);
          }
        }
      }
    }

    void add_changes(json &changes, const json &before, const json &after, std::initializer_list<const char *> fields, bool big_only) {
      for (const auto *field : fields) {
        if (!before.contains(field) || !after.contains(field) || before[field].is_null() || after[field].is_null() || before[field] == after[field]) {
          continue;
        }
        if (big_only && before[field].is_number() && after[field].is_number()) {
          const auto from = before[field].get<double>();
          const auto to = after[field].get<double>();
          if (std::abs(to - from) < std::max(1.0, std::abs(from) / 2)) {
            continue;
          }
        }
        changes.push_back({{"field", field}, {"from", before[field]}, {"to", after[field]}});
      }
    }

    /**
     * @brief Latest line of `lines` at or before `t`, or null.
     */
    const json *at_or_before(const std::vector<const json *> &lines, std::int64_t t) {
      const json *found = nullptr;
      for (const auto *line : lines) {
        if ((*line)["t"].get<std::int64_t>() > t) {
          break;
        }
        found = line;
      }
      return found;
    }

    json changes_at(std::int64_t t, const std::vector<const json *> &samples, const std::vector<const json *> &host, const std::vector<const json *> &events) {
      json changes = json::array();
      for (const auto *event : events) {
        if (std::abs((*event)["t"].get<std::int64_t>() - t) <= 10000) {
          changes.push_back({{"event", event->value("ev", "")}, {"msg", event->value("msg", "")}, {"t", (*event)["t"]}});
        }
      }

      const auto *now = at_or_before(samples, t);
      const auto *before = at_or_before(samples, t - 10000);
      if (now && before && now != before) {
        add_changes(changes, *before, *now, {"docked", "charging", "net", "wifi_bars", "ts_path", "w", "h", "fps", "codec", "kbps_ask", "cpu_mhz", "gpu_mhz", "emc_mhz", "dec_mhz"}, false);
        add_changes(changes, *before, *now, {"rtt_ms", "temp_c"}, true);
      }
      const auto *host_now = at_or_before(host, t + 1000);
      const auto *host_before = at_or_before(host, t - 10000);
      if (host_now && host_before && host_now != host_before) {
        add_changes(changes, *host_before, *host_now, {"cap_ms", "enc_ms", "cap_fps", "gpu_pct", "enc_pct"}, true);
      }
      return changes;
    }

    std::int64_t time_of(const json *line) {
      return (*line)["t"].get<std::int64_t>();
    }

    /**
     * @brief True when a stream_start is followed by another stream_start or by the end, without a stream_end.
     */
    bool unclosed(const std::vector<const json *> &events) {
      bool open = false;
      for (const auto *event : events) {
        const auto ev = event->value("ev", "");
        if (ev == "stream_start" && open) {
          return true;
        }
        if (ev == "stream_start" || ev == "stream_end") {
          open = ev == "stream_start";
        }
      }
      return open;
    }

    bool ended_without_closing(const std::vector<const json *> &events, std::string_view session) {
      return unclosed(events) && !receiving(session);
    }

    /**
     * @brief Samples of a stream away from its edges: neither within 3 seconds after its stream_start nor within
     * 3 seconds before its stream_end (or its last sample when it has none). Samples outside a stream are left out;
     * a session without any stream_start (an older client) counts as one stream from its first sample.
     */
    std::vector<const json *> steady_samples(const std::vector<const json *> &samples, const std::vector<const json *> &events) {
      const bool streams = std::ranges::any_of(events, [](const json *event) {
        return event->value("ev", "") == "stream_start";
      });
      std::vector<const json *> steady;
      std::vector<const json *> segment;
      std::optional<std::int64_t> start;
      const auto close = [&](std::optional<std::int64_t> end) {
        if (segment.empty() || (streams && !start)) {
          segment.clear();
          return;
        }
        const auto from = start.value_or(time_of(segment.front()));
        const auto to = end.value_or(time_of(segment.back()));
        for (const auto *sample : segment) {
          if (time_of(sample) - from > 3000 && to - time_of(sample) > 3000) {
            steady.push_back(sample);
          }
        }
        segment.clear();
      };

      auto event = events.begin();
      const auto boundary = [&event]() {
        const auto ev = (*event)->value("ev", "");
        return ev == "stream_start" || ev == "stream_end" ? ev : ""s;
      };
      for (const auto *sample : samples) {
        for (; event != events.end() && time_of(*event) <= time_of(sample); ++event) {
          const auto ev = boundary();
          if (!ev.empty()) {
            close(ev == "stream_end" ? std::optional {time_of(*event)} : std::nullopt);
            start = ev == "stream_start" ? std::optional {time_of(*event)} : std::nullopt;
          }
        }
        segment.push_back(sample);
      }
      for (; event != events.end() && boundary().empty(); ++event) {}
      close(event != events.end() && boundary() == "stream_end" ? std::optional {time_of(*event)} : std::nullopt);
      return steady;
    }

    void pick_worst(json &worst, const char *field, bool highest, const std::vector<const json *> &steady, const std::vector<const json *> &samples, const std::vector<const json *> &host, const std::vector<const json *> &events) {
      std::vector<const json *> candidates;
      for (const auto *sample : steady) {
        if (sample->contains(field) && (*sample)[field].is_number() && (!highest || (*sample)[field].get<double>() > 0)) {
          candidates.push_back(sample);
        }
      }
      std::ranges::stable_sort(candidates, [field, highest](const json *a, const json *b) {
        const auto x = (*a)[field].get<double>();
        const auto y = (*b)[field].get<double>();
        return highest ? x > y : x < y;
      });

      // Each picked moment with the times of the equal values joined to it; candidates of equal value come in time order.
      std::vector<std::pair<const json *, std::vector<std::int64_t>>> picked;
      for (const auto *sample : candidates) {
        const auto t = time_of(sample);
        const auto within_10s = [t](std::int64_t other) {
          return std::abs(other - t) < 10000;
        };
        if (const auto same = std::ranges::find_if(picked, [&](const auto &moment) {
              return (*moment.first)[field] == (*sample)[field] && std::ranges::any_of(moment.second, within_10s);
            });
            same != picked.end()) {
          same->second.push_back(t);
          continue;
        }
        if (std::ranges::any_of(picked, [&](const auto &moment) {
              return within_10s(time_of(moment.first));
            })) {
          continue;
        }
        picked.push_back({sample, {t}});
        json moment {{"field", field}, {"t", t}, {"value", (*sample)[field]}, {"changes", changes_at(t, samples, host, events)}};
        if (sample->contains("gap_ms") && (*sample)["gap_ms"].is_number()) {
          moment["gap_ms"] = (*sample)["gap_ms"];
        }
        worst.push_back(std::move(moment));
        if (picked.size() == 3) {
          break;
        }
      }
    }

    std::optional<double> average(const std::vector<const json *> &samples, const char *field) {
      double sum = 0;
      std::size_t count = 0;
      for (const auto *sample : samples) {
        if (sample->contains(field) && (*sample)[field].is_number()) {
          sum += (*sample)[field].get<double>();
          count++;
        }
      }
      return count ? std::optional {rounded(sum / count)} : std::nullopt;
    }

    /**
     * @brief Complete lines of a part of a file, parsed; the first and last may be cut and are then skipped.
     */
    std::vector<json> read_part(const fs::path &file, std::uintmax_t offset, std::size_t size) {
      std::ifstream in(file, std::ios::binary);
      std::string text(size, '\0');
      in.seekg(static_cast<std::streamoff>(offset));
      in.read(text.data(), static_cast<std::streamsize>(size));
      text.resize(static_cast<std::size_t>(in.gcount()));
      std::vector<json> lines;
      for (const auto &line : parse_lines(text)) {
        lines.push_back(line);
      }
      return lines;
    }

    bool timed(const json &line) {
      return line.contains("t") && line["t"].is_number_integer() && line["t"].get<std::int64_t>() > 0;
    }

    /**
     * @brief Unix time in milliseconds of a session id that starts with `YYYYMMDD-HHMMSS` (after `runner-` for a
     * runner), read as the PC's local time; the console's clock is set to the same zone.
     */
    std::optional<std::int64_t> time_of_id(const std::string &id) {
      const auto name = id.starts_with("runner-") ? id.substr(7) : id;
      const auto digits = [&](std::size_t from, std::size_t count) {
        return std::ranges::all_of(name.substr(from, count), [](unsigned char c) {
          return std::isdigit(c);
        });
      };
      if (name.size() < 15 || name[8] != '-' || !digits(0, 8) || !digits(9, 6)) {
        return std::nullopt;
      }
      const auto field = [&](std::size_t from, std::size_t count) {
        return std::stoi(name.substr(from, count));
      };
      std::tm tm {};
      tm.tm_year = field(0, 4) - 1900;
      tm.tm_mon = field(4, 2) - 1;
      tm.tm_mday = field(6, 2);
      tm.tm_hour = field(9, 2);
      tm.tm_min = field(11, 2);
      tm.tm_sec = field(13, 2);
      tm.tm_isdst = -1;
      const auto time = std::mktime(&tm);
      return time > 0 ? std::optional {static_cast<std::int64_t>(time) * 1000} : std::nullopt;
    }

    /**
     * @brief Session entry of list() without `unclosed`, from the first and last 16 KB of its file.
     * @details The start is the first client line with a time, else the time in the session id, else the host's first
     * line, else the file's modification time; never 0.
     */
    json read_session(const fs::path &file, const std::string &id, std::uintmax_t size, fs::file_time_type modified) {
      json session {{"id", id}, {"size", size}, {"client", nullptr}, {"start", nullptr}, {"end", nullptr}};
      // The client's first line tells when it started; the host's first line
      // only when the file was created, which is later for lines sent late.
      json created;
      for (const auto &line : read_part(file, 0, 16 * 1024)) {
        if (!timed(line)) {
          continue;
        }
        if (line.value("k", "") == "h") {
          if (created.is_null()) {
            created = line["t"];
          }
        } else if (session["start"].is_null()) {
          session["start"] = line["t"];
        }
        if (session["client"].is_null() && line.contains("client") && line["client"].is_string() && !line["client"].get<std::string>().empty()) {
          session["client"] = line["client"];
        }
      }
      const auto tail = std::min<std::uintmax_t>(size, 16 * 1024);
      for (const auto &line : read_part(file, size - tail, static_cast<std::size_t>(tail))) {
        if (timed(line)) {
          session["end"] = line["t"];
        }
      }
      if (session["start"].is_null()) {
        if (const auto named = time_of_id(id)) {
          session["start"] = *named;
        } else if (!created.is_null()) {
          session["start"] = created;
        } else if (const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::clock_cast<std::chrono::system_clock>(modified).time_since_epoch()).count(); ms > 0) {
          session["start"] = ms;
        }
      }
      return session;
    }

    /**
     * @brief Add the stream_start and stream_end events of the complete lines of a file from `offset` on to `events`,
     * kept by time, and move `offset` past the last complete line.
     */
    void read_stream_events(const fs::path &file, std::uintmax_t &offset, std::vector<json> &events) {
      std::ifstream in(file, std::ios::binary);
      in.seekg(static_cast<std::streamoff>(offset));
      for (std::string line; std::getline(in, line) && !in.eof();) {
        offset += line.size() + 1;
        if (line.find("\"stream_") == std::string::npos) {
          continue;
        }
        if (auto value = json::parse(line, nullptr, false); client_line(value) && value["k"] == "e" && value.contains("t") && value["t"].is_number_integer()) {
          events.push_back(std::move(value));
        }
      }
      std::ranges::stable_sort(events, {}, [](const json &event) {
        return event["t"].get<std::int64_t>();
      });
    }
  }  // namespace

  bool valid_session_id(std::string_view session) {
    if (session.empty() || session.size() > 64 || !std::ranges::all_of(session, [](unsigned char c) {
          return std::isalnum(c) || c == '-';
        })) {
      return false;
    }
    // Windows opens a device for these names whatever the extension.
    std::string upper(session);
    std::ranges::transform(upper, upper.begin(), [](unsigned char c) {
      return static_cast<char>(std::toupper(c));
    });
    static constexpr std::array devices {"CON"sv, "PRN"sv, "AUX"sv, "NUL"sv};
    const bool numbered = upper.size() == 4 && (upper.starts_with("COM") || upper.starts_with("LPT")) && std::isdigit(static_cast<unsigned char>(upper[3]));
    return !numbered && std::ranges::find(devices, upper) == devices.end();
  }

  bool valid_line(std::string_view line) {
    return client_line(json::parse(line, nullptr, false));
  }

  fs::path directory() {
    return fs::path(config::sunshine.config_file).parent_path() / "debug";
  }

  append_result_t append(const fs::path &dir, std::string_view session, std::string_view body, std::string_view client, std::int64_t now) {
    append_result_t result;
    std::error_code ec;
    fs::create_directories(dir, ec);
    const auto file = session_file(dir, session);
    const auto size = size_of(file);

    const auto header = size == 0 ? dump({{"t", now}, {"k", "h"}, {"client", std::string(client)}, {"solstice", PROJECT_VERSION}}) + '\n' : ""s;
    std::string out;
    while (!body.empty()) {
      const auto end = body.find('\n');
      auto line = body.substr(0, end);
      body.remove_prefix(end == std::string_view::npos ? body.size() : end + 1);
      while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) {
        line.remove_suffix(1);
      }
      if (line.empty()) {
        continue;
      }
      const auto value = json::parse(line, nullptr, false);
      const bool stream_event = client_line(value) && value["k"] == "e" && (value.value("ev", "") == "stream_start" || value.value("ev", "") == "stream_end");
      const auto limit = stream_event ? max_session_size : max_session_size - stream_reserve;
      if (!client_line(value) || size + header.size() + out.size() + line.size() + 1 > limit) {
        result.dropped++;
        continue;
      }
      if (const auto t = value.find("t"); t != value.end() && t->is_number_integer()) {
        result.latest = std::max(result.latest.value_or(t->get<std::int64_t>()), t->get<std::int64_t>());
      }
      out.append(line);
      out += '\n';
      result.kept++;
    }

    if (result.kept > 0) {
      write(dir, file, header + out);
    }
    return result;
  }

  append_result_t receive(std::string_view session, std::string_view body, std::string_view client) {
    std::scoped_lock lock {files_mutex};
    if (deleted.contains(session)) {
      return {};
    }
    const auto now = unix_ms();
    const auto result = append(directory(), session, body, client, now);
    const auto received_at = std::chrono::steady_clock::now();
    std::erase_if(received, [&received_at](const auto &entry) {
      return received_at - entry.second >= 30s;
    });
    if (result.kept + result.dropped > 0) {
      received.insert_or_assign(std::string(session), received_at);
    }
    // Lines kept on the console and sent later get no host samples.
    if (result.latest && std::abs(now - *result.latest) <= 60000) {
      active.insert_or_assign(std::string(session), std::chrono::steady_clock::now());
    }
    return result;
  }

  void record_encode(std::optional<std::chrono::steady_clock::time_point> captured, std::chrono::steady_clock::time_point encode_start, std::chrono::steady_clock::time_point encode_end) {
    using std::chrono::microseconds;
    counters.encoded.fetch_add(1, std::memory_order_relaxed);
    counters.enc_us.fetch_add(std::chrono::duration_cast<microseconds>(encode_end - encode_start).count(), std::memory_order_relaxed);
    if (captured && *captured <= encode_start) {
      counters.captured.fetch_add(1, std::memory_order_relaxed);
      counters.cap_us.fetch_add(std::chrono::duration_cast<microseconds>(encode_start - *captured).count(), std::memory_order_relaxed);
    }
  }

  void record_sent() {
    counters.sent.fetch_add(1, std::memory_order_relaxed);
  }

  bool remove(std::string_view session) {
    std::scoped_lock lock {files_mutex};
    std::error_code ec;
    if (!fs::remove(session_file(directory(), session), ec)) {
      return false;
    }
    if (const auto it = active.find(session); it != active.end()) {
      active.erase(it);
    }
    deleted.emplace(session);
    return true;
  }

  std::jthread start_recorder() {
    return std::jthread {record};
  }

  bool receiving(std::string_view session, std::chrono::steady_clock::time_point now) {
    std::scoped_lock lock {files_mutex};
    const auto it = received.find(session);
    return it != received.end() && now >= it->second && now - it->second < 30s;
  }

  json list(const fs::path &dir) {
    struct cached_t {
      fs::file_time_type time;
      std::uintmax_t size;
      std::uintmax_t offset;  ///< End of the complete lines read for stream events.
      json session;
      std::vector<json> stream_events;
    };

    static std::mutex cache_mutex;
    static std::map<std::string, cached_t> cache;  // A file that grew is read from where the last read stopped.
    std::scoped_lock cache_lock {cache_mutex};
    std::map<std::string, cached_t> seen;

    json sessions = json::array();
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
      const auto id = entry.path().stem().string();
      if (entry.path().extension() != ".jsonl" || !valid_session_id(id) || !entry.is_regular_file(ec)) {
        continue;
      }
      const auto size = size_of(entry.path());
      std::error_code time_ec;
      const auto time = entry.last_write_time(time_ec);
      const auto key = entry.path().string();
      cached_t cached {time, size, 0, nullptr, {}};
      if (const auto it = cache.find(key); !time_ec && it != cache.end() && time >= it->second.time && size >= it->second.size) {
        cached = std::move(it->second);
      }
      if (cached.session.is_null() || cached.time != time || cached.size != size) {
        cached.time = time;
        cached.size = size;
        cached.session = read_session(entry.path(), id, size, time);
        read_stream_events(entry.path(), cached.offset, cached.stream_events);
      }
      std::vector<const json *> events;
      for (const auto &event : cached.stream_events) {
        events.push_back(&event);
      }
      json session = cached.session;
      session["unclosed"] = ended_without_closing(events, id);
      sessions.push_back(std::move(session));
      if (!time_ec) {
        seen.insert_or_assign(key, std::move(cached));
      }
    }
    cache = std::move(seen);

    const auto start = [](const json &session) {
      return session["start"].is_number() ? session["start"].get<std::int64_t>() : 0;
    };
    std::sort(sessions.begin(), sessions.end(), [&](const json &a, const json &b) {
      return start(a) > start(b);
    });
    return sessions;
  }

  json parse_lines(std::string_view text) {
    json lines = json::array();
    while (!text.empty()) {
      const auto end = text.find('\n');
      auto value = json::parse(text.substr(0, end), nullptr, false);
      text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
      if (value.is_object()) {
        lines.push_back(std::move(value));
      }
    }
    return lines;
  }

  json summarize(const json &lines, std::string_view session) {
    std::vector<const json *> samples;
    std::vector<const json *> host;
    std::vector<const json *> events;
    std::optional<std::int64_t> first;
    std::optional<std::int64_t> last;
    for (const auto &line : lines) {
      if (!line.contains("t") || !line["t"].is_number_integer() || !line.contains("k")) {
        continue;
      }
      if (timed(line)) {
        const auto t = line["t"].get<std::int64_t>();
        first = std::min(first.value_or(t), t);
        last = std::max(last.value_or(t), t);
      }
      if (line["k"] == "s") {
        samples.push_back(&line);
      } else if (line["k"] == "h") {
        host.push_back(&line);
      } else if (line["k"] == "e") {
        events.push_back(&line);
      }
    }
    const auto by_time = [](const json *a, const json *b) {
      return (*a)["t"].get<std::int64_t>() < (*b)["t"].get<std::int64_t>();
    };
    std::ranges::stable_sort(samples, by_time);
    std::ranges::stable_sort(host, by_time);
    std::ranges::stable_sort(events, by_time);

    std::int64_t net_lost = 0;
    for (const auto *sample : samples) {
      if (sample->contains("net_lost") && (*sample)["net_lost"].is_number_integer()) {
        net_lost += (*sample)["net_lost"].get<std::int64_t>();
      }
    }

    const auto steady = steady_samples(samples, events);
    json worst = json::array();
    pick_worst(worst, "total_ms", true, steady, samples, host, events);
    pick_worst(worst, "shown_fps", false, steady, samples, host, events);
    pick_worst(worst, "gap_ms", true, steady, samples, host, events);
    pick_worst(worst, "loss_pct", true, steady, samples, host, events);

    return {
      {"duration_s", first ? (*last - *first) / 1000 : 0},
      {"samples", samples.size()},
      {"events", events.size()},
      {"marks", std::ranges::count_if(events, [](const json *event) {
         return event->value("ev", "") == "mark";
       })},
      {"net_lost", net_lost},
      {"avg_shown_fps", optional_json(average(samples, "shown_fps"))},
      {"avg_total_ms", optional_json(average(samples, "total_ms"))},
      {"avg_kbps_real", optional_json(average(samples, "kbps_real"))},
      {"avg_host_enc_ms", optional_json(average(host, "enc_ms"))},
      {"unclosed", ended_without_closing(events, session)},
      {"worst", std::move(worst)},
    };
  }
}  // namespace debug_sessions
