#include "Recorder.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include "Audio.h"

using Microsoft::WRL::ComPtr;

namespace pebble {

namespace {

enum class SampleKind { Float32, Int16, Int24, Int32, Unsupported };

SampleKind KindOf(const WAVEFORMATEX* f) {
  WORD tag = f->wFormatTag;
  if (tag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22)
    tag = static_cast<WORD>(reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(f)->SubFormat.Data1);
  if (tag == WAVE_FORMAT_IEEE_FLOAT && f->wBitsPerSample == 32) return SampleKind::Float32;
  if (tag == WAVE_FORMAT_PCM) {
    if (f->wBitsPerSample == 16) return SampleKind::Int16;
    if (f->wBitsPerSample == 24) return SampleKind::Int24;
    if (f->wBitsPerSample == 32) return SampleKind::Int32;
  }
  return SampleKind::Unsupported;
}

void ToFloat(const BYTE* data, size_t samples, SampleKind kind, std::vector<float>& out) {
  out.resize(samples);
  for (size_t i = 0; i < samples; ++i) {
    switch (kind) {
      case SampleKind::Float32: out[i] = reinterpret_cast<const float*>(data)[i]; break;
      case SampleKind::Int16: out[i] = reinterpret_cast<const int16_t*>(data)[i] / 32768.f; break;
      case SampleKind::Int24: {
        const BYTE* p = data + i * 3;
        const int32_t v = (static_cast<int32_t>(p[2]) << 24 | p[1] << 16 | p[0] << 8) >> 8;
        out[i] = v / 8388608.f;
        break;
      }
      case SampleKind::Int32: out[i] = reinterpret_cast<const int32_t*>(data)[i] / 2147483648.f; break;
      default: out[i] = 0; break;
    }
  }
}

}  // namespace

Recorder::~Recorder() { Stop(); }

double Recorder::Seconds() const { return static_cast<double>(count_.load()) / kSpeechRate; }

bool Recorder::Start(HWND notify, UINT msg) {
  if (thread_.joinable()) Stop();
  stop_ = false;
  level_ = 0.f;
  count_ = 0;
  {
    std::lock_guard<std::mutex> lock(mu_);
    Wipe(samples_);
    error_ = RecordError::None;
  }
  HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  thread_ = std::thread(&Recorder::Run, this, notify, msg, ready);
  WaitForSingleObject(ready, INFINITE);  // signalled exactly once: device started, or failed
  CloseHandle(ready);
  if (!running_) {
    if (thread_.joinable()) thread_.join();
    return false;
  }
  return true;
}

std::vector<int16_t> Recorder::Stop(RecordError* error) {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
  level_ = 0.f;
  std::lock_guard<std::mutex> lock(mu_);
  if (error) *error = error_;
  return std::move(samples_);
}

void Recorder::Run(HWND notify, UINT msg, HANDLE ready) {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  RecordError err = RecordError::None;
  bool capped = false;
  {
    ComPtr<IMMDeviceEnumerator> en;
    ComPtr<IMMDevice> dev;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    WAVEFORMATEX* fmt = nullptr;
    HANDLE evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    SampleKind kind = SampleKind::Unsupported;

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    if (SUCCEEDED(hr)) hr = en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev);
    if (hr == E_NOTFOUND) err = RecordError::NoMicrophone;
    if (SUCCEEDED(hr)) hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client);
    if (SUCCEEDED(hr)) hr = client->GetMixFormat(&fmt);
    if (SUCCEEDED(hr)) {
      kind = KindOf(fmt);
      if (kind == SampleKind::Unsupported) hr = E_FAIL;
    }
    if (SUCCEEDED(hr))
      hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 2000000, 0, fmt, nullptr);
    if (hr == E_ACCESSDENIED) err = RecordError::Denied;  // Settings > Privacy > Microphone
    if (SUCCEEDED(hr)) hr = client->SetEventHandle(evt);
    if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(&capture));
    if (SUCCEEDED(hr)) hr = client->Start();

    if (FAILED(hr)) {
      if (err == RecordError::None) err = RecordError::Failed;
      {
        std::lock_guard<std::mutex> lock(mu_);
        error_ = err;
      }
      SetEvent(ready);  // the only signal on this path; Start closes the handle after it
    } else {
      running_ = true;
      SetEvent(ready);
      Resampler rs(static_cast<int>(fmt->nSamplesPerSec));
      const int channels = fmt->nChannels;
      std::vector<float> f;
      std::vector<int16_t> chunk;
      const size_t cap = static_cast<size_t>(kMaxSeconds) * kSpeechRate;
      while (!stop_) {
        WaitForSingleObject(evt, 200);
        UINT32 packet = 0;
        while (SUCCEEDED(hr = capture->GetNextPacketSize(&packet)) && packet > 0) {
          BYTE* data = nullptr;
          UINT32 frames = 0;
          DWORD flags = 0;
          if (FAILED(hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
          if (flags & AUDCLNT_BUFFERFLAGS_SILENT) f.assign(static_cast<size_t>(frames) * channels, 0.f);
          else ToFloat(data, static_cast<size_t>(frames) * channels, kind, f);
          capture->ReleaseBuffer(frames);
          chunk.clear();
          rs.Push(f.data(), frames, channels, chunk);
          if (!chunk.empty()) level_ = MeterLevel(Rms(chunk.data(), chunk.size()));
          std::lock_guard<std::mutex> lock(mu_);
          samples_.insert(samples_.end(), chunk.begin(), chunk.end());
          count_ = samples_.size();
        }
        if (FAILED(hr)) {
          err = hr == AUDCLNT_E_DEVICE_INVALIDATED ? RecordError::DeviceLost : RecordError::Failed;
          break;
        }
        if (count_ >= cap) {
          capped = true;
          break;
        }
      }
      client->Stop();
      if (!f.empty()) SecureZeroMemory(f.data(), f.size() * sizeof(float));
      if (!chunk.empty()) SecureZeroMemory(chunk.data(), chunk.size() * sizeof(int16_t));
    }
    if (fmt) CoTaskMemFree(fmt);
    CloseHandle(evt);
  }
  {
    std::lock_guard<std::mutex> lock(mu_);
    error_ = err;
  }
  const bool wasRunning = running_;
  running_ = false;
  if (wasRunning && !stop_ && (capped || err != RecordError::None))
    PostMessageW(notify, msg, kRecordStopped, static_cast<LPARAM>(err));
  CoUninitialize();
}

}  // namespace pebble
