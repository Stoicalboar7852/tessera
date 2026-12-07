/**
 * @file host-helpers/common/include/tessera/display_groups.h
 * @brief Phase 5 (docs/phase-5-design.md, ADR 0011): every client's own group of virtual displays: names, where the
 *        groups go, keeping a confined mouse on its client's displays, and moving windows off a leaving group.
 *        Pure functions; the host makes the Windows calls.
 */
#pragma once

// standard includes
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// local includes
#include "tessera/multistream.h"

namespace tessera::groups {

  using multistream::rect_t;

  /// Longest client label (the pairing name is cut to this).
  constexpr std::size_t max_label_length = 24;

  /**
   * @brief The label for a client's displays: its pairing name, cut to max_label_length ("Client" if empty), with
   *        '~' and control characters as '-', followed by " 2", " 3", … if a connected client already uses that label.
   * @param name The name given at pairing.
   * @param used The labels of the other connected clients.
   */
  std::string client_label(std::string_view name, const std::vector<std::string> &used);

  /**
   * @brief Brief F4: `<label>-<n>` for each display, in stream order, with n counting from 1 left to right (by x,
   *        then y) in the client's arrangement.
   * @param label client_label().
   * @param rects The client's displays in stream order (multistream::layout()).
   */
  std::vector<std::string> display_names(std::string_view label, const std::vector<rect_t> &rects);

  /// Where a group goes relative to what is already there.
  enum class placement_e {
    right,  ///< To the right, top edges aligned with the rightmost display (the default).
    left,  ///< To the left, top edges aligned with the leftmost display.
    below,  ///< Below, left edges aligned with the lowest display.
  };

  /// "right", "left" or "below"; nullopt for anything else.
  std::optional<placement_e> parse_placement(std::string_view text);

  /// A group to place.
  struct group_t {
    std::vector<rect_t> rects;  ///< Its displays relative to the group (multistream::layout()).
    placement_e placement = placement_e::right;  ///< The primary group always goes right (Phase 2).
  };

  /**
   * @brief Where every group's displays go, in desktop coordinates.
   * @details The host's displays stay where they are. Each group, in order, goes beside everything placed before it
   *          (the host's displays and the earlier groups), so a group that leaves closes its gap.
   * @param host The host's own displays (the journaled layout), in desktop coordinates; may be empty.
   * @param groups In arrival order.
   * @return One list of rectangles per group, in the group's stream order.
   */
  std::vector<std::vector<rect_t>> arrange(const std::vector<rect_t> &host, const std::vector<group_t> &groups);

  /**
   * @brief The point nearest to (x, y) that lies on one of `rects` (the confined policy); (x, y) itself if it does.
   * @param rects Non-empty; desktop coordinates.
   */
  std::pair<std::int32_t, std::int32_t> confine(std::int32_t x, std::int32_t y, const std::vector<rect_t> &rects);

  /**
   * @brief A window moved from one display to another: at the same relative place, as large as before but no larger
   *        than the target, and inside it.
   * @param window The window's rectangle.
   * @param from The work area it leaves.
   * @param to The work area it goes to.
   */
  rect_t move_window(const rect_t &window, const rect_t &from, const rect_t &to);

}  // namespace tessera::groups
