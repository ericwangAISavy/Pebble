#include "Audio.h"

#include <algorithm>
#include <cmath>

#include <windows.h>

namespace pebble {

void Resampler::Reset(int inRate) {
  ratio_ = inRate > 0 ? static_cast<double>(inRate) / kSpeechRate : 1.0;
  pos_ = acc_ = 0.0;
  count_ = 0;
}

void Resampler::Push(const float* frames, size_t frameCount, int channels, std::vector<int16_t>& out) {
  if (channels < 1) return;
  for (size_t f = 0; f < frameCount; ++f) {
    float mono = 0;
    for (int c = 0; c < channels; ++c) mono += frames[f * channels + c];
    acc_ += mono / channels;
    ++count_;
    pos_ += 1.0;
    if (pos_ < ratio_) continue;
    // Downsampling emits one average per window; upsampling repeats it.
    const double v = std::clamp(acc_ / count_, -1.0, 1.0);
    const auto s = static_cast<int16_t>(std::lround(v * 32767.0));
    do {
      out.push_back(s);
      pos_ -= ratio_;
    } while (pos_ >= ratio_);
    acc_ = 0;
    count_ = 0;
  }
}

std::vector<uint8_t> EncodeWav(const std::vector<int16_t>& samples, int rate) {
  const uint32_t dataBytes = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
  std::vector<uint8_t> w(44 + dataBytes);
  auto put32 = [&](size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) w[at + i] = static_cast<uint8_t>(v >> (8 * i));
  };
  auto put16 = [&](size_t at, uint16_t v) {
    w[at] = static_cast<uint8_t>(v);
    w[at + 1] = static_cast<uint8_t>(v >> 8);
  };
  memcpy(&w[0], "RIFF", 4);
  put32(4, 36 + dataBytes);
  memcpy(&w[8], "WAVEfmt ", 8);
  put32(16, 16);
  put16(20, 1);  // PCM
  put16(22, 1);  // mono
  put32(24, static_cast<uint32_t>(rate));
  put32(28, static_cast<uint32_t>(rate) * 2);
  put16(32, 2);
  put16(34, 16);
  memcpy(&w[36], "data", 4);
  put32(40, dataBytes);
  if (dataBytes) memcpy(&w[44], samples.data(), dataBytes);
  return w;
}

float Rms(const int16_t* s, size_t n) {
  if (!n) return 0;
  double sum = 0;
  for (size_t i = 0; i < n; ++i) sum += static_cast<double>(s[i]) * s[i];
  return static_cast<float>(std::sqrt(sum / n) / 32768.0);
}

float PeakRms(const std::vector<int16_t>& s, size_t window) {
  float peak = 0;
  for (size_t at = 0; at < s.size(); at += window) peak = std::max(peak, Rms(&s[at], std::min(window, s.size() - at)));
  return peak;
}

float MeterLevel(float rms) {
  if (rms <= 0) return 0;
  const float db = 20.f * std::log10(rms);
  return std::clamp((db + 50.f) / 40.f, 0.f, 1.f);
}

void Wipe(std::vector<int16_t>& v) {
  if (!v.empty()) SecureZeroMemory(v.data(), v.size() * sizeof(int16_t));
  v.clear();
  v.shrink_to_fit();
}
void Wipe(std::vector<uint8_t>& v) {
  if (!v.empty()) SecureZeroMemory(v.data(), v.size());
  v.clear();
  v.shrink_to_fit();
}
void Wipe(std::wstring& s) {
  if (!s.empty()) SecureZeroMemory(s.data(), s.size() * sizeof(wchar_t));
  s.clear();
  s.shrink_to_fit();
}

}  // namespace pebble
