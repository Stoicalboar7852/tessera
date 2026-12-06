/**
 * @file src/tessera/local_input.cpp
 * @brief [fork] Tessera: Phase 4, whether someone uses the PC, and the lock on its own keyboard and mouse.
 */
// platform includes
#ifndef NOMINMAX
  #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wtsapi32.h>

// standard includes
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cwchar>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

// local includes
#include "local_input.h"
#include "src/config.h"
#include "src/logging.h"
#include "tessera/input_lock.h"
#include "tessera/win32.h"

using namespace std::literals;

namespace tessera::host::local_input {

  namespace {
    constexpr UINT msg_lock = WM_APP + 1;  ///< To the input window: wParam 1 locks, 0 unlocks.
    constexpr UINT msg_emergency = WM_APP + 2;  ///< From the keyboard hook: physical Ctrl+Alt+Shift+F12.
    constexpr UINT_PTR rehook_timer = 1;  ///< Installs the hooks again while locked.
    /// Windows silently removes a low-level hook that answers too slowly; installing them again this often covers that.
    constexpr UINT rehook_ms = 5000;

    /// steady_clock milliseconds of the last physical keyboard or mouse input; -1 if none seen. Starts at Windows'
    /// last input before the host started (which may have been injected: that errs towards "someone is here").
    std::atomic<std::int64_t> last_physical_ms {-1};
    std::atomic_bool lock_wanted {false};  ///< A session wants the lock (set_locked).
    std::atomic_bool hooks_dropping {false};  ///< The hooks drop physical input now.
    std::atomic<HWND> input_window {nullptr};  ///< The input thread's message-only window, once it exists.

    std::atomic_bool started {false};  ///< The input thread was started (it runs until the host exits).

    // Used on the input thread only (the hooks are called on it)
    HHOOK keyboard_hook = nullptr;  ///< WH_KEYBOARD_LL while locked.
    HHOOK mouse_hook = nullptr;  ///< WH_MOUSE_LL while locked.
    input_lock::modifiers_t held;  ///< Physical modifiers, for the emergency combination.
    std::unordered_map<HANDLE, bool> physical_devices;  ///< Raw Input device -> someone's keyboard or mouse.

    /// Milliseconds on the steady clock.
    std::int64_t now_ms() {
      return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    /// The device interface path of a Raw Input device; empty if Windows doesn't say.
    std::string device_name(HANDLE device) {
      UINT length = 0;
      if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, nullptr, &length) != 0 || length == 0) {
        return {};
      }
      std::wstring name(length, L'\0');
      if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, name.data(), &length) == static_cast<UINT>(-1)) {
        return {};
      }
      name.resize(wcsnlen(name.c_str(), name.size()));
      return win32::to_utf8(name);
    }

    /// Notes the time of physical input; injected input and the host's virtual devices don't count.
    void on_raw_input(HRAWINPUT handle) {
      RAWINPUTHEADER header {};
      UINT size = sizeof(header);
      if (GetRawInputData(handle, RID_HEADER, &header, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) {
        return;
      }
      bool physical = false;
      if (header.hDevice != nullptr) {
        auto it = physical_devices.find(header.hDevice);
        if (it == physical_devices.end()) {
          it = physical_devices.emplace(header.hDevice, input_lock::is_physical_input(true, device_name(header.hDevice))).first;
        }
        physical = it->second;
      }
      if (physical) {
        last_physical_ms.store(now_ms(), std::memory_order_relaxed);
      }
    }

    /// The lock's keyboard hook: drops physical keys; physical Ctrl+Alt+Shift+F12 ends the lock.
    LRESULT CALLBACK keyboard_proc(int code, WPARAM wparam, LPARAM lparam) {
      if (code == HC_ACTION && hooks_dropping.load(std::memory_order_relaxed)) {
        const auto *event = reinterpret_cast<const KBDLLHOOKSTRUCT *>(lparam);
        const bool down = wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN;
        switch (input_lock::filter_key(held, event->vkCode, down, (event->flags & LLKHF_INJECTED) != 0)) {
          case input_lock::key_verdict_e::pass:
            break;
          case input_lock::key_verdict_e::drop:
            return 1;
          case input_lock::key_verdict_e::unlock:
            // Nothing slow in a hook: the input thread ends the lock and passes the hotkey on
            PostMessageW(input_window.load(), msg_emergency, 0, 0);
            return 1;
        }
      }
      return CallNextHookEx(nullptr, code, wparam, lparam);
    }

    /// The lock's mouse hook: drops physical mouse input.
    LRESULT CALLBACK mouse_proc(int code, WPARAM wparam, LPARAM lparam) {
      if (code == HC_ACTION && hooks_dropping.load(std::memory_order_relaxed)) {
        const auto *event = reinterpret_cast<const MSLLHOOKSTRUCT *>(lparam);
        if (!input_lock::mouse_passes((event->flags & LLMHF_INJECTED) != 0)) {
          return 1;
        }
      }
      return CallNextHookEx(nullptr, code, wparam, lparam);
    }

    /// Removes the hooks.
    void remove_hooks() {
      if (keyboard_hook) {
        UnhookWindowsHookEx(keyboard_hook);
        keyboard_hook = nullptr;
      }
      if (mouse_hook) {
        UnhookWindowsHookEx(mouse_hook);
        mouse_hook = nullptr;
      }
    }

    /// Installs a new pair of hooks before removing the old pair, so no input slips through in between.
    bool install_hooks() {
      const HMODULE module = GetModuleHandleW(nullptr);
      const HHOOK keyboard = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard_proc, module, 0);
      const HHOOK mouse = SetWindowsHookExW(WH_MOUSE_LL, mouse_proc, module, 0);
      if (!keyboard || !mouse) {
        const auto last_error = GetLastError();
        if (keyboard) {
          UnhookWindowsHookEx(keyboard);
        }
        if (mouse) {
          UnhookWindowsHookEx(mouse);
        }
        BOOST_LOG(error) << "Tessera: installing the input lock's hooks failed (error "sv << last_error << ')';
        return keyboard_hook && mouse_hook;  // the old pair, if any, still works
      }
      remove_hooks();
      keyboard_hook = keyboard;
      mouse_hook = mouse;
      return true;
    }

    /// Starts or ends the lock (input thread).
    void apply_lock(HWND window, bool on) {
      if (on && !hooks_dropping.load()) {
        held = {};
        if (!install_hooks()) {
          BOOST_LOG(error) << "Tessera: the host's keyboard and mouse stay unlocked"sv;
          return;
        }
        hooks_dropping.store(true);
        SetTimer(window, rehook_timer, rehook_ms, nullptr);
        BOOST_LOG(info) << "Tessera: the host's own keyboard and mouse are locked"sv;
      } else if (!on && (hooks_dropping.load() || keyboard_hook || mouse_hook)) {
        hooks_dropping.store(false);
        KillTimer(window, rehook_timer);
        remove_hooks();
        BOOST_LOG(info) << "Tessera: the host's own keyboard and mouse are unlocked"sv;
      }
    }

    /// Sends Ctrl+Alt+Shift+F12 on as injected input, for tessera-agent's emergency hotkey.
    void send_emergency_hotkey() {
      constexpr std::array<WORD, 4> keys {VK_CONTROL, VK_MENU, VK_SHIFT, VK_F12};
      std::array<INPUT, 8> inputs {};
      for (std::size_t i = 0; i < keys.size(); ++i) {
        inputs[i].type = INPUT_KEYBOARD;
        inputs[i].ki.wVk = keys[i];
        inputs[inputs.size() - 1 - i].type = INPUT_KEYBOARD;
        inputs[inputs.size() - 1 - i].ki.wVk = keys[i];
        inputs[inputs.size() - 1 - i].ki.dwFlags = KEYEVENTF_KEYUP;
      }
      if (SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT)) != inputs.size()) {
        BOOST_LOG(warning) << "Tessera: passing the emergency hotkey on failed (error "sv << GetLastError() << ')';
      }
    }

    /// The input window: Raw Input, the lock's messages and the re-hook timer.
    LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
      switch (message) {
        case WM_INPUT:
          on_raw_input(reinterpret_cast<HRAWINPUT>(lparam));
          break;  // DefWindowProc cleans up
        case WM_INPUT_DEVICE_CHANGE:
          physical_devices.erase(reinterpret_cast<HANDLE>(lparam));
          return 0;
        case WM_TIMER:
          if (wparam == rehook_timer && hooks_dropping.load()) {
            install_hooks();
          }
          return 0;
        case msg_lock:
          apply_lock(window, wparam != 0);
          return 0;
        case msg_emergency:
          BOOST_LOG(warning) << "Tessera: emergency hotkey at the PC; ending the input lock"sv;
          lock_wanted.store(false);
          apply_lock(window, false);
          send_emergency_hotkey();
          return 0;
        default:
          break;
      }
      return DefWindowProcW(window, message, wparam, lparam);
    }

    /// The input thread.
    void run() {
      // Someone may have used the PC just before the host started; Raw Input only reports what comes after
      LASTINPUTINFO last_input {sizeof(LASTINPUTINFO), 0};
      if (GetLastInputInfo(&last_input)) {
        const DWORD idle = GetTickCount() - last_input.dwTime;
        std::int64_t expected = -1;
        last_physical_ms.compare_exchange_strong(expected, now_ms() - static_cast<std::int64_t>(idle));
      }

      const HINSTANCE instance = GetModuleHandleW(nullptr);
      WNDCLASSEXW window_class {};
      window_class.cbSize = sizeof(window_class);
      window_class.lpfnWndProc = window_proc;
      window_class.hInstance = instance;
      window_class.lpszClassName = L"TesseraLocalInput";
      RegisterClassExW(&window_class);
      const HWND window = CreateWindowExW(0, window_class.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
      if (!window) {
        BOOST_LOG(error) << "Tessera: no input window (error "sv << GetLastError() << "); the local-user check and the input lock don't work"sv;
        return;
      }

      // Keyboards and mice, also while another window has the focus
      std::array<RAWINPUTDEVICE, 2> devices {};
      devices[0] = {0x01, 0x06, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window};
      devices[1] = {0x01, 0x02, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window};
      if (!RegisterRawInputDevices(devices.data(), static_cast<UINT>(devices.size()), sizeof(RAWINPUTDEVICE))) {
        BOOST_LOG(warning) << "Tessera: reading Raw Input failed (error "sv << GetLastError() << "); nobody counts as using the PC"sv;
      }

      input_window.store(window);
      if (lock_wanted.load()) {
        PostMessageW(window, msg_lock, 1, 0);
      }

      MSG message;
      while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        DispatchMessageW(&message);
      }

      input_window.store(nullptr);
      apply_lock(window, false);
      DestroyWindow(window);
      UnregisterClassW(window_class.lpszClassName, instance);
    }

    /// The console session is locked, or nobody is at the console.
    bool console_locked() {
      const DWORD session = WTSGetActiveConsoleSessionId();
      if (session == 0xFFFFFFFF) {
        return true;
      }
      LPWSTR buffer = nullptr;
      DWORD bytes = 0;
      if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, session, WTSSessionInfoEx, &buffer, &bytes) || !buffer) {
        return false;
      }
      bool locked = false;
      const auto *info = reinterpret_cast<const WTSINFOEXW *>(buffer);
      if (bytes >= sizeof(WTSINFOEXW) && info->Level == 1) {
        locked = info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_LOCK;
      }
      WTSFreeMemory(buffer);
      return locked;
    }
  }  // namespace

  void start() {
    if (!started.exchange(true)) {
      // Detached: the hooks and the window go with the process
      std::thread {run}.detach();
    }
  }

  void stop() {
    if (const HWND window = input_window.load()) {
      PostMessageW(window, WM_QUIT, 0, 0);
    }
  }

  bool local_user_active() {
    const int minutes = config::tessera.local_user_minutes;
    if (minutes <= 0) {
      return false;
    }
    std::optional<std::chrono::milliseconds> since;
    if (const auto last = last_physical_ms.load(); last >= 0) {
      since = std::chrono::milliseconds(now_ms() - last);
    }
    const bool locked = console_locked();
    const bool active = input_lock::local_user_active(since, locked, std::chrono::minutes(minutes));
    BOOST_LOG(info) << "Tessera: local user "sv << (active ? "active"sv : "not active"sv) << " (last physical input "sv
                    << (since ? std::to_string(since->count() / 1000) + " s ago"s : "not seen"s) << ", console "sv
                    << (locked ? "locked"sv : "unlocked"sv) << ')';
    return active;
  }

  bool virtual_hid_present() {
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || count == 0) {
      return false;
    }
    std::vector<RAWINPUTDEVICELIST> list(count);
    const UINT found = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
    if (found == static_cast<UINT>(-1)) {
      return false;
    }
    list.resize(found);
    for (const auto &device : list) {
      if ((device.dwType == RIM_TYPEKEYBOARD || device.dwType == RIM_TYPEMOUSE) &&
          !input_lock::is_physical_input(true, device_name(device.hDevice))) {
        return true;
      }
    }
    return false;
  }

  void set_locked(bool locked) {
    lock_wanted.store(locked);
    if (locked) {
      start();
    }
    if (const HWND window = input_window.load()) {
      PostMessageW(window, msg_lock, locked ? 1 : 0, 0);
    }
  }

}  // namespace tessera::host::local_input
