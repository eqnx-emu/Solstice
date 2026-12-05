/**
 * @file src/platform/windows/nvprefs/driver_settings.cpp
 * @brief Definitions for nvidia driver settings.
 */
// this include
#include "driver_settings.h"

// local includes
#include "nvprefs_common.h"

namespace {

  const auto sunshine_application_profile_name = L"SunshineStream";
  const auto sunshine_application_path = L"sunshine.exe";

  void nvapi_error_message(NvAPI_Status status) {
    NvAPI_ShortString message = {};
    NvAPI_GetErrorMessage(status, message);
    nvprefs::error_message(std::string("NvAPI error: ") + message);
  }

  void fill_nvapi_string(NvAPI_UnicodeString &dest, const wchar_t *src) {
    static_assert(sizeof(NvU16) == sizeof(wchar_t));
    memcpy_s(dest, NVAPI_UNICODE_STRING_MAX * sizeof(NvU16), src, (wcslen(src) + 1) * sizeof(wchar_t));
  }

  /**
   * @brief Read a setting of the base profile.
   *
   * @param session_handle Driver settings session.
   * @param setting_id Setting to read.
   * @param name Setting name used in log messages.
   * @param profile_handle Receives the base profile handle.
   * @param setting Receives the setting, or nothing when the driver doesn't have it.
   * @return True when the setting was read or is absent.
   */
  bool get_base_profile_setting(NvDRSSessionHandle session_handle, NvU32 setting_id, const std::string &name, NvDRSProfileHandle &profile_handle, std::optional<NVDRS_SETTING> &setting) {
    setting.reset();
    NvAPI_Status status = NvAPI_DRS_GetBaseProfile(session_handle, &profile_handle);
    if (status != NVAPI_OK) {
      nvapi_error_message(status);
      nvprefs::error_message("NvAPI_DRS_GetBaseProfile() failed");
      return false;
    }

    NVDRS_SETTING value = {};
    value.version = NVDRS_SETTING_VER;
    status = NvAPI_DRS_GetSetting(session_handle, profile_handle, setting_id, &value);
    if (status == NVAPI_OK) {
      setting = value;
    } else if (status != NVAPI_SETTING_NOT_FOUND) {
      nvapi_error_message(status);
      nvprefs::error_message("NvAPI_DRS_GetSetting() " + name + " failed");
      return false;
    }

    return true;
  }

  /**
   * @brief Set a DWORD setting in the base profile.
   *
   * @param session_handle Driver settings session.
   * @param profile_handle Base profile handle.
   * @param setting_id Setting to change.
   * @param name Setting name used in log messages.
   * @param value Value to set.
   * @return True when the setting was changed.
   */
  bool set_base_profile_dword(NvDRSSessionHandle session_handle, NvDRSProfileHandle profile_handle, NvU32 setting_id, const std::string &name, uint32_t value) {
    NVDRS_SETTING setting = {};
    setting.version = NVDRS_SETTING_VER1;
    setting.settingId = setting_id;
    setting.settingType = NVDRS_DWORD_TYPE;
    setting.settingLocation = NVDRS_CURRENT_PROFILE_LOCATION;
    setting.u32CurrentValue = value;

    if (NvAPI_Status status = NvAPI_DRS_SetSetting(session_handle, profile_handle, &setting); status != NVAPI_OK) {
      nvapi_error_message(status);
      nvprefs::error_message("NvAPI_DRS_SetSetting() " + name + " failed");
      return false;
    }

    nvprefs::info_message("Changed " + name + " to " + std::to_string(value) + " for base profile");
    return true;
  }

  /**
   * @brief Restore a DWORD setting of the base profile from an undo record.
   * @details Nothing is changed if the setting was modified externally after Sunshine set it.
   *
   * @param session_handle Driver settings session.
   * @param setting_id Setting to restore.
   * @param name Setting name used in log messages.
   * @param record Value applied by Sunshine and the value to restore.
   * @return True when the setting was restored or left alone on purpose.
   */
  bool restore_base_profile_dword(NvDRSSessionHandle session_handle, NvU32 setting_id, const std::string &name, const nvprefs::undo_data_t::data_t::opengl_swapchain_t &record) {
    NvDRSProfileHandle profile_handle = nullptr;
    std::optional<NVDRS_SETTING> setting;
    if (!get_base_profile_setting(session_handle, setting_id, name, profile_handle, setting)) {
      return false;
    }

    if (!setting || !nvprefs::holds_our_value(*setting, record)) {
      nvprefs::info_message(name + " has been changed from our value in base profile, not restoring");
      return true;
    }

    if (record.undo_value) {
      if (!set_base_profile_dword(session_handle, profile_handle, setting_id, name, *record.undo_value)) {
        return false;
      }
    } else if (NvAPI_Status status = NvAPI_DRS_DeleteProfileSetting(session_handle, profile_handle, setting_id); status != NVAPI_OK && status != NVAPI_SETTING_NOT_FOUND) {
      nvapi_error_message(status);
      nvprefs::error_message("Restoring " + name + " failed");
      return false;
    }

    nvprefs::info_message("Restored " + name + " for base profile");
    return true;
  }

}  // namespace

namespace nvprefs {

  driver_settings_t::~driver_settings_t() {
    if (session_handle) {
      NvAPI_DRS_DestroySession(session_handle);
    }
  }

  bool driver_settings_t::init() {
    if (session_handle) {
      return true;
    }

    NvAPI_Status status;

    status = NvAPI_Initialize();
    if (status != NVAPI_OK) {
      info_message("NvAPI_Initialize() failed, ignore if you don't have NVIDIA video card");
      return false;
    }

    status = NvAPI_DRS_CreateSession(&session_handle);
    if (status != NVAPI_OK) {
      nvapi_error_message(status);
      error_message("NvAPI_DRS_CreateSession() failed");
      return false;
    }

    return load_settings();
  }

  void driver_settings_t::destroy() {
    if (session_handle) {
      NvAPI_DRS_DestroySession(session_handle);
      session_handle = nullptr;
    }
    NvAPI_Unload();
  }

  bool driver_settings_t::load_settings() {
    if (!session_handle) {
      return false;
    }

    if (NvAPI_Status status = NvAPI_DRS_LoadSettings(session_handle); status != NVAPI_OK) {
      nvapi_error_message(status);
      error_message("NvAPI_DRS_LoadSettings() failed");
      destroy();
      return false;
    }

    return true;
  }

  bool driver_settings_t::save_settings() {
    if (!session_handle) {
      return false;
    }

    if (NvAPI_Status status = NvAPI_DRS_SaveSettings(session_handle); status != NVAPI_OK) {
      nvapi_error_message(status);
      error_message("NvAPI_DRS_SaveSettings() failed");
      return false;
    }

    return true;
  }

  bool driver_settings_t::restore_global_profile_to_undo(const undo_data_t &undo_data) {
    if (!session_handle) {
      return false;
    }

    bool restored = true;
    if (const auto &limiter_data = undo_data.get_frame_limiter(); limiter_data && !restore_base_profile_frame_limiter(*limiter_data)) {
      restored = false;
    }
    if (const auto &low_latency_data = undo_data.get_low_latency(); low_latency_data && !restore_base_profile_low_latency(*low_latency_data)) {
      restored = false;
    }

    if (const auto &swapchain_data = undo_data.get_opengl_swapchain(); swapchain_data) {
      NvAPI_Status status;

      NvDRSProfileHandle profile_handle = nullptr;
      status = NvAPI_DRS_GetBaseProfile(session_handle, &profile_handle);
      if (status != NVAPI_OK) {
        nvapi_error_message(status);
        error_message("NvAPI_DRS_GetBaseProfile() failed");
        return false;
      }

      NVDRS_SETTING setting = {};
      setting.version = NVDRS_SETTING_VER;
      status = NvAPI_DRS_GetSetting(session_handle, profile_handle, OGL_CPL_PREFER_DXPRESENT_ID, &setting);

      if (status == NVAPI_OK && setting.settingLocation == NVDRS_CURRENT_PROFILE_LOCATION && setting.u32CurrentValue == swapchain_data->our_value) {
        if (swapchain_data->undo_value.has_value()) {
          setting = {};
          setting.version = NVDRS_SETTING_VER1;
          setting.settingId = OGL_CPL_PREFER_DXPRESENT_ID;
          setting.settingType = NVDRS_DWORD_TYPE;
          setting.settingLocation = NVDRS_CURRENT_PROFILE_LOCATION;
          setting.u32CurrentValue = *swapchain_data->undo_value;

          status = NvAPI_DRS_SetSetting(session_handle, profile_handle, &setting);

          if (status != NVAPI_OK) {
            nvapi_error_message(status);
            error_message("NvAPI_DRS_SetSetting() OGL_CPL_PREFER_DXPRESENT failed");
            return false;
          }
        } else {
          status = NvAPI_DRS_DeleteProfileSetting(session_handle, profile_handle, OGL_CPL_PREFER_DXPRESENT_ID);

          if (status != NVAPI_OK && status != NVAPI_SETTING_NOT_FOUND) {
            nvapi_error_message(status);
            error_message("NvAPI_DRS_DeleteProfileSetting() OGL_CPL_PREFER_DXPRESENT failed");
            return false;
          }
        }

        info_message("Restored OGL_CPL_PREFER_DXPRESENT for base profile");
      } else if (status == NVAPI_OK || status == NVAPI_SETTING_NOT_FOUND) {
        info_message("OGL_CPL_PREFER_DXPRESENT has been changed from our value in base profile, not restoring");
      } else {
        error_message("NvAPI_DRS_GetSetting() OGL_CPL_PREFER_DXPRESENT failed");
        return false;
      }
    }

    return restored;
  }

  bool driver_settings_t::set_base_profile_frame_limiter(uint32_t value, std::optional<uint32_t> &previous_value) {
    previous_value.reset();
    if (!session_handle) {
      return false;
    }

    NvDRSProfileHandle profile_handle = nullptr;
    std::optional<NVDRS_SETTING> setting;
    if (!get_base_profile_setting(session_handle, FRL_FPS_ID, "FRL_FPS", profile_handle, setting)) {
      return false;
    }
    if (setting && setting->settingLocation == NVDRS_CURRENT_PROFILE_LOCATION) {
      previous_value = setting->u32CurrentValue;
    }

    return set_base_profile_dword(session_handle, profile_handle, FRL_FPS_ID, "FRL_FPS", value);
  }

  bool driver_settings_t::restore_base_profile_frame_limiter(const undo_data_t::data_t::opengl_swapchain_t &record) {
    return session_handle && restore_base_profile_dword(session_handle, FRL_FPS_ID, "FRL_FPS", record);
  }

  bool driver_settings_t::set_base_profile_low_latency(bool &user_value) {
    user_value = false;
    if (!session_handle) {
      return false;
    }

    NvDRSProfileHandle profile_handle = nullptr;
    std::optional<NVDRS_SETTING> setting;
    if (!get_base_profile_setting(session_handle, PRERENDERLIMIT_ID, "PRERENDERLIMIT", profile_handle, setting)) {
      return false;
    }
    if (setting && is_user_setting(*setting)) {
      user_value = true;
      info_message("PRERENDERLIMIT is set to " + std::to_string(setting->u32CurrentValue) + " by the user in base profile, not changing it");
      return true;
    }

    return set_base_profile_dword(session_handle, profile_handle, PRERENDERLIMIT_ID, "PRERENDERLIMIT", low_latency_prerender_limit);
  }

  bool driver_settings_t::restore_base_profile_low_latency(const undo_data_t::data_t::opengl_swapchain_t &record) {
    return session_handle && restore_base_profile_dword(session_handle, PRERENDERLIMIT_ID, "PRERENDERLIMIT", record);
  }

  bool is_user_setting(const NVDRS_SETTING &setting) {
    return setting.settingLocation == NVDRS_CURRENT_PROFILE_LOCATION && !setting.isCurrentPredefined;
  }

  bool holds_our_value(const NVDRS_SETTING &setting, const undo_data_t::data_t::opengl_swapchain_t &record) {
    return setting.settingLocation == NVDRS_CURRENT_PROFILE_LOCATION && setting.u32CurrentValue == record.our_value;
  }

  bool driver_settings_t::check_and_modify_global_profile(std::optional<undo_data_t> &undo_data) {
    if (!session_handle) {
      return false;
    }

    undo_data.reset();
    NvAPI_Status status;

    if (!get_nvprefs_options().opengl_vulkan_on_dxgi) {
      // User requested to leave OpenGL/Vulkan DXGI swapchain setting alone
      return true;
    }

    NvDRSProfileHandle profile_handle = nullptr;
    status = NvAPI_DRS_GetBaseProfile(session_handle, &profile_handle);
    if (status != NVAPI_OK) {
      nvapi_error_message(status);
      error_message("NvAPI_DRS_GetBaseProfile() failed");
      return false;
    }

    NVDRS_SETTING setting = {};
    setting.version = NVDRS_SETTING_VER;
    status = NvAPI_DRS_GetSetting(session_handle, profile_handle, OGL_CPL_PREFER_DXPRESENT_ID, &setting);

    // Remember current OpenGL/Vulkan DXGI swapchain setting and change it if needed
    if (status == NVAPI_SETTING_NOT_FOUND || (status == NVAPI_OK && setting.u32CurrentValue != OGL_CPL_PREFER_DXPRESENT_PREFER_ENABLED)) {
      undo_data = undo_data_t();
      if (status == NVAPI_OK) {
        undo_data->set_opengl_swapchain(OGL_CPL_PREFER_DXPRESENT_PREFER_ENABLED, setting.u32CurrentValue);
      } else {
        undo_data->set_opengl_swapchain(OGL_CPL_PREFER_DXPRESENT_PREFER_ENABLED, std::nullopt);
      }

      setting = {};
      setting.version = NVDRS_SETTING_VER1;
      setting.settingId = OGL_CPL_PREFER_DXPRESENT_ID;
      setting.settingType = NVDRS_DWORD_TYPE;
      setting.settingLocation = NVDRS_CURRENT_PROFILE_LOCATION;
      setting.u32CurrentValue = OGL_CPL_PREFER_DXPRESENT_PREFER_ENABLED;

      status = NvAPI_DRS_SetSetting(session_handle, profile_handle, &setting);
      if (status != NVAPI_OK) {
        nvapi_error_message(status);
        error_message("NvAPI_DRS_SetSetting() OGL_CPL_PREFER_DXPRESENT failed");
        return false;
      }

      info_message("Changed OGL_CPL_PREFER_DXPRESENT to OGL_CPL_PREFER_DXPRESENT_PREFER_ENABLED for base profile");
    } else if (status != NVAPI_OK) {
      nvapi_error_message(status);
      error_message("NvAPI_DRS_GetSetting() OGL_CPL_PREFER_DXPRESENT failed");
      return false;
    }

    return true;
  }

  bool driver_settings_t::check_and_modify_application_profile(bool &modified) {
    if (!session_handle) {
      return false;
    }

    modified = false;
    NvAPI_Status status;

    NvAPI_UnicodeString profile_name = {};
    fill_nvapi_string(profile_name, sunshine_application_profile_name);

    NvDRSProfileHandle profile_handle = nullptr;
    status = NvAPI_DRS_FindProfileByName(session_handle, profile_name, &profile_handle);

    if (status != NVAPI_OK) {
      // Create application profile if missing
      NVDRS_PROFILE profile = {};
      profile.version = NVDRS_PROFILE_VER1;
      fill_nvapi_string(profile.profileName, sunshine_application_profile_name);
      status = NvAPI_DRS_CreateProfile(session_handle, &profile, &profile_handle);
      if (status != NVAPI_OK) {
        nvapi_error_message(status);
        error_message("NvAPI_DRS_CreateProfile() failed");
        return false;
      }
      modified = true;
    }

    NvAPI_UnicodeString sunshine_path = {};
    fill_nvapi_string(sunshine_path, sunshine_application_path);

    NVDRS_APPLICATION application = {};
    application.version = NVDRS_APPLICATION_VER_V1;
    status = NvAPI_DRS_GetApplicationInfo(session_handle, profile_handle, sunshine_path, &application);

    if (status != NVAPI_OK) {
      // Add application to application profile if missing
      application.version = NVDRS_APPLICATION_VER_V1;
      application.isPredefined = 0;
      fill_nvapi_string(application.appName, sunshine_application_path);
      fill_nvapi_string(application.userFriendlyName, sunshine_application_path);
      fill_nvapi_string(application.launcher, L"");

      status = NvAPI_DRS_CreateApplication(session_handle, profile_handle, &application);
      if (status != NVAPI_OK) {
        nvapi_error_message(status);
        error_message("NvAPI_DRS_CreateApplication() failed");
        return false;
      }
      modified = true;
    }

    NVDRS_SETTING setting = {};
    setting.version = NVDRS_SETTING_VER1;
    status = NvAPI_DRS_GetSetting(session_handle, profile_handle, PREFERRED_PSTATE_ID, &setting);

    if (!get_nvprefs_options().sunshine_high_power_mode) {
      if (status == NVAPI_OK && setting.settingLocation == NVDRS_CURRENT_PROFILE_LOCATION) {
        // User requested to not use high power mode for sunshine.exe,
        // remove the setting from application profile if it's been set previously

        status = NvAPI_DRS_DeleteProfileSetting(session_handle, profile_handle, PREFERRED_PSTATE_ID);
        if (status != NVAPI_OK && status != NVAPI_SETTING_NOT_FOUND) {
          nvapi_error_message(status);
          error_message("NvAPI_DRS_DeleteProfileSetting() PREFERRED_PSTATE failed");
          return false;
        }
        modified = true;

        info_message(std::wstring(L"Removed PREFERRED_PSTATE for ") + sunshine_application_path);
      }
    } else if (status != NVAPI_OK || setting.settingLocation != NVDRS_CURRENT_PROFILE_LOCATION || setting.u32CurrentValue != PREFERRED_PSTATE_PREFER_MAX) {
      // Set power setting if needed
      setting = {};
      setting.version = NVDRS_SETTING_VER1;
      setting.settingId = PREFERRED_PSTATE_ID;
      setting.settingType = NVDRS_DWORD_TYPE;
      setting.settingLocation = NVDRS_CURRENT_PROFILE_LOCATION;
      setting.u32CurrentValue = PREFERRED_PSTATE_PREFER_MAX;

      status = NvAPI_DRS_SetSetting(session_handle, profile_handle, &setting);
      if (status != NVAPI_OK) {
        nvapi_error_message(status);
        error_message("NvAPI_DRS_SetSetting() PREFERRED_PSTATE failed");
        return false;
      }
      modified = true;

      info_message(std::wstring(L"Changed PREFERRED_PSTATE to PREFERRED_PSTATE_PREFER_MAX for ") + sunshine_application_path);
    }

    return true;
  }

}  // namespace nvprefs
