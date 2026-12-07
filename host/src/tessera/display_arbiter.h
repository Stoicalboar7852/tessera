/**
 * @file src/tessera/display_arbiter.h
 * @brief [fork] Tessera: Phase 5, the one owner of the display layout while clients have virtual displays
 *        (docs/phase-5-design.md decision 4, ADR 0011).
 */
#pragma once

// standard includes
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// local includes
#include "display_group.h"
#include "tessera/blanking.h"
#include "tessera/display_groups.h"
#include "tessera/display_topology.h"
#include "tessera/result.h"
#include "tessera/state_journal.h"

namespace tessera::host {

  /**
   * @brief Journals the host's own layout once, keeps one display group per client, and makes every arrival or
   *        departure one display change computed from the host's layout plus the groups in arrival order.
   * @details The primary client's group goes to the right of the host's monitors and its first display may become
   *          the main display; each joined group goes beside everything before it (`placement`). Monitors-off is the
   *          primary's and is recomputed with each change. When the last group goes, the journaled layout comes back.
   *          Not thread-safe: the host guards it.
   */
  class display_arbiter_t {
  public:
    /// The host's settings, read at each change.
    struct settings_t {
      bool make_primary = true;  ///< tessera_make_primary
      std::string adapter_name;  ///< Sunshine's adapter_name
      groups::placement_e placement = groups::placement_e::right;  ///< tessera_join_placement
    };

    struct request_t {
      std::string client_id;  ///< The client (its certificate).
      std::string client_name;  ///< Its pairing name.
      std::string client_cert;  ///< PEM, for the monitors' stable IDs.
      std::vector<multistream::client_display_t> clients;  ///< Its monitors, in stream order.
      bool primary = false;  ///< The primary client (session_arbiter).
      bool blank = false;  ///< Phase 4: the host's monitors off (primary only).
    };

    struct acquired_t {
      std::vector<std::string> displays;  ///< \\.\DISPLAYn, stream order.
      std::vector<std::string> names;  ///< `<label>-<n>`, stream order.
      bool reused = false;  ///< The client returned to the displays it had.
      bool blanked = false;  ///< The host's monitors are off.
      blanking::refusal_e blank_refusal = blanking::refusal_e::none;  ///< Why not, if asked for.
    };

    /// A client's group, for the web UI and the log.
    struct group_info_t {
      std::string client_id;
      std::string label;
      bool primary = false;
      std::vector<std::string> names;
      std::vector<std::string> displays;
    };

    display_arbiter_t() = default;
    ~display_arbiter_t();

    display_arbiter_t(const display_arbiter_t &) = delete;
    display_arbiter_t &operator=(const display_arbiter_t &) = delete;

    /**
     * @brief A client's displays: the ones it has if it returns with the same monitors, otherwise new ones (replacing
     *        only its own).
     */
    result_t<acquired_t> acquire(const request_t &request, const settings_t &settings);

    /**
     * @brief The client's displays go: windows on them move to the main display of what remains, then they are removed
     *        and the layout closes the gap (or, for the last group, the journaled layout comes back).
     */
    void release(std::string_view client_id, const settings_t &settings);

    /// Every group goes and the journaled layout comes back.
    void release_all();

    /**
     * @brief Phase 4: while the host's monitors are off, turns them off again if Windows turned one on.
     * @return false once there is nothing more to watch.
     */
    bool keep_blanked();

    /**
     * @brief Something else (Sunshine's own display configuration) changed the host's monitors: takes the host's
     *        layout as it is now and places the groups beside it again.
     */
    void host_layout_changed(const settings_t &settings);

    /// The client has displays.
    bool has(std::string_view client_id) const;

    /// The client's \\.\DISPLAYn, or empty.
    std::vector<std::string> displays_of(std::string_view client_id) const;

    /// The groups in arrival order.
    std::vector<group_info_t> groups() const;

    bool empty() const {
      return groups_.empty();
    }

  private:
    struct group_t {
      std::string client_id;
      std::string label;
      bool primary = false;
      std::unique_ptr<display_group_t> displays;
    };

    /// The layout for `groups` (and the host's monitors unless they are off).
    display::topology_t layout(const std::vector<const group_t *> &groups, bool blank, const settings_t &settings) const;

    /// Applies the layout of all groups; with the host's monitors off if the primary asked and that works.
    status_t apply(const settings_t &settings);

    /// Brings the journaled layout back and ends the journal entry.
    void restore_host_layout();

    std::vector<group_t> groups_;  ///< Arrival order.
    display::topology_t host_;  ///< The host's own layout, journaled.
    std::optional<state::state_journal_t> journal_;
    std::string journal_id_;
    display::topology_t applied_;  ///< The last layout applied.
    bool blank_wanted_ = false;  ///< The primary asked for the monitors off, and nothing ended that.
    bool blanked_ = false;  ///< The host's monitors are off now.
    blanking::refusal_e blank_refusal_ = blanking::refusal_e::none;
    int reblanks_ = 0;
  };

}  // namespace tessera::host
