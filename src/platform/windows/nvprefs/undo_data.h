/**
 * @file src/platform/windows/nvprefs/undo_data.h
 * @brief Declarations for undoing changes to nvidia preferences.
 */
#pragma once

// standard includes
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace nvprefs {

  /**
   * @brief Serializable NVIDIA profile state saved before preference changes.
   */
  class undo_data_t {
  public:
    /**
     * @brief NVIDIA profile settings captured for undo.
     */
    struct data_t {
      /**
       * @brief OpenGL swapchain setting values captured from the driver.
       */
      struct opengl_swapchain_t {
        uint32_t our_value;  ///< NVIDIA setting value applied by Sunshine.
        std::optional<uint32_t> undo_value;  ///< Previous NVIDIA setting value to restore, if present.
      };

      std::optional<opengl_swapchain_t> opengl_swapchain;  ///< Opengl swapchain.
      std::optional<opengl_swapchain_t> frame_limiter;  ///< Base profile frame rate limiter, same value/undo shape.
      std::optional<opengl_swapchain_t> low_latency;  ///< Base profile maximum pre-rendered frames, same value/undo shape.
    };

    /**
     * @brief Set opengl swapchain.
     *
     * @param our_value NVIDIA setting value applied by Sunshine.
     * @param undo_value Previous NVIDIA setting value to restore, if present.
     */
    void set_opengl_swapchain(uint32_t our_value, std::optional<uint32_t> undo_value);

    /**
     * @brief Get opengl swapchain.
     *
     * @return Stored OpenGL swapchain override and optional restore setting.
     */
    std::optional<data_t::opengl_swapchain_t> get_opengl_swapchain() const;

    /**
     * @brief Set the frame rate limiter value applied for the current stream.
     *
     * @param our_value Frame rate limiter value applied by Sunshine.
     * @param undo_value Previous limiter value to restore, if present.
     */
    void set_frame_limiter(uint32_t our_value, std::optional<uint32_t> undo_value);

    /**
     * @brief Get the frame rate limiter undo record.
     *
     * @return Stored limiter override and optional restore value.
     */
    std::optional<data_t::opengl_swapchain_t> get_frame_limiter() const;

    /**
     * @brief Forget the frame rate limiter undo record.
     */
    void clear_frame_limiter();

    /**
     * @brief Set the maximum pre-rendered frames value applied for the current stream.
     *
     * @param our_value Maximum pre-rendered frames value applied by Sunshine.
     * @param undo_value Previous value to restore, if present.
     */
    void set_low_latency(uint32_t our_value, std::optional<uint32_t> undo_value);

    /**
     * @brief Get the maximum pre-rendered frames undo record.
     *
     * @return Stored override and optional restore value.
     */
    std::optional<data_t::opengl_swapchain_t> get_low_latency() const;

    /**
     * @brief Forget the maximum pre-rendered frames undo record.
     */
    void clear_low_latency();

    /**
     * @brief Check whether any setting still needs restoring.
     *
     * @return True when there is nothing to undo.
     */
    bool empty() const;

    /**
     * @brief Serialize undo data to its JSON representation.
     *
     * @return JSON string containing the undo data.
     */
    std::string write() const;

    /**
     * @brief Read persisted data into the current object.
     *
     * @param buffer Serialized byte buffer to read from or write to.
     */
    void read(const std::vector<char> &buffer);

    /**
     * @brief Merge newer undo data with the current data set.
     *
     * @param newer_data Newer data.
     */
    void merge(const undo_data_t &newer_data);

  private:
    data_t data;
  };

}  // namespace nvprefs
