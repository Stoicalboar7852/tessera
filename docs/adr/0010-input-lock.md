# ADR 0010: The host's keyboard and mouse are locked with low-level hooks that drop physical input

- **Status:** Accepted (2026-12-06, with `docs/phase-4-design.md`, decision 6; implementation notes 2026-12-07)

## Context

The user asked (2026-12-06) for an option that stops anyone at the host PC from using its keyboard and mouse while a
client streams. The client's own input must keep working, and nobody may be locked out of their PC for good: not by a
crash, not by a client that never comes back, not while working at the PC.

The host injects the client's keyboard and mouse input with `SendInput`. Sunshine 2025's libvirtualhid would use a
virtual HID driver if one were installed; it isn't on the dev PC, and libvirtualhid then falls back to `SendInput`
(the host log says so). Windows marks injected input (`LLKHF_INJECTED`, `LLMHF_INJECTED`) and gives Raw Input from
`SendInput` no source device.

Options considered:
1. **Low-level hooks** (`WH_KEYBOARD_LL`, `WH_MOUSE_LL`) that drop events without the injected flag.
2. **`BlockInput(TRUE)`**: blocks injected input as well (so the client's too), and is lifted by Ctrl+Alt+Del.
3. **Disabling the devices** (SetupAPI): needs a driver-level change per device, survives a crash of the host, and
   can leave a PC without a keyboard. Ruled out by the brief's "never lose control of the PC" rule.

## Decision

Option 1, in the host process (`host/src/tessera/local_input.cpp`), on a dedicated thread with a message-only window:

- The hooks drop every keyboard and mouse event without the injected flag, and pass the rest. The rules are pure
  functions in `host-helpers` (`input_lock.h`: `filter_key`, `mouse_passes`) with unit tests.
- **Physical Ctrl+Alt+Shift+F12** (the emergency hotkey) ends the lock. The hook drops those physical keys and
  injects the combination again, so `tessera-agent` still sees its hotkey and restores the displays.
- **Ctrl+Alt+Del** always works: Windows doesn't pass it to hooks.
- The hooks belong to the host: if it dies or hangs long enough, Windows removes them and input is back.
- Windows silently removes a low-level hook that answers too slowly. The thread does nothing else while locked, and it
  installs the hooks again every 5 s.
- The lock starts with the first streaming session that asked for it and ends when no session streams (no grace
  period, unlike the displays).
- **Not while someone uses the PC.** The same thread reads Raw Input from every keyboard and mouse (`RIDEV_INPUTSINK`)
  and notes the last input that came from a physical device. Injected input has no device; libvirtualhid's own
  devices (`VID_1209&PID_0002/0003`) don't count. At the start the host takes Windows' last input time
  (`GetLastInputInfo`), so someone who used the PC just before the host started counts too. A session's lock (and its
  monitors off) is refused with `local-user` while there was physical input in the last
  `tessera_local_user_minutes` (5) and the console session isn't locked. Locking the PC (Win+L) skips the wait.
- **libvirtualhid's driver installed:** the client's input would then come from virtual HID devices that hooks can't
  tell from real ones. The design wanted the host to switch its input to `SendInput` while locked; libvirtualhid has
  no public way to do that, so the host refuses the lock with `virtual-hid` whenever those devices exist.

Game controllers, touchscreens and pens on the host are not locked.

## Consequences

- The lock depends on the client's input being injected. A future change of the host's input path (a virtual HID
  driver) must keep that, or the lock stays refused with `virtual-hid`.
- Someone at the PC can still press Ctrl+Alt+Del (lock screen, Task Manager, sign out) and the emergency hotkey.
  Windows shows the Ctrl+Alt+Del screen on its main display only, and during a multi-display session that is the
  client's (`tessera_make_primary`, Phase 2), so at the PC its monitor turns grey and the choices aren't visible;
  Esc goes back. The client sees the screen when the host runs as the service. Found in part B on 2026-12-07.
- Whether applications that read Raw Input or HID devices directly (some games) still see dropped events is
  untested. The lock is meant to stop interference with the desktop, not to be a security boundary.
- While locked, the host's own Raw Input reader may not see physical input either. That only matters for the
  local-user check between sessions, which then errs towards "nobody is here" for the minutes after a lock.
- The local-user check also decides whether the monitors may go off (Phase 4, decision 5), and F4's joining-client
  rule (Phase 5) builds on it.
