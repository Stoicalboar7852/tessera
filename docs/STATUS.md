# Project status: Tessera

_Last updated: 2026-12-07_

| Phase | State | Notes |
|---|---|---|
| 0 – Research and setup | **Done** | Both acceptance criteria are met, and the driver and watchdog are verified in a Secure Boot VM. Summary: `docs/phase-0-summary.md`. |
| 1 – VDD | **Done** (confirmed 2026-10-30). Three dev-PC runs did over 10,000 changes with no failure. With stable monitor IDs (run 3) every change takes under 3 s, except some headless one-at-a-time adds where Windows switches the physical monitors back on. The stall target is split (ADR 0006): steady state ≤ 250 ms is met, and display changes have a measured baseline. | Summary: `docs/phase-1-summary.md`. See also "Phase 1 progress" and `docs/perf.md`. |
| 2 – Protocol and host multi-stream | **Done** (confirmed 2026-11-02). Acceptance run 4 (2026-11-02, full length) passes every check: 2–4 streams and a mixed pair, stock Moonlight unchanged, fallback against stock Sunshine, display lifecycle and kill recovery, limits and the encoder probe; unit tests pass in CI. Latency on localhost: at most +1.1 ms p50 / +1.7 ms p95 per additional display. Finding: with GDI content updating slightly faster than 60 Hz, Windows composes fewer frames per virtual display when several are busy; video content gets 60 fps on all four. | Summary: `docs/phase-2-summary.md`. See also "Phase 2 progress" and `docs/perf.md`. |
| 3 – Qt client multi-monitor | **Done** (closed 2026-12-07; the user chose to close after the Mac retest, without T1–T8). A 2-monitor Windows laptop (Wi-Fi) and a 2-monitor MacBook Pro (Ethernet) each streamed 2 host displays (2026-11-05); the fixes from that run passed their retests on Windows (2026-12-06) and the Mac (2026-12-06, ci.10), and the notch options passed on the Mac (2026-12-07, ci.13). Not verified: T1–T8, the unattended dev-PC run, R5, wired-LAN latency. | Summary: `docs/phase-3-summary.md`. See also `docs/phase-3-design.md`. |
| 4 – Monitor blanking | **Done** (closed by the user 2026-12-07; summary `docs/phase-4-summary.md`). Part A on the dev PC passed 25 of 25 (run 2), part B on the MacBook Pro passed B1, B2 and B4–B9 (B3 covered by part A). Not verified: the installed host (service, `tessera-agent`), the Windows client (Smart App Control, see Known issues), the `virtual-hid` refusal. History: Design approved 2026-12-06 (as written): host monitors off (F3), plus the user's request to lock the host's keyboard and mouse during a session; the local-user check comes forward from F4. Host sound needs nothing new (Moonlight's "Mute host PC speakers while streaming"). **Built (2026-12-07):** host (monitors off in the same display change as the virtual displays, or Sunshine's "only this display" for ordinary sessions; the input lock and the local-user check, ADR 0010; three web UI settings; launch parameters and reply, protocol §2a); Qt client (two checkboxes next to the mute option, refusals shown over the stream); unit tests (65 host-helpers, 33 client, pass locally); dev-PC harness `Run-BlankingTest.ps1` and `docs/tests/phase-4-acceptance.md`. CI's MSYS2 moved to OpenSSL 4.1 the same week; the host and `mstream-client` were adjusted. CI green (host run 47660598040, client ci.13, native components), the host build staged in `stage\phase2\host`. **Unelevated smoke test on the dev PC (2026-12-07, `logs\phase4-smoke\20261207-0052`):** an ordinary session asking for the lock got `TesseraLock=on`, the host logged the lock at the stream's start and its end at disconnect, the local-user check read Windows' last input (463 s, not active), and the client's injected mouse still landed at the screen's centre. **Part A run 1 (2026-12-07, `logs\blanking\20261207-0055`): 22 of 24 checks passed**, including the local-user refusal, monitors off and back with the topology unchanged, the lock with the client's mouse working, a lost connection's 60 s grace, the host's settings and an ordinary session. Failed: `host-kill` (the harness left the app running; fixed) and `silent`, a real problem: a session started a second after another ended had its monitor back on 4 s later, because Windows re-applied its saved layout as the monitor finished waking. Fixed: the host checks every 2 s and turns such a monitor off again (`blanking::check_blanked`); new harness case `restart`. Also fixed: the client's refusal messages were queued as Moonlight launch warnings, which show before the launch, so they never appeared; they now go to the stream's status overlay (seen over a stream in a smoke test, `logs\phase4-smoke\20261207-0108-overlay`). CI green for the fixes (host run 47664837023, staged; client ci.14 in `stage\phase4\clients-ci14`). **Part A run 2 (2026-12-07, `logs\blanking\20261207-0811`): all 25 checks passed**; in `restart` Windows woke the monitor once, 3.6 s into the second session, and the host turned it off again before the client connected. **Part B (2026-12-07, Mac with ci.14; host `logs\lan-test\20261207-0838`, client `logs\phase4-acceptance\partb-20261207`): B1, B2, B4–B9 passed; B3 not run (part A's `restart` covers it).** Found: Windows shows the Ctrl+Alt+Del screen on its main display, which during a session is the client's, so at the PC the monitor only turns grey (ADR 0010 and the design now say so). The B6 session ended on a network drop at the Mac, logged like B7's unplug. The restart left the LAN test's firewall rules and the virtual display driver installed (B9's clean-up step, elevated). The user closed Phase 4 on 2026-12-07. | `docs/phase-4-design.md`, `docs/phase-4-summary.md` |
| 5 – Session arbiter and multi-client | **In progress.** Design approved 2026-12-07 (as written; ADR 0011) (brief F4; the user chose it as the next phase on 2026-12-06): a state machine with primary and joined clients; every joined client gets its own virtual displays (also one-display and stock clients), named `<ClientName>-<n>` left to right; one owner for the layout with per-client departure; windows moved off leaving displays; shared/confined input policy; encoder budget across clients; game controllers count as local use. Game Mode's app list waits for Phase 7. **Built (2026-12-07):** host-helpers (`session_arbiter`, display names and group layout, encoder budget, confinement clamp, controller rules; 87 unit tests pass locally); host (`display_arbiter` owning the journal and one `display_group` per client, roles in `plan_launch`, per-session release with a 60 s grace per client, launch timeout, window mover and confinement in `desktop.cpp`, controllers through Raw Input in `local_input`, encoder probe up to 8, three settings and a "Connected clients" card in the web UI, `/api/tessera/status`); protocol section 2b (`TesseraRole`, `TesseraJoinReason`, `TesseraNames`, token `joined`); Qt client (the joined message over the stream; 33 unit tests pass, app builds locally); `mstream-client` (`--expect-role`, names in the report, `--end`, `--relative-test`, `--stop-file`, `/resume` when an app runs); harness `Run-MultiClientTest.ps1` and `docs/tests/phase-5-acceptance.md`. Two additions while building (ADR 0011): a client signals its quit also in single-stream sessions on hosts that give roles (common-c `LiTesseraSetSignalQuit`), and `/cancel` while other clients stream ends only the requesting client's stream (Moonlight's "Quit app" would otherwise end everybody's). Host CI run 47722401777 built the host; its only failure was upstream's config-consistency test (the three settings were missing from `docs/configuration.md`; added). **CI green:** host run 47724941299 (staged in `stage\phase2\host`), client ci.16 (Mac build in `stage\phase5\clients-ci16`), common-c, native components. **Unelevated smoke test (2026-12-07, `logs\phase5-smoke\20261207-1050`, that run's build, no display driver):** alpha (mstream-client) arrived as primary; the local Qt client joined as joined (clients), streamed the main display (`no-display-driver`) and showed "Joined beside another client: streaming the PC's main display" and "The host's monitors stay on: only the client that was there first can" over the stream (screenshot); its "Quit app" ended only its own stream while alpha kept streaming; bravo joined with `/resume`, signalled its quit in a single-stream session and its `/cancel` also ended only its own stream; `/api/tessera/status` listed both clients with their roles; the GPU allows 8 encoder sessions. Not yet run: the harness (elevated), part B. | `docs/phase-5-design.md`, `docs/tests/phase-5-acceptance.md` |
| 6–12 | Not started. | |

## Phase 2 progress
- **Design** approved 2026-10-30 (`docs/phase-2-design.md`): stock clients unchanged, the client's primary becomes
  Windows' primary, common-c's video path compiled once per extra stream. Open: a second PC for a LAN latency run.
- **Protocol** (`protocol/multistream.md`, `protocol/include/tessera/protocol.h`, ADR 0007): display list in
  `/launch`, per-stream RTSP SETUP/ANNOUNCE, extra streams on the existing video port with their own ping payloads,
  every stream encrypted with a per-stream IV space, `0x54xx` control messages, per-stream mouse input.
- **common-c**: up to 4 streams. Each extra stream is a copy of the unchanged upstream video path (wrappers +
  `TesseraVideoInstance.h`); a ctest checks the copies share nothing with stream 0 by accident. About 80 marked
  lines in upstream files. Tests pass on Linux, macOS and Windows.
- **Host**: per-display capture threads, per-stream video state, RTSP/nvhttp/input hooks
  (`host/src/tessera/multistream_host`); virtual displays per client monitor in one request with the client's
  layout and primary, journaled (`display_session`); concurrent encoder-session probe; config
  (`tessera_max_streams`, `tessera_display_source`, `tessera_make_primary`); per-client "Multi-display" permission
  in the web UI. The driver needed no change.
- **Test tools**: `tools/mstream-client` (pairs, launches with a display list, per-stream statistics and raw video);
  `tools/tests/Run-MultiStreamTest.ps1` (elevated acceptance run) and `Prepare-MultiStreamTest.ps1`.
- **Acceptance runs 1–3** (2026-10-31, 60 s cases, `logs\mstream\`):
  - working: 2, 3 and 4 streams with zero FEC failures and the right display in each stream; the mixed
    1440p + 59.94 Hz pair; the host limit (2 of 4, `host-limit`); the host killed mid-session (displays gone,
    `recover.exe` restores the topology); the test client against stock Sunshine (one stream); the mouse at each
    stream's centre; topology as before at the end;
  - host processing latency, localhost: 1.6–1.7 ms with one stream (the same as stock Sunshine), at most 3.0 ms
    p50 / 4.9 ms p95 with four, so about 0.5 ms p50 and 1.1 ms p95 per additional display;
  - **open: frame rate.** With 3 or 4 displays the extra streams get about 48 fps (2 displays: 54–60) while each
    GDI test window draws 64 fps; nothing is lost after encoding. Two virtual displays showing the animated
    wallpaper got 59 fps. Run 4 measures where frames go (host capture counters) and adds video-like content;
  - stock Moonlight streamed in run 2 but failed in run 3 because it wasn't portable (harness fixed).
- **Acceptance run 4** (2026-11-02, 5-minute cases, `logs\mstream\20261102-1639`, `docs/perf.md`): every check
  passes, including stock Moonlight (2 minutes). The host now logs per display the frames Desktop Duplication
  delivered and the frames Windows composed: they are always equal, so the host loses none.
  - Video content (`ffplay`, Direct3D): 59.7–59.8 fps on all four displays, +0.3 / +0.5 ms per extra display.
  - GDI windows at about 64 Hz: Windows composed 55–58 fps per display with two busy, 51–54 with three (48 with
    four in run 3). At 120 Hz every content frame arrives. This is Windows' composition of several virtual
    displays, below the host.
  - Latency: at most +1.1 ms p50 and +1.7 ms p95 per additional display (slowest stream, every display busy); none
    with one busy display. Localhost only.
- **Not verified:** a LAN client (decision 5), HDR streams, re-claiming displays within the grace period, AMD and
  Intel encoders, a client that decodes (Phase 3).

## Phase 1 progress
- **Freeze analysis** (`docs/vdd-freeze-analysis.md`): source and issue-tracker review, plus measurements on the
  dev PC. The freeze reproduces with all three drivers: compose stalls of up to 77 s (SudoVDA) and 121 s (MTT), and
  MTT's host uses 89 % of a core with 4 idle displays. Windows itself costs up to ~300 ms of compositor stall per
  add, whatever the driver does.
- **Design** approved on 2026-10-27 (`docs/phase-1-design.md`), including handle-owned monitors that are removed
  2 s after the handle closes. Licence: ADR 0005.
- **Driver verified in the Secure Boot VM** (2026-10-27, `tools/vm/Test-VddMonitorsInVm.ps1`: PASS, Windows 11 Pro
  26300, no GPU):
  - installs dev-signed with Secure Boot on;
  - adds and removes 1, 2 and 4 monitors one at a time and batched, every operation successful; changes are
    visible in 26–237 ms;
  - after a holder process is killed, its 2 monitors are removed in 2.07 s (the 2 s grace period);
  - no WUDFHost crash or UMDF host failure.

  The VM composes in software (about 280 ms stalls even when idle), so its timings are not performance results.
  **Windows never assigns swap chains in the GPU-less VM**, so the VM test covers the monitor lifecycle and
  ownership, but not the frame workers or the D3D device cache. CI builds the driver, the native components (MSVC
  and MinGW) and the host.
- **First dev-PC acceptance run** (2026-10-27, `docs/perf.md`):
  - all 1,600 one-at-a-time changes with 8 displays succeed in under 3 s (worst add 2.33 s);
  - batched adds of 8 take at most 3.15 s;
  - stalls are far above 250 ms: Explorer stays unresponsive while changes queue up, and is better but still
    0.3–2 s per burst when batched;
  - the headless steps were invalid (harness bug, fixed);
  - the final uninstall hung, leaving the device stuck "being removed" until a reboot. Probable fix: release each
    GPU's D3D device with the last swap chain.
- **Since the first run:**
  - `vdd-stress` waits for the exact display target (from the driver), wakes on `WM_DISPLAYCHANGE` instead of
    polling, and counts how often Windows switches physical displays back on in headless runs;
  - the WPR profile records the driver's own events;
  - the acceptance run adds a "taskbar on all displays off" experiment;
  - the VM test also runs HDR monitors and a timed uninstall.
- **Driver** (`drivers/vdd`, IddCx 1.10, 1.4 minimum): builds with the EWDK at `/W4 /WX` and is dev-signed. It has:
  - runtime add/remove of up to 16 monitors over interface v2;
  - one event-driven worker per monitor and one D3D device per GPU;
  - handle ownership with a 2 s grace period;
  - at most 6 modes per monitor, a generated EDID, and HDR only where requested.
- **Shared code:** `tessera/display_modes.h` (CVT-RB timings, mode lists, EDID; 11 unit tests) and
  `tessera/vdd_client.h` (control client).
- **Tools:**
  - `vdd-stress` has a `tessera` backend and the `--batch`, `--headless` and `--hdr` options;
  - `Run-VddAcceptance.ps1` runs the acceptance matrix on the dev PC (elevated, about 1.5 h);
  - `Run-VddRepro.ps1` and `Get-VddPackages.ps1` cover the third-party reproduction;
  - `tools/vm/Test-VddMonitorsInVm.ps1` checks the driver in the Secure Boot VM.
- **Second dev-PC acceptance run** (2026-10-29, `docs/perf.md`):
  - all 3,560 changes succeed;
  - the stalls look the same as in run 1;
  - steady state with 4 displays has no stall over 250 ms;
  - headless removes take up to 4.3 s, because Windows switched the physical monitors back on;
  - Explorer crashed 4 times in `taskbar.dll`;
  - the taskbar experiment is inconclusive, because the display went off on its idle timeout.

  The "uninstall hang" was not the driver. Every add used a new random monitor ID, so about 4,300 leftover monitor
  devices built up, and Windows deletes them at about 150 ms each when the adapter is removed.
- **Since the second run:**
  - `vdd-stress` uses one stable ID per display slot (`--new-ids` for the old behaviour). In headless runs it
    switches the physical monitors off again after each change, as a host must. It keeps the displays on and records
    locks and display-off.
  - New `vdd-install forget-monitors [--settings]` deletes leftover test monitors and their saved display settings.
  - The acceptance harness cleans up before and after a run, allows 30 minutes for the uninstall, turns QuickEdit off,
    and adds a `newids-8x20` step.
- **Third dev-PC acceptance run** (2026-10-29, `docs/perf.md`), with stable monitor IDs:
  - all 5,148 changes succeed; the clean-up removed the 4,336 leftover monitors, and the uninstall took about 1 s;
  - batched adds of 8 take 0.51 s median (1.87 s in run 2), and their stalls are 30–50 % lower;
  - one display freezes DWM and Explorer for about 0.2 s per change, a batch of 8 for about 1 s; back-to-back
    changes queue up and freeze the desktop for seconds;
  - nothing stalls over 250 ms from 1 s after a change;
  - headless batches never brought the physical monitors back; one at a time, Windows did after 410 of 800 adds,
    and 26 adds took over 3 s including switching them off again;
  - Explorer crashed once (four times in run 2); turning off "taskbar on all displays" brings no consistent benefit.
- **Stall target decided** (2026-10-30, ADR 0006): no stall over 250 ms in steady state; during a display change,
  one freeze no worse than the run-3 baseline. From Phase 2 on, the host batches display changes, never chains them,
  and uses a stable ID per client monitor.
- **Not verified** (listed in `docs/phase-1-summary.md`): `SET_RENDER_ADAPTER`, re-claim by ID within the grace
  period, 119.88 Hz on real hardware, Windows 10, and recovery from a GPU reset.

## Phase 0 acceptance

| Criterion | Result |
|---|---|
| Everything builds unchanged in CI | ✅ host (Windows, MSYS2 UCRT64, incl. upstream tests), common-c (Linux/macOS/Windows), Qt client (Windows x64, macOS), Android, iOS (unsigned; deployment target raised to 12.0 on the command line for Xcode 26). Plus Tessera's own native components (MSVC and MinGW, 31/31 tests) and the VDD. |
| `recover.exe` restores a deliberately changed display topology | ✅ `tools/tests/topology-roundtrip.ps1` on the dev PC, 4/4 scenarios restored exactly in < 1 s each: move a display, swap the primary, change refresh rate (60 → 50 Hz), turn a display off. |

## Phase 0 deliverables
- ADRs 0001 (base fork), 0002 (monorepo), 0003 (own CCD layer), 0004 (dev environment).
- Public repo https://github.com/Stoicalboar7852/tessera: 5 upstream subtrees with full history, root
  `.gitmodules` generated by `tools/repo/sync-submodules.py`.
- CI: `ci-host-windows`, `ci-common-c`, `ci-client-qt`, `ci-client-android`, `ci-client-ios`, `ci-native`, `ci-driver`.
- `host-helpers/common`: write-ahead state journal (atomic replace, backup fallback, checksums, cross-process
  lock), CCD topology snapshot/restore with stable IDs and HDR, restore loop, `journaled_display_change`.
- `tools/recover` (`recover.exe`, `topoctl.exe`), `host-helpers/agent` (emergency hotkey Ctrl+Alt+Shift+F12).
- Service watchdog: `[fork]` hook in `host/tools/sunshinesvc.cpp` that restores before every (re)start of the host
  and when the service stops, through a `--tessera-restore` re-invocation in the console session.
- `drivers/vdd` skeleton (UMDF 2.25 + IddCx 1.4, zero monitors, version IOCTL), `tools/signing`, `tools/vdd-install`.
- Test VM tooling (`tools/vm`).

## Verified in the Secure Boot VM (Windows 11 Pro 26300, Hyper-V Gen 2, Secure Boot + vTPM, no test signing)
- **Driver** (`tools/vm/Test-VddInVm.ps1`: PASS):
  - With the dev certificate untrusted, the install is refused.
  - With it trusted, the VDD installs, starts (Status OK, no problem code), loads in WUDFHost and answers
    `IOCTL_TESSERA_VDD_GET_VERSION`. Code Integrity reports no blocks.
  - Removal and package purge are clean.
- **Service watchdog** (`tools/vm/Test-WatchdogInVm.ps1`: PASS), with the CI-built `sunshinesvc.exe`:
  - Journaled change, then service start: restored in 3.6 s.
  - Change while the host is gone: restored on the next relaunch attempt.
  - Change, then guest reboot: the journal survives, and the service restores at boot and clears the entry.
    Hyper-V resets the guest's resolution on reboot, so that restore was a no-op ("already-restored").

## Known issues
- **Smart App Control blocks the Windows client (2026-12-07).** On the Windows test laptop, ci.14 stopped at start with
  "Moonlight.exe - Bad Image" for `AntiHooking.dll`, error 0xc0e90002 (STATUS_SYSTEM_INTEGRITY_POLICY_VIOLATION), and
  Windows Security said it blocked part of the app. The same files start normally on the dev PC (Smart App Control
  off). CI builds `Moonlight.exe` and `AntiHooking.dll` afresh, unsigned, so each build is a file Microsoft's cloud
  has never seen; Smart App Control has no per-app exception. The other unsigned DLLs are upstream's, the same in
  every build. Fix for everyone: sign the Windows client (not decided). Workaround: Smart App Control off on that PC,
  or test with the Mac.

## Not yet verified (manual test procedures)
- **A layout change that survives a reboot, restored by the service at boot, on a physical PC.** Install the
  service elevated, run `topoctl change move-secondary`, reboot, log on, then `recover --list` must show 0 entries
  and `topoctl compare <saved>` must match.
- **Emergency hotkey:** start `tessera-agent.exe`, run `topoctl change move-secondary`, press Ctrl+Alt+Shift+F12, and
  check that the layout is back. It uses the same restore code as `recover.exe`, but nobody has pressed it in a test yet.
- **Local MSVC (EWDK) build** of the native components. CI builds them with MSVC; locally only the driver has been
  built with the EWDK.
- `vdd-install` reports the untrusted-publisher failure as win32 0x109, without the full SetupAPI/CERT_E code.
  Cosmetic; to look at in Phase 1.

## Decisions (2026-10-25)
- Product name **Tessera**.
- Public GitHub repo.
- Test VM: Windows 11 Pro (unactivated).
- Unattended work allowed (downloads, licenses, path mapping, real-monitor tests, VM admin account).
- D: is exFAT, so the dev environment uses `subst T:`, the EWDK, and repaired MSYS2 hard links (ADR 0004).

## Dev PC notes
- **Reinstalled 2026-10-26** as Windows 11 IoT Enterprise LTSC 2024 (26100); same hardware and BIOS settings. Ryzen 5
  7600X (AMD iGPU) + RTX 4060 Ti; Dell P2417H + H32S17. No third-party VDDs installed any more. C: now has ~420 GB
  free. The developer account is a local admin (UAC). The hypervisor is running (VBS). Redo checklist:
  `tools/setup/README.md`.
- Before the reinstall: Windows 11 Pro 26200 with MTT, Parsec and "Virtual Desktop" VDDs, Secure Boot off, ~17 GB free
  on C:.
- **Stability:** 7 unexpected restarts in 14 days, including 2 during this work (2026-10-26 06:12 and 06:29, no bugcheck
  recorded). Earlier crashes had bugchecks 0x1C7, 0x3B and 0x1E (2026-10-07/20/22/24), before this project started.
  These patterns usually point to memory instability or a faulty kernel driver. Worth checking before Phase 1, which
  stress-tests display drivers.
- "VirtualAudioDriver" (installed before this project) fails to load at boot (Kernel-PnP 219).
