// Pebble â€” a tiny always-on-top task companion. Tasks live in SQLite; --preview/--fixture use in-memory fixtures.
#include <windows.h>

#include <string>

#include "app/App.h"
#include "app/Update.h"
#include "app/Version.h"
#include "voice/Audio.h"
#include "voice/Json.h"

using namespace pebble;

namespace {

// A plain focusable window used by --selftest as "the app you were typing in".
int RunFocusDummy(HINSTANCE inst) {
  WNDCLASSEXW wc{sizeof(wc)};
  wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
    if (m == WM_DESTROY) PostQuitMessage(0);
    if (m == WM_SETFOCUS) SetFocus(GetWindow(h, GW_CHILD));
    return DefWindowProcW(h, m, w, l);
  };
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
  wc.lpszClassName = L"PebbleFocusDummy";
  RegisterClassExW(&wc);
  HWND w = CreateWindowExW(0, wc.lpszClassName, L"Pebble self-test: focus target", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           CW_USEDEFAULT, CW_USEDEFAULT, 520, 320, nullptr, nullptr, inst, nullptr);
  CreateWindowExW(0, L"EDIT", L"Typing here stands in for your work app.", WS_CHILD | WS_VISIBLE | ES_MULTILINE,
                  12, 12, 480, 240, w, nullptr, inst, nullptr);
  SetForegroundWindow(w);
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return 0;
}

void WriteReport(const std::wstring& path, const std::wstring& text) {
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"w, ccs=UTF-8") == 0 && f) {
    fputws(text.c_str(), f);
    fclose(f);
  }
}

// --voice-check: records 3 s into memory, reports length and loudness, then wipes it. Nothing is sent or saved.
int RunVoiceCheck(const std::wstring& outDir) {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  Recorder rec;
  std::wstring report;
  if (!rec.Start(nullptr, 0)) {
    RecordError e = RecordError::Failed;
    rec.Stop(&e);
    report = L"microphone=unavailable error=" + std::to_wstring(static_cast<int>(e)) + L"\n";
  } else {
    Sleep(3000);
    RecordError e = RecordError::None;
    std::vector<int16_t> s = rec.Stop(&e);
    wchar_t buf[200];
    swprintf_s(buf, L"microphone=ok seconds=%.2f samples=%zu peak_level=%.2f error=%d\n",
               static_cast<double>(s.size()) / kSpeechRate, s.size(), MeterLevel(PeakRms(s, kSpeechRate / 10)),
               static_cast<int>(e));
    report = buf;
    Wipe(s);
  }
  WriteReport((outDir.empty() ? std::wstring(L".") : outDir) + L"\\voice-check.txt", report);
  CoUninitialize();
  return 0;
}

// --transcribe=<file.wav>: sends a WAV file through the Deepgram client (needs the stored key).
int RunTranscribe(const std::wstring& wavPath, const std::wstring& outDir) {
  std::vector<uint8_t> wav;
  HANDLE h = CreateFileW(wavPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    LARGE_INTEGER size{};
    GetFileSizeEx(h, &size);
    if (size.QuadPart > 0 && size.QuadPart < (64 << 20)) {
      wav.resize(static_cast<size_t>(size.QuadPart));
      DWORD read = 0;
      ReadFile(h, wav.data(), static_cast<DWORD>(wav.size()), &read, nullptr);
      wav.resize(read);
    }
    CloseHandle(h);
  }
  std::wstring report;
  std::wstring key;
  if (wav.empty()) {
    report = L"error=cannot-read-wav\n";
  } else if (!ReadDeepgramKey(key)) {
    report = L"error=no-key (store it with: cmdkey /generic:Pebble/Deepgram /user:deepgram /pass)\n";
  } else {
    const SttResult r = TranscribeJob::RunSync(wav, std::move(key));
    report = L"status=" + std::to_wstring(r.status) + L" error=" + std::to_wstring(static_cast<int>(r.error)) +
             L"\ntranscript=" + r.transcript + L"\n";
  }
  Wipe(key);
  WriteReport((outDir.empty() ? std::wstring(L".") : outDir) + L"\\transcribe.txt", report);
  return 0;
}

// --parse=<text>: sorts one note through Claude Code exactly as the app would, without saving anything.
// --check-ai: what Settings shows for sorting, written to ai-check.txt (no prompt is sent).
int RunCheckAi(const std::wstring& outDir) {
  std::wstring report;
  for (Engine e : {Engine::Claude, Engine::Codex}) {
    const EngineStatus st = CheckEngine(e);
    report += std::wstring(e == Engine::Claude ? L"[claude]" : L"[codex]") + L"\ninstalled=" +
              (st.installed ? L"yes" : L"no") + L"\nexe=" + st.exe + L"\nversion=" + st.version +
              L"\nsignInKnown=" + (st.signInKnown ? L"yes" : L"no") + L"\nsignedIn=" + (st.signedIn ? L"yes" : L"no") +
              L"\nplan=" + st.plan + L"\ndaysLeft=" + std::to_wstring(st.daysLeft) + L"\nproblem=" + st.problem + L"\n";
  }
  report += L"[claude-app-copy]\nexe=" + FindClaudeAppCopy() + L"\n";
  WriteReport((outDir.empty() ? std::wstring(L".") : outDir) + L"\\ai-check.txt", report);
  return 0;
}

// --check-update: what the updater sees on GitHub right now, written to update-check.txt. Downloads
// only if a newer release exists (and then only stages it; nothing is installed).
int RunCheckUpdate(const std::wstring& outDir) {
  const UpdateOutcome o = CheckAndStage(PEBBLE_VERSION);
  const wchar_t* names[] = {L"up-to-date", L"staged", L"offline", L"bad-release", L"bad-download", L"cant-write"};
  WriteReport((outDir.empty() ? std::wstring(L".") : outDir) + L"\\update-check.txt",
              std::wstring(L"current=") + PEBBLE_VERSION + L"\nresult=" + names[static_cast<int>(o.result)] +
                  L"\nversion=" + o.version + L"\nstaged=" + o.staged + L"\n");
  return 0;
}

int RunParse(const std::wstring& note, const std::wstring& claudeExe, const std::wstring& outDir) {
  const SystemClock clock;
  const LocalTime now = clock.Now();
  AiRunOptions o;
  o.exe = claudeExe.empty() ? FindClaude() : claudeExe;
  o.keepRaw = true;
  const AiResult r = ParseJob::RunSync(note, {L"Work", L"Shopping", L"Personal"}, now, o);
  std::wstring report = L"exe=" + o.exe + L"\nerror=" + std::to_wstring(static_cast<int>(r.error)) + L" ms=" +
                        std::to_wstring(r.ms) + L"\ndetail=" + r.detail + L"\n";
  for (const AiItem& it : r.items) {
    wchar_t when[64] = L"";
    if (it.hasDay) {
      int y;
      unsigned m, d;
      CivilFromDays(it.day, y, m, d);
      swprintf_s(when, L" %04d-%02u-%02u", y, m, d);
      if (it.hasTime) swprintf_s(when + wcslen(when), 64 - wcslen(when), L" %02d:%02d", it.minute / 60, it.minute % 60);
    }
    std::wstring extra = it.priority == 3 ? L" | High" : it.priority == 1 ? L" | Low" : L" | Medium";
    if (it.urgent) extra += L" | urgent";
    auto date = [](int64_t day) {
      int y;
      unsigned m, d;
      CivilFromDays(day, y, m, d);
      wchar_t b[16];
      swprintf_s(b, L"%04d-%02u-%02u", y, m, d);
      return std::wstring(b);
    };
    if (it.hasDue) extra += L" | due " + date(it.dueDay);
    if (it.hasDueTime) {
      wchar_t b[8];
      swprintf_s(b, L" %02d:%02d", it.dueMinute / 60, it.dueMinute % 60);
      extra += b;
    }
    if (it.hasStart) extra += L" | starts " + date(it.startDay);
    report += L"item=" + it.title + L" | " + it.category + (it.sure ? L"" : L" (unsure)") + when + extra + L"\n";
  }
  report += L"raw=" + FromUtf8(r.raw) + L"\n";
  WriteReport((outDir.empty() ? std::wstring(L".") : outDir) + L"\\parse.txt", report);
  return r.error == AiError::None ? 0 : 2;
}

std::wstring Value(const std::wstring& arg, const wchar_t* key) {
  const std::wstring k = key;
  return arg.rfind(k, 0) == 0 ? arg.substr(k.size()) : std::wstring();
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  Options opt;
  bool voiceCheck = false, checkAi = false, checkUpdate = false;
  DWORD afterUpdate = 0;  // the copy that just installed an update: wait for it to exit first
  std::wstring transcribe, parse;
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  for (int i = 1; i < argc; ++i) {
    const std::wstring a = argv[i];
    if (a == L"--focus-dummy") return RunFocusDummy(inst);
    if (a == L"--preview") opt.preview = true;
    else if (a == L"--frozen") opt.frozenClock = true;
    else if (a == L"--selftest") opt.selfTest = opt.preview = opt.frozenClock = true;
    else if (a == L"--shots") opt.selfTest = opt.shots = opt.preview = opt.frozenClock = true;
    else if (a == L"--drag") opt.selfTest = opt.dragTest = opt.preview = opt.frozenClock = true;
    else if (a == L"--voice=fail") opt.voiceFail = true;
    else if (!Value(a, L"--fixture=").empty()) {
      opt.fixtureGiven = ParseFixture(Value(a, L"--fixture="), opt.fixture);
    } else if (!Value(a, L"--perf-log=").empty()) opt.perfLog = Value(a, L"--perf-log=");
    else if (!Value(a, L"--out=").empty()) opt.outDir = Value(a, L"--out=");
    else if (!Value(a, L"--db=").empty()) opt.dbPath = Value(a, L"--db=");
    else if (a == L"--voice-check") voiceCheck = true;
    else if (a == L"--check-ai") checkAi = true;
    else if (a == L"--check-update") checkUpdate = true;
    else if (!Value(a, L"--transcribe=").empty()) transcribe = Value(a, L"--transcribe=");
    else if (!Value(a, L"--parse=").empty()) parse = Value(a, L"--parse=");
    else if (!Value(a, L"--claude=").empty()) opt.claudeExe = Value(a, L"--claude=");
    else if (!Value(a, L"--after-update=").empty()) afterUpdate = static_cast<DWORD>(_wtoi(Value(a, L"--after-update=").c_str()));
  }
  LocalFree(argv);
  if (voiceCheck) return RunVoiceCheck(opt.outDir);
  if (!transcribe.empty()) return RunTranscribe(transcribe, opt.outDir);
  if (!parse.empty()) return RunParse(parse, opt.claudeExe, opt.outDir);
  if (checkAi) return RunCheckAi(opt.outDir);
  if (checkUpdate) return RunCheckUpdate(opt.outDir);
  if (opt.selfTest && opt.outDir.empty()) opt.outDir = L"selftest";

  // One resting Pebble per session (the self-test may run beside a normal instance).
  HANDLE single = nullptr;
  if (afterUpdate) {
    if (HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, afterUpdate)) {
      WaitForSingleObject(old, 15000);
      CloseHandle(old);
    }
  }
  if (!opt.selfTest) {
    single = CreateMutexW(nullptr, TRUE, L"Local\\Pebble.Prototype");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
      // Already running: ask that Pebble to show itself instead of starting quietly doing nothing.
      if (HWND existing = FindWindowW(L"PebbleSurface", nullptr))
        PostMessageW(existing, RegisterWindowMessageW(L"Pebble.ShowExisting"), 0, 0);
      CloseHandle(single);
      return 0;
    }
  }
  App app;
  const int code = app.Run(opt);
  if (single) CloseHandle(single);
  return code;
}
