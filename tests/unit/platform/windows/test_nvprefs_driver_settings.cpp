/**
 * @file tests/unit/platform/windows/test_nvprefs_driver_settings.cpp
 * @brief Regression coverage for detecting user values in NVIDIA driver profiles.
 */

// test includes
#include "../../../tests_common.h"

#ifdef _WIN32

  // local includes
  #include "src/platform/windows/nvprefs/driver_settings.h"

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
 * @brief Low latency mode applies the documented "On" value.
 */
TEST(NvPrefsDriverSettingsTest, LowLatencyUsesOnePreRenderedFrame) {
  EXPECT_EQ(nvprefs::low_latency_prerender_limit, 1);
  EXPECT_NE(nvprefs::low_latency_prerender_limit, PRERENDERLIMIT_APP_CONTROLLED);
}

#endif
