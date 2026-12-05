/**
 * @file tests/unit/platform/windows/test_nvprefs_driver_settings.cpp
 * @brief Regression coverage for detecting user values in NVIDIA driver profiles.
 */

// test includes
#include "../../../tests_common.h"

#ifdef _WIN32

  // local includes
  #include "src/platform/windows/nvprefs/driver_settings.h"
  #include "src/platform/windows/nvprefs/nvprefs_interface.h"

namespace {

  /**
   * @brief Build a PRERENDERLIMIT setting as the driver reports it.
   *
   * @param location Profile the current value comes from.
   * @param predefined Whether the current value is the predefined one.
   * @return Setting with the given origin.
   */
  NVDRS_SETTING prerender_limit_setting(NVDRS_SETTING_LOCATION location, bool predefined) {
    NVDRS_SETTING setting = {};
    setting.version = NVDRS_SETTING_VER;
    setting.settingId = PRERENDERLIMIT_ID;
    setting.settingType = NVDRS_DWORD_TYPE;
    setting.settingLocation = location;
    setting.isCurrentPredefined = predefined ? 1 : 0;
    setting.u32CurrentValue = 3;
    return setting;
  }

}  // namespace

/**
 * @brief A value the user set in the base profile is detected, so low latency mode leaves it alone.
 */
TEST(NvPrefsDriverSettingsTest, DetectsUserValueInProfile) {
  EXPECT_TRUE(nvprefs::is_user_setting(prerender_limit_setting(NVDRS_CURRENT_PROFILE_LOCATION, false)));
}

/**
 * @brief Predefined and inherited values are not the user's, so low latency mode may change them.
 */
TEST(NvPrefsDriverSettingsTest, IgnoresPredefinedAndInheritedValues) {
  EXPECT_FALSE(nvprefs::is_user_setting(prerender_limit_setting(NVDRS_CURRENT_PROFILE_LOCATION, true)));
  EXPECT_FALSE(nvprefs::is_user_setting(prerender_limit_setting(NVDRS_GLOBAL_PROFILE_LOCATION, false)));
  EXPECT_FALSE(nvprefs::is_user_setting(prerender_limit_setting(NVDRS_BASE_PROFILE_LOCATION, false)));
  EXPECT_FALSE(nvprefs::is_user_setting(prerender_limit_setting(NVDRS_DEFAULT_PROFILE_LOCATION, true)));
}

/**
 * @brief Restoring only touches the setting while it still holds the value Sunshine applied.
 */
TEST(NvPrefsDriverSettingsTest, RestoresOnlyWhileOurValueIsSet) {
  const nvprefs::undo_data_t::data_t::opengl_swapchain_t record {nvprefs::low_latency_prerender_limit, std::nullopt};

  auto setting = prerender_limit_setting(NVDRS_CURRENT_PROFILE_LOCATION, false);
  setting.u32CurrentValue = nvprefs::low_latency_prerender_limit;
  EXPECT_TRUE(nvprefs::holds_our_value(setting, record));

  setting.u32CurrentValue = 2;
  EXPECT_FALSE(nvprefs::holds_our_value(setting, record));

  setting.u32CurrentValue = nvprefs::low_latency_prerender_limit;
  setting.settingLocation = NVDRS_GLOBAL_PROFILE_LOCATION;
  EXPECT_FALSE(nvprefs::holds_our_value(setting, record));
}

/**
 * @brief A low latency undo record read back after a restart restores only while our value is still set.
 */
TEST(NvPrefsDriverSettingsTest, LowLatencyUndoRecordAfterRestartMatchesOnlyOurValue) {
  auto setting = prerender_limit_setting(NVDRS_DEFAULT_PROFILE_LOCATION, true);
  setting.u32CurrentValue = PRERENDERLIMIT_APP_CONTROLLED;
  ASSERT_FALSE(nvprefs::is_user_setting(setting));

  nvprefs::undo_data_t undo;
  undo.set_low_latency(nvprefs::low_latency_prerender_limit, std::nullopt);
  const auto serialized = undo.write();
  nvprefs::undo_data_t after_restart;
  after_restart.read(std::vector<char> {serialized.begin(), serialized.end()});
  const auto record = after_restart.get_low_latency();
  ASSERT_TRUE(record.has_value());
  EXPECT_FALSE(record->undo_value.has_value());

  auto applied = prerender_limit_setting(NVDRS_CURRENT_PROFILE_LOCATION, false);
  applied.u32CurrentValue = nvprefs::low_latency_prerender_limit;
  EXPECT_TRUE(nvprefs::holds_our_value(applied, *record));

  auto changed_by_user = applied;
  changed_by_user.u32CurrentValue = 3;
  EXPECT_FALSE(nvprefs::holds_our_value(changed_by_user, *record));
}

/**
 * @brief The undo file found at startup is kept for the next start unless everything was restored and saved.
 */
TEST(NvPrefsDriverSettingsTest, KeepsUndoFileUntilRestoredAndSaved) {
  EXPECT_TRUE(nvprefs::should_delete_undo_file(true, true, true));
  EXPECT_FALSE(nvprefs::should_delete_undo_file(true, false, true));
  EXPECT_FALSE(nvprefs::should_delete_undo_file(true, true, false));
  EXPECT_FALSE(nvprefs::should_delete_undo_file(true, false, false));
  EXPECT_TRUE(nvprefs::should_delete_undo_file(false, false, false));
}

/**
 * @brief Low latency mode applies the documented "On" value.
 */
TEST(NvPrefsDriverSettingsTest, LowLatencyUsesOnePreRenderedFrame) {
  EXPECT_EQ(nvprefs::low_latency_prerender_limit, 1);
  EXPECT_NE(nvprefs::low_latency_prerender_limit, PRERENDERLIMIT_APP_CONTROLLED);
}

#endif
