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
#include <string>
#include <string_view>
#include <vector>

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

  /**
   * @brief Phase 5 (decision 9): the host's own virtual devices, recognised by the device tree they belong to.
   * @param tree The device's instance ID and hardware IDs, then its parent's, up to the root (any case).
   * @return true if any of them is ViGEmBus's or libvirtualhid's, or libvirtualhid's keyboard or mouse.
   */
  bool is_virtual_device_tree(const std::vector<std::string> &tree);

  /**
   * @brief The device instance ID (`HID\VID_045E&PID_02FF&IG_00\3&2b3a3f0&0&0000`) behind a device interface path
   *        (`\?\HID#VID_045E&PID_02FF&IG_00#3&2b3a3f0&0&0000#{4d1e55b2-...}`), as Raw Input names devices.
   * @return Empty if the path doesn't have that form.
   */
  std::string instance_id_from_interface(std::string_view interface_path);

  /// One report of a game controller, normalised.
  struct controller_report_t {
    std::vector<double> axes;  ///< Each axis from 0 to 1 over its logical range (sticks rest near 0.5).
    std::size_t buttons_down = 0;  ///< Buttons pressed.
    bool hat_neutral = true;  ///< The hat switch (d-pad) points nowhere.
  };

  /// How far an axis must move, as a share of its range, to count (stick drift and noise stay below it).
  constexpr double controller_dead_zone = 0.2;

  /**
   * @brief Phase 5 (decision 9): a controller report counts as someone using the PC: a button is pressed, the hat
   *        points somewhere, or an axis moved more than `dead_zone` since `baseline`.
   * @param baseline The axes when the controller last counted (or first reported); set to the report's axes when this
   *        returns true, or when its size doesn't match.
   */
  bool controller_used(std::vector<double> &baseline, const controller_report_t &report, double dead_zone = controller_dead_zone);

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
