# Changelog

## 2.2.1 — 2026-12-15

- **TxGate: a probe with nothing sent is no verdict.** It used to count as "a listener" and
  leave transmit open with the backoff back at 1 s; with the panel unpowered (MegaOpen's
  car, the key out) every application transmit, every 30 s, then ran into the empty bus
  until the next 100 ms sample shut it again, and logged `nobody ACKs` each time. Now such a probe shuts again with the backoff doubled (up to
  30 s), and `TwaiLink` says it at DBG (`probe with nothing sent`), not as a warning.
  `Sample::txFrames` (frames handed to the controller) is the new input;
  `TxGate::quietShut()` says which kind the last shut was. test_txgate.

## 2.2.0 — 2026-12-13

### The box beside guidance, the text header's values

- `showTextBesideGuidance(l1, l2, l3)`: the captured `21 05 FF 01 00 49` box, rows centred
  in 17 (`navi start.csv` L77), the one the OEM sends before the guidance picture.
- Named constants for every `77` header value the OEM radio sends: `kIconsFm` (05),
  `kIconsFmTraffic` (09), `kIconsAm` (15), `kSrcIconManu` (DF), `kFormatFrequency` (31),
  `kFormatPlain71` (71); with `setTextStyled` they give the captured frames byte for byte.

### The image's 169 built-in pictures

`OemPictures.h`: `carminat::oemPicture(set, n, bmp, blend)` decodes any of the 169 48 × 48
pictures in the Carminat navigation image (8 traffic-warning signs, 161 guidance pictures
and overlays) into a `showNavPicture` bitmap, copying or OR/XOR/AND-ing it in as the
firmware's decoder does. The OEM's off-road screen is two of them ORed, and sent with
`showNavPicture` it is the captured transfer byte for byte (`test_oem_bytes`). The gallery
and a JSON catalogue (number, address, size, what it shows, the bytes) are in `docs/`;
`tools/extract_oem_pictures.py` regenerates all of it from the image. README: a table of
every Carminat frame and what proves it.

### The OEM's bytes, and nothing else

MegaOpen's audit (`docs/oem-audit.md`, 2026-12-13, section 2) found builders that put bytes
on the wire the OEM radio never sends. Each is now the OEM's frame, checked byte for byte
against the 24 OEM captures or the Carminat image in the new `test_oem_bytes` suite. A
builder with no OEM frame to compare against (the `74` popup, the long street) is left as
it was: missing from the captures is not a reason to switch it off.

- **`showMenu`**: payload `[35]` is `01` (was `00`), `[62]` is `00` (was `01`), and the
  transfer ends at the declared 90 bytes: 13 frames under either ACK model (the self-ACK
  emulator sent a 14th). `[35]` is the firmware's flag, 0 only with the selection on the
  last row (`FUN_090fb424`).
- **`showMenuN`**: `[35]` is that flag, computed from `selected` (`FUN_090fa19e`); the
  `firstVisible` parameter is gone (breaking). `scrollMask` defaults to `kScrollNone`.
- **`selectMenuItem(index, icon, thumb)`**: `05 29 01 idx glyph thumb` (`FUN_090fa13e`), was
  `07 29 01 idx glyph 00 00 00`.
- **`kScrollNone` is `0x0F`** (was `0x00`): `03 | 04 | 08`, the firmware's "no arrows";
  `00` never leaves it.
- **Boxes** (`showFullscreenText`, `showMessageBox`, `showConfirmBox`,
  `showTextBesidePicture`): always three rows, leading spaces stripped, centred in 22
  (17 beside the picture), cut at 22, each ended by `0D`, the rest `00` (`FUN_090f76d8`,
  `FUN_090f764c`). Before: rows left-aligned, an empty row skipped (fullscreen) or a bare
  `0D` (beside the picture), the fullscreen body space-filled, the message box two rows.
- **`setText`**: 8 cells, space-padded, nothing past the declared `0x0E` (was 14 NUL-padded
  cells, 20 bytes sent). Text past 8 is cut. `kTextCells` is 8.

## 2.1.0 — 2026-12-12

### The street: any prefix, two rows

On glass (v1.20.0-rc1) `B3 52 3E 00…` + "LITOMSKA, ULIC" showed ">LITOMSKA, ULIC" on one row:
the panel draws the 15-byte field's string and then the street. Another OEM radio on the same
panel shows "3" + "REPUBLIQUE PLACE DE LA" over two rows (owner's photo), wrapped by the panel
at a word. So the field is a prefix (there, a house number) and the 15-character cut belongs
to the Becker firmware, not to the panel.

- New `showNavStreet(street, prefix, layout, maxChars)`. The 2.0 form
  `showNavStreet(street, bool current, layout)` stays and behaves as in 2.0 (">" and the
  15/14 cut). A one-argument call, `showNavStreet("…")`, now takes the new form and accepts
  up to `kNavStreetMax` instead of refusing past 15.
- The street may be up to `kNavStreetMax` (63 at the defaults: one inline job and one text
  buffer); `maxChars = kNavStreetChars` (15) keeps the Becker cut. The prefix is up to 14.

### Text beside the picture

`showTextBesidePicture(l1, l2, l3, bitmap, center)`: text rows with the 48 × 48 picture, the
frames the OEM navigation firmware sends for them (`FUN_090f76d8`; three row slots, how
many the glass shows and whether beside or over the picture is unproven). It is the `21 05`
box in its picture variant — `[3] 50`, `[4] 90` (button count − 0x70), rows centred in 17
cells, each ended by `0D` — followed by the picture with layout `10`. In guidance the OEM
does not use it: there it shows only the street (`showNavStreet`, ≤ 15 characters, wrapped
by the panel) and the picture's 5-character text. Two exact-byte host tests. Not yet on
glass.

## 2.0.0 — 2026-12-12

### The navigation screen, from the OEM's own firmware

The Carminat 5000's navigation software (on every map CD, `RENAULT_SH1_6.0.4.img`) builds
the panel's frames itself. Reading its builders settles the nav header and adds the two
frames that were missing. Map of code to bytes: `docs/OEM-FIRMWARE.md`.

**Breaking.**

- `showNavBitmap(bitmap)` and `showNavBitmapWithHeader(header, bitmap)` are gone, and so is
  `carminat::kNavHeader`. Use `showNavPicture(carminat::NavPicture, bitmap)`; a default
  `NavPicture{}` is the OEM's guidance header (`21 0B 00 … 12 30 30`, capture-verbatim). The
  1.x default was the OEM's *boot* header (`00 25 "ABCDEF" 01`), whose number and text were
  never drawn (mode 0); it is not rebuilt.

**New.**

- `NavPicture { text, number, layout }`: header `[2]` mode (0 picture, 1 text, 2 text and
  number), `[3]` number, `[4..8]` a 5-character text (the distance), `[11]` layout (`12`
  guidance, `10` plain, `01` boot). The boot capture's "ABCDEF" never drew because its mode
  was 0. `CarminatDisplay::buildNavHeader()` returns the 14 bytes.
- `updateNavPicture(pic)`: `29 0B mode number text` on 0x151, the text and number without
  resending the bitmap.
- `showNavStreet(street, current, layout)`: `B3 52` + a 15-byte field + the street on 0x151,
  the text beside the guidance picture (up to 15 characters, the panel wraps; `current`
  adds the OEM's ">" and leaves 14). The empty form is capture-verbatim (`navi start`).

- `setMenuRow(tag, text)`: `29 01 <tag> 80 00 <tag+80> text`, one list row rewritten in place
  with its highlight (the OEM toggle list); `carminat::kGlyphBoxOn` / `kGlyphBoxOff` are the
  two-cell check boxes it draws. They are **panel glyphs**: `toAscii` now passes U+F780..U+F7FF
  through as the raw byte `0x80..0xFF`, so a glyph survives every builder (`showMenu`,
  `showMenuN`, boxes), not only `setMenuRow`.
- `showSpeller(carminat::Speller)` (`21 03`, 166 bytes) and `moveSpellerCursor` (`29 03`):
  the OEM text entry screen with its character set, typed text, title and softkeys.
- `selectMenuItem(index, icon)`: the list glyph ([3] of `showMenuN`) is the *selected item's*,
  and the OEM resends it with every highlight (`29 01 <index> <glyph>`). 1.x always sent
  `0x80`, which blanked the glyph on the first move. `menuThumb(selected, count)` is the OEM's
  thumb formula (`selected * 100 / (count - 1)`, at least 1; the captured `01` and `14`).
- `docs/OEM-FIRMWARE.md`: the whole protocol in one reference (session timings from the
  captures, every frame with its builder and status, the display command set, and what is
  still unknown, with probes).

Not yet seen on glass: a header with text, `29 0B`, `B3 52` with a street, the row rewrite
and the speller. Eleven new host tests; `docs/WIRE.md` regenerated.

## 1.4.1 — 2026-10-25

### The info rows are 8 on glass, at any declared width

The rest of the same glass sweep: `showInfoRow` / `showInfoMenu` with 9 to 16 cells (declared
length `0x0C`..`0x13`), one row and all three, showed 8 characters every time. 8 is the
width; `infoRowChars` and `kInfoCells` stay 8, and the comments now say it was measured. A
wider `cells` only sends padding the panel does not draw. Documentation only; nothing on the
wire changes.

## 1.4.0 — 2026-10-25

### The menu's two widths, measured on glass

A glass sweep on a car's panel (digits, W and lowercase rulers) showed that `showMenu()`
draws its header and its rows in two fonts:

| surface | glass shows |
| --- | --- |
| `showMenu` header | 26 (small font) |
| `showMenu` row | **20** (big font, cut by the scroll bar) |
| `showFullscreenText` row | 22 of any glyph (unchanged) |

- `PanelGeometry::menuRowChars` is now **20** on Carminat (it said 26, the frame's field). A
  fitter that laid a value flush right at 26 put it off the glass.
- New `PanelGeometry::menuHeaderChars`: 26 on Carminat, 0 where there is no menu.
- `carminat::kMenuHeaderCols` (26) and `kMenuRowCols` (20). The frame is unchanged: the
  builder still takes 30, row 1 still carries 26; past the glass width text is sent and cut.
- `listItemChars` (`showMenuN`) stays 26; it was not part of this sweep.
- One new host test pins the menu geometry. Example 18's `/caps` reports `menuHeaderChars`.

Nothing on the wire changes.

## 1.3.0 — 2026-10-21

### `showInfoRow`: one info row on its own

`showInfoRow(text, offset = kInfoOffset0, prefix = kInfoPrefix, cells = kInfoCells)` sends one row
of the info screen as one message, with the same cells and padding rules as `showInfoMenu`.
`showInfoMenu` now builds its three rows with it; its bytes are unchanged.

- For redrawing a single row, or a glass sweep that must put exactly one row on the glass.
- A new host test: the three OEM rows sent one at a time match the OEM list's frames byte for
  byte, and 0 or 17 cells are refused. 79 host tests in all.

## 1.2.0 — 2026-10-21

### Info rows: the cell count is a parameter

An API addition, ready for a glass sweep of the info box's width. Nothing on the wire changes
unless you pass the new argument.

- `showInfoMenu(..., uint8_t cells = 8)`: text cells per row, 1 to `carminat::kInfoCellsMax`
  (16). The declared length is 3 + cells, so the default 8 sends today's `10 0B 76 ...` bytes
  exactly. Text is space-padded or cut to `cells`. Out of range: `BadArgument`. Only 8 has been
  seen on glass.
- `PanelGeometry::infoCells`: the cells `showInfoMenu()` sends by default (8 on Carminat, 0
  elsewhere). `infoRowChars` stays the width the glass shows.
- Four new host tests:
  - the default and an explicit 8 match the OEM frames byte for byte;
  - 9 to 16 cells declare 3 + n and send nothing but the filler past it;
  - 0 and 17 are refused;
  - the geometry says 8.
  78 host tests in all.

## 1.1.2 — 2026-10-21

### Fixed: `Priority::Urgent` jobs keep their order

docs/API.md §3.4 says urgent jobs are FIFO among themselves, but a new urgent job was put
ahead of the urgent jobs already queued, so two of them went out in reverse order. A new
urgent job now goes after the job in flight, the queued registrations and the queued urgent
jobs, and still ahead of every `Normal` job.

- `setPower(true)` then `setPower(false)` before either starts still coalesce: one frame, the
  OFF, and the first ticket completes `Aborted`. Now pinned by a test.
- Three new host tests (urgent order, registration still first, the two `setPower` calls).
  74 host tests in all.

### Docs and comments now match the code

- API.md:
  - `TooLong` is only for payload sizes; text longer than its field is cut, not refused.
  - A held render whose hold runs out completes `NoSync` or `LinkDown`.
  - The `poll()` order includes `pumpLink()` and the Ready edge.
  - The `Highlight` slot also covers `selectMenuItem` and `selectBoxButton`.
  - `setPower` is queued `Urgent` and replayed after a session reset.
  - `AffaTask::stop()` ends unstarted renders `Aborted`.
  - `AFFA_UNSAFE_LONG_PAYLOAD` is listed.
  - `pressKey`: `Wire` only transmits, `Both` does both, and `Local` with no `onKey` is
    `NotSupported`.
  - The cluster has `KeyTx` on `0x1C1`.
- README: the cluster's data ids are `0x121` and `0x1B1`; its keys are `0x1C1`.
- NOTES.md: three `queueHello()` call sites, not two; no example sweeps the nav header yet.
- WIRE.md: the confirm box's last PCI 0x2F is not a counter ceiling.
- Source comments: `SendFailed` is not retried, an expired hold is `NoSync`/`LinkDown`,
  `stop()` gives `Aborted`, `ICanLink::trySend()`. Names of examples that are not in this
  repository are gone.

## 1.1.1 — 2026-10-21

Documentation and examples only. The library code is unchanged.

- **README:** the minimal example compiles as written (`#include <Arduino.h>`, and it uses the
  `[[nodiscard]]` result of `setText`). CI now builds it as a user's project on
  `espressif32@6.13.0` and `8.0.0`, and fails on any warning in it.
- **README:** a Wiring section (transceiver, 500 kbit/s, termination, listen-only before a car
  bus), the tested platforms, and a plain note that the library is not in the PlatformIO
  registry yet.
- **`03_hello`:** pins come from `AFFA_CAN_RX` / `AFFA_CAN_TX` (default 5 / 4, as in the other
  examples; the `ex03_hello` env sets the C3's 3 / 4). A failed render restarts the sequence
  instead of stopping it.
- **Example dependencies pinned:** `hoeken/PsychicHttp@1.2.1`, ElegantOTA at
  `e2c2aee15e9f71ed35415cc02f0b10b53b2c195c` (the `psychic-http` branch).
- **Build noise:** `-Wundef` is on for the host build only. On ESP32 the framework headers
  printed about 1200 `-Wundef` warnings that were not ours. Warnings in `src/` and `examples/`
  still fail CI.
- Every file in `src/` and `examples/` has an `SPDX-License-Identifier: MIT` line.
- Stale comments in `platformio.ini`, `examples/README.md` and `03_hello` no longer point at
  examples and tools that are not in this repository.

## 1.1.0 — 2026-10-21

### `showFullscreenText` uses the OEM geometry

The fullscreen now matches the bytes MegaOpen sends to the car's panel (its `sendFullscreen`,
camera-measured):
- declared length 0x69, header `21 05 FF 00 00 49` (byte 5 = declared - 0x20);
- rows start at content byte 32 with no leading spaces, each ended by 0x0D;
- the 73-byte body is space-filled.

Before this, the header was 0x60 / 0x40 with two leading spaces: row 1 was indented and row 3
ran out of room. The API is unchanged.

- `panelGeometry().fullRowChars` is 22 on Carminat (was 26), the measured width in wide
  characters.
- Three new host tests pin the bytes against MegaOpen's builder (two rows, three rows, a full
  body), and one pins the geometry. 71 host tests in all.
- UpdateList and the cluster have no fullscreen; nothing changes there.

### Not changed

- Info rows (`showInfoMenu`) stay 8 cells (`kInfoCells`, declared 0x0B). The glass box looks
  wider, but no wider width has been measured; that needs a bench sweep of the declared length
  and offsets first.

## 1.0.0 — 2026-10-21

First public release.

### What is in it

- **Panels:** Carminat / AFFA3 (`CarminatDisplay`) and UpdateList / AFFA2 (`UpdateListDisplay`).
  An instrument-cluster family (`ClusterDisplay`) is also included, built only with
  `AFFA_PANEL_CLUSTER=1`; it has never run on hardware.
- **Session:** the opening handshake, function registration, heartbeat and peer watchdog. All
  timers are wall-clock deadlines inside `poll()`, and none of them blocks.
  - A panel that never opens its `1C1` channel still registers, after `AFFA_AWAIT_PEER_MS`
    (400 ms).
  - A repeated `61 11` before registration draws a fresh hello burst.
- **Transmit:** ISO-TP segmentation with flow control, and retries with backoff. Renders are
  held while there is no session and re-registered after a resync. Repeated renders of one slot
  coalesce, `Priority::Urgent` goes first, and `abortPending()` / `abortAll()` cancel queued
  work. Every render returns `Submitted{ticket, result}`.
- **Threading:** with `AFFA_ENABLE_TASK=1` (the ESP32 default), `affa::rtos::AffaTask` owns
  `poll()`, and renders, `pressKey()`, the aborts and `begin()` are safe from any task through a
  bounded dispatch ring. Long payloads (the 48 × 48 image, lists of up to 10 items) are copied
  into a pool of `AFFA_BULK_SLOTS` × `AFFA_MAX_EXTERNAL_PAYLOAD` (2 × 320 B).
- **Link:** `affa::TwaiLink` on the ESP-IDF TWAI driver, with no third-party CAN library.
  - Configured through `TwaiConfig`: pins, bitrate, listen-only, queue depths (RX 64).
  - A full TX queue is reported as `Busy`, a controller that cannot send as `Rejected`.
  - Recovers from bus-off.
  - `TxGate` stops transmitting to a bus nobody ACKs within 2 s and reopens on the first frame
    heard.
  - `waitRx()` lets the owner task sleep until a frame arrives, paced by `WakePacer`.
  - `poll()` reads at most `AFFA_RX_BUDGET` (64) frames, so a retransmit storm cannot starve
    the sync pump.
- **Link only:** `<AffaTwai.h>` gives `TwaiLink` and `affa::setLogSink()` with no panel compiled
  in (`examples/04_sniffer`).
- **Your own driver:** implement `affa::ICanLink` (`trySend`, `recv`, and optionally `isLive`,
  `service`, `waitRx`).
- **Tests:** 68 host tests (`pio test -e native`), no hardware needed. `docs/WIRE.md` is generated
  from their golden vectors.
- **CI:** GitHub Actions runs the host tests, builds every example and fails on a warning from
  `src/` or `examples/`. A `vX.Y.Z` tag that matches `library.json` and `library.properties`
  publishes a release with this file's section as its notes.

### Known gaps

- This release has been built and host-tested, but this tree has not yet driven a panel.
  `TwaiLink` comes from MegaOpen, where it ran in the car.
- UpdateList still uses its older opening (lazy registration, no auth gate). Setting its clock
  does not work.
- The cluster family cannot complete its opening: the one capture it comes from has no `61 11`.
- Carminat's info popup and confirm box have been built but not yet seen on glass.
- `abortAll()` leaves the panel holding a partial transfer. Whether the panel recovers from that
  has not been verified.
- `AffaTask` has no after-poll hook. An owner that must run code after every `poll()` keeps its
  own loop with `waitRx()` and `WakePacer`.
- The ordering, coalescing and preemption rules in `docs/API.md` §3 are implemented, but they do
  not have tests of their own.
- The library and its examples are built against `espressif32@6.13.0` (Arduino-ESP32 2.0.17).
  Newer platforms (7.x, 8.x with Arduino 3) are untested.
