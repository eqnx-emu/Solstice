/**
 * @file tests/unit/test_pc_saves.cpp
 * @brief Test src/pc_saves.* functions.
 */
// test includes
#include "../tests_common.h"

// standard includes
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <vector>

// local includes
#include <src/crypto.h>
#include <src/pc_saves.h>

namespace fs = std::filesystem;
using namespace std::literals;

namespace {
  // SHA-256 of "abc" and of "hello".
  constexpr auto sha_abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"sv;
  constexpr auto sha_hello = "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824"sv;

  class PcSavesTest: public ::testing::Test {
  protected:
    fs::path dir;
    pc_saves::client_t switch_a {"uuid-a", "Switch da Sala"};

    void SetUp() override {
      dir = fs::temp_directory_path() / "sunshine_test_pc_saves";  // NOSONAR(cpp:S5443): safe for tests
      fs::remove_all(dir);
      fs::create_directories(dir);
    }

    void TearDown() override {
      std::error_code ec;
      fs::remove_all(dir, ec);
    }

    static std::string read(const fs::path &file) {
      std::ifstream in(file, std::ios::binary);
      return {std::istreambuf_iterator<char>(in), {}};
    }

    // Sends `content` in one chunk and commits it.
    static pc_saves::status_e send(pc_saves::store_t &store, const pc_saves::client_t &client, std::string_view path, std::string_view content, std::string_view sha, bool &changed) {
      std::uint64_t received = 0;
      if (const auto status = store.put(client, "saves", "snes", path, 0, content, received); status != pc_saves::status_e::ok) {
        return status;
      }
      return store.commit(client, "saves", "snes", path, content.size(), sha, 1700000000, changed);
    }
  };
}  // namespace

TEST(PcSavesNames, Kinds) {
  EXPECT_TRUE(pc_saves::valid_kind("saves"));
  EXPECT_TRUE(pc_saves::valid_kind("states"));
  EXPECT_FALSE(pc_saves::valid_kind("roms"));
  EXPECT_FALSE(pc_saves::valid_kind(""));
}

TEST(PcSavesNames, Consoles) {
  EXPECT_TRUE(pc_saves::valid_console("snes"));
  EXPECT_TRUE(pc_saves::valid_console("game-boy-2"));
  EXPECT_FALSE(pc_saves::valid_console(""));
  EXPECT_FALSE(pc_saves::valid_console("SNES"));
  EXPECT_FALSE(pc_saves::valid_console("../x"));
  EXPECT_FALSE(pc_saves::valid_console(std::string(33, 'a')));
}

TEST(PcSavesNames, Paths) {
  EXPECT_TRUE(pc_saves::valid_path("Chrono Trigger (USA).srm"));
  EXPECT_TRUE(pc_saves::valid_path("sub/dir/file.sav"));
  EXPECT_TRUE(pc_saves::valid_path("Pokémon.sav"));
  EXPECT_FALSE(pc_saves::valid_path(""));
  EXPECT_FALSE(pc_saves::valid_path("../escape.srm"));
  EXPECT_FALSE(pc_saves::valid_path("a/../b"));
  EXPECT_FALSE(pc_saves::valid_path("/absolute"));
  EXPECT_FALSE(pc_saves::valid_path("a//b"));
  EXPECT_FALSE(pc_saves::valid_path("C:/x"));
  EXPECT_FALSE(pc_saves::valid_path("a\\b"));
  EXPECT_FALSE(pc_saves::valid_path("NUL.srm"));
  EXPECT_FALSE(pc_saves::valid_path("com1"));
  EXPECT_FALSE(pc_saves::valid_path("trailing."));
  EXPECT_FALSE(pc_saves::valid_path("a/b/c/d/e/f/g/h/i"));
  EXPECT_FALSE(pc_saves::valid_path("bad\nname"));
}

TEST(PcSavesNames, PathsMustBeUtf8) {
  EXPECT_TRUE(pc_saves::valid_utf8("Pokémon ✓ 😀"));
  EXPECT_FALSE(pc_saves::valid_utf8("\xFF"));
  EXPECT_FALSE(pc_saves::valid_utf8("caf\xC3"));  // cut in the middle of a character
  EXPECT_FALSE(pc_saves::valid_utf8("\xC0\xAF"));  // overlong '/'
  EXPECT_FALSE(pc_saves::valid_utf8("\xED\xA0\x80"));  // surrogate
  EXPECT_FALSE(pc_saves::valid_utf8("\xF4\x90\x80\x80"));  // past U+10FFFF
  EXPECT_FALSE(pc_saves::valid_path("game\xFF.srm"));
  EXPECT_FALSE(pc_saves::valid_path("dir/caf\xC3"));
}

TEST(PcSavesNames, Sha256AndFolders) {
  EXPECT_TRUE(pc_saves::valid_sha256(sha_abc));
  EXPECT_FALSE(pc_saves::valid_sha256("BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"));
  EXPECT_FALSE(pc_saves::valid_sha256("abc"));
  EXPECT_EQ(pc_saves::folder_name("Switch da Sala"), "Switch da Sala");
  EXPECT_EQ(pc_saves::folder_name("a/b:c"), "a_b_c");
  EXPECT_EQ(pc_saves::folder_name(" .. "), "Switch");
}

TEST(PcSavesNames, WindowsDeviceNames) {
  for (const auto *name : {"CON", "con", "Prn.txt", "aux.tar.gz", "NUL", "COM1", "com9.sav", "LPT1", "lpt3.srm", "CON .srm"}) {
    EXPECT_FALSE(pc_saves::valid_path(name)) << name;
    EXPECT_FALSE(pc_saves::valid_path(std::string("dir/") + name)) << name;
    EXPECT_TRUE(pc_saves::folder_name(name).starts_with("_")) << name;
  }
  EXPECT_TRUE(pc_saves::valid_path("CONSOLE.sav"));
  EXPECT_TRUE(pc_saves::valid_path("COM10.sav"));
  EXPECT_EQ(pc_saves::folder_name("Console"), "Console");
}

TEST(PcSavesNames, ComponentsOfAtMost200Bytes) {
  EXPECT_TRUE(pc_saves::valid_path(std::string(200, 'a')));
  EXPECT_FALSE(pc_saves::valid_path(std::string(201, 'a')));
  EXPECT_TRUE(pc_saves::valid_path("dir/" + std::string(200, 'a')));
  EXPECT_FALSE(pc_saves::valid_path(std::string(201, 'a') + "/x"));
}

TEST_F(PcSavesTest, FileSha256) {
  std::ofstream(dir / "abc", std::ios::binary) << "abc";
  EXPECT_EQ(pc_saves::file_sha256(dir / "abc"), sha_abc);
  EXPECT_EQ(pc_saves::file_sha256(dir / "missing"), "");
}

TEST_F(PcSavesTest, ClientFolderFollowsUuidNotName) {
  pc_saves::store_t store(dir);
  const auto first = store.client_dir(switch_a);
  EXPECT_EQ(first.filename(), "Switch da Sala");
  // Renamed: same folder.
  EXPECT_EQ(store.client_dir({"uuid-a", "Novo Nome"}), first);
  // Another client with the same name gets its own folder.
  fs::create_directories(first);
  EXPECT_EQ(store.client_dir({"uuid-b", "Switch da Sala"}).filename(), "Switch da Sala (2)");
  // The mapping survives a new store.
  pc_saves::store_t again(dir);
  EXPECT_EQ(again.client_dir({"uuid-a", "Outro"}), first);
}

TEST(PcSavesNames, CertFingerprint) {
  const auto one = crypto::gen_creds("Switch A"sv, 2048).x509;
  const auto two = crypto::gen_creds("Switch A"sv, 2048).x509;
  const auto fingerprint = pc_saves::cert_fingerprint(one);
  EXPECT_TRUE(pc_saves::valid_sha256(fingerprint));
  // The same certificate, also with other line endings around it, gives the same fingerprint.
  EXPECT_EQ(pc_saves::cert_fingerprint("\r\n" + one), fingerprint);
  EXPECT_NE(pc_saves::cert_fingerprint(two), fingerprint);
  EXPECT_EQ(pc_saves::cert_fingerprint(""), "");
  EXPECT_EQ(pc_saves::cert_fingerprint("abc"), sha_abc);
}

TEST_F(PcSavesTest, PairingAgainWithTheSameCertificateKeepsTheFolder) {
  pc_saves::store_t store(dir);
  const auto cert = crypto::gen_creds("Switch A"sv, 2048).x509;
  const auto id = pc_saves::cert_fingerprint(cert);
  const auto first = store.client_dir({id, "Switch da Sala", "pairing-1"});
  // Unpaired and paired again: a new uuid, the same certificate.
  EXPECT_EQ(store.client_dir({id, "Switch da Sala", "pairing-2"}), first);
  // A new certificate is a new client.
  const auto other = pc_saves::cert_fingerprint(crypto::gen_creds("Switch A"sv, 2048).x509);
  fs::create_directories(first);
  EXPECT_NE(store.client_dir({other, "Switch da Sala", "pairing-3"}), first);
}

TEST_F(PcSavesTest, FolderRememberedByUuidMovesToTheFingerprint) {
  std::ofstream(dir / "devices.json", std::ios::binary) << R"({"uuid-old": "Switch da Sala"})";
  pc_saves::store_t store(dir);
  EXPECT_EQ(store.client_dir({"fingerprint-a", "Outro Nome", "uuid-old"}).filename(), "Switch da Sala");
  // The uuid is not needed anymore.
  EXPECT_EQ(store.client_dir({"fingerprint-a", "Outro Nome", "uuid-new"}).filename(), "Switch da Sala");
  const auto devices = read(dir / "devices.json");
  EXPECT_EQ(devices.find("uuid-old"), std::string::npos);
  EXPECT_NE(devices.find("fingerprint-a"), std::string::npos);
}

TEST_F(PcSavesTest, AdoptTheFolderOfAnotherClient) {
  pc_saves::store_t store(dir);
  bool changed = false;
  ASSERT_EQ(send(store, switch_a, "game.srm", "abc", sha_abc, changed), pc_saves::status_e::ok);
  const pc_saves::client_t new_cert {"fingerprint-new", "Switch da Sala"};
  const auto own = store.client_dir(new_cert);
  fs::create_directories(own);
  EXPECT_EQ(own.filename(), "Switch da Sala (2)");

  auto folders = store.folders();
  ASSERT_EQ(folders.size(), 2u);
  EXPECT_EQ(folders[0].name, "Switch da Sala");
  EXPECT_EQ(folders[0].ids, std::vector<std::string> {"uuid-a"});

  EXPECT_EQ(store.adopt(new_cert.id, "Switch da Sala"), pc_saves::status_e::ok);
  std::string data;
  std::uint64_t total = 0;
  ASSERT_EQ(store.read(new_cert, "saves", "snes", "game.srm", "", 0, data, total), pc_saves::status_e::ok);
  EXPECT_EQ(data, "abc");
  // The folder left its previous client, and the adopter's old folder is free.
  folders = store.folders();
  EXPECT_EQ(folders[0].ids, std::vector<std::string> {"fingerprint-new"});
  EXPECT_TRUE(folders[1].ids.empty());

  EXPECT_EQ(store.adopt(new_cert.id, "Missing"), pc_saves::status_e::not_found);
  EXPECT_EQ(store.adopt(new_cert.id, "../x"), pc_saves::status_e::bad_request);
  EXPECT_EQ(store.adopt(new_cert.id, ".incoming"), pc_saves::status_e::bad_request);
  EXPECT_EQ(store.adopt("", "Switch da Sala"), pc_saves::status_e::bad_request);
}

TEST_F(PcSavesTest, InvalidUtf8IsRefused) {
  pc_saves::store_t store(dir);
  std::uint64_t received = 0;
  EXPECT_EQ(store.put(switch_a, "saves", "snes", "game\xFF.srm", 0, "abc", received), pc_saves::status_e::bad_request);
  bool changed = false;
  EXPECT_EQ(store.commit(switch_a, "saves", "snes", "game\xFF.srm", 3, sha_abc, 0, changed), pc_saves::status_e::bad_request);
  // A client name that is not UTF-8 still makes a folder.
  EXPECT_EQ(store.client_dir({"uuid-x", "Sala\xFF"}).filename(), "Sala_");
}

TEST_F(PcSavesTest, IndexThatCannotBeWrittenFailsTheCommit) {
  pc_saves::store_t store(dir);
  const auto folder = store.client_dir(switch_a);
  fs::create_directories(folder / ".index.json");  // a folder where the index goes: it can't be replaced
  bool changed = false;
  EXPECT_EQ(send(store, switch_a, "game.srm", "abc", sha_abc, changed), pc_saves::status_e::io_error);
}

TEST_F(PcSavesTest, ClientWhoseFolderCannotBeRememberedIsRefused) {
  fs::create_directories(dir / "devices.json");  // the mapping can't be written
  pc_saves::store_t store(dir);
  EXPECT_TRUE(store.client_dir(switch_a).empty());
  bool changed = false;
  EXPECT_EQ(send(store, switch_a, "game.srm", "abc", sha_abc, changed), pc_saves::status_e::io_error);
  std::vector<pc_saves::file_t> files;
  EXPECT_EQ(store.list(switch_a, "saves", "snes", files), pc_saves::status_e::io_error);
}

TEST_F(PcSavesTest, VersionsCarryTheirSha256) {
  pc_saves::store_t store(dir);
  const std::string name = "game.srm";
  bool changed = false;
  ASSERT_EQ(send(store, switch_a, name, "abc", sha_abc, changed), pc_saves::status_e::ok);
  ASSERT_EQ(send(store, switch_a, name, "hello", sha_hello, changed), pc_saves::status_e::ok);
  // A version put by hand has no digest yet: it is computed.
  const auto vdir = store.client_dir(switch_a) / ".versions" / "saves" / "snes" / name;
  std::ofstream(vdir / ("20000101-000000-00000000-" + name), std::ios::binary) << "hello";
  std::vector<pc_saves::version_t> versions;
  ASSERT_EQ(store.versions(switch_a, "saves", "snes", name, versions), pc_saves::status_e::ok);
  ASSERT_EQ(versions.size(), 2u);
  EXPECT_EQ(versions[0].sha256, sha_abc);
  EXPECT_EQ(versions[1].sha256, sha_hello);
  std::string data;
  std::uint64_t total = 0;
  ASSERT_EQ(store.read(switch_a, "saves", "snes", name, versions[0].id, 0, data, total), pc_saves::status_e::ok);
  EXPECT_EQ(data, "abc");
  // One an older build kept with the name in its id still reads.
  EXPECT_EQ(versions[1].id, "20000101-000000-00000000-" + name);
  ASSERT_EQ(store.read(switch_a, "saves", "snes", name, versions[1].id, 0, data, total), pc_saves::status_e::ok);
  EXPECT_EQ(data, "hello");
  // A version of a 200-byte name has a longer name than a path component may have: it is still a valid id.
  EXPECT_EQ(store.read(switch_a, "saves", "snes", name, "20260101-000000-00000000-" + std::string(200, 'n'), 0, data, total), pc_saves::status_e::not_found);
  EXPECT_EQ(store.read(switch_a, "saves", "snes", name, "a/b", 0, data, total), pc_saves::status_e::bad_request);
}

// Windows paths stop at 260 characters: a version must not repeat a long name under a long base.
TEST_F(PcSavesTest, LongNameUnderALongBaseStillKeepsVersions) {
  pc_saves::store_t store(dir);
  // The save's own path is 215 characters, its version folder 225: a version named
  // "<stamp>-<sha8>.srm" fits in 260, one that repeats a name of 40 or more does not.
  const std::size_t want = 215;
  const auto fixed = (store.client_dir(switch_a) / "saves" / "snes").string().size() + 1;
  ASSERT_LE(fixed + 40 + 4, want) << "temp folder too long for this test";
  const std::string name = std::string(want - fixed - 4, 'n') + ".srm";
  ASSERT_LE(name.size(), pc_saves::max_component);
  ASSERT_EQ((store.client_dir(switch_a) / "saves" / "snes" / name).string().size(), want);
  bool changed = false;
  ASSERT_EQ(send(store, switch_a, name, "abc", sha_abc, changed), pc_saves::status_e::ok);
  ASSERT_EQ(send(store, switch_a, name, "hello", sha_hello, changed), pc_saves::status_e::ok);
  EXPECT_TRUE(changed);
  std::vector<pc_saves::version_t> versions;
  ASSERT_EQ(store.versions(switch_a, "saves", "snes", name, versions), pc_saves::status_e::ok);
  ASSERT_EQ(versions.size(), 1u);
  EXPECT_EQ(versions[0].sha256, sha_abc);
  std::string data;
  std::uint64_t total = 0;
  ASSERT_EQ(store.read(switch_a, "saves", "snes", name, versions[0].id, 0, data, total), pc_saves::status_e::ok);
  EXPECT_EQ(data, "abc");
}

TEST_F(PcSavesTest, OldIncomingFilesAreDropped) {
  pc_saves::store_t store(dir);
  const auto incoming = store.client_dir(switch_a) / ".incoming";
  fs::create_directories(incoming);
  std::ofstream(incoming / "old.part", std::ios::binary) << "x";
  std::ofstream(incoming / "new.part", std::ios::binary) << "x";
  fs::last_write_time(incoming / "old.part", fs::file_time_type::clock::now() - std::chrono::hours(25));
  std::uint64_t received = 0;
  ASSERT_EQ(store.put(switch_a, "saves", "snes", "game.srm", 0, "abc", received), pc_saves::status_e::ok);
  EXPECT_FALSE(fs::exists(incoming / "old.part"));
  EXPECT_TRUE(fs::exists(incoming / "new.part"));
}

TEST_F(PcSavesTest, ChunksCommitAndList) {
  pc_saves::store_t store(dir);
  std::uint64_t received = 0;
  ASSERT_EQ(store.put(switch_a, "saves", "snes", "game.srm", 0, "ab", received), pc_saves::status_e::ok);
  EXPECT_EQ(received, 2u);
  // A chunk that does not continue the received bytes is refused and says where to go on.
  EXPECT_EQ(store.put(switch_a, "saves", "snes", "game.srm", 5, "x", received), pc_saves::status_e::out_of_order);
  EXPECT_EQ(received, 2u);
  ASSERT_EQ(store.put(switch_a, "saves", "snes", "game.srm", 2, "c", received), pc_saves::status_e::ok);
  bool changed = false;
  ASSERT_EQ(store.commit(switch_a, "saves", "snes", "game.srm", 3, sha_abc, 1700000000, changed), pc_saves::status_e::ok);
  EXPECT_TRUE(changed);
  EXPECT_EQ(read(store.client_dir(switch_a) / "saves" / "snes" / "game.srm"), "abc");

  std::vector<pc_saves::file_t> files;
  ASSERT_EQ(store.list(switch_a, "saves", "snes", files), pc_saves::status_e::ok);
  ASSERT_EQ(files.size(), 1u);
  EXPECT_EQ(files[0].path, "game.srm");
  EXPECT_EQ(files[0].size, 3u);
  EXPECT_EQ(files[0].mtime, 1700000000);
  EXPECT_EQ(files[0].sha256, sha_abc);
  EXPECT_EQ(files[0].versions, 0);
}

TEST_F(PcSavesTest, CommitChecksSizeAndDigest) {
  pc_saves::store_t store(dir);
  std::uint64_t received = 0;
  ASSERT_EQ(store.put(switch_a, "saves", "snes", "game.srm", 0, "abc", received), pc_saves::status_e::ok);
  bool changed = false;
  EXPECT_EQ(store.commit(switch_a, "saves", "snes", "game.srm", 3, sha_hello, 0, changed), pc_saves::status_e::mismatch);
  // The bad bytes are dropped: nothing to commit anymore.
  EXPECT_EQ(store.commit(switch_a, "saves", "snes", "game.srm", 3, sha_abc, 0, changed), pc_saves::status_e::not_found);
  EXPECT_FALSE(fs::exists(store.client_dir(switch_a) / "saves" / "snes" / "game.srm"));
}

TEST_F(PcSavesTest, SwitchAlwaysWinsAndOldOnesBecomeVersions) {
  pc_saves::store_t store(dir);
  bool changed = false;
  ASSERT_EQ(send(store, switch_a, "game.srm", "abc", sha_abc, changed), pc_saves::status_e::ok);
  // Someone edits the PC copy by hand: the Switch still wins, and the edit is kept as a version.
  std::ofstream(store.client_dir(switch_a) / "saves" / "snes" / "game.srm", std::ios::binary | std::ios::trunc) << "edited";
  ASSERT_EQ(send(store, switch_a, "game.srm", "hello", sha_hello, changed), pc_saves::status_e::ok);
  EXPECT_TRUE(changed);
  EXPECT_EQ(read(store.client_dir(switch_a) / "saves" / "snes" / "game.srm"), "hello");

  std::vector<pc_saves::version_t> versions;
  ASSERT_EQ(store.versions(switch_a, "saves", "snes", "game.srm", versions), pc_saves::status_e::ok);
  ASSERT_EQ(versions.size(), 1u);
  EXPECT_EQ(versions[0].size, 6u);
  // Stamp and digest, with the extension only: the folder already holds the name.
  EXPECT_TRUE(versions[0].id.ends_with(".srm"));
  EXPECT_EQ(versions[0].id.find("game"), std::string::npos);
  EXPECT_EQ(versions[0].id.size(), "20260101-000000-00000000.srm"s.size());

  std::string data;
  std::uint64_t total = 0;
  ASSERT_EQ(store.read(switch_a, "saves", "snes", "game.srm", versions[0].id, 0, data, total), pc_saves::status_e::ok);
  EXPECT_EQ(data, "edited");
  EXPECT_EQ(total, 6u);
}

TEST_F(PcSavesTest, SameContentMakesNoVersion) {
  pc_saves::store_t store(dir);
  bool changed = false;
  ASSERT_EQ(send(store, switch_a, "game.srm", "abc", sha_abc, changed), pc_saves::status_e::ok);
  ASSERT_EQ(send(store, switch_a, "game.srm", "abc", sha_abc, changed), pc_saves::status_e::ok);
  EXPECT_FALSE(changed);
  std::vector<pc_saves::version_t> versions;
  ASSERT_EQ(store.versions(switch_a, "saves", "snes", "game.srm", versions), pc_saves::status_e::ok);
  EXPECT_TRUE(versions.empty());
}

TEST_F(PcSavesTest, KeepsTheNewestTenVersions) {
  pc_saves::store_t store(dir);
  const auto vdir = store.client_dir(switch_a) / ".versions" / "saves" / "snes" / "game.srm";
  fs::create_directories(vdir);
  // Twelve older versions, oldest first.
  for (int i = 0; i < 12; ++i) {
    std::ofstream(vdir / std::format("2020010{}-0000{:02}-00000000-game.srm", i / 10, i), std::ios::binary) << i;
  }
  bool changed = false;
  ASSERT_EQ(send(store, switch_a, "game.srm", "abc", sha_abc, changed), pc_saves::status_e::ok);
  ASSERT_EQ(send(store, switch_a, "game.srm", "hello", sha_hello, changed), pc_saves::status_e::ok);
  std::vector<pc_saves::version_t> versions;
  ASSERT_EQ(store.versions(switch_a, "saves", "snes", "game.srm", versions), pc_saves::status_e::ok);
  ASSERT_EQ(versions.size(), static_cast<std::size_t>(pc_saves::kept_versions));
  // The newest is the "abc" that "hello" replaced.
  std::string data;
  std::uint64_t total = 0;
  ASSERT_EQ(store.read(switch_a, "saves", "snes", "game.srm", versions[0].id, 0, data, total), pc_saves::status_e::ok);
  EXPECT_EQ(data, "abc");
}

TEST_F(PcSavesTest, ClientsDoNotSeeEachOther) {
  pc_saves::store_t store(dir);
  bool changed = false;
  ASSERT_EQ(send(store, switch_a, "game.srm", "abc", sha_abc, changed), pc_saves::status_e::ok);
  std::vector<pc_saves::file_t> files;
  ASSERT_EQ(store.list({"uuid-b", "Outro"}, "saves", "snes", files), pc_saves::status_e::ok);
  EXPECT_TRUE(files.empty());
  std::string data;
  std::uint64_t total = 0;
  EXPECT_EQ(store.read({"uuid-b", "Outro"}, "saves", "snes", "game.srm", "", 0, data, total), pc_saves::status_e::not_found);
}

TEST_F(PcSavesTest, LimitsAndBadInput) {
  pc_saves::store_t store(dir);
  std::uint64_t received = 0;
  const std::string big(pc_saves::max_chunk + 1, 'x');
  EXPECT_EQ(store.put(switch_a, "saves", "snes", "game.srm", 0, big, received), pc_saves::status_e::too_large);
  EXPECT_EQ(store.put(switch_a, "saves", "snes", "game.srm", pc_saves::max_file, "x", received), pc_saves::status_e::too_large);
  EXPECT_EQ(store.put(switch_a, "saves", "snes", "../game.srm", 0, "x", received), pc_saves::status_e::bad_request);
  EXPECT_EQ(store.put(switch_a, "roms", "snes", "game.srm", 0, "x", received), pc_saves::status_e::bad_request);
  std::string data;
  std::uint64_t total = 0;
  EXPECT_EQ(store.read(switch_a, "saves", "snes", "game.srm", "../../x", 0, data, total), pc_saves::status_e::bad_request);
}

TEST_F(PcSavesTest, ListNoticesHandEdits) {
  pc_saves::store_t store(dir);
  bool changed = false;
  ASSERT_EQ(send(store, switch_a, "game.srm", "abc", sha_abc, changed), pc_saves::status_e::ok);
  const auto file = store.client_dir(switch_a) / "saves" / "snes" / "game.srm";
  std::ofstream(file, std::ios::binary | std::ios::trunc) << "hello";
  std::vector<pc_saves::file_t> files;
  ASSERT_EQ(store.list(switch_a, "saves", "snes", files), pc_saves::status_e::ok);
  ASSERT_EQ(files.size(), 1u);
  EXPECT_EQ(files[0].sha256, sha_hello);
}

TEST_F(PcSavesTest, ReadsInChunks) {
  pc_saves::store_t store(dir);
  const auto console = store.client_dir(switch_a) / "saves" / "snes";
  fs::create_directories(console);
  const std::string content(pc_saves::max_chunk + 10, 'y');
  std::ofstream(console / "big.srm", std::ios::binary) << content;
  std::string data;
  std::uint64_t total = 0;
  ASSERT_EQ(store.read(switch_a, "saves", "snes", "big.srm", "", 0, data, total), pc_saves::status_e::ok);
  EXPECT_EQ(data.size(), pc_saves::max_chunk);
  EXPECT_EQ(total, content.size());
  ASSERT_EQ(store.read(switch_a, "saves", "snes", "big.srm", "", pc_saves::max_chunk, data, total), pc_saves::status_e::ok);
  EXPECT_EQ(data.size(), 10u);
}
