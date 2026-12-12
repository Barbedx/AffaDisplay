# The Carminat (AFFA3) panel protocol: complete reference

Every exchange between a Carminat radio and the AFFA3 panel, with who builds it, the
bytes, the sequence, the timing and how sure we are. Two independent sources:

- **[FW]** the OEM radio's navigation firmware. The Carminat 5000 (Mégane II) has its
  navigation computer inside the radio; its system software ships on every map CD as
  `RENAULT_SH1_6.0.4.img` (Harman Becker, RTOS ACIOS, `AC_MAIN0187b (RENAULT_7401/NAV)`,
  2005-06-24; Hitachi SuperH, big-endian, module at `0x09008000`). It builds the panel
  frames of every navigation screen itself. Addresses below are in that image; the
  analysis is in MegaOpen `docs/affa3-reverse.md` §6–7.
- **[CAP]** 24 SavvyCAN captures of a real Carminat 5000 talking to a real panel
  (`archive/bench-notes:docs/captures/`). Timings below are from them.

And **[GLASS]**: seen on a panel (`archive/bench-notes:docs/BENCH-VERIFIED.md`, MegaOpen
`docs/glass-sweeps.md`). Byte-for-byte vectors the tests assert are in `docs/WIRE.md`.

---

## 1. Who builds what

```
navigation MMI ──VDM commands (0x11xx)──▶ VDMMOD display object (vdd_renault_7401)
                    ring buffers 0x09002150/54            │ builds the panel frame
                                                          ▼
          FUN_09055716(buf, len) "Sende Nachricht" ── ICB ──▶ radio MCU ──▶ panel CAN
```

`buf[0]` picks the destination; the panel frame is `buf[1..]`:

| `buf[0]` | on the panel bus |
| --- | --- |
| `EA` | `0x151` |
| `EB` | a long message, first 0x9E bytes (`0x1F1` for the picture) |
| `EC` | its continuation (`EB` + `EC` = 302 bytes for the picture, as captured) |

Other `buf[0]` values (`30` TMC, `55` CD, `6A`, `6C`, `8D`, `8F`, `9C`, `A1`, `ED`) are for
the radio MCU itself. **The radio MCU builds** the session (§2), the radio's own screens
(`77`, `74`, `76` rows, `52`, `54`, `25`), and answers the panel; those are not in this
image and are described from the captures. The navigation firmware also checks a
display-variant byte from the radio (`*0x0921aefc`): `D7` is the panel with the
navigation screen (the `B3` street and the speller are sent only then), `D8` another one.

## 2. Session (radio MCU) [CAP][GLASS] — the library's `kSync`, `AffaSync.cpp`

| ms | frame | meaning |
| --- | --- | --- |
| 0 | `3AF BA 00…` | radio: sync request / announce |
| 12 | `3CF 69 01 A3…` | panel: alive, "starting" flag |
| 13 | `3AF BA 00…` | radio announces again |
| 28 | `3CF 61 11 00 A3…` | panel: asks for the hello |
| 59, 90, 121 | `3AF B0 14 11 00 1F 00 00 00` ×3 | radio: hello burst, ~31 ms apart |
| 61 | `1C1 70 A3…` → `5C1 74 00…` | panel registers its key channel; radio ACKs |
| 121 | `151 70 00…`, `1F1 70 00…` → `551 74`, `5F1 74` | radio registers its two channels; panel ACKs |
| 218, then every 500 | `3AF B9 00…` | radio alive |
| ~500 | `3CF 69 00 A3…` | panel alive (answers each `B9`) |
| 522 | `151 03 52 09` → `551 74` | power on |
| 528 | `1C1 02 64 0F` → `5C1 74` | panel: unknown status (11 captures, always this) |
| 620, 623 | `151 02 54 01`, `151 02 54 03` | close (01 unknown, 03 popup/fullscreen) |
| 626 | `1C1 05 63 "2115"` → `5C1 74` | panel reports its clock, HHMM ASCII |
| 629 | `151 10 0E 77 …` | first text |
| 637 | `1F1 11 2E 21 0B …` | boot picture (§3.1) |

ISO-TP on `0x151`/`0x1F1`/`0x1C1`, acked on `id | 0x400`: the receiver answers every first
frame and every consecutive frame of a long message with `30 01 00` (block size 1), and
the last one with `74`; a single frame with `74`. Padding: the radio pads `00`, the panel
`A3`. Rare in the captures: `3AF B9 01` (2×) and `3CF 61 11 01` (16×), meaning unknown.
Re-registration after the panel resets: it sends `69 01` / `61 11 xx` again and the
opening repeats. All of this is implemented and capture-tested (`test_carminat_session`).

## 3. Panel frames

### 3.1 Navigation (navigation firmware)

| frame | builder | layout | status | library |
| --- | --- | --- | --- | --- |
| picture | `FUN_090f87a4` | `21 0B` · `[2]` mode (0 picture, 1 + text, 2 + text + number) · `[3]` number (never 0) · `[4..8]` 5-char text, `[9]` NUL · `[11]` layout (`12` guidance, `10` plain, `01` boot) · `[12..13]` 48 48 · 288-byte 48×48 1-bpp bitmap, MSB first | FW, CAP header, GLASS bitmap | `showNavPicture` |
| picture text | `FUN_090f87a4` | `29 0B` mode number text[5] `00 00` (11 B) | FW | `updateNavPicture` |
| **text with the picture** (beside? unproven) | `FUN_090f76d8`, `090f764c`; taken outside guidance (no `0x40` ZFFE flag) when the display-mode argument's bit 6 is set (`FUN_090f7be2`, `SET_DISPLAYMODE`), flag `0x10000` and a built-in picture index (`0x09001d8c`, table `0x090f71ec`) | `21 05 FF 50 90 49` · 26 × `00` · 3 rows, each centred in 17 cells and ended by `0D` (empty row = `0D`) · rest `00` (0x69 B); then `21 0B` with layout `10` | FW | `showTextBesidePicture` |
| street | `FUN_090f72ae`, `090f76d8` | `B3 <40\|layout>` · 15-byte **prefix** field (Becker: `3E 00` = ">" for the current street; another OEM radio: "3", a house number) · street · NUL. The panel draws prefix + street and wraps a long one to a 2nd row at a word (photo: "3REPUBLIQUE" / "PLACE DE LA"); the Becker firmware cuts at 15 (14 after ">") | FW, CAP empty, GLASS one row (">" + 14) | `showNavStreet(street, prefix)` |

Which one when [FW `FUN_090f76d8`]: outside guidance (VDD flags without `0x40`) a text
screen with a picture is the box above (rows from `SET_DISPITEM`, split at `##`); in
guidance it is the street (`B3`, one string ≤ 15, the panel wraps it to a second row) plus
the picture's 5-character text. No guidance frame carries more rows.

Sequence in guidance [CAP navi start]: fullscreen box "The route is being calculated"
(`21 05`), then `B3 52` (street, empty off road), 100 ms later the picture, then
`25 00 03 00` / `25 00 00 00` alternating every ~820 ms (radio MCU; meaning unknown,
`navTick`).

### 3.2 Lists, boxes, highlight

| frame | builder | layout | status | library |
| --- | --- | --- | --- | --- |
| list (2 rows) | `FUN_090fb424`, `090fb834` | `21 01 [2]selected tag [3]glyph [4]thumb 00 [6]80\|count FF [8]arrows` · title 27 B · `[35]` first item · items: tag + 26 chars | FW CAP GLASS | `showMenu`, `showMenuIcon` |
| list (N items) | `FUN_090fa19e` | as above, items `00 01 02…`; at most **10** (its buffer is 0x141 bytes: 0x25 + 10 × 27 fits, 11 does not). 8+ items exceed the ICB link's 0xFE and travel `EB`+`EC`, reassembled into one message; on the panel bus it is one ISO-TP transfer like any list | FW, CAP ≤ 6 | `showMenuN` (≤ 10, one transfer) |
| arrows `[8]` | `FUN_090fb424` | `03` both, `|04` nothing below, `|08` nothing above | FW CAP GLASS | `kScroll*` |
| row highlight | `FUN_090fa640`, `090fb148` | `29 01 <tag> <80 or icon> 00 00 00` | FW CAP GLASS | `highlightItem`, `selectMenuItem` |
| **row rewrite** | `FUN_090fafba` | `29 01 <tag> 80 00 <tag+80> text 00` — the row's new text with the highlight | FW | `setMenuRow` |
| check box glyphs | `FUN_090fafba` | two cells at the row start: `B8 B9` on, `A7 A8` off | FW | `kGlyphBoxOn/Off` |
| fullscreen / box | `FUN_090f76d8` | `21 05 [2]selected (FF none) [3]flags (0, 50) [4]buttons 49` · 26 zero · buttons 6 B each · rows split by `0D` (22 cells) | FW CAP GLASS | `showFullscreenText`, `showMessageBox`, `showConfirmBox` |
| box button | `FUN_090f7568` | `29 05 <index>` | FW CAP | `selectBoxButton` |

### 3.2.1 List glyphs and the thumb [FW][CAP]

- `[3]` of the list is the glyph of the **selected item** (`FUN_090fa094`): the OEM keeps
  one glyph per item (table at `0x0921d63c`, 32 bytes per item) and puts the selected one
  in `[3]`, `0x30` for an item without one. The two-row list (`FUN_090fb424`) always sends
  `0x80` (blank).
- Every highlight resends the new item's glyph: `29 01 <tag> <glyph>` (`FUN_090fa640`,
  table at `0x0921d8f0`), `0x80` when it has none. A highlight with `0x80` blanks the glyph
  the screen was drawn with — what the library did before 2.0.
- No glyph travels per item, in softkeys or in box buttons: those are text only. The panel
  draws one glyph, the selected item's.
- `[4]`, the thumb: `selected × 100 / (count − 1)`, at least 1; 0 under two items. The
  captures' `01` (item 0) and `14` (item 1 of 6) are that formula.
- Glyph values seen on glass: `11` book + magnifier, `19` open book, `26` Bluetooth, `30`
  GPS, `34` aircraft, `3D`/`47` the OEM's Navigation/Settings items; bit 7 blanks.

### 3.3 Text entry (speller) [FW] — `showSpeller`, `moveSpellerCursor`

`21 03`, 166 bytes (`FUN_090f9682`): `[2]` cursor (set index; row 2 from `1D`; `40+n` =
softkey n), `[3]` `40` cursor in the set | `20` completion shown, `[4]` set length,
`[5..68]` set (row 1 at 5, row 2 at 34, 29 cells, space padded), `[69]` softkey count,
`[70]` enable mask, `[71..85]` title, `[86..117]` typed text, `[118..]` 6-byte softkey
labels (up to 8). Cursor alone: `29 03 <cursor>` (`FUN_090f960c`). The firmware resends
the whole screen on each typed character (`FUN_090f9180` case `16`/`1E`).

### 3.4 Radio screens (radio MCU) [CAP][GLASS]

| frame | layout | library |
| --- | --- | --- |
| text | `77 <icons> <bank2> <src> <fmt> 01` + 8 cells (14 declared) | `setText`, `setTextStyled` |
| popup | `74 …` same layout | `showPopupText`, `hidePopup` (`54 03`) |
| info rows | `76 60 … <loc 41/44/48>` 3 × 8 cells | `showInfoMenu`, `showInfoRow`, `showInfoPopup` |
| clock | `56 H H M M` (also FW `FUN_090efac2`) | `setTime` |
| power | `52 09` / `52 00` | `setPower` |

### 3.5 Panel to radio

| frame | meaning | status |
| --- | --- | --- |
| `1C1 70 A3…` | register | CAP |
| `1C1 02 64 0F` | after power on; unknown | CAP |
| `1C1 05 63 HHMM` | the panel's clock, ASCII: at the opening and after each set (`setTime - after comfire`) | CAP |
| `1C1 03 89 <key hi> <key lo>` | key / knob; hold = `| 0xC0` in the low byte; roll `0101`/`0141` | GLASS (`decodeKeyFrame`) |

No key frame is in the OEM captures; the codes are from the bench.

## 4. The display command set (inside the navigation firmware)

The MMI sends VDMMOD commands (table `0x090F50D4`: opcode, name, code); VDMMOD turns them
into §3 frames. Payloads from the client (`FUN_0912af5c`: `op_hi&7F op_lo len_lo len_hi
00 00 00 00` + data):

| opcode | command | payload | panel frame |
| --- | --- | --- | --- |
| 1105–1111 | menu mode / item / select / unselect / disable | u32, u32 + text | `21 01`, `29 01` |
| 1113–1119 | softkey mode / softkey | u32, id + text | speller, box buttons |
| 111b/111d, 1161–116b, 117d, 118f | text entry (TE*) | text, character sets | `21 03`, `29 03` |
| 1121 | SET_TITLE | text | list title |
| 1123/1125 | SET/RESET_DISPLAYMODE | u32 | layout |
| 1127–1135 | list indicator, scroll, select, mode, item | u32, id + text | `21 01`, `29 01` |
| 1139 | SET_TIME | "HH:MM" | `56` |
| 1143–1149 | toggle list | | `21 01` + `B8 B9`/`A7 A8`, `29 01` row rewrite |
| 11c1–11c7 | radio list | | `21 01` |
| 1153/1155 | SET/RESET_FEMODE (guidance) | u32 | layout `12` |
| 1157/1159 | DISPLAY_FE / DISPLAY_PICT | — | `21 0B`, `B3` |
| 115b/115d | SET/CLR_DISPITEM | u32 id + text (`-1`: split at `##`) | guidance texts |
| 1189–118d | progress display | u32 | — |
| 1193 | SET_KEYCOMB | 16 B | key combinations (hidden menus) |
| 11a1 | SET_CAN_TEXT | text | — |
| 1301–130d | graphics mode, show, start/end anim, bitmap | u32 / 8 B | `21 0B` |
| 1311/1313 | SET_LONGDELAY / SHOW_SATNUM | u32 | — |

## 5. Unknown and unexpected

Found in the firmware and in no capture, no glass record and (before 2.0) not in this
library. Probe candidates, cheapest first:

| what | what it likely does | probe? |
| --- | --- | --- |
| `B3 52` with a street | the two rows beside the guidance picture (the owner's photo) | **yes, first** (`showNavStreet`) |
| header mode 1/2 + text | distance (and a number, maybe the bar or the exit) drawn on the picture | yes (`showNavPicture`) |
| `29 0B` | update that text without the bitmap | yes, after the above |
| layout `10` vs `12` | the picture beside a list vs guidance; may move or resize the text area | yes, cheap |
| `29 01 … text` row rewrite | change one row in place (toggle lists) | yes (`setMenuRow`) |
| glyphs `A7 A8` / `B8 B9` | check box off / on, two cells | yes, inside any row |
| `21 03` speller, `29 03` | the OEM text entry screen with softkeys and a cursor | yes (`showSpeller`) |
| `21 05 [3] = 50` | a box over the guidance picture | maybe |
| list icons from `0x0921d8f0` | `29 01 <tag> <icon>`: per-row icon in toggle/radio lists | maybe; the table is in RAM |
| hidden menus | Werkstatt (workshop), Debug-Startmenü, Kalibrierung, EMC test displays, Sensorik, GPS info, version: MMI screens made of the same frames, reached by key combinations (`SET_KEYCOMB`) | no: nothing new on the wire |
| `1C1 02 64 0F`, `3AF B9 01`, `3CF 61 11 01`, `54 01`, `25 00 03 00` | radio-MCU traffic, not in this image | no source to read them from |

Nothing in the firmware drives sound, brightness, contrast or a panel self-test: no
builder sends such a frame, and no string names one for the panel.

### 5.1 Can every pixel be drawn?

**From the firmware: no.** The one graphics frame it has is the 48 × 48 picture. Its
header has no position: `[2..10]` are mode, number and text, `[11]` the layout, `[12..13]`
the width and height, which the firmware copies from the bitmap record (fixing `0×0` to
48 × 48, "Bitmap 0x0 Pixel") while always sending exactly 288 bytes. Animations
(`START_ANIM`/`END_ANIM`) replace that same 48 × 48 picture. No full-screen bitmap, fill,
splash, logo or test pattern is built. The glass resolution is not stated anywhere.

**Maybe, on the panel:** the panel might honour other `[12..13]`. Probes, each needing a
person at the glass (the panel ACKs what it does not draw):

1. `21 0B` with `[12..13] = 30 30` but layout `10` and `12` (does the picture move?).
2. `[12..13] = 40 30` (64 × 48) with a 384-byte bitmap and the declared length raised to
   398; then `60 20` (96 × 32, 384 B): is a wider picture drawn, cut, or refused?
3. The same frame on `0x151` instead of `0x1F1`.

A "no picture" from all three closes the question.

### 5.2 Where the arrows live (not pursued)

Not in the code image (no 288-byte picture table in it). The CD's
`BDB_RENAULT_SH1_B26.2.DB` (1.2 MB) holds 48 × 48 1-bpp pictures in the firmware's record
form (`30 30` + 288 bytes): one at offset `0x3A69E` renders as a drawing, so the format
matches. The records are not all prefixed that way; extracting the full set (arrows,
roundabouts, POI pictograms) was dropped (owner, 2026-12-12): applications draw their own pictures; the
finding that matters is the picture's text field.

## 6. State (2.1.0, 2026-12-12)

Released as AffaDisplay **v2.0.0**. Everything in §3 has a builder in the library; this is
what has **not** been seen on glass yet, in the order worth trying:

| call | frame | evidence so far |
| --- | --- | --- |
| `showTextBesidePicture` | `21 05 FF 50 90 49 …` rows + `21 0B` layout `10` | FW |
| `showNavStreet("REPUBLIQUE PLACE DE LA", "3")` | `B3 52 '3' 00×14` + 22 chars + `00`: the wrap to a 2nd row | another radio's photo; ">" + 14 on one row is GLASS |
| `showNavPicture({text, number})` | `21 0B` mode 1/2 + 5-char text | FW; mode 0 header is CAP + GLASS |
| `updateNavPicture` | `29 0B …` | FW |
| `NavPicture.layout = kNavLayoutPlain` | `[11] = 10` | FW |
| `setMenuRow` + `kGlyphBoxOn/Off` | `29 01 <tag> 80 00 <tag+80> text`, glyphs `B8 B9`/`A7 A8` | FW |
| `selectMenuItem(i, icon)` | the glyph resent per highlight | FW; the glyph table is GLASS |
| `showSpeller`, `moveSpellerCursor` | `21 03`, `29 03` | FW |
| `showMenuN` with 7–10 items | one transfer | FW says 10 is the OEM limit; CAP ≤ 6 |

Not built and not planned: the radio MCU's unknowns (`1C1 02 64 0F`, `3AF B9 01`,
`3CF 61 11 01`, `54 01`, the `25` tick's meaning), and any graphics beyond the 48 × 48
picture (§5.1 lists the three probes that would settle it).
