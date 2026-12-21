#include "DarkUi.h"

#include <d2d1.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>

#include "../ui/Theme.h"

using Microsoft::WRL::ComPtr;

namespace pebble::darkui {
namespace {

constexpr int kInsetX = 9, kInsetY = 7;  // DIPs between a field's frame and its EDIT

int Px(float dip, UINT dpi) { return static_cast<int>(std::lround(dip * dpi / 96.f)); }

D2D1_COLOR_F Col(uint32_t c, float a = 1.f) {
  return D2D1::ColorF(((c >> 16) & 0xFF) / 255.f, ((c >> 8) & 0xFF) / 255.f, (c & 0xFF) / 255.f, a);
}

// One DC render target for the UI thread, bound to whatever is being drawn.
ID2D1DCRenderTarget* Target(HDC dc, const RECT& rc) {
  static ComPtr<ID2D1Factory> factory;
  static ComPtr<ID2D1DCRenderTarget> rt;
  if (!factory && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()))) return nullptr;
  if (!rt) {
    const auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.f, 96.f);
    if (FAILED(factory->CreateDCRenderTarget(&props, &rt))) return nullptr;
  }
  if (FAILED(rt->BindDC(dc, &rc))) return nullptr;
  return rt.Get();
}

COLORREF Rgb(uint32_t c) { return RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

}  // namespace

void EnableDarkMenus() {
  // uxtheme's SetPreferredAppMode (ordinal 135) and FlushMenuThemes (136): not in the SDK headers, but
  // they are how Windows' own apps get dark menus. Missing on old builds: then menus stay light.
  HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!ux) return;
  using SetMode = int(WINAPI*)(int);
  using Flush = void(WINAPI*)();
  auto setMode = reinterpret_cast<SetMode>(GetProcAddress(ux, MAKEINTRESOURCEA(135)));
  auto flush = reinterpret_cast<Flush>(GetProcAddress(ux, MAKEINTRESOURCEA(136)));
  if (setMode) setMode(2 /*ForceDark*/);
  if (flush) flush();
}

void DrawButton(const DRAWITEMSTRUCT* d, Button kind, HFONT font, uint32_t bg, UINT dpi) {
  const RECT rc = d->rcItem;
  const bool pressed = d->itemState & ODS_SELECTED, focus = (d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT);
  const bool disabled = d->itemState & ODS_DISABLED;
  const float w = static_cast<float>(rc.right - rc.left), h = static_cast<float>(rc.bottom - rc.top);
  const float r = std::min(h / 2.f - 1.f, static_cast<float>(Px(10, dpi)));
  if (ID2D1DCRenderTarget* rt = Target(d->hDC, rc)) {
    rt->BeginDraw();
    rt->Clear(Col(bg));
    ComPtr<ID2D1SolidColorBrush> b;
    rt->CreateSolidColorBrush(Col(bg), &b);
    const D2D1_ROUNDED_RECT body = D2D1::RoundedRect(D2D1::RectF(1.5f, 1.5f, w - 1.5f, h - 1.5f), r, r);
    switch (kind) {
      case Button::Primary:
        b->SetColor(Col(theme::Accent, disabled ? 0.35f : pressed ? 0.8f : 1.f));
        rt->FillRoundedRectangle(body, b.Get());
        break;
      case Button::Secondary:
        b->SetColor(Col(pressed ? theme::base::Field : theme::base::Card));
        rt->FillRoundedRectangle(body, b.Get());
        b->SetColor(Col(theme::base::CardEdge));
        rt->DrawRoundedRectangle(body, b.Get(), 1.f);
        break;
      case Button::Danger:
        if (pressed || focus) {
          b->SetColor(Col(theme::Overdue, pressed ? 0.16f : 0.08f));
          rt->FillRoundedRectangle(body, b.Get());
        }
        break;
    }
    if (focus) {
      b->SetColor(Col(kind == Button::Danger ? theme::Overdue : theme::Accent, 0.9f));
      rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.75f, 0.75f, w - 0.75f, h - 0.75f), r + 0.75f, r + 0.75f),
                               b.Get(), 1.5f);
    }
    rt->EndDraw();
  }
  wchar_t text[128] = L"";
  GetWindowTextW(d->hwndItem, text, 128);
  const uint32_t tc = disabled                  ? theme::TextTertiary
                      : kind == Button::Primary ? theme::OnAccent
                      : kind == Button::Danger  ? theme::Overdue
                                                : theme::TextPrimary;
  SetBkMode(d->hDC, TRANSPARENT);
  SetTextColor(d->hDC, Rgb(tc));
  HGDIOBJ of = SelectObject(d->hDC, font);
  RECT tr = rc;
  if (pressed) OffsetRect(&tr, 0, 1);
  DrawTextW(d->hDC, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(d->hDC, of);
}

RECT FieldInset(RECT f, UINT dpi) {
  return RECT{f.left + Px(kInsetX, dpi), f.top + Px(kInsetY, dpi), f.right - Px(kInsetX, dpi), f.bottom - Px(kInsetY, dpi)};
}

RECT FieldFrame(HWND field, UINT dpi) {
  RECT r{};
  GetWindowRect(field, &r);
  MapWindowPoints(nullptr, GetParent(field), reinterpret_cast<POINT*>(&r), 2);
  return RECT{r.left - Px(kInsetX, dpi), r.top - Px(kInsetY, dpi), r.right + Px(kInsetX, dpi), r.bottom + Px(kInsetY, dpi)};
}

void PaintFields(HWND parent, HDC dc, std::initializer_list<HWND> fields, UINT dpi) {
  RECT client{};
  GetClientRect(parent, &client);
  ID2D1DCRenderTarget* rt = Target(dc, client);
  if (!rt) return;
  rt->BeginDraw();
  ComPtr<ID2D1SolidColorBrush> b;
  rt->CreateSolidColorBrush(Col(theme::base::Field), &b);
  const HWND focus = GetFocus();
  for (HWND f : fields) {
    if (!f || !IsWindowVisible(f)) continue;
    const RECT fr = FieldFrame(f, dpi);
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
        D2D1::RectF(fr.left + 0.5f, fr.top + 0.5f, fr.right - 0.5f, fr.bottom - 0.5f), static_cast<float>(Px(10, dpi)), static_cast<float>(Px(10, dpi)));
    const bool on = IsWindowEnabled(f);
    b->SetColor(Col(theme::base::Field, on ? 1.f : 0.5f));
    rt->FillRoundedRectangle(rr, b.Get());
    const bool focused = focus == f;
    b->SetColor(focused ? Col(theme::Accent, 0.75f) : Col(0xFFFFFF, on ? 0.10f : 0.05f));
    rt->DrawRoundedRectangle(rr, b.Get(), focused ? 1.4f : 1.f);
  }
  rt->EndDraw();
}

}  // namespace pebble::darkui
