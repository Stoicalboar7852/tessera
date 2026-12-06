# Phase 3 acceptance: the Qt client on two client machines

Manual tests for `docs/phase-3-design.md` (acceptance 1–7) on real client hardware, with the dev PC as the host. The
dev PC's unattended run (`tools/tests/Run-QtClientTest.ps1`) covers what one PC can: stream counts, mixed and high
refresh rates, fallbacks and the absolute mouse. These tests cover what it can't: two physical monitors, real
fullscreen, both mouse modes, focus and keyboard, Wi-Fi and Ethernet, the Mac.

| Client | Monitors | Network |
|---|---|---|
| Windows laptop (Ryzen 5 4500U, 8 GB) | built-in + external, both 1920×1080 at 60 Hz | Wi-Fi |
| MacBook Pro (M5, 24 GB) | built-in ProMotion (up to 120 Hz) + 2560×1440 monitor at 144 Hz over HDMI | gigabit Ethernet (USB-C adapter) |

Allow about an hour per client. Results go in the table at the end; the log collector's zip goes to
`D:\Remote streaming\logs\phase3-acceptance\` on the dev PC.

## Retest after the first run (2026-11-05)

The first run found five problems; four are fixed (`docs/phase-3-design.md`, addendum). This short retest checks
those fixes, about 20 minutes in all.

**Setup**
- **Host:** as in section 1. The dev PC's staged host build is already the one with the fixes. Every run of
  `Start-LanTestHost.ps1` starts a new host (its own state in the run folder), so each client pairs again.
- **Windows laptop:** download the newest `client-qt-windows-x64` artifact (section 2, step 1). Unzip it **over** the
  existing `Tessera Moonlight` folder and replace the files. The client's settings stay.
- **Mac:** quit every Moonlight (Cmd+Q) and move the old `/Applications/Tessera Moonlight.app` to the Bin. Then
  install the newest `client-qt-macos` artifact as in section 3, steps 1–3 (both Terminal commands). A Dock icon kept
  from earlier may still open the old app: start it from Applications.
- **Check the build (both clients):** the last line of the **Displays** settings reads `Tessera client build
  0.0.0-ci.<n>+<commit>`; `<n>` is the number in the downloaded `.dmg`'s name and in the CI run's title. The session
  log has the same line (`Tessera: client build`).
- **Pairing:** if Moonlight shows the dev PC twice, or with a lock, delete the old entry (right-click it, then Delete
  PC), click the PC and type the PIN into the host window.

**R1. The Displays settings (both clients)**
1. Open the settings and choose **All displays** under **Displays**.
2. Check the picture: it shows your monitors arranged as in the OS settings, with the main display marked. Clicking
   a monitor shows its resolution, frame rate and bitrate.
3. Check Basic Settings: "Resolution and FPS" and the bitrate slider are replaced by a note pointing to Displays, with
   the total bitrate.
4. On the Mac, click the 144 Hz monitor and set its frame rate to 60 FPS and its bitrate to 30 Mbps. The total changes
   to match. Set the bitrate back with **Automatic**.
5. Choose **This display**: upstream's Resolution and FPS row and bitrate slider are back. Return to **All displays**.

**R2. The menu bar (Mac)**
1. Start **Desktop** with both monitors fullscreen.
2. Click into the stream on each monitor in turn. **Pass:** the macOS menu bar appears on neither monitor.
3. Press Cmd+Tab to another Mac app: the menu bar comes back. Click into the stream again: it hides again.

**R3. Ending the stream with Ctrl+Alt+Shift+Q (both clients)**
1. Start a session, then press Ctrl+Alt+Shift+Q (Ctrl+Option+Shift+Q on the Mac).
2. **Pass:** within a few seconds the virtual displays disappear on the dev PC, and its own monitors are back as
   before, without choosing "End session". Moonlight still shows Desktop as running.
3. Click Desktop again. **Pass:** the displays come back, in the same layout.

**R4. Two clients at once**
1. On the laptop, start a session (**All displays**).
2. Then start one on the Mac.
3. **Pass:**
   - the laptop's windows don't change (the same resolution and frame rate);
   - the Mac shows the laptop's displays (scaled, perhaps with black bars) and a message that another client is
     streaming;
   - after Ctrl+Option+Shift+Q on the Mac, the laptop's session carries on unchanged.
4. Press Ctrl+Alt+Shift+Q on the laptop: the displays go.

**R5. A lost connection (optional, laptop)**
1. During a session, turn the laptop's Wi-Fi off.
2. **Pass:** the session ends on the host within about 10 seconds. The virtual displays stay for about a minute, then
   go.
3. Repeat, but turn Wi-Fi back on and start the session again within the minute. **Pass:** it resumes on the same
   displays.

Collect the logs as in section 5. Note the results in the table in section 6 (R1–R5).

### Retest results (2026-12-06)

Windows laptop on Wi-Fi and MacBook Pro on Ethernet; host run `logs\lan-test\20261206-2241`, client logs in
`logs\phase3-acceptance\retest-20261206`.

- **Windows laptop, the new build:** R1 passes (the picture, each display's resolution, frame rate and bitrate).
  R3 passes: on Ctrl+Alt+Shift+Q the host removed the displays at once ("the client ended the stream"), and the next
  start brought them back. R4 passes, with the Mac starting first: the laptop got the Mac's two displays and the
  "another client is streaming" message; the displays stayed while the other client streamed and went when the last
  one quit.
- **Mac: the old build ran.** Its log has no per-display bitrate in the plan lines, which every build since the fixes
  writes, so R1 and R2 didn't test the fixes. With the old build the menu bar showed on the monitor without focus, and
  clicking that monitor didn't hide it until the app was activated again (Cmd+Tab away and back). The fix was made
  sturdier after this (presentation options, a level above the status items, windows ordered to the front when the
  focus moves) and a build label added.
- **R5:** not run.
- **Requests:** a second client should add its own monitors instead of sharing the first client's (Phase 5, F4); the
  host's monitors off (Phase 4, F3) and its keyboard and mouse locked during a session (Phase 4 design). Host sound:
  Moonlight's "Mute host PC speakers while streaming" (Audio settings, on by default) already does this; the host log
  shows the audio going to the virtual sink.

### Mac retest (after 2026-12-06)

The fixes for the Mac, about 10 minutes. Setup as above (the Mac part), with the host from section 1.

1. **Build:** the Displays settings end with `Tessera client build 0.0.0-ci.<n>+<commit>` (not missing, not older).
2. **Settings:** R1 on the Mac.
3. **Menu bar and Dock:** start **Desktop** with both monitors fullscreen. Click into the stream on one monitor, then
   the other, then back, a few times. **Pass:** no menu bar on either monitor at any point, and no Dock even with the
   mouse at the bottom edge. Cmd+Tab to another app: the menu bars and the Dock come back. Click into the stream:
   both menu bars go again.
4. **Ending:** with only the Mac streaming, R3 on the Mac.

Collect the Mac's logs as in section 5.

**Results (2026-12-06, build `0.0.0-ci.10+9c85cea`):** passed. Logs in
`logs\phase3-acceptance\mac-retest-20261206`.

- The earlier failure had a simple cause: the Mac was still opening an older copy of the app ("Tessera Moonlight").
  The new copy had been dragged in under the name "moonlight".
- Menu bar and Dock: hidden on both monitors while the stream has focus, and back after Cmd+Tab (the user; the log
  shows presentation options 0xa and both windows at level 26).
- Ending: R3 passes. The host removed the displays at once on each quit (23:34:27 and 23:38:10), and resuming brought
  them back.
- Host sound: not checked (no speakers on the host).
- New request: two options for the built-in display's notch (design addendum, 2026-12-06), checked below.

### Notch retest (Mac, after 2026-12-06)

About 5 minutes, with the host from section 1. Install the newest client build from CI as in section 3. The Displays
settings must end with a build number above `ci.10`.

1. **Options:** in Settings → Displays, select the built-in display. **Pass:** its size list starts with
   `3024 × 1890 (native, below the notch)`, then `3024 × 1964 (whole screen, notch cuts in)`. The external monitor
   has no whole-screen option.
2. **Below the notch:** keep native and start **Desktop**, with both monitors fullscreen. **Pass:** on the built-in
   display, the picture starts right below the notch and reaches the bottom edge, with no black bar. The strip beside
   the notch is black. Move the host's pointer to the top edge of that display: the pointer stays visible, with none of
   it behind the notch. Click between the two monitors, then Cmd+Tab away and back. The picture stays below the notch,
   and the strip stays black.
3. **Whole screen:** quit (Ctrl+Alt+Shift+Q), choose `3024 × 1964 (whole screen, notch cuts in)` and start again.
   **Pass:** the picture fills the whole built-in screen, with no black bars, and the notch covers the middle of its
   top edge.

Collect the Mac's logs as in section 5. Look for the lines `below the notch` and `whole screen (the notch cuts in)`.

## 1. Host: the dev PC

1. Open PowerShell **as administrator** and run:

   ```
   powershell -ExecutionPolicy Bypass -File "D:\Remote streaming\src\tools\tests\Start-LanTestHost.ps1"
   ```

   It installs the virtual display driver, opens the host's ports to the local network only (the firewall rules are
   named "Tessera LAN test"), starts the Tessera host and shows the PC's network address, the web UI's address with a
   one-time user name and password, and a prompt for pairing PINs. Leave the window open during the tests.
   If Windows asks whether to let `sunshine.exe` through the firewall, click Allow (Cancel would add a rule that blocks
   it); the script removes that rule too at the end.
2. The clients must be on the same network as the dev PC, not a guest Wi-Fi: the rules only accept the local subnet.
3. To end the tests, type `q` in that window (or press Ctrl+C). It stops the host, removes the driver and the firewall
   rules, and checks that the display layout is as before.

The host is the real thing here (unlike the dev-PC run): it makes stream 0's display its primary, so the taskbar and
new windows appear on the client's main monitor.

## 2. Windows laptop (Wi-Fi)

1. Download the `client-qt-windows-x64` artifact from the newest green run of **client Qt (Windows, macOS)** at
   https://github.com/Stoicalboar7852/tessera/actions/workflows/ci-client-qt.yml (sign in to GitHub; artifacts last 90
   days). Unzip it to a new folder, for example `Desktop\Tessera Moonlight`.
2. If the folder has `portable.dat.inactive`, rename it to `portable.dat`. The client then keeps its settings, pairing
   and logs in that folder and leaves an installed Moonlight alone.
3. Connect the external monitor and extend the desktop (Windows Settings > System > Display > "Extend these
   displays"). Note which one is the main display.
4. Use 5 GHz Wi-Fi if the router has it, with the laptop near the router and on mains power.
5. Start `Moonlight.exe`. The build isn't signed, so the first time Windows may say "Windows protected your PC": click
   More info, then Run anyway. If Windows asks whether to let Moonlight through the firewall, click Allow. The dev PC
   shows up by name; if it doesn't, use the + button and type the address the host window shows. Click it, then type
   the PIN Moonlight shows into the host window.
6. In Moonlight's settings, under **Displays**, choose **All displays**. Leave everything else at the defaults
   (automatic bitrate, V-Sync on, hardware decoding), with **Display mode: Fullscreen**.

## 3. MacBook Pro (Ethernet)

1. Download the `client-qt-macos` artifact from the same run and open the `.dmg` inside it.
2. Drag Moonlight to the Desktop (not to Applications, so a stock Moonlight there is kept), rename it to
   `Tessera Moonlight`, then move it to Applications.
3. The build isn't signed by a developer, so allow it once in Terminal:

   ```
   xattr -dr com.apple.quarantine "/Applications/Tessera Moonlight.app"
   ```

   ```
   codesign --force --deep --sign - "/Applications/Tessera Moonlight.app"
   ```

   It shares its settings and pairing with stock Moonlight, if that is installed; only the Displays choice is new.

   The first time it starts, macOS asks whether Tessera Moonlight may find devices on local networks: click Allow.
   Without it the app can't reach the PC (to change it later: System Settings > Privacy & Security > Local Network).
4. Plug in the Ethernet adapter and turn Wi-Fi off for the tests, so the stream can only use the cable. In System
   Settings > Network > Ethernet > Details > Hardware, the speed should read 1000baseT.
5. Built-in display: System Settings > Displays > Refresh rate **ProMotion**. External monitor: 144 Hz. Arrange the
   two side by side.
6. Pair and choose **All displays** as on the laptop (steps 5–6 above).

## 4. Tests

Run each test on both clients unless it says otherwise. Moonlight's shortcuts: Ctrl+Alt+Shift (Ctrl+Option+Shift on
the Mac) with **S** for the statistics overlay, **Z** to release or take the mouse, **X** for fullscreen, **Q** to end
the session.

To see each display's frame rate, open https://www.testufo.com in a browser window on each host display (through the
stream). It shows the rate the host display runs at; the overlay shows what the client receives and draws.

### T1. Two displays for 10 minutes (acceptance 1 and 2)

1. Start **Desktop**. Expect one fullscreen window per monitor, each showing a different host display, with the host's
   taskbar on your main monitor.
2. Turn the overlay on (S). It has a line per extra display ("Display 1: …").
3. Open TestUFO on both host displays and leave it running for 10 minutes.
4. Note for each display: resolution and Hz, the overlay's FPS (network / decoded / rendered), decode time, dropped
   frames, and the overlay's network latency.
5. End the session (Q).

**Pass:** each display runs at its monitor's rate (within 5 %), as TestUFO on that display shows; decoding is in
hardware for both (the overlay's decoder line, and the log); dropped frames don't keep growing; no error messages.

### T2. Mouse and keyboard (acceptance 3)

1. Settings: turn on **Optimize mouse for remote desktop instead of games** (absolute mode). Start a session.
2. Move the cursor slowly across the edge between the two monitors, both ways, near the top, middle and bottom.
   **Pass:** the host cursor follows onto the matching display at the same height, without a jump or a stop at the
   edge.
3. On the host, open Notepad on the second display, click into it and type a sentence; then click back to the first
   display and type there. **Pass:** every key arrives once, nothing sticks, and the session doesn't drop out of
   fullscreen.
4. End the session, turn the option off (relative mode, as for games), start again. **Pass:** the mouse is captured,
   the host cursor moves across both displays by itself and shows in the right window; Z releases and retakes the
   mouse.
5. With **Capture system keyboard shortcuts** set to "in fullscreen": the Windows key and Alt+Tab (Cmd+Tab on the Mac
   is the Mac's own, by design) act on the host, whichever window has focus.

### T3. Choosing displays (acceptance 4)

1. **This display:** one window, on the monitor Moonlight's window was on; looks and behaves as upstream Moonlight.
2. **Chosen displays** with one ticked: the launch warning "Fewer than two of the chosen displays are connected" and one
   window.
3. **Chosen displays** with both ticked: two windows.
4. Unplug the external monitor and open the settings: the Displays section is hidden. Plug it back in.

### T4. Fewer streams than asked for (acceptance 5)

1. In the host's web UI (address and password in the host window), page **Troubleshooting**, client list: turn off
   the multi-display switch for this client.
2. Start a session. **Pass:** one window, and a message in it for about 10 seconds saying multi-display isn't enabled
   for this client.
3. Turn the switch back on.

### T5. Mixed and high refresh rates (acceptance 6; the Mac)

1. With ProMotion and the 144 Hz monitor, start a session and open TestUFO on both host displays.
   **Pass:** about 120 on the built-in display's stream and 144 on the other, in TestUFO and in the overlay.
2. Note the overlay's numbers for both; this is the host's heaviest case (the built-in display streams at its native
   size).
3. Settings > Displays: click the built-in display, set **Resolution** to its "(desktop size)" option, then start
   again and note the numbers again.

### T6. V-Sync off (client-side VRR; the Mac, optional on the laptop)

Settings: V-Sync off. Start a session, play a video or a game whose frame rate varies. **Pass:** no tearing on the
ProMotion display (it adapts its refresh rate), smooth motion on both windows. Note anything odd. Turn V-Sync back on.

### T7. A monitor goes away mid-session

During a session, unplug the external monitor. **Pass:** the session ends with a message that the display was
disconnected; nothing hangs. Plug it back in.

### T8. One-monitor client (acceptance 7)

With the external monitor unplugged and **All displays** chosen, start a session. **Pass:** exactly upstream
Moonlight's behaviour: one window, no extra overlay lines.

## 5. Collecting the logs

After the tests, on each client:

- **Windows:** save
  https://raw.githubusercontent.com/Stoicalboar7852/tessera/main/tools/tests/Collect-ClientLogs.ps1 (right-click,
  Save as), then in PowerShell, in the folder you saved it to, `powershell -ExecutionPolicy Bypass -File
  Collect-ClientLogs.ps1 -MoonlightDir "<the folder from step 2.1>"`. It writes `tessera-client-logs-<time>.zip` to the
  Desktop.
- **Mac:** in Terminal, `curl -fsSLO https://raw.githubusercontent.com/Stoicalboar7852/tessera/main/tools/tests/Collect-ClientLogs.sh`
  and then `bash Collect-ClientLogs.sh`. It writes the same zip to the Desktop.

The scripts collect the newest Moonlight logs, the monitors, the GPU and the network link; nothing else. Copy the zips and the host window's
run folder (it prints it at the end) into `D:\Remote streaming\logs\phase3-acceptance\` on the dev PC.

## 6. Results

| Test | Client | Display: size @ Hz | FPS network / decoded / rendered | Decode ms | Dropped | Network latency | Pass? | Notes |
|---|---|---|---|---|---|---|---|---|
| T1 | Windows | | | | | | | |
| T1 | Mac | | | | | | | |
| T2–T8 | | | | | | | | |
| R1, R3, R4 | Windows | 1920×1080 @ 60 ×2 | | | | | Pass | 2026-12-06; R4 with the Mac first |
| R1, R2 | Mac | | | | | | Not tested | 2026-12-06: the old build ran; see "Retest results" |
| R5 | | | | | | | Not run | |
| Mac retest | Mac | 2560×1440 @ 144 + 3024×1890 @ 120 | | | | | Pass | 2026-12-06, ci.10: menu bar, Dock, ending; sound not checked |
| Notch retest | Mac | 3024×1890 below the notch, 3024×1964 whole screen | | | | | Pass | 2026-12-07, ci.13: both options as described (the user); no logs collected |
