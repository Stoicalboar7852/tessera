# Phase 5 acceptance: several clients at once

Tests for `docs/phase-5-design.md` and ADR 0011. Part A runs unattended on the dev PC; part B needs the Mac, a phone
or tablet with stock Moonlight, and someone at the dev PC. Results go in the table at the end.

## Part A: dev PC, unattended (about 20 minutes)

1. Stage the newest host build (not elevated): `tools\tests\Prepare-MultiStreamTest.ps1`. It takes the latest
   successful "host (Windows)" run on main.
2. Build the native tools (`mstream-client` needs the Phase 5 options): `cmake --build T:\build\native-mingw`.
3. From PowerShell opened as administrator, start `tools\tests\Run-MultiClientTest.ps1` with the keyboard, then leave
   the PC alone. Its monitors go dark several times, two test windows appear, and the mouse pointer moves by itself.
4. Read `logs\multiclient\<time>\results.md`. Every check is PASS. The `local-user` case only runs when the run starts
   within 4 minutes of your last input; otherwise it says INFO and is skipped. Some steps depend on how many encoder
   sessions the GPU allows (the first INFO line); with fewer than 6 they say INFO and are skipped.

If the monitors stay dark afterwards, press Ctrl+Alt+Del and sign out, or run elevated:
`D:\Remote streaming\build\native-mingw\tools\recover\recover.exe --restore --fallback`.

## Part B: the Mac and a phone or tablet (about 40 minutes)

The Mac runs the Tessera client; the phone or tablet runs stock Moonlight from its app store (the Windows laptop's
Smart App Control blocks unsigned builds). Someone needs to be at the dev PC; put the Mac and the phone next to it.

**Setup**
1. **Host build:** part A's step 1 has staged the newest host. Close any LAN test host window still open (type `q`).
2. **Note the dev PC's display settings:** Settings → System → Display: the monitor's resolution, refresh rate and
   HDR. Take a photo.
3. **Start the host:** open PowerShell as administrator on the dev PC and run:

   ```
   powershell -ExecutionPolicy Bypass -File "D:\Remote streaming\src\tools\tests\Start-LanTestHost.ps1" -HostSettings tessera_local_user_minutes=1
   ```

   Leave the window open; it shows the PC's address, the web UI's password, and asks for pairing PINs. This run also
   does Phase 4's B9 clean-up when it ends.
4. **Install the Mac client:** `ci.16` or above (`Moonlight-0.0.0-ci.16.dmg`; a copy is in
   `D:\Remote streaming\stage\phase5\clients-ci16\client-qt-macos\`). Quit Moonlight (Cmd+Q), move
   `/Applications/Tessera Moonlight.app` to the Bin, then install it as in `docs/tests/phase-3-acceptance.md`
   section 3, steps 1–3. The last line of **Settings → Displays** then says `Tessera client build 0.0.0-ci.16+…`.
5. **Pair both:** on the Mac and on the phone, add the dev PC (by its address if it doesn't show up), click it, and
   type the PIN into the host window with a name: `mac` for the Mac, `phone` for the phone.
6. On the Mac, **Settings → Displays**: **All displays**, with **Turn off host monitors while streaming** and **Lock
   host keyboard and mouse while streaming** ticked.
7. **The web UI:** on the dev PC open `https://localhost:47990` (user `tessera-test`, the password from the host
   window). Under **Troubleshooting** there is a **Connected clients** card; keep that page open.

**B1. The phone joins the Mac**
1. Don't touch the dev PC for 1 minute. On the Mac start **Desktop**. **Pass:** the dev PC's monitor goes off, the
   Mac shows its displays, and the web UI lists `mac` as **Primary** with names `mac-1`, `mac-2`, … .
2. On the phone start **Desktop**. **Pass:** the phone shows a desktop of its own (wallpaper, maybe the taskbar),
   not the Mac's screens. The Mac's picture freezes for about a second, then goes on. The dev PC's monitor stays off.
3. **Pass:** the web UI lists `phone` as **Joined** ("Joined beside another client") with the name `phone-1`.
4. On the Mac, drag a window to the right edge of the Mac's rightmost display and on. **Pass:** it appears on the
   phone.

**B2. Keyboard focus and the input policy**
1. On the Mac click into a window (Notepad, say) and type. On the phone, tap a different window and type with the
   phone's keyboard. **Pass:** each types where it last clicked or tapped.
2. On the phone, drag a finger (or the mouse) past the left edge of its display. **Pass (shared, the default):** the
   pointer goes onto the Mac's displays.
3. In the web UI, **Configuration → Audio/Video**: set **Multi-client: mouse of a client that joins** to **Stays on
   its own displays**, save, and restart the host (type `q`, then setup step 3 again; pair nothing). Start **Desktop** on the Mac, then on the
   phone. In the phone's Moonlight, switch to relative mouse mode if it has one (or use a game controller's stick
   as a mouse); move left past its display's edge. **Pass:** the pointer stops at the edge of the phone's display.
   Set it back to **Drives the whole desktop** afterwards.

**B3. The phone leaves, then the Mac**
1. With both streaming, put a window on the phone's display. On the phone, quit the app (in the app list, long-press
   Desktop → **Quit**). **Pass:** only the phone's stream ends; the Mac keeps streaming. The window is now on the
   Mac's main display, at about the same place and size. The web UI lists only `mac`.
2. Start **Desktop** on the phone again; it joins. On the Mac end the stream: Ctrl+Option+Shift+Q. **Pass:** within
   a few seconds the dev PC's monitor is back, as in the photo; the phone keeps streaming its own display.
3. End the phone's stream (quit the app). **Pass:** the layout is as in the photo.

**B4. The Mac joins the phone**
1. Don't touch the dev PC for 1 minute. Start **Desktop** on the phone first, then on the Mac.
2. **Pass:** the Mac shows, for a few seconds, "Joined beside another client: your displays are mac-1, mac-2" (one
   name per display), and "The host's monitors stay on: only the client that was there first can" (and the same for
   the lock). The dev PC's monitor stays on.
3. End both streams.

**B5. Someone working at the PC**
1. At the dev PC, use its mouse and keyboard (open a window). Within a minute, start **Desktop** on the Mac.
2. **Pass:** the Mac shows "Someone is using the PC: your displays were added beside theirs (mac-1, …)". The dev PC's
   monitor, its main display and its sound don't change; the Mac's displays are to the right of it.
3. At the dev PC, drag a window off the right edge of its monitor. **Pass:** it appears in the Mac's stream.
4. End the stream. **Pass:** the window comes back to the dev PC's monitor; the layout is as in the photo.

**B6. A lost connection**
1. Start **Desktop** on the Mac (primary), then on the phone.
2. Turn the phone's Wi-Fi off. **Pass:** the Mac keeps streaming; about a minute later the phone's display is gone
   (the Mac's picture freezes for a second then).
3. Turn Wi-Fi back on before the next try; start **Desktop** on the phone again and, within a minute, turn Wi-Fi off
   and on again and resume. **Pass:** the phone gets its display back as it was.
4. End both streams.

**Logs:** collect the Mac's logs (`Collect-ClientLogs.sh`) and put the zip next to the host log, which is in the run
folder the host window prints at the end (`logs\lan-test\<time>`).

## Results

| Test | Client | Date | Result | Notes |
|---|---|---|---|---|
| A (dev PC) | dev PC | | | |
| B1 the phone joins | | | | |
| B2 focus and input policy | | | | |
| B3 leaving | | | | |
| B4 the Mac joins | | | | |
| B5 someone at the PC | | | | |
| B6 lost connection | | | | |
