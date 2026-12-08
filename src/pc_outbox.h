/**
 * @file src/pc_outbox.h
 * @brief Declarations for the files this PC sends to its paired Equinox clients.
 * @details The user picks, in the web UI, a file on this PC's disk and the paired Switch it goes to. The queue keeps
 * the path on the disk: nothing is uploaded through the browser and the client never sends a path. The client asks
 * for its queue, reads each file by id in chunks of at most max_chunk bytes, then says how it ended. A file that
 * changed on the disk after it was queued (size or modification time) is refused, so a client never mixes two
 * versions of it; that refusal (412) is for good: the item fails and the user queues the file again, under a new id.
 * ROMs carry their SHA-256, computed on a thread of their own after they are queued: until then the item is
 * `preparing` and the client doesn't see it. Packages (`.nsp`, `.nsz`) carry none, since the installer checks the
 * package's own hashes.
 *
 * Only files on this PC's own disks are taken: no device path (`\\?\`, `\\.\`) and no network share (`\\server\`,
 * `//server/`). When the service runs as SYSTEM, the files are opened with the rights of the user signed in to this
 * PC, so the web UI can't send a file that user can't read.
 */
#pragma once

// standard includes
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace pc_outbox {
  constexpr std::size_t max_chunk = 4 * 1024 * 1024;  ///< Largest body of one read, in bytes.
  constexpr std::size_t max_consoles_body = 64 * 1024;  ///< Largest console list a client sends, in bytes.
  constexpr std::size_t max_finished = 50;  ///< Finished items kept per client, for the web UI.
  constexpr std::size_t max_message = 200;  ///< Longest message kept of a failed item, in bytes of UTF-8.
  constexpr std::size_t max_name = 200;  ///< Longest file name queued, in bytes of UTF-8.

  /**
   * @brief Outcome of a queue operation, mapped to an HTTP status by the caller.
   */
  enum class status_e {
    ok,  ///< Done.
    bad_request,  ///< A parameter is not valid.
    not_found,  ///< No such item, or no such file on the disk.
    changed,  ///< The file changed on the disk after it was queued.
    ambiguous,  ///< The console can't be told from the file's extension: the user has to pick it.
    denied,  ///< The user signed in to this PC can't read the file, or nobody is signed in.
    busy,  ///< Nobody is signed in to this PC right now: try again later.
    io_error  ///< The disk refused a read or a write.
  };

  /**
   * @brief A console of a client, as the client describes it.
   */
  struct console_t {
    std::string slug;  ///< `[a-z0-9-]`, 1 to 32 characters.
    std::string name;  ///< Shown in the web UI.
    std::vector<std::string> extensions;  ///< Lowercase, with the dot.
  };

  /**
   * @brief A file queued for a client.
   */
  struct item_t {
    std::string id;  ///< 16 hex digits.
    std::string client;  ///< Fingerprint of the client's certificate, see pc_saves::cert_fingerprint.
    std::string file;  ///< Path on this PC, UTF-8.
    std::string name;  ///< File name, UTF-8, at most max_name bytes.
    std::uint64_t size = 0;  ///< Bytes, when queued.
    std::int64_t stamp = 0;  ///< Modification time when queued, in the file clock's ticks.
    std::string kind;  ///< `rom` or `package`.
    std::string console;  ///< Console slug; `switch` for a package.
    std::string sha256;  ///< ROMs only, lowercase hex; empty while `preparing`.
    std::string state = "queued";  ///< `preparing` (a ROM being hashed), `queued`, `done` or `failed`.
    std::string message;  ///< What the client said when it failed: valid UTF-8, at most max_message bytes.
    std::int64_t added = 0;  ///< Unix seconds.
  };

  /**
   * @brief Whether a path may be queued: absolute, on this PC's own disks.
   * @details Refuses device paths (`\\?\`, `\\.\`) and network shares (`\\server\`, `//server/`).
   */
  bool local_path(const std::filesystem::path &file);

  /**
   * @brief The HTTP status the client gets for `status`: 200, 400, 404, 412 (changed or denied, for good), 503
   * (busy: nobody signed in, try later) or 500.
   */
  int http_status(status_e status);

  /**
   * @brief Tests only: act as if nobody were signed in to this PC, as a service running as SYSTEM sees it.
   */
  void pretend_signed_out(bool signed_out);

  /**
   * @brief Whether a file name is a package the client installs: `.nsp` or `.nsz`.
   */
  bool is_package(std::string_view name);

  /**
   * @brief The console of a ROM, told by its extension among the client's consoles.
   * @details Empty when no console takes the extension, or when more than one does: the user picks then.
   */
  std::string guess_console(const std::vector<console_t> &consoles, std::string_view name);

  /**
   * @brief Parse the console list a client sends: one console per line, `slug<TAB>name<TAB>.ext1,.ext2`.
   * @details Lines that are not valid are skipped, as is a name that is not UTF-8.
   */
  std::vector<console_t> parse_consoles(std::string_view body);

  /**
   * @brief The queues of the paired clients, saved in one JSON file.
   * @details Thread-safe.
   */
  class queue_t {
  public:
    explicit queue_t(std::filesystem::path file);

    /**
     * @brief Stops the hashes still running and waits for their threads.
     */
    ~queue_t();

    queue_t(const queue_t &) = delete;
    queue_t &operator=(const queue_t &) = delete;

    /**
     * @brief Queue a file of this PC for a client.
     * @details A ROM's console comes from `console`, or from its extension when `console` is empty. A ROM comes back
     * `preparing`: it is hashed on a thread of its own, then becomes `queued`, or `failed` when the file can't be
     * read. The file is opened as the user signed in to this PC, see local_path for the paths taken. A file name
     * longer than max_name bytes is refused.
     */
    status_e add(const std::string &client, const std::filesystem::path &file, const std::string &console, item_t &out);

    /**
     * @brief Items of a client still to send, oldest first; not those still `preparing`.
     */
    std::vector<item_t> pending(const std::string &client);

    /**
     * @brief Every item of every client, oldest first, for the web UI.
     */
    std::vector<item_t> all();

    /**
     * @brief Read up to `max` bytes of an item's file at `offset`.
     *
     * @param total Size of the whole file.
     * @return busy when nobody is signed in to this PC; changed when the file changed or the user can't read it.
     */
    status_e read(const std::string &client, const std::string &id, std::uint64_t offset, std::size_t max, std::string &out, std::uint64_t &total);

    /**
     * @brief The client says how an item ended.
     * @details A message that is not UTF-8 has its bad bytes replaced; it is cut to max_message bytes, between two
     * characters. When the queue can't be saved, the item stays as it was.
     */
    status_e finish(const std::string &client, const std::string &id, bool ok, const std::string &message);

    /**
     * @brief Take an item out of the queue, whatever its state.
     * @details When the queue can't be saved, the item stays.
     */
    status_e remove(const std::string &id);

    /**
     * @brief Remember the consoles a client has.
     *
     * @return False when the queue can't be saved; the consoles known before stay then.
     */
    bool set_consoles(const std::string &client, std::vector<console_t> consoles);

    /**
     * @brief The consoles a client said it has; empty before it said.
     */
    std::vector<console_t> consoles(const std::string &client);

    /**
     * @brief Move the items and consoles kept under `from` to `to`.
     * @details Queues used to be kept by the pairing's uuid, which a new pairing changes; they are now kept by the
     * certificate's fingerprint. Called with both keys of a client, it moves what an older version saved. Nothing
     * happens when nothing is kept under `from`, or when `from` equals `to`.
     *
     * @return False when the queue can't be saved; nothing moves then.
     */
    bool rekey(const std::string &from, const std::string &to);

    /**
     * @brief Wait until no ROM is being hashed.
     */
    void wait_prepared();

  private:
    using consoles_list_t = std::vector<std::pair<std::string, std::vector<console_t>>>;

    void load();
    void prepare(std::string id, std::filesystem::path file);
    /**
     * Writes these items and consoles; the caller keeps them in memory only once they are saved, so a failed write
     * changes nothing.
     */
    bool save_locked(const std::vector<item_t> &items_to_save, const consoles_list_t &consoles_to_save);

    std::filesystem::path file_;
    std::mutex mutex_;
    std::vector<item_t> items_;
    consoles_list_t consoles_;
    bool loaded_ = false;
    std::size_t preparing_ = 0;  ///< Hashing threads still running.
    std::condition_variable prepared_;
    std::atomic<bool> stopping_ = false;
  };

  /**
   * @brief The queue of this PC, in `outbox.json` next to the configuration.
   */
  queue_t &queue();
}  // namespace pc_outbox
