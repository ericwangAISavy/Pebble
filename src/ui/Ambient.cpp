#include "Ambient.h"

#include <algorithm>
#include <cmath>

#include "Theme.h"

namespace pebble {

namespace {

constexpr float kPi = 3.14159265f;

float ToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float ToGamma(float c) { return c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f; }

struct Lin {
  float r, g, b;
};
Lin LinFromRgb(uint32_t rgb) {
  return {ToLinear(((rgb >> 16) & 0xFF) / 255.f), ToLinear(((rgb >> 8) & 0xFF) / 255.f), ToLinear((rgb & 0xFF) / 255.f)};
}
Oklab LabFromLin(Lin c) {
  const float l = std::cbrt(0.4122214708f * c.r + 0.5363325363f * c.g + 0.0514459929f * c.b);
  const float m = std::cbrt(0.2119034982f * c.r + 0.6806995451f * c.g + 0.1073969566f * c.b);
  const float s = std::cbrt(0.0883024619f * c.r + 0.2817188376f * c.g + 0.6299787005f * c.b);
  return {0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s,
          1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
          0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s};
}
Lin LinFromLab(Oklab c) {
  const float l = std::pow(c.L + 0.3963377774f * c.a + 0.2158037573f * c.b, 3.f);
  const float m = std::pow(c.L - 0.1055613458f * c.a - 0.0638541728f * c.b, 3.f);
  const float s = std::pow(c.L - 0.0894841775f * c.a - 1.2914855480f * c.b, 3.f);
  return {4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s,
          -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s,
          -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s};
}
bool InGamut(Lin c) {
  const float e = 0.0005f;
  return c.r >= -e && c.r <= 1 + e && c.g >= -e && c.g <= 1 + e && c.b >= -e && c.b <= 1 + e;
}
float Luminance(uint32_t rgb) {
  const Lin c = LinFromRgb(rgb);
  return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}
float Smooth(float e0, float e1, float x) {
  const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
  return t * t * (3 - 2 * t);
}
Oklab Lch(float L, float C, float h) { return {L, C * std::cos(h), C * std::sin(h)}; }
float HueOf(Oklab c) { return std::atan2(c.b, c.a); }
float ChromaOf(Oklab c) { return std::hypot(c.a, c.b); }

// A surface colour: the default's lightness, its own faint blue replaced by a faint tint of the
// surroundings (strength 0..1), slightly lighter on bright backgrounds so it isn't a hole in them.
uint32_t Tint(uint32_t base, float hue, float strength, float chroma, float lift) {
  Oklab c = ToOklab(base);
  const Oklab t = Lch(c.L, chroma, hue);
  c.a += (t.a - c.a) * strength;
  c.b += (t.b - c.b) * strength;
  c.L += lift;
  return FromOklab(c);
}

}  // namespace

Oklab ToOklab(uint32_t rgb) { return LabFromLin(LinFromRgb(rgb)); }

uint32_t FromOklab(Oklab c) {
  c.L = std::clamp(c.L, 0.f, 1.f);
  Lin l = LinFromLab(c);
  for (int i = 0; i < 24 && !InGamut(l); ++i) {  // keep lightness and hue, give up chroma
    c.a *= 0.9f;
    c.b *= 0.9f;
    l = LinFromLab(c);
  }
  auto ch = [](float v) {
    return static_cast<uint32_t>(std::lround(std::clamp(ToGamma(std::clamp(v, 0.f, 1.f)), 0.f, 1.f) * 255.f));
  };
  return (ch(l.r) << 16) | (ch(l.g) << 8) | ch(l.b);
}

float Contrast(uint32_t fg, uint32_t bg) {
  const float a = Luminance(fg) + 0.05f, b = Luminance(bg) + 0.05f;
  return std::max(a, b) / std::min(a, b);
}

float HueDistance(float h1, float h2) {
  float d = std::fmod(std::abs(h1 - h2), 2 * kPi);
  return d > kPi ? 2 * kPi - d : d;
}

Ambience Analyze(const uint32_t* px, int n) {
  Ambience out;
  if (!px || n <= 0) return out;
  double L = 0, a = 0, b = 0;
  for (int i = 0; i < n; ++i) {
    const Oklab c = ToOklab(px[i] & 0xFFFFFF);
    L += c.L;
    a += c.a;  // summing a,b weights each pixel's hue by how coloured it is; greys cancel out
    b += c.b;
  }
  out.valid = true;
  out.L = static_cast<float>(L / n);
  const float ma = static_cast<float>(a / n), mb = static_cast<float>(b / n);
  out.chroma = std::hypot(ma, mb);
  out.hue = std::atan2(mb, ma);
  return out;
}

Palette DefaultPalette() {
  using namespace theme::base;
  return {Surface, SurfaceTop, Disc, Card, CardEdge, Field, Cyan, CyanDeep, 0.f};
}

Palette AmbientPalette(const Ambience& amb) {
  Palette p = DefaultPalette();
  if (!amb.valid) return p;
  // How much colour there is to respond to: greys and near-greys leave Pebble's own look.
  const float s = Smooth(0.010f, 0.065f, amb.chroma);
  p.bgLight = Smooth(0.45f, 0.85f, amb.L);
  const float lift = 0.02f * p.bgLight;  // only the main glass, so text contrast holds

  // Accent: the surroundings' hue at Pebble's own lightness and chroma (so it reads the same on the
  // glass), never near the warm overdue tone, which must stay distinct.
  const Oklab def = ToOklab(theme::base::Cyan), deep = ToOklab(theme::base::CyanDeep);
  float hue = amb.hue;
  const float warn = HueOf(ToOklab(theme::Overdue)), keepOut = 0.75f;  // ~43 degrees each side
  if (HueDistance(hue, warn) < keepOut) {
    const float side = std::sin(hue - warn) >= 0 ? 1.f : -1.f;
    hue = warn + side * keepOut;
  }
  // Ease from Pebble's cyan toward that hue as the surroundings get more colourful (short way round).
  float d = std::remainder(hue - HueOf(def), 2 * kPi);
  const float h = HueOf(def) + d * s;
  p.accent = FromOklab(Lch(def.L, ChromaOf(def), h));
  p.accentDeep = FromOklab(Lch(deep.L, ChromaOf(deep), h - 0.12f));

  // Glass: a faint tint of the surroundings.
  using namespace theme::base;
  const float ts = s;
  p.surface = Tint(Surface, amb.hue, ts, 0.032f, lift);
  p.surfaceTop = Tint(SurfaceTop, amb.hue, ts, 0.037f, lift);
  p.disc = Tint(Disc, amb.hue, ts, 0.026f, 0);
  p.card = Tint(Card, amb.hue, ts, 0.036f, 0);
  p.cardEdge = Tint(CardEdge, h, ts, 0.055f, 0);
  p.field = Tint(Field, amb.hue, ts, 0.034f, 0);
  return p;
}

Palette Mix(const Palette& f, const Palette& t, float k) {
  auto mix = [&](uint32_t a, uint32_t b) {
    if (a == b) return a;
    const Oklab x = ToOklab(a), y = ToOklab(b);
    return FromOklab({x.L + (y.L - x.L) * k, x.a + (y.a - x.a) * k, x.b + (y.b - x.b) * k});
  };
  Palette p;
  p.surface = mix(f.surface, t.surface);
  p.surfaceTop = mix(f.surfaceTop, t.surfaceTop);
  p.disc = mix(f.disc, t.disc);
  p.card = mix(f.card, t.card);
  p.cardEdge = mix(f.cardEdge, t.cardEdge);
  p.field = mix(f.field, t.field);
  p.accent = mix(f.accent, t.accent);
  p.accentDeep = mix(f.accentDeep, t.accentDeep);
  p.bgLight = f.bgLight + (t.bgLight - f.bgLight) * k;
  return p;
}

float Difference(const Palette& p, const Palette& q) {
  auto d = [](uint32_t a, uint32_t b) {
    const Oklab x = ToOklab(a), y = ToOklab(b);
    return std::sqrt((x.L - y.L) * (x.L - y.L) + (x.a - y.a) * (x.a - y.a) + (x.b - y.b) * (x.b - y.b));
  };
  float m = std::abs(p.bgLight - q.bgLight) * 0.05f;
  for (auto [a, b] : {std::pair{p.surface, q.surface}, {p.surfaceTop, q.surfaceTop}, {p.accent, q.accent},
                      {p.card, q.card}, {p.cardEdge, q.cardEdge}, {p.field, q.field}})
    m = std::max(m, d(a, b));
  return m;
}

}  // namespace pebble
