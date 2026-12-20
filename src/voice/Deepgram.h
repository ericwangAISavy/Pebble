#pragma once
// Deepgram pre-recorded transcription over WinHTTP. The key comes from Windows Credential Manager.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace pebble {

constexpr wchar_t kDeepgramCredential[] = L"Pebble/Deepgram";

enum class SttError { None, NoKey, KeyRejected, NoCredit, NoConnection, Timeout, Busy, Server, BadResponse, Empty, Cancelled };

struct SttResult {
  int id = 0;
  SttError error = SttError::None;
  int status = 0;
  std::wstring transcript;
};

bool ReadDeepgramKey(std::wstring& key);  // false when the credential is missing or empty
bool HasDeepgramKey();
bool WriteDeepgramKey(const std::wstring& key);  // Windows Credential Manager, this user only
bool DeleteDeepgramKey();
// Self-test and unit tests use their own credential name so they never touch your real key.
void SetDeepgramCredentialTarget(const wchar_t* target);

enum class KeyCheck { Works, Rejected, Unreachable };
// Free authenticated request (lists projects); no audio, no transcription charge.
KeyCheck CheckDeepgramKey(std::wstring key, int* status = nullptr);
KeyCheck KeyCheckForStatus(int status);
std::wstring CleanKey(const std::wstring& pasted);  // trims spaces, quotes and a leading "Token "
SttError ErrorForStatus(int status);
// Parses a Deepgram response body; Empty when the transcript is blank, BadResponse when malformed.
SttError ParseDeepgramResponse(const std::string& utf8, std::wstring& transcript);
bool CanRetry(SttError e);  // worth resending the same audio

class TranscribeJob {
 public:
  static constexpr WPARAM kTranscribed = 2;  // lParam: SttResult* (the receiver deletes it)

  // Runs on a detached worker that owns the audio and key; both are wiped when it finishes.
  static std::shared_ptr<TranscribeJob> Start(HWND notify, UINT msg, int id, std::vector<uint8_t> wav, std::wstring key);
  static SttResult RunSync(const std::vector<uint8_t>& wav, std::wstring key);  // for --transcribe
  void Cancel();  // aborts the request; the result arrives as Cancelled and should be ignored

 private:
  SttResult Run(const std::vector<uint8_t>& wav, std::wstring& key);

  std::mutex mu_;
  HANDLE request_ = nullptr;  // HINTERNET of the in-flight request
  std::atomic<bool> cancelled_{false};
};

}  // namespace pebble
