/**
 * @file src/tessera/local_input.h
 * @brief [fork] Tessera: Phase 4, whether someone uses the PC, and the lock on its own keyboard and mouse
 *        (docs/phase-4-design.md, ADR 0010).
 */
#pragma once

namespace tessera::host::local_input {

  /**
   * @brief Starts the input thread: it reads Raw Input to know when the PC's own keyboard or mouse was last used, and
   *        runs the lock's low-level hooks. Call once at startup, so the time of the last input is known before a
   *        client asks.
   */
  void start();

  /// Ends any lock and stops the input thread.
  void stop();

  /**
   * @brief Someone uses the PC: physical keyboard, mouse or game controller input within `tessera_local_user_minutes`
   *        while the console session is unlocked (brief F3/F4).
   * @param log Write the reading to the log.
   * @return false if the check is off (0 minutes).
   */
  bool local_user_active(bool log = true);

  /**
   * @brief The host's own virtual keyboard or mouse exists (libvirtualhid's driver). The client's input then arrives
   *        through it, and the lock can't tell it from someone at the PC.
   */
  bool virtual_hid_present();

  /**
   * @brief Locks the PC's own keyboard and mouse, or ends the lock. The client's input still works (the host injects
   *        it), as do Ctrl+Alt+Del and the emergency hotkey Ctrl+Alt+Shift+F12, which also ends the lock.
   * @param locked Lock (true) or unlock (false).
   */
  void set_locked(bool locked);

}  // namespace tessera::host::local_input
