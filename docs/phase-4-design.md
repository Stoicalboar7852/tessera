# Phase 4 design: host monitors off, and the host's keyboard and mouse locked

_Proposed 2026-12-06; approved by the user the same day, as written._

## Goal

Brief F3: while a client streams, the host's physical monitors the session isn't using are switched off (the monitor
loses its signal and goes to standby; a black picture doesn't count), and they come back exactly as before after the
session, a crash, a reboot or the emergency hotkey.

Added at the user's request (2026-12-06, after the Phase 3 retest): an option that locks the host's own keyboard and
mouse while a client streams, so nobody at the PC can interfere with or watch the session. The brief doesn't have it;
it lives here because it shares the lifecycle, the safety rules and the local-user check with blanking.

Host sound needs nothing new: Moonlight's "Mute host PC speakers while streaming" (Audio settings, on by default) does
it, and the 2026-12-06 host log shows the audio going to the virtual sink.

**Acceptance:** with blanking on, the physical monitors show "no signal" during the session, and return exactly as
before (positions, primary, resolution, refresh rate, rotation, HDR) after the client ends the stream, after the host
is killed, and after a reboot. With the lock on, the PC's own keyboard and mouse do nothing during the session while
the client's input works; Ctrl+Alt+Del and Ctrl+Alt+Shift+F12 still work; input is back when the stream ends or the
host dies.

## What the user sees

- Moonlight's settings, next to "Mute host PC speakers while streaming", get two checkboxes (Tessera hosts only; both
  clients, Windows and macOS):
  - **Turn off host monitors while streaming**
  - **Lock host keyboard and mouse while streaming**
- If the host doesn't do what was asked, the stream's status line says why, for example "The host's monitors stay on:
  someone used the PC in the last 5 minutes".
- The host's web UI gets the defaults for clients that don't ask (stock Moonlight) and a way to turn either feature
  off for everyone.

## Decisions (recommended)

1. **Off by default; the client asks.** The Tessera client sends its two choices with the launch. For clients that
   don't send them (stock Moonlight), the host uses its config: `tessera_blank_monitors` and `tessera_lock_input`,
   each `off` (default), `on` or `never` (`never` also refuses Tessera clients). The brief's "global default,
   overridable per client" is the host default plus the client's own choice.
2. **One display change.** Blanking is part of the change that adds the virtual displays: the physical paths are
   left out of the same CCD request (ADR 0006: one change, never chained). When the session streams a physical
   monitor (a stock client, or a client streaming "This display" without virtual displays), that monitor stays on and
   only the others go off. A layout that would leave no active output is refused and logged.
3. **Not saved in Windows' display database.** The display layer saves every applied layout (`SDC_SAVE_TO_DATABASE`).
   A blanked layout is applied without saving, so a later session with the same virtual displays never finds
   "physical monitors off" remembered by Windows.
4. **Restore with the displays, through the existing journal.** The monitors come back when the virtual displays
   go (ADR 0009: at once when the client ends the stream, after 60 s if the connection was lost and nobody resumes).
   A crash, a reboot or the emergency hotkey restore the journaled layout as today (watchdog, service at boot,
   `tessera-agent`, `recover.exe`). Phase 0 and Phase 1 tested those paths; this phase tests them with monitors off.
5. **Not while someone uses the PC.** Brief F3/F4: blanking is refused while a local user is active, meaning physical
   keyboard or mouse input in the last 5 minutes (`tessera_local_user_minutes`) while the console session is unlocked.
   The lock follows the same rule, so nobody is locked out mid-work. Locking the PC (Win+L) before walking away skips
   the wait. This brings F4's local-user detector forward from Phase 5: a hidden window in the host reads Raw Input
   with the source device of every event; injected input has no device, and the host's own virtual HID devices are
   recognised and ignored.
6. **The lock: low-level hooks that drop physical input.** A dedicated thread in the host installs low-level keyboard
   and mouse hooks and drops every event without the injected flag. The client's input passes because the host
   injects it with `SendInput`: that is what it does now, because libvirtualhid's driver isn't installed (the host
   log shows the fallback). If that driver is installed, the host's keyboard and mouse become virtual HID devices,
   which hooks can't tell from real ones; while locked, the host then switches its keyboard and mouse to the
   `SendInput` path (libvirtualhid's fallback), and if it can't, it refuses the lock and says so. Safety:
   - Ctrl+Alt+Del always works (Windows doesn't let anyone block it), so the lock screen and Task Manager stay
     reachable. Windows shows that screen on its main display, which during a multi-display session is the
     client's: at the PC the monitor only turns grey (Esc goes back). Found in part B, 2026-12-07; see ADR 0010.
   - The hook lets Ctrl+Alt+Shift+F12 through: the emergency hotkey also ends the lock and restores the monitors.
   - The hooks belong to the host process: if it dies, input is back at once.
   - The lock ends as soon as no client is streaming (unlike the displays, it has no 60 s grace).
   - Windows removes a hook that answers too slowly, so the hook thread does nothing else, and the host checks that
     the hooks are still installed.

   Not locked: game controllers, touchscreens and pens on the host.
7. **A second client** (Phase 3's interim sharing) changes nothing: blanking and the lock belong to the session that
   created the displays. Phase 5 decides how joining clients behave (F4: they never trigger blanking).

## Components

- `host-helpers/common`: `blanking.h/.cpp`, pure functions with unit tests: the decision (request, host config, local
  user, which paths the session streams) and the blanked layout. `display::apply` gets a "don't save" option.
- `host/src/tessera/local_input.h/.cpp` (Windows): the Raw Input detector and the hook thread, with the filtering
  rules as pure functions (unit-tested in host-helpers).
- `display_session.cpp`: blanking in `create()`; resuming keeps it; `revert()` restores as today.
- `multistream_host.cpp`, `nvhttp.cpp` (marked): the launch parameters, the decisions, the reply; the lock follows the
  stream count.
- Host config and web UI (Tessera section): the three settings above.
- Protocol (`protocol/multistream.md`): launch parameters `tmsblank` and `tmslock` (`0`/`1`); reply elements
  `TesseraBlank` and `TesseraLock` with `on` or a refusal token (`local-user`, `no-output`, `not-allowed`,
  `virtual-hid`).
- Qt client: two preferences and checkboxes (`SettingsView.qml`, marked), sent with the launch to Tessera hosts; the
  reply's refusals in the status line.
- ADR 0010: the input lock (mechanism, safety rules, the `SendInput` dependency).

## Tests

- **Unit:** the blanking decision and layout; the local-user rule (window, lock state, injected and virtual devices);
  the hook's filter (injected passes, physical dropped, the emergency combination passes); launch parameter parsing.
- **Dev PC, elevated** (`Run-BlankingTest.ps1`, with `mstream-client`): blanking on and off, the physical paths
  inactive during the session and the layout equal afterwards; a quit, a lost connection (60 s), the host killed
  mid-session, `recover.exe`; refusal when the local user was active; the lock on and off (injected input passes; the
  hook state in the log). A reboot with the monitors off, and the emergency hotkey: manual, written steps.
- **On the laptops:** both checkboxes; the monitors show "no signal"; the PC's keyboard and mouse do nothing while the
  laptop's work; Ctrl+Alt+Del works; ending the stream brings everything back.

## Implementation notes (2026-12-07)

Where the build differs from the design above:
- **libvirtualhid's driver installed** (decision 6): libvirtualhid has no public way to switch the host's keyboard and
  mouse to `SendInput`, so the host refuses the lock with `virtual-hid` whenever its devices exist. Not the case on
  the dev PC.
- **Refusal token `failed`:** the display change that turns the monitors off failed; the virtual displays are made
  without it and the reply says `failed`.
- **The status line** is the stream's status overlay (upstream's "Poor connection" overlay): the message shows over
  the stream for 10 s once it runs, and goes to the log. Moonlight's launch warnings can't carry it: they are shown
  before the launch request. The overlay code moved out of the multi-display code (`tessera/statusoverlay`), so
  one-display sessions show it too.
- **Windows turning a monitor back on** (found by the first dev-PC run): a session started right after another one
  ended had its monitor back on a few seconds later, because Windows re-applied its saved layout when the monitor
  finished waking. While a session's monitors are off, the host checks the layout every 2 s and turns such a monitor
  off again, at most 5 times per session (`blanking::check_blanked`, `display_session_t::keep_blanked`). It stops
  when one of the session's displays is no longer active: someone restored the layout on purpose (the emergency
  hotkey, `recover.exe`). Ordinary sessions (Sunshine's "only this display") don't have this check.
- **The local user before the host started** counts: the host takes Windows' last input time at its start, because
  Raw Input only reports later input.
- **Ordinary sessions** (no display list) use Sunshine's own display configuration ("only this display") for the
  session. If the host's display configuration is off, only the monitors change, not resolution, refresh rate or HDR.

## Risks

- The monitors' own speakers (HDMI or DisplayPort audio) disappear while the monitors are off. Moonlight's mute
  option already moves the host's audio to the virtual sink; restoring the default device afterwards needs a test.
- Windows may leave windows on the displays they moved to when the monitors went off. They aren't moved back.
- Some monitors take several seconds to wake, and some show an "input not found" banner before standby.
