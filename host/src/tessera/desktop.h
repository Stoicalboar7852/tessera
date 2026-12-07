/**
 * @file src/tessera/desktop.h
 * @brief [fork] Tessera: Phase 5, the desktop around the clients' displays: where they are, moving windows off a
 *        client's displays before they go (decision 5), and keeping a confined client's mouse on them (decision 7).
 */
#pragma once

// standard includes
#include <chrono>
#include <string>
#include <vector>

// local includes
#include "tessera/display_groups.h"

namespace tessera::host::desktop {

  /**
   * @brief Where displays are on the desktop.
   * @param gdi_names \\.\DISPLAYn of each.
   * @param work_area Their work areas (without the taskbar) instead of the whole displays.
   * @return One rectangle per name, in the same order; empty (0 × 0) for a display that isn't active.
   */
  std::vector<groups::rect_t> display_rects(const std::vector<std::string> &gdi_names, bool work_area = false);

  /**
   * @brief Moves the visible top-level windows on some displays to another one, at the same relative place and size
   *        (maximised stays maximised, minimised stays minimised). Hung windows are left alone.
   * @param from \\.\DISPLAYn of the displays that are about to go.
   * @param to \\.\DISPLAYn of the display that stays.
   * @return How many windows moved.
   */
  int move_windows(const std::vector<std::string> &from, const std::string &to);

  /**
   * @brief Keeps a client's mouse on its own displays (tessera_input_policy = confined).
   * @details Relative movement only: absolute positions already land on the client's own stream.
   */
  class confinement_t {
  public:
    explicit confinement_t(std::vector<std::string> displays);

    /**
     * @brief Shortens a relative movement so the cursor stays on the displays; moves it back onto the nearest one if
     *        something else (another client, the PC's own mouse) took it elsewhere.
     * @details Windows' pointer acceleration may still carry the cursor a little past an edge; the next movement
     *          brings it back.
     */
    void adjust(int &dx, int &dy);

  private:
    std::vector<std::string> displays_;
    std::vector<groups::rect_t> rects_;
    std::chrono::steady_clock::time_point refreshed_ {};
    std::chrono::steady_clock::time_point desktop_synced_ {};
  };

}  // namespace tessera::host::desktop
