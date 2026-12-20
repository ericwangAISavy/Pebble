#include "Deepgram.h"

#include <thread>

#include <wincred.h>
#include <winhttp.h>

#include "Audio.h"
#include "Json.h"

namespace pebble {

namespace {

constexpr wchar_t kHost[] = L"api.deepgram.com";
// nova-3, formatted; mip_opt_out asks Deepgram not to keep the audio for model improvement.
constexpr wchar_t kPath[] = L"/v1/listen?model=nova-3&smart_format=true&language=en&mip_opt_out=true";
constexpr size_t kMaxBody = 1 << 20;

std::wstring TrimWs(const std::wstring& s) {
  size_t a = 0, b = s.size();
  while (a < b && iswspace(s[a])) ++a;
  while (b > a && iswspace(s[b - 1])) --b;
  return s.substr(a, b - a);
}

}  // namespace

namespace {
const wchar_t* g_target = kDeepgramCredential;
}

void SetDeepgramCredentialTarget(const wchar_t* target) { g_target = target ? target : kDeepgramCredential; }

bool HasDeepgramKey() {
  std::wstring k;
  const bool has = ReadDeepgramKey(k);
  Wipe(k);
  return has;
}

std::wstring CleanKey(const std::wstring& pasted) {
  std::wstring k = TrimWs(pasted);
  auto strip = [&](wchar_t a, wchar_t b) {
    if (k.size() >= 2 && k.front() == a && k.back() == b) k = TrimWs(k.substr(1, k.size() - 2));
  };
  strip(L'"', L'"');
  strip(L'\'', L'\'');
  if (k.size() > 6 && _wcsnicmp(k.c_str(), L"Token ", 6) == 0) k = TrimWs(k.substr(6));
  return k;
}

bool WriteDeepgramKey(const std::wstring& key) {
  if (key.empty()) return false;
  CREDENTIALW c{};
  c.Type = CRED_TYPE_GENERIC;
  c.TargetName = const_cast<wchar_t*>(g_target);
  c.UserName = const_cast<wchar_t*>(L"deepgram");
  c.CredentialBlobSize = static_cast<DWORD>(key.size() * sizeof(wchar_t));
  c.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<wchar_t*>(key.data()));
  c.Persist = CRED_PERSIST_LOCAL_MACHINE;  // this Windows user on this PC; not roamed
  return CredWriteW(&c, 0) != FALSE;
}

bool DeleteDeepgramKey() { return CredDeleteW(g_target, CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND; }

// 401 means the key itself is wrong. 403 means Deepgram knows the key but it may not list projects:
// keys limited to transcription are like that, so it counts as working. Anything else is unconfirmed.
KeyCheck KeyCheckForStatus(int status) {
  if ((status >= 200 && status < 300) || status == 403) return KeyCheck::Works;
  if (status == 401) return KeyCheck::Rejected;
  return KeyCheck::Unreachable;
}

KeyCheck CheckDeepgramKey(std::wstring key, int* statusOut) {
  KeyCheck result = KeyCheck::Unreachable;
  if (statusOut) *statusOut = 0;
  HINTERNET session = WinHttpOpen(L"Pebble/0.2", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
  HINTERNET connect = session ? WinHttpConnect(session, kHost, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
  HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", L"/v1/projects", nullptr, WINHTTP_NO_REFERER,
                                                   WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                              : nullptr;
  if (request) {
    WinHttpSetTimeouts(request, 8000, 8000, 10000, 10000);
    std::wstring headers = L"Authorization: Token " + key + L"\r\n";
    if (WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr)) {
      DWORD status = 0, len = sizeof(status);
      WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                          &status, &len, WINHTTP_NO_HEADER_INDEX);
      if (statusOut) *statusOut = static_cast<int>(status);
      result = KeyCheckForStatus(static_cast<int>(status));
    }
    Wipe(headers);
    WinHttpCloseHandle(request);
  }
  if (connect) WinHttpCloseHandle(connect);
  if (session) WinHttpCloseHandle(session);
  Wipe(key);
  return result;
}

bool ReadDeepgramKey(std::wstring& key) {
  key.clear();
  PCREDENTIALW cred = nullptr;
  if (!CredReadW(g_target, CRED_TYPE_GENERIC, 0, &cred)) return false;
  const BYTE* blob = cred->CredentialBlob;
  const DWORD size = cred->CredentialBlobSize;
  // cmdkey and the Credential Manager UI store UTF-16; tools that write bytes usually use UTF-8.
  if (size >= 2 && size % 2 == 0 && blob[1] == 0) {
    key.assign(reinterpret_cast<const wchar_t*>(blob), size / 2);
  } else if (size > 0) {
    key = FromUtf8(std::string(reinterpret_cast<const char*>(blob), size));
  }
  if (size) SecureZeroMemory(cred->CredentialBlob, size);
  CredFree(cred);
  std::wstring trimmed = TrimWs(key);
  Wipe(key);
  key = std::move(trimmed);
  return !key.empty();
}

SttError ErrorForStatus(int status) {
  if (status >= 200 && status < 300) return SttError::None;
  if (status == 401 || status == 403) return SttError::KeyRejected;
  if (status == 402) return SttError::NoCredit;
  if (status == 408 || status == 504) return SttError::Timeout;
  if (status == 429) return SttError::Busy;
  if (status >= 500) return SttError::Server;
  return SttError::BadResponse;
}

bool CanRetry(SttError e) {
  return e == SttError::NoConnection || e == SttError::Timeout || e == SttError::Busy || e == SttError::Server;
}

SttError ParseDeepgramResponse(const std::string& utf8, std::wstring& transcript) {
  transcript.clear();
  Json doc;
  if (!ParseJson(FromUtf8(utf8), doc)) return SttError::BadResponse;
  const Json* results = doc.Get(L"results");
  const Json* channel = results && results->Get(L"channels") ? results->Get(L"channels")->At(0) : nullptr;
  const Json* alt = channel && channel->Get(L"alternatives") ? channel->Get(L"alternatives")->At(0) : nullptr;
  const Json* text = alt ? alt->Get(L"transcript") : nullptr;
  if (!text || !text->IsString()) return SttError::BadResponse;
  transcript = TrimWs(text->s);
  return transcript.empty() ? SttError::Empty : SttError::None;
}

std::shared_ptr<TranscribeJob> TranscribeJob::Start(HWND notify, UINT msg, int id, std::vector<uint8_t> wav,
                                                    std::wstring key) {
  auto job = std::make_shared<TranscribeJob>();
  std::thread([job, notify, msg, id, wav = std::move(wav), key = std::move(key)]() mutable {
    auto* r = new SttResult(job->Run(wav, key));
    r->id = id;
    Wipe(wav);
    Wipe(key);
    if (!PostMessageW(notify, msg, kTranscribed, reinterpret_cast<LPARAM>(r))) delete r;
  }).detach();
  return job;
}

SttResult TranscribeJob::RunSync(const std::vector<uint8_t>& wav, std::wstring key) {
  TranscribeJob job;
  SttResult r = job.Run(wav, key);
  Wipe(key);
  return r;
}

void TranscribeJob::Cancel() {
  std::lock_guard<std::mutex> lock(mu_);
  cancelled_ = true;
  if (request_) {
    WinHttpCloseHandle(request_);  // makes the blocking WinHTTP call on the worker return
    request_ = nullptr;
  }
}

SttResult TranscribeJob::Run(const std::vector<uint8_t>& wav, std::wstring& key) {
  SttResult res;
  if (key.empty()) {
    res.error = SttError::NoKey;
    return res;
  }
  HINTERNET session = WinHttpOpen(L"Pebble/0.2", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session)
    session = WinHttpOpen(L"Pebble/0.2", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0);
  HINTERNET connect = session ? WinHttpConnect(session, kHost, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
  HINTERNET request = connect ? WinHttpOpenRequest(connect, L"POST", kPath, nullptr, WINHTTP_NO_REFERER,
                                                   WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                              : nullptr;
  if (session) WinHttpSetTimeouts(session, 10000, 10000, 30000, 30000);
  if (request) WinHttpSetTimeouts(request, 10000, 10000, 30000, 30000);
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (cancelled_ && request) {
      WinHttpCloseHandle(request);
      request = nullptr;
    }
    request_ = request;
  }

  bool ok = request != nullptr;
  if (ok) {
    std::wstring headers = L"Authorization: Token " + key + L"\r\nContent-Type: audio/wav\r\n";
    const DWORD size = static_cast<DWORD>(wav.size());
    ok = WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1L), const_cast<uint8_t*>(wav.data()), size,
                            size, 0) &&
         !cancelled_ && WinHttpReceiveResponse(request, nullptr);
    Wipe(headers);
  }
  Wipe(key);
  const DWORD lastError = GetLastError();

  std::string body;
  if (ok && !cancelled_) {
    DWORD status = 0, len = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &len, WINHTTP_NO_HEADER_INDEX);
    res.status = static_cast<int>(status);
    DWORD avail = 0;
    while (!cancelled_ && WinHttpQueryDataAvailable(request, &avail) && avail > 0 && body.size() < kMaxBody) {
      const size_t at = body.size();
      body.resize(at + avail);
      DWORD read = 0;
      if (!WinHttpReadData(request, &body[at], avail, &read)) {
        ok = false;
        break;
      }
      body.resize(at + read);
      if (read == 0) break;
    }
  }

  {
    std::lock_guard<std::mutex> lock(mu_);
    if (request_) WinHttpCloseHandle(request_);
    request_ = nullptr;
  }
  if (connect) WinHttpCloseHandle(connect);
  if (session) WinHttpCloseHandle(session);

  if (cancelled_) {
    res.error = SttError::Cancelled;
  } else if (!ok) {
    res.error = lastError == ERROR_WINHTTP_TIMEOUT ? SttError::Timeout : SttError::NoConnection;
  } else if ((res.error = ErrorForStatus(res.status)) == SttError::None) {
    res.error = ParseDeepgramResponse(body, res.transcript);
  }
  return res;
}

}  // namespace pebble
