/**
 * @file host-helpers/common/src/blanking.cpp
 * @brief Phase 4: the decisions about the host's monitors and input, and the layout with the monitors off.
 */
// standard includes
#include <algorithm>

// local includes
#include "tessera/blanking.h"

namespace tessera::blanking {

  std::optional<setting_e> parse_setting(std::string_view text) {
    if (text == "off") {
      return setting_e::off;
    }
    if (text == "on") {
      return setting_e::on;
    }
    if (text == "never") {
      return setting_e::never;
    }
    return std::nullopt;
  }

  std::string_view refusal_token(refusal_e refusal) {
    switch (refusal) {
      case refusal_e::local_user:
        return "local-user";
      case refusal_e::no_output:
        return "no-output";
      case refusal_e::not_allowed:
        return "not-allowed";
      case refusal_e::virtual_hid:
        return "virtual-hid";
      case refusal_e::failed:
        return "failed";
      case refusal_e::joined:
        return "joined";
      case refusal_e::none:
        break;
    }
    return {};
  }

  std::string_view decision_t::reply() const {
    if (!wanted) {
      return "off";
    }
    return refusal == refusal_e::none ? "on" : refusal_token(refusal);
  }

  std::optional<bool> parse_flag(std::string_view text) {
    if (text == "1") {
      return true;
    }
    if (text == "0") {
      return false;
    }
    return std::nullopt;
  }

  decision_t decide(std::optional<bool> client, setting_e setting, bool local_user_active) {
    decision_t decision;
    decision.wanted = client.value_or(setting == setting_e::on);
    if (!decision.wanted) {
      return decision;
    }
    if (setting == setting_e::never) {
      decision.refusal = refusal_e::not_allowed;
    } else if (local_user_active) {
      decision.refusal = refusal_e::local_user;
    }
    return decision;
  }

  result_t<display::topology_t> blanked_layout(const display::topology_t &wanted, const std::vector<std::string> &keep) {
    display::topology_t result;
    for (const auto &path : wanted.paths) {
      if (std::ranges::find(keep, path.gdi_name) != keep.end()) {
        result.paths.push_back(path);
      }
    }
    if (result.paths.empty()) {
      return make_error(tessera_code_e::unsafe, "blanking::blanked_layout", "no display the session streams is in the layout");
    }

    if (std::ranges::none_of(result.paths, &display::path_t::is_primary)) {
      // The first kept display in `keep`'s order becomes the primary
      const display::path_t *first = nullptr;
      for (const auto &name : keep) {
        const auto it = std::ranges::find(result.paths, name, &display::path_t::gdi_name);
        if (it != result.paths.end()) {
          first = &*it;
          break;
        }
      }
      const auto dx = first->position_x;
      const auto dy = first->position_y;
      for (auto &path : result.paths) {
        path.position_x -= dx;
        path.position_y -= dy;
      }
    }
    return result;
  }

  watch_e check_blanked(const display::topology_t &applied, const display::topology_t &now) {
    const auto same_target = [](const display::path_t &a, const display::path_t &b) {
      return a.adapter_path == b.adapter_path && a.target_id == b.target_id;
    };
    const auto in = [&same_target](const display::topology_t &topology, const display::path_t &path) {
      return std::ranges::any_of(topology.paths, [&](const display::path_t &p) {
        return same_target(p, path);
      });
    };
    if (!std::ranges::all_of(applied.paths, [&](const display::path_t &p) {
          return in(now, p);
        })) {
      return watch_e::released;
    }
    if (std::ranges::any_of(now.paths, [&](const display::path_t &p) {
          return !in(applied, p);
        })) {
      return watch_e::reblank;
    }
    return watch_e::held;
  }

}  // namespace tessera::blanking
