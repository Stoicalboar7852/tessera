# Phase 3 summary: the Qt client on several monitors

_Closed 2026-12-07 at the user's choice (2026-12-06: close after the Mac retest, without T1–T8). Details are in
`docs/STATUS.md`, `docs/phase-3-design.md` (with its two addenda), `docs/tests/phase-3-acceptance.md`, ADR 0008 and
ADR 0009._

## Acceptance

Brief §8: "a 2-monitor Windows client and a 2-monitor macOS client each stream 2 host displays". Both did, over the
LAN to the dev PC.

| Run | Clients | Result |
|---|---|---|
| First laptop test, 2026-11-05 (`logs\lan-test\20261105-1734`) | Windows laptop (2 × 1080p60, Wi-Fi), MacBook Pro (built-in + 1440p at 144 Hz, Ethernet) | Both streamed 2 host displays; latency "hardly noticeable even on Wi-Fi" (the user). Five problems found, four fixed (design addendum, ADR 0009); the fifth (an idle host's monitors becoming primary) is Phase 5. |
| Retest, 2026-12-06 | Windows laptop | R1 (Displays panel), R3 (Ctrl+Alt+Shift+Q removes the displays), R4 (two clients at once) passed. |
| Mac retest, 2026-12-06 (build ci.10, `logs\phase3-acceptance\mac-retest-20261206`) | MacBook Pro | The menu bar and Dock stay hidden on both monitors; quitting removes the host's displays at once. |
| Notch retest, 2026-12-07 (build ci.13) | MacBook Pro | Both options for the built-in display work: the picture below the notch (native) and the whole screen with the notch cutting in. Reported by the user; no logs collected. |

**Not verified:**
- The detailed tests T1–T8: 10-minute runs with the per-stream statistics, relative (game) mouse mode across
  displays, choosing a subset of displays, fallbacks against stock Sunshine and a host limit on real clients, mixed
  and high refresh rates measured, V-Sync off, a monitor unplugged mid-session, a one-monitor client.
- The unattended dev-PC run (`Run-QtClientTest.ps1`): only its unelevated smoke run (2026-11-02).
- R5 (a lost connection on the laptop) and wired-LAN latency numbers (Phase 2 design decision 5).
- Host sound while streaming (no speakers on the host).

## What exists now

- **Build:** the Qt client builds the monorepo's `/common-c` (ADR 0008); CI builds Windows and macOS and keeps the
  artifacts 90 days. The client shows its build (`0.0.0-ci.N+sha`) at the end of the Displays settings and in its log.
- **Monitors and choice:** monitor discovery on Windows and macOS (`tessera/monitors`), with each monitor's native and
  desktop size, scale, refresh rate and, on MacBooks, the notch. The Displays settings: "this display", "all
  displays" or chosen ones, a picture of the monitors, and per monitor its resolution (native, desktop size, line
  counts; on a notched display native below the notch or the whole screen), frame rate and bitrate. Upstream's
  resolution and bitrate rows step aside while it is active.
- **Streaming:** one borderless fullscreen window and hardware decoder per extra stream (`tessera/multidisplay`),
  per-stream statistics, handling of a stream the host stops and a monitor unplugged. The mouse goes to the stream
  under the cursor; keyboard focus follows the windows. On macOS the stream windows stay above the menu bar and Dock,
  and below the notch unless the whole screen is chosen.
- **Host side (with the client):** a second client shares the first one's displays until Phase 5; the displays go
  when the client ends the stream (quit marker), or 60 s after a lost connection (ADR 0009).
- **Tools:** `Run-QtClientTest.ps1` (dev-PC harness), `Start-LanTestHost.ps1` (LAN test host), `Collect-ClientLogs`
  (`.ps1`, `.sh`).

## Findings worth knowing

1. **macOS:** SDL keeps only the focused fullscreen window above the menu bar. Tessera sets presentation options
   (hide the menu bar and Dock) and its own window level, and re-orders the windows when focus moves
   (`windowlevel_mac.mm`).
2. **An old copy of the app** caused the first Mac retest failure: check the build line before testing.
3. **A second client's resume** used to rebuild the first client's displays at its own modes. Sharing is the
   interim; Phase 5 gives each client its own displays.
4. **ENet can't tell a quit from a timeout**, so the client sends a quit marker as its disconnect data.

## Next: Phase 4 (host monitors off, input lock), then Phase 5

Phase 4's design was approved on 2026-12-06 and is built; its tests are in `docs/tests/phase-4-acceptance.md`.
Phase 5 (a second client adds its own monitors) follows.
