/**
 * @file host-helpers/tests/display_groups_test.cpp
 * @brief Unit tests for Phase 5's display groups: labels, names, placement, confinement and window moves.
 */
// lib includes
#include <gtest/gtest.h>

// local includes
#include "tessera/display_groups.h"

using namespace tessera::groups;

namespace {
  rect_t r(std::int32_t x, std::int32_t y, std::uint32_t w, std::uint32_t h) {
    return {x, y, w, h};
  }
}  // namespace

TEST(DisplayGroups, ClientLabel) {
  EXPECT_EQ(client_label("Mac", {}), "Mac");
  EXPECT_EQ(client_label("Mac", {"Phone"}), "Mac");
  EXPECT_EQ(client_label("Mac", {"Mac"}), "Mac 2");
  EXPECT_EQ(client_label("Mac", {"Mac", "Mac 2"}), "Mac 3");
  EXPECT_EQ(client_label("Mac", {"Mac 2"}), "Mac");
  EXPECT_EQ(client_label("", {}), "Client");
  EXPECT_EQ(client_label("", {"Client"}), "Client 2");
  EXPECT_EQ(client_label("a~b	c", {}), "a-b-c");

  // Cut to 24 bytes, never inside a character
  EXPECT_EQ(client_label("abcdefghijklmnopqrstuvwxyz", {}), "abcdefghijklmnopqrstuvwx");
  EXPECT_EQ(client_label("abcdefghijklmnopqrstuvw\xC3\xA9xyz", {}), "abcdefghijklmnopqrstuvw");
  EXPECT_EQ(client_label("abcdefghijklmnopqrstuv\xC3\xA9xyz", {}), "abcdefghijklmnopqrstuv\xC3\xA9");
}

TEST(DisplayGroups, NamesCountLeftToRight) {
  // Stream order differs from left to right
  EXPECT_EQ(display_names("Mac", {r(1920, 0, 1920, 1080), r(0, 0, 1920, 1080)}),
            (std::vector<std::string> {"Mac-2", "Mac-1"}));
  // Same x: top first
  EXPECT_EQ(display_names("Mac", {r(0, 1080, 1920, 1080), r(0, 0, 1920, 1080), r(1920, 0, 1920, 1080)}),
            (std::vector<std::string> {"Mac-2", "Mac-1", "Mac-3"}));
  EXPECT_EQ(display_names("Phone", {r(0, 0, 2400, 1080)}), (std::vector<std::string> {"Phone-1"}));
  EXPECT_TRUE(display_names("Mac", {}).empty());
}

TEST(DisplayGroups, ParsePlacement) {
  EXPECT_EQ(parse_placement("right"), placement_e::right);
  EXPECT_EQ(parse_placement("left"), placement_e::left);
  EXPECT_EQ(parse_placement("below"), placement_e::below);
  EXPECT_FALSE(parse_placement("above").has_value());
  EXPECT_FALSE(parse_placement("").has_value());
  EXPECT_FALSE(parse_placement("Right").has_value());
}

TEST(DisplayGroups, ArrangeWithoutHostDisplays) {
  // The host's monitors are off: the first group stays where its layout puts it
  const auto placed = arrange({}, {{{r(0, 0, 1920, 1080), r(1920, 0, 1920, 1080)}}});
  ASSERT_EQ(placed.size(), 1u);
  EXPECT_EQ(placed[0], (std::vector<rect_t> {r(0, 0, 1920, 1080), r(1920, 0, 1920, 1080)}));
}

TEST(DisplayGroups, ArrangeRight) {
  const std::vector<rect_t> host {r(0, 0, 2560, 1440), r(2560, -200, 1080, 1920)};
  // The client's leftmost display sits lower in its own layout: its top edge meets the anchor's
  const group_t group {{r(1920, 0, 2560, 1440), r(0, 200, 1920, 1080)}, placement_e::right};
  const auto placed = arrange(host, {group});
  ASSERT_EQ(placed.size(), 1u);
  EXPECT_EQ(placed[0], (std::vector<rect_t> {r(5560, -400, 2560, 1440), r(3640, -200, 1920, 1080)}));
}

TEST(DisplayGroups, ArrangeLeft) {
  const std::vector<rect_t> host {r(0, 0, 2560, 1440)};
  const group_t group {{r(0, 0, 1920, 1080), r(1920, 100, 1280, 720)}, placement_e::left};
  const auto placed = arrange(host, {group});
  ASSERT_EQ(placed.size(), 1u);
  // The rightmost display's right edge meets x = 0 and its top edge is level with the host's
  EXPECT_EQ(placed[0], (std::vector<rect_t> {r(-3200, -100, 1920, 1080), r(-1280, 0, 1280, 720)}));
}

TEST(DisplayGroups, ArrangeBelow) {
  const std::vector<rect_t> host {r(0, 0, 2560, 1440), r(2560, 0, 1920, 1080)};
  const group_t group {{r(0, 0, 1920, 1080), r(1920, 0, 1920, 1080)}, placement_e::below};
  const auto placed = arrange(host, {group});
  ASSERT_EQ(placed.size(), 1u);
  EXPECT_EQ(placed[0], (std::vector<rect_t> {r(0, 1440, 1920, 1080), r(1920, 1440, 1920, 1080)}));
}

TEST(DisplayGroups, ArrangeSeveralGroupsAndCloseGaps) {
  const std::vector<rect_t> host {r(0, 0, 2560, 1440)};
  const group_t a {{r(0, 0, 1920, 1080), r(1920, 0, 1920, 1080)}, placement_e::right};
  const group_t b {{r(0, 0, 2400, 1080)}, placement_e::right};
  const group_t c {{r(0, 0, 1280, 800)}, placement_e::left};

  const auto all = arrange(host, {a, b, c});
  ASSERT_EQ(all.size(), 3u);
  EXPECT_EQ(all[0], (std::vector<rect_t> {r(2560, 0, 1920, 1080), r(4480, 0, 1920, 1080)}));
  EXPECT_EQ(all[1], (std::vector<rect_t> {r(6400, 0, 2400, 1080)}));
  EXPECT_EQ(all[2], (std::vector<rect_t> {r(-1280, 0, 1280, 800)}));

  // a leaves: b moves into its place
  const auto without_a = arrange(host, {b, c});
  ASSERT_EQ(without_a.size(), 2u);
  EXPECT_EQ(without_a[0], (std::vector<rect_t> {r(2560, 0, 2400, 1080)}));
  EXPECT_EQ(without_a[1], all[2]);
}

TEST(DisplayGroups, ArrangeKeepsEmptyGroups) {
  const auto placed = arrange({r(0, 0, 1920, 1080)}, {{}, {{r(0, 0, 1280, 720)}}});
  ASSERT_EQ(placed.size(), 2u);
  EXPECT_TRUE(placed[0].empty());
  EXPECT_EQ(placed[1], (std::vector<rect_t> {r(1920, 0, 1280, 720)}));
}

TEST(DisplayGroups, Confine) {
  const std::vector<rect_t> rects {r(2560, 0, 1920, 1080), r(4480, 200, 1920, 1080)};
  using point = std::pair<std::int32_t, std::int32_t>;
  // On a display: unchanged, edges included
  EXPECT_EQ(confine(3000, 500, rects), (point {3000, 500}));
  EXPECT_EQ(confine(2560, 0, rects), (point {2560, 0}));
  EXPECT_EQ(confine(6399, 1279, rects), (point {6399, 1279}));
  // Off to the left, onto the host's monitor
  EXPECT_EQ(confine(100, 500, rects), (point {2560, 500}));
  // Past the right and bottom edges
  EXPECT_EQ(confine(7000, 2000, rects), (point {6399, 1279}));
  // Above the second display, nearer to it than to the first
  EXPECT_EQ(confine(6000, 100, rects), (point {6000, 200}));
  // Below the first display, nearer to it
  EXPECT_EQ(confine(3000, 1100, rects), (point {3000, 1079}));
  // Nothing to confine to
  EXPECT_EQ(confine(5, 6, {}), (point {5, 6}));
}

TEST(DisplayGroups, MoveWindow) {
  const auto from = r(2560, 0, 1920, 1040);
  const auto to = r(0, 0, 1280, 680);

  // Same relative place, same size
  EXPECT_EQ(move_window(r(2560 + 192, 104, 640, 480), from, to), r(128, 68, 640, 480));
  // Larger than the target: as large as the target
  EXPECT_EQ(move_window(r(2560, 0, 1920, 1040), from, to), r(0, 0, 1280, 680));
  // Would stick out: pushed inside
  EXPECT_EQ(move_window(r(2560 + 1800, 900, 640, 480), from, to), r(640, 200, 640, 480));
  // Partly off the leaving display to the left
  EXPECT_EQ(move_window(r(2400, -50, 640, 480), from, to), r(0, 0, 640, 480));
  // A target with a negative origin
  EXPECT_EQ(move_window(r(2560, 0, 800, 600), from, r(-1920, -100, 1920, 1080)), r(-1920, -100, 800, 600));
}
