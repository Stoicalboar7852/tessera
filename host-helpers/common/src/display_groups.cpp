/**
 * @file host-helpers/common/src/display_groups.cpp
 * @brief Phase 5: names, placement, confinement and window moves for the clients' display groups.
 */
// standard includes
#include <algorithm>
#include <numeric>
#include <tuple>

// local includes
#include "tessera/display_groups.h"

namespace tessera::groups {

  namespace {
    std::int64_t right_edge(const rect_t &r) {
      return static_cast<std::int64_t>(r.x) + r.width;
    }

    std::int64_t bottom_edge(const rect_t &r) {
      return static_cast<std::int64_t>(r.y) + r.height;
    }


    /// Cuts a UTF-8 string to at most `bytes` bytes without splitting a character.
    std::string cut_utf8(std::string_view text, std::size_t bytes) {
      if (text.size() <= bytes) {
        return std::string(text);
      }
      auto end = bytes;
      while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
        --end;
      }
      return std::string(text.substr(0, end));
    }
  }  // namespace

  std::string client_label(std::string_view name, const std::vector<std::string> &used) {
    auto base = name.empty() ? std::string("Client") : cut_utf8(name, max_label_length);
    // The reply joins the names with '~' (TesseraNames)
    std::ranges::replace_if(base, [](char c) {
      return c == '~' || static_cast<unsigned char>(c) < 0x20 || c == 0x7F;
    }, '-');
    if (std::ranges::find(used, base) == used.end()) {
      return base;
    }
    for (int n = 2;; ++n) {
      auto candidate = base + ' ' + std::to_string(n);
      if (std::ranges::find(used, candidate) == used.end()) {
        return candidate;
      }
    }
  }

  std::vector<std::string> display_names(std::string_view label, const std::vector<rect_t> &rects) {
    std::vector<std::size_t> order(rects.size());
    std::iota(order.begin(), order.end(), 0);
    std::ranges::stable_sort(order, [&rects](std::size_t a, std::size_t b) {
      return std::tie(rects[a].x, rects[a].y) < std::tie(rects[b].x, rects[b].y);
    });
    std::vector<std::string> names(rects.size());
    for (std::size_t n = 0; n < order.size(); ++n) {
      names[order[n]] = std::string(label) + '-' + std::to_string(n + 1);
    }
    return names;
  }

  std::optional<placement_e> parse_placement(std::string_view text) {
    if (text == "right") {
      return placement_e::right;
    }
    if (text == "left") {
      return placement_e::left;
    }
    if (text == "below") {
      return placement_e::below;
    }
    return std::nullopt;
  }

  std::vector<std::vector<rect_t>> arrange(const std::vector<rect_t> &host, const std::vector<group_t> &groups) {
    std::vector<rect_t> placed = host;  // Everything placed so far
    std::vector<std::vector<rect_t>> result;
    for (const auto &group : groups) {
      std::vector<rect_t> rects = group.rects;
      if (rects.empty()) {
        result.emplace_back();
        continue;
      }
      std::int64_t block_x = 0;
      std::int64_t block_y = 0;
      if (!placed.empty()) {
        switch (group.placement) {
          case placement_e::right:
            {
              // Its leftmost display's top edge level with the rightmost display's
              const auto &anchor = *std::ranges::max_element(placed, {}, right_edge);
              const auto &first = *std::ranges::min_element(rects, {}, &rect_t::x);
              block_x = right_edge(anchor);
              block_y = static_cast<std::int64_t>(anchor.y) - first.y;
              break;
            }
          case placement_e::left:
            {
              // Its rightmost display's top edge level with the leftmost display's
              const auto &anchor = *std::ranges::min_element(placed, {}, &rect_t::x);
              const auto &last = *std::ranges::max_element(rects, {}, right_edge);
              block_x = static_cast<std::int64_t>(anchor.x) - right_edge(last);
              block_y = static_cast<std::int64_t>(anchor.y) - last.y;
              break;
            }
          case placement_e::below:
            {
              // Its top display's left edge level with the lowest display's
              const auto &anchor = *std::ranges::max_element(placed, {}, bottom_edge);
              const auto &top = *std::ranges::min_element(rects, {}, &rect_t::y);
              block_x = static_cast<std::int64_t>(anchor.x) - top.x;
              block_y = bottom_edge(anchor);
              break;
            }
        }
      }
      for (auto &r : rects) {
        r.x = static_cast<std::int32_t>(block_x + r.x);
        r.y = static_cast<std::int32_t>(block_y + r.y);
        placed.push_back(r);
      }
      result.push_back(std::move(rects));
    }
    return result;
  }

  std::pair<std::int32_t, std::int32_t> confine(std::int32_t x, std::int32_t y, const std::vector<rect_t> &rects) {
    std::pair<std::int32_t, std::int32_t> best {x, y};
    std::int64_t best_distance = -1;
    for (const auto &r : rects) {
      if (r.width == 0 || r.height == 0) {
        continue;
      }
      const auto right = static_cast<std::int64_t>(r.x) + r.width - 1;
      const auto bottom = static_cast<std::int64_t>(r.y) + r.height - 1;
      const auto cx = std::clamp<std::int64_t>(x, r.x, right);
      const auto cy = std::clamp<std::int64_t>(y, r.y, bottom);
      const auto dx = cx - x;
      const auto dy = cy - y;
      const auto distance = dx * dx + dy * dy;
      if (best_distance < 0 || distance < best_distance) {
        best_distance = distance;
        best = {static_cast<std::int32_t>(cx), static_cast<std::int32_t>(cy)};
      }
    }
    return best;
  }

  rect_t move_window(const rect_t &window, const rect_t &from, const rect_t &to) {
    rect_t moved;
    moved.width = std::min(window.width, to.width);
    moved.height = std::min(window.height, to.height);

    // The same relative place, scaled to the target
    const auto scale = [](std::int64_t offset, std::uint32_t from_size, std::uint32_t to_size) {
      return from_size == 0 ? 0 : offset * to_size / from_size;
    };
    std::int64_t x = to.x + scale(static_cast<std::int64_t>(window.x) - from.x, from.width, to.width);
    std::int64_t y = to.y + scale(static_cast<std::int64_t>(window.y) - from.y, from.height, to.height);

    // Inside the target
    x = std::clamp<std::int64_t>(x, to.x, static_cast<std::int64_t>(to.x) + to.width - moved.width);
    y = std::clamp<std::int64_t>(y, to.y, static_cast<std::int64_t>(to.y) + to.height - moved.height);
    moved.x = static_cast<std::int32_t>(x);
    moved.y = static_cast<std::int32_t>(y);
    return moved;
  }

}  // namespace tessera::groups
