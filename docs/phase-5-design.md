# Phase 5 design: session arbiter and multi-client

_Proposed 2026-12-07; approved by the user the same day, as written._

## Goal

Brief F4: the host knows who is using it: nobody, someone at the PC, or n streaming clients. A client that arrives
while the PC is in use doesn't take over the existing displays: the host adds new virtual displays for it and extends
the desktop onto them. Each client's displays are its own, named `<ClientName>-<n>`, and go when that client leaves.
An input policy says whether a joining client's mouse may leave its own displays.

**Acceptance (brief §8):** the F4 scenarios pass as scripted tests on the dev PC and as manual tests with real
clients:
1. A client arriving at an idle host takes over as today (its main monitor becomes Windows' main display; monitors
   off and the lock if asked).
2. A second client joins: its own displays appear to the right of the desktop, named after it; the first client's
   displays, the host's monitors and the lock don't change.
3. A client arriving while someone uses the PC joins too: the local user's monitors, main display, resolution and
   sound stay as they are.
4. When a client leaves, only its displays go, and windows on them move to a remaining display. The others keep
   streaming.
5. A client whose connection was lost gets its displays back if it returns within 60 s; the others are unaffected.
6. With the confined policy, a joining client's mouse can't leave its own displays.
7. Every transition of the state machine has a unit test.

## Today (after Phase 4)

- The host keeps **one set** of virtual displays. A second client gets the first one's displays, unchanged
  (`shared-displays`, Phase 3's interim), and the reply says so.
- A client that streams one display (stock Moonlight, or Tessera's "This display") gets **no** virtual display: it
  sees the host's main monitor, and Sunshine's display settings may change that monitor's resolution.
- Displays are released only when the **last** session ends. Each display set journals and restores the whole layout
  by itself, which works only for one set at a time.
- Phase 4 already detects the local user (keyboard and mouse) and refuses monitors-off and the lock while they are
  active. It doesn't stop the client from becoming the main display, changing the monitor's resolution, or
  switching the host's sound to the client.
- Displays are numbered in stream order, not left to right.

## What the user sees

- **First client, idle host:** as today.
- **A second client** (another laptop, a phone with stock Moonlight): its monitors appear as new screens to the
  right of the desktop, named e.g. `ipad-1`. For a few seconds it sees a message: "Joined beside another client:
  your displays are ipad-1" (Tessera client; stock clients just stream). The first client's picture freezes for
  about a second while Windows adds the displays.
- **Someone at the PC** when a client connects: their screens, main display and sound don't change; the client's
  displays appear to the right, so they can drag windows onto them. The client sees "Someone is using the PC: your
  displays were added beside theirs".
- **Leaving:** the client's screens disappear; windows that were on them move to the main display.
- **Host web UI** (Tessera section): who is connected, as which role, with which display names; the input policy;
  where joining clients' displays go; whether a joining client may take over the host's sound.

## Decisions (recommended)

1. **A state machine in host-helpers (`session_arbiter`), pure and unit-tested.** It holds the facts: is the local
   user active (Phase 4's detector), the connected clients with their role (*primary* or *joined*) and state
   (streaming, or lost and waiting up to 60 s), and Game Mode. The F4 state follows from them:
   GameModeActive, else DesktopClientActive(n) with n > 0, else LocalUserActive, else Idle. Events: a client
   arrives, quits, loses its connection, returns, its grace ends; the local user becomes active or idle (read when a
   decision needs it). The arbiter decides each arriving client's role: **primary** only in Idle, otherwise
   **joined**.
2. **Roles.**
   - The *primary* client behaves as today: its stream 0 becomes Windows' main display (`tessera_make_primary`),
     and it may turn the monitors off and lock the input (Phase 4).
   - A *joined* client never changes what is there: no main display, no monitors off and no lock (reply token
     `joined`), no Sunshine display settings, and it doesn't switch the host's sound to itself ("Mute host PC
     speakers") unless the host's setting `tessera_join_audio` allows it. It still receives the desktop's sound,
     like every client today.
   - Roles don't move. When the primary client leaves, its displays go, the monitors come back and the lock ends; the
     others stay joined.
3. **Every joined client gets its own virtual displays**, one per requested monitor, also when it asks for one
   display or sends no display list (stock Moonlight, Tessera's "This display"): then one display at its launch
   mode (`mode=`). Phase 3's sharing goes away; old Tessera clients still understand `shared-displays` from old
   hosts. Without the display driver, a joined client falls back to today's single stream of the main monitor and the
   reply says `no-display-driver`.
4. **One owner for the layout (`display_arbiter` in the host).** It journals the host's own layout once, before the
   first virtual display, and keeps one display group per client (the driver handle and its displays). Every arrival
   or departure is one display change (ADR 0006), computed from the host's layout plus the groups in the order the
   clients arrived: the primary's group as today, each joined group to the right of everything before it
   (`tessera_join_placement`: `right`, the default, `left`, `below`). Monitors-off stays the primary's and is
   recomputed with each change. After a crash the driver drops all displays and the watchdog restores the journaled
   layout, as today. A new ADR (0011) records this ownership model.
5. **Departure, per client.** Quitting removes the client's group at once; a lost connection keeps it 60 s for that
   client (its certificate) to return; a return with the same monitors reuses the group, with other monitors
   replaces only that group. Before a group goes, the host moves the visible top-level windows on its displays to
   the main display of the layout that remains (same relative position and size, maximised stays maximised;
   `SetWindowPlacement`, a documented API, brief §4.4).
6. **Names: `<ClientName>-<n>`, n left to right** (by x, then y) in the client's arrangement. ClientName is the name
   given at pairing, cut to 24 characters. If a connected client already has that name, the newcomer becomes
   `<name> 2` (then 3, …). The names are the monitors' names in Windows, and appear in the host log, the web UI and
   the launch reply (`TesseraNames`), so the client can show them and Phase 6 can route windows to them.
7. **Input policy `tessera_input_policy`.**
   - `shared` (default): as today; every client drives the one desktop and the last input wins.
   - `confined`: a joined client's mouse stays on its own displays. Absolute positions already land on the
     client's own stream; relative movement (games, mouse capture) is clamped by the host to the nearest of the
     client's display rectangles. The primary client and the PC's own mouse aren't confined.
   - Keyboard focus is Windows' own: it follows the window last clicked, by whichever client. Nothing to build; it's
     in the tests.
8. **Encoder budget across clients.** All streams of all clients share the GPU's concurrent encoder sessions. A
   joined client gets what is left (`encoder-limit`); with nothing left it is refused with a clear message (brief
   §4.5). The start-up probe tries up to 8 sessions (today 4, the per-client maximum, which stays 4).
9. **The local user includes game controllers** (F4): physical gamepad and joystick input through Raw Input counts,
   the host's own virtual controllers (ViGEmBus, libvirtualhid) don't, recognised by the device tree they belong to.
10. **Game Mode waits for Phase 7.** The arbiter has the GameModeActive state and the rule "offered only in Idle,
    otherwise disabled with a reason", unit-tested; the app list entry and the greyed-out button come with the Game
    Mode app.
11. **Not in this phase:** per-app sound to each client (F4's stretch goal), window routing (Phase 6).

## Protocol (`protocol/multistream.md`)

- Launch/resume reply: `TesseraRole` (`primary` or `joined`), with `TesseraJoinReason` (`clients` or `local-user`)
  when joined; `TesseraNames` (the display names in stream order, `~`-separated). Sent when the request had a display
  list, `tmsblank` or `tmslock`.
- New token `joined` for `TesseraBlank` and `TesseraLock`.
- Section 2's "one set of virtual displays" and `shared-displays` are replaced by section 2b (multi-client).
- `TESSERA_MULTISTREAM_VERSION` stays 1: old clients ignore the new elements; an old client that joins simply gets
  its own displays.

Added while building (ADR 0011): a client signals its quit also in a single-stream session on a host that gives
roles, and `/cancel` while other clients stream ends only the requesting client's stream (section 7).

## Components

- `host-helpers/common`: `session_arbiter.h/.cpp` (decision 1, 10), `display_names` (decision 6), the layout of
  several groups (`multistream::layout` extended) and the confinement clamp, all pure with unit tests.
- `host/src/tessera/display_arbiter.h/.cpp` (new) owns the journal, the groups and the changes; `display_session`
  becomes a group (driver handle and displays) without its own journal or restore.
- `multistream_host.cpp`: roles in `plan_launch`, a virtual display for one-display joiners, per-session release
  (`stream.cpp`'s session end, marked), the encoder budget, the reply; `nvhttp.cpp` (marked): a joined client doesn't
  apply Sunshine's display settings or switch the sound.
- `local_input.cpp`: game controllers (decision 9).
- `input.cpp` (marked): the clamp for `confined`.
- `window_mover` (host, Windows): decision 5.
- Host config and web UI: `tessera_input_policy`, `tessera_join_placement`, `tessera_join_audio`, and the status
  panel.
- Qt client: the joined message with the display names; nothing else changes.
- `mstream-client`: `--expect-role` and the names in its report; the dev-PC harness `Run-MultiClientTest.ps1`.

## Tests

- **Unit:** every arbiter transition and role decision; names (left to right, duplicates); the layout with groups
  added and removed in any order and each placement; the encoder budget; the clamp; the window target rectangle.
- **Dev PC, elevated, unattended** (`Run-MultiClientTest.ps1`, two or three `mstream-client` identities): A takes
  over with monitors off; B joins (own displays to the right, named, A's displays and the monitors unchanged, B's
  blank and lock refused `joined`); C without a display list joins with one display; the encoder budget; a test
  window on B's display moves when B quits; A quits while B streams (monitors back, B unchanged); a lost connection
  and a return within 60 s; confined (relative moves clamped); a client while the local user is active (the harness
  is started from the keyboard, as in Phase 4) joins and changes nothing.
- **Manual:** the Mac as one client and a phone or tablet with stock Moonlight as the other (the Windows laptop's
  Smart App Control blocks unsigned builds); someone working at the PC while the Mac connects; the shared and
  confined policies; drag a window from the PC's monitor onto the client's display.

## Risks

- Each arrival or departure is a display change: every client's picture freezes for about a second (Phase 1
  measured about 1 s per batch). Expected; logged.
- Windows may still rearrange windows when displays go. The host moves them first; what Windows does after is
  checked in the tests.
- Encoder limits differ by GPU: 4 to 8 on recent NVIDIA consumer cards, fewer on some AMD and Intel ones.
- Sunshine's sound is one desktop mix for everybody; a joined client hears what the local user hears.
- Two clients paired under the same name get `<name> 2` for as long as both are connected; the numbering isn't kept
  between sessions.
