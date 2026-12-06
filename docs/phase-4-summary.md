# Phase 4 summary: host monitors off, and the host's keyboard and mouse locked

_Closed 2026-12-07 by the user after part B. Details are in `docs/STATUS.md`, `docs/phase-4-design.md` (with its
implementation notes), `docs/tests/phase-4-acceptance.md` and ADR 0010._

## Acceptance

Brief F3, and the user's added input lock (design, "Acceptance"): the monitors show "no signal" during the session
and come back exactly as before after the stream ends, the host is killed or the PC restarts; with the lock on, the
PC's own keyboard and mouse do nothing while the client's work, Ctrl+Alt+Del and the emergency hotkey still work, and
input comes back when the stream ends.

| Run | Where | Result |
|---|---|---|
| Unelevated smoke tests, 2026-12-07 (`logs\phase4-smoke\20261207-0052`, `…-0108-overlay`) | dev PC | The lock went on and off with the stream, the client's injected mouse still worked, and a refusal showed over the stream. |
| Part A run 1, 2026-12-07 (`logs\blanking\20261207-0055`) | dev PC, elevated, unattended | 22 of 24. A harness bug, and a real problem: Windows turned a monitor back on when a session followed another closely. Both fixed. |
| Part A run 2, 2026-12-07 (`logs\blanking\20261207-0811`) | dev PC | 25 of 25: the local-user refusal; monitors off and back with the layout unchanged; back-to-back sessions (Windows woke the monitor once, the host turned it off again); the lock with the client's mouse working; a lost connection's 60 s grace; the host killed and `recover.exe`; the host's settings; a client that doesn't ask; an ordinary one-display session. |
| Part B, 2026-12-07 (host `logs\lan-test\20261207-0838`, client `logs\phase4-acceptance\partb-20261207`) | MacBook Pro (ci.14, Ethernet) | B1, B2, B4–B9 passed: the checkboxes, monitor standby with physical input dropped, the local-user messages, Ctrl+Alt+Del, the emergency hotkey, a cable pulled (input back after about 10 s, monitor 60 s later), both off, and a restart mid-session (the layout after sign-in equal to the saved one). B3 wasn't run; part A's back-to-back case covers it. |

**Not verified:**
- The installed host (the service as SYSTEM, with `tessera-agent`): the LAN test host can't capture the
  Ctrl+Alt+Del screen, and its emergency hotkey ends the lock but doesn't bring the monitors back.
- The Windows client against Phase 4: Smart App Control on the test laptop blocks the unsigned CI build (below).
  The Windows client's overlay message was seen in a dev-PC smoke test only.
- The host killed while the lock is on (Windows removes the hooks with the process; seen only in the restart).
- The `virtual-hid` refusal (libvirtualhid's driver isn't installed on the dev PC).
- Games that read Raw Input or HID devices directly, and the monitors' own speakers after the session.

## What exists now

- **Client (Qt, Windows and macOS):** two checkboxes under Audio Settings, "Turn off host monitors while streaming"
  and "Lock host keyboard and mouse while streaming", sent with every launch to a Tessera host (`tmsblank`,
  `tmslock`). The host's refusals ("someone used the PC in the last few minutes", "the host's settings don't allow
  it", …) show over the stream for 10 s and go to the log (`tessera/statusoverlay`, one or several displays).
- **Host, monitors off:** the physical monitors leave the same display change that adds the virtual displays, without
  saving it in Windows' display database; a layout with no output left is refused. While a session's monitors are
  off, the host checks every 2 s and turns off a monitor Windows woke (at most 5 times). The monitors come back with
  the displays: at once when the client quits, 60 s after a lost connection, and through the journal after a crash,
  a reboot or `recover.exe`. Ordinary one-display sessions use Sunshine's "only this display".
- **Host, input lock (ADR 0010):** low-level hooks drop physical keyboard and mouse input while a client streams; the
  client's injected input passes. Ctrl+Alt+Shift+F12 at the PC ends the lock. The lock ends with the last stream (no
  grace) and with the host process.
- **Local-user check:** physical input in the last `tessera_local_user_minutes` (default 5) with the console unlocked
  refuses both. Raw Input after the host starts, Windows' last-input time before it; Win+L skips the wait.
- **Host settings (web UI):** `tessera_blank_monitors` and `tessera_lock_input` (`off`, `on`, `never`) for clients
  that don't ask and to forbid either; `tessera_local_user_minutes`.
- **Protocol:** launch parameters and the `TesseraBlank`/`TesseraLock` reply (`protocol/multistream.md` §2a).
- **Tools:** `Run-BlankingTest.ps1` (dev-PC harness, elevated, 7 minutes in run 2), `mstream-client --blank/--lock`,
  `Start-LanTestHost.ps1 -HostSettings name=value`.

## Findings worth knowing

1. **Windows re-applies its saved layout when a monitor finishes waking.** A session started seconds after another
   one ended got its monitor back on 4 s later; hence the 2 s watch.
2. **Moonlight's launch warnings show before the launch request**, so anything learned from the launch reply needs
   the stream's status overlay.
3. **The Ctrl+Alt+Del screen appears on Windows' main display only**, which during a multi-display session is the
   client's (`tessera_make_primary`). At the PC the monitor turns grey; Esc returns. With the installed host the
   client sees that screen.
4. **Smart App Control blocks the unsigned Windows client.** CI builds `Moonlight.exe` and `AntiHooking.dll` afresh
   each time, so Microsoft's cloud has never seen them (error 0xc0e90002). Signing would fix it; deferred by the user.
5. **CI's MSYS2 moved to OpenSSL 4.1** in the same week (const `X509_get_subject_name`, deprecations, `bcrypt` for the
   static libcrypto); the host and `mstream-client` were adjusted.
6. **The LAN test host isn't the installed host:** it runs elevated, not as SYSTEM, so it can't capture or inject on
   the secure desktop, and it has no `tessera-agent`.

## Clean-up after part B

The restart in B9 left the LAN test's firewall rules ("Tessera LAN test") and the virtual display driver installed.
Running `Start-LanTestHost.ps1` again (elevated) and typing `q` removes them.

## Next: Phase 5 (session arbiter and multi-client)

Brief F4: the host state machine (Idle, LocalUserActive, DesktopClientActive(n), GameModeActive); a second client
joins with its own virtual displays instead of sharing the first one's (Phase 3's interim); input policies; client
display names; removing only a leaving client's displays. Phase 4's local-user check is the start of
LocalUserActive. The design comes first, for approval.
