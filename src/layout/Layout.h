#pragma once

namespace pebble {

struct RectI {
  int l = 0, t = 0, r = 0, b = 0;
  int W() const { return r - l; }
  int H() const { return b - t; }
  bool Contains(int x, int y) const { return x >= l && x < r && y >= t && y < b; }
  bool operator==(const RectI& o) const { return l == o.l && t == o.t && r == o.r && b == o.b; }
};

enum class HAlign { Left, Right };
enum class VAlign { Top, Bottom };

// The corner of the surface that stays fixed while it changes size.
struct Anchor {
  int x = 0, y = 0;
  HAlign h = HAlign::Right;
  VAlign v = VAlign::Top;
};

RectI ClampRect(RectI r, const RectI& work, int margin);
// Places a w*h surface at the anchor corner, kept inside work (inset by margin).
RectI PlaceSurface(const Anchor& a, int w, int h, const RectI& work, int margin);
// Picks the anchor corner from the quadrant the rect sits in, so growth is inward.
Anchor AnchorFromRect(const RectI& r, const RectI& work);
// Keeps an anchor point inside the work area (used after monitors change).
Anchor ClampAnchor(Anchor a, const RectI& work, int margin);
Anchor DefaultAnchor(const RectI& work, int margin);

// Edge docking: the surface sits flush against the left or right edge of the work area and only its
// vertical position is free. a.y is the strip's top (VAlign::Top: the list opens downward) or its
// bottom (VAlign::Bottom: the list opens upward). a.x is kept on the docked edge.
RectI PlaceDocked(const Anchor& a, int w, int h, const RectI& work, int marginY);
// Where a strip dropped at this rect docks: the nearer side edge, opening toward the roomier half.
Anchor DockFromStrip(const RectI& strip, const RectI& work);
Anchor DefaultDock(const RectI& work, int margin);
// Room for the surface to grow from the strip toward the open side (px).
int DockRoom(const Anchor& a, const RectI& work, int marginY);

struct CapsuleFit {
  float width = 0;
  bool showProgress = true;
  bool truncateTitle = false;
  float titleSpace = 0;
};
// fixedW: everything except title and progress. Hides progress first, then truncates.
CapsuleFit FitCapsule(float fixedW, float titleW, float progressW, float minW, float maxW);

}  // namespace pebble
