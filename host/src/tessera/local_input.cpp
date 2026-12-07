/**
 * @file src/tessera/local_input.cpp
 * @brief [fork] Tessera: Phase 4, whether someone uses the PC, and the lock on its own keyboard and mouse; from
 *        Phase 5 its game controllers count too.
 */
// platform includes
#ifndef NOMINMAX
  #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cfgmgr32.h>
#include <winternl.h>  // NTSTATUS, for hidpi.h
#include <hidusage.h>  // before hidpi.h, which uses it
#include <hidpi.h>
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
    /// A Raw Input device as the input thread knows it.
    struct device_t {
      bool physical = false;  ///< Someone's keyboard, mouse or controller (not the host's own virtual ones).
      std::vector<BYTE> preparsed;  ///< A controller's HID report description.
      std::vector<HIDP_VALUE_CAPS> axes;  ///< A controller's axes and hat switch.
      std::vector<double> baseline;  ///< A controller's axes when it last counted.
    };

    std::unordered_map<HANDLE, device_t> devices;  ///< Raw Input device -> what it is.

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

    /// Phase 5: the device's instance ID and hardware IDs, then its parent's, up to the root.
    std::vector<std::string> device_tree(const std::string &interface_path) {
      std::vector<std::string> tree;
      auto id = win32::to_wide(input_lock::instance_id_from_interface(interface_path));
      DEVINST node = 0;
      if (id.empty() || CM_Locate_DevNodeW(&node, id.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) {
        return tree;
      }
      for (int depth = 0; depth < 16; ++depth) {
        std::array<wchar_t, MAX_DEVICE_ID_LEN + 1> instance {};
        if (CM_Get_Device_IDW(node, instance.data(), static_cast<ULONG>(instance.size()), 0) == CR_SUCCESS) {
          tree.push_back(win32::to_utf8(instance.data()));
        }
        std::array<wchar_t, 1024> hardware_ids {};
        ULONG bytes = static_cast<ULONG>(hardware_ids.size() * sizeof(wchar_t));
        if (CM_Get_DevNode_Registry_PropertyW(node, CM_DRP_HARDWAREID, nullptr, hardware_ids.data(), &bytes, 0) == CR_SUCCESS) {
          // A list of strings, each ended by a null, the list by another
          for (const wchar_t *p = hardware_ids.data(); *p && p < hardware_ids.data() + hardware_ids.size(); p += wcslen(p) + 1) {
            tree.push_back(win32::to_utf8(p));
          }
        }
        DEVINST parent = 0;
        if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS) {
          break;
        }
        node = parent;
      }
      return tree;
    }

    /// What a device is: for a controller, also how to read its reports.
    device_t describe(HANDLE handle, DWORD type) {
      device_t device;
      const auto name = device_name(handle);
      device.physical = input_lock::is_physical_input(true, name);
      if (type != RIM_TYPEHID || !device.physical) {
        return device;
      }
      // Phase 5: a game controller; the host's virtual pads (ViGEmBus, libvirtualhid) belong to their own device trees
      if (input_lock::is_virtual_device_tree(device_tree(name))) {
        device.physical = false;
        return device;
      }
      UINT size = 0;
      if (GetRawInputDeviceInfoW(handle, RIDI_PREPARSEDDATA, nullptr, &size) != 0 || size == 0) {
        device.physical = false;
        return device;
      }
      device.preparsed.resize(size);
      if (GetRawInputDeviceInfoW(handle, RIDI_PREPARSEDDATA, device.preparsed.data(), &size) == static_cast<UINT>(-1)) {
        device.physical = false;
        return device;
      }
      const auto preparsed = reinterpret_cast<PHIDP_PREPARSED_DATA>(device.preparsed.data());
      HIDP_CAPS caps {};
      if (HidP_GetCaps(preparsed, &caps) != HIDP_STATUS_SUCCESS) {
        device.physical = false;
        return device;
      }
      std::vector<HIDP_VALUE_CAPS> values(caps.NumberInputValueCaps);
      USHORT count = caps.NumberInputValueCaps;
      if (count > 0 && HidP_GetValueCaps(HidP_Input, values.data(), &count, preparsed) == HIDP_STATUS_SUCCESS) {
        values.resize(count);
        for (const auto &value : values) {
          // X, Y, Z, Rx, Ry, Rz, slider, dial and the hat switch of the generic desktop page
          const USAGE usage = value.IsRange ? value.Range.UsageMin : value.NotRange.Usage;
          if (value.UsagePage == HID_USAGE_PAGE_GENERIC && !value.IsRange && usage >= HID_USAGE_GENERIC_X && usage <= HID_USAGE_GENERIC_HATSWITCH &&
              value.LogicalMax > value.LogicalMin) {
            device.axes.push_back(value);
          }
        }
      }
      return device;
    }

    /// Phase 5: one HID report of a controller, normalised.
    input_lock::controller_report_t read_report(device_t &device, BYTE *report, ULONG length) {
      input_lock::controller_report_t result;
      const auto preparsed = reinterpret_cast<PHIDP_PREPARSED_DATA>(device.preparsed.data());
      std::array<USAGE, 128> pressed {};
      ULONG count = static_cast<ULONG>(pressed.size());
      if (HidP_GetUsages(HidP_Input, HID_USAGE_PAGE_BUTTON, 0, pressed.data(), &count, preparsed, reinterpret_cast<PCHAR>(report), length) == HIDP_STATUS_SUCCESS) {
        result.buttons_down = count;
      }
      for (const auto &axis : device.axes) {
        ULONG raw = 0;
        if (HidP_GetUsageValue(HidP_Input, axis.UsagePage, 0, axis.NotRange.Usage, &raw, preparsed, reinterpret_cast<PCHAR>(report), length) != HIDP_STATUS_SUCCESS) {
          continue;
        }
        std::int64_t value = raw;
        if (axis.LogicalMin < 0 && axis.BitSize > 0 && axis.BitSize < 32 && (raw & (1UL << (axis.BitSize - 1)))) {
          value -= std::int64_t {1} << axis.BitSize;  // Signed field
        }
        if (axis.NotRange.Usage == HID_USAGE_GENERIC_HATSWITCH) {
          // Outside its range it points nowhere
          result.hat_neutral = value < axis.LogicalMin || value > axis.LogicalMax;
          continue;
        }
        result.axes.push_back(static_cast<double>(value - axis.LogicalMin) / static_cast<double>(axis.LogicalMax - axis.LogicalMin));
      }
      return result;
    }

    /// Notes the time of physical input; injected input and the host's virtual devices don't count.
    void on_raw_input(HRAWINPUT handle) {
      RAWINPUTHEADER header {};
      UINT size = sizeof(header);
      if (GetRawInputData(handle, RID_HEADER, &header, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1) || header.hDevice == nullptr) {
        return;
      }
      auto it = devices.find(header.hDevice);
      if (it == devices.end()) {
        it = devices.emplace(header.hDevice, describe(header.hDevice, header.dwType)).first;
      }
      auto &device = it->second;
      if (!device.physical) {
        return;
      }
      if (header.dwType != RIM_TYPEHID) {
        last_physical_ms.store(now_ms(), std::memory_order_relaxed);
        return;
      }

      // Phase 5: a controller sends reports all the time; only a button, the d-pad or a stick moved counts
      size = 0;
      if (GetRawInputData(handle, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0) {
        return;
      }
      std::vector<BYTE> buffer(size);
      if (GetRawInputData(handle, RID_INPUT, buffer.data(), &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) {
        return;
      }
      auto *input = reinterpret_cast<RAWINPUT *>(buffer.data());
      const auto report_size = input->data.hid.dwSizeHid;
      for (DWORD i = 0; i < input->data.hid.dwCount && report_size > 0; ++i) {
        BYTE *report = input->data.hid.bRawData + static_cast<std::size_t>(i) * report_size;
        if (report + report_size > buffer.data() + buffer.size()) {
          break;
        }
        if (input_lock::controller_used(device.baseline, read_report(device, report, report_size))) {
          last_physical_ms.store(now_ms(), std::memory_order_relaxed);
        }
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
          devices.erase(reinterpret_cast<HANDLE>(lparam));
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

      // Keyboards and mice, and from Phase 5 joysticks, gamepads and multi-axis controllers, also while another
      // window has the focus
      std::array<RAWINPUTDEVICE, 5> usages {};
      usages[0] = {HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_KEYBOARD, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window};
      usages[1] = {HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_MOUSE, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window};
      usages[2] = {HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_JOYSTICK, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window};
      usages[3] = {HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_GAMEPAD, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window};
      usages[4] = {HID_USAGE_PAGE_GENERIC, 0x08 /* multi-axis controller */, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window};
      if (!RegisterRawInputDevices(usages.data(), static_cast<UINT>(usages.size()), sizeof(RAWINPUTDEVICE))) {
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

  bool local_user_active(bool log) {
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
    if (!log) {
      return active;
    }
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
