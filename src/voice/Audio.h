#pragma once
// Pure audio helpers: downmix + resample to 16 kHz mono, WAV encoding, meter levels.
#include <cstdint>
#include <string>
#include <vector>

namespace pebble {

constexpr int kSpeechRate = 16000;

// Streaming box-filter resampler (averaging doubles as a cheap low-pass; fine for speech).
class Resampler {
 public:
  explicit Resampler(int inRate = kSpeechRate) { Reset(inRate); }
  void Reset(int inRate);
  // Interleaved float frames in [-1, 1]; appends 16-bit samples at 16 kHz.
  void Push(const float* frames, size_t frameCount, int channels, std::vector<int16_t>& out);

 private:
  double ratio_ = 1.0, pos_ = 0.0, acc_ = 0.0;
  int count_ = 0;
};

std::vector<uint8_t> EncodeWav(const std::vector<int16_t>& samples, int rate = kSpeechRate);
float MeterLevel(float rms);  // 0..1 from linear RMS (-50 dBFS .. -10 dBFS)
float Rms(const int16_t* s, size_t n);
float PeakRms(const std::vector<int16_t>& s, size_t window);  // loudest window, linear

// Wipe a buffer before freeing it (raw audio and keys are not left in freed memory).
void Wipe(std::vector<int16_t>& v);
void Wipe(std::vector<uint8_t>& v);
void Wipe(std::wstring& s);

}  // namespace pebble
