/**
 * @file src/platform/windows/nvprefs/nvprefs_interface.h
 * @brief Declarations for nvidia preferences interface.
 */
#pragma once

// standard includes
#include <cstdint>
#include <memory>

namespace nvprefs {

  /**
   * @brief Decide whether the undo file found at startup can be deleted.
   *
   * @param readable Whether the undo file could be read.
   * @param restored Whether every setting in it was restored.
   * @param saved Whether the driver settings were saved afterwards.
   * @return True when nothing is left to retry, false to keep the file for the next start.
   */
  bool should_delete_undo_file(bool readable, bool restored, bool saved);

  /**
   * @brief High-level NVIDIA profile preferences interface with undo support.
   */
  class nvprefs_interface {
  public:
    nvprefs_interface();
    ~nvprefs_interface();

    /**
     * @brief Load persisted state from its backing store.
     *
     * @return True when the NVIDIA preferences operation succeeds.
     */
    bool load();

    /**
     * @brief Release loaded NVIDIA preference state.
     */
    void unload();

    /**
     * @brief Restore NVIDIA settings from the undo file, then remove it.
     *
     * @return True when the NVIDIA preferences operation succeeds.
     */
    bool restore_from_and_delete_undo_file_if_exists();

    /**
     * @brief Apply Sunshine-specific NVIDIA application profile changes.
     *
     * @return True when the NVIDIA preferences operation succeeds.
     */
    bool modify_application_profile();

    /**
     * @brief Apply Sunshine-specific NVIDIA global profile changes.
     *
     * @return True when the NVIDIA preferences operation succeeds.
     */
    bool modify_global_profile();

    /**
     * @brief Check whether this interface owns the active undo file.
     *
     * @return True when this interface owns the undo file; querying does not load NVIDIA APIs.
     */
    bool owning_undo_file() const;

    /**
     * @brief Restore NVIDIA global profile settings from saved undo data.
     *
     * @return True when the NVIDIA preferences operation succeeds.
     */
    bool restore_global_profile();

    /**
     * @brief Cap every game to the given frame rate through the driver's global frame rate limiter.
     * @details The previous limiter value is recorded in the undo file so it is restored even if
     * Sunshine terminates improperly.
     *
     * @param fps Frame rate limit to apply.
     * @return True when the NVIDIA preferences operation succeeds.
     */
    bool apply_frame_limiter(uint32_t fps);

    /**
     * @brief Restore the global frame rate limiter changed by apply_frame_limiter().
     *
     * @return True when the NVIDIA preferences operation succeeds or there was nothing to restore.
     */
    bool restore_frame_limiter();

    /**
     * @brief Set the driver's global "Low Latency Mode" to On (maximum pre-rendered frames 1).
     * @details Nothing is changed when the user has set their own value. The previous state is recorded
     * in the undo file so it is restored even if Sunshine terminates improperly.
     *
     * @return True when the NVIDIA preferences operation succeeds or the user's value was kept.
     */
    bool apply_low_latency();

    /**
     * @brief Restore the global maximum pre-rendered frames changed by apply_low_latency().
     *
     * @return True when the NVIDIA preferences operation succeeds or there was nothing to restore.
     */
    bool restore_low_latency();

  private:
    /**
     * @brief Delete the undo file when nothing is left to undo, otherwise rewrite it.
     */
    void update_undo_file_after_restore();

    /**
     * @brief Create the undo file if needed and write the current undo data to it.
     *
     * @return True when the undo file holds the current undo data.
     */
    bool write_undo_file();

    struct impl;
    std::unique_ptr<impl> pimpl;
  };

}  // namespace nvprefs
