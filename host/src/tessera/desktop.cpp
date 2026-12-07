/**
 * @file src/tessera/desktop.cpp
 * @brief [fork] Tessera: Phase 5, the clients' displays on the desktop: rectangles, window moves, confinement.
 */
// platform includes
#ifndef NOMINMAX
  #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwmapi.h>

// standard includes
#include <algorithm>
#include <cstdint>
#include <future>
#include <thread>

// local includes
#include "desktop.h"
#include "src/logging.h"
#include "src/platform/windows/misc.h"
#include "tessera/win32.h"

using namespace std::literals;

namespace tessera::host::desktop {

  namespace {
    groups::rect_t to_rect(const RECT &r) {
      return {r.left, r.top, static_cast<std::uint32_t>(std::max<LONG>(r.right - r.left, 0)), static_cast<std::uint32_t>(std::max<LONG>(r.bottom - r.top, 0))};
    }

    RECT to_win(const groups::rect_t &r) {
      return {r.x, r.y, static_cast<LONG>(r.x + static_cast<std::int64_t>(r.width)), static_cast<LONG>(r.y + static_cast<std::int64_t>(r.height))};
    }

    struct monitor_t {
      HMONITOR handle = nullptr;
      std::string gdi_name;
      RECT monitor {};
      RECT work {};
      bool primary = false;
    };

    std::vector<monitor_t> monitors() {
      std::vector<monitor_t> result;
      EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR handle, HDC, LPRECT, LPARAM data) -> BOOL {
        MONITORINFOEXW info {};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(handle, &info)) {
          auto &list = *reinterpret_cast<std::vector<monitor_t> *>(data);
          list.push_back({handle, win32::to_utf8(info.szDevice), info.rcMonitor, info.rcWork, (info.dwFlags & MONITORINFOF_PRIMARY) != 0});
        }
        return TRUE;
      }, reinterpret_cast<LPARAM>(&result));
      return result;
    }

    /// A window the user sees and can move: visible, not owned, not cloaked (hidden UWP frames), not hung.
    bool movable(HWND window) {
      if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) != nullptr || IsHungAppWindow(window)) {
        return false;
      }
      DWORD cloaked = 0;
      if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
      }
      return true;
    }

    struct move_t {
      std::vector<monitor_t> from;
      monitor_t to;
      POINT workspace_offset {};  ///< Workspace coordinates (WINDOWPLACEMENT) are screen coordinates minus this.
      int moved = 0;
    };

    void move_window(HWND window, const monitor_t &from, move_t &move) {
      const auto from_work = to_rect(from.work);
      const auto to_work = to_rect(move.to.work);
      WINDOWPLACEMENT placement {};
      placement.length = sizeof(placement);
      if (!GetWindowPlacement(window, &placement)) {
        return;
      }
      if (placement.showCmd == SW_SHOWMAXIMIZED || placement.showCmd == SW_SHOWMINIMIZED || placement.showCmd == SW_MINIMIZE || IsZoomed(window) || IsIconic(window)) {
        // The restored position decides the display a maximised or minimised window belongs to
        const bool tool = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0;
        const POINT offset = tool ? POINT {0, 0} : move.workspace_offset;
        RECT normal = placement.rcNormalPosition;
        OffsetRect(&normal, offset.x, offset.y);
        RECT moved = to_win(groups::move_window(to_rect(normal), from_work, to_work));
        OffsetRect(&moved, -offset.x, -offset.y);
        placement.rcNormalPosition = moved;
        placement.flags = 0;
        if (SetWindowPlacement(window, &placement)) {
          ++move.moved;
        }
        return;
      }
      RECT rect {};
      if (!GetWindowRect(window, &rect)) {
        return;
      }
      const auto moved = groups::move_window(to_rect(rect), from_work, to_work);
      if (SetWindowPos(window, nullptr, moved.x, moved.y, static_cast<int>(moved.width), static_cast<int>(moved.height), SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS)) {
        ++move.moved;
      }
    }

    BOOL CALLBACK move_if_on(HWND window, LPARAM data) {
      auto &move = *reinterpret_cast<move_t *>(data);
      if (!movable(window)) {
        return TRUE;
      }
      const HMONITOR on = MonitorFromWindow(window, MONITOR_DEFAULTTONULL);
      const auto it = std::ranges::find(move.from, on, &monitor_t::handle);
      if (on != nullptr && it != move.from.end()) {
        move_window(window, *it, move);
      }
      return TRUE;
    }

    /// The thread's desktop becomes the input desktop (the host runs as SYSTEM; the user's windows are there).
    void use_input_desktop() {
      platf::syncThreadDesktop();
    }
  }  // namespace

  std::vector<groups::rect_t> display_rects(const std::vector<std::string> &gdi_names, bool work_area) {
    const auto list = monitors();
    std::vector<groups::rect_t> rects;
    for (const auto &name : gdi_names) {
      const auto it = std::ranges::find(list, name, &monitor_t::gdi_name);
      rects.push_back(it == list.end() ? groups::rect_t {} : to_rect(work_area ? it->work : it->monitor));
    }
    return rects;
  }

  int move_windows(const std::vector<std::string> &from, const std::string &to) {
    // On a thread of its own: it switches to the input desktop, and a window that stops answering mustn't hold the host
    auto done = std::make_shared<std::promise<int>>();
    auto result = done->get_future();
    std::thread {[from, to, done]() {
      use_input_desktop();
      move_t move;
      for (auto &monitor : monitors()) {
        if (std::ranges::find(from, monitor.gdi_name) != from.end()) {
          move.from.push_back(monitor);
        } else if (monitor.gdi_name == to) {
          move.to = monitor;
        }
        if (monitor.primary) {
          move.workspace_offset = {monitor.work.left - monitor.monitor.left, monitor.work.top - monitor.monitor.top};
        }
      }
      if (!move.from.empty() && move.to.handle != nullptr) {
        EnumWindows(move_if_on, reinterpret_cast<LPARAM>(&move));
      }
      done->set_value(move.moved);
    }}.detach();

    if (result.wait_for(3s) != std::future_status::ready) {
      BOOST_LOG(warning) << "Multistream: moving the windows took too long; going on"sv;
      return 0;
    }
    return result.get();
  }

  confinement_t::confinement_t(std::vector<std::string> displays):
      displays_ {std::move(displays)} {
  }

  void confinement_t::adjust(int &dx, int &dy) {
    const auto now = std::chrono::steady_clock::now();
    if (now - refreshed_ > 1s) {
      // The layout changes when clients come and go
      rects_ = display_rects(displays_);
      std::erase_if(rects_, [](const groups::rect_t &r) {
        return r.width == 0 || r.height == 0;
      });
      refreshed_ = now;
    }
    if (rects_.empty()) {
      return;
    }
    POINT cursor {};
    if (!GetCursorPos(&cursor)) {
      // The input desktop changed (Ctrl+Alt+Del, the lock screen): follow it, at most once a second
      if (now - desktop_synced_ < 1s) {
        return;
      }
      desktop_synced_ = now;
      use_input_desktop();
      if (!GetCursorPos(&cursor)) {
        return;
      }
    }
    const auto x = static_cast<std::int32_t>(std::clamp<std::int64_t>(static_cast<std::int64_t>(cursor.x) + dx, INT32_MIN, INT32_MAX));
    const auto y = static_cast<std::int32_t>(std::clamp<std::int64_t>(static_cast<std::int64_t>(cursor.y) + dy, INT32_MIN, INT32_MAX));
    const auto [cx, cy] = groups::confine(x, y, rects_);
    if (cx != x || cy != y) {
      dx = cx - cursor.x;
      dy = cy - cursor.y;
    }
  }

}  // namespace tessera::host::desktop
