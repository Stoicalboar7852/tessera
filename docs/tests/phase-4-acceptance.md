# Phase 4 acceptance: the host's monitors off and its keyboard and mouse locked

Tests for `docs/phase-4-design.md` and ADR 0010. Part A runs unattended on the dev PC; part B needs a client laptop
and someone at the dev PC. Results go in the table at the end; logs go to `D:\Remote streaming\logs\phase4-acceptance\`.

## Part A: dev PC, unattended (about 12 minutes)

1. Stage the newest host build (not elevated): `tools\tests\Prepare-MultiStreamTest.ps1`. It takes the latest
   successful "host (Windows)" run on main.
2. Build the native tools (`mstream-client` needs `--blank` and `--lock`): `cmake --build T:\build\native-mingw`.
3. From PowerShell opened as administrator, start `tools\tests\Run-BlankingTest.ps1` with the keyboard, then leave
   the PC alone. Its monitors go dark several times.
4. Read `logs\blanking\<time>\results.md`. Every check is PASS. The `local-user` case only runs when the run starts
   within 4 minutes of your last input; otherwise it says INFO and is skipped.

If the monitors stay dark afterwards, press Ctrl+Alt+Del and sign out, or run elevated:
`D:\Remote streaming\build\native-mingw\tools\recover\recover.exe --restore --fallback`.

## Part B: with a client laptop (about 30 minutes)

**Setup**
- **Host:** as in `docs/tests/phase-3-acceptance.md` section 1 (`Start-LanTestHost.ps1`, elevated), after part A's
  step 1, so the LAN host runs the Phase 4 build. Note the monitors' layout first (Settings → System → Display:
  positions, main display, resolution, refresh rate, HDR), or take a photo of that page.
- **Client:** the newest `client-qt-windows-x64` or `client-qt-macos` artifact. The **Displays** settings' last line
  shows the build; it must be from 2026-12-07 or later.

**B1. The settings**
1. Open Moonlight's settings. Under Audio, below "Mute host PC speakers while streaming", there are two new
   checkboxes: **Turn off host monitors while streaming** and **Lock host keyboard and mouse while streaming**. Both
   are off.
2. Tick both. Close and reopen Moonlight: they're still ticked.

**B2. Monitors off and input locked**
1. Choose **All displays** under Displays and start **Desktop**.
2. **Pass:** within a few seconds the dev PC's monitors go to standby ("no signal"), and the streams on the laptop
   work.
3. At the dev PC, move its mouse and type. **Pass:** nothing happens on the stream; the laptop's mouse and keyboard
   still work.
4. At the dev PC, press Ctrl+Alt+Del. **Pass:** the security screen appears (seen on the laptop's stream, or on the
   monitors if they wake for it). Press Esc to return.

**B3. Everything back when the stream ends**
1. On the laptop, press Ctrl+Alt+Shift+Q (Ctrl+Option+Shift+Q on the Mac).
2. **Pass:** within a few seconds the dev PC's monitors are back exactly as noted in the setup, and its own keyboard
   and mouse work.

**B4. Not while someone uses the PC**
1. Use the dev PC's mouse, then within a minute start **Desktop** on the laptop.
2. **Pass:** the stream starts with a message that the host's monitors stay on and its keyboard and mouse stay
   unlocked because someone used the PC; nothing turns off or locks. End the stream (Ctrl+Alt+Shift+Q).
3. Lock the dev PC (Win+L) and start **Desktop** again. **Pass:** the monitors go off and the input locks as in B2.
   End the stream.

**B5. The emergency hotkey**
1. With both checkboxes ticked and nobody at the PC for 5 minutes (or after Win+L), start **Desktop**.
2. At the dev PC, press Ctrl+Alt+Shift+F12 on its own keyboard. **Pass:** its keyboard and mouse work again. (The LAN
   test host runs without `tessera-agent`, so the monitors only come back when the stream ends.)
3. End the stream: the monitors come back as before.

**B6. A connection lost**
1. Start **Desktop** with both checkboxes ticked (PC locked or untouched for 5 minutes), then turn the laptop's Wi-Fi
   off (or unplug its network cable).
2. **Pass:** the dev PC's keyboard and mouse work again within about 15 seconds (the host notices the lost connection);
   the monitors stay off for about a minute more, then come back as before.
3. Turn the network back on.

**B7. A reboot with the monitors off**
1. Start **Desktop** with "Turn off host monitors" ticked (PC locked or untouched for 5 minutes).
2. In the stream, restart the dev PC (Start → Power → Restart).
3. **Pass:** after the restart the dev PC's monitors show the sign-in screen, and after signing in their layout is as
   noted in the setup.
4. Clean up after the interrupted LAN test: start `Start-LanTestHost.ps1` again (elevated) and type `q` once it runs.

**B8. Unticked**
1. Untick both checkboxes and start **Desktop**. **Pass:** the dev PC's monitors stay on and its keyboard and mouse
   work during the stream, as before Phase 4.

Collect the client's logs as in Phase 3 (`Collect-ClientLogs.ps1` or `.sh`); the host log is in the LAN test's run
folder.

## Results

| Test | Client | Date | Result | Notes |
|---|---|---|---|---|
| A (dev PC) | | | | |
| B1 settings | | | | |
| B2 monitors off, input locked | | | | |
| B3 back after the stream | | | | |
| B4 local user | | | | |
| B5 emergency hotkey | | | | |
| B6 connection lost | | | | |
| B7 reboot | | | | |
| B8 unticked | | | | |
