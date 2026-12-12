# The OEM navigation firmware: who builds which panel frame

The Carminat 5000 (Mégane II) has its navigation computer inside the radio. Its system
software ships on every map CD as `RENAULT_SH1_6.0.4.img` (Harman Becker, RTOS ACIOS,
build `AC_MAIN0187b (RENAULT_7401/NAV)`, 2005-06-24; Hitachi SuperH, big-endian; the code
module loads at `0x09008000`). It builds the panel's frames itself and hands them to the
radio part, which puts them on the panel's CAN unchanged. This file maps that code to the
bytes; the analysis (Ghidra, SH-2 big-endian) and the evidence live in MegaOpen
`docs/affa3-reverse.md` §6. Addresses below are in that image.

Status words: **[FW]** read from the firmware's builder, **[CAP]** in the OEM captures,
**[GLASS]** seen on a panel. A [FW] frame is what the OEM sends; whether this panel draws
it the way the photo shows is a glass question.

## 1. The path

```
navigation MMI ──VDM commands (0x11xx)──▶ VDMMOD (display object, vdd_renault_7401)
      ring buffers 0x09002150/54                     │ builds the AFFA frame
                                                     ▼
                         FUN_09055716(buf, len)  "Sende Nachricht"  ── ICB ──▶ radio part ──▶ CAN
```

`buf[0]` selects the destination; the panel frame is `buf[1..]`:

| `buf[0]` | on the panel's bus |
| --- | --- |
| `EA` | `0x151` |
| `EB` | a long message, first part (`0x1F1` for the nav picture) |
| `EC` | its continuation (`EB` 0x9E + `EC` 0x90 = 302 bytes, the captured picture) |

Other values (`30` TMC, `55` CD, `6A`, `6C`, `8D`, `8F`, `9C`, `A1`, `ED`) go to the radio
part itself. Radio-only screens (`77` text, the radio's menus, `25` tick, `52`, `54`, the
sync channel) are made by the radio MCU and are not in this image.

## 2. Frames and their builders

| frame | builder | layout | status | library |
| --- | --- | --- | --- | --- |
| clock | `FUN_090efac2` | `56 H H M M` | FW CAP GLASS | `setTime` |
| nav picture | `FUN_090f87a4` | `21 0B` · `[2]` mode 0/1/2 · `[3]` number · `[4..8]` text, `[9]` NUL · `[11]` layout `10`/`12` · `[12..13]` 48 48 · 288-byte bitmap | FW CAP (header) | `showNavPicture` |
| nav picture text | `FUN_090f87a4` | `29 0B` mode number text[5] `00 00` | FW | `updateNavPicture` |
| nav street | `FUN_090f72ae`, `FUN_090f76d8` | `B3 <40\|layout>` · 15-byte field (`3E 00` = ">" for the current street) · street ≤ 15 (14 after ">") · NUL | FW, CAP empty | `showNavStreet` |
| fullscreen box | `FUN_090f76d8` | `21 05 [2]selected(FF none) [3]flags(0/50) [4]buttons 49` · 26 zero · buttons 6 B each · rows separated by `0D` | FW CAP GLASS | `showFullscreenText`, `showMessageBox`, `showConfirmBox` |
| list | `FUN_090fb424`, `090fb834` | `21 01 [2]row tag 7E+i [3] 80 00 00 82 FF [8] arrows 03\|04\|08` · title 27 B · `[35]` first item · 3 × (tag + 26 chars) | FW CAP GLASS | `showMenu` |
| long list | `FUN_090fa19e` | `21 … [6] count\|80 FF 03` title · items (index + 26) · ≥ 8 items: split `EB`/`EC` | FW CAP (≤ 6) | `showMenuN` (≤ 10) |
| list row highlight | `FUN_090fa640`, `090fafba`, `090fb148` | `29 01 <tag> <80 or icon> 00 00 00` | FW CAP GLASS | `highlightItem`, `selectMenuItem` |
| box button | `FUN_090f7568` | `29 05 <index>` | FW CAP | `selectBoxButton` |
| text entry (speller) | `FUN_090f9682`, `090f9180`, `090f948c` | `21 03 [2]cursor [3]flags 40/20 [4]length` · 64-char typed text (space padded) · charset · 6-byte softkey labels; len 0xA6 | FW | — (2.x) |
| speller cursor | `FUN_090f960c` | `29 03 <cursor>` | FW | — (2.x) |

Arrow bits in the list's `[8]` (FW `FUN_090fb424`): base `03`, `|04` when nothing is below,
`|08` when nothing is above. The library's `kScrollUp`/`kScrollDown`/`kScrollBoth` are these.

## 3. The display command set (between the two halves of the firmware)

The MMI never writes bytes for the panel; it sends commands to VDMMOD (table at
`0x090F50D4`: opcode, name, 3-letter code). Each command's payload, as the client
(`FUN_0912af5c`, header `op_hi&7F op_lo len_lo len_hi 00 00 00 00`) builds it:

| opcode | command | payload | ends up as |
| --- | --- | --- | --- |
| 1101/1103 | GET_VERSION / GET_CAPABILITIES | — | — |
| 1105–1111 | menu mode, items, select, disable | u32 / u32 + text | `21 01`, `29 01` |
| 1113–1119 | softkeys | u32 / id + text | speller / box buttons |
| 111b/111d, 1161–116b, 117d, 118f | text entry (TE*) | text, charsets, symbols | `21 03`, `29 03` |
| 1121 | SET_TITLE | text | list title |
| 1123/1125 | SET/RESET_DISPLAYMODE | u32 | screen mode |
| 1127–1135 | list indicator, scroll, select, items | u32 / id + text | `21 01`, `29 01` |
| 1137 | DISPLAY_ITEMS | u32 | — |
| 1139 | SET_TIME | "HH:MM" | `56 HHMM` |
| 1143–1149, 11c1–11c7 | toggle and radio lists | | `21 01` with icons |
| 1153/1155 | SET/RESET_FEMODE (guidance) | u32 | guidance layout `12` |
| 1157/1159 | DISPLAY_FE / DISPLAY_PICT | — | `21 0B`, `B3 52` |
| 115b/115d | SET/CLR_DISPITEM | u32 id + text (`-1`: items split at `##`, ≤ 39 chars) | guidance texts |
| 116d/116f | SAVE/RESTORE_STATE | | |
| 117b/117f/1181 | WORKMODE, PWRDOWN, NAVMODE | u32 | |
| 1189–118d | progress display | u32 | |
| 1193 | SET_KEYCOMB | 16 B | |
| 11a1 | SET_CAN_TEXT | text | |
| 11a3 | SEND_COMMAND | raw | |
| 1301–130d | graphics: mode, show, anim, bitmap | u32 / 8 B | `21 0B` |
| 1311/1313 | SET_LONGDELAY / SHOW_SATNUM | u32 | |

The modes VDMMOD keeps (`VDDSOFTMODE`, `VDDMENUMODE`, `VDDZFFEMODE` = guidance,
`VDDSNGLISTMODE`, `VDDTEXTMODE`, `VDDDISPMODE`, `VDDTOGGLISTMODE`, `VDDRADIOLISTMODE`) are
bits of one flags word; the frame builders pick their layout from it.

## 4. Open

- The speller (`21 03`, `29 03`): the layout above is from the builder; field roles past
  the typed text are not pinned. Not in the library yet.
- `B3 52`'s 15-byte field: only `3E 00` is ever written; the other 13 bytes are zero in
  every path.
- Which CAN id a long `EB`/`EC` list goes out on (the picture's is `0x1F1`).
- The arrow and roundabout bitmaps: not in the code image; candidates are the CD's
  `BDB_RENAULT_SH1_B26.2.DB` (1.2 MB).
