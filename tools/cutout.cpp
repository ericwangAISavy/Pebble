// Cuts one object out of a reference image on a flat dark background into a transparent PNG.
// Usage: cutout <in> <out.png> <x0> <y0> <x1> <y1> [key low] [key high]
// Alpha comes from each pixel's distance to the background colour (a soft key, so edges stay
// smooth); colours are un-mixed from the background so no dark fringe remains; anything enclosed by
// the object (eyes, a recess) stays opaque. The result is cropped to the object with a small margin.
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
using Microsoft::WRL::ComPtr;
int wmain(int argc, wchar_t** argv) {
  if (argc < 7) return 2;
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ComPtr<IWICImagingFactory> f;
  CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
  ComPtr<IWICBitmapDecoder> dec;
  if (FAILED(f->CreateDecoderFromFilename(argv[1], nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &dec))) return 3;
  ComPtr<IWICBitmapFrameDecode> fr;
  dec->GetFrame(0, &fr);
  ComPtr<IWICFormatConverter> cv;
  f->CreateFormatConverter(&cv);
  cv->Initialize(fr.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
  UINT W, H;
  cv->GetSize(&W, &H);
  std::vector<BYTE> px(W * H * 4);
  cv->CopyPixels(nullptr, W * 4, (UINT)px.size(), px.data());
  const int x0 = _wtoi(argv[3]), y0 = _wtoi(argv[4]), x1 = _wtoi(argv[5]), y1 = _wtoi(argv[6]);
  const int w = x1 - x0, h = y1 - y0;
  // Background: the median of the box's border.
  std::vector<int> br, bg, bb;
  auto at = [&](int x, int y) { return &px[((y0 + y) * W + (x0 + x)) * 4]; };
  for (int x = 0; x < w; ++x) for (int y : {0, h - 1}) { auto p = at(x, y); bb.push_back(p[0]); bg.push_back(p[1]); br.push_back(p[2]); }
  for (int y = 0; y < h; ++y) for (int x : {0, w - 1}) { auto p = at(x, y); bb.push_back(p[0]); bg.push_back(p[1]); br.push_back(p[2]); }
  auto med = [](std::vector<int>& v) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return (float)v[v.size() / 2]; };
  const float B[3] = {med(bb), med(bg), med(br)};
  // The key's soft range; a bright, flat logo can use a higher one to drop a dark compression halo.
  const float t0 = argc > 7 ? (float)_wtof(argv[7]) : 7.f, t1 = argc > 8 ? (float)_wtof(argv[8]) : 46.f;
  std::vector<float> a(w * h);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      auto p = at(x, y);
      // The key compares the largest channel difference: dark shading on a dark ground still counts.
      float d = 0;
      for (int c = 0; c < 3; ++c) d = std::max(d, std::fabs(p[c] - B[c]));
      const float t = std::clamp((d - t0) / (t1 - t0), 0.f, 1.f);
      a[y * w + x] = t * t * (3 - 2 * t);
    }
  // Enclosed areas: flood the background from the border through nearly transparent pixels;
  // whatever it can't reach is inside the object and stays opaque.
  std::vector<char> out(w * h, 0);
  std::vector<int> st;
  for (int x = 0; x < w; ++x) for (int y : {0, h - 1}) st.push_back(y * w + x);
  for (int y = 0; y < h; ++y) for (int x : {0, w - 1}) st.push_back(y * w + x);
  while (!st.empty()) {
    int i = st.back(); st.pop_back();
    if (out[i] || a[i] > 0.5f) continue;
    out[i] = 1;
    int x = i % w, y = i / w;
    if (x > 0) st.push_back(i - 1);
    if (x < w - 1) st.push_back(i + 1);
    if (y > 0) st.push_back(i - w);
    if (y < h - 1) st.push_back(i + w);
  }
  for (int i = 0; i < w * h; ++i) if (!out[i]) a[i] = 1.f;
  int minx = w, miny = h, maxx = -1, maxy = -1;
  for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) if (a[y * w + x] > 0.02f) {
    minx = std::min(minx, x); maxx = std::max(maxx, x); miny = std::min(miny, y); maxy = std::max(maxy, y);
  }
  const int m = 3;
  minx = std::max(0, minx - m); miny = std::max(0, miny - m); maxx = std::min(w - 1, maxx + m); maxy = std::min(h - 1, maxy + m);
  const int ow = maxx - minx + 1, oh = maxy - miny + 1;
  std::vector<BYTE> o(ow * oh * 4);
  for (int y = 0; y < oh; ++y)
    for (int x = 0; x < ow; ++x) {
      const float al = a[(y + miny) * w + x + minx];
      auto p = at(x + minx, y + miny);
      BYTE* q = &o[(y * ow + x) * 4];
      for (int c = 0; c < 3; ++c) {
        const float v = al > 0.01f ? B[c] + (p[c] - B[c]) / al : p[c];
        q[c] = (BYTE)std::clamp(std::lround(v), 0L, 255L);
      }
      q[3] = (BYTE)std::lround(al < 0.02f ? 0 : al * 255);
    }
  ComPtr<IWICStream> s;
  f->CreateStream(&s);
  s->InitializeFromFilename(argv[2], GENERIC_WRITE);
  ComPtr<IWICBitmapEncoder> enc;
  f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
  enc->Initialize(s.Get(), WICBitmapEncoderNoCache);
  ComPtr<IWICBitmapFrameEncode> fe;
  enc->CreateNewFrame(&fe, nullptr);
  fe->Initialize(nullptr);
  fe->SetSize(ow, oh);
  WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
  fe->SetPixelFormat(&fmt);
  fe->WritePixels(oh, ow * 4, (UINT)o.size(), o.data());
  fe->Commit();
  enc->Commit();
  wprintf(L"%s %dx%d bg %.0f,%.0f,%.0f\n", argv[2], ow, oh, B[2], B[1], B[0]);
  return 0;
}
