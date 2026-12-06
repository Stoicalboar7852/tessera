/**
 * @file host-helpers/common/include/tessera/session_arbiter.h
 * @brief Phase 5 (docs/phase-5-design.md, brief F4): who uses the host, and the role of each arriving client.
 *        A pure state machine; the host feeds it events and asks it for decisions.
 */
#pragma once

// standard includes
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tessera::arbiter {

  /// Brief F4's host states.
  enum class state_e {
    idle,  ///< Nobody uses the host.
    local_user_active,  ///< Someone used the PC recently while it was unlocked, and no client is connected.
    desktop_client_active,  ///< One or more clients stream the desktop (`desktop_clients()` says how many).
    game_mode_active,  ///< Game Mode runs (Phase 7).
  };

  /// "idle", "local-user-active", "desktop-client-active", "game-mode-active".
  std::string_view state_token(state_e state);

  /// A client's role for as long as it stays.
  enum class role_e {
    primary,  ///< Arrived at an idle host: may become the main display, turn the monitors off and lock the input.
    joined,  ///< Arrived while the host was in use: gets its own displays beside the others and changes nothing else.
  };

  /// "primary" or "joined".
  std::string_view role_token(role_e role);

  /// Why a client joined.
  enum class join_reason_e {
    none,  ///< It didn't (primary).
    clients,  ///< Other clients were connected ("clients").
    local_user,  ///< Someone was using the PC ("local-user").
  };

  /// "clients" or "local-user"; empty for none.
  std::string_view join_reason_token(join_reason_e reason);

  /// A connected client.
  struct client_t {
    std::string id;  ///< Unique among connected clients (the host derives it from the client's certificate).
    role_e role = role_e::primary;
    join_reason_e reason = join_reason_e::none;
    bool lost = false;  ///< Its connection was lost; it may return until its grace period ends.
    std::uint64_t order = 0;  ///< Arrival order (smaller arrived earlier).
  };

  /// What happens to an arriving client.
  struct arrival_t {
    role_e role = role_e::primary;
    join_reason_e reason = join_reason_e::none;
    bool returned = false;  ///< It came back within its grace period and keeps its role (and its displays).
  };

  /**
   * @brief The host's arbiter. Not thread-safe: the host guards it.
   */
  class session_arbiter_t {
  public:
    /**
     * @brief A client arrives (a launch or resume that streams the desktop).
     * @param id The client's ID.
     * @param local_user_active Someone used the PC recently (Phase 4's detector), read now.
     * @return Its role: primary only when the host is idle. A client that lost its connection and returns within its
     *         grace period keeps its role. A client already streaming under the same ID is refused by the host before
     *         it gets here (it gets another ID).
     */
    arrival_t arrive(std::string_view id, bool local_user_active);

    /// The client ended the stream: it is gone.
    void quit(std::string_view id);

    /// The client's connection was lost: it stays, marked lost, until it returns or `grace_ended`.
    void lost(std::string_view id);

    /// The grace period of a lost client ended without it returning: it is gone. Ignored if it returned meanwhile.
    void grace_ended(std::string_view id);

    /// Game Mode started (Phase 7). Only call when `game_mode_refusal` says nothing.
    void enter_game_mode();

    /// Game Mode ended.
    void exit_game_mode();

    /// The F4 state, for a local-user reading taken now.
    state_e state(bool local_user_active) const;

    /// Connected clients, lost ones included (they still have displays).
    std::size_t desktop_clients() const {
      return clients_.size();
    }

    /// The client, if connected.
    const client_t *find(std::string_view id) const;

    /// Connected clients in arrival order.
    const std::vector<client_t> &clients() const {
      return clients_;
    }

    /**
     * @brief Brief F4: Game Mode is offered only in Idle.
     * @return Why not ("Host in use locally", "Desktop session active", "Game Mode is running"), or nullopt if it is
     *         offered.
     */
    std::optional<std::string_view> game_mode_refusal(bool local_user_active) const;

  private:
    void remove(std::string_view id);

    std::vector<client_t> clients_;
    std::uint64_t next_order_ = 0;
    bool game_mode_ = false;
  };

}  // namespace tessera::arbiter
