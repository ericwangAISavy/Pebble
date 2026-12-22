#pragma once
#include <unordered_map>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <map>
#include <string>
#include <tuple>

namespace pebble {

using Microsoft::WRL::ComPtr;

enum class Font {
  Title,       // capsule task title
  Body,        // list rows, field text
  BodyMedium,  // times
  Small,       // secondary lines
  SmallSemi,   // group headers
  Header,      // "Today" in the list header
  CardTitle,   // Up Next title (wraps to two lines)
  Tab,
  TabActive,
  Tiny,        // chips, keycaps
  Ring,        // "1/5" inside the progress ring
  Count
};

D2D1_COLOR_F Rgb(uint32_t rgb, float a = 1.f);
inline D2D1_RECT_F R(float l, float t, float r, float b) { return D2D1::RectF(l, t, r, b); }

class Gfx {
 public:
  bool Init();
  void Begin(ID2D1RenderTarget* rt);
  // Lets go of the decoded images and the imaging factory. Call before COM shuts down: releasing them
  // afterwards calls into a library that is already gone.
  void ReleaseImages();

  ID2D1Factory1* Factory() const { return factory_.Get(); }
  IDWriteFactory* DWrite() const { return dwrite_.Get(); }
  ID2D1RenderTarget* Rt() const { return rt_; }
  ID2D1SolidColorBrush* Brush(uint32_t rgb, float a = 1.f);
  ID2D1StrokeStyle* Round() const { return round_.Get(); }

  void Fill(const D2D1_RECT_F& r, uint32_t rgb, float a = 1.f);
  void FillRR(const D2D1_RECT_F& r, float radius, uint32_t rgb, float a = 1.f);
  void StrokeRR(const D2D1_RECT_F& r, float radius, uint32_t rgb, float a, float w);
  void FillCircle(float cx, float cy, float rad, uint32_t rgb, float a = 1.f);
  void StrokeCircle(float cx, float cy, float rad, uint32_t rgb, float a, float w);
  void Line(float x1, float y1, float x2, float y2, uint32_t rgb, float a, float w);
  void Shadow(const D2D1_RECT_F& r, float radius, float strength);
  // Draws what follows at the given opacity, optionally clipped to a geometry, until PopLayer.
  void PushLayer(const D2D1_RECT_F& bounds, float opacity, ID2D1Geometry* mask = nullptr);
  void PopLayer();
  // Clips what follows to r and fades its left/right edges out over fadeW (strength 0..1 each), for
  // text that runs past its slot. Ends with PopLayer.
  void PushEdgeFade(const D2D1_RECT_F& r, float fadeW, float left, float right);

  ComPtr<IDWriteTextLayout> Layout(const std::wstring& s, Font f, float w, float h);
  float TextWidth(const std::wstring& s, Font f);
  // Draws text vertically centred in r. Returns true when it had to be truncated.
  bool Text(const std::wstring& s, Font f, const D2D1_RECT_F& r, uint32_t rgb, float a = 1.f,
            DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING);

  IDWriteTextFormat* Format(Font f) const { return fmt_[static_cast<int>(f)].Get(); }

  // Draws a bundled image (an RCDATA resource id) into r, keeping its aspect ratio and centring it.
  // The image is resampled once per device-pixel size with a high-quality filter and placed on whole
  // pixels, so it stays sharp at every display scale. Returns false if the image couldn't be loaded.
  bool Image(int resource, const D2D1_RECT_F& r, float a = 1.f);
  float ImageAspect(int resource);  // width / height, or 0 when it couldn't be loaded

 private:
  std::map<int, std::unordered_map<std::wstring, float>> widths_;  // measured text, by font
  ComPtr<ID2D1Factory1> factory_;
  ComPtr<IDWriteFactory> dwrite_;
  ComPtr<ID2D1StrokeStyle> round_;
  ComPtr<IDWriteTextFormat> fmt_[static_cast<int>(Font::Count)];
  ID2D1RenderTarget* rt_ = nullptr;
  ComPtr<ID2D1SolidColorBrush> brush_;
  ID2D1RenderTarget* brushOwner_ = nullptr;
  IWICBitmapSource* Source(int resource);
  ComPtr<IWICImagingFactory> wic_;
  std::map<int, ComPtr<IWICBitmapSource>> sources_;
  std::map<std::tuple<int, int, int>, ComPtr<ID2D1Bitmap>> bitmaps_;  // (resource, w, h) in device px
  ID2D1RenderTarget* bitmapOwner_ = nullptr;
};

}  // namespace pebble
