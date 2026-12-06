/**
 * @file host-helpers/common/src/session_arbiter.cpp
 * @brief Phase 5: the host's state machine (docs/phase-5-design.md, decision 1).
 */
// standard includes
#include <algorithm>

// local includes
#include "tessera/session_arbiter.h"

namespace tessera::arbiter {

  std::string_view state_token(state_e state) {
    switch (state) {
      case state_e::idle:
        return "idle";
      case state_e::local_user_active:
        return "local-user-active";
      case state_e::desktop_client_active:
        return "desktop-client-active";
      case state_e::game_mode_active:
        return "game-mode-active";
    }
    return "idle";
  }

  std::string_view role_token(role_e role) {
    return role == role_e::primary ? "primary" : "joined";
  }

  std::string_view join_reason_token(join_reason_e reason) {
    switch (reason) {
      case join_reason_e::clients:
        return "clients";
      case join_reason_e::local_user:
        return "local-user";
      case join_reason_e::none:
        break;
    }
    return {};
  }

  arrival_t session_arbiter_t::arrive(std::string_view id, bool local_user_active) {
    if (const auto it = std::ranges::find(clients_, id, &client_t::id); it != clients_.end()) {
      // It returns: the same role and displays (its grace period stops counting)
      it->lost = false;
      return {it->role, it->reason, true};
    }

    client_t client;
    client.id = std::string(id);
    client.order = next_order_++;
    if (!clients_.empty()) {
      client.role = role_e::joined;
      client.reason = join_reason_e::clients;
    } else if (local_user_active) {
      client.role = role_e::joined;
      client.reason = join_reason_e::local_user;
    }
    clients_.push_back(client);
    return {client.role, client.reason, false};
  }

  void session_arbiter_t::remove(std::string_view id) {
    std::erase_if(clients_, [id](const client_t &c) {
      return c.id == id;
    });
  }

  void session_arbiter_t::quit(std::string_view id) {
    remove(id);
  }

  void session_arbiter_t::lost(std::string_view id) {
    if (const auto it = std::ranges::find(clients_, id, &client_t::id); it != clients_.end()) {
      it->lost = true;
    }
  }

  void session_arbiter_t::grace_ended(std::string_view id) {
    if (const auto it = std::ranges::find(clients_, id, &client_t::id); it != clients_.end() && it->lost) {
      clients_.erase(it);
    }
  }

  void session_arbiter_t::enter_game_mode() {
    game_mode_ = true;
  }

  void session_arbiter_t::exit_game_mode() {
    game_mode_ = false;
  }

  state_e session_arbiter_t::state(bool local_user_active) const {
    if (game_mode_) {
      return state_e::game_mode_active;
    }
    if (!clients_.empty()) {
      return state_e::desktop_client_active;
    }
    return local_user_active ? state_e::local_user_active : state_e::idle;
  }

  const client_t *session_arbiter_t::find(std::string_view id) const {
    const auto it = std::ranges::find(clients_, id, &client_t::id);
    return it == clients_.end() ? nullptr : &*it;
  }

  std::optional<std::string_view> session_arbiter_t::game_mode_refusal(bool local_user_active) const {
    switch (state(local_user_active)) {
      case state_e::idle:
        return std::nullopt;
      case state_e::local_user_active:
        return "Host in use locally";
      case state_e::desktop_client_active:
        return "Desktop session active";
      case state_e::game_mode_active:
        return "Game Mode is running";
    }
    return std::nullopt;
  }

}  // namespace tessera::arbiter
