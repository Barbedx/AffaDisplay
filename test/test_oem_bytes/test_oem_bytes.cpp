// Every builder that docs/oem-audit.md (MegaOpen, 2026-12-13, section 2) found sending
// bytes the OEM never sends, against the OEM's own frames: the payloads below are copied
// from the 24 OEM CSVs (`re\captures`, the radio's 0x151 reassembled; the line is the CSV's
// first frame, header = line 1). Where no capture holds the frame, the vector is the
// Carminat image's (`RENAULT_SH1_6.0.4.img`), and the function is named.
//
// The radio pads with 00 and never sends past the declared length; oemFrames() builds the
// ISO-TP frames that way, so "frames equal" is "bytes equal the OEM's", padding included.

#include "../affa_test_support.h"

#include "carminat/CarminatDisplay.h"
#include "carminat/CarminatConstants.h"

using namespace affa;
using affatest::drain;
using affatest::expectFrames;
using affatest::pumpUntilIdle;

namespace {

// --- OEM payloads -----------------------------------------------------------------------

// `MENU SAVED DEST MEMORIES 3 ITEMS SWITCH DOWN UP.csv` L2: the two-row list, selection on
// the top row. [35] = 01, [62] = 00.
const uint8_t kOemDestMemory[] = {
    0x21, 0x01, 0x7E, 0x80, 0x00, 0x00, 0x82, 0xFF, 0x0B, 0x44, 0x65, 0x73, 0x74, 0x2E, 0x20, 0x6D,
    0x65, 0x6D, 0x6F, 0x72, 0x79, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x7E, 0x46, 0x46, 0x46, 0x46, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7F,
    0x47, 0x52, 0x4F, 0x53, 0x53, 0x2D, 0x5A, 0x49, 0x4D, 0x4D, 0x45, 0x52, 0x4E, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// `setTime - after comfire.csv` L71: the 4-item Settings list, item 0 selected.
const uint8_t kOemSettings[] = {
    0x21, 0x01, 0x00, 0x47, 0x01, 0x00, 0x84, 0xFF, 0x03, 0x53, 0x65, 0x74, 0x74, 0x69, 0x6E, 0x67,
    0x73, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x54, 0x69, 0x6D, 0x65, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x56, 0x6F, 0x69, 0x63, 0x65, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x4D, 0x65, 0x61, 0x73, 0x75,
    0x72, 0x69, 0x6E, 0x67, 0x20, 0x75, 0x6E, 0x69, 0x74, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x42, 0x61, 0x63, 0x6B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// `mENU NAVIGATION MAIN SCREEN AFTER BACK.csv` L8: the 6-item Navigation list, item 1.
const uint8_t kOemNavigation[] = {
    0x21, 0x01, 0x01, 0x3D, 0x14, 0x00, 0x86, 0xFF, 0x03, 0x4E, 0x61, 0x76, 0x69, 0x67, 0x61, 0x74,
    0x69, 0x6F, 0x6E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x44, 0x65, 0x73, 0x74, 0x69, 0x6E, 0x61, 0x74, 0x69, 0x6F, 0x6E,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x44, 0x65, 0x73, 0x74, 0x2E, 0x20, 0x6D, 0x65, 0x6D, 0x6F, 0x72, 0x79, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x4C, 0x61, 0x73, 0x74, 0x20,
    0x64, 0x65, 0x73, 0x74, 0x69, 0x6E, 0x61, 0x74, 0x69, 0x6F, 0x6E, 0x73, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x50, 0x2E, 0x4F, 0x2E, 0x49, 0x2E, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x04, 0x52, 0x6F, 0x75, 0x74, 0x65, 0x20, 0x73, 0x65, 0x74, 0x74, 0x69, 0x6E, 0x67, 0x73, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x42, 0x61, 0x63, 0x6B,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// `setTime - after comfire.csv` L24: the box with no button, three centred rows.
const uint8_t kOemNewTime[] = {
    0x21, 0x05, 0xFF, 0x00, 0x00, 0x49, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x20, 0x20, 0x4E, 0x65, 0x77, 0x20, 0x74, 0x69, 0x6D, 0x65, 0x20, 0x73, 0x65, 0x74, 0x74, 0x69,
    0x6E, 0x67, 0x73, 0x0D, 0x20, 0x20, 0x61, 0x72, 0x65, 0x20, 0x6E, 0x6F, 0x77, 0x20, 0x65, 0x66,
    0x66, 0x65, 0x63, 0x74, 0x69, 0x76, 0x65, 0x0D, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// `AVAILABLE SPACE BIG SCREEN ONE CONFIRM.csv` L16: one button, OK.
const uint8_t kOemAvailable[] = {
    0x21, 0x05, 0x00, 0x00, 0x01, 0x49, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x4F, 0x4B, 0x00, 0x00, 0x00, 0x00, 0x20, 0x20, 0x20, 0x20, 0x20, 0x4F, 0x63, 0x63, 0x75, 0x70,
    0x69, 0x65, 0x64, 0x3A, 0x20, 0x33, 0x0D, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x41, 0x76, 0x61,
    0x69, 0x6C, 0x2E, 0x3A, 0x20, 0x34, 0x37, 0x0D, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// `CONFIRM SCREEN NO.csv` L8: Yes / No, No selected.
const uint8_t kOemDeleteDest[] = {
    0x21, 0x05, 0x01, 0x00, 0x02, 0x49, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x59, 0x65, 0x73, 0x00, 0x00, 0x00, 0x4E, 0x6F, 0x00, 0x00, 0x00, 0x00, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x44, 0x65, 0x6C, 0x65, 0x74, 0x65, 0x0D, 0x20, 0x64, 0x65, 0x73, 0x74,
    0x69, 0x6E, 0x61, 0x74, 0x69, 0x6F, 0x6E, 0x20, 0x6D, 0x65, 0x6D, 0x6F, 0x72, 0x79, 0x3F, 0x0D,
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x0D, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00,
};

// `navi start.csv` L111: the street frame off road.
const uint8_t kOemStreetEmpty[] = {
    0xB3, 0x52, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00,
};

// `AUX EXPERT MENU.csv` L64: the text frame, 8 space-padded cells.
const uint8_t kOemText531[] = {0x77, 0x15, 0x55, 0xFF, 0x60, 0x01,
                               'M', ' ', ' ', '5', '3', '1', ' ', ' '};
// `aux - aux switch source.csv` L56.
const uint8_t kOemTextAux[] = {0x77, 0x55, 0x55, 0xFF, 0x60, 0x01,
                               'A', 'U', 'X', ' ', ' ', ' ', ' ', ' '};
// `CONNECT DISPLAY TO CAN.csv` L23: the close.
const uint8_t kOemClose[] = {0x54, 0x03};

// --- ISO-TP, the radio's way ------------------------------------------------------------

size_t oemFrames(uint32_t id, const uint8_t* p, uint16_t n, Frame* out, size_t cap) {
  size_t k = 0;
  auto frame = [&]() -> Frame& {
    TEST_ASSERT_TRUE_MESSAGE(k < cap, "oemFrames: too many frames");
    Frame& f = out[k++];
    f = Frame{};
    f.id = id;
    f.len = 8;
    return f;
  };
  if (n <= 7) {
    Frame& f = frame();
    f.data[0] = static_cast<uint8_t>(n);
    std::memcpy(f.data + 1, p, n);
    return k;
  }
  Frame& ff = frame();
  ff.data[0] = static_cast<uint8_t>(0x10 | (n >> 8));
  ff.data[1] = static_cast<uint8_t>(n & 0xFF);
  std::memcpy(ff.data + 2, p, 6);
  uint16_t at = 6;
  uint8_t sn = 1;
  while (at < n) {
    Frame& cf = frame();
    cf.data[0] = static_cast<uint8_t>(0x20 | (sn & 0x0F));
    const uint16_t take = (n - at) < 7 ? (n - at) : 7;
    std::memcpy(cf.data + 1, p + at, take);
    at = static_cast<uint16_t>(at + take);
    ++sn;
  }
  return k;
}

struct Rig {
  LoopbackLink<256> link;
  affatest::FakeClock clk;
  CarminatDisplay d;

  Rig() : d(link, clk) {}

  void up() {
    d.begin();
    d.setSelfAck(true);
    affatest::completeCarminatAuth(d, link, clk);
    TEST_ASSERT_TRUE(d.synced());
    ASSERT_RESULT(Ok, d.setPower(true));
    affatest::settleCarminatRegistration(d, clk);
    pumpUntilIdle(d);
    TEST_ASSERT_TRUE_MESSAGE(d.registered(), "FUNCSREG must latch first");
    drain(link);
  }

  // A panel that DONEs at the declared length: `partials` PARTIALs, then DONE.
  void hardwareAck(uint16_t partials) {
    d.setSelfAck(false);
    link.setAutoAck(true);
    link.setAutoAckPartials(partials);
  }

  void expectOem(uint32_t id, const uint8_t* p, uint16_t n, const char* what) {
    pumpUntilIdle(d);
    Frame want[48];
    const size_t k = oemFrames(id, p, n, want, 48);
    expectFrames(link, want, k, what);
  }
};

}  // namespace

// --- 1, 2: the lists ([35], [62]) -------------------------------------------------------

void test_two_row_menu_is_the_oem_frame(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showMenu("Dest. memory", "FFFF", "GROSS-ZIMMERN", carminat::kScrollDown));
  r.expectOem(carminat::kIdSetText, kOemDestMemory, sizeof(kOemDestMemory),
              "showMenu = DEST MEMORIES L2 (self-ACK)");
}

void test_two_row_menu_is_13_frames_under_a_panel_too(void) {
  Rig r;
  r.up();
  r.hardwareAck(12);
  ASSERT_RESULT(Ok, r.d.showMenu("Dest. memory", "FFFF", "GROSS-ZIMMERN", carminat::kScrollDown));
  r.expectOem(carminat::kIdSetText, kOemDestMemory, sizeof(kOemDestMemory),
              "showMenu = DEST MEMORIES L2 (panel ACK)");
  ASSERT_RESULT(Ok, r.d.lastResult());
}

void test_n_list_settings_is_the_oem_frame(void) {
  Rig r;
  r.up();
  const char* items[] = {"Time", "Voice", "Measuring unit", "Back"};
  ASSERT_RESULT(Ok, r.d.showMenuN("Settings", items, 4, 0, carminat::kScrollBoth,
                                  carminat::kMenuIconOemSet, CarminatDisplay::menuThumb(0, 4)));
  r.expectOem(carminat::kIdSetText, kOemSettings, sizeof(kOemSettings), "showMenuN = Settings L71");
}

void test_n_list_navigation_is_the_oem_frame(void) {
  Rig r;
  r.up();
  const char* items[] = {"Destination", "Dest. memory", "Last destinations", "P.O.I.",
                         "Route settings", "Back"};
  ASSERT_RESULT(Ok, r.d.showMenuN("Navigation", items, 6, 1, carminat::kScrollBoth,
                                  carminat::kMenuIconOemNav, CarminatDisplay::menuThumb(1, 6)));
  r.expectOem(carminat::kIdSetText, kOemNavigation, sizeof(kOemNavigation),
              "showMenuN = Navigation L8");
}

// [FW FUN_090fa19e] [35] is 0 only with the selection on the last item.
void test_n_list_flag_35_is_zero_on_the_last_item(void) {
  Rig r;
  r.up();
  const char* items[] = {"Time", "Voice", "Measuring unit", "Back"};
  uint8_t want[sizeof(kOemSettings)];
  std::memcpy(want, kOemSettings, sizeof(want));
  want[2] = 3;                                      // selected
  want[4] = CarminatDisplay::menuThumb(3, 4);       // 100
  want[35] = 0x00;
  ASSERT_RESULT(Ok, r.d.showMenuN("Settings", items, 4, 3, carminat::kScrollBoth,
                                  carminat::kMenuIconOemSet, CarminatDisplay::menuThumb(3, 4)));
  r.expectOem(carminat::kIdSetText, want, sizeof(want), "showMenuN, last item: [35] = 00");
}

// --- 7: selectMenuItem ------------------------------------------------------------------

// [FW FUN_090fa13e + FUN_090fa094] `29 01 <index> <glyph> <thumb>`, five bytes.
void test_selectMenuItem_is_the_firmwares_five_bytes(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.selectMenuItem(1, carminat::kMenuIconOemNav, CarminatDisplay::menuThumb(1, 6)));
  const uint8_t want[] = {0x29, 0x01, 0x01, 0x3D, 0x14};
  r.expectOem(carminat::kIdSetText, want, sizeof(want), "selectMenuItem = 05 29 01 01 3D 14");
  TEST_ASSERT_EQUAL_UINT8(0x01, CarminatDisplay::menuThumb(0, 4));   // [CAP] Settings
  TEST_ASSERT_EQUAL_UINT8(0x14, CarminatDisplay::menuThumb(1, 6));   // [CAP] Navigation
}

// --- 8: the arrow byte ------------------------------------------------------------------

// [FW FUN_090fb424] 03, | 04, | 08: "no arrows" is 0F; 00 is not a firmware byte.
void test_no_arrows_is_0F(void) {
  TEST_ASSERT_EQUAL_HEX8(0x0F, carminat::kScrollNone);
  TEST_ASSERT_EQUAL_HEX8(0x03 | 0x04, carminat::kScrollUp);
  TEST_ASSERT_EQUAL_HEX8(0x03 | 0x08, carminat::kScrollDown);
  TEST_ASSERT_EQUAL_HEX8(0x03, carminat::kScrollBoth);
  Rig r;
  r.up();
  uint8_t want[sizeof(kOemDestMemory)];
  std::memcpy(want, kOemDestMemory, sizeof(want));
  want[8] = 0x0F;
  ASSERT_RESULT(Ok, r.d.showMenu("Dest. memory", "FFFF", "GROSS-ZIMMERN", carminat::kScrollNone));
  r.expectOem(carminat::kIdSetText, want, sizeof(want), "showMenu, no arrows: [8] = 0F");
}

// --- 3: the popup -----------------------------------------------------------------------

// No `74` in any OEM capture: refused, nothing on the wire. The close stays (OEM bytes).
void test_popup_is_off_and_the_close_is_the_oem_frame(void) {
  Rig r;
  r.up();
  TEST_ASSERT_FALSE(r.d.supports(Feature::Popup));
  ASSERT_RESULT(NotSupported, r.d.showPopupText("VOL 28", 0x09, 0xFF, 0x60));
  pumpUntilIdle(r.d);
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, r.link.sentCount(), "a refused popup sends nothing");
  ASSERT_RESULT(Ok, r.d.hidePopup());
  r.expectOem(carminat::kIdSetText, kOemClose, sizeof(kOemClose), "hidePopup = 02 54 03");
}

// --- 9: the boxes -----------------------------------------------------------------------

void test_fullscreen_is_the_oem_box(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showFullscreenText("New time settings", "are now effective", ""));
  r.expectOem(carminat::kIdSetText, kOemNewTime, sizeof(kOemNewTime), "fullscreen = setTime L24");
}

void test_one_button_box_is_the_oem_box(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showConfirmBox("OK", "Occupied: 3", "Avail.: 47"));
  r.expectOem(carminat::kIdSetText, kOemAvailable, sizeof(kOemAvailable),
              "showConfirmBox = AVAILABLE SPACE L16");
}

void test_two_button_box_is_the_oem_box(void) {
  Rig r;
  r.up();
  const char* labels[] = {"Yes", "No"};
  ASSERT_RESULT(Ok, r.d.showMessageBox("Delete", "destination memory?", labels, 2, 1));
  r.expectOem(carminat::kIdSetText, kOemDeleteDest, sizeof(kOemDeleteDest),
              "showMessageBox = CONFIRM SCREEN NO L8");
}

// [FW FUN_090f76d8] each row is cut at 22, leading spaces dropped before centring.
void test_box_rows_are_cut_at_22(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showFullscreenText("ABCDEFGHIJKLMNOPQRSTUVWXYZ", "   are now effective", nullptr));
  uint8_t want[sizeof(kOemNewTime)];
  std::memcpy(want, kOemNewTime, sizeof(want));
  std::memset(want + 32, 0, sizeof(want) - 32);
  const char rows[] = "ABCDEFGHIJKLMNOPQRSTUV\r  are now effective\r           \r";
  std::memcpy(want + 32, rows, sizeof(rows) - 1);
  r.expectOem(carminat::kIdSetText, want, sizeof(want), "fullscreen, a row past 22");
}

// --- 10: setText ------------------------------------------------------------------------

void test_setText_is_the_oem_77_frame(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.setTextStyled("M  531", 0x15, 0xFF, 0x60, 0x55));
  r.expectOem(carminat::kIdSetText, kOemText531, sizeof(kOemText531), "setTextStyled = AUX EXPERT L64");
  ASSERT_RESULT(Ok, r.d.setText("AUX"));
  r.expectOem(carminat::kIdSetText, kOemTextAux, sizeof(kOemTextAux), "setText = aux switch L56");
  ASSERT_RESULT(Ok, r.d.setText("AUXILIARY"));                     // cut at 8
  uint8_t cut[sizeof(kOemTextAux)];
  std::memcpy(cut, kOemTextAux, sizeof(cut));
  std::memcpy(cut + 6, "AUXILIAR", 8);
  r.expectOem(carminat::kIdSetText, cut, sizeof(cut), "setText cuts at 8");
}

// --- 6: the street ----------------------------------------------------------------------

void test_street_off_road_is_the_oem_frame(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showNavStreet(nullptr));
  r.expectOem(carminat::kIdSetText, kOemStreetEmpty, sizeof(kOemStreetEmpty), "street = navi start L111");
}

// [FW FUN_090f72ae] the field is `3E 00` or empty; 15 characters, 14 after ">".
void test_street_is_the_firmwares_form_only(void) {
  Rig r;
  r.up();
  ASSERT_RESULT(Ok, r.d.showNavStreet("LITOMSKA, ULIC", true));
  uint8_t want[2 + 15 + 14 + 1] = {0xB3, 0x52, 0x3E};
  std::memcpy(want + 17, "LITOMSKA, ULIC", 14);
  r.expectOem(carminat::kIdSetText, want, sizeof(want), "street, current");
  ASSERT_RESULT(Ok, r.d.showNavStreet("LITOMSKA, ULICA"));                     // 15
  pumpUntilIdle(r.d);
  drain(r.link);
  ASSERT_RESULT(BadArgument, r.d.showNavStreet("LITOMSKA, ULICA", true));     // 15 after ">"
  ASSERT_RESULT(BadArgument, r.d.showNavStreet("LITOMSKA, ULICA1"));          // 16
  ASSERT_RESULT(BadArgument, r.d.showNavStreet("REPUBLIQUE PLACE DE LA"));    // the photo's 22
  pumpUntilIdle(r.d);
  TEST_ASSERT_EQUAL_UINT32(0, r.link.sentCount());
}

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_two_row_menu_is_the_oem_frame);
  RUN_TEST(test_two_row_menu_is_13_frames_under_a_panel_too);
  RUN_TEST(test_n_list_settings_is_the_oem_frame);
  RUN_TEST(test_n_list_navigation_is_the_oem_frame);
  RUN_TEST(test_n_list_flag_35_is_zero_on_the_last_item);
  RUN_TEST(test_selectMenuItem_is_the_firmwares_five_bytes);
  RUN_TEST(test_no_arrows_is_0F);
  RUN_TEST(test_popup_is_off_and_the_close_is_the_oem_frame);
  RUN_TEST(test_fullscreen_is_the_oem_box);
  RUN_TEST(test_one_button_box_is_the_oem_box);
  RUN_TEST(test_two_button_box_is_the_oem_box);
  RUN_TEST(test_box_rows_are_cut_at_22);
  RUN_TEST(test_setText_is_the_oem_77_frame);
  RUN_TEST(test_street_off_road_is_the_oem_frame);
  RUN_TEST(test_street_is_the_firmwares_form_only);
  return UNITY_END();
}
