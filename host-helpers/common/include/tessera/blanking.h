/**
 * @file host-helpers/common/include/tessera/blanking.h
 * @brief Phase 4 (docs/phase-4-design.md): whether a session turns the host's monitors off and locks its keyboard
 *        and mouse, and the layout with the monitors off. Pure rules; the host makes the Windows calls.
 */
#pragma once

// standard includes
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// local includes
#include "tessera/display_topology.h"
#include "tessera/result.h"

namespace tessera::blanking {

  /// A host setting (`tessera_blank_monitors`, `tessera_lock_input`).
  enum class setting_e {
    off,  ///< Only for clients that ask (the default).
    on,  ///< Also for clients that don't say (stock Moonlight).
    never,  ///< Never, even for clients that ask.
  };

  /// "off", "on" or "never"; nullopt for anything else.
  std::optional<setting_e> parse_setting(std::string_view text);

  /// Why the host doesn't do what was wanted (the reply's tokens, protocol/multistream.md).
  enum class refusal_e {
    none,
    local_user,  ///< Someone used the PC recently ("local-user").
    no_output,  ///< No monitor would stay active ("no-output").
    not_allowed,  ///< The host's setting is `never` ("not-allowed").
    virtual_hid,  ///< The host's input goes through virtual HID devices, which the lock can't tell apart ("virtual-hid").
    joined,  ///< Phase 5: the client joined beside another client or the local user; only the primary may ("joined").
    failed,  ///< Windows refused the change ("failed").
  };

  /// The reply token for a refusal; empty for none.
  std::string_view refusal_token(refusal_e refusal);

  /// What the host does about one feature in one session.
  struct decision_t {
    bool wanted = false;  ///< The client asked for it, or the host setting is `on` and the client didn't say.
    refusal_e refusal = refusal_e::none;  ///< Why it isn't done although wanted.

    /// The feature is on for the session.
    bool active() const {
      return wanted && refusal == refusal_e::none;
    }

    /// The reply value: "on", "off" or the refusal token.
    std::string_view reply() const;
  };

  /// A launch parameter (`tmsblank`, `tmslock`): "1" or "0"; nullopt when absent or anything else.
  std::optional<bool> parse_flag(std::string_view text);

  /**
   * @brief Decides one feature for a session.
   * @param client The client's choice, nullopt if it didn't send one.
   * @param setting The host's setting for the feature.
   * @param local_user_active Someone used the PC recently (input_lock.h).
   * @return Wanted if the client asked (or didn't say and the setting is `on`); refused for `never` and a local user.
   */
  decision_t decide(std::optional<bool> client, setting_e setting, bool local_user_active);

  /**
   * @brief The layout with the host's monitors off: `wanted` with only the displays in `keep` active.
   *
   * `keep` holds the GDI names (\\.\DISPLAYn) the session streams: its virtual displays, or the physical monitor an
   * ordinary session captures. If none of them is at (0, 0), the layout is moved so the first one is (Windows' primary
   * is the display at the origin).
   *
   * @return The layout, or an error (`unsafe`) if no display would stay active.
   */
  result_t<display::topology_t> blanked_layout(const display::topology_t &wanted, const std::vector<std::string> &keep);

  /// What the layout says while the host's monitors should be off.
  enum class watch_e {
    held,  ///< Only the session's displays are active.
    reblank,  ///< Windows turned another display on by itself (as it does for a monitor that wakes up late); every
              ///< display of the session is still active.
    released,  ///< A display of the session is no longer active: someone restored the layout on purpose (the
               ///< emergency hotkey, recover.exe). Leave it.
  };

  /**
   * @brief Compares the current layout with the blanked one the session applied.
   * @details Displays are matched by adapter and target (GDI names may change).
   */
  watch_e check_blanked(const display::topology_t &applied, const display::topology_t &now);

}  // namespace tessera::blanking
