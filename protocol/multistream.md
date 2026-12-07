# multistream v1: one video stream per client monitor

Constants and structures: `protocol/include/tessera/protocol.h`. Decision record: ADR 0007.

Stream 0 is the session's ordinary GameStream video stream, unchanged. Streams 1 .. k-1 are added by this extension.
A client or host that doesn't support it never sees any of the following.

## 1. Capability (`/serverinfo`)

The host adds two elements to the `root` of its `/serverinfo` reply:

| Element | Value |
|---|---|
| `TesseraMultiStream` | highest supported version (1) |
| `TesseraMaxStreams` | streams it can run now, stream 0 included: the minimum of its configuration, `TESSERA_MAX_STREAMS` and the encoder sessions its GPU allows |

A client uses multi-stream only if `TesseraMultiStream` ≥ 1, `TesseraMaxStreams` ≥ 2 and it wants more than one
display.

## 2. Display list (`/launch`, `/resume`)

The client adds `tmsv=1&tmsd=<list>` to its `/launch` (or `/resume`) request.

`<list>` is one entry per client monitor, joined by `~`. Each entry has 9 fields, joined by `.`:

| # | Field | Rules |
|---|---|---|
| 1 | monitor key | lowercase hex, 2–64 digits, even length. Stable per client monitor (the client's own monitor ID, hashed if longer). Unique within the list. |
| 2 | width | pixels, 640–8192 |
| 3 | height | pixels, 480–8192 |
| 4 | refresh numerator | refresh = numerator / denominator Hz, 23–500 Hz (60000/1001 for 59.94) |
| 5 | refresh denominator | ≥ 1 |
| 6 | x | position in the client's layout, in the same pixel units as width and height; `-` allowed; \|x\| ≤ 32767 |
| 7 | y | as x |
| 8 | DPI | 48–1200, or 0 if unknown |
| 9 | flags | decimal; bit 0 = HDR |

Entry 0 is the client's primary monitor; its width, height and refresh must match `mode=`. The list holds at most
16 entries and 2048 characters, and the host takes the first k it can run. Example (two monitors, the second to the
right and HDR):

```
tmsv=1&tmsd=a1b2c3d4.2560.1440.60.1.0.0.109.0~e5f60718.1920.1080.60000.1001.2560.180.92.1
```

The host validates the whole list before it acts. If the list is invalid, the client lacks the permission, or the
host can't create displays, the session runs with one stream (today's behaviour) and the reply says why.

**Reply:** the launch/resume XML adds `TesseraStreams` (k, the streams this session will have, ≥ 1) and, when k is
less than the list's length, `TesseraReason` (a token: `host-limit`, `encoder-limit`, `not-permitted`,
`no-display-driver`, `display-failed`, `invalid-request`, `unsupported`). Phase 3 hosts may also send
`shared-displays` (another session's displays were shared); clients keep understanding it.

**Host behaviour:**
- One virtual display per accepted entry, added in one request.
- The monitor ID is the first 16 bytes of SHA-256(`"tessera-monitor-v1"` ‖ client certificate PEM ‖ key bytes).
- The physical size is derived from the DPI, and the name is `<client name>-<n>`.
- The displays are arranged like the client's layout, with entry 0 as the primary client's main display (section
  2b). If the client's rectangles overlap or don't touch, they are placed left to right by x instead, top edges
  aligned.
- Each client (its certificate) has its own displays (section 2b). A later launch or resume by the same client
  **reuses** them if they were made for the same monitors and modes, and otherwise **replaces** only them.
- When the client's stream ends and the app keeps running, its displays are removed at once if the client ended the
  stream (section 7). If the connection was lost, they are removed after 60 seconds unless that client streams
  again. All displays are also removed when the app exits or the session is cancelled.

## 2a. The host's monitors and input (`/launch`, `/resume`; Phase 4)

A client may add `tmsblank=<0|1>` (turn the host's own monitors off while streaming) and `tmslock=<0|1>` (lock the
host's own keyboard and mouse while streaming), with or without a display list. A host that doesn't know them
ignores them. For a client that sends neither, the host uses its settings `tessera_blank_monitors` and
`tessera_lock_input` (`off`: only when asked; `on`: also for clients that don't say; `never`: not even when asked).

**Reply:** when the request had `tmsblank` or `tmslock`, the launch/resume XML adds `TesseraBlank` and `TesseraLock`,
each `on`, `off`, or why the host doesn't do what was asked:

| Token | Meaning |
|---|---|
| `local-user` | Someone used the PC in the last `tessera_local_user_minutes` (5) while it was unlocked |
| `no-output` | No monitor would stay active |
| `not-allowed` | The host's setting is `never` |
| `virtual-hid` | The host's keyboard and mouse are virtual HID devices, which the lock can't tell from real ones |
| `failed` | Windows refused the change |
| `joined` | The client joined beside another client or the local user (section 2b); only the primary client may |

**Host behaviour** (docs/phase-4-design.md, ADR 0010):
- Blanking with virtual displays happens in the same display change that adds them: only the session's displays stay
  active, and Windows doesn't save that layout. In an ordinary session the streamed monitor stays on and the others
  go off (Sunshine's display configuration, "only this display"). The monitors come back with the displays (section 2
  and section 7), and after a crash or reboot from the journal.
- The lock drops physical keyboard and mouse input while a session streams; the client's input is injected and passes.
  Ctrl+Alt+Del always works, and Ctrl+Alt+Shift+F12 ends the lock and reaches the emergency hotkey. The lock ends as
  soon as no session streams.
- A joined client's choices change nothing (`joined`, section 2b).

## 2b. Several clients (`/launch`, `/resume`; Phase 5)

Several clients may stream from the host at once, each with its own virtual displays on the one desktop
(docs/phase-5-design.md, ADR 0011). A client is known by its certificate.

**Roles.** The host decides each arriving client's role, and it doesn't change while the client stays:
- **primary**: the host was idle (no client streaming or waiting to return, nobody using the PC). It behaves as in
  sections 2 and 2a: its stream 0 may become the main display, and it may turn the monitors off and lock the input.
- **joined**: another client is there (`clients`), or someone used the PC in the last
  `tessera_local_user_minutes` (`local-user`). It changes nothing that is there: no main display, monitors off or
  lock (`joined`), none of Sunshine's own display settings, and the host's sound stays on the PC unless the host's
  setting `tessera_join_audio` allows otherwise. It still receives the desktop's sound.

When the primary client leaves, its displays go, the monitors come back and the lock ends; joined clients stay joined.

**Displays.** Every joined client gets its own virtual displays: one per accepted entry of its display list, or one
at its launch mode (`mode=`) when it sends no list or a list of one. Without the display driver, a joined client
without a list gets the ordinary single stream of the main display (`no-display-driver`). The groups are placed in
the order the clients arrived: the primary's as in section 2, each joined group beside everything before it
(`tessera_join_placement`: `right`, the default, `left` or `below`). Every arrival or departure is one display
change, during which every client's picture pauses for about a second. Before a client's displays go, the visible
windows on them move to the main display.

**Names.** Each display is named `<client name>-<n>`, n counting from 1, left to right (by x, then y) in the client's
arrangement. The client name is its pairing name cut to 24 characters, with `~` and control characters replaced by
`-`; if a connected client has the same name, the newcomer's becomes `<name> 2` (then 3, …).

**Encoders.** All streams of all clients share the GPU's concurrent encoder sessions. A joined client gets the
streams that are left (`encoder-limit`). If none are left, the host refuses the launch (HTTP 503 with a message).

**Input.** With `tessera_input_policy` `shared` (the default) every client drives the one desktop. With `confined`, a
joined client's relative mouse movement keeps the cursor on its own displays (absolute positions already do).
Keyboard focus follows the window last clicked.

**Reply:** when the request had a display list, `tmsblank` or `tmslock`, the launch/resume XML adds:

| Element | Value |
|---|---|
| `TesseraRole` | `primary` or `joined` |
| `TesseraJoinReason` | when joined: `clients` or `local-user` |
| `TesseraNames` | the session's display names in stream order, joined by `~` (absent when it streams a host monitor) |

`TESSERA_MULTISTREAM_VERSION` stays 1: older clients ignore these elements, and an older client that joins gets its
own displays like any other.

## 3. RTSP

- **DESCRIBE:** the host adds `a=x-tessera.streams:<k>`.
- **SETUP:** for each extra stream i (1 .. k-1), the client sends `SETUP streamid=video/<i>/0`. The reply is as for
  video, with that stream's own `X-SS-Ping-Payload` (16 random characters).
- **ANNOUNCE:** the client sends `x-nv-video[i].*` and `x-nv-vqos[i].*` for every stream, with the same attributes as
  stream 0.
  - **Per stream:** `clientViewportWd`, `clientViewportHt`, `maxFPS`, `clientRefreshRateX100`,
    `videoEncoderSlicesPerFrame`, `maxNumReferenceFrames`, `dynamicRangeMode`, `bw.maximumBitrateKbps`,
    `fec.minRequiredFecPackets`, plus `x-ml-video[i].configuredBitrateKbps` (the stream's share before the FEC
    allowance, as `x-ml-video.configuredBitrateKbps` is for stream 0).
  - The client also sends `x-tessera.streams:<k>` with the count it will run (≤ the DESCRIBE value).
  - **Format:** the negotiated codec for every stream, 10-bit only for streams whose display is HDR
    (`dynamicRangeMode`).
  - **Taken from stream 0:** codec (`bitStreamFormat`), `packetSize`, `encoderCscMode`, chroma sampling, QoS type.
  - **Bitrate:** the client splits its total bitrate across the streams. It splits in proportion to each display's
    own bitrate if every display has one (the Qt client sets one per display), otherwise by pixel rate
    (width × height × fps). Each stream gets at least 1000 kbit/s. The host caps the sum at its configured maximum,
    scaling every stream alike.

## 4. Video

- **Transport:** every stream is sent from the host's video port. The client opens one UDP socket per stream and pings
  the host's video port from it with that stream's payload; the host sends the stream to the address and port the ping
  came from.
- **Packets:** packetization, RTP and FEC are as for stream 0, and each stream has its own sequence numbers and frame
  indices.
- **Encryption:** every stream of a multistream session is encrypted (`SS_ENC_VIDEO` format), stream 0 included, so
  all streams share stream 0's packet size (which leaves room for the encryption header). The host offers
  `SS_ENC_VIDEO` in DESCRIBE for such sessions whatever its encryption mode, and the client turns it on. The IV is
  the stream's 64-bit packet counter (bytes 0–7, little-endian), then `00 00 <i> 'V'`.

## 5. Control messages (ENet control stream, encrypted like the rest)

| Type | Direction | Payload |
|---|---|---|
| `0x5400` IDR request | client → host | `tessera_ctrl_stream_t` |
| `0x5401` invalidate reference frames | client → host | `tessera_ctrl_invalidate_t` |
| `0x5410` HDR mode | host → client | `tessera_ctrl_stream_t`, then the legacy HDR mode payload (enabled byte + `SS_HDR_METADATA`) |
| `0x5411` stream status | host → client | `tessera_ctrl_stream_status_t` |

The legacy messages (IDR, reference-frame invalidation, HDR mode, loss statistics) keep meaning stream 0. Messages
naming stream 0 or a stream ≥ k are ignored. A stream that stops (encoder or capture failure) is reported with its
reason; the other streams continue. Extra streams have no LTR acknowledgements or loss statistics in v1.

Reasons 10 (`decoder-failed`) and 11 (`no-video`) are client-side only: common-c reports them to its application
when an extra stream's decoder can't start or no complete frame arrives.

## 6. Input

`TESSERA_MOUSE_POSITION_MAGIC` (`0x54000001`) carries an absolute position on one stream's display
(`tessera_mouse_position_t`). The host maps it onto that display's rectangle. The legacy absolute-mouse packet keeps
meaning stream 0. Keyboard, relative mouse, scroll, gamepads, touch and pen stay as they are.

## 7. Ending the stream

When the user ends a multistream session (for example with Ctrl+Alt+Shift+Q), the client's ENet disconnect carries
the data `TESSERA_DISCONNECT_QUIT` (`0x54510001`) instead of 0. A client does the same in a single-stream session when
the host's launch reply had `TesseraRole` (common-c: `LiTesseraSetSignalQuit`), since such a host may have given it
a display of its own (section 2b). The host then removes that client's virtual displays at once (sections 2 and 2b).
A disconnect with any other data, or an ENet or ping timeout, counts as a lost connection. Upstream hosts ignore the
disconnect data.

**Quitting the app** (`/cancel`): while other clients stream (or wait to return), a Phase 5 host ends only the
requesting client's stream and removes its displays; the app keeps running for the others. Otherwise it quits the
app and ends every stream, as upstream does.
