/**
 * @file src/platform/windows/nvprefs/driver_settings.h
 * @brief Declarations for nvidia driver settings.
 */
#pragma once

// local includes first so standard library headers are pulled in before nvapi's SAL macros
#include "undo_data.h"

// nvapi headers
// disable clang-format header reordering
// as <NvApiDriverSettings.h> needs types from <nvapi.h>
// clang-format off

// With GCC/MinGW, nvapi_lite_salend.h (included transitively via nvapi_lite_d3dext.h)
// undefines all SAL annotation macros (e.g. __success, __in, __out, __inout) after
// nvapi_lite_salstart.h had defined them. This leaves NVAPI_INTERFACE and other macros
// that use SAL annotations broken for the rest of nvapi.h. Defining __NVAPI_EMPTY_SAL
// makes nvapi_lite_salend.h a no-op, preserving the SAL macro definitions throughout.
// After nvapi.h, we include nvapi_lite_salend.h explicitly (without __NVAPI_EMPTY_SAL)
// to clean up the SAL macros and prevent them from polluting subsequent includes.
#if defined(__GNUC__)
  #define __NVAPI_EMPTY_SAL
#endif

#include <nvapi.h>
#include <NvApiDriverSettings.h>

#if defined(__GNUC__)
  #undef __NVAPI_EMPTY_SAL
  // Clean up SAL macros that nvapi_lite_salstart.h defined and salend.h was
  // prevented from cleaning up (due to __NVAPI_EMPTY_SAL above).
  #include <nvapi_lite_salend.h>
#endif
// clang-format on

namespace nvprefs {

  constexpr uint32_t low_latency_prerender_limit = 1;  ///< Maximum pre-rendered frames for "Low Latency Mode: On".

  /**
   * @brief Check whether a setting holds a value the user set in the profile it was read from.
   *
   * @param setting Setting read from a profile.
   * @return True when the value is set in that profile and is not the predefined one.
   */
  bool is_user_setting(const NVDRS_SETTING &setting);

  /**
   * @brief Check whether a base profile setting still holds the value Sunshine applied, so it may be restored.
   * @details Ownership is inferred from the value alone: a user who sets the same value by hand while
   * streaming gets it restored too.
   *
   * @param setting Setting read from the base profile.
   * @param record Value applied by Sunshine and the value to restore.
   * @return True when the setting is set in the base profile to the value Sunshine applied.
   */
  bool holds_our_value(const NVDRS_SETTING &setting, const undo_data_t::data_t::opengl_swapchain_t &record);

  /**
   * @brief NVIDIA driver profile settings loaded for inspection or modification.
   */
  class driver_settings_t {
  public:
    ~driver_settings_t();

    /**
     * @brief Load NVIDIA profile settings for the current driver state.
     *
     * @return True when the NVIDIA driver-settings operation succeeds.
     */
    bool init();

    /**
     * @brief Destroy the native resource owned by the wrapper.
     */
    void destroy();

    /**
     * @brief Load settings data from the backing API or store.
     *
     * @return True when the NVIDIA driver-settings operation succeeds.
     */
    bool load_settings();

    /**
     * @brief Save settings data through the backing API or store.
     *
     * @return True when the NVIDIA driver-settings operation succeeds.
     */
    bool save_settings();

    /**
     * @brief Restore global NVIDIA profile settings from undo data.
     * @details A saved value of zero is restored; only an absent value removes the setting.
     *
     * @param undo_data Driver settings captured before Sunshine modified them.
     * @return True when the NVIDIA driver-settings operation succeeds.
     */
    bool restore_global_profile_to_undo(const undo_data_t &undo_data);

    /**
     * @brief Compare and update global NVIDIA profile settings.
     *
     * @param undo_data Driver settings captured before Sunshine modified them.
     * @return True when the NVIDIA driver-settings operation succeeds.
     */
    bool check_and_modify_global_profile(std::optional<undo_data_t> &undo_data);

    /**
     * @brief Compare and update Sunshine NVIDIA application profile settings.
     *
     * @param modified Whether NVIDIA driver settings were changed and need saving.
     * @return True when the NVIDIA driver-settings operation succeeds.
     */
    bool check_and_modify_application_profile(bool &modified);

    /**
     * @brief Set the global (base profile) frame rate limiter.
     *
     * @param value Frame rate limiter value to apply.
     * @param previous_value Receives the value that was set before, or nothing when the setting was absent.
     * @return True when the NVIDIA driver-settings operation succeeds.
     */
    bool set_base_profile_frame_limiter(uint32_t value, std::optional<uint32_t> &previous_value);

    /**
     * @brief Restore the global (base profile) frame rate limiter from an undo record.
     * @details Nothing is changed if the limiter was modified externally after Sunshine set it.
     *
     * @param record Value applied by Sunshine and the value to restore.
     * @return True when the NVIDIA driver-settings operation succeeds.
     */
    bool restore_base_profile_frame_limiter(const undo_data_t::data_t::opengl_swapchain_t &record);

    /**
     * @brief Set the global (base profile) maximum pre-rendered frames to the "Low Latency Mode: On" value.
     * @details A value the user set in the base profile is left alone.
     *
     * @param user_value Set to true when the user's own value was found and left alone.
     * @return True when the NVIDIA driver-settings operation succeeds.
     */
    bool set_base_profile_low_latency(bool &user_value);

    /**
     * @brief Restore the global (base profile) maximum pre-rendered frames from an undo record.
     * @details Nothing is changed if the setting was modified externally after Sunshine set it.
     *
     * @param record Value applied by Sunshine and the value to restore.
     * @return True when the NVIDIA driver-settings operation succeeds.
     */
    bool restore_base_profile_low_latency(const undo_data_t::data_t::opengl_swapchain_t &record);

  private:
    NvDRSSessionHandle session_handle = nullptr;
  };

}  // namespace nvprefs
