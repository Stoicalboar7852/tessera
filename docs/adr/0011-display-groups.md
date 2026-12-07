# ADR 0011: One owner for the display layout, with one display group per client

- **Status:** Accepted (2026-12-07, with `docs/phase-5-design.md`, decisions 4 and 5). Supersedes the "one set of
  virtual displays" part of ADR 0009.

## Context

Until Phase 4 the host kept one set of virtual displays. The set journaled the host's layout when it was made,
added its displays, applied the client's arrangement, and on removal put the journaled layout back. A second client
shared the set (ADR 0009).

Phase 5 gives every client its own displays (brief F4). Clients arrive and leave in any order. If each set kept
journaling and restoring by itself, a set removed out of order would restore a layout that still contains another
client's displays, or drop them; the journal would hold several overlapping entries; and monitors-off (Phase 4) would
be undone by whichever set changed the layout last.

## Decision

- **A display arbiter in the host owns the layout.** It captures and journals the host's own layout once, before the
  first virtual display, and removes the journal entry after the last display is gone and that layout is back.
- **A display group per client**: its driver handle, the monitors it added and their names. A group doesn't journal
  or restore anything.
- **Every change is computed from the model**, never from the previous change: the host's displays where the journal
  says, then the groups in the order the clients arrived. The primary client's group is placed as before (to the
  right of the host's displays, its stream 0 as Windows' main display if configured); each joined group goes beside
  everything before it (`tessera_join_placement`). Monitors-off belongs to the primary group and is part of every
  change while that group exists. One display change per arrival or departure (ADR 0006), after the driver has added
  or removed the group's monitors.
- **Departure** moves the visible windows on the group's displays to the main display of the remaining layout, then
  removes the group's monitors, then applies the layout computed without the group (gaps close). When the last group
  goes, the journaled layout comes back as today.
- **Crashes** are unchanged: the driver removes the monitors of a closed handle, and the watchdog restores the
  journaled layout.
- **A client's quit is its own** (added while building Phase 5): a client that ends its stream says so also in a
  single-stream session when the host gives roles (`LiTesseraSetSignalQuit`), since it may have a display of its own;
  and a client's `/cancel` (Moonlight's "Quit app") while other clients stream ends only its own stream and removes
  its group instead of quitting the app for everybody (protocol/multistream.md section 7).

## Consequences

- The pure parts (where each group goes, names, the role of an arriving client) live in `host-helpers` with unit
  tests; the arbiter only applies them.
- A departure can move the groups that arrived later (the gap closes), and every arrival or departure briefly
  freezes every client's picture (about a second, Phase 1's measurements).
- The journal still holds one entry, so `recover.exe` and the watchdog need no change.
