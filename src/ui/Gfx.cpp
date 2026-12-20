#include "Gfx.h"

#include <algorithm>

namespace pebble {

D2D1_COLOR_F Rgb(uint32_t rgb, float a) {
  return D2D1::ColorF(((rgb >> 16) & 0xFF) / 255.f, ((rgb >> 8) & 0xFF) / 255.f, (rgb & 0xFF) / 255.f, a);
}

static std::wstring PickFamily(IDWriteFactory* dw, const wchar_t* preferred, const wchar_t* fallback) {
  ComPtr<IDWriteFontCollection> fonts;
  if (SUCCEEDED(dw->GetSystemFontCollection(&fonts))) {
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (SUCCEEDED(fonts->FindFamilyName(preferred, &index, &exists)) && exists) return preferred;
  }
  return fallback;
}

bool Gfx::Init() {
  D2D1_FACTORY_OPTIONS opts{};
  if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &opts,
                               reinterpret_cast<void**>(factory_.GetAddressOf()))))
    return false;
  if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                 reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()))))
    return false;

  D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                                D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
  factory_->CreateStrokeStyle(sp, nullptr, 0, &round_);

  const std::wstring text = PickFamily(dwrite_.Get(), L"Segoe UI Variable Text", L"Segoe UI");
  const std::wstring display = PickFamily(dwrite_.Get(), L"Segoe UI Variable Display", text.c_str());

  struct Spec { const std::wstring* family; DWRITE_FONT_WEIGHT weight; float size; bool wrap; };
  const Spec specs[] = {
      {&text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 16.f, false},   // Title
      {&text, DWRITE_FONT_WEIGHT_NORMAL, 15.5f, false},     // Body
      {&text, DWRITE_FONT_WEIGHT_MEDIUM, 14.5f, false},     // BodyMedium
      {&text, DWRITE_FONT_WEIGHT_NORMAL, 13.5f, false},     // Small
      {&text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 15.f, false},    // SmallSemi
      {&display, DWRITE_FONT_WEIGHT_SEMI_BOLD, 17.5f, false},// Header
      {&display, DWRITE_FONT_WEIGHT_SEMI_BOLD, 17.5f, true},// CardTitle
      {&text, DWRITE_FONT_WEIGHT_NORMAL, 15.5f, false},     // Tab
      {&text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 15.5f, false},  // TabActive
      {&text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 10.f, false},   // Tiny
      {&display, DWRITE_FONT_WEIGHT_SEMI_BOLD, 19.f, false},// Ring
  };
  for (int i = 0; i < static_cast<int>(Font::Count); ++i) {
    const Spec& s = specs[i];
    if (FAILED(dwrite_->CreateTextFormat(s.family->c_str(), nullptr, s.weight, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, s.size, L"", &fmt_[i])))
      return false;
    IDWriteTextFormat* f = fmt_[i].Get();
    f->SetWordWrapping(s.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    f->SetParagraphAlignment(s.wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    ComPtr<IDWriteInlineObject> ellipsis;
    dwrite_->CreateEllipsisTrimmingSign(f, &ellipsis);
    DWRITE_TRIMMING trim{s.wrap ? DWRITE_TRIMMING_GRANULARITY_WORD : DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    f->SetTrimming(&trim, ellipsis.Get());
  }
  return true;
}

void Gfx::Begin(ID2D1RenderTarget* rt) {
  rt_ = rt;
  if (brushOwner_ != rt) {
    brush_.Reset();
    rt->CreateSolidColorBrush(Rgb(0xFFFFFF), &brush_);
    brushOwner_ = rt;
  }
  rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
}

ID2D1SolidColorBrush* Gfx::Brush(uint32_t rgb, float a) {
  brush_->SetColor(Rgb(rgb, a));
  return brush_.Get();
}

void Gfx::Fill(const D2D1_RECT_F& r, uint32_t rgb, float a) { rt_->FillRectangle(r, Brush(rgb, a)); }

void Gfx::FillRR(const D2D1_RECT_F& r, float radius, uint32_t rgb, float a) {
  rt_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), Brush(rgb, a));
}

void Gfx::StrokeRR(const D2D1_RECT_F& r, float radius, uint32_t rgb, float a, float w) {
  rt_->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), Brush(rgb, a), w);
}

void Gfx::FillCircle(float cx, float cy, float rad, uint32_t rgb, float a) {
  rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), Brush(rgb, a));
}

void Gfx::StrokeCircle(float cx, float cy, float rad, uint32_t rgb, float a, float w) {
  rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), Brush(rgb, a), w);
}

void Gfx::Line(float x1, float y1, float x2, float y2, uint32_t rgb, float a, float w) {
  rt_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), Brush(rgb, a), w, round_.Get());
}

// Soft drop shadow from stacked translucent rounded rects (no effects pipeline needed).
void Gfx::Shadow(const D2D1_RECT_F& r, float radius, float strength) {
  const int layers = 9;
  for (int i = layers; i >= 1; --i) {
    const float grow = i * 1.4f;
    const float a = strength * 0.022f * (layers + 1 - i);
    D2D1_RECT_F s = R(r.left - grow, r.top - grow + 3.f, r.right + grow, r.bottom + grow + 3.f);
    FillRR(s, radius + grow, 0x000000, a);
  }
}

ComPtr<IDWriteTextLayout> Gfx::Layout(const std::wstring& s, Font f, float w, float h) {
  ComPtr<IDWriteTextLayout> l;
  dwrite_->CreateTextLayout(s.c_str(), static_cast<UINT32>(s.size()), Format(f), std::max(w, 0.f),
                            std::max(h, 0.f), &l);
  return l;
}

float Gfx::TextWidth(const std::wstring& s, Font f) {
  auto l = Layout(s, f, 10000.f, 100.f);
  DWRITE_TEXT_METRICS m{};
  if (l) l->GetMetrics(&m);
  return m.widthIncludingTrailingWhitespace;
}

bool Gfx::Text(const std::wstring& s, Font f, const D2D1_RECT_F& r, uint32_t rgb, float a,
               DWRITE_TEXT_ALIGNMENT align) {
  const float w = r.right - r.left;
  auto l = Layout(s, f, w, r.bottom - r.top);
  if (!l) return false;
  l->SetTextAlignment(align);
  rt_->DrawTextLayout(D2D1::Point2F(r.left, r.top), l.Get(), Brush(rgb, a), D2D1_DRAW_TEXT_OPTIONS_CLIP);
  return TextWidth(s, f) > w + 0.5f;
}

void Gfx::PushLayer(const D2D1_RECT_F& bounds, float opacity, ID2D1Geometry* mask) {
  rt_->PushLayer(D2D1::LayerParameters(bounds, mask, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(),
                                       opacity),
                 nullptr);
}

void Gfx::PopLayer() { rt_->PopLayer(); }

void Gfx::PushEdgeFade(const D2D1_RECT_F& r, float fadeW, float left, float right) {
  const float w = std::max(r.right - r.left, 1.f), f = std::clamp(fadeW / w, 0.f, 0.5f);
  const D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(0, 0, 0, 1 - left)},
                                      {f, D2D1::ColorF(0, 0, 0, 1)},
                                      {1 - f, D2D1::ColorF(0, 0, 0, 1)},
                                      {1.f, D2D1::ColorF(0, 0, 0, 1 - right)}};
  ComPtr<ID2D1GradientStopCollection> sc;
  ComPtr<ID2D1LinearGradientBrush> mask;
  if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 4, &sc)))
    rt_->CreateLinearGradientBrush(
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(r.left, 0), D2D1::Point2F(r.right, 0)), sc.Get(), &mask);
  rt_->PushLayer(D2D1::LayerParameters(r, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), 1.f,
                                       mask.Get()),
                 nullptr);
}

}  // namespace pebble
