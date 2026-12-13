// Every Carminat frame builder against the golden vectors in docs/WIRE.md, byte for
// byte, including the ISO-TP chunking, the INCONSISTENT declared length bytes and the 0x00
// padding.
//
// The builders docs/oem-audit.md found off the OEM's bytes (the lists, the boxes, setText,
// the street off road) are pinned against the OEM's own frames in test_oem_bytes.
//
// The vectors below are transcribed from docs/WIRE.md "Golden vectors". Where a
// vector is [CAP-VERBATIM] the comment says so — those bytes were observed on a real bus
// and are not negotiable.
//
// TWO ACK MODELS, AND showMenu IS THE ONE THAT SEES THE DIFFERENCE. A real panel ends the
// transfer as soon as it holds the DECLARED FF_DL, so showMenu is 13 frames ending at PCI
// 0x2C; through the bench self-ACK emulator all 14 go out and the last PCI is 0x2D. A bare
// 14 is a bug, and so is a bare 13.

#include "../affa_test_support.h"

#include "carminat/CarminatDisplay.h"
#include "carminat/CarminatConstants.h"
#include "util/AffaText.h"

using namespace affa;
using affatest::mk;
using affatest::drain;
using affatest::expectFrames;
using affatest::pumpUntilIdle;

namespace {

// ---------------------------------------------------------------------------
// Golden vectors — docs/WIRE.md
// ---------------------------------------------------------------------------

const Frame kSetTime1234[] = {
    {0x151, 8, {0x05, 0x56, 0x31, 0x32, 0x33, 0x34, 0x00, 0x00}, false},
};

// The current AFFA3 monitor capture uses a complete zero-padded control frame.  The
// historical MeganeCAN FF/FF tail remains documented as a compatibility observation, but
// this profile deliberately pins the monitor-proven bytes.
const Frame kSetStateEnable[] = {
    {0x151, 8, {0x03, 0x52, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00}, false},
};
const Frame kSetStateDisable[] = {
    {0x151, 8, {0x03, 0x52, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, false},
};

// [CAP-VERBATIM] @TX 151 07 29 01 7E .. (x11) / 07 29 01 7F .. (x12)
const Frame kHighlightTop[] = {
    {0x151, 8, {0x07, 0x29, 0x01, 0x7E, 0x80, 0x00, 0x00, 0x00}, false},
};
const Frame kHighlightBottom[] = {
    {0x151, 8, {0x07, 0x29, 0x01, 0x7F, 0x80, 0x00, 0x00, 0x00}, false},
};

// [CAP-VERBATIM] logs/device-monitor-260617-004150.log
const Frame kPopupVol28[] = {
    {0x151, 8, {0x10, 0x0E, 0x74, 0x09, 0x55, 0xFF, 0x60, 0x01}, false},
    {0x151, 8, {0x21, 0x56, 0x4F, 0x4C, 0x20, 0x32, 0x38, 0x20}, false},
    {0x151, 8, {0x22, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, false},
};

// showInfoPopup("AUX ON", "AF ON", "SPEED 0") — THREE messages, two frames each.
//
// SPACE-PADDED, which is the OEM form and a deliberate divergence from the extracted
// builder's `char padded[8] = {' '}` (that initialises element 0 only and NUL-pads 1..7).
// docs/WIRE.md and its kCarminatInfoPopupOem vector have been corrected to
// match, and record that no capture in the corpus witnesses a continuation frame of an
// info row at all — the [CAP-VERBATIM] evidence covers first frames only, which carry
// t0..t2 and therefore never a pad byte. Doc and suite now agree.
const Frame kInfoPopupOem[] = {
    {0x151, 8, {0x10, 0x0B, 0x76, 0x60, 0x41, 0x41, 0x55, 0x58}, false},  // A U X
    {0x151, 8, {0x21, 0x20, 0x4F, 0x4E, 0x20, 0x20, 0x00, 0x00}, false},  // ' ' O N + pad
    {0x151, 8, {0x10, 0x0B, 0x76, 0x60, 0x44, 0x41, 0x46, 0x20}, false},  // A F ' '
    {0x151, 8, {0x21, 0x4F, 0x4E, 0x20, 0x20, 0x20, 0x00, 0x00}, false},  // O N + pad
    {0x151, 8, {0x10, 0x0B, 0x76, 0x60, 0x48, 0x53, 0x50, 0x45}, false},  // S P E
    {0x151, 8, {0x21, 0x45, 0x44, 0x20, 0x30, 0x20, 0x00, 0x00}, false},  // E D ' ' 0 pad
};

// ---------------------------------------------------------------------------
// Rig
// ---------------------------------------------------------------------------

struct Rig {
  LoopbackLink<256> link;
  affatest::FakeClock clk;
  CarminatDisplay d;

  Rig() : d(link, clk) {}

  // Handshake + FUNCSREG latched + the wire drained, so every test below starts from a
  // state where the next call's frames are the only frames.
  //
  // The clock is left FROZEN. Nothing in these tests wants a heartbeat in the middle of a
  // golden vector, and freezing is how a wire test stays a wire test.
  void up() {
    d.begin();
    // PARTIAL while bytes remain, DONE on the last. Armed BEFORE the opening, because on
    // this family the 0x70 registrations leave with the final hello frame rather than
    // waiting for the first render.
    d.setSelfAck(true);
    affatest::completeCarminatAuth(d, link, clk);
    TEST_ASSERT_TRUE(d.synced());

    ASSERT_RESULT(Ok, d.setPower(true));
    affatest::settleCarminatRegistration(d, clk);
    pumpUntilIdle(d);
    TEST_ASSERT_TRUE_MESSAGE(d.registered(), "FUNCSREG must latch before the wire tests");
    drain(link);
  }

  // Switch from the self-ACK emulator to a HARDWARE-style panel: `partials` PARTIALs, then
  // DONE. Setting partials to (declaredFrames - 1) makes the link behave exactly like a
  // panel that terminates at its declared FF_DL.
  void hardwareAck(uint16_t partials) {
    d.setSelfAck(false);
    link.setAutoAck(true);
    link.setAutoAckPartials(partials);
  }
};

}  // namespace

// ---------------------------------------------------------------------------
// setText / setTime / setPower
// ---------------------------------------------------------------------------

void test_setTime_is_one_frame_and_rejects_a_short_string(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.setTime("1234"));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kSetTime1234, 1, "setTime(\"1234\")");

  // Legacy indexed clock[0..3] unconditionally and could read past a short string.
  ASSERT_RESULT(BadArgument, r.d.setTime("12"));
  ASSERT_RESULT(BadArgument, r.d.setTime(nullptr));
  pumpUntilIdle(r.d);
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, r.link.sentCount(), "a rejected setTime sends nothing");
}

void test_setPower_declares_0x03_for_four_bytes(void) {
  // NOT unified with UpdateList's `04 52 …`. Only UpdateList's length byte is
  // self-consistent; both have been accepted by their panels for months.
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.setPower(true));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kSetStateEnable, 1, "setPower(true) [CAP-VERBATIM]");

  ASSERT_RESULT(Ok, r.d.setPower(false));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kSetStateDisable, 1, "setPower(false) [CAP-VERBATIM]");
}

// ---------------------------------------------------------------------------
// highlightItem
// ---------------------------------------------------------------------------

void test_highlightItem_is_one_frame_per_row(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.highlightItem(0));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kHighlightTop, 1, "highlightItem(0) [CAP-VERBATIM]");

  ASSERT_RESULT(Ok, r.d.highlightItem(1));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kHighlightBottom, 1, "highlightItem(1) [CAP-VERBATIM]");

  // Deliberate tightening: legacy treated any non-zero row as row 1. The panel renders
  // exactly two rows, so anything else is a caller error rather than a silent row 1.
  ASSERT_RESULT(BadArgument, r.d.highlightItem(2));
  pumpUntilIdle(r.d);
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, r.link.sentCount(), "row 2 puts nothing on the wire");
}

void test_showPopupText_is_capture_verbatim(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showPopupText("VOL 28", 0x09, 0xFF, 0x60));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kPopupVol28, 3, "showPopupText(\"VOL 28\") [CAP-VERBATIM]");
}

void test_fullscreen_geometry_is_22_columns(void) {
  Rig r;
  TEST_ASSERT_EQUAL_UINT8(3, r.d.panelGeometry().fullRows);
  TEST_ASSERT_EQUAL_UINT8(22, r.d.panelGeometry().fullRowChars);
}

// Glass sweep 2026-10-25: the menu header is the small font, a row the big one.
void test_menu_geometry_is_a_26_header_over_20_rows(void) {
  Rig r;
  TEST_ASSERT_EQUAL_UINT8(2, r.d.panelGeometry().menuRows);
  TEST_ASSERT_EQUAL_UINT8(26, r.d.panelGeometry().menuHeaderChars);
  TEST_ASSERT_EQUAL_UINT8(20, r.d.panelGeometry().menuRowChars);
}

// ---------------------------------------------------------------------------
// showInfoPopup
// ---------------------------------------------------------------------------

void test_showInfoPopup_is_three_messages_space_padded(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showInfoPopup("AUX ON", "AF ON", "SPEED 0"));
  // Three separate messages: each occupies its own queue slot and they must not coalesce
  // against each other, because all three share funcId 0x151 and RenderSlot::InfoPopup.
  TEST_ASSERT_EQUAL_UINT8_MESSAGE(2, r.d.queued(), "three rows = three queued jobs");
  pumpUntilIdle(r.d);
  expectFrames(r.link, kInfoPopupOem, 6, "showInfoPopup — OEM SPACE padding");
}

// The cell count's default is today's frame, byte for byte, given or left out.
void test_showInfoMenu_default_cells_is_the_oem_8_cell_frame(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showInfoMenu("AUX ON", "AF ON", "SPEED 0"));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kInfoPopupOem, 6, "showInfoMenu, default cells");

  ASSERT_RESULT(Ok, r.d.showInfoMenu("AUX ON", "AF ON", "SPEED 0", carminat::kInfoOffset0,
                                     carminat::kInfoOffset1, carminat::kInfoOffset2,
                                     carminat::kInfoPrefix, 8));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kInfoPopupOem, 6, "showInfoMenu, cells = 8");
}

// 9..16 cells: declared length 3 + n (0x0B + n - 8), the text space-padded or cut to n,
// and nothing but the filler past the declared length.
void test_showInfoMenu_cells_9_to_16_declare_3_plus_n(void) {
  const char* text = "ABCDEFGHIJKLMNOPQRST";   // 20: longer than any cell count, so it is cut
  for (uint8_t n = 9; n <= carminat::kInfoCellsMax; ++n) {
    Rig r;
    r.up();
    ASSERT_RESULT(Ok, r.d.showInfoMenu(text, "", "", carminat::kInfoOffset0,
                                       carminat::kInfoOffset1, carminat::kInfoOffset2,
                                       carminat::kInfoPrefix, n));
    pumpUntilIdle(r.d);

    uint8_t content[3 + 16];
    content[0] = carminat::kCmdInfoRow;
    content[1] = carminat::kInfoPrefix;
    content[2] = carminat::kInfoOffset0;
    for (uint8_t i = 0; i < n; ++i) content[3 + i] = static_cast<uint8_t>(text[i]);
    const uint8_t len = static_cast<uint8_t>(3 + n);

    char msg[48];
    Frame f;
    snprintf(msg, sizeof(msg), "%u cells: first frame", (unsigned)n);
    TEST_ASSERT_TRUE_MESSAGE(r.link.takeSent(f), msg);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x151, f.id, msg);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x10, f.data[0], msg);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(len, f.data[1], msg);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(content, f.data + 2, 6, msg);

    uint8_t at = 6;
    for (uint8_t seq = 1; at < len; ++seq) {
      snprintf(msg, sizeof(msg), "%u cells: continuation %u", (unsigned)n, (unsigned)seq);
      TEST_ASSERT_TRUE_MESSAGE(r.link.takeSent(f), msg);
      TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x20 | (seq & 0x0F), f.data[0], msg);
      for (uint8_t b = 1; b < 8; ++b, ++at) {
        const uint8_t want = at < len ? content[at] : carminat::kFiller;
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(want, f.data[b], msg);
      }
    }
    // Rows 1 and 2 follow as their own messages; the first message ended where it declared.
    snprintf(msg, sizeof(msg), "%u cells: row 1 starts a new message", (unsigned)n);
    TEST_ASSERT_TRUE_MESSAGE(r.link.takeSent(f), msg);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x10, f.data[0], msg);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(len, f.data[1], msg);
  }
}

void test_showInfoMenu_refuses_a_cell_count_out_of_range(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(BadArgument, r.d.showInfoMenu("A", "B", "C", carminat::kInfoOffset0,
                                              carminat::kInfoOffset1, carminat::kInfoOffset2,
                                              carminat::kInfoPrefix, 0));
  ASSERT_RESULT(BadArgument, r.d.showInfoMenu("A", "B", "C", carminat::kInfoOffset0,
                                              carminat::kInfoOffset1, carminat::kInfoOffset2,
                                              carminat::kInfoPrefix,
                                              carminat::kInfoCellsMax + 1));
  TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, r.d.queued(), "a refused list queues nothing");
  pumpUntilIdle(r.d);
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, r.link.sentCount(), "and sends nothing");
}

// showInfoRow is one of showInfoMenu's messages on its own: at the defaults, the OEM list's
// first row byte for byte, and only that row.
void test_showInfoRow_is_one_of_the_menus_rows(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showInfoRow("AUX ON"));
  TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, r.d.queued(), "one row = one job");
  pumpUntilIdle(r.d);
  expectFrames(r.link, kInfoPopupOem, 2, "showInfoRow — the first OEM row");

  // Rows 2 and 3 of the OEM list, each on its own, are the menu's frames 3-4 and 5-6.
  ASSERT_RESULT(Ok, r.d.showInfoRow("AF ON", carminat::kInfoOffset1));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kInfoPopupOem + 2, 2, "showInfoRow — the second OEM row");
  ASSERT_RESULT(Ok, r.d.showInfoRow("SPEED 0", carminat::kInfoOffset2, carminat::kInfoPrefix, 8));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kInfoPopupOem + 4, 2, "showInfoRow — the third OEM row");

  ASSERT_RESULT(BadArgument, r.d.showInfoRow("X", carminat::kInfoOffset0, carminat::kInfoPrefix, 0));
  ASSERT_RESULT(BadArgument, r.d.showInfoRow("X", carminat::kInfoOffset0, carminat::kInfoPrefix,
                                             carminat::kInfoCellsMax + 1));
}

void test_info_geometry_reports_8_cells(void) {
  Rig r;
  TEST_ASSERT_EQUAL_UINT8(3, r.d.panelGeometry().infoRows);
  TEST_ASSERT_EQUAL_UINT8(8, r.d.panelGeometry().infoRowChars);
  TEST_ASSERT_EQUAL_UINT8(8, r.d.panelGeometry().infoCells);
}


// ---------------------------------------------------------------------------
// The navigation screen, as the OEM navigation firmware builds it (2.0)
// ---------------------------------------------------------------------------
#if AFFA_ENABLE_NAV
// [CAP-VERBATIM] "navi start.csv" 19174274: the street frame with no street (off road).
const Frame kNavStreetEmpty[] = {
    {0x151, 8, {0x10, 0x12, 0xB3, 0x52, 0x00, 0x00, 0x00, 0x00}, false},
    {0x151, 8, {0x21, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, false},
    {0x151, 8, {0x22, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, false},
};

// [FW] FUN_090f72ae: ">" marker, then 14 characters after the 15-byte field, then NUL.
const Frame kNavStreetLitomska[] = {
    {0x151, 8, {0x10, 0x20, 0xB3, 0x52, 0x3E, 0x00, 0x00, 0x00}, false},
    {0x151, 8, {0x21, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, false},
    {0x151, 8, {0x22, 0x00, 0x00, 0x00, 0x00, 'L', 'I', 'T'}, false},
    {0x151, 8, {0x23, 'O', 'M', 'S', 'K', 'A', ',', ' '}, false},
    {0x151, 8, {0x24, 'U', 'L', 'I', 'C', 0x00, 0x00, 0x00}, false},
};

// [FW] FUN_090f87a4, the text-only form: `29 0B mode number text[5] 00 00`.
const Frame kNavUpdate300m[] = {
    {0x151, 8, {0x10, 0x0B, 0x29, 0x0B, 0x02, 0x03, '3', '0'}, false},
    {0x151, 8, {0x21, '0', 'm', 0x00, 0x00, 0x00, 0x00, 0x00}, false},
};

// [CAP-VERBATIM] "navi start.csv" 19274192: the guidance picture's first three frames.
const Frame kNavGuidanceHead[] = {
    {0x1F1, 8, {0x11, 0x2E, 0x21, 0x0B, 0x00, 0x00, 0x00, 0x00}, false},
    {0x1F1, 8, {0x21, 0x00, 0x00, 0x00, 0x00, 0x00, 0x12, 0x30}, false},
    {0x1F1, 8, {0x22, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, false},
};

void test_showNavStreet_empty_is_capture_verbatim(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showNavStreet(nullptr));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kNavStreetEmpty, 3, "showNavStreet(empty) [CAP-VERBATIM]");
}

void test_showNavStreet_puts_the_street_after_the_field(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showNavStreet("LITOMSKA, ULIC", carminat::kNavStreetCurrent));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kNavStreetLitomska, 5, "showNavStreet(\">LITOMSKA, ULIC\") [FW]");
}

// The other OEM radio's frame from the owner's photo: "3" in the prefix, 22 characters of
// street the panel wraps over two rows.
const Frame kNavStreetRepublique[] = {
    {0x151, 8, {0x10, 0x28, 0xB3, 0x52, '3', 0x00, 0x00, 0x00}, false},
    {0x151, 8, {0x21, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, false},
    {0x151, 8, {0x22, 0x00, 0x00, 0x00, 0x00, 'R', 'E', 'P'}, false},
    {0x151, 8, {0x23, 'U', 'B', 'L', 'I', 'Q', 'U', 'E'}, false},
    {0x151, 8, {0x24, ' ', 'P', 'L', 'A', 'C', 'E', ' '}, false},
    {0x151, 8, {0x25, 'D', 'E', ' ', 'L', 'A', 0x00, 0x00}, false},
};

void test_showNavStreet_takes_a_long_street_and_any_prefix(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showNavStreet("REPUBLIQUE PLACE DE LA", "3"));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kNavStreetRepublique, 6, "showNavStreet(\"3\", 22 chars)");
}

void test_showNavStreet_keeps_the_2_0_form(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showNavStreet("LITOMSKA, ULIC", true));               // as 2.0
  pumpUntilIdle(r.d);
  expectFrames(r.link, kNavStreetLitomska, 5, "showNavStreet(\"…\", true) [2.0 form]");
  ASSERT_RESULT(BadArgument, r.d.showNavStreet("LITOMSKA, ULICA", true));     // 14 after ">"
  ASSERT_RESULT(Ok, r.d.showNavStreet("LITOMSKA, ULICA", false));             // 15
  ASSERT_RESULT(BadArgument, r.d.showNavStreet("LITOMSKA, ULICA1", false));   // 16
  drain(r.link);
}

void test_showNavStreet_limits(void) {
  Rig r;
  r.up();
  char longest[carminat::kNavStreetMax + 2];
  std::memset(longest, 'A', sizeof(longest));
  longest[carminat::kNavStreetMax] = 0;
  ASSERT_RESULT(Ok, r.d.showNavStreet(longest));                              // the max
  longest[carminat::kNavStreetMax] = 'A';
  longest[carminat::kNavStreetMax + 1] = 0;
  ASSERT_RESULT(BadArgument, r.d.showNavStreet(longest));                     // one more
  // the Becker firmware's own cut, as an option
  ASSERT_RESULT(Ok, r.d.showNavStreet("LITOMSKA, ULICA", nullptr, carminat::kNavLayoutGuidance,
                                      carminat::kNavStreetChars));
  ASSERT_RESULT(BadArgument, r.d.showNavStreet("LITOMSKA, ULICA1", nullptr,
                                               carminat::kNavLayoutGuidance,
                                               carminat::kNavStreetChars));
  ASSERT_RESULT(BadArgument, r.d.showNavStreet("X", "123456789012345"));      // prefix 15
  drain(r.link);
}

void test_updateNavPicture_is_29_0B_and_the_fields(void) {
  Rig r;
  r.up();
  carminat::NavPicture p;
  p.text = "300m";
  p.number = 3;
  ASSERT_RESULT(Ok, r.d.updateNavPicture(p));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kNavUpdate300m, 2, "updateNavPicture(\"300m\", 3) [FW]");
}

void test_nav_header_fields_follow_the_firmware(void) {
  uint8_t h[carminat::kNavHeaderBytes];
  carminat::NavPicture p;                               // guidance, picture only
  TEST_ASSERT_TRUE(CarminatDisplay::buildNavHeader(p, h));
  const uint8_t guidance[] = {0x21, 0x0B, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x12, 0x30, 0x30};
  TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(guidance, h, sizeof(h), "[CAP] navi start header");

  p.text = "1.2km";                                     // text alone: mode 1
  TEST_ASSERT_TRUE(CarminatDisplay::buildNavHeader(p, h));
  TEST_ASSERT_EQUAL_HEX8(carminat::kNavModeText, h[2]);
  TEST_ASSERT_EQUAL_STRING_LEN("1.2km", reinterpret_cast<const char*>(h + 4), 5);
  TEST_ASSERT_EQUAL_HEX8(0x00, h[9]);

  p.number = 0;                                         // a number: mode 2, 0 goes out as 1
  TEST_ASSERT_TRUE(CarminatDisplay::buildNavHeader(p, h));
  TEST_ASSERT_EQUAL_HEX8(carminat::kNavModeNumber, h[2]);
  TEST_ASSERT_EQUAL_HEX8(0x01, h[3]);

  p.text = "123456";                                    // past the 5-character field
  TEST_ASSERT_FALSE(CarminatDisplay::buildNavHeader(p, h));
}

void test_showNavPicture_guidance_head_is_capture_verbatim(void) {
  Rig r;
  r.up();
  uint8_t img[carminat::kNavBitmapBytes] = {0};
  ASSERT_RESULT(Ok, r.d.showNavPicture(carminat::NavPicture{}, img));
  pumpUntilIdle(r.d);
  for (const Frame& want : kNavGuidanceHead) affatest::expectFrame(r.link, want, "nav head");
  drain(r.link);
}
#endif  // AFFA_ENABLE_NAV

// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// The rest of the OEM's own frames (2.0): a row rewritten in place, the speller
// ---------------------------------------------------------------------------
// [FW] FUN_090fafba: the toggle list flips row 0x7F's check box on.
const Frame kSetMenuRowBoxOn[] = {
    {0x151, 8, {0x10, 0x0C, 0x29, 0x01, 0x7F, 0x80, 0x00, 0xFF}, false},
    {0x151, 8, {0x21, 0xB8, 0xB9, 'R', 'D', 'S', 0x00, 0x00}, false},
};

// [FW] FUN_090f960c: the speller cursor alone.
const Frame kSpellerCursor5[] = {
    {0x151, 8, {0x03, 0x29, 0x03, 0x05, 0x00, 0x00, 0x00, 0x00}, false},
};

uint16_t takePayload(LoopbackLink<256>& link, uint8_t* out, uint16_t cap) {
  Frame f;
  uint16_t want = 0, got = 0;
  bool first = true;
  while (link.takeSent(f)) {
    if (f.id != carminat::kIdSetText) continue;
    if (first) {
      want = static_cast<uint16_t>(((f.data[0] & 0x0F) << 8) | f.data[1]);
      for (uint8_t i = 2; i < 8 && got < want && got < cap; ++i) out[got++] = f.data[i];
      first = false;
      continue;
    }
    for (uint8_t i = 1; i < 8 && got < want && got < cap; ++i) out[got++] = f.data[i];
    if (got >= want) break;
  }
  return got;
}

void test_setMenuRow_is_the_highlight_with_the_row_text(void) {
  Rig r;
  r.up();
  char row[16];
  std::snprintf(row, sizeof(row), "%sRDS", carminat::kGlyphBoxOn);
  ASSERT_RESULT(Ok, r.d.setMenuRow(carminat::kRowTagBottom, row));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kSetMenuRowBoxOn, 2, "setMenuRow(7F, box on + RDS) [FW]");
  ASSERT_RESULT(BadArgument, r.d.setMenuRow(0, "123456789012345678901234567"));   // 27
}

void test_moveSpellerCursor_is_29_03(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.moveSpellerCursor(5));
  pumpUntilIdle(r.d);
  expectFrames(r.link, kSpellerCursor5, 1, "moveSpellerCursor(5) [FW]");
}

void test_showSpeller_lays_out_the_firmware_fields(void) {
  Rig r;
  r.up();
  const char* keys[] = {"OK", "DEL"};
  carminat::Speller s;
  s.title = "CITY";
  s.text = "PAR";
  s.row1 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
  s.row2 = "0123456789";
  s.keys = keys;
  s.keyCount = 2;
  s.keyEnabled = 0x03;
  s.cursor = 3;
  ASSERT_RESULT(Ok, r.d.showSpeller(s));
  pumpUntilIdle(r.d);
  uint8_t p[200];
  TEST_ASSERT_EQUAL_UINT16(carminat::kSpellerBytes, takePayload(r.link, p, sizeof(p)));
  TEST_ASSERT_EQUAL_HEX8(0x21, p[0]);
  TEST_ASSERT_EQUAL_HEX8(0x03, p[1]);
  TEST_ASSERT_EQUAL_HEX8(3, p[2]);
  TEST_ASSERT_EQUAL_HEX8(carminat::kSpellerFlagInSet, p[3]);
  TEST_ASSERT_EQUAL_HEX8(0x1D + 10, p[4]);                         // row 2 in use
  TEST_ASSERT_EQUAL_STRING_LEN("ABCDEFGHIJKLMNOPQRSTUVWXYZ   ", reinterpret_cast<char*>(p + 5), 29);
  TEST_ASSERT_EQUAL_STRING_LEN("0123456789 ", reinterpret_cast<char*>(p + 34), 11);
  TEST_ASSERT_EQUAL_HEX8(' ', p[68]);
  TEST_ASSERT_EQUAL_HEX8(2, p[69]);
  TEST_ASSERT_EQUAL_HEX8(0x03, p[70]);
  TEST_ASSERT_EQUAL_STRING("CITY", reinterpret_cast<char*>(p + 71));
  TEST_ASSERT_EQUAL_STRING("PAR", reinterpret_cast<char*>(p + 86));
  TEST_ASSERT_EQUAL_STRING("OK", reinterpret_cast<char*>(p + 118));
  TEST_ASSERT_EQUAL_STRING("DEL", reinterpret_cast<char*>(p + 124));

  s.title = "A TITLE TOO LONG";                                    // 16 > 14
  ASSERT_RESULT(BadArgument, r.d.showSpeller(s));
}


void test_panel_glyphs_survive_every_builder(void) {
  char out[16];
  TEST_ASSERT_EQUAL_UINT32(4, toAscii(carminat::kGlyphBoxOn, out, sizeof(out)) + 2);
  TEST_ASSERT_EQUAL_HEX8(0xB8, static_cast<uint8_t>(out[0]));
  TEST_ASSERT_EQUAL_HEX8(0xB9, static_cast<uint8_t>(out[1]));

  Rig r;
  r.up();
  char row[16];
  std::snprintf(row, sizeof(row), "%sAF", carminat::kGlyphBoxOff);
  ASSERT_RESULT(Ok, r.d.showMenu("SETTINGS", "RDS", row));
  pumpUntilIdle(r.d);
  uint8_t p[200];
  const uint16_t n = takePayload(r.link, p, sizeof(p));
  TEST_ASSERT_TRUE(n > 70);
  bool found = false;
  for (uint16_t i = 0; i + 3 < n; ++i)
    if (p[i] == 0xA7 && p[i + 1] == 0xA8 && p[i + 2] == 'A' && p[i + 3] == 'F') found = true;
  TEST_ASSERT_TRUE_MESSAGE(found, "showMenu carries A7 A8 'AF' raw in row 1");
}


// Reassembles the next transfer on `id`, skipping other ids (they stay consumed).
uint16_t takeTransfer(LoopbackLink<256>& link, uint32_t id, uint8_t* out, uint16_t cap) {
  Frame f;
  uint16_t want = 0, got = 0;
  bool first = true;
  while (link.takeSent(f)) {
    if (f.id != id) continue;
    if (first) {
      want = static_cast<uint16_t>(((f.data[0] & 0x0F) << 8) | f.data[1]);
      for (uint8_t i = 2; i < 8 && got < want && got < cap; ++i) out[got++] = f.data[i];
      first = false;
      continue;
    }
    for (uint8_t i = 1; i < 8 && got < want && got < cap; ++i) out[got++] = f.data[i];
    if (got >= want) break;
  }
  return got;
}

#if AFFA_ENABLE_NAV
void test_showTextBesidePicture_is_the_firmwares_box_then_picture(void) {
  Rig r;
  r.up();
  uint8_t img[carminat::kNavBitmapBytes] = {0};
  img[0] = 0x80;
  ASSERT_RESULT(Ok, r.d.showTextBesidePicture("ROUTE", " CALCULATED", nullptr, img));
  pumpUntilIdle(r.d);

  // [FW FUN_090f76d8 + FUN_090f764c] the box: 0x69 bytes, rows centred in 17, each ended by 0D.
  uint8_t want[carminat::kFullscreenLength] = {0x21, 0x05, 0xFF, 0x50, 0x90, 0x49};
  const char rows[] = "      ROUTE\r   CALCULATED\r        \r";   // empty: 8 spaces, as navi start L77
  std::memcpy(want + 32, rows, sizeof(rows) - 1);
  uint8_t box[200];
  TEST_ASSERT_EQUAL_UINT16(carminat::kFullscreenLength,
                           takeTransfer(r.link, carminat::kIdSetText, box, sizeof(box)));
  TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(want, box, sizeof(want), "box beside the picture [FW]");

  // then the picture, layout 0x10, picture only.
  uint8_t pic[400];
  TEST_ASSERT_EQUAL_UINT16(302, takeTransfer(r.link, carminat::kIdNav, pic, sizeof(pic)));
  const uint8_t head[] = {0x21, 0x0B, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x30, 0x30};
  TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(head, pic, sizeof(head), "picture layout 0x10 [FW]");
  TEST_ASSERT_EQUAL_HEX8(0x80, pic[14]);
}

void test_showTextBesidePicture_refuses_a_row_past_17(void) {
  Rig r;
  r.up();
  uint8_t img[carminat::kNavBitmapBytes] = {0};
  ASSERT_RESULT(BadArgument, r.d.showTextBesidePicture("123456789012345678", nullptr, nullptr, img));
  ASSERT_RESULT(Ok, r.d.showTextBesidePicture("12345678901234567", "A", "B", img, false));
  drain(r.link);
}
#endif


void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_setTime_is_one_frame_and_rejects_a_short_string);
  RUN_TEST(test_setPower_declares_0x03_for_four_bytes);
  RUN_TEST(test_highlightItem_is_one_frame_per_row);
  RUN_TEST(test_showPopupText_is_capture_verbatim);
  RUN_TEST(test_fullscreen_geometry_is_22_columns);
  RUN_TEST(test_menu_geometry_is_a_26_header_over_20_rows);
  RUN_TEST(test_showInfoPopup_is_three_messages_space_padded);
  RUN_TEST(test_showInfoMenu_default_cells_is_the_oem_8_cell_frame);
  RUN_TEST(test_showInfoMenu_cells_9_to_16_declare_3_plus_n);
  RUN_TEST(test_showInfoMenu_refuses_a_cell_count_out_of_range);
  RUN_TEST(test_showInfoRow_is_one_of_the_menus_rows);
  RUN_TEST(test_info_geometry_reports_8_cells);
  RUN_TEST(test_setMenuRow_is_the_highlight_with_the_row_text);
  RUN_TEST(test_moveSpellerCursor_is_29_03);
  RUN_TEST(test_showSpeller_lays_out_the_firmware_fields);
  RUN_TEST(test_panel_glyphs_survive_every_builder);
#if AFFA_ENABLE_NAV
  RUN_TEST(test_showTextBesidePicture_is_the_firmwares_box_then_picture);
  RUN_TEST(test_showTextBesidePicture_refuses_a_row_past_17);
#endif
#if AFFA_ENABLE_NAV
  RUN_TEST(test_showNavStreet_empty_is_capture_verbatim);
  RUN_TEST(test_showNavStreet_puts_the_street_after_the_field);
  RUN_TEST(test_showNavStreet_takes_a_long_street_and_any_prefix);
  RUN_TEST(test_showNavStreet_limits);
  RUN_TEST(test_showNavStreet_keeps_the_2_0_form);
  RUN_TEST(test_updateNavPicture_is_29_0B_and_the_fields);
  RUN_TEST(test_nav_header_fields_follow_the_firmware);
  RUN_TEST(test_showNavPicture_guidance_head_is_capture_verbatim);
#endif
  return UNITY_END();
}
