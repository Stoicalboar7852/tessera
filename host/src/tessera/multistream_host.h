/**
 * @file src/tessera/multistream_host.h
 * @brief [fork] Tessera: the host side of multistream (protocol/multistream.md), called from nvhttp, rtsp and stream.
 */
#pragma once

// standard includes
#include <cstddef>
#include <cstdint>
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
#include "tessera/session_arbiter.h"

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
   * @brief One stream of a session that captures displays of its own.
   */
  struct stream_plan_t {
    multistream::client_display_t client;  ///< The client monitor it shows.
    std::string display;  ///< The host display it captures (\\.\DISPLAYn).
    std::string ping_payload;  ///< Streams 1 .. n-1: the ping payload their RTSP SETUP returns.
  };

  /**
   * @brief What the host decided for a launch or resume request.
   */
  struct launch_plan_t {
    std::size_t requested = 0;  ///< Displays the client asked for.
    /// The streams, when the session captures displays of its own: two or more for a multistream session, one for a
    /// joined client's single display (Phase 5); empty for an ordinary session.
    std::vector<stream_plan_t> streams;
    tessera_reason_e reason = TESSERA_REASON_NONE;  ///< Why the session got fewer streams than requested.
    bool display_list = false;  ///< The client sent a display list; the reply carries TesseraStreams.
    bool host_control = false;  ///< The client sent tmsblank or tmslock; the reply carries TesseraBlank and TesseraLock.
    blanking::decision_t blank;  ///< Phase 4: the host's monitors off.
    blanking::decision_t lock;  ///< Phase 4: the host's keyboard and mouse locked.

    // Phase 5 (docs/phase-5-design.md)
    std::string client_id;  ///< The client, from its certificate.
    std::string client_name;  ///< Its pairing name.
    std::uint64_t generation = 0;  ///< This launch of the client; a newer launch of the same client takes over.
    arbiter::role_e role = arbiter::role_e::primary;
    arbiter::join_reason_e join_reason = arbiter::join_reason_e::none;
    std::vector<std::string> names;  ///< The Windows names of the displays it streams, in stream order.
    bool confined = false;  ///< tessera_input_policy = confined applies to this client.
  };

  /// Adds the multistream capability to the /serverinfo reply.
  void add_serverinfo(boost::property_tree::ptree &tree);

  /**
   * @brief Phase 5: a client arrives (/launch or /resume). Decides its role, reads its display list (`tmsv`, `tmsd`),
   *        gives it its displays (its own virtual displays if it joins), and decides whether the host's monitors go off
   *        and its input is locked (`tmsblank`, `tmslock`, Phase 4; the primary client only).
   * @param launch_session The session; gets the plan.
   * @param version `tmsv`.
   * @param displays `tmsd`.
   * @param blank `tmsblank`.
   * @param lock `tmslock`.
   * @return Why the client is refused (no encoder session left), or nullopt. A refused client leaves nothing behind.
   */
  std::optional<std::string> plan_launch(rtsp_stream::launch_session_t &launch_session, std::string_view version, std::string_view displays, std::string_view blank, std::string_view lock);

  /**
   * @brief Phase 5: the launch or resume failed after plan_launch (or its client never connected): the client is gone,
   *        or, if it had returned within its grace period, lost again.
   */
  void abandon_launch(const rtsp_stream::launch_session_t &launch_session);

  /// Phase 5: Sunshine's own display settings apply (the primary client of an ordinary session only).
  bool applies_display_settings(const rtsp_stream::launch_session_t &launch_session);

  /// Phase 5: a joined client doesn't switch the host's sound to itself (unless tessera_join_audio).
  bool keeps_host_audio(const rtsp_stream::launch_session_t &launch_session);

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

  /// Phase 5: the displays a confined client's mouse stays on; empty if it isn't confined.
  std::vector<std::string> confined_displays(const launch_plan_t *plan);

  /// Phase 5: a session started streaming. Locks the host's keyboard and mouse if it asked to (Phase 4).
  void session_started(const launch_plan_t *plan);

  /**
   * @brief Phase 5: a session ended. Its lock ends; its client's displays go now if the user ended the stream, or
   *        after a minute if the connection was lost and the client doesn't return. Other clients are unaffected.
   * @param plan The session's plan (none for sessions that didn't go through plan_launch).
   * @param client_quit The client's disconnect carried TESSERA_DISCONNECT_QUIT.
   */
  void session_ended(const launch_plan_t *plan, bool client_quit);

  /**
   * @brief Phase 5: a client quits the app (/cancel). While other clients stream, only its own stream ends and its
   *        displays go (a joined client changes nothing that is there; neither does a primary that leaves first).
   * @param client_cert The client's certificate (PEM).
   * @param unique_id The ID it sent.
   * @return true if that was done; false if no other client streams, so the app quits as it always did.
   */
  bool cancel_alone(std::string_view client_cert, std::string_view unique_id);

  /// Removes every client's virtual displays and restores the host's topology (where Sunshine reverts its display
  /// setup: call before display_device::revert_configuration). Forgets the clients.
  void revert_displays();

  /// Phase 5: the host's state for the web UI (JSON).
  std::string status_json();

  /// Adds TesseraStreams / TesseraReason to the launch or resume reply if the request had a display list, and
  /// TesseraBlank / TesseraLock if it had tmsblank or tmslock; with either, TesseraRole, TesseraJoinReason and
  /// TesseraNames (Phase 5).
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
