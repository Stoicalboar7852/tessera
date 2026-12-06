# Platform feature matrix

Legend: ✅ planned (supported by design) · ⚠️ limited · ❌ not possible on the platform.
"Verified" stays empty until the feature has been tested on a real device (Phase 11 checks the whole matrix).

| Feature | Win | macOS | Android | Android TV | iPadOS | iOS | Verified |
|---|---|---|---|---|---|---|---|
| Multi-monitor | ✅ | ✅ | ✅ secondary display (`Presentation`) | ❌ | ✅ external display | ❌ | Win, macOS: 2 host displays on 2-monitor laptops (2026-11-05), fixes retested 2026-12-06/07 (`docs/phase-3-summary.md`) |
| Controllers (multi) | ✅ | ✅ | ✅ | ✅ | ✅ | ✅ | — |
| Mic | ✅ | ✅ | ✅ | ⚠️ remote mic | ✅ | ✅ | — |
| Camera | ✅ | ✅ | ✅ | ⚠️ if present | ✅ | ✅ | — |
| Storage redirection | ✅ | ✅ | ✅ | ⚠️ | ⚠️ Files provider | ⚠️ Files provider | — |
| Raw USB/IP | ✅ | ⚠️ no kernel-claimed devices | ⚠️ USB host only | ❌ | ❌ | ❌ | — |
| Window routing UI | ✅ | ✅ | ✅ | ✅ | ✅ | ✅ | — |

## Host (Windows) limitations known so far

| Area | Limitation | Source |
|---|---|---|
| Camera passthrough | Windows 11 only (`MFCreateVirtualCamera`); unsupported on Windows 10, and the UI says so | brief §5.7 |
| XInput | 4 pads max; beyond 4, DualShock 4 / DualSense emulation | brief §5.5 |
| Shell Launcher | Enterprise/Education only; Pro uses per-user Winlogon `Shell` | brief §5.4 |
| Topology restore | Per-monitor DPI, SDR white level and virtual-mode desktop scaling are not captured | ADR 0003 |
| Emergency hotkey | Can't fire on the secure desktop (lock screen, UAC prompt); `recover.exe` and the service watchdog cover it | Phase 0 design §4.5 |
| Several clients at once | One set of virtual displays: a second client shares the first one's displays, at their modes, until Phase 5 (F3) | ADR 0009 |
| Input lock | Needs the client's input injected with `SendInput`; refused while libvirtualhid's virtual HID devices exist. Controllers, touch and pens aren't locked | ADR 0010 |
| Host monitors off | The monitors' own speakers (HDMI/DisplayPort audio) go with them; some monitors show a banner before standby | `docs/phase-4-design.md` |
| Ctrl+Alt+Del during a session | Windows shows that screen on its main display only, which in a multi-display session is the client's; at the PC the monitor turns grey | ADR 0010, `docs/phase-4-summary.md` |

## Client limitations known so far

| Platform | Limitation | Source |
|---|---|---|
| Windows 11 | Smart App Control blocks the unsigned CI build (`AntiHooking.dll`, error 0xc0e90002); signing not decided | `docs/STATUS.md` (Known issues) |
