#pragma once
// Microphone capture (WASAPI shared mode) on a worker thread, into memory only.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace pebble {

enum class RecordError { None, NoMicrophone, Denied, DeviceLost, Failed };

class Recorder {
 public:
  static constexpr int kMaxSeconds = 120;

  ~Recorder();
  // Opens the default microphone and starts capturing. Posts `msg` to `notify` with
  // wParam = kRecordStopped (lParam = RecordError) when capture ends on its own (error or cap).
  bool Start(HWND notify, UINT msg);
  // Stops, closes the device and hands over the 16 kHz mono samples.
  std::vector<int16_t> Stop(RecordError* error = nullptr);
  bool Running() const { return running_; }
  float Level() const { return level_.load(); }  // 0..1, most recent chunk
  double Seconds() const;

  static constexpr WPARAM kRecordStopped = 1;

 private:
  void Run(HWND notify, UINT msg, HANDLE ready);

  std::thread thread_;
  std::atomic<bool> stop_{false}, running_{false};
  std::atomic<float> level_{0.f};
  std::atomic<size_t> count_{0};
  std::mutex mu_;
  std::vector<int16_t> samples_;
  RecordError error_ = RecordError::None;
};

}  // namespace pebble
