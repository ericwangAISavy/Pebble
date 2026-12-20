#include "Layout.h"

#include <algorithm>

namespace pebble {

RectI ClampRect(RectI r, const RectI& work, int margin) {
  const int w = r.W(), h = r.H();
  const int minX = work.l + margin, maxX = work.r - margin - w;
  const int minY = work.t + margin, maxY = work.b - margin - h;
  int x = r.l, y = r.t;
  x = maxX < minX ? minX : std::clamp(x, minX, maxX);
  y = maxY < minY ? minY : std::clamp(y, minY, maxY);
  return {x, y, x + w, y + h};
}

RectI PlaceSurface(const Anchor& a, int w, int h, const RectI& work, int margin) {
  const int l = a.h == HAlign::Right ? a.x - w : a.x;
  const int t = a.v == VAlign::Top ? a.y : a.y - h;
  return ClampRect({l, t, l + w, t + h}, work, margin);
}

Anchor AnchorFromRect(const RectI& r, const RectI& work) {
  Anchor a;
  const int cx = (r.l + r.r) / 2, cy = (r.t + r.b) / 2;
  a.h = cx >= (work.l + work.r) / 2 ? HAlign::Right : HAlign::Left;
  a.v = cy >= (work.t + work.b) / 2 ? VAlign::Bottom : VAlign::Top;
  a.x = a.h == HAlign::Right ? r.r : r.l;
  a.y = a.v == VAlign::Top ? r.t : r.b;
  return a;
}

Anchor ClampAnchor(Anchor a, const RectI& work, int margin) {
  a.x = std::clamp(a.x, work.l + margin, std::max(work.l + margin, work.r - margin));
  a.y = std::clamp(a.y, work.t + margin, std::max(work.t + margin, work.b - margin));
  return a;
}

Anchor DefaultAnchor(const RectI& work, int margin) {
  return {work.r - margin, work.t + margin, HAlign::Right, VAlign::Top};
}

RectI PlaceDocked(const Anchor& a, int w, int h, const RectI& work, int marginY) {
  const int l = a.h == HAlign::Right ? work.r - w : work.l;
  int t = a.v == VAlign::Top ? a.y : a.y - h;
  const int minY = work.t + marginY, maxY = work.b - marginY - h;
  t = maxY < minY ? minY : std::clamp(t, minY, maxY);
  return {l, t, l + w, t + h};
}

Anchor DockFromStrip(const RectI& strip, const RectI& work) {
  Anchor a;
  const int cx = (strip.l + strip.r) / 2, cy = (strip.t + strip.b) / 2;
  a.h = cx >= (work.l + work.r) / 2 ? HAlign::Right : HAlign::Left;
  a.v = cy < (work.t + work.b) / 2 ? VAlign::Top : VAlign::Bottom;
  a.x = a.h == HAlign::Right ? work.r - 1 : work.l;
  a.y = a.v == VAlign::Top ? strip.t : strip.b;
  return a;
}

Anchor DefaultDock(const RectI& work, int margin) {
  return {work.r - 1, work.t + margin * 5, HAlign::Right, VAlign::Top};
}

int DockRoom(const Anchor& a, const RectI& work, int marginY) {
  return a.v == VAlign::Top ? work.b - marginY - a.y : a.y - (work.t + marginY);
}

CapsuleFit FitCapsule(float fixedW, float titleW, float progressW, float minW, float maxW) {
  CapsuleFit f;
  if (fixedW + titleW + progressW <= maxW) {
    f.width = std::max(minW, fixedW + titleW + progressW);
    f.showProgress = progressW > 0;
    f.titleSpace = f.width - fixedW - progressW;
  } else if (fixedW + titleW <= maxW) {
    f.width = std::max(minW, fixedW + titleW);
    f.showProgress = false;
    f.titleSpace = f.width - fixedW;
  } else {
    f.width = maxW;
    f.showProgress = false;
    f.truncateTitle = true;
    f.titleSpace = std::max(0.f, maxW - fixedW);
  }
  return f;
}

}  // namespace pebble
