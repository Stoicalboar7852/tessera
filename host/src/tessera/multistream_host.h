/**
 * @file src/tessera/multistream_host.h
 * @brief [fork] Tessera: the host side of multistream (protocol/multistream.md), called from nvhttp, rtsp and stream.
 */
#pragma once

// standard includes
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// lib includes
#include <boost/property_tree/ptree.hpp>

// local includes
#include "tessera/blanking.h"
#include "tessera/multistream.h"
#include "tessera/protocol.h"

namespace rtsp_stream {
  struct launch_session_t;
}

namespace stream {
  struct config_t;
}

namespace config {
  struct video_t;
}

namespace tessera::host {

  /**
   * @brief One stream of a multistream session.
   */
  struct stream_plan_t {
    multistream::client_display_t client;  ///< The client monitor it shows.
    std::string display;  ///< The host display it captures (\\.\DISPLAYn).
    std::string ping_payload;  ///< Streams 1 .. n-1: the ping payload their RTSP SETUP returns.
  };

  /**
   * @brief What the host decided for a launch request with a display list.
   */
  struct launch_plan_t {
    std::size_t requested = 0;  ///< Displays the client asked for.
    std::vector<stream_plan_t> streams;  ///< Two or more for a multistream session, otherwise empty.
    tessera_reason_e reason = TESSERA_REASON_NONE;  ///< Why the session got fewer streams than requested.
    bool display_list = false;  ///< The client sent a display list; the reply carries TesseraStreams.
    bool host_control = false;  ///< The client sent tmsblank or tmslock; the reply carries TesseraBlank and TesseraLock.
    blanking::decision_t blank;  ///< Phase 4: the host's monitors off.
    blanking::decision_t lock;  ///< Phase 4: the host's keyboard and mouse locked.
  };

  /// Adds the multistream capability to the /serverinfo reply.
  void add_serverinfo(boost::property_tree::ptree &tree);

  /**
   * @brief Reads the display list of a /launch or /resume request (`tmsv`, `tmsd`), decides how many streams the
   *        session gets and which display each captures. Requests without a display list stay ordinary sessions.
   *        Also decides whether the host's monitors go off and its input is locked (`tmsblank`, `tmslock`, Phase 4).
   * @param launch_session The session; gets the plan.
   * @param version `tmsv`.
   * @param displays `tmsd`.
   * @param blank `tmsblank`.
   * @param lock `tmslock`.
   */
  void plan_launch(rtsp_stream::launch_session_t &launch_session, std::string_view version, std::string_view displays, std::string_view blank, std::string_view lock);

  /**
   * @brief Phase 4: the display settings for an ordinary session (Sunshine's own display configuration). If the session
   *        turns the host's monitors off, a copy in `storage` that keeps only the streamed display active; otherwise
   *        `configured`.
   * @param configured The host's video settings.
   * @param launch_session The session.
   * @param storage Holds the copy.
   * @return The settings to use.
   */
  const config::video_t &display_config_for(const config::video_t &configured, const rtsp_stream::launch_session_t &launch_session, config::video_t &storage);

  /// Phase 4: the session locks the host's keyboard and mouse while it streams.
  bool locks_input(const rtsp_stream::launch_session_t &launch_session);

  /// Phase 4: a session started streaming; locks the host's keyboard and mouse if it asked to.
  void streaming_started(bool lock_input);

  /// Phase 4: no session streams any more; ends the input lock at once.
  void streaming_stopped();

  /// Removes the app's virtual displays and restores the host's topology (where Sunshine reverts its display setup).
  void revert_displays();

  /**
   * @brief The last streaming session ended while the app keeps running (where Sunshine keeps its display setup).
   *
   * Removes the virtual displays at once if the user ended the stream, or after a minute if the connection was lost
   * and no client resumed on them. A client that resumes gets them again (or new ones for other monitors).
   *
   * @param client_quit The client's disconnect carried TESSERA_DISCONNECT_QUIT.
   */
  void release_displays(bool client_quit);

  /// Adds TesseraStreams / TesseraReason to the launch or resume reply if the request had a display list, and
  /// TesseraBlank / TesseraLock if it had tmsblank or tmslock.
  void add_launch_reply(const rtsp_stream::launch_session_t &launch_session, boost::property_tree::ptree &tree);

  /// Streams in the session: 1 for an ordinary session.
  std::size_t stream_count(const rtsp_stream::launch_session_t &launch_session);

  /// true for a multistream session.
  inline bool is_multistream(const rtsp_stream::launch_session_t &launch_session) {
    return stream_count(launch_session) > 1;
  }

  /**
   * @brief The ping payload for an RTSP SETUP target.
   * @return The payload of extra stream i for "streamid=video/<i>/0"; nullopt for stream 0 and other targets; an
   *         empty string if i names no stream of this session.
   */
  std::optional<std::string> setup_ping_payload(const rtsp_stream::launch_session_t &launch_session, std::string_view target);

  /// The ping payload of extra stream `stream` (1 .. n-1).
  std::string ping_payload(const rtsp_stream::launch_session_t &launch_session, int stream);

  /**
   * @brief ANNOUNCE: sets each stream's display and builds the extra streams' encoder settings from their
   *        `x-nv-video[i]` / `x-nv-vqos[i]` attributes.
   * @return false if the request is invalid (the caller answers 400).
   */
  bool apply_announce(const rtsp_stream::launch_session_t &launch_session, const std::unordered_map<std::string_view, std::string_view> &args, stream::config_t &config);

}  // namespace tessera::host
