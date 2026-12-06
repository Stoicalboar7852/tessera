# Phase 4 acceptance: the host's monitors off and its keyboard and mouse locked

Tests for `docs/phase-4-design.md` and ADR 0010. Part A runs unattended on the dev PC; part B needs a client laptop
and someone at the dev PC. Results go in the table at the end; logs go to `D:\Remote streaming\logs\phase4-acceptance\`.

## Part A: dev PC, unattended (about 13 minutes)

1. Stage the newest host build (not elevated): `tools\tests\Prepare-MultiStreamTest.ps1`. It takes the latest
   successful "host (Windows)" run on main.
2. Build the native tools (`mstream-client` needs `--blank` and `--lock`): `cmake --build T:\build\native-mingw`.
3. From PowerShell opened as administrator, start `tools\tests\Run-BlankingTest.ps1` with the keyboard, then leave
   the PC alone. Its monitors go dark several times.
4. Read `logs\blanking\<time>\results.md`. Every check is PASS. The `local-user` case only runs when the run starts
   within 4 minutes of your last input; otherwise it says INFO and is skipped.

If the monitors stay dark afterwards, press Ctrl+Alt+Del and sign out, or run elevated:
`D:\Remote streaming\build\native-mingw\tools\recover\recover.exe --restore --fallback`.

**Run 1 (2026-12-07, `logs\blanking\20261207-0055`):** 22 checks passed, 2 failed. `host-kill` never started (the
harness left the app running; fixed). `silent` found a real problem: a session started a second after another ended
had its monitor back on 4 s later, because Windows re-applied its saved layout when the monitor finished waking. The
host now checks every 2 s and turns such a monitor off again (`blanking::check_blanked`); the new `restart` case
tests it.

**Run 2 (2026-12-07, `logs\blanking\20261207-0811`, host run 47664837023): all 25 checks passed**, the local-user
case included. In `restart` Windows turned the monitor on again 3.6 s into the second session; the host turned it off
at its next check, before the client connected, so the 4 s and 10 s samples both found it off.

## Part B: with a client laptop (about 40 minutes)

One laptop is enough; the steps say where the Mac and Windows differ. Someone needs to be at the dev PC and at the
laptop; put the laptop next to the dev PC.

**How to tell whether the dev PC's keyboard is locked when its monitor is off:** press Caps Lock on the dev PC's
keyboard. Locked, its light doesn't change; unlocked, it toggles (press it again to undo).

**Setup**
1. **Host build:** part A's step 1 has staged the newest host. Close any LAN test host window still open (type `q`).
2. **Note the dev PC's display settings:** Settings → System → Display (and Advanced display): the monitor's
   resolution, refresh rate (200 Hz) and HDR. Take a photo.
3. **Start the host:** open PowerShell as administrator on the dev PC and run:

   ```
   powershell -ExecutionPolicy Bypass -File "D:\Remote streaming\src\tools\tests\Start-LanTestHost.ps1" -HostSettings tessera_local_user_minutes=1
   ```

   The setting shortens the "someone is using the PC" wait from 5 minutes to 1, so the tests don't wait long. Leave
   the window open; it shows the PC's address and asks for pairing PINs.
4. **Install the client:** a build from 2026-12-07 or later, `ci.14` or above (the copy is in
   `D:\Remote streaming\stage\phase4\`).
   - **Mac:** quit Moonlight (Cmd+Q), move `/Applications/Tessera Moonlight.app` to the Bin, then install the new
     `.dmg` as in `docs/tests/phase-3-acceptance.md` section 3, steps 1–3 (both Terminal commands).
   - **Windows laptop:** unzip `client-qt-windows-x64` over the existing `Tessera Moonlight` folder, replacing the files.
   - Check the last line of **Settings → Displays**: `Tessera client build 0.0.0-ci.<n>+…` with `<n>` 14 or above.
5. **Pair:** each run of the LAN host is a new host. In Moonlight, delete the dev PC's old entry if it shows a lock
   (right-click → Delete PC), click the PC, and type the PIN Moonlight shows into the host window, with a name.
6. In **Settings → Displays**, choose **All displays**.

**B1. The settings**
1. In Moonlight's settings, under **Audio Settings**, below "Mute host PC speakers while streaming", there are two
   new checkboxes: **Turn off host monitors while streaming** and **Lock host keyboard and mouse while streaming**.
   Both are off.
2. Tick both. Quit Moonlight and start it again. **Pass:** both are still ticked.

**B2. Monitor off and input locked**
1. Don't touch the dev PC's keyboard or mouse for 1 minute.
2. On the laptop, start **Desktop**.
3. **Pass:** within a few seconds the dev PC's monitor goes to standby ("no signal" or dark), and the laptop shows
   the streams.
4. Watch the dev PC's monitor for 30 seconds. **Pass:** it stays off (a flash of a second or two is acceptable).
5. At the dev PC, move its mouse, click, and type. **Pass:** nothing happens in the stream on the laptop, and Caps
   Lock's light doesn't change. The laptop's mouse and keyboard still work in the stream.

**B3. A stream started right after another**
1. Leave the dev PC alone for 1 minute (B2's typing counts as someone using it), then end the stream on the laptop:
   Ctrl+Alt+Shift+Q (Ctrl+Option+Shift+Q on the Mac).
2. **Pass:** within a few seconds the dev PC's monitor is back, as in the photo. Don't touch the dev PC.
3. Within 5 seconds, start **Desktop** again on the laptop.
4. **Pass:** the dev PC's monitor goes off again and stays off for 30 seconds (it may come on for a second or two
   while Windows wakes it; the host then turns it off again).
5. End the stream (Ctrl+Alt+Shift+Q). **Pass:** the monitor is back as in the photo, and the dev PC's own keyboard
   and mouse work again.

**B4. Not while someone uses the PC**
1. Move the dev PC's mouse, then within a few seconds start **Desktop** on the laptop.
2. **Pass:** for about 10 seconds the stream shows a message: the host's monitors stay on because someone used the
   PC, and the host's keyboard and mouse stay unlocked for the same reason. The dev PC's monitor stays on and its
   mouse works.
3. End the stream.

**B5. Ctrl+Alt+Del while locked**
1. Untick **Turn off host monitors while streaming**; keep the lock ticked.
2. Don't touch the dev PC for 1 minute, then start **Desktop**.
3. At the dev PC, move the mouse. **Pass:** the pointer doesn't move (its monitor is on, so you can see it).
4. Press Ctrl+Alt+Del on the dev PC's keyboard. **Pass:** the dev PC's monitor turns grey: Windows shows its
   security screen (Lock, Switch user, Sign out, Task Manager) on the main display only, and during the session that
   is the laptop's main monitor. The stream on the laptop freezes while it shows (or ends): the test host can't
   capture that screen. If it ends, that's the test host's limit, not a failure.
5. Press Esc on the dev PC's keyboard. The desktop is back, the stream moves again, and the dev PC's mouse is still
   locked.
6. End the stream, and tick **Turn off host monitors while streaming** again.

**B6. The emergency hotkey**
1. Don't touch the dev PC for 1 minute, then start **Desktop** (both ticked). The monitor goes off.
2. At the dev PC, hold Ctrl, Alt and Shift and press F12.
3. **Pass:** the dev PC's keyboard and mouse work again: Caps Lock's light toggles, and moving its mouse moves the
   pointer in the stream on the laptop. The monitor stays off: the LAN test host runs without `tessera-agent`, which
   would also bring the monitors back.
4. End the stream. **Pass:** the monitor is back as in the photo.

**B7. A lost connection**
1. Don't touch the dev PC for 1 minute, then start **Desktop** (both ticked).
2. Cut the laptop's network: on the Mac unplug the Ethernet cable; on the Windows laptop turn Wi-Fi off.
3. **Pass:** about 15–20 seconds later the dev PC's keyboard works again (Caps Lock toggles), while its monitor stays
   off.
4. **Pass:** about a minute after that, the monitor comes back as in the photo.
5. Reconnect the laptop's network. Moonlight may say the connection was lost; that's expected.

**B8. Both unticked**
1. Untick both checkboxes and start **Desktop**.
2. **Pass:** the dev PC's monitor stays on and its keyboard and mouse work during the stream, as before Phase 4.
3. End the stream and tick both checkboxes again.

**B9. A restart with the monitor off (last)**
1. Don't touch the dev PC for 1 minute, then start **Desktop** (both ticked). The monitor goes off.
2. In the stream on the laptop, restart the dev PC: Start → Power → Restart.
3. **Pass:** the dev PC restarts and its monitor shows the sign-in screen. After signing in, the display settings
   are as in the photo.
4. Clean up after the interrupted host: start the LAN host again (setup step 3) and type `q` once it runs. It
   removes the driver and the firewall rules the restart left behind.

**Logs:** collect the laptop's logs as in Phase 3 (`Collect-ClientLogs.ps1` or `.sh`). The host log is in the run
folder the host window prints at the end (`logs\lan-test\<time>`). Put the client zip next to it.

## Results

| Test | Client | Date | Result | Notes |
|---|---|---|---|---|
| A (dev PC), run 1 | dev PC | 2026-12-07 | 22 of 24 | host-kill (harness) and silent (monitor woken by Windows) failed; both fixed |
| A (dev PC), run 2 | dev PC | 2026-12-07 | 25 of 25 | host run 47664837023; Windows woke the monitor once in `restart`, the host turned it off again |
| B1 settings | Mac, ci.14 | 2026-12-07 | Pass | both checkboxes ticked; the client sent `tmsblank`/`tmslock` in every session |
| B2 monitor off, input locked | Mac, ci.14 | 2026-12-07 | Pass | the monitor went to "no signal" standby and stayed off |
| B3 a stream right after another | | | Not run | part A's `restart` case covers it (run 2) |
| B4 local user | Mac, ci.14 | 2026-12-07 | Pass | both refused (`local-user`), both messages shown over the stream (client log) |
| B5 Ctrl+Alt+Del while locked | Mac, ci.14 | 2026-12-07 | Pass | the dev PC's monitor turned grey and the choices showed on the client's main display (now in ADR 0010); capture stopped for 8 s; Esc returned and the lock held |
| B6 emergency hotkey | Mac, ci.14 | 2026-12-07 | Pass | input back, monitor stayed off (no `tessera-agent`); the session later ended on a network drop at the Mac (same log as B7's unplug) |
| B7 lost connection | Mac, ci.14 | 2026-12-07 | Pass | input back when the host noticed, about 10 s after the unplug; monitor back 60 s later |
| B8 unticked | Mac, ci.14 | 2026-12-07 | Pass | both sent as 0; no problems reported |
| B9 restart | Mac, ci.14 | 2026-12-07 | Pass | monitor and input back during the restart; layout after sign-in equals the saved one (`topoctl compare`) |
