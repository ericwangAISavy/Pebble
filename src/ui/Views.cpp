#include "Views.h"

#include <algorithm>
#include <cmath>
#include <functional>

#include "../fixtures/Fixtures.h"
#include "../layout/Layout.h"
#include "../model/Format.h"
#include "Icons.h"
#include "Theme.h"

namespace pebble {

using namespace theme;

namespace {

constexpr float kRowH = 36, kHeaderH = 26, kGroupGap = 8, kDoneH = 40;
// The list's columns: the check's left edge sits under the "T" of Today, then priority, then the title.
constexpr float kCheckX = 28, kCheckR = 8, kPriorityX = 50.5f, kTitleX = 67;
constexpr float kListTop = 46;    // the list starts below "Today ⌄"
constexpr float kFootH = 72;      // the add-task field and its padding
constexpr float kMinListH = 96;   // room for the view menu and the empty state
constexpr float kTextIn = 84;     // capsule text starts this far from the free end (past the ring)
constexpr float kButtonsIn = 94;  // ...and ends this far from the docked edge (+ and mic)
constexpr float kPillFree = 20, kOrbPillFree = 4;
constexpr float kIdentityBox = 30;  // the orb logo's shared optical box (DIP)
constexpr float kBleed = 48;      // bodies run past the docked edge, where the window clips them

void AddHit(ViewCtx& c, D2D1_RECT_F r, Act act, int arg, bool focusable, std::wstring label = {}) {
  c.hits.push_back({r, act, arg, focusable, std::move(label)});
}

bool Hovered(const ViewCtx& c, Act a, int arg = 0) { return c.ui.hoverAct == a && c.ui.hoverArg == arg; }
bool Focused(const ViewCtx& c, Act a, int arg = 0) {
  return c.ui.focusVisible && c.ui.active && !c.ui.fieldFocused && c.ui.focusAct == a && c.ui.focusArg == arg;
}
void FocusRing(ViewCtx& c, D2D1_RECT_F r, float radius) {
  c.g.StrokeRR(R(r.left - 1.5f, r.top - 1.5f, r.right + 1.5f, r.bottom + 1.5f), radius + 1.5f, Accent, 0.95f, 1.5f);
}

// Where things sit on the docked surface. Distances are measured inward from the free end (away
// from the screen edge) or from the docked edge, so one layout serves both sides.
struct Geo {
  bool right = true;
  float W = 0, H = 0;
  float stripTop = 0;  // the capsule strip: at the top, or at the bottom when the list opens upward
  float Sy() const { return stripTop + StripH / 2; }
  float FreeX(float d) const { return right ? d : W - d; }
  float EdgeX(float d) const { return right ? W - d : d; }
  D2D1_RECT_F Span(float dFree, float dEdge, float t, float b) const {
    return right ? R(dFree, t, W - dEdge, b) : R(dEdge, t, W - dFree, b);
  }
  // A box between two distances from the docked edge.
  D2D1_RECT_F FromEdge(float dNear, float dFar, float t, float b) const {
    return right ? R(W - dFar, t, W - dNear, b) : R(dNear, t, dFar, b);
  }
};

// Glass body: soft shadow, navy-graphite fill with a faint lift toward the top, a fine edge that
// turns lavender while capture has the keyboard.
void DrawBody(ViewCtx& c, D2D1_RECT_F r, float radius, float accent, float alpha = 1.f) {
  Gfx& g = c.g;
  if (alpha < 0.01f) return;
  // On bright backgrounds a deeper shadow and a dark hairline keep the glass seated; on dark ones the
  // light rim does that job.
  g.Shadow(r, radius, alpha * (1.f + 0.6f * BgLight));
  ID2D1RenderTarget* rt = g.Rt();
  // Opaque: a translucent fill without blur would let the page behind bleed into the text.
  D2D1_GRADIENT_STOP stops[] = {{0.f, Rgb(SurfaceTop, alpha)}, {1.f, Rgb(Surface, alpha)}};
  ComPtr<ID2D1GradientStopCollection> coll;
  ComPtr<ID2D1LinearGradientBrush> grad;
  if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &coll)) &&
      SUCCEEDED(rt->CreateLinearGradientBrush(
          D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, r.top), D2D1::Point2F(0, std::min(r.bottom, r.top + 90))),
          coll.Get(), &grad)))
    rt->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), grad.Get());
  else
    g.FillRR(r, radius, Surface, alpha);
  const D2D1_RECT_F e = R(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f);
  rt->PushAxisAlignedClip(R(r.left, r.top, r.right, r.top + radius * 0.6f + 2), D2D1_ANTIALIAS_MODE_ALIASED);
  g.StrokeRR(R(r.left + 1, r.top + 1, r.right - 1, r.bottom - 1), radius - 1, White, 0.05f * alpha, 1.f);
  rt->PopAxisAlignedClip();
  if (BgLight > 0.01f)
    g.StrokeRR(R(r.left - 0.5f, r.top - 0.5f, r.right + 0.5f, r.bottom + 0.5f), radius + 0.5f, Black,
               0.28f * BgLight * alpha, 1.f);
  if (accent < 0.999f) g.StrokeRR(e, radius - 0.5f, White, (0.12f - 0.04f * BgLight) * (1 - accent) * alpha, 1.f);
  if (accent > 0.001f) g.StrokeRR(e, radius - 0.5f, Accent, 0.6f * accent * alpha, 1.2f);
}

float Chip(ViewCtx& c, float x, float cy, const std::wstring& text, uint32_t rgb) {
  const float w = c.g.TextWidth(text, Font::Tiny) + 12;
  c.g.FillRR(R(x, cy - 9, x + w, cy + 9), 9, rgb, 0.15f);
  c.g.Text(text, Font::Tiny, R(x, cy - 9, x + w, cy + 9), rgb, 1.f, DWRITE_TEXT_ALIGNMENT_CENTER);
  return w;
}

// A chevron that turns from pointing down (open = 0) to pointing up (open = 1).
void Chevron(Gfx& g, float cx, float cy, float s, float open, uint32_t rgb, float a, float w) {
  const float d = Lerp(1.f, -1.f, SmoothStep(open)) * s * 0.25f;
  g.Line(cx - s * 0.5f, cy - d, cx, cy + d, rgb, a, w);
  g.Line(cx, cy + d, cx + s * 0.5f, cy - d, rgb, a, w);
}

void HoverCircle(ViewCtx& c, MotionKey key, bool on, float cx, float cy, float r) {
  const float h = c.m.Fade(key, on, motion::Hover);
  if (h > 0.01f) c.g.FillCircle(cx, cy, r, White, 0.08f * h);
}

// ---------- text field ----------

void DrawField(ViewCtx& c, D2D1_RECT_F rect, const std::wstring& placeholder) {
  UiState& ui = c.ui;
  ui.fieldRect = rect;
  const bool caretOn = ui.fieldFocused && ui.active;
  const float mid = (rect.top + rect.bottom) / 2;
  float caretX = rect.left;
  if (ui.edit.text.empty()) {
    ui.fieldScrollX = 0;
    c.g.Text(placeholder, Font::Body, rect, caretOn ? TextTertiary : TextSecondary);
    // While it has the caret, the empty field shows the shortcuts it understands.
    if (caretOn && placeholder == L"Add a task") {
      const float px = rect.left + c.g.TextWidth(placeholder, Font::Body) + 14;
      if (px + 90 < rect.right)
        c.g.Text(L"#list  !high  ^fri", Font::Small, R(px, rect.top, rect.right, rect.bottom), TextTertiary, 0.75f);
    }
  } else {
    auto layout = c.g.Layout(ui.edit.text, Font::Body, 10000.f, rect.bottom - rect.top);
    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    float cx = 0, cy = 0;
    DWRITE_HIT_TEST_METRICS hm{};
    layout->HitTestTextPosition(static_cast<UINT32>(ui.edit.caret), FALSE, &cx, &cy, &hm);
    const float avail = rect.right - rect.left - 3;
    if (cx - ui.fieldScrollX > avail) ui.fieldScrollX = cx - avail;
    if (cx - ui.fieldScrollX < 0) ui.fieldScrollX = cx;
    ui.fieldScrollX = std::clamp(ui.fieldScrollX, 0.f, std::max(0.f, tm.widthIncludingTrailingWhitespace - avail));
    const float ox = rect.left - ui.fieldScrollX;
    c.g.Rt()->PushAxisAlignedClip(R(rect.left - 2, rect.top, rect.right, rect.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    if (ui.edit.HasSelection()) {
      UINT32 count = 0;
      layout->HitTestTextRange(static_cast<UINT32>(ui.edit.SelStart()),
                               static_cast<UINT32>(ui.edit.SelEnd() - ui.edit.SelStart()), ox, rect.top, nullptr, 0,
                               &count);
      std::vector<DWRITE_HIT_TEST_METRICS> ms(count);
      if (count &&
          SUCCEEDED(layout->HitTestTextRange(static_cast<UINT32>(ui.edit.SelStart()),
                                             static_cast<UINT32>(ui.edit.SelEnd() - ui.edit.SelStart()), ox,
                                             rect.top, ms.data(), count, &count)))
        for (auto& m : ms) c.g.FillRR(R(m.left, mid - 10, m.left + m.width, mid + 10), 3, Accent, 0.32f);
    }
    // Typed tags show as they'll be read: a soft pill in their colour behind each one. (Each colour
    // needs its own brush: Gfx::Brush is one brush recoloured per call.)
    std::vector<ComPtr<ID2D1SolidColorBrush>> tagBrushes;
    for (const TagSpan& t : FindTags(c.store, ui.edit.text, c.now.day)) {
      const uint32_t col = t.kind == TagKind::List ? Accent : t.kind == TagKind::Deadline ? Cyan
                         : t.kind == TagKind::Urgent ? UrgentCol : HighCol;
      const DWRITE_TEXT_RANGE range{static_cast<UINT32>(t.start), static_cast<UINT32>(t.length)};
      UINT32 count = 0;
      layout->HitTestTextRange(range.startPosition, range.length, ox, rect.top, nullptr, 0, &count);
      std::vector<DWRITE_HIT_TEST_METRICS> ms(count);
      if (count && SUCCEEDED(layout->HitTestTextRange(range.startPosition, range.length, ox, rect.top, ms.data(), count,
                                                      &count)))
        for (auto& m : ms) c.g.FillRR(R(m.left - 2, mid - 11, m.left + m.width + 2, mid + 11), 6, col, 0.18f);
      ComPtr<ID2D1SolidColorBrush> br;
      const D2D1_COLOR_F cf = D2D1::ColorF(((col >> 16) & 255) / 255.f, ((col >> 8) & 255) / 255.f, (col & 255) / 255.f);
      if (SUCCEEDED(c.g.Rt()->CreateSolidColorBrush(cf, &br))) {
        layout->SetDrawingEffect(br.Get(), range);
        tagBrushes.push_back(br);
      }
    }
    c.g.Rt()->DrawTextLayout(D2D1::Point2F(ox, rect.top), layout.Get(), c.g.Brush(TextPrimary));
    c.g.Rt()->PopAxisAlignedClip();
    caretX = ox + cx;
  }
  ui.caretPt = D2D1::Point2F(caretX, mid - 10);
  if (caretOn) c.g.Line(caretX + 0.5f, mid - 9, caretX + 0.5f, mid + 9, TextPrimary, 1.f, 1.5f);
}

// ---------- voice ----------

void DrawVoice(ViewCtx& c, D2D1_RECT_F r, Voice voice) {
  Gfx& g = c.g;
  UiState& ui = c.ui;
  const float cy = (r.top + r.bottom) / 2;
  float x = r.left + 18;
  const float confirmCx = r.right - 22, cancelCx = r.right - (voice == Voice::Listening ? 58 : 22);

  auto cancelButton = [&](float cx) {
    g.FillCircle(cx, cy, 15, White, Hovered(c, Act::VoiceCancel) ? 0.12f : 0.06f);
    g.StrokeCircle(cx, cy, 14.5f, White, 0.22f, 1.f);
    IconX(g, cx, cy, 13, TextPrimary);
    const D2D1_RECT_F hr = R(cx - 16, cy - 16, cx + 16, cy + 16);
    if (Focused(c, Act::VoiceCancel)) FocusRing(c, hr, 16);
    AddHit(c, hr, Act::VoiceCancel, 0, true, L"Cancel voice capture");
  };

  switch (voice) {
    case Voice::Listening: {
      // A slow breathing halo says "the mic is open" without flashing.
      const float br = 0.5f - 0.5f * std::cos(c.m.Phase(1800) * 6.2831853f);
      c.m.KeepAlive();
      g.FillCircle(x, cy, 7.f + 3.f * br, Accent, 0.26f - 0.12f * br);
      g.FillCircle(x, cy, 4.5f, AccentFill);
      x += 14;
      const std::wstring label = L"Listening";
      const float lw = g.TextWidth(label, Font::Title);
      g.Text(label, Font::Title, R(x, r.top, x + lw + 1, r.bottom), TextPrimary);
      x += lw + 8;
      const int secs = ui.voiceTicks * ui.voiceTickMs / 1000;
      wchar_t t[16];
      swprintf_s(t, L"%d:%02d", secs / 60, secs % 60);
      const float tw = g.TextWidth(t, Font::Small);
      g.Text(t, Font::Small, R(x, r.top, x + tw + 1, r.bottom), TextTertiary);
      x += tw + 10;
      for (int i = 0; i < 5; ++i) {
        const float raw = !ui.voiceSimulated ? ui.voiceLevels[i]
                          : ui.reducedMotion ? 0.45f
                                             : VoiceFixture::Level(ui.voiceTicks, i);
        const float lv = c.m.Spring(MKey("meter", i), raw, 140);  // levels arrive 10x a second; ease between
        const float h = 4 + 14 * lv;
        g.FillRR(R(x + i * 6.f, cy - h / 2, x + i * 6.f + 3, cy + h / 2), 1.5f, Accent);
      }
      x += 30 + 10;
      if (ui.voiceSimulated && x + 70 < cancelCx - 16) Chip(c, x, cy, L"SIMULATED", Simulated);
      cancelButton(cancelCx);
      g.FillCircle(confirmCx, cy, 15, AccentFill, Hovered(c, Act::VoiceConfirm) ? 0.85f : 1.f);
      IconCheck(g, confirmCx, cy, 14, OnAccent, 1.f, 2.f);
      const D2D1_RECT_F hr = R(confirmCx - 16, cy - 16, confirmCx + 16, cy + 16);
      if (Focused(c, Act::VoiceConfirm)) FocusRing(c, hr, 16);
      AddHit(c, hr, Act::VoiceConfirm, 0, true, L"Finish and transcribe");
      break;
    }
    case Voice::Transcribing: {
      // A soft wave travels across the dots while Deepgram works.
      c.m.KeepAlive();
      for (int i = 0; i < 3; ++i) {
        const float w = ui.reducedMotion ? 1.f
                                         : 0.5f + 0.5f * std::sin((c.m.Phase(1100) - i * 0.17f) * 6.2831853f);
        g.FillCircle(x - 6 + i * 7.f, cy - 1.5f * w, 2.6f, Accent, 0.35f + 0.65f * w);
      }
      x += 18;
      const std::wstring label = L"Transcribing";
      const float lw = g.TextWidth(label, Font::Title);
      g.Text(label, Font::Title, R(x, r.top, x + lw + 1, r.bottom), TextPrimary);
      x += lw + 12;
      if (ui.voiceSimulated) Chip(c, x, cy, L"SIMULATED", Simulated);
      cancelButton(cancelCx);
      break;
    }
    case Voice::Failed: {
      g.FillCircle(x, cy, 4.5f, Overdue);
      x += 12;
      const std::wstring label = ui.voiceError.empty() ? L"Couldn\u2019t transcribe" : ui.voiceError;
      // Retry or Add key (primary, when it can help) and Type instead (secondary), right-aligned.
      float right = r.right - 8;
      if (ui.voiceNeedsKey) {
        const float kw = g.TextWidth(L"Add key", Font::SmallSemi) + 26;
        const D2D1_RECT_F kb = R(right - kw, cy - 14, right, cy + 14);
        g.FillRR(kb, 14, AccentFill, Hovered(c, Act::VoiceSetup) ? 0.85f : 1.f);
        g.Text(L"Add key", Font::SmallSemi, kb, OnAccent, 1.f, DWRITE_TEXT_ALIGNMENT_CENTER);
        if (Focused(c, Act::VoiceSetup)) FocusRing(c, kb, 14);
        AddHit(c, kb, Act::VoiceSetup, 0, true, L"Add your Deepgram key in Settings");
        right = kb.left - 5;
      } else if (ui.voiceCanRetry) {
        const float rw = g.TextWidth(L"Retry", Font::SmallSemi) + 30;
        const D2D1_RECT_F rb = R(right - rw, cy - 14, right, cy + 14);
        g.FillRR(rb, 14, AccentFill, Hovered(c, Act::VoiceRetry) ? 0.85f : 1.f);
        IconRetry(g, rb.left + 14, cy, 13, OnAccent, 1.f, 1.6f);
        g.Text(L"Retry", Font::SmallSemi, R(rb.left + 24, rb.top, rb.right, rb.bottom), OnAccent);
        if (Focused(c, Act::VoiceRetry)) FocusRing(c, rb, 14);
        AddHit(c, rb, Act::VoiceRetry, 0, true, L"Retry");
        right = rb.left - 5;
      }
      const float tw = g.TextWidth(L"Type", Font::SmallSemi) + 18;
      const D2D1_RECT_F tb = R(right - tw, cy - 14, right, cy + 14);
      const float lw = std::max(0.f, std::min(g.TextWidth(label, Font::SmallSemi) + 1, tb.left - 6 - x));
      g.Text(label, Font::SmallSemi, R(x, r.top, x + lw, r.bottom), Overdue);
      g.FillRR(tb, 14, White, Hovered(c, Act::VoiceType) ? 0.12f : 0.06f);
      g.Text(L"Type", Font::SmallSemi, tb, TextPrimary, 1.f, DWRITE_TEXT_ALIGNMENT_CENTER);
      if (Focused(c, Act::VoiceType)) FocusRing(c, tb, 14);
      AddHit(c, tb, Act::VoiceType, 0, true, L"Type instead");
      break;
    }
    case Voice::Off:
      break;
  }
}

// ---------- capsule ----------

// What the capsule's two lines say: Up Next and its time, a confirmation, "Sorting…".
struct Lines {
  std::wstring title;
  uint32_t titleColor = TextPrimary;
  int icon = 0;  // 0 none, 1 saved (check), 2 failed (x), 3 working (spinner)
  std::wstring sub;
  uint32_t subColor = Cyan;
  bool clock = false;
  bool undo = false;
  bool operator==(const Lines& o) const {
    return title == o.title && titleColor == o.titleColor && icon == o.icon && sub == o.sub &&
           subColor == o.subColor && clock == o.clock && undo == o.undo;
  }
};

struct Info {
  Lines lines;
  std::wstring relative;  // "in 15 min", for the capsuleTime output
  Progress prog;
  float textW = 0;
};

// The task Pebble treats as "now": the next timed task today, else the first open one. The capsule
// shows it and the list marks it, so both always agree.
const Task* CurrentTask(ViewCtx& c) { return CapsuleTask(c.store, c.now); }

// The deadline chip's colour: coral when overdue, warm once urgent, quiet otherwise.
uint32_t DeadlineColor(const Task& t, const LocalTime& now) {
  if (IsPastDue(t, now)) return Overdue;
  if (IsUrgent(t, now)) return UrgentCol;
  return TextSecondary;
}

Info BuildInfo(ViewCtx& c) {
  Info k;
  Lines& l = k.lines;
  k.prog = DailyProgress(c.store, c.now);
  if (!c.ui.flash.empty()) {
    l.title = c.ui.flash;
    l.icon = c.ui.flashError ? 2 : c.ui.flashBusy ? 3 : 1;
    l.undo = c.ui.flashUndo;
  } else if (const Task* t = CurrentTask(c)) {
    l.title = t->title;
    const bool timedToday = t->hasDay && t->hasTime && t->day == c.now.day && MinutesUntil(*t, c.now) > 0;
    if (timedToday) {
      k.relative = RelativeLabel(MinutesUntil(*t, c.now), false);
      l.sub = FormatClock(t->minute) + L" \u00B7 " + k.relative;
      l.subColor = Cyan;
      l.clock = true;
    } else if (t->hasDue) {  // "Due 5:00 PM", "Overdue 1 day": the deadline is what matters here
      l.sub = DeadlineLabel(*t, c.now);
      l.subColor = DeadlineColor(*t, c.now);
      l.clock = true;
    } else {
      const Category* cat = c.store.CategoryById(t->category);
      l.sub = cat ? cat->name : L"";
      l.subColor = TextSecondary;
    }
  } else {
    l.title = k.prog.total > 0 ? L"All done for today" : L"All clear";
    l.titleColor = TextSecondary;
  }
  const float titleW = c.g.TextWidth(l.title, Font::Title) + (l.icon ? 22 : 0);
  const float subW = l.undo ? c.g.TextWidth(L"Undo", Font::SmallSemi) + 22
                            : (l.sub.empty() ? 0 : c.g.TextWidth(l.sub, Font::Small) + (l.clock ? 19 : 0));
  k.textW = std::max(titleW, subW);
  return k;
}

float CapsuleWidth(ViewCtx& c, const Info& k, float maxW) {
  const float cap = std::min(c.ui.peek ? maxW : CapsuleMaxW, maxW);
  return std::clamp(kTextIn + kButtonsIn + 6 + k.textW, std::min(CapsuleMinW, cap), cap);
}

bool OrbShown(const UiState& ui) {
  return ui.tucked && ui.mode == Mode::Capsule && ui.flash.empty() && ui.voice == Voice::Off && !ui.peek;
}

// A long title glides into view while its row is hovered: a short wait (the pointer may only be passing),
// an eased drift to the end at reading pace, a rest, an eased return, a rest, and again.
float RevealOffset(double ms, float travel) {
  constexpr float kWait = 450, kSpeed = 36 /*DIP per second, on average*/, kRestEnd = 1500, kRestStart = 1100;
  const float go = std::max(800.f, travel / kSpeed * 1000.f), back = std::max(650.f, go * 0.4f);
  double u = ms - kWait;
  if (u <= 0) return 0;
  u = std::fmod(u, static_cast<double>(go + kRestEnd + back + kRestStart));
  auto ease = [](double x) { return static_cast<float>(0.5 - 0.5 * std::cos(3.14159265358979 * std::clamp(x, 0.0, 1.0))); };
  if (u < go) return travel * ease(u / go);
  u -= go;
  if (u < kRestEnd) return travel;
  u -= kRestEnd;
  if (u < back) return travel * (1 - ease(u / back));
  return 0;
}

// A title (list row or capsule): plain when it fits; otherwise it fades out at its end (no "...") and, while revealed,
// glides to show the rest, with the start fading as it leaves.
void GlideText(ViewCtx& c, const std::wstring& text, Font f, D2D1_RECT_F r, uint32_t col, float a, float fullW, float off) {
  Gfx& g = c.g;
  const float vis = r.right - r.left;
  if (fullW <= vis + 0.5f) {
    g.Text(text, f, r, col, a);
    return;
  }
  const float travel = fullW - vis + 2;
  g.PushEdgeFade(r, 22, std::clamp(off / 14.f, 0.f, 1.f), std::clamp((travel - off) / 14.f, 0.f, 1.f));
  auto l = g.Layout(text, f, fullW + 8, r.bottom - r.top);
  if (l) g.Rt()->DrawTextLayout(D2D1::Point2F(r.left - off, r.top), l.Get(), g.Brush(col, a));
  g.PopLayer();
}

// Draws the two lines in slot (left..right). Returns true when the title had to be truncated.
bool DrawLines(ViewCtx& c, const Lines& l, float left, float right, float sy, float alpha, float dy,
               bool interactive) {
  Gfx& g = c.g;
  if (alpha < 0.01f) return false;
  const bool two = l.undo || !l.sub.empty();
  const float ty = (two ? sy - 10.5f : sy) + dy, sub = sy + 11.5f + dy;
  float tx = left;
  if (l.icon) {
    if (l.icon == 2) IconX(g, tx + 7, ty, 11, Overdue, alpha, 2.f);
    else if (l.icon == 3) {
      Spinner(g, tx + 7, ty, 6, c.m.Phase(900), Cyan, 2.f, alpha);
      c.m.KeepAlive();
    } else IconCheck(g, tx + 7, ty, 13, Success, alpha, 2.f);
    tx += 22;
  }
  // A title too long for the capsule glides into view while pointed at, like a list row.
  const float fullW = g.TextWidth(l.title, Font::Title), vis = right - tx;
  const bool cut = fullW > vis + 0.5f;
  float off = 0;
  if (interactive) {
    const MotionKey offKey = MKey("cap.off");
    if (cut && Hovered(c, Act::Title) && !c.m.Reduced()) {
      if (c.ui.titleGlideSince < 0) c.ui.titleGlideSince = c.m.Now();
      off = RevealOffset(c.m.Now() - c.ui.titleGlideSince, fullW - vis + 2);
      c.m.Set(offKey, off);
      c.m.KeepAlive();
    } else {
      c.ui.titleGlideSince = -1;
      if (c.m.Has(offKey)) off = c.m.Spring(offKey, 0.f, 520.f);
    }
  }
  GlideText(c, l.title, Font::Title, R(tx, ty - 12, right, ty + 12), l.titleColor, alpha, fullW, off);
  if (interactive)
    AddHit(c, R(left, ty - 12, std::min(right, tx + g.TextWidth(l.title, Font::Title)), ty + 12), Act::Title, 0, false,
           l.title);
  if (l.undo) {
    const float uw = g.TextWidth(L"Undo", Font::SmallSemi) + 22;
    const D2D1_RECT_F ub = R(left, sub - 12, left + uw, sub + 12);
    const float hov = c.m.Fade(MKey("hov.undo"), Hovered(c, Act::Undo), motion::Hover);
    g.FillRR(ub, 12, White, (0.07f + 0.07f * hov) * alpha);
    g.Text(L"Undo", Font::SmallSemi, ub, Cyan, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (interactive) AddHit(c, ub, Act::Undo, 0, false, L"Undo");
  } else if (!l.sub.empty()) {
    float sx = left;
    if (l.clock) {
      IconClock(g, sx + 7, sub, 13.5f, l.subColor, alpha, 1.5f);
      sx += 19;
    }
    g.Text(l.sub, Font::Small, R(sx, sub - 11, right, sub + 11), l.subColor, alpha);
  }
  return cut;
}

void DrawInfo(ViewCtx& c, const Geo& geo, bool interactive) {
  Gfx& g = c.g;
  const Info k = BuildInfo(c);
  const float sy = geo.Sy();
  const D2D1_RECT_F slot = geo.Span(kTextIn, kButtonsIn, sy - 28, sy + 28);
  // A new message fades through: the old lines leave, then the new ones arrive with a small rise.
  const auto sw = c.m.Swap(MKey("cap.lines"), k.lines);
  const float slide = sw.prev && sw.prev->title != k.lines.title ? 5.f : 0.f;
  if (sw.prev) DrawLines(c, *sw.prev, slot.left, slot.right, sy, sw.out(), -slide * SmoothStep(sw.t / 0.55f), false);
  const bool cut = DrawLines(c, k.lines, slot.left, slot.right, sy, sw.in(), slide * (1 - sw.in()), interactive);
  if (interactive) {
    c.ui.titleTruncated = cut;
    c.ui.capsuleTitle = k.lines.title;
    c.ui.capsuleTime = k.relative;
  }

  const float plusX = geo.EdgeX(70), micX = geo.EdgeX(30);
  // Two different shapes, not two similar icons: typing is a quiet outlined button, voice a filled one.
  const float addH = c.m.Fade(MKey("hov.add"), Hovered(c, Act::Add), motion::Hover);
  g.FillCircle(plusX, sy, 15, White, 0.04f + 0.06f * addH);
  g.StrokeCircle(plusX, sy, 15, White, 0.22f + 0.2f * addH, 1.2f);
  IconPlus(g, plusX, sy, 14, TextPrimary, 0.9f + 0.1f * addH, 1.7f);
  const float micH = c.m.Fade(MKey("hov.capmic"), Hovered(c, Act::CapsuleMic), motion::Hover);
  g.FillCircle(micX, sy, 15, Cyan, 0.9f + 0.1f * micH);
  if (micH > 0.01f) g.StrokeCircle(micX, sy, 18, Cyan, 0.35f * micH, 1.5f);
  IconMic(g, micX, sy, 17, Disc, 1.f, 1.7f);
  if (interactive) {
    AddHit(c, R(plusX - 17, sy - 17, plusX + 17, sy + 17), Act::Add, 0, false, L"Add a task");
    AddHit(c, R(micX - 17, sy - 17, micX + 17, sy + 17), Act::CapsuleMic, 0, false, L"Voice capture");
  }
}

void DrawCaptureField(ViewCtx& c, const Geo& geo, bool interactive) {
  Gfx& g = c.g;
  UiState& ui = c.ui;
  const float sy = geo.Sy();
  const float micX = geo.EdgeX(30);
  float fieldEdge = 52;  // distance of the field's end from the docked edge
  const float keyA = c.m.Fade(MKey("cap.enter"), !ui.edit.text.empty(), motion::Hover);
  if (keyA > 0.01f) {
    const float kw = g.TextWidth(L"Enter", Font::Tiny) + 12;
    const D2D1_RECT_F kc = geo.FromEdge(54, 54 + kw, sy - 10, sy + 10);
    g.StrokeRR(kc, 5, White, 0.2f * keyA, 1.f);
    g.Text(L"Enter", Font::Tiny, kc, TextSecondary, keyA, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (!ui.edit.text.empty()) fieldEdge = 54 + kw + 10;
  }
  const D2D1_RECT_F fr = geo.Span(kTextIn, fieldEdge, sy - 20, sy + 20);
  DrawField(c, fr, L"Add a task\u2026");
  g.FillCircle(micX, sy, 15, Cyan, Hovered(c, Act::CapsuleMic) ? 1.f : 0.9f);  // same voice button as at rest
  IconMic(g, micX, sy, 17, Disc, 1.f, 1.7f);
  if (interactive) {
    AddHit(c, R(fr.left - 6, sy - 24, fr.right, sy + 24), Act::Field, 0, true, L"Task text");
    const D2D1_RECT_F mr = R(micX - 17, sy - 17, micX + 17, sy + 17);
    if (Focused(c, Act::CapsuleMic)) FocusRing(c, mr, 17);
    AddHit(c, mr, Act::CapsuleMic, 0, true, L"Voice capture");
  }
}

// The ring at the strip's free end: today's progress as a cyan arc around "1/5". Tucked (k = 1) it
// shrinks onto the orb around Pebble's mark.
// Whether a timed task is due now: from 5 minutes before its time (+1) until 30 minutes after (-1,
// overdue). 0 when nothing is due.
// A timed deadline today glows from an hour before it.
int DueNow(ViewCtx& c) {
  int state = 0;
  const int64_t nowAt = NowAt(c.now);
  for (auto& t : c.store.tasks) {
    if (t.done) continue;
    if (t.hasDue && t.hasDueTime && t.dueDay == c.now.day) {
      const int64_t m = DueAt(t) - nowAt;
      if (m >= 0 && m <= 60) return 1;
      if (m < 0 && m >= -30) state = -1;
    }
    if (!t.hasDay || !t.hasTime || t.day != c.now.day) continue;
    const int m = MinutesUntil(t, c.now);
    if (m <= 5 && m >= 0) return 1;
    if (m < 0 && m >= -30) state = -1;
  }
  return state;
}

void DrawRing(ViewCtx& c, const Geo& geo, float k, bool hit) {
  Gfx& g = c.g;
  const Progress p = DailyProgress(c.store, c.now);
  const float cx = geo.FreeX(Lerp(RingR, kOrbPillFree + PillH / 2, k)), cy = geo.Sy();
  const float disc = 1 - k;
  const float lift = c.m.Fade(MKey("ring.hov"), Hovered(c, Act::Tuck), motion::Hover);
  if (disc > 0.01f) {
    g.Shadow(R(cx - RingR, cy - RingR, cx + RingR, cy + RingR), RingR, disc);
    RingDisc(g, cx, cy, RingR, disc, lift);
  }
  const bool allDone = p.total > 0 && p.done == p.total;
  const float frac = c.m.Spring(MKey("ring.f"), p.total ? float(p.done) / p.total : 0.f, motion::Layout * 1.6f);
  const float full = c.m.Fade(MKey("ring.full"), allDone, motion::Fade * 2.5f);
  // Tucked, the orb is just the logo: the progress ring belongs to the capsule and fades as it tucks.
  if (disc > 0.01f)
    ProgressRing(g, cx, cy, Lerp(RingR - 8.f, 21.f, k), Lerp(4.6f, 3.4f, k), frac, p.total, disc, lift, full * disc);

  // Centre: what is done, large; how many in all, small beneath. All done shows a check instead.
  const float none = c.m.Fade(MKey("ring.none"), p.total == 0);
  const float textA = (1 - k) * (1 - none);
  if (textA > 0.01f) {
    const float numA = textA * (1 - full), checkA = textA * full;
    if (numA > 0.01f) {
      const std::wstring done = std::to_wstring(p.done);
      const auto ts = c.m.Swap(MKey("ring.text"), done);
      const float rise = ts.prev ? 4.f * (1 - ts.in()) : 0.f;  // the new count rises into place
      const D2D1_RECT_F nr = R(cx - RingR, cy - 15 + rise, cx + RingR, cy + 7 + rise);
      if (ts.prev)
        g.Text(*ts.prev, Font::Ring, R(cx - RingR, cy - 15 - 4 * (1 - ts.out()), cx + RingR, cy + 7 - 4 * (1 - ts.out())),
               TextPrimary, numA * ts.out(), DWRITE_TEXT_ALIGNMENT_CENTER);
      g.Text(done, Font::Ring, nr, TextPrimary, numA * ts.in(), DWRITE_TEXT_ALIGNMENT_CENTER);
      g.Text(L"of " + std::to_wstring(p.total), Font::Tiny, R(cx - RingR, cy + 5, cx + RingR, cy + 17), TextTertiary,
             numA, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (checkA > 0.01f) {
      const float s = 0.8f + 0.2f * full;  // the check settles in with a slight grow
      IconCheck(g, cx, cy, 17 * s, Cyan, checkA, 2.4f);
    }
  }
  // Tucked into the edge, the orb breathes a soft glow while a task is due: the accent colour when it
  // is coming up, a warm tone once its time has passed. Slow (a 3.2 s breath), and still when
  // animations are off.
  const int due = DueNow(c);
  const float dueA = c.m.Fade(MKey("orb.due"), due != 0 && k > 0.5f, 900.f) * k;
  if (dueA > 0.01f) {
    float breath = 0.6f;
    if (!c.m.Reduced()) {
      breath = SmoothStep(0.5f - 0.5f * std::cos(c.m.Phase(3200.f) * 6.2831853f));
      c.m.KeepAliveSlow();
    }
    const uint32_t col = due < 0 ? Overdue : Cyan;
    const float rr = 21.f;
    for (int i = 0; i < 6; ++i) {  // a soft falloff, widest and faintest outside
      const float d = 2.5f + i * 2.f + 2.5f * breath;
      g.StrokeCircle(cx, cy, rr + d, col, dueA * (0.06f + 0.11f * breath) * (1 - i / 6.f), 2.4f);
    }
    g.FillCircle(cx, cy, rr - 3.4f, col, dueA * (0.05f + 0.07f * breath));
    g.StrokeCircle(cx, cy, rr, col, dueA * (0.35f + 0.45f * breath), 1.4f);
  }
  // With nothing for today the capsule shows the engine's identity where the ring would be, like the
  // orb does: Claude's logo once Pebble sorts with Claude Code, Pebble's mark until then. It crossfades
  // in 180 ms when the engine changes.
  const auto id = c.m.Swap(MKey("orb.identity"), c.ui.identity, 180.f);
  const float markA = none * (1 - k);
  if (markA > 0.01f) {
    const float box = kIdentityBox * 0.9f;
    if (id.prev) DrawIdentity(g, static_cast<Identity>(*id.prev), cx, cy, box, markA * id.out());
    DrawIdentity(g, static_cast<Identity>(c.ui.identity), cx, cy, box, markA * id.in());
  }
  if (k > 0.01f) {
    const float press = c.m.Fade(MKey("orb.press"), c.ui.orbShown && c.ui.pressAct == Act::Surface, 90.f);
    const float box = kIdentityBox * (1 - 0.05f * press);  // pressed, it gives a little
    const float a = k * (1 - 0.12f * press);
    if (id.prev) DrawIdentity(g, static_cast<Identity>(*id.prev), cx, cy, box, a * id.out());
    DrawIdentity(g, static_cast<Identity>(c.ui.identity), cx, cy, box, a * id.in());
  }
  c.ui.progressShown = p.total > 0;
  if (hit) {
    const std::wstring label = p.total ? std::to_wstring(p.done) + L" of " + std::to_wstring(p.total) +
                                             L" done today. Tuck into the edge"
                                       : L"Tuck into the edge";
    AddHit(c, R(cx - RingR, cy - RingR, cx + RingR, cy + RingR), Act::Tuck, 0, false, label);
  }
}

enum StripKind { kOrb = 0, kInfo = 1, kCapture = 2, kVoice = 3 };

void DrawStripContent(ViewCtx& c, const Geo& geo, int key, float alpha, bool interactive) {
  if (alpha < 0.01f) return;
  Gfx& g = c.g;
  const size_t firstHit = c.hits.size();
  const bool layered = alpha < 0.999f;
  if (layered) g.PushLayer(R(-kBleed, geo.stripTop, geo.W + kBleed, geo.stripTop + StripH), alpha);
  const float sy = geo.Sy();
  switch (key & 3) {
    case kInfo:
      DrawInfo(c, geo, interactive);
      break;
    case kCapture:
      DrawCaptureField(c, geo, interactive);
      break;
    case kVoice:
      DrawVoice(c, geo.Span(kTextIn - 10, 6, sy - PillH / 2, sy + PillH / 2), static_cast<Voice>(key >> 2));
      break;
    default:
      break;
  }
  if (layered) g.PopLayer();
  if (!interactive) c.hits.resize(firstHit);
}

// ---------- list ----------

std::wstring RowTimeLabel(const Task& t, const LocalTime& now, Tab tab) {
  if (!t.hasDay) return {};
  if (t.day != now.day && tab != Tab::Upcoming) {
    std::wstring d = t.day == now.day - 1 ? L"Yesterday" : FormatDayLabel(t.day, now.day);
    return t.hasTime ? d + L" " + FormatClock(t.minute) : d;
  }
  return t.hasTime ? FormatClock(t.minute) : L"";
}

// A task's priority as signal bars, the way issue trackers show it: three for High (amber), two for
// Medium, one for Low; the bars not reached stay faintly visible so the scale reads at a glance.
void DrawPriorityIcon(Gfx& g, float cx, float cy, int priority, float alpha, float lift = 0) {
  const int level = priority == kHigh ? 3 : priority == kLow ? 1 : 2;
  const uint32_t on = priority == kHigh ? HighCol : priority == kMedium ? TextPrimary : TextSecondary;
  const float bw = 3.f, gap = 1.7f, base = cy + 5.5f;
  const float x0 = cx - (3 * bw + 2 * gap) / 2;
  for (int i = 0; i < 3; ++i) {
    const float h = 4.5f + 3.2f * i, x = x0 + i * (bw + gap);
    const bool lit = i < level;
    g.FillRR(R(x, base - h, x + bw, base), 1.2f, lit ? on : TextSecondary,
             alpha * (lit ? (priority == kMedium ? 0.8f : 1.f) : 0.26f + 0.12f * lift));
  }
}

// done: drawn as completed. completing: 0..1 progress of the check filling in for a row just ticked.
void DrawRow(ViewCtx& c, const Task& t, float y, float W, float clipTop, float clipBottom, bool done, float alpha,
             float completing = 1.f, bool interactive = true, bool current = false, bool held = false) {
  Gfx& g = c.g;
  if (alpha < 0.01f) return;
  const D2D1_RECT_F row = R(8, y + 1, W - 8, y + kRowH - 1);
  const float cy = y + kRowH / 2;
  if (alpha < 0.999f) g.PushLayer(R(0, y - 2, W, y + kRowH + 2), alpha);
  const bool hov = Hovered(c, Act::Row, t.id) || Hovered(c, Act::Check, t.id) || Hovered(c, Act::RowMore, t.id) ||
                   Hovered(c, Act::RowDue, t.id) || Hovered(c, Act::RowPriority, t.id);
  const float hv = c.m.Fade(MKey("hov.row", t.id), hov, motion::Hover);
  // The capsule's task carries a slightly heavier title, nothing more: the capsule already names it.
  // Urgency is told in words (the Now group, the deadline chip), so the row's edge stays clear.
  const float cur = c.m.Fade(MKey("row.cur", t.id), current && !done, motion::Fade);
  const bool urgent = !done && IsUrgent(t, c.now);
  // Pointing at a row brings in a grip: it can be picked up and moved.
  const float grip = done ? 0.f : c.m.Fade(MKey("row.grip", t.id), (hov && interactive) || held, motion::Hover);
  if (grip > 0.01f)
    for (int i = 0; i < 6; ++i)
      g.FillCircle(row.left + 3.5f + 4.f * (i % 2), cy + 4.f * (i / 2 - 1), 1.1f, TextSecondary, 0.85f * grip);
  if (hv > 0.01f) g.FillRR(row, 9, White, 0.045f * hv);
  if (Focused(c, Act::Row, t.id)) FocusRing(c, row, 9);

  const float ch = c.m.Fade(MKey("hov.check", t.id), Hovered(c, Act::Check, t.id), motion::Hover);
  if (done) {
    // The fill grows out of the ring when a task is ticked.
    const float f = SmoothStep(completing);
    g.StrokeCircle(kCheckX, cy, kCheckR, TextSecondary, 0.7f * (1 - f), 1.4f);
    g.FillCircle(kCheckX, cy, kCheckR * (0.55f + 0.45f * f), Cyan, 0.85f * f);
    IconCheck(g, kCheckX, cy, 8.5f, OnAccent, f, 1.7f);
  } else {
    // Quiet until pointed at; then it fills softly and shows the check it would leave.
    if (ch > 0.01f) g.FillCircle(kCheckX, cy, kCheckR, Cyan, 0.14f * ch);
    g.StrokeCircle(kCheckX, cy, kCheckR, ch > 0.5f ? Cyan : TextSecondary, 0.7f + 0.3f * ch, 1.4f);
    if (ch > 0.01f) IconCheck(g, kCheckX, cy, 8.f, Cyan, 0.9f * ch, 1.5f);
  }
  // The priority icon sits between the check and the title, on every open task.
  const float pIconX = kPriorityX;
  if (!done) {
    const float ph = c.m.Fade(MKey("hov.pri", t.id), Hovered(c, Act::RowPriority, t.id), motion::Hover);
    if (ph > 0.01f) g.FillRR(R(pIconX - 10, cy - 10, pIconX + 10, cy + 10), 5, White, 0.08f * ph);
    DrawPriorityIcon(g, pIconX, cy, t.priority, 1.f, ph);
  }
  const float titleX = kTitleX;  // the same for done rows, so a ticked title doesn't jump

  // Pointing at a row (or focusing it) brings in its "..." button; the chip and time make room for it.
  const bool showMore = interactive && !done && (hov || Focused(c, Act::Row, t.id));
  const float more = c.m.Fade(MKey("row.more", t.id), showMore, motion::Hover);
  // Right side: the deadline chip, then the planned time before it.
  float rightX = W - 20 - 30 * SmoothStep(more);
  D2D1_RECT_F chipR{};
  const std::wstring due = done ? L"" : DeadlineLabel(t, c.now);
  if (!due.empty()) {
    const uint32_t col = DeadlineColor(t, c.now);
    const float w = g.TextWidth(due, Font::Tiny) + 14;
    const D2D1_RECT_F cr = R(rightX - w, cy - 10, rightX, cy + 10);
    chipR = cr;
    const float chov = c.m.Fade(MKey("hov.chip", t.id), Hovered(c, Act::RowDue, t.id), motion::Hover);
    g.FillRR(cr, 10, col, (col == TextSecondary ? 0.10f : 0.16f) + 0.08f * chov);
    g.Text(due, Font::Tiny, cr, col == TextSecondary ? TextSecondary : col, 1.f, DWRITE_TEXT_ALIGNMENT_CENTER);
    rightX -= w + 8;
  }
  // Marked urgent with no deadline: nothing else on the row would say so.
  if (due.empty() && urgent) {
    const float w = g.TextWidth(L"Urgent", Font::Tiny) + 14;
    const D2D1_RECT_F cr = R(rightX - w, cy - 10, rightX, cy + 10);
    g.FillRR(cr, 10, UrgentCol, 0.16f);
    g.Text(L"Urgent", Font::Tiny, cr, UrgentCol, 1.f, DWRITE_TEXT_ALIGNMENT_CENTER);
    rightX -= w + 8;
  }
  const std::wstring time = done ? L"" : RowTimeLabel(t, c.now, c.ui.tab);
  float timeW = 0;
  if (!time.empty()) {
    timeW = g.TextWidth(time, Font::Small);
    const bool overdue = IsOverdue(t, c.now);
    const uint32_t col = overdue ? Overdue : (t.day == c.now.day ? Cyan : TextTertiary);
    g.Text(time, Font::Small, R(rightX - timeW - 1, y, rightX, y + kRowH), col, 1.f, DWRITE_TEXT_ALIGNMENT_TRAILING);
    rightX -= timeW + 12;
  } else if (!due.empty()) {
    rightX -= 4;
  }
  if (t.repeat) {  // comes back by itself; kept on a ticked row too, where it matters most
    IconRepeat(g, rightX - 8, cy, 12, TextTertiary, 1.f, 1.2f);
    rightX -= 22;
  }
  const float titleRight = rightX;
  // A period task: a hairline under the title fills as its time passes.
  if (const float p = done ? -1.f : PeriodProgress(t, c.now); p >= 0) {
    const float lx = titleX, rx = W - 20, ly = y + kRowH - 6;
    g.FillRR(R(lx, ly, rx, ly + 2), 1, White, 0.07f);
    if (p > 0.005f) g.FillRR(R(lx, ly, lx + (rx - lx) * p, ly + 2), 1, urgent ? UrgentCol : Cyan, urgent ? 0.8f : 0.55f);
  }
  const D2D1_RECT_F tr = R(titleX, y, titleRight, y + kRowH);
  const float bodyW = g.TextWidth(t.title, Font::Body);
  const float medW = cur > 0.01f ? g.TextWidth(t.title, Font::BodyMedium) : bodyW;
  const float fullW = std::max(bodyW, medW), vis = titleRight - titleX;
  // Pointing at (or tabbing to) a row whose title runs long lets it glide into view; leaving lets it
  // settle back. Reduced motion keeps it still.
  float off = 0;
  const MotionKey offKey = MKey("row.off", t.id);
  const bool reveal = fullW > vis + 0.5f && !done && interactive && !c.m.Reduced() &&
                      (hov || Focused(c, Act::Row, t.id));
  if (reveal) {
    if (c.ui.glideId != t.id) {
      c.ui.glideId = t.id;
      c.ui.glideSince = c.m.Now();
    }
    c.ui.glideSeen = true;
    off = RevealOffset(c.m.Now() - c.ui.glideSince, fullW - vis + 2);
    c.m.Set(offKey, off);
    c.m.KeepAlive();
  } else if (c.m.Has(offKey)) {
    off = c.m.Spring(offKey, 0.f, 520.f);
  }
  if (done && completing < 1.f) {
    // Title dims and the strike-through draws across as the check fills.
    const float f = SmoothStep(completing);
    GlideText(c, t.title, Font::Body, tr, TextPrimary, 1 - f, bodyW, off);
    GlideText(c, t.title, Font::Body, tr, TextTertiary, f, bodyW, off);
  } else if (cur > 0.01f) {
    if (cur < 0.99f) GlideText(c, t.title, Font::Body, tr, TextPrimary, 1 - cur, bodyW, off);
    GlideText(c, t.title, Font::BodyMedium, tr, TextPrimary, cur, medW, off);
  } else {
    const uint32_t tc = done ? TextTertiary : TextPrimary;
    GlideText(c, t.title, Font::Body, tr, tc, 1.f, bodyW, off);
  }
  if (done) {
    const float tw = std::min(g.TextWidth(t.title, Font::Body), titleRight - titleX) * SmoothStep(completing);
    if (tw > 0.5f) g.Line(titleX, cy + 0.5f, titleX + tw, cy + 0.5f, TextTertiary, 0.8f, 1.f);
  }
  if (alpha < 0.999f) g.PopLayer();

  if (interactive && y + kRowH > clipTop && y < clipBottom) {
    const float top = std::max(y, clipTop), bot = std::min(y + kRowH, clipBottom);
    // The spoken name carries what the colours show.
    std::wstring name = t.title;
    const std::wstring pri = t.priority == kHigh ? L"High" : t.priority == kLow ? L"Low" : L"Medium";
    if (!done) name += L", " + pri + L" priority";
    if (urgent) name += L", urgent";
    if (current) name += L", shown in the capsule";
    if (!due.empty()) name += L", " + due;
    if (t.repeat) name += L", repeats: " + RepeatLabel(t.repeat);
    AddHit(c, R(row.left, top, row.right, bot), Act::Row, t.id, true, name);
    AddHit(c, R(12, top, pIconX - 11, bot), Act::Check, t.id, false, (done ? L"Mark not done: " : L"Complete ") + t.title);
    if (!done) AddHit(c, R(pIconX - 11, std::max(cy - 13, top), pIconX + 11, std::min(cy + 13, bot)), Act::RowPriority,
                      t.id, false, L"Priority: " + pri);
    if (!due.empty() && chipR.bottom > top && chipR.top < bot)
      AddHit(c, R(chipR.left - 2, std::max(chipR.top - 4, top), chipR.right + 2, std::min(chipR.bottom + 4, bot)),
             Act::RowDue, t.id, false, L"Deadline: " + due);
    if (more > 0.5f) AddHit(c, R(W - 46, top, W - 12, bot), Act::RowMore, t.id, false, L"More for " + t.title);
  }
  if (more > 0.01f && interactive) {
    const float bx = W - 30;
    const float mh = c.m.Fade(MKey("hov.more", t.id), Hovered(c, Act::RowMore, t.id), motion::Hover);
    if (mh > 0.01f) g.FillCircle(bx, cy, 13, White, 0.08f * mh * more);
    for (int i = -1; i <= 1; ++i) g.FillCircle(bx + i * 5.f, cy, 1.6f, TextSecondary, more);
  }
}

// What the list shows: open tasks by category (just-ticked ones held in place briefly) and the
// completed ones. Built once for sizing and once for drawing.
struct ListModel {
  Store held;  // the store with just-ticked tasks still open
  bool useHeld = false;
  std::vector<std::pair<int, double>> holding;
  std::vector<Group> groups;
  std::vector<const Task*> done;
  bool headers = false;  // category headers once more than one category is in view
  float contentH = 0;
  float revealY = -1;
  int left = 0;
  const Task* dragged = nullptr;  // the row held: out of its group, with a gap where it would land
  double HeldSince(int id) const {
    for (auto& h : holding)
      if (h.first == id) return h.second;
    return -1;
  }
};

bool LanesShown(const UiState& ui) { return ui.tab != Tab::Upcoming && ui.groupBy == GroupBy::Priority; }

void BuildList(ViewCtx& c, ListModel& L) {
  const double nowMs = c.m.Now();
  for (auto& [id, t0] : c.ui.recentDone) {
    const Task* t = c.store.Find(id);
    if (t && t->done && nowMs - t0 < kDoneGoneMs && !c.ui.reducedMotion) L.holding.push_back({id, t0});
  }
  const Store* src = &c.store;
  if (!L.holding.empty()) {
    L.held = c.store;
    for (auto& h : L.holding)
      if (Task* t = L.held.Find(h.first)) t->done = false;
    src = &L.held;
    L.useHeld = true;
  }
  L.groups = BuildGroups(*src, c.now, c.ui.tab, 0, c.ui.groupBy);
  if (RowDrag& d = c.ui.drag; d.active) {
    for (auto& gr : L.groups)
      for (size_t i = 0; i < gr.items.size() && !L.dragged; ++i)
        if (gr.items[i]->id == d.id) {
          L.dragged = gr.items[i];
          gr.items.erase(gr.items.begin() + i);  // an emptied group keeps its header, so it can go back
          if (!d.slotted) d.group = d.fromGroup = gr.key, d.index = static_cast<int>(i), d.slotted = true;
        }
    if (L.dragged && LanesShown(c.ui))
      for (int k = 0; k < 3; ++k) {
        auto at = std::find_if(L.groups.begin(), L.groups.end(), [&](const Group& x) { return x.key >= k; });
        if ((d.lanes >> k & 1) && (at == L.groups.end() || at->key != k))
          L.groups.insert(at, Group{kLaneNames[k], 0, {}, k});
      }
  }
  L.done = Completed(c.store, c.now, c.ui.tab);
  if (!L.holding.empty())
    L.done.erase(std::remove_if(L.done.begin(), L.done.end(), [&](const Task* t) { return L.HeldSince(t->id) >= 0; }),
                 L.done.end());
  // Headers once more than one group is in view; Now / Next / Later always say why a row is where it is.
  // Upcoming always names its dates, and priority groups always name themselves; lists only when there
  // are several.
  L.headers = !L.groups.empty() && (L.groups.size() > 1 || c.ui.groupBy == GroupBy::Priority || c.ui.tab == Tab::Upcoming);
  float y = 2;
  bool first = true;
  for (auto& gr : L.groups) {
    if (L.headers) {
      if (!first) y += kGroupGap;
      y += kHeaderH;
    }
    first = false;
    for (auto* t : gr.items) {
      if (t->id == c.ui.revealId) L.revealY = y;
      y += kRowH;
      if (L.HeldSince(t->id) < 0) ++L.left;
    }
  }
  if (!L.done.empty()) {
    y += 6 + kDoneH;
    if (c.ui.completedOpen) y += kRowH * L.done.size();
  }
  if (L.dragged) y += kRowH, ++L.left;
  L.contentH = y + 6;
}

// Where the held row would land: the slot nearest to it, measured on the list as it reads without it,
// so rows gliding aside never move the target. It sticks to its slot a little, so a hand resting on a
// boundary doesn't make rows flicker. Past either end, the next empty lane opens up.
void FindSlot(ViewCtx& c, ListModel& L, float dragTop) {
  RowDrag& d = c.ui.drag;
  float y = 2, best = 1e9f, cur = 1e9f, firstY = 0, lastY = 0;
  int64_t bestGroup = d.group;
  int bestIndex = d.index;
  bool first = true;
  for (auto& gr : L.groups) {
    if (L.headers) y += kHeaderH + (first ? 0 : kGroupGap);
    if (first) firstY = y;
    first = false;
    for (int i = 0; i <= static_cast<int>(gr.items.size()); ++i) {
      const float dist = std::abs(dragTop - y);
      if (gr.key == d.group && i == d.index) cur = dist;
      if (dist < best) best = dist, bestGroup = gr.key, bestIndex = i;
      lastY = y;
      if (i < static_cast<int>(gr.items.size())) y += kRowH;
    }
  }
  if (best + 5.f < cur) d.group = bestGroup, d.index = bestIndex;
  if (LanesShown(c.ui) && !L.groups.empty()) {
    const int64_t top = L.groups.front().key, bottom = L.groups.back().key;
    int open = -1;
    if (top > 0 && dragTop < firstY - kHeaderH - 4) open = static_cast<int>(top) - 1;
    else if (bottom < 2 && dragTop > lastY + kRowH * 0.65f) open = static_cast<int>(bottom) + 1;
    if (open >= 0 && !(d.lanes >> open & 1)) {
      d.lanes |= 1 << open;
      d.again = true;  // it appears from the next frame
      c.m.KeepAlive();
    }
  }
  d.order.clear();
  for (auto& gr : L.groups)
    if (gr.key == d.group) {
      for (auto* t : gr.items) d.order.push_back(t->id);
      d.order.insert(d.order.begin() + std::min<size_t>(d.index, d.order.size()), d.id);
      d.groupName = gr.title;
    }
}

// Holding a row near the top or bottom scrolls the list: gently at first, faster further out. Only once
// the row has been moved that way, so picking up the last row never scrolls by itself.
void ScrollAtEdges(ViewCtx& c, float ptrY, float moved, float top, float bottom) {
  RowDrag& d = c.ui.drag;
  const double now = c.m.Now();
  const float dt = d.lastMs > 0 ? static_cast<float>(std::min(now - d.lastMs, 50.0) / 1000.0) : 0.f;
  d.lastMs = now;
  const float zone = 30.f, reach = 60.f, room = c.ui.contentH - c.ui.viewH;
  float v = 0;
  if (moved < -8 && ptrY < top + zone && c.ui.scroll > 0) v = -std::min((top + zone - ptrY) / reach, 1.f);
  if (moved > 8 && ptrY > bottom - zone && c.ui.scroll < room) v = std::min((ptrY - bottom + zone) / reach, 1.f);
  if (v == 0) return;
  c.ui.scroll += (v < 0 ? -1.f : 1.f) * (40.f + 520.f * v * v) * dt;
  d.again = true;
  c.m.KeepAlive();
}

float PanelContentH(const ListModel& L, float room) {
  const float list = std::clamp(L.contentH, kMinListH, std::max(kMinListH, std::min(PanelMaxListH, room - kListTop - kFootH)));
  return kListTop + list + kFootH;
}

const wchar_t* kViewNames[] = {L"Today", L"Upcoming", L"All"};

void DrawViewMenu(ViewCtx& c, float W) {
  Gfx& g = c.g;
  UiState& ui = c.ui;
  const float ma = c.m.Fade(MKey("menu.a"), ui.menuOpen, motion::Hover * 1.3f);
  if (ma < 0.01f) return;
  const float itemH = 34;
  const float top = 40 - 6 * (1 - ma);
  const float tipsH = 64;  // the keyboard tips at the bottom
  const D2D1_RECT_F mr = R(12, top, 12 + 236, top + 8 + 3 * itemH + 9 + 2 * itemH + 9 + itemH + 9 + tipsH);
  if (ui.menuOpen) AddHit(c, R(0, 0, W, 10000), Act::List, 0, false);  // a click elsewhere just closes it
  g.PushLayer(R(0, 0, W, mr.bottom + 20), ma);
  g.Shadow(mr, 12, 1.f);
  g.FillRR(mr, 12, Card);
  g.StrokeRR(R(mr.left + 0.5f, mr.top + 0.5f, mr.right - 0.5f, mr.bottom - 0.5f), 11.5f, CardEdge, 0.9f, 1.f);
  float y = mr.top + 8;
  for (int i = 0; i < 3; ++i) {
    const D2D1_RECT_F ir = R(mr.left + 6, y, mr.right - 6, y + itemH);
    const float hov = c.m.Fade(MKey("hov.menu", i), Hovered(c, Act::Tab, i), motion::Hover);
    if (hov > 0.01f) g.FillRR(ir, 8, White, 0.06f * hov);
    if (static_cast<int>(ui.tab) == i) IconCheck(g, ir.left + 16, y + itemH / 2, 12, Cyan, 1.f, 1.8f);
    g.Text(kViewNames[i], Font::Body, R(ir.left + 34, y, ir.right - 8, y + itemH), TextPrimary);
    static const wchar_t* keys[] = {L"Ctrl+1", L"Ctrl+2", L"Ctrl+3"};
    g.Text(keys[i], Font::Small, R(ir.left + 34, y, ir.right - 10, y + itemH), TextTertiary, 1.f,
           DWRITE_TEXT_ALIGNMENT_TRAILING);
    if (Focused(c, Act::Tab, i)) FocusRing(c, ir, 8);
    if (ui.menuOpen) AddHit(c, ir, Act::Tab, i, true, kViewNames[i]);
    y += itemH;
  }
  g.Line(mr.left + 14, y + 4.5f, mr.right - 14, y + 4.5f, White, 0.08f, 1.f);
  y += 9;
  static const wchar_t* groupNames[] = {L"Group by priority", L"Group by list"};
  for (int i = 0; i < 2; ++i) {
    const D2D1_RECT_F ir = R(mr.left + 6, y, mr.right - 6, y + itemH);
    const float hov = c.m.Fade(MKey("hov.group", i), Hovered(c, Act::GroupBy, i), motion::Hover);
    if (hov > 0.01f) g.FillRR(ir, 8, White, 0.06f * hov);
    if (static_cast<int>(ui.groupBy) == i) IconCheck(g, ir.left + 16, y + itemH / 2, 12, Cyan, 1.f, 1.8f);
    g.Text(groupNames[i], Font::Body, R(ir.left + 34, y, ir.right - 8, y + itemH), TextPrimary);
    if (Focused(c, Act::GroupBy, i)) FocusRing(c, ir, 8);
    if (ui.menuOpen) AddHit(c, ir, Act::GroupBy, i, true, groupNames[i]);
    y += itemH;
  }
  g.Line(mr.left + 14, y + 4.5f, mr.right - 14, y + 4.5f, White, 0.08f, 1.f);
  y += 9;
  const D2D1_RECT_F pr = R(mr.left + 6, y, mr.right - 6, y + itemH);
  const float hov = c.m.Fade(MKey("hov.menupin"), Hovered(c, Act::Pin), motion::Hover);
  if (hov > 0.01f) g.FillRR(pr, 8, White, 0.06f * hov);
  if (ui.pinned) IconCheck(g, pr.left + 16, y + itemH / 2, 12, Cyan, 1.f, 1.8f);
  g.Text(L"Keep list open", Font::Body, R(pr.left + 34, y, pr.right - 8, y + itemH), TextPrimary);
  if (Focused(c, Act::Pin)) FocusRing(c, pr, 8);
  if (ui.menuOpen) AddHit(c, pr, Act::Pin, 0, true, ui.pinned ? L"Unpin" : L"Pin open");
  y += itemH;
  // What the keys do on a task, so nobody has to find them by accident.
  g.Line(mr.left + 14, y + 4.5f, mr.right - 14, y + 4.5f, White, 0.08f, 1.f);
  y += 9;
  // Each key in the secondary tone, what it does in the tertiary one.
  auto tip = [&](float ty, std::initializer_list<std::pair<const wchar_t*, const wchar_t*>> items) {
    float x = mr.left + 16;
    for (auto& [key, what] : items) {
      g.Text(key, Font::Small, R(x, ty, mr.right - 8, ty + 18), TextSecondary);
      x += g.TextWidth(key, Font::Small) + 5;
      g.Text(what, Font::Small, R(x, ty, mr.right - 8, ty + 18), TextTertiary);
      x += g.TextWidth(what, Font::Small) + 16;
    }
  };
  tip(y, {{L"1 2 3", L"priority"}, {L"Space", L"done"}});
  tip(y + 18, {{L"Enter", L"details"}, {L"Del", L"delete"}});
  tip(y + 36, {{L"Alt+\u2191\u2193", L"or drag to reorder"}});
  g.PopLayer();
}

void DrawPanel(ViewCtx& c, D2D1_SIZE_F size) {
  Gfx& g = c.g;
  UiState& ui = c.ui;
  const float W = size.width, H = size.height;
  const float fresh = ui.sceneFresh ? 1.f : 0.f;  // rows present when the list opens arrive with it
  AddHit(c, R(0, 0, W, H), Act::Surface, 0, false);

  ListModel L;
  BuildList(c, L);
  if (L.useHeld) c.m.KeepAlive();
  ui.viewLeft = L.left;

  // Header: "Today ⌄" opens the view menu; the count of what is left follows the view.
  {
    const int64_t tabBits = static_cast<int64_t>(ui.tab) << 40;
    const std::wstring name = kViewNames[static_cast<int>(ui.tab)];
    const auto ns = c.m.Swap(MKey("view.name"), name);
    const float nw = g.TextWidth(name, Font::Header);
    const float nwPrev = ns.prev ? g.TextWidth(*ns.prev, Font::Header) : nw;
    if (ns.prev) g.Text(*ns.prev, Font::Header, R(20, 6, 20 + nwPrev + 2, 40), TextPrimary, ns.out());
    g.Text(name, Font::Header, R(20, 6, 20 + nw + 2, 40), TextPrimary, ns.in());
    const float chevX = c.m.Spring(MKey("view.chev"), 20 + nw + 13, motion::Layout);
    Chevron(g, chevX, 24, 10, c.m.Fade(MKey("view.chevA"), ui.menuOpen, motion::Hover * 1.5f), TextSecondary, 1.f, 1.6f);
    const D2D1_RECT_F hr = R(10, 6, chevX + 12, 42);
    const float hov = c.m.Fade(MKey("hov.view"), Hovered(c, Act::ViewMenu), motion::Hover);
    if (hov > 0.01f) g.FillRR(hr, 9, White, 0.05f * hov);
    if (Focused(c, Act::ViewMenu)) FocusRing(c, hr, 9);
    AddHit(c, hr, Act::ViewMenu, 0, true, std::wstring(L"View: ") + name);
    const std::wstring left = L.left ? std::to_wstring(L.left) + L" left" : L"All done";
    const auto ls = c.m.Swap(MKey("view.left", tabBits), left);
    if (ls.prev) g.Text(*ls.prev, Font::Small, R(W / 2, 6, W - 20, 42), TextSecondary, ls.out(), DWRITE_TEXT_ALIGNMENT_TRAILING);
    g.Text(left, Font::Small, R(W / 2, 6, W - 20, 42), TextSecondary, ls.in(), DWRITE_TEXT_ALIGNMENT_TRAILING);
  }

  // Scrolling list. Rows glide to their slots; new rows unfold; a ticked row shows its check, then folds away.
  const float listTop = kListTop, listBottom = H - kFootH;
  const double nowMs = c.m.Now();
  ui.contentH = L.contentH;
  ui.viewH = listBottom - listTop;
  if (L.revealY >= 0) {
    if (L.revealY < ui.scroll) ui.scroll = L.revealY;
    if (L.revealY + kRowH > ui.scroll + ui.viewH) ui.scroll = L.revealY + kRowH - ui.viewH;
    ui.revealId = 0;
  }
  RowDrag& drag = ui.drag;
  drag.again = false;
  if (L.dragged) ScrollAtEdges(c, drag.ptrY, drag.ptrY - drag.startY, listTop, listBottom);
  ui.scroll = std::clamp(ui.scroll, 0.f, std::max(0.f, ui.contentH - ui.viewH));
  const int64_t tabBits = static_cast<int64_t>(ui.tab) << 40;
  const MotionKey scrollKey = MKey("scroll", tabBits);
  // Switching views fades the new list in as a whole; its rows arrive in place, not one by one.
  const bool tabFresh = !c.m.Has(MKey("list.a", tabBits));
  const float listA = c.m.Fade(MKey("list.a", tabBits), true, motion::Fade * 1.4f, ui.sceneFresh ? 1.f : 0.f);
  const bool wasFresh = c.m.Fresh();
  if (tabFresh) c.m.SetFresh(true);
  if (ui.sceneFresh || tabFresh) c.m.Set(scrollKey, ui.scroll);
  const float scroll = c.m.Spring(scrollKey, ui.scroll, motion::Scroll);
  AddHit(c, R(0, listTop, W, listBottom), Act::List, 0, false);

  g.Rt()->PushAxisAlignedClip(R(0, listTop, W, listBottom), D2D1_ANTIALIAS_MODE_ALIASED);
  if (listA < 0.999f) g.PushLayer(R(0, listTop, W, listBottom), listA);
  const float base = listTop - scroll + 4 * (1 - listA);
  ui.glideSeen = false;
  const Task* curTask = CurrentTask(c);
  const int currentId = curTask ? curTask->id : -1;
  float slot = 2;  // content position of the next row, with folding rows counted at their current height
  // The held row follows the pointer exactly up and down, and gives only a little sideways. Let go, it
  // glides from there to its slot, still on top until it has settled.
  const float lift = c.m.Fade(MKey("drag.lift"), drag.active, drag.active ? 150.f : motion::Layout * 1.1f);
  const Task* held = L.dragged;
  float heldY = 0, heldX = 0;
  if (L.dragged) {
    const MotionKey yk = MKey("row.y", tabBits ^ drag.id);
    if (!drag.grabbed) {
      drag.grab = drag.ptrY - (base + c.m.Get(yk, drag.ptrY - base - kRowH / 2));
      drag.grabbed = true;
    }
    heldY = std::clamp(drag.ptrY - drag.grab, listTop - 12, listBottom - kRowH + 12);
    heldX = 12 * std::tanh((drag.ptrX - drag.startX) / 140.f);
    FindSlot(c, L, drag.ptrY - drag.grab - base);
    c.m.Set(yk, heldY - base);
    c.m.Set(MKey("drag.x"), heldX);
    c.m.Set(MKey("row.h", tabBits ^ drag.id), 1.f);
  } else if (drag.id) {
    heldX = c.m.Spring(MKey("drag.x"), 0.f, motion::Layout, 0.f);
    if (lift < 0.01f) drag.id = 0;
  }
  // The gap it would fill, faintly marked; it glides along with the rows that make way.
  auto gap = [&](const Group& gr, int i) {
    if (!L.dragged || gr.key != drag.group || i != drag.index) return;
    const float gy = base + c.m.Spring(MKey("drag.gap"), slot, motion::Layout);
    const D2D1_RECT_F r = R(10, gy + 3, W - 10, gy + kRowH - 3);
    g.FillRR(r, 8, Accent, 0.07f * lift);
    g.StrokeRR(R(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f), 7.5f, Accent, 0.22f * lift, 1.f);
    slot += kRowH;
  };
  auto place = [&](MotionKey key, float target) { return c.m.Spring(key, target, motion::Layout, target); };
  auto visible = [&](float ly) { return ly + kRowH > listTop - kRowH && ly < listBottom + kRowH; };
  bool first = true;
  for (auto& gr : L.groups) {
    const int64_t gid = static_cast<int64_t>(std::hash<std::wstring>{}(gr.title) & 0xFFFFFFFFFFll);
    if (L.headers) {
      if (!first) slot += kGroupGap;
      const float ha = c.m.Fade(MKey("hdr.a", tabBits ^ gid), true, motion::Fade, fresh);
      const float hy = base + place(MKey("hdr.y", tabBits ^ gid), slot);
      uint32_t mark = gr.color ? gr.color : Accent, col = gr.color ? gr.color : TextSecondary;
      if (!gr.color && ui.tab != Tab::Upcoming && ui.groupBy == GroupBy::Priority) {
        if (gr.title == L"Now") mark = col = UrgentCol;
        else if (gr.title == L"Next") mark = col = HighCol;
        else mark = TextTertiary;
      }
      g.FillCircle(kCheckX, hy + kHeaderH / 2 + 1, 3.f, mark, ha);
      g.Text(gr.title, Font::SmallSemi, R(kPriorityX - 6.5f, hy + 1, W - 20, hy + kHeaderH + 1), col, ha);
      // How many are in the group, quietly after its name.
      const float tw = g.TextWidth(gr.title, Font::SmallSemi);
      const size_t n = gr.items.size() + (L.dragged && gr.key == drag.group ? 1 : 0);  // as it would be if dropped
      g.Text(std::to_wstring(n), Font::Small, R(kPriorityX - 6.5f + tw + 7, hy + 1, W - 20, hy + kHeaderH + 1),
             TextTertiary, ha);
      slot += kHeaderH;
    }
    first = false;
    int at = 0;
    for (auto* t : gr.items) {
      gap(gr, at++);
      const double t0 = L.HeldSince(t->id);
      const MotionKey hk = MKey("row.h", tabBits ^ t->id);
      float hf;
      float completing = 1.f;
      if (t0 >= 0) {
        completing = static_cast<float>((nowMs - t0) / 260.0);
        hf = c.m.Spring(hk, nowMs - t0 < kDoneHoldMs ? 1.f : 0.f, motion::Layout, 1.f);
      } else {
        hf = c.m.Spring(hk, 1.f, motion::Layout, fresh);
      }
      const float ly = base + place(MKey("row.y", tabBits ^ t->id), slot);
      if (drag.id == t->id && t0 < 0) held = t, heldY = ly;  // settling: drawn last, on top
      else if (visible(ly))
        DrawRow(c, *t, ly, W, listTop, listBottom, t0 >= 0, hf * hf, std::min(1.f, completing), t0 < 0,
                currentId == t->id);
      slot += kRowH * hf;
    }
    gap(gr, at);
  }
  if (!ui.glideSeen) ui.glideId = -1;  // nothing revealed this frame: the next hover starts afresh
  if (!L.done.empty()) {
    const float ly = base + place(MKey("done.y", tabBits), slot);
    if (!L.groups.empty()) g.Line(20, ly + 3.5f, W - 20, ly + 3.5f, White, 0.08f, 1.f);
    const float ry = ly + 6;
    const D2D1_RECT_F hr = R(8, ry + 2, W - 8, ry + kDoneH - 2);
    const float hov = c.m.Fade(MKey("hov.done"), Hovered(c, Act::ToggleCompleted), motion::Hover);
    if (hov > 0.01f) g.FillRR(hr, 9, White, 0.045f * hov);
    if (Focused(c, Act::ToggleCompleted)) FocusRing(c, hr, 9);
    IconCheck(g, kCheckX, ry + kDoneH / 2, 11, TextSecondary, 1.f, 1.6f);
    const std::wstring label = std::to_wstring(L.done.size()) + L" completed";
    const auto cs = c.m.Swap(MKey("done.label", tabBits), label);
    if (cs.prev) g.Text(*cs.prev, Font::Small, R(kPriorityX - 6.5f, ry, W - 50, ry + kDoneH), TextSecondary, cs.out());
    g.Text(label, Font::Small, R(kPriorityX - 6.5f, ry, W - 50, ry + kDoneH), TextSecondary, cs.in());
    const float chev = c.m.Fade(MKey("done.chev"), hov > 0.5f || ui.completedOpen, motion::Hover);
    Chevron(g, W - 30, ry + kDoneH / 2, 9, c.m.Fade(MKey("done.open"), ui.completedOpen, motion::Hover * 1.5f),
            TextTertiary, 0.5f + 0.5f * chev, 1.5f);
    if (ry + kDoneH > listTop && ry < listBottom)
      AddHit(c, R(hr.left, std::max(ry, listTop), hr.right, std::min(ry + kDoneH, listBottom)), Act::ToggleCompleted,
             0, true, L"Completed, " + std::to_wstring(L.done.size()));
    slot += 6 + kDoneH;
    if (ui.completedOpen)
      for (auto* t : L.done) {
        const float hf = c.m.Spring(MKey("row.h", tabBits ^ t->id ^ (1ll << 39)), 1.f, motion::Layout, fresh);
        const float y2 = base + place(MKey("row.y", tabBits ^ t->id ^ (1ll << 39)), slot);
        if (visible(y2)) DrawRow(c, *t, y2, W, listTop, listBottom, true, hf * hf);
        slot += kRowH * hf;
      }
  }
  const bool empty = L.groups.empty() && L.done.empty();
  const float ea = c.m.Fade(MKey("empty", tabBits), empty, motion::Fade, fresh);
  if (empty || ea > 0.01f) {
    const wchar_t* msg = ui.tab == Tab::Today ? L"Nothing left for today"
                         : ui.tab == Tab::Upcoming ? L"Nothing upcoming" : L"No tasks yet";
    const float my = listTop + (listBottom - listTop) / 2 - 10 + 6 * (1 - ea);
    if (ea < 0.999f) g.PushLayer(R(0, listTop, W, listBottom), ea);
    g.Text(msg, Font::Body, R(20, my - 12, W - 20, my + 10), TextSecondary, 1.f, DWRITE_TEXT_ALIGNMENT_CENTER);
    g.Text(L"Press N or " + ui.shortcutLabel + L" to add one", Font::Small, R(20, my + 10, W - 20, my + 30),
           TextTertiary, 1.f, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (ea < 0.999f) g.PopLayer();
  }
  if (listA < 0.999f) g.PopLayer();
  g.Rt()->PopAxisAlignedClip();
  if (held) {
    // Lifted: a card of its own, a touch larger, with a soft shadow. All of it eases in and out.
    D2D1_MATRIX_3X2_F m;
    g.Rt()->GetTransform(&m);
    const float s = 1 + 0.018f * lift;
    g.Rt()->PushAxisAlignedClip(R(0, listTop - 14 * lift, W, listBottom + 14 * lift), D2D1_ANTIALIAS_MODE_ALIASED);
    g.Rt()->SetTransform(D2D1::Matrix3x2F::Scale(s, s, D2D1::Point2F(W / 2, heldY + kRowH / 2)) *
                         D2D1::Matrix3x2F::Translation(heldX, 0) * m);
    const D2D1_RECT_F r = R(8, heldY + 1, W - 8, heldY + kRowH - 1);
    g.Shadow(r, 9, 0.9f * lift);
    g.FillRR(r, 9, Field, lift);
    g.FillRR(r, 9, White, 0.05f * lift);
    g.StrokeRR(R(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f), 8.5f, CardEdge, 0.9f * lift, 1.f);
    DrawRow(c, *held, heldY, W, listTop, listBottom, false, 1.f, 1.f, !drag.active, currentId == held->id, drag.active);
    g.Rt()->SetTransform(m);
    g.Rt()->PopAxisAlignedClip();
  }
  c.m.SetFresh(wasFresh);

  if (ui.contentH > ui.viewH + 1) {
    const float trackH = ui.viewH - 8;
    const float thumbH = std::max(28.f, trackH * ui.viewH / ui.contentH);
    const float t = std::clamp(scroll / (ui.contentH - ui.viewH), 0.f, 1.f);
    const float ty = listTop + 4 + (trackH - thumbH) * t;
    g.FillRR(R(W - 7, ty, W - 4, ty + thumbH), 1.5f, White, 0.2f);
  }
  const float edge = c.m.Fade(MKey("list.edge"), scroll > 0.5f, motion::Hover);
  if (edge > 0.01f) g.Line(20, listTop + 0.5f, W - 20, listTop + 0.5f, White, 0.07f * edge, 1.f);

  // Footer: the add-task field with the voice button.
  const D2D1_RECT_F fr = R(14, H - 62, W - 14, H - 12);
  const float fy = (fr.top + fr.bottom) / 2;
  const bool fieldActive = ui.active && (ui.fieldFocused || ui.voice != Voice::Off);
  const float fa = c.m.Fade(MKey("field.active"), fieldActive, motion::Hover);
  g.FillRR(fr, 14, Field);
  const D2D1_RECT_F fe = R(fr.left + 0.5f, fr.top + 0.5f, fr.right - 0.5f, fr.bottom - 0.5f);
  if (fa < 0.999f) g.StrokeRR(fe, 13.5f, White, 0.10f * (1 - fa), 1.f);
  if (fa > 0.001f) g.StrokeRR(fe, 13.5f, Accent, 0.6f * fa, 1.2f);
  if (ui.voice != Voice::Off) {
    DrawVoice(c, fr, ui.voice);
  } else {
    IconPlus(g, 36, fy, 16, TextSecondary, 1.f, 1.6f);
    const D2D1_RECT_F wb = R(W - 14 - 46, fy - 19, W - 14 - 6, fy + 19);
    DrawField(c, R(58, fr.top, wb.left - 8, fr.bottom), L"Add a task");
    AddHit(c, R(fr.left, fr.top, wb.left - 4, fr.bottom), Act::Field, 0, true, L"Add a task");
    if (Focused(c, Act::Field)) FocusRing(c, fr, 14);
    const float mh = c.m.Fade(MKey("hov.fieldmic"), Hovered(c, Act::FieldMic), motion::Hover);
    g.FillRR(wb, 11, Cyan, 0.16f + 0.1f * mh);
    g.StrokeRR(R(wb.left + 0.5f, wb.top + 0.5f, wb.right - 0.5f, wb.bottom - 0.5f), 10.5f, Cyan, 0.35f, 1.f);
    IconWave(g, (wb.left + wb.right) / 2, fy, 19, Cyan);
    if (Focused(c, Act::FieldMic)) FocusRing(c, wb, 11);
    AddHit(c, wb, Act::FieldMic, 0, true, L"Voice capture");
  }

  DrawViewMenu(c, W);
}

}  // namespace

D2D1_SIZE_F SurfaceSize(ViewCtx& c, float maxW, float maxH) {
  UiState& ui = c.ui;
  ui.orbShown = OrbShown(ui);
  if (ui.orbShown) return D2D1::SizeF(OrbW, StripH);
  switch (ui.mode) {
    case Mode::Capsule:
      return D2D1::SizeF(std::ceil(CapsuleWidth(c, BuildInfo(c), maxW)), StripH);
    case Mode::Capture:
      return D2D1::SizeF(std::min(CaptureW, maxW), StripH);
    case Mode::Panel:
    default: {
      ListModel L;
      BuildList(c, L);
      return D2D1::SizeF(PanelW, StripH + 2 + std::floor(PanelContentH(L, maxH - StripH - 4)) + 2);
    }
  }
}

void DrawSurface(ViewCtx& c, D2D1_SIZE_F body, D2D1_SIZE_F target, bool dockRight, bool opensUp) {
  Gfx& g = c.g;
  UiState& ui = c.ui;
  Geo geo;
  geo.right = dockRight;
  geo.W = body.width;
  geo.H = body.height;
  geo.stripTop = opensUp ? body.height - StripH : 0;
  const bool panel = ui.mode == Mode::Panel;
  const bool orb = ui.orbShown;

  // Docked, nothing is drawn past the edge: the bodies run into it. Lifted off it (dragged), their
  // edge end pulls in to a rounded cap and the shadow wraps around it.
  const float pad = ShadowPad;
  const float lift = ui.detach;
  const float bleed = Lerp(kBleed, -1.f, lift);  // how far the bodies run past the edge
  g.Rt()->PushAxisAlignedClip(dockRight ? R(-pad, -pad, body.width + pad * lift, body.height + pad)
                                        : R(-pad * lift, -pad, body.width + pad, body.height + pad),
                              D2D1_ANTIALIAS_MODE_ALIASED);

  // The list card unfolds from under the strip; its content keeps the settled layout, pinned to the
  // strip and the docked edge, and fades with it.
  const float panelA = c.m.Fade(MKey("panel.a"), panel, motion::Fade);
  const float room = body.height - StripH;
  if (panel) c.m.Set(MKey("panel.ch"), target.height - StripH - 4);
  const float settledH = c.m.Get(MKey("panel.ch"), 0.f);
  if (room > 1.f && settledH > 1.f && (panel || panelA > 0.01f)) {
    const float PW = PanelW - PanelInset;
    const float x0 = dockRight ? body.width - PW : 0;
    const D2D1_RECT_F card = opensUp ? R(dockRight ? x0 : -bleed, 0, dockRight ? body.width + bleed : PW, geo.stripTop + 14)
                                     : R(dockRight ? x0 : -bleed, StripH - 14, dockRight ? body.width + bleed : PW, body.height);
    DrawBody(c, card, 18, 0.f, std::min(1.f, room / 24.f));
    const float contentTop = opensUp ? geo.stripTop - 2 - settledH : StripH + 2;
    ComPtr<ID2D1RoundedRectangleGeometry> mask;
    g.Factory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(card, 18, 18), &mask);
    g.PushLayer(card, panelA, mask.Get());
    D2D1_MATRIX_3X2_F base;
    g.Rt()->GetTransform(&base);
    g.Rt()->SetTransform(D2D1::Matrix3x2F::Translation(x0, contentTop) * base);
    const size_t firstHit = c.hits.size();
    ui.drag.ptrY -= contentTop, ui.drag.startY -= contentTop;  // the panel works in its own coordinates
    DrawPanel(c, D2D1::SizeF(PW, settledH));
    ui.drag.ptrY += contentTop, ui.drag.startY += contentTop;
    g.Rt()->SetTransform(base);
    g.PopLayer();
    if (panel) {
      // Hits are clipped to the visible card while it unfolds.
      const float visTop = opensUp ? 0 : StripH, visBottom = opensUp ? geo.stripTop : body.height;
      for (size_t i = firstHit; i < c.hits.size(); ++i) {
        D2D1_RECT_F& r = c.hits[i].r;
        r = R(r.left + x0, std::max(r.top + contentTop, visTop), r.right + x0, std::min(r.bottom + contentTop, visBottom));
      }
      c.hits.erase(std::remove_if(c.hits.begin() + firstHit, c.hits.end(),
                                  [](const Hit& h) { return h.r.bottom <= h.r.top; }),
                   c.hits.end());
      ui.fieldRect = R(ui.fieldRect.left + x0, ui.fieldRect.top + contentTop, ui.fieldRect.right + x0,
                       ui.fieldRect.bottom + contentTop);
      ui.caretPt = D2D1::Point2F(ui.caretPt.x + x0, ui.caretPt.y + contentTop);
    } else {
      c.hits.resize(firstHit);
    }
  }

  // The strip: the capsule body running into the edge, the ring at its free end, and the content.
  const float k = c.m.Spring(MKey("tuck"), orb ? 1.f : 0.f, motion::Size);
  const float sy = geo.Sy();
  AddHit(c, R(0, geo.stripTop, body.width, geo.stripTop + StripH), Act::Surface, 0, false,
         orb ? L"Show Pebble" : L"Open Pebble");
  const bool accent = ui.mode == Mode::Capture && ui.active && (ui.fieldFocused || ui.voice != Voice::Off);
  DrawBody(c, geo.Span(Lerp(kPillFree, kOrbPillFree, k), -bleed, sy - PillH / 2, sy + PillH / 2), PillH / 2,
           c.m.Fade(MKey("body.accent"), accent, motion::Hover));
  if (orb) {
    const float h = c.m.Fade(MKey("hov.orb"), ui.hoverAct == Act::Surface, motion::Hover);
    if (h > 0.01f) g.FillCircle(geo.FreeX(kOrbPillFree + PillH / 2), sy, PillH / 2 - 2, White, 0.05f * h);
  }
  DrawRing(c, geo, k, !orb && ui.mode != Mode::Capture);

  // The strip's content lives between the ring and the edge: tucking, the ring slides over it.
  const float ringIn = Lerp(RingR, kOrbPillFree + PillH / 2, k) + Lerp(RingR, 24.f, k) - 2;
  g.Rt()->PushAxisAlignedClip(geo.Span(ringIn, -kBleed, geo.stripTop, geo.stripTop + StripH), D2D1_ANTIALIAS_MODE_ALIASED);
  const int kind = orb ? kOrb : ui.mode == Mode::Capture ? (ui.voice != Voice::Off ? kVoice : kCapture) : kInfo;
  const int key = kind | (kind == kVoice ? static_cast<int>(ui.voice) << 2 : 0);
  const auto ks = c.m.Swap(MKey("strip.kind"), key);
  if (ks.prev) DrawStripContent(c, geo, *ks.prev, ks.out(), false);
  DrawStripContent(c, geo, key, ks.in(), true);
  g.Rt()->PopAxisAlignedClip();
  if (kind != kInfo) {
    ui.titleTruncated = false;
    if (kind == kOrb) {
      const Info k2 = BuildInfo(c);
      ui.capsuleTitle = k2.lines.title;
      ui.capsuleTime = k2.relative;
    }
  }
  g.Rt()->PopAxisAlignedClip();
}

size_t FieldHitTest(Gfx& g, const UiState& ui, float x) {
  if (ui.edit.text.empty()) return 0;
  auto layout = g.Layout(ui.edit.text, Font::Body, 10000.f, ui.fieldRect.bottom - ui.fieldRect.top);
  BOOL trailing = FALSE, inside = FALSE;
  DWRITE_HIT_TEST_METRICS m{};
  layout->HitTestPoint(x - (ui.fieldRect.left - ui.fieldScrollX), 5.f, &trailing, &inside, &m);
  return m.textPosition + (trailing ? m.length : 0);
}

}  // namespace pebble
