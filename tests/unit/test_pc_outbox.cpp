/**
 * @file tests/unit/test_pc_outbox.cpp
 * @brief Test src/pc_outbox.* functions.
 */
// test includes
#include "../tests_common.h"

// standard includes
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// local includes
#include <src/pc_outbox.h>

namespace fs = std::filesystem;
using namespace std::literals;

namespace {
  // SHA-256 of "abc".
  constexpr auto sha_abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"sv;

  class PcOutboxTest: public ::testing::Test {
  protected:
    fs::path dir;

    void SetUp() override {
      dir = fs::temp_directory_path() / "sunshine_test_pc_outbox";  // NOSONAR(cpp:S5443): safe for tests
      fs::remove_all(dir);
      fs::create_directories(dir / "pc");
    }

    void TearDown() override {
      std::error_code ec;
      fs::remove_all(dir, ec);
    }

    fs::path write(std::string_view name, std::string_view content) const {
      const auto file = dir / "pc" / name;
      std::ofstream out(file, std::ios::binary | std::ios::trunc);
      out << content;
      return file;
    }

    static std::vector<pc_outbox::console_t> consoles() {
      return pc_outbox::parse_consoles("snes\tSuper Nintendo\t.sfc,.smc,.zip\ngba\tGame Boy Advance\t.gba\n");
    }
  };
}  // namespace

TEST(PcOutboxNames, Packages) {
  EXPECT_TRUE(pc_outbox::is_package("Game.nsp"));
  EXPECT_TRUE(pc_outbox::is_package("GAME.NSZ"));
  EXPECT_FALSE(pc_outbox::is_package("game.xci"));
  EXPECT_FALSE(pc_outbox::is_package("nsp"));
}

TEST(PcOutboxNames, ParseConsoles) {
  const auto list = pc_outbox::parse_consoles("snes\tSuper Nintendo\t.SFC,.smc,bad,.a-b\r\nBad Slug\tX\t.x\nonly-two\tfields\n\ngba\tGBA\t\n");
  // "Bad Slug" and the line with two fields are skipped.
  ASSERT_EQ(list.size(), 2u);
  EXPECT_EQ(list[0].slug, "snes");
  EXPECT_EQ(list[0].name, "Super Nintendo");
  ASSERT_EQ(list[0].extensions.size(), 2u);
  EXPECT_EQ(list[0].extensions[0], ".sfc");
  EXPECT_EQ(list[0].extensions[1], ".smc");
  EXPECT_EQ(list[1].slug, "gba");
  EXPECT_TRUE(list[1].extensions.empty());
}

TEST(PcOutboxNames, GuessConsole) {
  const auto list = pc_outbox::parse_consoles("snes\tSNES\t.sfc,.zip\nnes\tNES\t.nes,.zip\nmd\tMD\t.md,.sfc\n");
  EXPECT_EQ(pc_outbox::guess_console(list, "Mario.NES"), "nes");
  EXPECT_EQ(pc_outbox::guess_console(list, "x.zip"), "");  // ambiguous on purpose
  EXPECT_EQ(pc_outbox::guess_console(list, "x.sfc"), "");  // two consoles take it
  EXPECT_EQ(pc_outbox::guess_console(list, "x.gba"), "");  // nobody takes it
  EXPECT_EQ(pc_outbox::guess_console(list, "noext"), "");
}

TEST_F(PcOutboxTest, AddRomGuessesAndHashes) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  queue.set_consoles("uuid-a", consoles());
  pc_outbox::item_t item;
  ASSERT_EQ(queue.add("uuid-a", write("Zelda.sfc", "abc"), "", item), pc_outbox::status_e::ok);
  EXPECT_EQ(item.kind, "rom");
  EXPECT_EQ(item.console, "snes");
  EXPECT_EQ(item.size, 3u);
  EXPECT_EQ(item.name, "Zelda.sfc");
  EXPECT_EQ(item.id.size(), 16u);
  // Hashed on its own thread.
  EXPECT_EQ(item.state, "preparing");
  EXPECT_TRUE(item.sha256.empty());
  queue.wait_prepared();
  const auto all = queue.all();
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].state, "queued");
  EXPECT_EQ(all[0].sha256, sha_abc);
  EXPECT_EQ(queue.pending("uuid-a").size(), 1u);
}

TEST_F(PcOutboxTest, PreparingItemsAreNotSent) {
  // What a run stopped while hashing left behind.
  {
    std::ofstream out(dir / "outbox.json", std::ios::binary);
    out << R"({"items":[{"id":"0123456789abcdef","client":"fp-a","file":"x","name":"g.gba","state":"preparing"}],"consoles":{}})";
  }
  pc_outbox::queue_t queue(dir / "outbox.json");
  EXPECT_TRUE(queue.pending("fp-a").empty());
  const auto all = queue.all();
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].state, "failed");
  EXPECT_FALSE(all[0].message.empty());
  std::string out;
  std::uint64_t total = 0;
  EXPECT_EQ(queue.read("fp-a", "0123456789abcdef", 0, 1, out, total), pc_outbox::status_e::not_found);
}

TEST_F(PcOutboxTest, NamesOfAtMost200Bytes) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  pc_outbox::item_t item;
  // Checked before the disk: a path this long may not even open on Windows.
  EXPECT_EQ(queue.add("fp-a", dir / "pc" / (std::string(197, 'n') + ".nsp"), "", item), pc_outbox::status_e::bad_request);
  EXPECT_EQ(queue.add("fp-a", dir / "pc" / (std::string(196, 'n') + ".nsp"), "", item), pc_outbox::status_e::not_found);
}

TEST_F(PcOutboxTest, AddAmbiguousNeedsConsole) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  queue.set_consoles("uuid-a", consoles());
  const auto file = write("game.zip", "abc");
  pc_outbox::item_t item;
  EXPECT_EQ(queue.add("uuid-a", file, "", item), pc_outbox::status_e::ambiguous);
  EXPECT_EQ(queue.add("uuid-a", file, "Bad Slug", item), pc_outbox::status_e::bad_request);
  ASSERT_EQ(queue.add("uuid-a", file, "snes", item), pc_outbox::status_e::ok);
  EXPECT_EQ(item.console, "snes");
  EXPECT_EQ(queue.add("uuid-a", dir / "pc" / "missing.sfc", "snes", item), pc_outbox::status_e::not_found);
  EXPECT_EQ(queue.add("", file, "snes", item), pc_outbox::status_e::bad_request);
}

TEST_F(PcOutboxTest, PackageHasNoHash) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  pc_outbox::item_t item;
  ASSERT_EQ(queue.add("uuid-a", write("Game [0100].nsp", "abc"), "", item), pc_outbox::status_e::ok);
  EXPECT_EQ(item.kind, "package");
  EXPECT_EQ(item.console, "switch");
  EXPECT_TRUE(item.sha256.empty());
}

TEST_F(PcOutboxTest, ReadInChunks) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  pc_outbox::item_t item;
  ASSERT_EQ(queue.add("uuid-a", write("g.gba", "0123456789"), "gba", item), pc_outbox::status_e::ok);
  queue.wait_prepared();

  std::string out;
  std::uint64_t total = 0;
  ASSERT_EQ(queue.read("uuid-a", item.id, 0, 4, out, total), pc_outbox::status_e::ok);
  EXPECT_EQ(out, "0123");
  EXPECT_EQ(total, 10u);
  ASSERT_EQ(queue.read("uuid-a", item.id, 8, 4, out, total), pc_outbox::status_e::ok);
  EXPECT_EQ(out, "89");
  ASSERT_EQ(queue.read("uuid-a", item.id, 10, 4, out, total), pc_outbox::status_e::ok);
  EXPECT_TRUE(out.empty());
  EXPECT_EQ(queue.read("uuid-a", item.id, 11, 4, out, total), pc_outbox::status_e::bad_request);
  // Another client never sees the item.
  EXPECT_EQ(queue.read("uuid-b", item.id, 0, 4, out, total), pc_outbox::status_e::not_found);
  EXPECT_EQ(queue.read("uuid-a", "0000000000000000", 0, 4, out, total), pc_outbox::status_e::not_found);
}

TEST_F(PcOutboxTest, ChangedFileIsRefused) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  pc_outbox::item_t item;
  const auto file = write("g.gba", "0123456789");
  ASSERT_EQ(queue.add("uuid-a", file, "gba", item), pc_outbox::status_e::ok);
  queue.wait_prepared();

  std::string out;
  std::uint64_t total = 0;
  write("g.gba", "01234567890");
  EXPECT_EQ(queue.read("uuid-a", item.id, 0, 4, out, total), pc_outbox::status_e::changed);

  // Same size, other modification time.
  write("g.gba", "0123456789");
  fs::last_write_time(file, fs::last_write_time(file) + std::chrono::hours(1));
  EXPECT_EQ(queue.read("uuid-a", item.id, 0, 4, out, total), pc_outbox::status_e::changed);

  fs::remove(file);
  EXPECT_EQ(queue.read("uuid-a", item.id, 0, 4, out, total), pc_outbox::status_e::changed);
}

// After a restart nobody may be signed in yet: the client is told to wait (503), not that the file failed.
TEST_F(PcOutboxTest, NobodySignedInIsBusyNotAFailure) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  pc_outbox::item_t item;
  ASSERT_EQ(queue.add("uuid-a", write("g.gba", "0123456789"), "gba", item), pc_outbox::status_e::ok);
  queue.wait_prepared();
  std::string out;
  std::uint64_t total = 0;
  pc_outbox::pretend_signed_out(true);
  const auto status = queue.read("uuid-a", item.id, 0, 4, out, total);
  pc_outbox::pretend_signed_out(false);
  EXPECT_EQ(status, pc_outbox::status_e::busy);
  EXPECT_EQ(pc_outbox::http_status(status), 503);
  // Signed in again: the same id reads.
  ASSERT_EQ(queue.read("uuid-a", item.id, 0, 4, out, total), pc_outbox::status_e::ok);
  EXPECT_EQ(out, "0123");
}

TEST(PcOutboxNames, HttpStatuses) {
  using enum pc_outbox::status_e;
  EXPECT_EQ(pc_outbox::http_status(ok), 200);
  EXPECT_EQ(pc_outbox::http_status(bad_request), 400);
  EXPECT_EQ(pc_outbox::http_status(ambiguous), 400);
  EXPECT_EQ(pc_outbox::http_status(not_found), 404);
  EXPECT_EQ(pc_outbox::http_status(changed), 412);
  EXPECT_EQ(pc_outbox::http_status(denied), 412);
  EXPECT_EQ(pc_outbox::http_status(busy), 503);
  EXPECT_EQ(pc_outbox::http_status(io_error), 500);
}

TEST_F(PcOutboxTest, FinishAndPersist) {
  pc_outbox::item_t first;
  pc_outbox::item_t second;
  {
    pc_outbox::queue_t queue(dir / "outbox.json");
    queue.set_consoles("uuid-a", consoles());
    ASSERT_EQ(queue.add("uuid-a", write("a.sfc", "a"), "", first), pc_outbox::status_e::ok);
    ASSERT_EQ(queue.add("uuid-a", write("b.gba", "b"), "", second), pc_outbox::status_e::ok);
    queue.wait_prepared();
    EXPECT_EQ(queue.pending("uuid-a").size(), 2u);
    EXPECT_TRUE(queue.pending("uuid-b").empty());
    ASSERT_EQ(queue.finish("uuid-a", first.id, false, "No space"), pc_outbox::status_e::ok);
    EXPECT_EQ(queue.finish("uuid-b", second.id, true, ""), pc_outbox::status_e::not_found);
  }

  // A new queue reads the same file back.
  pc_outbox::queue_t queue(dir / "outbox.json");
  const auto pending = queue.pending("uuid-a");
  ASSERT_EQ(pending.size(), 1u);
  EXPECT_EQ(pending[0].id, second.id);
  const auto all = queue.all();
  ASSERT_EQ(all.size(), 2u);
  EXPECT_EQ(all[0].state, "failed");
  EXPECT_EQ(all[0].message, "No space");
  EXPECT_EQ(queue.consoles("uuid-a").size(), 2u);

  // A finished item is no longer readable.
  std::string out;
  std::uint64_t total = 0;
  EXPECT_EQ(queue.read("uuid-a", first.id, 0, 1, out, total), pc_outbox::status_e::not_found);

  ASSERT_EQ(queue.remove(second.id), pc_outbox::status_e::ok);
  EXPECT_EQ(queue.remove(second.id), pc_outbox::status_e::not_found);
  EXPECT_EQ(queue.all().size(), 1u);
}

TEST_F(PcOutboxTest, KeepsNewestFinished) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  const auto file = write("g.gba", "x");
  std::vector<std::string> ids;
  for (std::size_t i = 0; i < pc_outbox::max_finished + 5; ++i) {
    pc_outbox::item_t item;
    ASSERT_EQ(queue.add("uuid-a", file, "gba", item), pc_outbox::status_e::ok);
    ids.push_back(item.id);
  }
  pc_outbox::item_t other;
  ASSERT_EQ(queue.add("uuid-b", file, "gba", other), pc_outbox::status_e::ok);
  queue.wait_prepared();
  ASSERT_EQ(queue.finish("uuid-b", other.id, true, ""), pc_outbox::status_e::ok);
  for (const auto &id : ids) {
    ASSERT_EQ(queue.finish("uuid-a", id, true, ""), pc_outbox::status_e::ok);
  }
  const auto all = queue.all();
  EXPECT_EQ(all.size(), pc_outbox::max_finished + 1);
  // The oldest of uuid-a went; uuid-b's item stayed.
  EXPECT_TRUE(std::ranges::none_of(all, [&](const auto &item) {
    return item.id == ids[0];
  }));
  EXPECT_TRUE(std::ranges::any_of(all, [&](const auto &item) {
    return item.id == other.id;
  }));
}

TEST_F(PcOutboxTest, QueueKeptUnderTheUuidMovesToTheFingerprint) {
  pc_outbox::item_t item;
  {
    // What an older version saved: the queue of "uuid-a".
    pc_outbox::queue_t queue(dir / "outbox.json");
    queue.set_consoles("uuid-a", consoles());
    ASSERT_EQ(queue.add("uuid-a", write("g.gba", "x"), "", item), pc_outbox::status_e::ok);
    queue.wait_prepared();
  }
  pc_outbox::queue_t queue(dir / "outbox.json");
  ASSERT_TRUE(queue.rekey("uuid-a", "fp-a"));
  const auto pending = queue.pending("fp-a");
  ASSERT_EQ(pending.size(), 1u);
  EXPECT_EQ(pending[0].id, item.id);
  EXPECT_TRUE(queue.pending("uuid-a").empty());
  EXPECT_EQ(queue.consoles("fp-a").size(), 2u);
  EXPECT_TRUE(queue.consoles("uuid-a").empty());
  std::string out;
  std::uint64_t total = 0;
  EXPECT_EQ(queue.read("fp-a", item.id, 0, 1, out, total), pc_outbox::status_e::ok);
  EXPECT_EQ(queue.read("uuid-a", item.id, 0, 1, out, total), pc_outbox::status_e::not_found);

  // Saved: a new queue reads it back under the fingerprint.
  pc_outbox::queue_t again(dir / "outbox.json");
  EXPECT_EQ(again.pending("fp-a").size(), 1u);
  EXPECT_EQ(again.consoles("fp-a").size(), 2u);
}

TEST_F(PcOutboxTest, NewerConsolesWinWhenMoving) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  queue.set_consoles("uuid-a", consoles());
  queue.set_consoles("fp-a", pc_outbox::parse_consoles("nes\tNES\t.nes\n"));
  ASSERT_TRUE(queue.rekey("uuid-a", "fp-a"));
  const auto list = queue.consoles("fp-a");
  ASSERT_EQ(list.size(), 1u);
  EXPECT_EQ(list[0].slug, "nes");
  EXPECT_TRUE(queue.consoles("uuid-a").empty());
  // Nothing to move, or the same key: nothing happens.
  EXPECT_TRUE(queue.rekey("uuid-a", "fp-a"));
  EXPECT_TRUE(queue.rekey("fp-a", "fp-a"));
  EXPECT_EQ(queue.consoles("fp-a").size(), 1u);
}

TEST(PcOutboxNames, LocalPathsOnly) {
#ifdef _WIN32
  EXPECT_TRUE(pc_outbox::local_path(fs::path(L"C:\\Games\\g.sfc")));
  EXPECT_TRUE(pc_outbox::local_path(fs::path(L"C:/Games/g.sfc")));
  EXPECT_FALSE(pc_outbox::local_path(fs::path(L"C:Games\\g.sfc")));  // relative to the drive's current folder
  EXPECT_FALSE(pc_outbox::local_path(fs::path(L"\\\\?\\C:\\Games\\g.sfc")));
  EXPECT_FALSE(pc_outbox::local_path(fs::path(L"\\\\.\\PhysicalDrive0")));
  EXPECT_FALSE(pc_outbox::local_path(fs::path(L"\\\\server\\share\\g.sfc")));
  EXPECT_FALSE(pc_outbox::local_path(fs::path(L"//server/share/g.sfc")));
  EXPECT_FALSE(pc_outbox::local_path(fs::path(L"\\/server/share/g.sfc")));
#else
  EXPECT_TRUE(pc_outbox::local_path("/home/u/g.sfc"));
  EXPECT_FALSE(pc_outbox::local_path("//server/share/g.sfc"));
#endif
  EXPECT_FALSE(pc_outbox::local_path("Games/g.sfc"));
  EXPECT_FALSE(pc_outbox::local_path(""));
}

TEST_F(PcOutboxTest, DevicePathsAndSharesAreRefused) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  pc_outbox::item_t item;
  const auto file = write("g.gba", "x");
#ifdef _WIN32
  // The same file through a device path.
  EXPECT_EQ(queue.add("fp-a", fs::path(L"\\\\?\\" + file.wstring()), "gba", item), pc_outbox::status_e::bad_request);
  EXPECT_EQ(queue.add("fp-a", fs::path(L"\\\\localhost\\share\\g.gba"), "gba", item), pc_outbox::status_e::bad_request);
#endif
  EXPECT_EQ(queue.add("fp-a", "//localhost/share/g.gba", "gba", item), pc_outbox::status_e::bad_request);
  EXPECT_EQ(queue.add("fp-a", "pc/g.gba", "gba", item), pc_outbox::status_e::bad_request);
  EXPECT_TRUE(queue.all().empty());
  EXPECT_EQ(queue.add("fp-a", file, "gba", item), pc_outbox::status_e::ok);
}

TEST_F(PcOutboxTest, MessageCutBetweenCharacters) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  pc_outbox::item_t first;
  pc_outbox::item_t second;
  const auto file = write("g.gba", "x");
  ASSERT_EQ(queue.add("fp-a", file, "gba", first), pc_outbox::status_e::ok);
  ASSERT_EQ(queue.add("fp-a", file, "gba", second), pc_outbox::status_e::ok);
  queue.wait_prepared();

  // 199 bytes, then a 2-byte character that would end past byte 200.
  ASSERT_EQ(queue.finish("fp-a", first.id, false, std::string(199, 'a') + "\xc3\xa9" + "tail"), pc_outbox::status_e::ok);
  // Not UTF-8: the bad byte is replaced.
  ASSERT_EQ(queue.finish("fp-a", second.id, false, "No \xff space"), pc_outbox::status_e::ok);
  for (const auto &item : queue.all()) {
    if (item.id == first.id) {
      EXPECT_EQ(item.message, std::string(199, 'a'));
    } else {
      EXPECT_EQ(item.message, "No \xef\xbf\xbd space");
    }
    EXPECT_LE(item.message.size(), pc_outbox::max_message);
  }
}

TEST_F(PcOutboxTest, ConsoleNamesMustBeUtf8) {
  const auto list = pc_outbox::parse_consoles("snes\tSuper \xff\t.sfc\ngba\tGame Boy \xc3\xa9\t.gba\n");
  ASSERT_EQ(list.size(), 1u);
  EXPECT_EQ(list[0].slug, "gba");
}

TEST_F(PcOutboxTest, FailedWriteLeavesTheQueueUnchanged) {
  pc_outbox::queue_t queue(dir / "outbox.json");
  queue.set_consoles("fp-a", consoles());
  pc_outbox::item_t item;
  ASSERT_EQ(queue.add("fp-a", write("g.gba", "x"), "", item), pc_outbox::status_e::ok);
  queue.wait_prepared();

  // The temporary file of the next write can't be created.
  fs::create_directories(dir / "outbox.json.tmp");
  EXPECT_EQ(queue.finish("fp-a", item.id, true, ""), pc_outbox::status_e::io_error);
  EXPECT_EQ(queue.pending("fp-a").size(), 1u);
  EXPECT_EQ(queue.remove(item.id), pc_outbox::status_e::io_error);
  EXPECT_EQ(queue.all().size(), 1u);
  EXPECT_FALSE(queue.set_consoles("fp-a", {}));
  EXPECT_EQ(queue.consoles("fp-a").size(), 2u);
  EXPECT_FALSE(queue.rekey("fp-a", "fp-b"));
  EXPECT_EQ(queue.pending("fp-a").size(), 1u);
  EXPECT_TRUE(queue.pending("fp-b").empty());
  pc_outbox::item_t other;
  EXPECT_EQ(queue.add("fp-a", write("h.gba", "y"), "", other), pc_outbox::status_e::io_error);
  EXPECT_EQ(queue.all().size(), 1u);

  // Once the disk takes writes again, the item still finishes.
  fs::remove_all(dir / "outbox.json.tmp");
  EXPECT_EQ(queue.finish("fp-a", item.id, true, ""), pc_outbox::status_e::ok);
  EXPECT_TRUE(queue.pending("fp-a").empty());
}
