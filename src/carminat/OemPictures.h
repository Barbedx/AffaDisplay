// SPDX-License-Identifier: MIT
#pragma once
// The Carminat navigation image's built-in pictures: 169 bitmaps of 48x48, the `21 0B`
// picture's own format (288 bytes, 1 bpp, MSB first, 6 bytes a row), so any of them, or
// several ORed together, goes straight to CarminatDisplay::showNavPicture().
//
// Read out of RENAULT_SH1_6.0.4.img by tools/extract_oem_pictures.py (OemPicturesData.h is
// its output; the gallery and a JSON catalogue with what each one shows come with it):
//
//   PictureSet::Box    8   traffic-warning signs, the table at 0x090F71EC; the firmware
//                          draws them with the `21 05` box (showTextBesidePicture)
//   PictureSet::Block  161 guidance pictures (turns, forks, U-turns, 24 roundabout exits,
//                          motorway exits, lanes, the flag, 8 compass arrows, 7 text labels)
//                          and small overlays (dots, road segments, edge arrows, bars), back
//                          to back at 0x09133148
//
// THE OEM LAYERS THEM. The decoder (FUN_0912d61c) copies, ORs, XORs or ANDs a stream into
// the bitmap, and a guidance screen is a base with overlays ORed on: the off-road screen in
// `navi start.csv` L207 is Block 96 (a compass arrow) | Block 100 ("OFF ROAD"), byte for
// byte (test_oem_bytes). Which overlays the firmware puts on which base is in its guidance
// code (FUN_0913761a..FUN_0913838a) and not decoded here.
//
// Header-only; the streams (19.6 kB of flash for all 169) are emitted only when used.

#include "../AffaConfig.h"

#if AFFA_PANEL_CARMINAT

#include <cstdint>
#include "CarminatConstants.h"
#include "OemPicturesData.h"

namespace affa {
namespace carminat {

enum class PictureSet : uint8_t { Box, Block };

// FUN_0912d61c's third argument.
enum class Blend : uint8_t { Copy = 0, Or = 1, Xor = 2, And = 3 };

inline constexpr uint8_t kOemBoxPictures   = 8;
inline constexpr uint8_t kOemBlockPictures = 161;

// The ones whose meaning is plain from the bitmap (the rest: the JSON catalogue).
inline constexpr uint8_t kOemBoxTrafficLightOut = 0;
inline constexpr uint8_t kOemBoxDanger          = 1;
inline constexpr uint8_t kOemBoxSlippery        = 2;
inline constexpr uint8_t kOemBoxJam             = 3;
inline constexpr uint8_t kOemBoxRoadworks       = 4;
inline constexpr uint8_t kOemBoxAnimals         = 5;
inline constexpr uint8_t kOemBoxAccident        = 6;
inline constexpr uint8_t kOemBoxPileUp          = 7;

inline constexpr uint8_t kOemForkLeft      = 0;
inline constexpr uint8_t kOemForkRight     = 1;
inline constexpr uint8_t kOemTurnLeft      = 6;
inline constexpr uint8_t kOemTurnRight     = 18;
inline constexpr uint8_t kOemUTurnLeft     = 22;
inline constexpr uint8_t kOemUTurnRight    = 23;
inline constexpr uint8_t kOemKeepRight     = 24;
inline constexpr uint8_t kOemKeepLeft      = 25;
inline constexpr uint8_t kOemRoundaboutFirst = 29;   // 29..52: one picture per exit
inline constexpr uint8_t kOemRoundaboutLast  = 52;
inline constexpr uint8_t kOemStraight      = 82;
inline constexpr uint8_t kOemDestination   = 84;    // the chequered flag
inline constexpr uint8_t kOemCompassFirst  = 89;    // 89..96: eight compass arrows
inline constexpr uint8_t kOemCompassLast   = 96;
inline constexpr uint8_t kOemTextNewRoute  = 97;    // text along the bottom, an overlay
inline constexpr uint8_t kOemTextCalcRoute = 98;
inline constexpr uint8_t kOemTextNoRoute   = 99;
inline constexpr uint8_t kOemTextOffRoad   = 100;
inline constexpr uint8_t kOemTextOffMap    = 101;
inline constexpr uint8_t kOemTextWayRoute  = 102;
inline constexpr uint8_t kOemTextNorth     = 103;

// Decodes picture `n` of `set` into `bmp` (kNavBitmapBytes) with `blend`: Copy replaces
// the bitmap, Or/Xor/And combine with what is there. False for an index out of range.
inline bool oemPicture(PictureSet set, uint8_t n, uint8_t* bmp, Blend blend = Blend::Copy) {
  namespace d = oem_pictures_data;
  const bool box = set == PictureSet::Box;
  if (!bmp || n >= (box ? kOemBoxPictures : kOemBlockPictures)) return false;
  const uint8_t* p = box ? d::kBoxRle + d::kBoxOffsets[n] : d::kBlockRle + d::kBlockOffsets[n];
  // The stream decodes to width, height (0x30 0x30), then the 288 bitmap bytes.
  uint16_t at = 0;
  const auto put = [&](uint8_t v) {
    if (at >= 2 && at < 2 + kNavBitmapBytes) {
      uint8_t& o = bmp[at - 2];
      switch (blend) {
        case Blend::Copy: o = v; break;
        case Blend::Or:   o |= v; break;
        case Blend::Xor:  o ^= v; break;
        case Blend::And:  o &= v; break;
      }
    }
    ++at;
  };
  for (;;) {
    const uint8_t c = *p;
    const uint8_t k = c & 0x7F;
    if (k == 0) break;
    if (c & 0x80) { for (uint8_t i = 0; i < k; ++i) put(p[1]); p += 2; }
    else          { for (uint8_t i = 0; i < k; ++i) put(p[1 + i]); p += 1 + k; }
  }
  return at == 2 + kNavBitmapBytes;
}

}  // namespace carminat
}  // namespace affa

#endif  // AFFA_PANEL_CARMINAT
