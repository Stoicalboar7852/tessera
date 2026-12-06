/**
 * @file host-helpers/common/include/tessera/input_lock.h
 * @brief Phase 4 (docs/phase-4-design.md, ADR 0010): the local-user rule and the input lock's filters. Pure rules;
 *        the host's Raw Input reader and low-level hooks apply them.
 */
#pragma once

// standard includes
#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace tessera::input_lock {

  /// How long physical input keeps counting as "someone is using the PC" by default (`tessera_local_user_minutes`).
  constexpr std::chrono::minutes default_local_user_window {5};

  /**
   * @brief Brief F3/F4: someone is using the PC.
   * @param since_physical_input Time since the last physical keyboard or mouse input; nullopt if none was seen.
   * @param console_locked The console session is locked (Win+L): then nobody counts as using it.
   * @param window How long input counts.
   * @return true if there was physical input within `window` and the console is unlocked.
   */
  bool local_user_active(std::optional<std::chrono::milliseconds> since_physical_input, bool console_locked, std::chrono::minutes window);

  /**
   * @brief Whether a Raw Input event is physical input from someone at the PC.
   * @param has_device The event names its source device (injected input has none).
   * @param device_name The device's interface path (`\\?\HID#VID_...`), possibly empty.
   * @return false for injected input and the host's own virtual keyboard and mouse (libvirtualhid, VID 1209 PID 0002/0003).
   */
  bool is_physical_input(bool has_device, std::string_view device_name);

  /// Physical modifier keys held, as the keyboard hook saw them (it drops the events themselves while locked).
  struct modifiers_t {
    bool ctrl = false;  ///< Either Ctrl key.
    bool alt = false;  ///< Either Alt key.
    bool shift = false;  ///< Either Shift key.
  };

  /// What the keyboard hook does with an event while the lock is on.
  enum class key_verdict_e {
    pass,  ///< Let it through (the client's injected input).
    drop,  ///< Physical input: swallow it.
    unlock,  ///< Physical Ctrl+Alt+Shift+F12: end the lock, then send the emergency hotkey on.
  };

  /**
   * @brief The keyboard hook's rule.
   * @param held The physical modifiers; updated from physical events.
   * @param vk The event's virtual-key code (KBDLLHOOKSTRUCT::vkCode).
   * @param down Key down (WM_KEYDOWN, WM_SYSKEYDOWN).
   * @param injected LLKHF_INJECTED is set.
   */
  key_verdict_e filter_key(modifiers_t &held, std::uint32_t vk, bool down, bool injected);

  /// The mouse hook's rule: injected events pass, physical ones are dropped.
  inline bool mouse_passes(bool injected) {
    return injected;
  }

}  // namespace tessera::input_lock
