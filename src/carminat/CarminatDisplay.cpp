// SPDX-License-Identifier: MIT
#include "CarminatDisplay.h"

// The ENTIRE body is inside the panel gate, so a build that did not select Carminat
// compiles this translation unit to an empty object file — that, plus -ffunction-sections
// and --gc-sections, is what makes the flash cost of an unselected panel actually zero.
#if AFFA_PANEL_CARMINAT

#include "../util/AffaText.h"
#include "../util/AffaLog.h"
#include <cstring>

namespace affa {
namespace {

constexpr const char* kTag = "CARM";

// Transliterate into a stack buffer. NO Arduino String anywhere on the send path: the
// panel charset cannot render UTF-8, losing this looks like garbage on the glass rather
// than a compile error, and it is applied at the single choke point of every builder.
// `in == nullptr` yields an empty string.
struct Ascii {
  char buf[AFFA_TEXT_MAX];
  size_t len;
  explicit Ascii(const char* in) { len = toAscii(in, buf, sizeof(buf)); }
  const char* c() const { return buf; }
};

// The body of every `21 05` box, as the firmware writes it [FW FUN_090f76d8, FUN_090f764c]:
// exactly three rows, each with its leading spaces stripped, (cols - len) / 2 spaces in front
// (none when it is longer), cut at 22 cells and ended by 0D. An empty row is cols / 2 spaces
// and 0D. cols is 22 for a box, 17 beside the picture. All five OEM `21 05` captures are
// this shape. Writes at p[q], returns the offset after the last 0D; the caller leaves the
// rest 00.
[[maybe_unused]] size_t putBoxRows(uint8_t* p, size_t q, const char* const (&rows)[3],
                                   size_t cols) {
  constexpr size_t kRowMax = 22;   // the firmware's strncpy of each row
  for (const char* r : rows) {
    const Ascii s(r);
    size_t lead = 0;
    while (lead < s.len && s.buf[lead] == ' ') ++lead;
    const size_t n = s.len - lead;
    const size_t pad = n < cols ? (cols - n) / 2 : 0;
    size_t w = 0;
    for (size_t i = 0; i < pad; ++i) p[q + w++] = ' ';
    for (size_t i = 0; i < n && w < kRowMax; ++i) p[q + w++] = static_cast<uint8_t>(s.buf[lead + i]);
    q += w;
    p[q++] = carminat::kLineSeparator;
  }
  return q;
}

}  // namespace

// File-local, and only in this .cpp: the builders below are dense with wire constants and
// spelling `carminat::` on every one of them buries the bytes that matter.
using namespace carminat;

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

CarminatDisplay::CarminatDisplay(ICanLink& link, IClock& clock,
                                 carminat::CarminatHelloProfile hello)
    : AffaDisplayBase(link, clock, carminat::syncProfile(hello), carminat::kFuncIds,
                       carminat::kFuncCount) {}

bool CarminatDisplay::supports(Feature f) const {
  switch (f) {
    case Feature::Text:        return true;
    case Feature::Time:        return true;
    case Feature::Power:       return true;
    // UNCONDITIONALLY TRUE. showMenu / showMenuN / highlightItem / selectMenuItem are
    // protocol, not widget, and no gate removes them.
    // A consumer that did not would have hit a hard error here.
    case Feature::Menu:        return true;
    case Feature::Popup:       return AFFA_ENABLE_POPUP != 0;
    case Feature::Fullscreen:  return AFFA_ENABLE_FULLSCREEN != 0;
    case Feature::ConfirmBox:  return AFFA_ENABLE_CONFIRMBOX != 0;
    case Feature::InfoPopup:   return AFFA_ENABLE_INFOPOPUP != 0;
    case Feature::NavBitmap:   return AFFA_ENABLE_NAV != 0;
    case Feature::KeyTx:       return true;                        // 0x1C1
  }
  return false;
}

Submitted CarminatDisplay::submit(uint16_t funcId, const uint8_t* data, uint8_t len,
                               RenderSlot slot, bool coalesce, Priority priority,
                               bool reassertAfterSession) {
  TxOptions opt;
  opt.slot     = slot;
  opt.coalesce = coalesce;
  opt.priority = priority;
  opt.reassertAfterSession = reassertAfterSession;
  // Straight through: Submitted carries both the ticket and the reason, so the wrapper has
  // nothing to do but name the options.
  return enqueue(funcId, data, len, opt);
}

// ---------------------------------------------------------------------------
// Receive
// ---------------------------------------------------------------------------

// Called for frames the base did not consume — never for a sync frame, never for an ACK,
// and never for our own echo (fromSelf is dropped before this, before the ACK matcher and
// before the auto-ACK). The generic 0x74 auto-ACK for this frame has ALREADY gone out;
// that is the legacy order, and the panel expects `RX 1C1 .. -> TX 5C1 74 ..`.
bool CarminatDisplay::onFrame(const Frame& f) {
  if (f.id != carminat::kIdKeyPressed) return false;

  Key     k;
  KeyEdge e;
  // decodeKeyFrame carries the `03 89` guard, and it is load-bearing: 0x1C1 also carries
  // `70 A3..`, `02 64 0F A3..` and `05 63 "0037"` from the panel, out of which a decoder
  // without the guard invents keys 0x640F and 0x3030.
  if (!decodeKeyFrame(f, k, e)) return false;

  AFFA_LOGD(kTag, "key 0x%04X %s", static_cast<unsigned>(k),
            e == KeyEdge::Hold ? "hold" : "click");
  routeKey(k, e);
  return true;
}


// setText — 0x151. `77 <4 header bytes> 01` + EIGHT cells, SPACE-padded, declared 0x0E and
// nothing sent past it: all twelve OEM `77` frames in the 24 captures are this shape (e.g.
// `AUX EXPERT MENU.csv` L64-68, `77 15 55 FF 60 01 "M  531  "`). Until 2.1.0 this sent 14
// NUL-padded cells past the declared 14 (docs/oem-audit.md, section 2 row 10). Longer text
// is cut at 8.
Submitted CarminatDisplay::setText(const char* text, uint8_t digit) {
  (void)digit;                      // no digit addressing here; it is UpdateList's signature
  return setTextStyled(text, kIconsNone, kSrcIconNone, kFormatPlain);
}

// setText with the four documented header bytes exposed. See the declaration for what each
// one selects; the plain override above is this with the values it always used.
Submitted CarminatDisplay::setTextStyled(const char* text, uint8_t icon, uint8_t srcIcon,
                                      uint8_t fmt, uint8_t iconBank2) {
  const Ascii t(text);

  uint8_t d[8 + kTextCells];
  uint8_t n  = 0;
  d[n++] = kPciFirstFrame;
  d[n++] = 6 + kTextCells;          // declared content length = 14 (0x0E)
  d[n++] = kCmdText;                // 0x77 windowed. 0x74 is the full-window overlay, and
                                    // sending 0x77 while no window is applied has been
                                    // observed to leave the main screen frozen.
  d[n++] = icon;                    // RDS icon bank: kIconsNone / kIconsAfRds / 0x09
  d[n++] = iconBank2;               // second icon bank; 0x55 captured, meaning unknown
  d[n++] = srcIcon;                 // source label: none / MANU / PRESET
  d[n++] = fmt;                     // radio style (point between digits) or plain ASCII
  d[n++] = kControlByte;            // always 0x01

  for (uint8_t i = 0; i < kTextCells; ++i)   // SPACE-padded, cut at 8, as the OEM
    d[n++] = (i < t.len) ? static_cast<uint8_t>(t.buf[i]) : ' ';

  return submit(kIdSetText, d, n, RenderSlot::Text);
}

// ---------------------------------------------------------------------------
// setTime — 0x151, §8.2.  05 56 <h> <h> <m> <m> 00 00
// ---------------------------------------------------------------------------
Submitted CarminatDisplay::setTime(const char* hhmm) {
  char t[16];
  const size_t n = toAscii(hhmm, t, sizeof(t));
  // The legacy builder indexed clock[0..3] unconditionally and would read past a short
  // string. Four ASCII digits, "HHMM", or nothing.
  if (n < kClockDigits) return Submitted::refused(Result::BadArgument);

  const uint8_t d[8] = {0x05,                             // single frame, SF_DL = 5
                        kCmdClock,                        // 'V'
                        static_cast<uint8_t>(t[0]), static_cast<uint8_t>(t[1]),
                        static_cast<uint8_t>(t[2]), static_cast<uint8_t>(t[3]),
                        0x00, 0x00};
  return submit(kIdSetText, d, sizeof(d), RenderSlot::Clock);
}

// setPower — 0x151, docs/WIRE.md.  03 52 <09|00> 00 00 00 00 00
//
// DO NOT UNIFY THIS WITH UpdateList: Carminat's captured control byte is 0x03, whereas
// UpdateList uses 0x04 for its distinct control payload.
Submitted CarminatDisplay::setPower(bool on) {
  // The monitor-proven AFFA3 form is a complete zero-padded 8-byte frame. The historical
  // source used FF FF in bytes 3/4; keep that variant documented, but do not inject it
  // into this captured profile.
  const uint8_t d[8] = {0x03, kCmdCtrl, on ? kDisplayCtrlOn : kDisplayCtrlOff,
                        0x00, 0x00, 0x00, 0x00, 0x00};
  return submit(kIdDisplayCtrl, d, sizeof(d), RenderSlot::Control,
                /*coalesce=*/true, Priority::Urgent, /*reassertAfterSession=*/true);
}

// highlightItem — 0x151, docs/WIRE.md.  07 29 01 <7E|7F> 80 00 00 00
//
// Its OWN RenderSlot, not Menu's: a highlight must not replace a pending full redraw, and
// a full redraw must not replace a pending highlight.
Submitted CarminatDisplay::highlightItem(uint8_t row) {
  if (row > 1) return Submitted::refused(Result::BadArgument);   // the panel renders exactly two rows
  const uint8_t d[8] = {0x07, kCmdHilite, 0x01,
                        row == 0 ? kRowTagTop : kRowTagBottom,
                        0x80, 0x00, 0x00, 0x00};
  return submit(kIdSetText, d, sizeof(d), RenderSlot::Highlight);
}

// `29 01 <tag> 80 00 <tag+0x80> text 00` (FUN_090fafba). Through Ascii() like every row; the
// check box glyphs are panel glyphs and come out raw. Not coalesced: two rows rewritten back
// to back are two frames.
Submitted CarminatDisplay::setMenuRow(uint8_t tag, const char* text) {
  const Ascii t(text);
  const size_t tl = t.len;
  if (tl > kRowTextChars) return Submitted::refused(Result::BadArgument);
  const uint8_t len = static_cast<uint8_t>(6 + tl + 1);
  uint8_t d[2 + 6 + kRowTextChars + 1] = {0};
  d[0] = kPciFirstFrame;
  d[1] = len;
  d[2] = kCmdHilite;
  d[3] = 0x01;
  d[4] = tag;
  d[5] = 0x80;
  d[6] = 0x00;
  d[7] = static_cast<uint8_t>(tag + 0x80);
  if (tl) std::memcpy(d + 8, t.buf, tl);
  return submit(kIdSetText, d, static_cast<uint8_t>(2 + len), RenderSlot::None,
                /*coalesce=*/false);
}

// `21 03`, 166 bytes, built in a pool slot (FUN_090f9682 lays it out; carminat::Speller).
Submitted CarminatDisplay::showSpeller(const Speller& s) {
  const size_t r1 = s.row1 ? std::strlen(s.row1) : 0, r2 = s.row2 ? std::strlen(s.row2) : 0;
  const size_t ti = s.title ? std::strlen(s.title) : 0, tx = s.text ? std::strlen(s.text) : 0;
  if (r1 > kSpellerRowChars || r2 > kSpellerRowChars || ti > kSpellerTitleChars ||
      tx > kSpellerTextChars || s.keyCount > kSpellerMaxKeys || (s.keyCount && !s.keys))
    return Submitted::refused(Result::BadArgument);
  for (uint8_t i = 0; i < s.keyCount; ++i)
    if (!s.keys[i] || std::strlen(s.keys[i]) > kSpellerKeyChars)
      return Submitted::refused(Result::BadArgument);

  constexpr uint16_t need = 2 + kSpellerBytes;
  uint8_t* const scratch = acquireBulk();
  if (!scratch) return Submitted::refused(Result::QueueFull);
  std::memset(scratch, 0x00, need);
  scratch[0] = static_cast<uint8_t>(kPciFirstFrame | (kSpellerBytes >> 8));
  scratch[1] = static_cast<uint8_t>(kSpellerBytes & 0xFF);
  uint8_t* const p = scratch + 2;
  p[0] = kCmdScreen;
  p[1] = kScreenSpeller;
  p[2] = s.cursor;
  p[3] = static_cast<uint8_t>((s.cursor < kSpellerCursorSoftkey ? kSpellerFlagInSet : 0) |
                              (s.completion ? kSpellerFlagCompletion : 0));
  p[4] = static_cast<uint8_t>(r2 ? kSpellerRow2 + r2 : r1);
  std::memset(p + 5, ' ', 64);
  if (r1) std::memcpy(p + 5, s.row1, r1);
  if (r2) std::memcpy(p + 5 + kSpellerRow2, s.row2, r2);
  p[69] = s.keyCount;
  p[70] = s.keyEnabled;
  if (ti) std::memcpy(p + 71, s.title, ti);
  if (tx) std::memcpy(p + 86, s.text, tx);
  for (uint8_t i = 0; i < s.keyCount; ++i)
    std::memcpy(p + 118 + 6u * i, s.keys[i], std::strlen(s.keys[i]));
  return submitBulk(kIdSetText, scratch, need, TxOptions{});
}

Submitted CarminatDisplay::moveSpellerCursor(uint8_t cursor) {
  const uint8_t d[8] = {0x03, kCmdHilite, kScreenSpeller, cursor, 0x00, 0x00, 0x00, 0x00};
  return submit(kIdSetText, d, sizeof(d), RenderSlot::Highlight);
}

// showMenu — 0x151, docs/WIRE.md. The 96-byte two-row window, always exactly 96.
//
// DECLARED 0x5A = 90 AND BUILT 90 (since 2.2.0; it built 94 and the emulator sent a 14th
// frame no OEM transfer has). 6 + 12*7 = 90: 13 frames, last PCI 0x2C, under either ACK
// model. row1 has 26 characters, row0 25 (its cell's last byte is the NUL). Of those 26
// the glass shows 20 of a row (the big font) and 26 of the header (kMenuRowCols,
// kMenuHeaderCols): the frame keeps its size, panelGeometry() says what is seen.
//
// [3] AND [4] ARE PARAMETERS NOW — the gutter glyph and the scrollbar thumb, two unrelated
// fields. They were two literals here, `0x80, 0x00`, which is "glyph 0, suppressed" and "no
// scrollbar": blank twice over, and the reason this panel was thought to have neither. The
// override keeps sending exactly those bytes so no existing caller moves; showMenuIcon() is
// the spelling that can ask for a glyph.
Submitted CarminatDisplay::showMenu(const char* header, const char* row0, const char* row1,
                                 uint8_t scrollIndicator) {
  return showMenuIcon(header, row0, row1, scrollIndicator, kMenuIconOemBlank, kMenuThumbNone);
}

Submitted CarminatDisplay::showMenuIcon(const char* header, const char* row0, const char* row1,
                                     uint8_t scrollIndicator,
                                     uint8_t icon, uint8_t thumb) {
  const Ascii h(header);
  const Ascii r0(row0);
  const Ascii r1(row1);

  // 2 + 90: the declared length and not a byte past it, as the OEM's 13 frames
  // (`MENU SAVED DEST MEMORIES 3 ITEMS SWITCH DOWN UP.csv` L2-26). Until 2.1.0 this built
  // 96 and the self-ACK emulator sent a 14th frame.
  uint8_t p[2 + 90];
  std::memset(p, 0x00, sizeof(p));
  uint8_t idx = 0;

  p[idx++] = kPciFirstFrame;    // 0x10
  p[idx++] = 0x5A;              // declared content length = 90 (see above)
  p[idx++] = kCmdScreen;        // 0x21
  p[idx++] = kScreenWindowed;   // 0x01 windowed (0x05 = fullscreen)
  p[idx++] = kRowTagTop;        // 0x7E
  p[idx++] = icon;              // payload [3] — gutter glyph index
  p[idx++] = thumb;             // payload [4] — scrollbar thumb position
  p[idx++] = 0x00;

  p[idx++] = 0x82;
  p[idx++] = 0xFF;
  // 0x00 none, 0x07 up, 0x0B down, 0x03 both. A TWO-ITEM WINDOW DRAWS NO ARROWS whatever
  // this says — there is nothing to scroll to, and every OEM capture with an arrow is a
  // 4- or 6-item list. showMenuN() is where this byte is visible.
  p[idx++] = scrollIndicator;

  for (uint8_t i = 0; i < kMenuHeaderMax && h.buf[i]; ++i)
    p[idx++] = static_cast<uint8_t>(h.buf[i]);
  while (idx < 37) p[idx++] = 0x00;

  // Payload [35] is a FLAG, not a row index: 0 only when the selection ([2]) is on the last
  // row, else 1 [FW FUN_090fb424; CAP L2 `01 7E`, L30 `00 7E` with [2] = 7F]. [2] here is
  // always 7E, so it is 01 (docs/oem-audit.md, section 2 row 1).
  p[idx++] = 0x01;
  p[idx++] = kRowTagTop;        // row-0 tag — the same byte highlightItem(0) sends
  // Row 0's cell is payload 37..62; [62] stays 00 (the cell's last byte, a NUL), where
  // 2.1.0 put a "row-1 index" 01 that no OEM frame has.
  for (const char* s = r0.c(); *s && idx < 64; ++s) p[idx++] = static_cast<uint8_t>(*s);
  while (idx < 65) p[idx++] = 0x00;

  p[idx++] = kRowTagBottom;     // row-1 tag, payload [63]
  for (const char* s = r1.c(); *s && idx < sizeof(p); ++s) p[idx++] = static_cast<uint8_t>(*s);
  while (idx < sizeof(p)) p[idx++] = 0x00;

  AFFA_LOGT(kTag, "showMenu %u bytes, scroll 0x%02X", static_cast<unsigned>(idx),
            static_cast<unsigned>(scrollIndicator));
  return submit(kIdSetText, p, idx, RenderSlot::Menu);
}

// ---------------------------------------------------------------------------
// showPopupText / hidePopup — 0x151, §8.7 / §8.8
// ---------------------------------------------------------------------------
#if AFFA_ENABLE_POPUP

// The transient overlay ("VOL 28"): setText's wire family with mode 0x74, and here the
// declared length IS correct.
//
// THE POPUP IS THE ONE TRUE OVERLAY ON THIS PANEL, and its lifetime belongs to the
// APPLICATION. Measured 2026-07-28 on a real Carminat: with a popup up, the screen
// underneath was redrawn (BASE-A -> BASE-B, visible at the line ends the overlay does not
// cover) and the popup stayed on top. No auto-revert was observed — hidePopup() is what
// clears it, so an application that shows one owns a deadline to close it.
//
// Hence RenderSlot::Popup never coalescing against RenderSlot::Text: they are two
// independent layers, not two versions of one screen.
Submitted CarminatDisplay::showPopupText(const char* text, uint8_t icon, uint8_t srcIcon,
                                      uint8_t fmt) {
  const Ascii t(text);

  // 8 cells minimum keeps the captured "VOL 28" byte-identical (declared 0x0E).
  uint8_t cells = static_cast<uint8_t>(t.len);
  if (cells < kPopupCellsMin) cells = kPopupCellsMin;
  if (cells > kPopupCellsMax) cells = kPopupCellsMax;

  uint8_t d[8 + kPopupCellsMax];
  uint8_t n = 0;
  d[n++] = kPciFirstFrame;
  d[n++] = static_cast<uint8_t>(6 + cells);   // declared content length: header + cells
  d[n++] = kCmdPopup;                         // 0x74 full-window overlay
  d[n++] = icon;                              // left icon set (capture: 0x09)
  d[n++] = kIconBank2;                        // 0x55 fixed
  d[n++] = srcIcon;                           // source/right icon (capture: 0xFF none)
  d[n++] = fmt;                               // text format (capture: 0x60 plain)
  d[n++] = kControlByte;
  // SPACE-padded here, unlike setText, which is NUL-padded. Both are as captured.
  for (uint8_t i = 0; i < cells; ++i)
    d[n++] = (i < t.len) ? static_cast<uint8_t>(t.buf[i]) : ' ';

  return submit(kIdSetText, d, n, RenderSlot::Popup);
}

// 02 54 03 — the close-window command, independently observed FROM the OEM head unit.
Submitted CarminatDisplay::hidePopup() {
  const uint8_t d[3] = {0x02, kCmdClose, 0x03};
  return submit(kIdSetText, d, sizeof(d), RenderSlot::Popup);
}

#else

Submitted CarminatDisplay::showPopupText(const char* text, uint8_t icon, uint8_t srcIcon,
                                      uint8_t fmt) {
  (void)text; (void)icon; (void)srcIcon; (void)fmt;
  return Submitted::refused(Result::NotSupported);
}
Submitted CarminatDisplay::hidePopup() { return Submitted::refused(Result::NotSupported); }

#endif  // AFFA_ENABLE_POPUP

// ---------------------------------------------------------------------------
// showFullscreenText / hideFullscreenText — 0x151, §8.6 / §8.8
// ---------------------------------------------------------------------------
// The same 0x21 screen command as showMenu with mode 0x05: three equal lines on the whole
// glass, no row tags.
//
// IT IS NOT AN OVERLAY AND IT NEEDS NO TEARDOWN. Measured on a real Carminat, 2026-07-28:
// a plain setText() over a live fullscreen REPLACED it, with no hideFullscreenText() sent.
// Every full-screen-class render — showMenu, showFullscreenText, setText — simply replaces
// the last one, so a fullscreen can be animated at the rate the wire sustains (~190 ms per
// screen, 14 frames, every one acknowledged) with no close in between.
//
// The POPUP is the true overlay: it survives a redraw of the screen underneath, the redraw
// still lands, and only hidePopup() clears it. docs/WIRE.md had these two the wrong
// way round until that bench session; if you are holding a comment that says a fullscreen
// owns the glass until closed, it is the old one.
//
// THE FULLSCREEN GUARD CLOSES HERE and reopens after the nav block. It used to stay open
// across both, so -D AFFA_ENABLE_FULLSCREEN=0 silently removed the DEFINITIONS of
// selectMenuItem, showMenuN, showNavBitmap, showNavBitmapWithHeader and navTick while the
// header went on declaring them: five undefined references, and a gate that removed four
// features nobody asked it to touch. Found by the footprint harness, 2026-08-08.
//
// So the guard now wraps ONLY showFullscreenText, further down — this comment is the
// section header for it and is deliberately outside every gate.

// ---------------------------------------------------------------------------
// showMenuN / selectMenuItem — the N-item list screen
// ---------------------------------------------------------------------------
#if AFFA_ENABLE_BIGMENU
// Move the selection inside an N-item list WITHOUT resending the list.
//
// highlightItem() refuses anything past row 1 and sends the two-row tags 0x7E/0x7F. In an
// N-item screen the tag is the ITEM INDEX — the tag bytes read 00 01 02 03 04 05 — so the
// same 0x29 command carries 0..N-1 in a single frame.
//
// `05 29 01 <index> <glyph> <thumb>` [FW FUN_090fa13e + FUN_090fa094: the list header's
// [1..5] with 0x29 for 0x21, five bytes sent]. Until 2.1.0 it was `07 29 01 idx glyph 00 00
// 00`, the two-row highlight's length with no thumb (docs/oem-audit.md, section 2 row 7).
Submitted CarminatDisplay::selectMenuItem(uint8_t index, uint8_t icon, uint8_t thumb) {
  if (index >= kMenuMaxItems) return Submitted::refused(Result::BadArgument);
  const uint8_t d[8] = {0x05, kCmdHilite, 0x01, index, icon, thumb, 0x00, 0x00};
  return submit(kIdSetText, d, sizeof(d), RenderSlot::Highlight);
}

// THE PANEL TRACKS SIX ITEMS AND DRAWS TWO OF THEM.
//
// CORRECTION, bench 2026-08-05: an earlier version of this comment said "the panel takes at
// least six rows". It does not. The glass is a TWO-ROW VIEWPORT and that is a property of
// the panel, not of the payload — a six-item screen still shows two rows plus the header.
//
// What the six items actually buy is that the panel now TRACKS the whole list and scrolls
// the viewport ITSELF: send the list once, then move the selection with selectMenuItem(),
// and selecting item 5 brings item 5 into view without another render. That replaces the
// sliding window an application used to have to maintain by hand, which is worth having —
// but it is not more rows on screen.
//
// showMenu() above hard-codes `0x82` and a 90-byte
// payload and can therefore only ever draw two — which is a limit of this library, not of
// the panel. From the 24-file OEM corpus (archive/bench-notes:docs/captures/some more logs from origin/):
//
//   [6] = 0x80 | itemCount, three-for-three:  0x82 / 2 items / 90 B
//                                             0x84 / 4 items / 144 B
//                                             0x86 / 6 items / 198 B
//   total length = 36 + 27 * itemCount, exactly, in all three
//
// and in the six-item Navigation menu the tag bytes land at 36, 63, 90, 117, 144, 171
// reading `00 01 02 03 04 05` — a measured stride of 27 with a 26-byte text cell, not an
// inferred one.
//
// Payload [62] is the LAST BYTE OF ITEM 0's TEXT CELL and item 1's tag is at 63, here and
// (since 2.2.0) in showMenu() too.
//
// kMenuMaxItems is 10, not 6, ON PURPOSE: six is the most ever CAPTURED, not a known
// ceiling, and finding the real one needs a builder that can exceed it. Anything above six
// is unverified.
Submitted CarminatDisplay::showMenuN(const char* title, const char* const* items,
                                     uint8_t count, uint8_t selected,
                                     uint8_t scrollMask, uint8_t icon, uint8_t thumb) {
  if (!items || count == 0)              return Submitted::refused(Result::BadArgument);
  if (count > kMenuMaxItems)             return Submitted::refused(Result::BadArgument);
  const uint16_t need = menuScreenBytes(count);
  if (need > AFFA_MAX_EXTERNAL_PAYLOAD)  return Submitted::refused(Result::TooLong);

  // BUILT IN PLACE, in a pool slot: no scratch buffer for the caller, no second copy.
  uint8_t* const scratch = acquireBulk();
  if (!scratch)                          return Submitted::refused(Result::QueueFull);
  std::memset(scratch, 0x00, need);
  const uint16_t payload = static_cast<uint16_t>(need - 2);      // 36 + 27N
  scratch[0] = static_cast<uint8_t>(kPciFirstFrame | (payload >> 8));
  scratch[1] = static_cast<uint8_t>(payload & 0xFF);

  uint8_t* const p = scratch + 2;        // payload offsets below are the corpus's own
  p[0] = kCmdScreen;                     // 0x21
  p[1] = kScreenWindowed;                // 0x01
  p[2] = selected;                       // row tag of the selection
  p[3] = icon;                           // gutter glyph index — carminat::kMenuIcon*
  p[4] = thumb;                          // scrollbar thumb — kMenuThumbNone/Min/Max
  p[5] = 0x00;
  p[6] = static_cast<uint8_t>(0x80 | count);
  p[7] = 0xFF;
  p[8] = scrollMask;                     // 0x00 none / 0x07 up / 0x0B down / 0x03 both
  {
    const Ascii t(title);
    for (uint8_t i = 0; i < kMenuHeaderMax && t.buf[i]; ++i)
      p[9 + i] = static_cast<uint8_t>(t.buf[i]);
  }
  // [35] is a FLAG, not "the first visible item": 0 only when the selection is the last
  // item, else 1 [FW FUN_090fa19e; CAP: Navigation item 1 of 6 and Settings item 0 of 4
  // both 01] (docs/oem-audit.md, section 2 row 2).
  p[35] = (count >= 2 && selected == count - 1) ? 0x00 : 0x01;

  for (uint8_t n = 0; n < count; ++n) {
    uint8_t* const cell = p + 36 + 27u * n;
    cell[0] = n;                         // 00 01 02 ... exactly as captured
    const Ascii s(items[n]);
    for (uint8_t i = 0; i < 26 && s.buf[i]; ++i)
      cell[1 + i] = static_cast<uint8_t>(s.buf[i]);
  }

  AFFA_LOGT(kTag, "showMenuN %u items, %u bytes", static_cast<unsigned>(count),
            static_cast<unsigned>(need));
  return submitBulk(kIdSetText, scratch, need, TxOptions{});
}
#endif  // AFFA_ENABLE_BIGMENU

#if AFFA_ENABLE_NAV
// The navigation pane. `21 0B` is kCmdScreen with its own screen type, on kIdNav instead of
// kIdSetText — the same command family as the menu and the fullscreen screen, which is why
// the header opens the way it does. The header's fields are the OEM navigation firmware's
// (CarminatConstants.h, beside kNavHeaderBytes).
//
// Header and image are both copied into the long-payload pool by enqueueSplit(), so the
// caller may change or free the bitmap as soon as this returns.
namespace {
// Mode, number and the 5-character text field: header bytes [2..10], and the same nine
// bytes after `29 0B` in the text-only update. As the firmware fills them (FUN_090f87a4):
// mode 1 when there is text, 2 when there is a number, and a number of 0 goes out as 1.
bool fillNavFields(const NavPicture& pic, uint8_t* p) {
  const size_t tl = pic.text ? std::strlen(pic.text) : 0;
  if (tl > kNavTextChars || pic.number > 255) return false;
  std::memset(p, 0, 9);
  p[0] = kNavModePicture;
  if (tl) { p[0] = kNavModeText; std::memcpy(p + 2, pic.text, tl); }
  if (pic.number >= 0) {
    p[0] = kNavModeNumber;
    p[1] = static_cast<uint8_t>(pic.number == 0 ? 1 : pic.number);
  }
  return true;
}
}  // namespace

bool CarminatDisplay::buildNavHeader(const NavPicture& pic, uint8_t (&out)[kNavHeaderBytes]) {
  std::memset(out, 0, sizeof(out));
  out[0] = kCmdScreen;
  out[1] = kScreenNav;
  if (!fillNavFields(pic, out + 2)) return false;
  out[11] = pic.layout;
  out[12] = static_cast<uint8_t>(kNavWidth);
  out[13] = static_cast<uint8_t>(kNavHeight);
  return true;
}

Submitted CarminatDisplay::showNavPicture(const NavPicture& pic, const uint8_t* bitmap) {
  if (!bitmap) return Submitted::refused(Result::BadArgument);
  uint8_t header[kNavHeaderBytes];
  if (!buildNavHeader(pic, header)) return Submitted::refused(Result::BadArgument);

  uint8_t prefix[2 + kNavHeaderBytes];
  constexpr uint16_t kDeclared = kNavHeaderBytes + kNavBitmapBytes;      // 302
  static_assert(kDeclared == 302, "the OEM declares 302 bytes on 0x1F1");
  prefix[0] = static_cast<uint8_t>(kPciFirstFrame | (kDeclared >> 8));   // 0x11
  prefix[1] = static_cast<uint8_t>(kDeclared & 0xFF);                    // 0x2E
  std::memcpy(prefix + 2, header, sizeof(header));

  TxOptions opt;                    // RenderSlot::None: enqueueSplit refuses anything else
  return enqueueSplit(kIdNav, prefix, static_cast<uint8_t>(sizeof(prefix)),
                      bitmap, kNavBitmapBytes, opt);
}

// The box first, then the picture, as FUN_090f76d8 sends them. The rows are centred the
// firmware's way in 17 (putBoxRows), all three, an empty one as its 8 spaces and 0D (as
// `navi start.csv` L77; 2.1.0 sent a bare 0D); the rest of the 0x69-byte box stays 00.
Submitted CarminatDisplay::showTextBesidePicture(const char* l1, const char* l2, const char* l3,
                                                 const uint8_t* bitmap, bool center) {
  if (!bitmap) return Submitted::refused(Result::BadArgument);
  const char* rows[kPictureTextRows] = {l1, l2, l3};
  uint8_t p[2 + kFullscreenLength] = {0};
  p[0] = kPciFirstFrame;
  p[1] = kFullscreenLength;
  p[2] = kCmdScreen;
  p[3] = kScreenFullscreen;
  p[4] = kBoxNoSelection;
  p[5] = kBoxPictureFlags;
  p[6] = static_cast<uint8_t>(0 - kBoxPictureCount);   // no buttons: 0x90
  p[7] = kBoxHeaderByte5;
  for (const char* r : rows) {
    const Ascii s(r);
    size_t lead = 0;
    while (lead < s.len && s.buf[lead] == ' ') ++lead;
    if (s.len - lead > kPictureTextCols) return Submitted::refused(Result::BadArgument);
  }
  if (center) {
    putBoxRows(p, 2 + kFullscreenTextAt, rows, kPictureTextCols);
  } else {
    // As given: the firmware copies a row it does not flag for centring (FUN_090f76d8).
    size_t q = 2 + kFullscreenTextAt;
    for (const char* r : rows) {
      const Ascii s(r);
      size_t lead = 0;
      while (lead < s.len && s.buf[lead] == ' ') ++lead;
      std::memcpy(p + q, s.buf + lead, s.len - lead);
      q += s.len - lead;
      p[q++] = kLineSeparator;
    }
  }
  const Submitted box = submit(kIdSetText, p, sizeof(p), RenderSlot::Fullscreen);
  if (!box.ok()) return box;
  NavPicture pic;
  pic.layout = kNavLayoutPlain;
  return showNavPicture(pic, bitmap);
}

// `21 05 FF 01 00 49` + putBoxRows in 17, the box of `navi start.csv` L77.
Submitted CarminatDisplay::showTextBesideGuidance(const char* l1, const char* l2,
                                                  const char* l3) {
  uint8_t p[2 + kFullscreenLength] = {0};
  p[0] = kPciFirstFrame;
  p[1] = kFullscreenLength;
  p[2] = kCmdScreen;
  p[3] = kScreenFullscreen;
  p[4] = kBoxNoSelection;
  p[5] = kBoxGuidanceFlags;
  p[6] = 0x00;                                         // no buttons
  p[7] = kBoxHeaderByte5;
  const char* rows[kPictureTextRows] = {l1, l2, l3};
  putBoxRows(p, 2 + kFullscreenTextAt, rows, kPictureTextCols);
  return submit(kIdSetText, p, sizeof(p), RenderSlot::Fullscreen);
}

// `29 0B` + the nine field bytes: 11 bytes, a first frame and one consecutive frame.
Submitted CarminatDisplay::updateNavPicture(const NavPicture& pic) {
  uint8_t d[2 + kNavTextUpdateBytes];
  d[0] = kPciFirstFrame;
  d[1] = kNavTextUpdateBytes;
  d[2] = kCmdHilite;
  d[3] = kScreenNav;
  if (!fillNavFields(pic, d + 4)) return Submitted::refused(Result::BadArgument);
  return submit(kIdSetText, d, sizeof(d), RenderSlot::None, /*coalesce=*/false);
}

// `B3 <0x40|layout>` + the 15-byte field (`3E 00` or empty) + the street + NUL
// (FUN_090f72ae; the length is FUN_090f76d8's strlen + 0x13, the EA marker not sent).
Submitted CarminatDisplay::showNavStreet(const char* street, bool current, uint8_t layout) {
  return showNavStreet(street, current ? kNavStreetCurrent : nullptr, layout,
                       current ? kNavStreetMarked : kNavStreetChars);
}

// `B3 <0x40|layout>` + the 15-byte prefix field + the street + NUL (FUN_090f72ae).
Submitted CarminatDisplay::showNavStreet(const char* street, const char* prefix, uint8_t layout,
                                         uint8_t maxChars) {
  const Ascii s(street);
  const Ascii pre(prefix);
  // Ascii() cuts silently at AFFA_TEXT_MAX - 1; a street that filled it may have been cut.
  const bool cut = s.len >= AFFA_TEXT_MAX - 1 && street && std::strlen(street) > s.len;
  if (cut || s.len > maxChars || s.len > kNavStreetMax || pre.len > kNavStreetPrefix)
    return Submitted::refused(Result::BadArgument);
  const uint8_t len = static_cast<uint8_t>(2 + kNavStreetField + s.len + 1);
  uint8_t d[2 + 2 + kNavStreetField + kNavStreetMax + 1] = {0};
  d[0] = kPciFirstFrame;
  d[1] = len;
  d[2] = kCmdNavStreet;
  d[3] = static_cast<uint8_t>(0x40 | layout);
  if (pre.len) std::memcpy(d + 4, pre.buf, pre.len);
  if (s.len) std::memcpy(d + 4 + kNavStreetField, s.buf, s.len);
  return submit(kIdSetText, d, static_cast<uint8_t>(2 + len), RenderSlot::None,
                /*coalesce=*/false);
}

// `25 00 00 00` / `25 00 03 00`. The OEM alternates these at 820 ms while the nav screen is
// up — `nav still.csv` is twenty of them and nothing else on the bus — which reads as the
// blink of a flashing element. Four bytes, verbatim. NOT CONFIRMED ON GLASS: what it
// actually does is still a guess, and on this panel an ACK proves nothing.
Submitted CarminatDisplay::navTick(bool phase) {
  const uint8_t p[5] = { 0x04, 0x25, 0x00, static_cast<uint8_t>(phase ? 0x03 : 0x00), 0x00 };
  return submit(kIdSetText, p, sizeof(p), RenderSlot::None, /*coalesce=*/false);
}
#endif  // AFFA_ENABLE_NAV

#if AFFA_ENABLE_FULLSCREEN

// The OEM geometry: a zero-button message box in everything but name. Declared 0x69 (105),
// header `21 05 FF 00 00 49` (0x49 is an immediate in the image, 0x090F77C8), rows from
// content byte 32: THREE rows centred in 22, each ended by 0x0D, the rest 00 (putBoxRows),
// byte for byte `setTime - after comfire.csv` L24. Until 2.1.0 rows went out left-aligned,
// an empty row was skipped and the body was space-filled (docs/oem-audit.md, section 2 row
// 9). A row longer than 22 is cut at 22, as the firmware's strncpy.
Submitted CarminatDisplay::showFullscreenText(const char* l1, const char* l2, const char* l3) {
  uint8_t p[2 + kFullscreenLength];
  std::memset(p, 0x00, sizeof(p));
  p[0] = kPciFirstFrame;
  p[1] = kFullscreenLength;    // 0x69
  p[2] = kCmdScreen;           // 0x21
  p[3] = kScreenFullscreen;    // 0x05
  p[4] = kBoxNoSelection;      // 0xFF
  p[5] = 0x00;
  p[6] = 0x00;
  p[7] = kBoxHeaderByte5;      // 0x49
  const char* rows[3] = {l1, l2, l3};
  putBoxRows(p, 2 + kFullscreenTextAt, rows, kFullscreenCols);

  return submit(kIdSetText, p, static_cast<uint8_t>(sizeof(p)), RenderSlot::Fullscreen);
}

// hideFullscreenText() WAS HERE AND IS GONE, 2026-08-06. It sent `02 54 03` — byte for byte
// hidePopup() — so the library carried two names for one command, and the name implied a
// teardown that the bench had already disproved: a plain setText() over a live fullscreen
// replaces it, which is what let a bench example animate these at ~8 a second with no close in
// between. Callers that want the raw close command still have hidePopup().

#else

Submitted CarminatDisplay::showFullscreenText(const char* l1, const char* l2, const char* l3) {
  (void)l1; (void)l2; (void)l3;
  return Submitted::refused(Result::NotSupported);
}

#endif  // AFFA_ENABLE_FULLSCREEN

// ---------------------------------------------------------------------------
// showConfirmBox — 0x151, §8.9
// ---------------------------------------------------------------------------
#if AFFA_ENABLE_CONFIRMBOX

// THE BUTTON COUNT IS A REAL FIELD, AND IT USED TO BE A CONSTANT.
//
// What the old builder got RIGHT, and what is easy to misread: its `content[105]` array
// started AFTER the 6-byte header, so `content[0x1A]` was payload offset 32 — the first
// button label — and `content[0x20]` was payload 38, the body. Those placements were
// correct, and this rewrite reproduces its bytes exactly for the one-button case. The
// golden vector kConfirmBoxOk did not change.
//
// What it got WRONG is that payload[4], the button count, was hard-coded to 1. There was no
// way to ask for the OEM's zero-button screen or its two-button Yes/No box, and the
// parameter named `caption` was really the single button's label with no way to say so.
// Its `kConfirmCapMax = 7` also let a 7th caption character run into the body's first byte.
//
// The layout and both length formulas are in CarminatConstants.h, derived from five OEM
// captures with 0, 1 and 2 buttons. `labels` is `buttonCount` NUL-terminated strings, each
// truncated to six bytes and NUL-padded — the capture pads labels with 0x00 and the body
// with spaces, which is the opposite way round from what you would guess.
Submitted CarminatDisplay::showMessageBox(const char* row0, const char* row1,
                                       const char* const* labels, uint8_t buttonCount,
                                       uint8_t selected) {
  if (buttonCount > kButtonsMax)            return Submitted::refused(Result::BadArgument);
  if (buttonCount && !labels)               return Submitted::refused(Result::BadArgument);
  if (buttonCount && selected >= buttonCount) return Submitted::refused(Result::BadArgument);

  // content[] is the payload after the two PCI bytes: content[0] is the 0x21.
  const uint8_t bodyOff  = static_cast<uint8_t>(kBoxLabelOffset +
                                                kButtonLabelLen * buttonCount);
  const uint8_t declared = static_cast<uint8_t>(kBoxBaseLength +
                                                kButtonLabelLen * buttonCount);

  uint8_t buf[2 + kBoxBaseLength + kButtonLabelLen * kButtonsMax];
  std::memset(buf, 0x00, sizeof(buf));
  buf[0] = kPciFirstFrame;
  buf[1] = declared;

  uint8_t* const c = buf + 2;
  c[0] = kCmdScreen;                       // 0x21
  c[1] = kScreenFullscreen;                // 0x05
  c[2] = buttonCount ? selected : kBoxNoSelection;   // 0xFF when there is nothing to select
  c[3] = 0x00;
  c[4] = buttonCount;
  c[5] = kBoxHeaderByte5;                  // 0x49 in all five captures
  // [6..31] stay zero — the OEM leaves them zero in every capture.

  for (uint8_t b = 0; b < buttonCount; ++b) {
    const Ascii label(labels[b]);
    uint8_t* const cell = c + kBoxLabelOffset + kButtonLabelLen * b;
    for (uint8_t i = 0; i < kButtonLabelLen && label.buf[i]; ++i)
      cell[i] = static_cast<uint8_t>(label.buf[i]);   // NUL padding is the memset
  }

  // The body: the firmware's three centred rows (putBoxRows; the third is empty here), in
  // the 73-byte region after the labels: 3 x (22 + 1) fits whatever the button count, as
  // `CONFIRM SCREEN NO.csv` L8. Until 2.1.0: two rows, left-aligned (docs/oem-audit.md,
  // section 2 row 9).
  const char* rows[3] = {row0, row1, nullptr};
  putBoxRows(c, bodyOff, rows, kFullscreenCols);

  const uint8_t n = static_cast<uint8_t>(2 + declared);
  AFFA_LOGT(kTag, "messageBox %u buttons, %u bytes", static_cast<unsigned>(buttonCount),
            static_cast<unsigned>(n));
  return submit(kIdSetText, buf, n, RenderSlot::ConfirmBox);
}

// The IDisplay spelling: a ONE-BUTTON OK box. `caption` is the BUTTON'S LABEL — six
// characters, because that is the size of the field it lands in. It used to be written to
// content[0x1A], where no capture shows anything rendering, while the button silently took
// its caption from row0; this makes the parameter mean what a caller reading the name would
// assume, and it is the only reading under which the box has a labelled button at all.
Submitted CarminatDisplay::showConfirmBox(const char* caption, const char* row0,
                                       const char* row1) {
  const char* labels[1] = {caption};
  return showMessageBox(row0, row1, labels, kButtonsOk, 0);
}

// `03 29 05 <index>` — a three-byte SINGLE frame, verbatim from the one capture that holds
// it, answered with a bare 0x74. It is NOT the 7-byte `07 29 01 <rowtag> 80 00 00 00` the
// two-row list uses; sending that form at a message box addresses the wrong screen mode.
Submitted CarminatDisplay::selectBoxButton(uint8_t index) {
  if (index >= kButtonsMax) return Submitted::refused(Result::BadArgument);
  const uint8_t d[4] = {0x03, kCmdHilite, kSelectModeBox, index};
  return submit(kIdSetText, d, sizeof(d), RenderSlot::Highlight);
}

#else

Submitted CarminatDisplay::showMessageBox(const char* row0, const char* row1,
                                       const char* const* labels, uint8_t buttonCount,
                                       uint8_t selected) {
  (void)row0; (void)row1; (void)labels; (void)buttonCount; (void)selected;
  return Submitted::refused(Result::NotSupported);
}
Submitted CarminatDisplay::showConfirmBox(const char* caption, const char* row0,
                                       const char* row1) {
  (void)caption; (void)row0; (void)row1;
  return Submitted::refused(Result::NotSupported);
}
Submitted CarminatDisplay::selectBoxButton(uint8_t index) {
  (void)index;
  return Submitted::refused(Result::NotSupported);
}

#endif  // AFFA_ENABLE_CONFIRMBOX

// ---------------------------------------------------------------------------
// showInfoPopup / showInfoMenu / hideInfoPopup — 0x151, §8.10
// ---------------------------------------------------------------------------
#if AFFA_ENABLE_INFOPOPUP

// The 3-row settings-list popup. ONE MESSAGE PER ROW, 13 payload bytes each at the
// default 8 cells:
//
//   10 0B 76 <prefix> <offset> t0 t1 t2      (frame 0, eight raw bytes)
//   21 t3 t4 t5 t6 t7 00 00                  (continuation, 5 bytes + 2 filler)
//
// With `cells` = n the declared length is 3 + n and the text runs on into more
// continuation frames; nothing past the declared length but the filler.
//
// One message PER ROW, and they must NOT coalesce against each other: all three share
// funcId 0x151 and RenderSlot::InfoPopup, so with coalescing on, rows 1 and 2 would each
// replace row 0 and only the last would ever be drawn. The cost is three queue slots.
Submitted CarminatDisplay::showInfoMenu(const char* row0, const char* row1, const char* row2,
                                     uint8_t offset0, uint8_t offset1, uint8_t offset2,
                                     uint8_t infoPrefix, uint8_t cells) {
  if (cells == 0 || cells > kInfoCellsMax) return Submitted::refused(Result::BadArgument);
  const auto sendRow = [&](uint8_t offset, const char* text) {
    return showInfoRow(text, offset, infoPrefix, cells);
  };

  // Every row is attempted; the FIRST failure is returned — a partially drawn list is a
  // failure the caller has to know about.
  //
  // ON SUCCESS THE LAST ROW'S TICKET IS THE ONE RETURNED, and that is a deliberate choice
  // rather than an arbitrary one: the three rows are submitted in order and complete in
  // order, so the last to complete is the one that says the whole list is on the glass.
  // Watching the first would report success while two rows were still in flight.
  const Submitted a = sendRow(offset0, row0);
  const Submitted b = sendRow(offset1, row1);
  const Submitted c = sendRow(offset2, row2);
  if (!a) return a;
  if (!b) return b;
  return c;
}

// One row: ONE message, its own queue slot, never coalesced (see above).
Submitted CarminatDisplay::showInfoRow(const char* text, uint8_t offset, uint8_t infoPrefix,
                                       uint8_t cells) {
  if (cells == 0 || cells > kInfoCellsMax) return Submitted::refused(Result::BadArgument);
  const Ascii t(text);

  uint8_t d[5 + kInfoCellsMax];
  uint8_t n = 0;
  d[n++] = kPciFirstFrame;
  d[n++] = static_cast<uint8_t>(3 + cells);  // declared: 3 header + the cells (0x0B at 8)
  d[n++] = kCmdInfoRow;       // 0x76
  d[n++] = infoPrefix;        // text format, same semantics as setText byte 6
  d[n++] = offset;            // row slot: the OEM list uses 0x41 / 0x44 / 0x48
  // SPACE-padded, which is the OEM capture's form. NOT NUL-padded like setText.
  for (uint8_t i = 0; i < cells; ++i) d[n++] = static_cast<uint8_t>(i < t.len ? t.buf[i] : ' ');

  return submit(kIdSetText, d, n, RenderSlot::InfoPopup, /*coalesce=*/false);
}

// The offsets and the prefix reproduce the OEM settings list byte for byte:
// `76 60 41 .. AUX`, `76 60 44 .. AUTO`, `76 60 48 .. SPEED`.
Submitted CarminatDisplay::showInfoPopup(const char* l1, const char* l2, const char* l3) {
  return showInfoMenu(l1, l2, l3, kInfoOffset0, kInfoOffset1, kInfoOffset2, kInfoPrefix);
}

// hideInfoPopup() WAS HERE AND IS GONE, 2026-08-06. Its body was `setText("RENAULT")` and
// its own comment admitted the close command "has never been observed" — so it was a guess
// wearing a protocol method's name, which is the single failure mode this project keeps
// paying for. A caller that wants the OEM banner can call setText("RENAULT") itself, and
// see that it is a choice rather than a dismissal.

#else

Submitted CarminatDisplay::showInfoMenu(const char* row0, const char* row1, const char* row2,
                                     uint8_t offset0, uint8_t offset1, uint8_t offset2,
                                     uint8_t infoPrefix, uint8_t cells) {
  (void)row0; (void)row1; (void)row2;
  (void)offset0; (void)offset1; (void)offset2; (void)infoPrefix; (void)cells;
  return Submitted::refused(Result::NotSupported);
}
Submitted CarminatDisplay::showInfoPopup(const char* l1, const char* l2, const char* l3) {
  (void)l1; (void)l2; (void)l3;
  return Submitted::refused(Result::NotSupported);
}
Submitted CarminatDisplay::showInfoRow(const char* text, uint8_t offset, uint8_t infoPrefix,
                                       uint8_t cells) {
  (void)text; (void)offset; (void)infoPrefix; (void)cells;
  return Submitted::refused(Result::NotSupported);
}

#endif  // AFFA_ENABLE_INFOPOPUP

}  // namespace affa

#endif  // AFFA_PANEL_CARMINAT
