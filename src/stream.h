/**
 * @file src/stream.h
 * @brief Declarations for the streaming protocols.
 */
#pragma once

// standard includes
#include <chrono>
#include <optional>
#include <string_view>
#include <utility>

// lib includes
#include <boost/asio.hpp>

// local includes
#include "audio.h"
#include "crypto.h"
#include "video.h"

namespace stream {
  constexpr auto VIDEO_STREAM_PORT = 9;  ///< GameStream base-port offset used for the video UDP stream.
  constexpr auto CONTROL_PORT = 10;  ///< GameStream base-port offset used for the control channel.
  constexpr auto AUDIO_STREAM_PORT = 11;  ///< GameStream base-port offset used for the audio UDP stream.

  struct session_t;

  /**
   * @brief Stream configuration shared by capture and network senders.
   */
  struct config_t {
    audio::config_t audio;  ///< Audio capture configuration for the stream.
    video::config_t monitor;  ///< Video capture and encoder configuration for the selected monitor.

    int packetsize;  ///< Maximum payload size for network packets.
    int minRequiredFecPackets;  ///< Minimum recovery packets required before FEC is emitted.
    int mlFeatureFlags;  ///< Moonlight feature flags negotiated for this session.
    int controlProtocolType;  ///< GameStream control protocol variant selected by the client.
    int audioQosType;  ///< Audio QoS type.
    int videoQosType;  ///< Video QoS type.

    uint32_t encryptionFlagsEnabled;  ///< Bitmask of GameStream encryption features enabled for the session.

    std::optional<int> gcmap;  ///< Optional game-controller mapping override from the launch request.
  };

  constexpr int MIN_LIVE_BITRATE_KBPS = 500;  ///< Lowest video bitrate a client may request during a stream.

  /**
   * @brief Clamp a bitrate requested during a stream.
   *
   * @param requested_kbps Bitrate the client asked for, in Kbps.
   * @param launch_kbps Bitrate the stream was launched with, which is the ceiling.
   * @param max_bitrate_kbps Host bitrate limit, or 0 for none.
   * @return Bitrate to apply, in Kbps.
   */
  int clamp_bitrate(int requested_kbps, int launch_kbps, int max_bitrate_kbps);

  /**
   * @brief Outcome of a live bitrate change of one stream.
   */
  struct bitrate_change_t {
    int old_kbps;  ///< Bitrate before the request, in Kbps.
    int new_kbps;  ///< Bitrate the request asked the encoder for after clamping, in Kbps.
    bool applied;  ///< Whether the encoder confirmed the change before the deadline.
  };

  constexpr std::chrono::milliseconds BITRATE_CONFIRM_TIMEOUT {500};  ///< How long one bitrate request, over all of a client's streams, waits for the encode threads.

  namespace session {
    /**
     * @brief Enumerates supported state options.
     */
    enum class state_e : int {
      STOPPED,  ///< The session is stopped
      STOPPING,  ///< The session is stopping
      STARTING,  ///< The session is starting
      RUNNING,  ///< The session is running
    };

    /**
     * @brief Allocate and initialize platform input state for a stream.
     *
     * @param config Configuration values to apply.
     * @param launch_session Launch session.
     * @return Allocated object or identifier, or an error value on failure.
     */
    std::shared_ptr<session_t> alloc(config_t &config, rtsp_stream::launch_session_t &launch_session);
    /**
     * @brief Start a streaming session for the supplied peer address.
     *
     * @param session Active streaming or pairing session for the request.
     * @param addr_string Addr string.
     * @return Start status.
     */
    int start(session_t &session, const std::string &addr_string);
    /**
     * @brief Stop a streaming session and prevent more packets from being queued.
     *
     * @param session Active streaming or pairing session for the request.
     */
    void stop(session_t &session);
    /**
     * @brief Wait for worker threads owned by the session to exit.
     *
     * @param session Active streaming or pairing session for the request.
     */
    void join(session_t &session);
    /**
     * @brief Platform handle returned from stream setup.
     *
     * @param session Active streaming or pairing session for the request.
     * @return Current lifecycle state for the stream session.
     */
    state_e state(session_t &session);
    /**
     * @brief Return the paired client certificate for a stream session.
     *
     * @param session Active streaming or pairing session for the request.
     * @return PEM certificate associated with the session's client.
     */
    const std::string &client_cert(session_t &session);

    /**
     * @brief Ask the encode thread of a stream to change its video bitrate, when the stream belongs to a client.
     *
     * @details Waits until the deadline for the encode thread to confirm. A request the encode thread has not taken by
     * then is withdrawn and the bitrate stays as it was; one it already took is applied and stored by the encode thread.
     * Requests to the same stream are serialized.
     * @param session Stream session to change.
     * @param cert PEM certificate of the client asking for the change.
     * @param kbps Requested bitrate in Kbps, clamped with clamp_bitrate().
     * @param deadline When to stop waiting for the encode thread.
     * @return Outcome of the change, or nothing when the stream belongs to another client.
     */
    std::optional<bitrate_change_t> change_bitrate(session_t &session, std::string_view cert, int kbps, std::chrono::steady_clock::time_point deadline);
  }  // namespace session
}  // namespace stream
