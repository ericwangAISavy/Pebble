#pragma once
// Ambient styling: Pebble reads the colours behind and around it and tunes its own palette to sit
// naturally in that setting: the glass takes a faint tint of the surroundings, the accent turns to a
// hue that belongs there, and the edge and shadow adjust to how light the background is. Text
// contrast is held fixed, so it stays as readable on any background.
// Pure colour maths (no Windows calls), so it can be unit tested.
#include <cstdint>

namespace pebble {

struct Oklab {
  float L = 0, a = 0, b = 0;
};
Oklab ToOklab(uint32_t rgb);
uint32_t FromOklab(Oklab c);  // reduces chroma until the colour fits in sRGB
float Contrast(uint32_t fg, uint32_t bg);  // WCAG contrast ratio, 1..21
float HueDistance(float h1, float h2);     // radians, 0..pi

// What the surroundings look like.
struct Ambience {
  bool valid = false;
  float L = 0.2f;      // average lightness (OKLab L, 0..1)
  float hue = 0;       // dominant hue (radians)
  float chroma = 0;    // how strongly coloured the surroundings are, as a whole (0 = grey)
};
// pixels: 0x00RRGGBB.
Ambience Analyze(const uint32_t* pixels, int count);

struct Palette {
  uint32_t surface, surfaceTop, disc, card, cardEdge, field, accent, accentDeep;
  float bgLight = 0;  // 0 on dark surroundings .. 1 on bright ones (edge and shadow use it)
};
Palette DefaultPalette();
Palette AmbientPalette(const Ambience& a);
Palette Mix(const Palette& from, const Palette& to, float t);  // in OKLab, so tints change evenly
float Difference(const Palette& p, const Palette& q);           // largest OKLab distance of any colour

}  // namespace pebble
