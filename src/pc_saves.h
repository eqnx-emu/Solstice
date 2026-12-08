/**
 * @file src/pc_saves.h
 * @brief Declarations for the save backups that Equinox clients keep on this PC.
 * @details Each paired client has its own folder, found by the SHA-256 of its certificate, so a client that pairs
 * again with the same certificate finds its folder. The client's name is only used to name the folder the first
 * time; a renamed client keeps its folder. A client with a new certificate can adopt the folder of another one. A file is sent in chunks of at most
 * max_chunk bytes and committed with its SHA-256. The client always wins: a commit makes its file the current one
 * and moves the previous one into `.versions`, which keeps the newest kept_versions of each file.
 */
#pragma once

// standard includes
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace pc_saves {
  constexpr std::size_t max_chunk = 1024 * 1024;  ///< Largest body of one put, in bytes.
  constexpr std::uint64_t max_file = 64ull * 1024 * 1024;  ///< Largest file kept, in bytes.
  constexpr int kept_versions = 10;  ///< Previous versions kept for each file.
  constexpr std::size_t max_component = 200;  ///< Longest component of a path, in bytes.

  /**
   * @brief Outcome of a store operation, mapped to an HTTP status by the caller.
   */
  enum class status_e {
    ok,  ///< Done.
    bad_request,  ///< A parameter is not valid (kind, console, path, size or digest).
    not_found,  ///< No such file or version.
    out_of_order,  ///< A chunk does not start where the received bytes end.
    too_large,  ///< The chunk or the file is larger than allowed.
    mismatch,  ///< The committed bytes do not have the size or the SHA-256 that the client announced.
    io_error  ///< The disk refused a read or a write.
  };

  /**
   * @brief Paired client that owns a folder.
   */
  struct client_t {
    std::string id;  ///< SHA-256 of the client's certificate, see cert_fingerprint; the same after a new pairing.
    std::string name;  ///< Name the client paired with, only for the folder's first name.
    std::string uuid;  ///< Uuid of the current pairing; a folder remembered under it is moved to `id`.
  };

  /**
   * @brief Folder of the store and the clients that use it.
   */
  struct folder_t {
    std::string name;  ///< Folder name under the root.
    std::vector<std::string> ids;  ///< Clients (client_t::id) that use it; empty when no client does.
  };

  /**
   * @brief Current file of a console.
   */
  struct file_t {
    std::string path;  ///< Relative to the console folder, with `/`.
    std::uint64_t size = 0;  ///< Bytes.
    std::int64_t mtime = 0;  ///< Modification time the client gave on commit, Unix seconds; 0 when unknown.
    std::string sha256;  ///< Lowercase hex.
    int versions = 0;  ///< Previous versions kept.
  };

  /**
   * @brief Previous version of a file.
   */
  struct version_t {
    std::string id;  ///< Name of the version, sortable by time.
    std::uint64_t size = 0;  ///< Bytes.
    std::string sha256;  ///< Lowercase hex; empty when the version can't be read.
  };

  /**
   * @brief Check that text is well-formed UTF-8: no overlong form, surrogate or code point past U+10FFFF.
   */
  bool valid_utf8(std::string_view text);

  /**
   * @brief Check a kind of folder: `saves` or `states`.
   */
  bool valid_kind(std::string_view kind);

  /**
   * @brief Check a console slug: 1 to 32 characters among `a-z`, `0-9` and `-`.
   */
  bool valid_console(std::string_view console);

  /**
   * @brief Check a relative file path sent by a client.
   * @details Well-formed UTF-8 with components separated by `/`. None is empty, `.`, `..`, a Windows device name
   * (`CON`, `PRN`, `AUX`, `NUL`, `COM0`-`COM9`, `LPT0`-`LPT9`, with any extension, in any case), ends with a space
   * or `.` or has `\`, `:`, a control character or one of `<>"|?*`. At most 8 components of max_component bytes
   * and 512 bytes in all.
   */
  bool valid_path(std::string_view path);

  /**
   * @brief Check a SHA-256 written as 64 lowercase hex digits.
   */
  bool valid_sha256(std::string_view sha256);

  /**
   * @brief Turn a client name into a folder name: letters, digits, space, `-`, `_` and `.` are kept, the rest
   * becomes `_`, a Windows device name gets a `_` in front, and an empty result becomes `Switch`.
   */
  std::string folder_name(std::string_view name);

  /**
   * @brief Fingerprint of a client certificate: the SHA-256 of its DER bytes in lowercase hex.
   * @details Text that is not a PEM certificate is hashed as it is. Empty for empty text.
   */
  std::string cert_fingerprint(std::string_view pem);

  /**
   * @brief Save backups of the paired clients under one root folder.
   * @details Thread-safe.
   */
  class store_t {
  public:
    explicit store_t(std::filesystem::path root);

    /**
     * @brief Folder of a client, created and remembered on first use.
     */
    std::filesystem::path client_dir(const client_t &client);

    /**
     * @brief Client folders under the root, sorted by name, with the clients that use them.
     */
    std::vector<folder_t> folders();

    /**
     * @brief Give an existing folder to a client, for example a Switch that paired with a new certificate.
     * @details The folder stops belonging to any other client; the client's previous folder stays on disk and can
     * be adopted again. Nothing changes when the mapping can't be written.
     *
     * @return not_found when no such folder exists, bad_request for an empty id or a folder name that is not one
     * component, io_error when the mapping can't be written.
     */
    status_e adopt(std::string_view id, std::string_view folder);

    /**
     * @brief Current files of a console, sorted by path.
     */
    status_e list(const client_t &client, std::string_view kind, std::string_view console, std::vector<file_t> &out);

    /**
     * @brief Receive a chunk of a file.
     * @details `offset` 0 starts the file over; any other offset must equal the bytes received so far.
     *
     * @param received Bytes received so far, also when the chunk is refused as out_of_order.
     */
    status_e put(const client_t &client, std::string_view kind, std::string_view console, std::string_view path, std::uint64_t offset, std::string_view chunk, std::uint64_t &received);

    /**
     * @brief Make the received bytes the current file.
     * @details The previous file, when its content differs, becomes a version. A file equal to the current one
     * only updates its modification time.
     *
     * @param changed False when the content was the same as the current file.
     */
    status_e commit(const client_t &client, std::string_view kind, std::string_view console, std::string_view path, std::uint64_t size, std::string_view sha256, std::int64_t mtime, bool &changed);

    /**
     * @brief Previous versions of a file, newest first, with their SHA-256.
     */
    status_e versions(const client_t &client, std::string_view kind, std::string_view console, std::string_view path, std::vector<version_t> &out);

    /**
     * @brief Read up to max_chunk bytes of the current file, or of a version when `version` is not empty.
     *
     * @param total Size of the whole file.
     */
    status_e read(const client_t &client, std::string_view kind, std::string_view console, std::string_view path, std::string_view version, std::uint64_t offset, std::string &out, std::uint64_t &total);

    /**
     * @brief Root folder.
     */
    const std::filesystem::path &root() const {
      return root_;
    }

  private:
    std::filesystem::path client_dir_locked(const client_t &client);

    std::filesystem::path root_;
    std::mutex mutex_;
  };

  /**
   * @brief The store of this PC, in the `saves` folder next to the configuration.
   */
  store_t &store();

  /**
   * @brief SHA-256 of a file in lowercase hex, empty when it can't be read.
   */
  std::string file_sha256(const std::filesystem::path &file);
}  // namespace pc_saves
