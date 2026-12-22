#include "App.h"

#include "DarkUi.h"
#include "Startup.h"
#include "Update.h"
#include "Version.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <imm.h>
#include <shellscalingapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <thread>

#include "../model/Format.h"
#include "../ui/Icons.h"
#include "../ui/Theme.h"
#include "../voice/Audio.h"

namespace pebble {

namespace {
App* g_app = nullptr;

constexpr UINT WM_APP_OUTSIDE = WM_APP + 1;
constexpr UINT WM_APP_TRAY = WM_APP + 2;
constexpr UINT WM_APP_FOREGROUND = WM_APP + 3;
constexpr UINT WM_APP_VOICE = WM_APP + 4;
constexpr UINT WM_APP_AI = WM_APP + 5;
constexpr UINT WM_APP_ENGINE = WM_APP + 6;  // lp: EngineStatus* (receiver deletes)
constexpr UINT WM_APP_UPDATE = WM_APP + 7;  // lp: UpdateOutcome* (receiver deletes)
constexpr UINT kFirstUpdateCheckMs = 60 * 1000, kUpdateEveryMs = 6 * 60 * 60 * 1000;
constexpr double kRestartAfterIdleMs = 2 * 60 * 1000;  // untouched this long, Pebble restarts into an update

constexpr UINT_PTR kTimerMinute = 1, kTimerFlash = 2, kTimerHover = 3, kTimerVoice = 4, kTimerTranscribe = 5,
                     kTimerRaise = 6, kTimerFrame = 7, kTimerIdle = 8, kTimerAmbient = 9, kTimerAmbientSoon = 10,
                     kTimerUpdate = 11, kTimerUpdateIdle = 12, kTimerRowDrag = 13;
constexpr UINT kAmbientEveryMs = 2500;  // the background is re-read this often while Pebble is shown
constexpr double kIdleDelayMs = 1500;  // Pebble settles to its idle opacity this long after use
constexpr int kHotkeyCapture = 1;

enum MenuId : UINT {
  IDM_TOGGLE = 100, IDM_OPEN, IDM_CAPTURE, IDM_PIN, IDM_RESET, IDM_ADVANCE, IDM_REWIND, IDM_VOICEFAIL, IDM_QUIT, IDM_SETTINGS, IDM_UNDO,
  IDM_TUCK
};

bool KeyDown(int vk) { return (GetKeyState(vk) & 0x8000) != 0; }

void SetClipboard(HWND hwnd, const std::wstring& s) {
  if (!OpenClipboard(hwnd)) return;
  EmptyClipboard();
  if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t))) {
    memcpy(GlobalLock(mem), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(mem);
    if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
  }
  CloseClipboard();
}

std::wstring GetClipboard(HWND hwnd) {
  std::wstring out;
  if (!OpenClipboard(hwnd)) return out;
  if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
    if (auto* p = static_cast<const wchar_t*>(GlobalLock(h))) {
      out = p;
      GlobalUnlock(h);
    }
  }
  CloseClipboard();
  return out;
}
}  // namespace

// ---------------------------------------------------------------- setup

int App::Run(const Options& opt) {
  opt_ = opt;
  g_app = this;
  inst_ = GetModuleHandleW(nullptr);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  if (opt.preview) clock_ = std::make_unique<PreviewClock>(PreviewStart(), opt.frozenClock);
  else clock_ = std::make_unique<SystemClock>();
  voice_.failNext = opt.voiceFail;
  realVoice_ = !opt.preview && !opt.fixtureGiven;
  ui_.voiceSimulated = !realVoice_;
  realAi_ = realVoice_ || !opt.claudeExe.empty();

  BOOL anim = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0);
  ui_.reducedMotion = !anim;
  ReadOsAppearance();
  showExisting_ = RegisterWindowMessageW(L"Pebble.ShowExisting");

  if (!gfx_.Init() || !CreateWindowAndDevice()) return 1;
  LoadData();
  LoadPrefs();
  engagedAt_ = MotionNow();  // starts fully visible, then settles to the idle opacity
  if (ambientOn_ && !opt_.selfTest) {
    SetTimer(hwnd_, kTimerAmbient, kAmbientEveryMs, nullptr);
    SoonSampleAmbient();
  }
  PumpAi();  // captures left unsorted by the last session
  if (!opt_.selfTest) CheckEngineSoon();
  if (persistent_ && !opt_.selfTest) {
    RemoveOldCopy(ThisExe());  // left by the last update
    const std::wstring updated = db_.GetPref("updated_to");
    if (!updated.empty()) {
      db_.SetPref("updated_to", L"");
      if (updated == PEBBLE_VERSION) ShowFlash(L"Updated to Pebble " + updated, false, false, 4000);
    }
    if (autoUpdate_) SetTimer(hwnd_, kTimerUpdate, kFirstUpdateCheckMs, nullptr);
  }
  if ((opt.preview || opt.fixtureGiven) && opt.fixture == FixtureKind::Edge) {
    UINT dpi = 96;
    const RectI work = WorkArea(&dpi);
    const int m = static_cast<int>(std::lround(theme::ScreenMargin * dpi / 96.f * theme::UiScale));
    anchor_ = {work.l, work.b - m, HAlign::Left, VAlign::Bottom};
    anchorSet_ = true;
  }

  RegisterShortcut();
  taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
  // The tray and the windows show Pebble's own logo, the same one as Pebble.exe (assets\pebble.ico).
  darkui::EnableDarkMenus();
  HINSTANCE inst = GetModuleHandleW(nullptr);
  if (FAILED(LoadIconMetric(inst, MAKEINTRESOURCEW(1), LIM_SMALL, &trayIcon_))) trayIcon_ = nullptr;
  if (FAILED(LoadIconMetric(inst, MAKEINTRESOURCEW(1), LIM_LARGE, &icon_))) icon_ = nullptr;
  if (!icon_) icon_ = MakeIcon(GetSystemMetrics(SM_CXSMICON) * 2);
  if (!trayIcon_) trayIcon_ = icon_;
  AddTrayIcon();
  if (!storageWarning_.empty()) {
    Notify(L"Pebble couldn't open your tasks", storageWarning_);
  } else if (!hotkeyOk_ || ui_.shortcutLabel != L"Ctrl+Alt+Space") {
    Notify(L"Ctrl+Alt+Space is taken by another app",
           hotkeyOk_ ? L"Pebble is using " + ui_.shortcutLabel + L" to capture instead."
                     : L"No capture shortcut was free. Use the tray menu to capture.");
  }
  fgHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, ForegroundHook, 0, 0,
                            WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

  Render();
  ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
  RaiseTopmost();
  ArmMinuteTimer();

  int code = 0;
  if (opt.selfTest) {
    code = opt.dragTest ? RunDrag(*this) : opt.shots ? RunShots(*this) : RunSelfTest(*this);
    DestroyWindow(hwnd_);
  }
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (settings_.hwnd() && IsDialogMessageW(settings_.hwnd(), &msg)) continue;  // Tab, Enter, Esc
    if (editor_.hwnd() && IsDialogMessageW(editor_.hwnd(), &msg)) continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  gfx_.ReleaseImages();  // before COM goes: the images belong to WIC
  CoUninitialize();
  return opt.selfTest ? code : static_cast<int>(msg.wParam);
}

// Preferred shortcut first; fall back when another app already owns it.
void App::RegisterShortcut() {
  struct Candidate { UINT mods, vk; const wchar_t* label; };
  const Candidate list[] = {
      {MOD_CONTROL | MOD_ALT, VK_SPACE, L"Ctrl+Alt+Space"},
      {MOD_CONTROL | MOD_SHIFT, VK_SPACE, L"Ctrl+Shift+Space"},
      {MOD_WIN | MOD_ALT, VK_SPACE, L"Win+Alt+Space"},
      {MOD_CONTROL | MOD_ALT, 'N', L"Ctrl+Alt+N"},
  };
  for (const auto& c : list) {
    if (RegisterHotKey(hwnd_, kHotkeyCapture, c.mods | MOD_NOREPEAT, c.vk)) {
      hotkeyOk_ = true;
      hotkeyMods_ = c.mods;
      hotkeyVk_ = c.vk;
      ui_.shortcutLabel = c.label;
      return;
    }
  }
  ui_.shortcutLabel = L"the tray menu";
}

// Stay above other always-on-top windows without activating.
void App::RaiseTopmost() {
  SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

bool App::CreateWindowAndDevice() {
  WNDCLASSEXW wc{sizeof(wc)};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst_;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = L"PebbleSurface";
  RegisterClassExW(&wc);
  hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName,
                          L"Pebble", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst_, this);
  return hwnd_ != nullptr;
}

// Tray balloon: informs without taking focus.
void App::Notify(const wchar_t* title, const std::wstring& text) {
  nid_.uFlags = NIF_INFO;
  wcsncpy_s(nid_.szInfoTitle, title, _TRUNCATE);
  wcsncpy_s(nid_.szInfo, text.c_str(), _TRUNCATE);
  Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

// Fixtures run on a private in-memory database so previews and tests never touch real tasks.
void App::LoadData() {
  if (opt_.preview || opt_.fixtureGiven) {
    LoadFixture(store_, opt_.fixture, clock_->Now().day);
    persistent_ = false;
    if (!db_.Open(L":memory:") || !db_.ReplaceAll(store_)) storageWarning_ = db_.Error();
  } else {
    OpenUserData();
  }
  ui_.edit.Clear();
  ui_.scroll = 0;
  ui_.tab = Tab::Today;
  ui_.completedOpen = false;
  ui_.flash.clear();
  ui_.peek = false;
}

void App::LoadData(FixtureKind kind) {
  opt_.fixture = kind;
  opt_.fixtureGiven = true;
  LoadData();
}

void App::OpenUserData() {
  const std::wstring path = opt_.dbPath.empty() ? DefaultDbPath() : opt_.dbPath;
  if (db_.Open(path) && (!db_.Created() || db_.SeedDefaults()) && db_.Load(store_)) {
    persistent_ = true;
    RecoverPending();
    return;
  }
  // Never overwrite a file we couldn't read: run this session in memory and say so.
  storageWarning_ = L"Changes this session won't be saved. " + db_.Error();
  persistent_ = false;
  if (db_.Open(L":memory:") && db_.SeedDefaults()) db_.Load(store_);
}

// A capture saved before a crash or exit, but not yet turned into tasks, is finished now:
// explicit "#category" captures directly, the rest by queueing them for Claude again.
void App::RecoverPending() {
  aiQueue_.clear();
  const int64_t today = clock_->Now().day;
  for (const PendingCapture& pc : db_.Pending()) {
    const ParsedCapture p = ParseCapture(store_, pc.text, today);
    if (p.title.empty()) {
      db_.MarkCaptureFailed(pc.id);
      continue;
    }
    if (realAi_ && !p.Explicit()) {
      aiQueue_.push_back({pc.id, pc.text});
      continue;
    }
    std::vector<Task> made;
    if (db_.ApplyCapture(pc.id, {TypedTask(p, today)}, &made))
      for (auto& t : made) store_.Put(t);
  }
}

bool App::SetTaskDone(int id, bool done) {
  const int64_t today = clock_->Now().day;
  if (!db_.SetDone(id, done, today)) {
    Notify(L"Pebble couldn't save that change", db_.Error());
    return false;
  }
  store_.SetDone(id, done, today);
  return true;
}

// ---------------------------------------------------------------- placement & rendering

RectI App::WorkArea(UINT* dpi) const {
  HMONITOR mon = anchorSet_ ? MonitorFromPoint({anchor_.x, anchor_.y}, MONITOR_DEFAULTTONEAREST)
                            : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(mon, &mi);
  UINT dx = 96, dy = 96;
  if (FAILED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy))) dx = 96;
  if (dpi) *dpi = dx;
  return {mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom};
}

void App::EnsureAnchorOnScreen() {
  UINT dpi = 96;
  const RectI work = WorkArea(&dpi);
  anchor_ = ClampAnchor(anchor_, work, static_cast<int>(std::lround(theme::ScreenMargin * dpi / 96.f * theme::UiScale)));
}

void App::ResetPosition() {
  anchorSet_ = false;
  UINT dpi = 96;
  const RectI work = WorkArea(&dpi);
  anchor_ = DefaultDock(work, static_cast<int>(std::lround(theme::ScreenMargin * dpi / 96.f * theme::UiScale)));
  // The self-test sits lower than a normal Pebble so the two never overlap when both run.
  if (opt_.selfTest) anchor_.y += static_cast<int>(std::lround(140 * dpi / 96.f * theme::UiScale));
  anchorSet_ = true;
  Render();
}

bool App::EnsureSurface(int w, int h, bool exact) {
  if (!memDC_) memDC_ = CreateCompatibleDC(nullptr);
  // While a morph runs the bitmap only grows (no reallocation every frame); at rest it fits exactly.
  if (!dib_ || w > dibW_ || h > dibH_ || (exact && (w != dibW_ || h != dibH_))) {
    if (!exact) {
      w = std::max(w, dibW_);
      h = std::max(h, dibH_);
    }
    if (dib_) {
      SelectObject(memDC_, oldBmp_);
      DeleteObject(dib_);
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    dib_ = CreateDIBSection(memDC_, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib_) return false;
    bits_ = bits;
    oldBmp_ = SelectObject(memDC_, dib_);
    dibW_ = w;
    dibH_ = h;
  }
  if (!rt_) {
    const auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(gfx_.Factory()->CreateDCRenderTarget(&props, &rt_))) return false;
  }
  return true;
}

double App::MotionNow() const {
  static LARGE_INTEGER freq = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return f;
  }();
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
}

void App::DockAfterDrag() {
  UINT dpi = 96;
  const RectI work = WorkArea(&dpi);
  const int margin = static_cast<int>(std::lround(theme::ScreenMargin * scale_));
  const int sh = static_cast<int>(std::lround(theme::StripH * scale_));
  const int top = anchor_.v == VAlign::Top ? visual_.t : visual_.b - sh;
  const Anchor next = DockFromStrip({visual_.l, top, visual_.r, top + sh}, work);
  if (next.h != anchor_.h) motion_.Set(MKey("dock.flip"), 0.3f);  // the layout mirrors as it arrives
  anchor_ = next;
  const RectI docked = PlaceDocked(anchor_, visual_.W(), visual_.H(), work, margin);
  motion_.Set(MKey("dock.dx"), static_cast<float>(visual_.l - docked.l));
  motion_.Set(MKey("dock.dy"), static_cast<float>(visual_.t - docked.t));
  SavePrefs();
  SetTimer(hwnd_, kTimerAmbientSoon, 450, nullptr);  // once it has glided to its new place
  Render();
}

void App::ScheduleFrames() {
  const bool want = motion_.Animating();
  // ~60 frames a second while something moves; ~30 for slow breathing alone.
  const UINT interval = motion_.OnlySlow() ? 33 : 15;
  if (want && (!animTimer_ || interval != animInterval_)) {
    SetTimer(hwnd_, kTimerFrame, interval, nullptr);
    animTimer_ = true;
    animInterval_ = interval;
  } else if (!want && animTimer_) {
    KillTimer(hwnd_, kTimerFrame);
    animTimer_ = false;
  }
}

void App::Render() {
  if (!hwnd_) return;
  UINT dpi = 96;
  const RectI work = WorkArea(&dpi);
  scale_ = dpi / 96.f * theme::UiScale;
  const int margin = static_cast<int>(std::lround(theme::ScreenMargin * scale_));
  if (!anchorSet_) {
    anchor_ = DefaultDock(work, margin);
    if (opt_.selfTest) anchor_.y += static_cast<int>(std::lround(140 * scale_));
    anchorSet_ = true;
  }

  store_.Roll(clock_->Now().day);  // repeating tasks come back on a new day

  const bool wasAnimating = animTimer_;
  motion_.SetReduced(ui_.reducedMotion || (opt_.selfTest && !motionInSelfTest_));
  motion_.BeginFrame(MotionNow());
  const double nowMs = motion_.Now();
  ui_.recentDone.erase(std::remove_if(ui_.recentDone.begin(), ui_.recentDone.end(),
                                      [&](const auto& d) { return nowMs - d.second >= kDoneGoneMs; }),
                       ui_.recentDone.end());

  // Properties first seen in a new scene (mode, voice state, tucked) start settled: the scene's own
  // transitions (the strip's fade-through, the card unfolding) carry them in.
  const int scene = static_cast<int>(ui_.mode) | (static_cast<int>(ui_.voice) << 2) | (ui_.tucked ? 1 << 5 : 0);
  ui_.sceneFresh = scene != lastScene_;
  if (lastScene_ < 0) motion_.Set(MKey("win.alpha"), 0.f);  // the very first frame fades in
  motion_.SetFresh(ui_.sceneFresh);
  lastScene_ = scene;

  hits_.clear();
  // The palette eases from the last look to the new one over ~1.4 s (calm, never a jump).
  {
    const float t = motion_.Spring(MKey("amb.t"), 1.f, 1400.f, 1.f);
    palShown_ = t >= 0.999f ? palTo_ : Mix(palFrom_, palTo_, t);
    theme::Surface = palShown_.surface;
    theme::SurfaceTop = palShown_.surfaceTop;
    theme::Disc = palShown_.disc;
    theme::Card = palShown_.card;
    theme::CardEdge = palShown_.cardEdge;
    theme::Field = palShown_.field;
    theme::Cyan = palShown_.accent;
    theme::CyanDeep = palShown_.accentDeep;
    theme::BgLight = palShown_.bgLight;
  }
  ViewCtx ctx{gfx_, store_, clock_->Now(), ui_, hits_, motion_};
  const D2D1_SIZE_F size = SurfaceSize(ctx, std::min(720.f, work.W() / scale_ - 2 * theme::ScreenMargin),
                                       DockRoom(anchor_, work, margin) / scale_);
  // The body morphs to its new size; the docked edge and the strip stay put.
  const float bw = motion_.Spring(MKey("surf.w"), size.width, motion::Size);
  const float bh = motion_.Spring(MKey("surf.h"), size.height, motion::Size);
  const int w = static_cast<int>(std::ceil(bw * scale_));
  const int h = static_cast<int>(std::ceil(bh * scale_));
  const RectI docked = PlaceDocked(anchor_, w, h, work, margin);
  // While dragged the surface follows the pointer; dropped, it glides from there to the edge.
  float dx, dy;
  if (dragging_) {
    dx = static_cast<float>(dragLeft_ - docked.l);
    dy = 0;
    motion_.Set(MKey("dock.dx"), dx);
    motion_.Set(MKey("dock.dy"), dy);
  } else {
    dx = motion_.Spring(MKey("dock.dx"), 0.f, motion::Dock);
    dy = motion_.Spring(MKey("dock.dy"), 0.f, motion::Dock);
  }
  // Off the edge, the docked end closes into a rounded cap with its own shadow; it melts back into
  // the edge as Pebble arrives there.
  ui_.detach = motion_.Fade(MKey("detach"), dragging_ || std::abs(dx) > 2.f * scale_, 150.f);
  const int ix = static_cast<int>(std::lround(dx)), iy = static_cast<int>(std::lround(dy));
  visual_ = {docked.l + ix, docked.t + iy, docked.r + ix, docked.b + iy};
  padPx_ = static_cast<int>(std::lround(theme::ShadowPad * scale_));
  const int ww = w + 2 * padPx_, wh = h + 2 * padPx_;
  if (!EnsureSurface(ww, wh, !wasAnimating)) return;

  RECT rc{0, 0, ww, wh};
  rt_->BindDC(memDC_, &rc);
  rt_->SetDpi(96.f * scale_, 96.f * scale_);  // drawing uses the same scale as the window (DPI x UiScale)
  rt_->BeginDraw();
  rt_->Clear(D2D1::ColorF(0, 0, 0, 0));
  const float padDip = padPx_ / scale_;
  rt_->SetTransform(D2D1::Matrix3x2F::Translation(padDip, padDip));
  gfx_.Begin(rt_.Get());
  if (ui_.drag.active) {
    ui_.drag.ptrX = (dragPt_.x - visual_.l) / scale_;
    ui_.drag.ptrY = (dragPt_.y - visual_.t) / scale_;
    if (!ui_.drag.grabbed) ui_.drag.startX = ui_.drag.ptrX, ui_.drag.startY = ui_.drag.ptrY;
  }
  DrawSurface(ctx, D2D1::SizeF(w / scale_, h / scale_), size, anchor_.h == HAlign::Right,
              anchor_.v == VAlign::Bottom);
  // Showing and hiding fade rather than cut; moving to the other side dips and comes back.
  motion_.SetFresh(false);
  const float flip = motion_.Spring(MKey("dock.flip"), 1.f, motion::Dock, 1.f);
  // At rest Pebble settles to its idle opacity; pointing at it or using it brings it straight back.
  const bool engaged = tracking_ || mouseDown_ || ui_.mode != Mode::Capsule || !ui_.flash.empty() ||
                       ui_.voice != Voice::Off || ui_.menuOpen || ui_.peek;
  if (engaged) engagedAt_ = nowMs;
  const double sinceUse = nowMs - engagedAt_;
  const bool resting = previewIdle_ || (!engaged && sinceUse >= kIdleDelayMs);
  if (!engaged && !resting) SetTimer(hwnd_, kTimerIdle, static_cast<UINT>(kIdleDelayMs - sinceUse) + 20, nullptr);
  const float restTarget = resting && !osOpaque_ ? idleOpacity_ : 1.f;
  const float rest = motion_.Spring(MKey("win.rest"), restTarget, resting ? 700.f : motion::Hover, restTarget);
  winAlpha_ = motion_.Spring(MKey("win.alpha"), hidden_ ? 0.f : 1.f, motion::Fade, 0.f) * flip * rest;
  motion_.EndFrame();
  if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) {
    rt_.Reset();
    return;
  }

  POINT dst{visual_.l - padPx_, visual_.t - padPx_};
  SIZE sz{ww, wh};
  POINT src{0, 0};
  BLENDFUNCTION bf{AC_SRC_OVER, 0, static_cast<BYTE>(std::lround(255 * std::clamp(winAlpha_, 0.f, 1.f))), AC_SRC_ALPHA};
  UpdateLayeredWindow(hwnd_, nullptr, &dst, &sz, memDC_, &src, 0, &bf, ULW_ALPHA);
  if (hidden_ && winAlpha_ <= 0.001f && IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_HIDE);
  if (ui_.fieldFocused) PositionIme();
  ++frames_;
  ScheduleFrames();

  if (firstFrame_) {
    firstFrame_ = false;
    if (!opt_.perfLog.empty()) {
      FILETIME created, e, k, u, now;
      GetProcessTimes(GetCurrentProcess(), &created, &e, &k, &u);
      GetSystemTimePreciseAsFileTime(&now);
      const auto ticks = [](FILETIME f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
      const double ms = (ticks(now) - ticks(created)) / 10000.0;
      FILE* f = nullptr;
      if (_wfopen_s(&f, opt_.perfLog.c_str(), L"a") == 0 && f) {
        fprintf(f, "first_frame_ms=%.1f\n", ms);
        fclose(f);
      }
    }
  }
}

void App::PositionIme() {
  HIMC imc = ImmGetContext(hwnd_);
  if (!imc) return;
  COMPOSITIONFORM cf{};
  cf.dwStyle = CFS_POINT;
  cf.ptCurrentPos.x = static_cast<LONG>(ui_.caretPt.x * scale_) + padPx_;
  cf.ptCurrentPos.y = static_cast<LONG>(ui_.caretPt.y * scale_) + padPx_;
  ImmSetCompositionWindow(imc, &cf);
  CANDIDATEFORM cand{};
  cand.dwStyle = CFS_CANDIDATEPOS;
  cand.ptCurrentPos = cf.ptCurrentPos;
  cand.ptCurrentPos.y += static_cast<LONG>(22 * scale_);
  ImmSetCandidateWindow(imc, &cand);
  ImmReleaseContext(hwnd_, imc);
}

// ---------------------------------------------------------------- state changes

void App::TakeFocus() {
  HWND fg = GetForegroundWindow();
  if (fg != hwnd_) {
    if (fg) prevForeground_ = fg;
    SetForegroundWindow(hwnd_);
  }
  SetFocus(hwnd_);
  ui_.active = GetForegroundWindow() == hwnd_;
}

void App::ReturnFocus() {
  HWND p = prevForeground_;
  prevForeground_ = nullptr;
  ui_.fieldFocused = false;
  ui_.focusVisible = false;
  if (p && IsWindow(p) && GetForegroundWindow() == hwnd_) SetForegroundWindow(p);
}

void App::UpdateHook() {
  const bool want = !hidden_ && (ui_.mode == Mode::Capture || (ui_.mode == Mode::Panel && !ui_.pinned));
  if (want && !mouseHook_) mouseHook_ = SetWindowsHookExW(WH_MOUSE_LL, MouseHook, inst_, 0);
  if (!want && mouseHook_) {
    UnhookWindowsHookEx(mouseHook_);
    mouseHook_ = nullptr;
  }
}

void App::Expand() {
  if (!opt_.selfTest) CheckEngineSoon();  // only asks when the last answer is old
  RaiseTopmost();
  ui_.mode = Mode::Panel;
  ui_.peek = false;
  ui_.menuOpen = false;
  KillTimer(hwnd_, kTimerHover);
  UpdateHook();
  Render();
}

void App::Collapse(bool restoreFocus) {
  EndRowDrag(false);
  ui_.drag = {};
  StopVoice();
  editor_.Close();  // details belong to the open list
  ui_.mode = Mode::Capsule;
  ui_.glideId = -1;  // a title gliding in the list starts afresh next time
  ui_.menuOpen = false;
  ui_.fieldFocused = false;
  ui_.focusVisible = false;
  ui_.focusAct = Act::None;
  UpdateHook();
  if (restoreFocus) ReturnFocus();
  else prevForeground_ = nullptr;
  Render();
}

void App::OpenCapture() {
  if (hidden_) SetHidden(false);
  if (suppressed_) {
    suppressed_ = false;
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
  }
  ui_.flash.clear();
  KillTimer(hwnd_, kTimerFlash);
  if (ui_.mode != Mode::Panel) ui_.mode = Mode::Capture;
  if (ui_.voice == Voice::Off) ui_.fieldFocused = true;
  ui_.edit.End(false);
  RaiseTopmost();
  TakeFocus();
  UpdateHook();
  Render();
}

void App::Commit() {
  const std::wstring text = Trim(ui_.edit.text);
  if (text.empty()) return CancelCapture();
  const ParsedCapture p = ParseCapture(store_, text, clock_->Now().day);
  // The original text is saved first; tasks come from it in a separate atomic step.
  const int64_t capture = db_.SaveCapture(text, fromVoice_ ? CaptureSource::Voice : CaptureSource::Typed);
  if (!capture) {
    // Keep the draft; it reappears the next time capture opens.
    ShowFlash(L"Couldn't save \u00b7 draft kept", true, false, 3000);
    if (ui_.mode == Mode::Capture) {
      ui_.mode = Mode::Capsule;
      UpdateHook();
    } else {
      Notify(L"Pebble couldn't save that task", L"Your text is still in the field.");
    }
    ReturnFocus();
    Render();
    return;
  }
  fromVoice_ = false;
  ui_.edit.Clear();
  ui_.fieldScrollX = 0;
  if (realAi_ && !p.Explicit()) {
    // Saved; Claude sorts it in the background. The capture is safe whatever happens next.
    aiQueue_.push_back({capture, text});
    if (ui_.mode == Mode::Capture) {
      ui_.mode = Mode::Capsule;
      UpdateHook();
    }
    PumpAi();
    ReturnFocus();
    Render();
    return;
  }
  // "#work Review PR" (or sorting is off): no AI, added for today.
  const Category* cat = store_.CategoryById(p.category);
  ApplyNow(capture, {TypedTask(p, clock_->Now().day)}, L"Added to " + (cat ? cat->name : std::wstring(L"Inbox")),
           false);
  ReturnFocus();
  Render();
}

// Inserts a capture's tasks and reports it. On failure the capture stays pending in the
// database and is finished at the next start, so nothing is lost and nothing doubles.
void App::ApplyNow(int64_t capture, std::vector<NewTask> items, const std::wstring& addedLabel, bool error) {
  // A repeating task whose time has already gone by today starts tomorrow, not overdue.
  const LocalTime now = clock_->Now();
  for (NewTask& t : items) {
    if (!t.repeat) continue;
    if (t.hasDue && t.hasDueTime && t.dueDay <= now.day && t.dueMinute < now.Minute()) t.dueDay = now.day + 1;
    if (t.hasDay && t.hasTime && t.day <= now.day && t.minute < now.Minute()) t.day = now.day + 1;
  }
  std::vector<Task> made;
  if (!db_.ApplyCapture(capture, items, &made)) {
    ShowFlash(L"Couldn't save \u00b7 kept for later", true, false, 3000);
    Notify(L"Pebble couldn't save those tasks", L"The capture is kept and will be added the next time Pebble starts.");
    if (ui_.mode == Mode::Capture) {
      ui_.mode = Mode::Capsule;
      UpdateHook();
    }
    return;
  }
  if (made.empty()) return;  // already applied earlier: a repeat adds nothing
  int firstId = 0;
  for (auto& t : made) {
    const Task& k = store_.Put(t);
    if (!firstId) firstId = k.id;
  }
  undoCapture_ = capture;
  editUndo_.armed = false;  // Undo now means this capture
  if (ui_.mode == Mode::Capture) {
    ui_.mode = Mode::Capsule;
    UpdateHook();
  }
  if (ui_.mode == Mode::Panel) {
    Task f = made.front();
    RollRepeat(f, now.day);
    ui_.tab = IsTodayScope(f, now) ? Tab::Today : !f.repeat && (f.hasDay || f.hasDue) ? Tab::Upcoming : Tab::All;
    ui_.revealId = firstId;
  }
  ShowFlash(addedLabel, error, true, error ? 6000 : 5000);
}

void App::ShowFlash(const std::wstring& text, bool error, bool undo, UINT ms) {
  ui_.flash = text;
  ui_.flashError = error;
  ui_.flashBusy = false;
  ui_.flashUndo = undo;
  SetTimer(hwnd_, kTimerFlash, ms, nullptr);
}

void App::ShowSorting() {
  KillTimer(hwnd_, kTimerFlash);
  ui_.flash = aiQueue_.empty() ? L"Sorting with Claude\u2026" : L"Sorting " + std::to_wstring(aiQueue_.size() + 1) + L" captures\u2026";
  ui_.flashError = false;
  ui_.flashBusy = true;
  ui_.flashUndo = false;
}

void App::PumpAi() {
  if (aiJob_ || aiQueue_.empty() || !hwnd_) return;
  aiCurrent_ = aiQueue_.front();
  aiQueue_.erase(aiQueue_.begin());
  std::vector<std::wstring> cats;
  for (const Category& c : store_.categories)
    if (c.id != kInboxId) cats.push_back(c.name);
  AiRunOptions o;
  o.exe = opt_.claudeExe.empty() ? FindClaude() : opt_.claudeExe;
  aiJob_ = ParseJob::Start(hwnd_, WM_APP_AI, ++aiId_, aiCurrent_.id, aiCurrent_.text, std::move(cats), clock_->Now(), o);
  // Don't cover a fresh "Added" message; the timer shows progress once it ends.
  if (ui_.flash.empty() || ui_.flashBusy) ShowSorting();
}

void App::OnAiMessage(WPARAM wp, LPARAM lp) {
  if (wp != ParseJob::kParsed) return;
  std::unique_ptr<AiResult> r(reinterpret_cast<AiResult*>(lp));
  if (r->id != aiId_ || !aiJob_) return;  // cancelled
  aiJob_.reset();
  const QueuedCapture cap = aiCurrent_;
  aiCurrent_ = {};
  std::vector<NewTask> items;
  std::wstring label;
  bool fallback = r->error != AiError::None;
  if (!fallback) {
    items = ToNewTasks(r->items, store_);
    if (items.size() == 1) {
      const Category* c = store_.CategoryById(items[0].category);
      label = L"Added to " + (c ? c->name : std::wstring(L"Inbox"));
    } else {
      label = L"Added " + std::to_wstring(items.size()) + L" tasks";
    }
  } else {
    // Claude couldn't sort it: keep the whole capture as one Inbox task for today.
    items = {{Trim(cap.text).substr(0, 500), kInboxId, true, clock_->Now().day, false, 0}};
    // "every day by 9am" is still understood without it.
    if (const ParsedCapture p = ParseCapture(store_, cap.text, clock_->Now().day); p.repeat && p.title.size() <= 500)
      items = {TypedTask(p, clock_->Now().day)};
    switch (r->error) {
      case AiError::NotInstalled: label = L"In Inbox \u00b7 set up Claude Code"; break;
      case AiError::SignedOut: label = L"In Inbox \u00b7 sign in to Claude Code"; break;
      case AiError::Limit: label = L"In Inbox \u00b7 Claude limit reached"; break;
      case AiError::Timeout: label = L"In Inbox \u00b7 Claude timed out"; break;
      default: label = L"In Inbox \u00b7 couldn't sort"; break;
    }
    if (r->error == AiError::SignedOut && !aiSignInNoted_) {
      aiSignInNoted_ = true;
      Notify(L"Claude Code is signed out",
             L"Captures go to Inbox until you sign in. Click Pebble's message, or open Settings > AI sorting.");
    }
  }
  const bool setup = fallback && (r->error == AiError::NotInstalled || r->error == AiError::SignedOut);
  if (!fallback) SetIdentity(static_cast<int>(Identity::Claude));  // it just sorted with Claude Code
  else if (setup) SetIdentity(static_cast<int>(Identity::Pebble));  // it can't until set up again
  ApplyNow(cap.id, items, label, fallback);
  aiSetupFlash_ = setup;  // after ApplyNow shows the message
  PumpAi();
  Render();
}

void App::UndoLast() {
  if (editUndo_.armed) {  // the latest action was a hand edit: put the tasks back as they were
    editUndo_.armed = false;
    bool ok = true;
    if (editUndo_.deleted) {
      for (const Task& t : editUndo_.before) {
        ok = db_.RestoreTask(t) && ok;
        if (ok) store_.Put(t);
      }
    } else {
      std::vector<Task> back;
      for (const Task& t : editUndo_.before)
        if (store_.Find(t.id)) back.push_back(t);
      ok = db_.UpdateTasks(back);
      if (ok)
        for (const Task& t : back) *store_.Find(t.id) = t;
    }
    if (!ok) Notify(L"Pebble couldn't undo that", db_.Error());
    ShowFlash(editUndo_.deleted ? L"Task restored" : L"Change undone", !ok, false, 1800);
    editUndo_.before.clear();
    if (editor_.hwnd()) editor_.Refresh();
    Render();
    return;
  }
  if (!undoCapture_) return;
  std::vector<int> removed;
  if (!db_.UndoCapture(undoCapture_, &removed)) {
    Notify(L"Pebble couldn't undo that", db_.Error());
    return;
  }
  undoCapture_ = 0;
  for (int id : removed) store_.Remove(id);
  ShowFlash(removed.size() == 1 ? L"Removed 1 task" : L"Removed " + std::to_wstring(removed.size()) + L" tasks", false,
            false, 1800);
  Render();
}

bool App::EditTask(int id, int fields, const std::function<void(Task&)>& change, const std::wstring& label) {
  Task* live = store_.Find(id);
  if (!live) return false;
  Task next = *live;
  change(next);
  next.setBy |= fields;
  next.aiSet &= ~fields;  // no longer a guess
  RollRepeat(next, clock_->Now().day);
  EditKeepsPlace(next, *live, clock_->Now());
  if (!db_.UpdateTask(next)) {
    ShowFlash(L"Couldn't save that change", true, false, 3000);
    Notify(L"Pebble couldn't save that change", db_.Error());
    Render();
    return false;
  }
  editUndo_ = {true, false, {*live}};
  *live = next;
  ShowFlash(label, false, true, 5000);
  if (editor_.hwnd() && editor_.taskId() == id) editor_.Refresh();
  Render();
  return true;
}

void App::DeleteTask(int id) {
  const Task* t = store_.Find(id);
  if (!t) return;
  const Task copy = *t;
  if (!db_.DeleteTask(id)) {
    ShowFlash(L"Couldn't delete that task", true, false, 3000);
    Render();
    return;
  }
  store_.Remove(id);
  editUndo_ = {true, true, {copy}};
  if (editor_.hwnd() && editor_.taskId() == id) editor_.Refresh();  // closes it: the task is gone
  if (ui_.focusAct == Act::Row && ui_.focusArg == id) ui_.focusAct = Act::None;
  ShowFlash(L"Deleted \u201C" + copy.title + L"\u201D", false, true, 6000);
  Render();
}

UINT App::TrackMenu(HMENU m, POINT pt) {
  HWND before = GetForegroundWindow();
  menuOpen_ = true;
  SetForegroundWindow(hwnd_);
  const UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd_, nullptr);
  menuOpen_ = false;
  PostMessageW(hwnd_, WM_NULL, 0, 0);
  if (before && before != hwnd_ && GetForegroundWindow() == hwnd_ && !ui_.fieldFocused && ui_.focusAct == Act::None)
    SetForegroundWindow(before);
  return cmd;
}

bool App::RowScreenPoint(int id, Act act, POINT& pt) const {
  for (auto& h : hits_)
    if (h.act == act && h.arg == id) {
      pt = {static_cast<LONG>(std::lround(h.r.left * scale_ + padPx_)),
            static_cast<LONG>(std::lround(h.r.bottom * scale_ + padPx_))};
      ClientToScreen(hwnd_, &pt);
      return true;
    }
  return false;
}

namespace {
enum : UINT {
  kTmHigh = 3001, kTmMedium, kTmLow,
  kTmDueToday, kTmDueTomorrow, kTmDueWeek, kTmDueNextWeek, kTmDueMonth, kTmDuePick, kTmDueNone,
  kTmUrgAuto, kTmUrgYes, kTmUrgNo,
  kTmEdit, kTmDelete, kTmUp, kTmDown, kTmAutoOrder,
  kTmRepeatNever, kTmRepeatDaily, kTmRepeatWeekdays, kTmRepeatDay,  // + 0 Monday .. 6 Sunday
  kTmList = 3100,  // + category index
};

void AddRepeatItems(HMENU m, const Task& t) {
  const UINT radio = MFT_RADIOCHECK;
  AppendMenuW(m, MF_STRING | radio | (!t.repeat ? MF_CHECKED : 0), kTmRepeatNever, L"Never");
  AppendMenuW(m, MF_STRING | radio | (t.repeat == kEveryDay ? MF_CHECKED : 0), kTmRepeatDaily, L"Every day");
  AppendMenuW(m, MF_STRING | radio | (t.repeat == kWeekdays ? MF_CHECKED : 0), kTmRepeatWeekdays, L"Weekdays");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  const wchar_t* const days[] = {L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday", L"Sunday"};
  for (int i = 0; i < 7; ++i)
    AppendMenuW(m, MF_STRING | (t.repeat >> i & 1 ? MF_CHECKED : 0), kTmRepeatDay + i, days[i]);
}

void AddDeadlineItems(HMENU m, const Task& t, const LocalTime& now) {
  if (t.repeat) {  // the day comes from the repeat; only the time is a choice
    if (t.hasDue) {
      const std::wstring cur = RepeatLabel(t.repeat) + (t.hasDueTime ? L", by " + FormatClock(t.dueMinute) : L"");
      AppendMenuW(m, MF_STRING | MF_GRAYED, 0, cur.c_str());
      AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(m, MF_STRING, kTmDuePick, L"Set a time\u2026");
    if (t.hasDue) AppendMenuW(m, MF_STRING, kTmDueNone, L"No deadline");
    return;
  }
  if (t.hasDue) {
    std::wstring cur = L"Due " + FormatDate(t.dueDay, L"ddd, MMM d");
    if (t.hasDueTime) cur += L", " + FormatClock(t.dueMinute);
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, cur.c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  }
  int64_t d = 0;
  auto item = [&](UINT id, const wchar_t* words, const wchar_t* label) {
    ReadDayWords(words, now.day, d);
    const std::wstring text = std::wstring(label) + L"\t" + FormatDate(d, L"ddd, MMM d");
    AppendMenuW(m, MF_STRING | (t.hasDue && !t.hasDueTime && t.dueDay == d ? MF_CHECKED : 0), id, text.c_str());
  };
  item(kTmDueToday, L"today", L"Today");
  item(kTmDueTomorrow, L"tomorrow", L"Tomorrow");
  item(kTmDueWeek, L"this week", L"End of this week");
  item(kTmDueNextWeek, L"next week", L"End of next week");
  item(kTmDueMonth, L"end of month", L"End of the month");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, kTmDuePick, L"Pick a date or time\u2026");
  if (t.hasDue) AppendMenuW(m, MF_STRING, kTmDueNone, L"No deadline");
}
}  // namespace

void App::SetPriority(int id, int priority) {
  const wchar_t* name = priority == kHigh ? L"High" : priority == kLow ? L"Low" : L"Medium";
  EditTask(id, kSetPriority, [&](Task& x) { x.priority = priority; }, std::wstring(name) + L" priority");
}

void App::StartRowDrag(int id) {
  const Task* t = store_.Find(id);
  if (!t || t->done || ui_.mode != Mode::Panel) return;
  ui_.drag = {};
  ui_.drag.id = id;
  ui_.drag.active = true;
  ui_.hoverAct = ui_.pressAct = Act::None;
  ui_.menuOpen = false;
  lastRowClick_ = 0;  // this press was no click
  SetTimer(hwnd_, kTimerRowDrag, 30, nullptr);
}

void App::EndRowDrag(bool commit) {
  if (!ui_.drag.active) return;
  KillTimer(hwnd_, kTimerRowDrag);
  RowDrag& d = ui_.drag;
  d.active = false;  // it glides from where it is: to its new place, or back to its old one
  const Task* t = store_.Find(d.id);
  if (commit && t && !t->done && d.slotted && !d.order.empty())
    SaveMove({d.id, ui_.tab, ui_.groupBy, d.group, d.order}, d.groupName, d.group != d.fromGroup);
  Render();
}

bool App::SaveMove(const RowMove& m, const std::wstring& groupName, bool otherGroup) {
  const std::vector<Task> plan = PlanMove(store_, clock_->Now(), m);
  if (plan.empty()) return true;  // back where it was
  if (!db_.UpdateTasks(plan)) {
    ShowFlash(L"Couldn't save that move", true, false, 3000);
    Notify(L"Pebble couldn't save that move", db_.Error());
    return false;
  }
  editUndo_ = {true, false, {}};
  for (const Task& t : plan) {
    Task* live = store_.Find(t.id);
    editUndo_.before.push_back(*live);
    *live = t;
  }
  if (otherGroup) {
    ShowFlash(L"Moved to " + groupName, false, true, 5000);
  } else if (ui_.flashUndo) {
    // A plain reorder shows itself, so it says nothing; but an older message's Undo would now undo this.
    ui_.flash.clear();
    ui_.flashUndo = false;
    KillTimer(hwnd_, kTimerFlash);
  }
  if (editor_.hwnd()) editor_.Refresh();
  return true;
}

bool App::MoveRow(int id, int dir) {
  const LocalTime now = clock_->Now();
  RowMove m{id, ui_.tab, ui_.groupBy};
  if (!StepMove(store_, now, id, dir, m)) return false;
  std::wstring name;
  bool other = true;
  if (ui_.tab != Tab::Upcoming && ui_.groupBy == GroupBy::Priority) name = kLaneNames[m.group];
  for (auto& g : BuildGroups(store_, now, ui_.tab, 0, ui_.groupBy))
    if (g.key == m.group) {
      name = g.title;
      for (auto* t : g.items) other = other && t->id != id;
    }
  SaveMove(m, name, other);
  ui_.revealId = id;
  Render();
  return true;
}

void App::ResetOrder() {
  std::vector<Task> next;
  std::vector<Task> before;
  for (const Task& t : store_.tasks)
    if (t.place) {
      before.push_back(t);
      next.push_back(t);
      next.back().place = next.back().lane = next.back().placeLane = 0;
    }
  if (next.empty()) return;
  if (!db_.UpdateTasks(next)) {
    ShowFlash(L"Couldn't save that change", true, false, 3000);
  } else {
    for (const Task& t : next) *store_.Find(t.id) = t;
    editUndo_ = {true, false, std::move(before)};
    ShowFlash(L"Sorted automatically", false, true, 6000);
  }
  Render();
}

void App::ShowTaskMenu(int id, MenuPart part, const POINT* at) {
  const bool deadlineOnly = part == MenuPart::Deadline, priorityOnly = part == MenuPart::Priority;
  const Task* tp = store_.Find(id);
  if (!tp) return;
  const Task t = *tp;
  const LocalTime now = clock_->Now();
  POINT pt{};
  if (at) pt = *at;
  else if (!RowScreenPoint(id, deadlineOnly ? Act::RowDue : priorityOnly ? Act::RowPriority : Act::Row, pt))
    GetCursorPos(&pt);

  HMENU m = CreatePopupMenu();
  const UINT radio = MFT_RADIOCHECK;
  // The number keys set priority on a focused task; the menu shows them as shortcuts.
  auto addPriority = [&](HMENU pri) {
    AppendMenuW(pri, MF_STRING | radio | (t.priority == kHigh ? MF_CHECKED : 0), kTmHigh, L"High\t1");
    AppendMenuW(pri, MF_STRING | radio | (t.priority == kMedium ? MF_CHECKED : 0), kTmMedium, L"Medium\t2");
    AppendMenuW(pri, MF_STRING | radio | (t.priority == kLow ? MF_CHECKED : 0), kTmLow, L"Low\t3");
  };
  if (priorityOnly) addPriority(m);
  HMENU due = deadlineOnly ? m : priorityOnly ? nullptr : CreatePopupMenu();
  if (due) AddDeadlineItems(due, t, now);
  if (part == MenuPart::All) {
    HMENU pri = CreatePopupMenu(), urg = CreatePopupMenu(), list = CreatePopupMenu(), rep = CreatePopupMenu();
    addPriority(pri);
    AddRepeatItems(rep, t);
    Task autoT = t;
    autoT.urgency = kUrgencyAuto;
    const std::wstring autoLabel = L"Automatic \u2014 " + UrgencyReason(autoT, now);
    AppendMenuW(urg, MF_STRING | radio | (t.urgency == kUrgencyAuto ? MF_CHECKED : 0), kTmUrgAuto, autoLabel.c_str());
    AppendMenuW(urg, MF_STRING | radio | (t.urgency == kUrgent ? MF_CHECKED : 0), kTmUrgYes, L"Urgent");
    AppendMenuW(urg, MF_STRING | radio | (t.urgency == kNotUrgent ? MF_CHECKED : 0), kTmUrgNo, L"Not urgent");
    for (size_t i = 0; i < store_.categories.size() && i < 90; ++i)
      AppendMenuW(list, MF_STRING | radio | (store_.categories[i].id == t.category ? MF_CHECKED : 0),
                  kTmList + static_cast<UINT>(i), store_.categories[i].name.c_str());
    const wchar_t* priName = t.priority == kHigh ? L"High" : t.priority == kLow ? L"Low" : L"Medium";
    AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(pri), (std::wstring(L"Priority\t") + priName).c_str());
    AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(due),
                (L"Deadline\t" + (t.hasDue ? DeadlineLabel(t, now) : std::wstring(L"None"))).c_str());
    AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(rep),
                (L"Repeat\t" + (t.repeat ? RepeatLabel(t.repeat) : std::wstring(L"Never"))).c_str());
    AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(urg),
                (std::wstring(L"Urgency\t") + (IsUrgent(t, now) ? L"Urgent" : L"Not urgent")).c_str());
    const Category* cat = store_.CategoryById(t.category);
    AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(list),
                (L"Move to\t" + (cat ? cat->name : std::wstring(L"Inbox"))).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    RowMove step{id, ui_.tab, ui_.groupBy};
    AppendMenuW(m, MF_STRING | (StepMove(store_, now, id, -1, step) ? 0 : MF_GRAYED), kTmUp, L"Move up\tAlt+\u2191");
    AppendMenuW(m, MF_STRING | (StepMove(store_, now, id, +1, step) ? 0 : MF_GRAYED), kTmDown, L"Move down\tAlt+\u2193");
    if (std::any_of(store_.tasks.begin(), store_.tasks.end(), [](const Task& x) { return !x.done && x.place; }))
      AppendMenuW(m, MF_STRING, kTmAutoOrder, L"Sort everything automatically");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kTmEdit, L"Edit details\u2026\tEnter");
    AppendMenuW(m, MF_STRING, kTmDelete, L"Delete\tDel");
  }
  const UINT cmd = TrackMenu(m, pt);
  DestroyMenu(m);  // destroys the submenus too

  auto setRepeat = [&](int days) {
    EditTask(id, kSetWhen, [&](Task& x) { x.repeat = days; if (days) x.day = x.dueDay = now.day; },
             days ? L"Repeats: " + RepeatLabel(days) : std::wstring(L"Doesn\u2019t repeat"));
  };
  auto setDue = [&](const wchar_t* words, const wchar_t* label) {
    int64_t d = 0;
    if (!ReadDayWords(words, now.day, d)) return;
    EditTask(id, kSetDue, [&](Task& x) {
      x.hasDue = true, x.dueDay = d, x.hasDueTime = false;
      if (x.hasStart && x.startDay > d) x.hasStart = false;
    }, std::wstring(L"Due ") + label);
  };
  switch (cmd) {
    case kTmHigh: SetPriority(id, kHigh); break;
    case kTmMedium: SetPriority(id, kMedium); break;
    case kTmLow: SetPriority(id, kLow); break;
    case kTmDueToday: setDue(L"today", L"today"); break;
    case kTmDueTomorrow: setDue(L"tomorrow", L"tomorrow"); break;
    case kTmDueWeek: setDue(L"this week", L"end of this week"); break;
    case kTmDueNextWeek: setDue(L"next week", L"end of next week"); break;
    case kTmDueMonth: setDue(L"end of month", L"end of the month"); break;
    case kTmDueNone:
      EditTask(id, kSetDue | kSetStart, [](Task& x) { x.hasDue = x.hasDueTime = x.hasStart = false; }, L"No deadline");
      break;
    case kTmUrgAuto: EditTask(id, kSetUrgency, [](Task& x) { x.urgency = kUrgencyAuto; }, L"Urgency: automatic"); break;
    case kTmUrgYes: EditTask(id, kSetUrgency, [](Task& x) { x.urgency = kUrgent; }, L"Marked urgent"); break;
    case kTmUrgNo: EditTask(id, kSetUrgency, [](Task& x) { x.urgency = kNotUrgent; }, L"Marked not urgent"); break;
    case kTmDelete: DeleteTask(id); break;
    case kTmRepeatNever: setRepeat(0); break;
    case kTmRepeatDaily: setRepeat(kEveryDay); break;
    case kTmRepeatWeekdays: setRepeat(kWeekdays); break;
    case kTmUp: MoveRow(id, -1); break;
    case kTmDown: MoveRow(id, +1); break;
    case kTmAutoOrder: ResetOrder(); break;
    case kTmDuePick:
    case kTmEdit: OpenEditor(id); break;
    default:
      if (cmd >= kTmRepeatDay && cmd < kTmRepeatDay + 7) setRepeat(t.repeat ^ (1 << (cmd - kTmRepeatDay)));
      if (cmd >= kTmList && cmd < kTmList + store_.categories.size()) {
        const Category c = store_.categories[cmd - kTmList];
        EditTask(id, kSetCategory, [&](Task& x) { x.category = c.id; }, L"Moved to " + c.name);
      }
  }
}

void App::OpenEditor(int id) {
  if (!store_.Find(id)) return;
  editor_.get = [this](int tid) { return static_cast<const Task*>(store_.Find(tid)); };
  editor_.edit = [this](int tid, int fields, const TaskEditor::Change& change, const std::wstring& label) {
    return EditTask(tid, fields, change, label);
  };
  editor_.onDelete = [this](int tid) { DeleteTask(tid); };
  editor_.now = [this] { return clock_->Now(); };
  editor_.lists.clear();
  for (auto& c : store_.categories) editor_.lists.push_back({c.id, c.name});
  if (ui_.mode == Mode::Capsule) Expand();
  const RECT beside{visual_.l, visual_.t, visual_.r, visual_.b};
  editor_.Show(hwnd_, icon_, id, beside, anchor_.h == HAlign::Right);
}

void App::CancelCapture() {
  ui_.edit.Clear();
  fromVoice_ = false;
  if (ui_.mode == Mode::Capture) return Collapse(true);
  ReturnFocus();
  Render();
}

// ---------------------------------------------------------------- voice
// Fixture voice in preview/self-test; real microphone + Deepgram in normal mode.

void App::StartVoice() {
  KillTimer(hwnd_, kTimerTranscribe);
  ui_.fieldFocused = false;
  ui_.voiceSimulated = !realVoice_;
  ui_.voiceError.clear();
  ui_.voiceCanRetry = true;
  if (realVoice_) {
    DiscardAudio();
    std::wstring key;
    const bool haveKey = ReadDeepgramKey(key);
    Wipe(key);
    if (!haveKey) {  // don't record speech that can't be transcribed
      VoiceFail(L"Add a Deepgram key", false, true);
      return;
    }
    if (!recorder_.Start(hwnd_, WM_APP_VOICE)) {
      RecordError e = RecordError::Failed;
      recorder_.Stop(&e);
      switch (e) {
        case RecordError::Denied:
          VoiceFail(L"Mic is off in Settings", false);
          Notify(L"Pebble can't use the microphone",
                 L"Turn on Settings > Privacy & security > Microphone > Let desktop apps access your microphone.");
          break;
        case RecordError::NoMicrophone: VoiceFail(L"No microphone found", true); break;
        default: VoiceFail(L"Mic didn\u2019t start", true); break;
      }
      return;
    }
    std::fill(std::begin(ui_.voiceLevels), std::end(ui_.voiceLevels), 0.f);
  }
  ui_.voice = Voice::Listening;
  ui_.voiceTicks = 0;
  ui_.voiceTickMs = ui_.reducedMotion ? 1000 : 100;
  SetTimer(hwnd_, kTimerVoice, ui_.voiceTickMs, nullptr);
}

// Ends every voice activity: closes the mic, abandons a request, wipes held audio.
void App::StopVoice() {
  if (recorder_.Running()) {
    std::vector<int16_t> s = recorder_.Stop();
    Wipe(s);
  }
  if (job_) {
    job_->Cancel();
    job_.reset();
  }
  ++sttId_;
  DiscardAudio();
  ui_.voice = Voice::Off;
  KillTimer(hwnd_, kTimerVoice);
  KillTimer(hwnd_, kTimerTranscribe);
}

void App::DiscardAudio() { Wipe(audio_); }

void App::VoiceFail(const std::wstring& label, bool canRetry, bool needsKey) {
  KillTimer(hwnd_, kTimerVoice);
  KillTimer(hwnd_, kTimerTranscribe);
  ui_.voice = Voice::Failed;
  ui_.voiceError = label;
  ui_.voiceCanRetry = canRetry;
  ui_.voiceNeedsKey = needsKey;
}

void App::SetIdentity(int identity) {
  identity = std::clamp(identity, 0, 2);
  engineChecked_ = true;
  engineCheckedAt_ = GetTickCount64();
  if (ui_.identity == identity) return;
  ui_.identity = identity;
  SavePrefs();
  Render();
}

void App::OnEngineStatus(const EngineStatus& claude) {
  engineChecking_ = false;
  engineCheckedAt_ = GetTickCount64();
  // Only a definite answer moves it: a CLI that didn't answer leaves the last known engine.
  if (!claude.installed) SetIdentity(static_cast<int>(Identity::Pebble));
  else if (claude.signInKnown) SetIdentity(static_cast<int>(claude.signedIn ? Identity::Claude : Identity::Pebble));
}

// Once, shortly after start: asks Claude Code's own status commands (nothing is sent to Claude).
void App::CheckEngineSoon() {
  constexpr ULONGLONG kStale = 10 * 60 * 1000;
  if (!persistent_ || engineChecking_ || (engineChecked_ && GetTickCount64() - engineCheckedAt_ < kStale)) return;
  engineChecking_ = true;
  HWND target = hwnd_;
  std::thread([target] {
    auto* st = new EngineStatus(CheckEngine(Engine::Claude));
    if (!PostMessageW(target, WM_APP_ENGINE, 0, reinterpret_cast<LPARAM>(st))) delete st;
  }).detach();
}

void App::CheckForUpdate() {
  if (!autoUpdate_ || updateChecking_ || !updateReady_.empty() || !persistent_ || opt_.selfTest) return;
  updateChecking_ = true;
  HWND target = hwnd_;
  std::thread([target] {
    auto* o = new UpdateOutcome(CheckAndStage(PEBBLE_VERSION));
    if (!PostMessageW(target, WM_APP_UPDATE, 0, reinterpret_cast<LPARAM>(o))) delete o;
  }).detach();
}

void App::OnUpdateOutcome(const UpdateOutcome& o) {
  updateChecking_ = false;
  if (o.result != UpdateResult::Staged || !autoUpdate_) return;  // offline or nothing new: try again later
  std::wstring error;
  if (!InstallStaged(o.staged, ThisExe(), &error)) {
    OutputDebugStringW((L"Pebble: update " + o.version + L" not installed: " + error + L"\n").c_str());
    return;
  }
  updateReady_ = o.version;
  SetTimer(hwnd_, kTimerUpdateIdle, 30 * 1000, nullptr);
}

// Only when nothing would be lost or interrupted: resting as the capsule or orb, no capture, voice,
// sorting, menu or Settings in progress, and not touched for a couple of minutes.
bool App::IdleForRestart() const {
  return ui_.mode == Mode::Capsule && ui_.voice == Voice::Off && !aiJob_ && aiQueue_.empty() && !mouseDown_ &&
         !menuOpen_ && !settings_.hwnd() && ui_.edit.text.empty() && ui_.hoverAct == Act::None &&
         motion_.Now() - engagedAt_ > kRestartAfterIdleMs;
}

void App::RestartIntoUpdate() {
  KillTimer(hwnd_, kTimerUpdateIdle);
  const std::wstring exe = ThisExe();
  std::wstring cmd = L"\"" + exe + L"\" --after-update=" + std::to_wstring(GetCurrentProcessId());
  STARTUPINFOW si{sizeof(si)};
  PROCESS_INFORMATION pi{};
  if (persistent_ && db_.IsOpen()) db_.SetPref("updated_to", updateReady_);
  if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    db_.SetPref("updated_to", L"");
    return;  // the new version starts next time instead
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  SavePrefs();
  DestroyWindow(hwnd_);  // the new copy waits for this one to exit before it starts
}

void App::SetAutoUpdate(bool on) {
  autoUpdate_ = on;
  SavePrefs();
  if (!hwnd_ || opt_.selfTest) return;
  if (on) SetTimer(hwnd_, kTimerUpdate, kFirstUpdateCheckMs, nullptr);
  else KillTimer(hwnd_, kTimerUpdate);
}

void App::LoadPrefs() {
  if (!persistent_ || !db_.IsOpen()) return;
  idleOpacity_ = std::clamp(db_.GetPrefInt("idle_opacity", 85), 40, 100) / 100.f;
  ambientOn_ = db_.GetPrefInt("ambient", 1) != 0;
  autoUpdate_ = db_.GetPrefInt("auto_update", 1) != 0;
  ui_.tucked = db_.GetPrefInt("tucked", 0) != 0;
  ui_.pinned = db_.GetPrefInt("pinned", 0) != 0;
  ui_.tab = static_cast<Tab>(std::clamp(db_.GetPrefInt("view", 0), 0, 2));
  ui_.groupBy = db_.GetPrefInt("group", 0) == 1 ? GroupBy::List : GroupBy::Priority;
  ui_.identity = std::clamp(db_.GetPrefInt("engine", 0), 0, 2);  // last known: no wrong logo while checking
  // "R,T,x,y": docked side, which way the list opens, and the anchor point on screen.
  const std::wstring d = db_.GetPref("dock");
  wchar_t side = 0, open = 0;
  int x = 0, y = 0;
  if (swscanf_s(d.c_str(), L"%c,%c,%d,%d", &side, 1, &open, 1, &x, &y) == 4 && (side == L'L' || side == L'R') &&
      (open == L'T' || open == L'B')) {
    anchor_ = {x, y, side == L'R' ? HAlign::Right : HAlign::Left, open == L'T' ? VAlign::Top : VAlign::Bottom};
    anchorSet_ = true;
    EnsureAnchorOnScreen();  // the monitor it was on may be gone
  }
}

void App::SavePrefs() {
  if (!persistent_ || !db_.IsOpen()) return;
  db_.SetPrefInt("idle_opacity", static_cast<int>(std::lround(idleOpacity_ * 100)));
  db_.SetPrefInt("ambient", ambientOn_);
  db_.SetPrefInt("auto_update", autoUpdate_);
  db_.SetPrefInt("tucked", ui_.tucked);
  db_.SetPrefInt("pinned", ui_.pinned);
  db_.SetPrefInt("view", static_cast<int>(ui_.tab));
  db_.SetPrefInt("group", static_cast<int>(ui_.groupBy));
  db_.SetPrefInt("engine", ui_.identity);
  if (anchorSet_) {
    wchar_t d[64];
    swprintf_s(d, L"%c,%c,%d,%d", anchor_.h == HAlign::Right ? L'R' : L'L', anchor_.v == VAlign::Top ? L'T' : L'B',
               anchor_.x, anchor_.y);
    db_.SetPref("dock", d);
  }
}

void App::ReadOsAppearance() {
  HIGHCONTRASTW hc{sizeof(hc)};
  const bool contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
  DWORD transparency = 1, size = sizeof(transparency);
  RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
               L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &transparency, &size);
  osOpaque_ = contrast || transparency == 0;
  if (highContrast_ != contrast) {
    highContrast_ = contrast;
    if (hwnd_) ApplyAmbience(ambience_);
  }
}

void App::SetIdleOpacity(int percent, bool done) {
  idleOpacity_ = std::clamp(percent, 40, 100) / 100.f;
  previewIdle_ = !done;  // while dragging, show the level being chosen
  if (done) {
    engagedAt_ = -1e9;  // and settle there straight away
    SavePrefs();
  }
  Render();
}

// Reads a small, averaged image of the screen just around Pebble. A screen copy includes Pebble's own
// window, so every cell that touches it (shadow included) is dropped: Pebble responds to its
// surroundings, never to itself. The pixels stay in memory for this call only; nothing is kept but
// the average colour.
bool App::SampleScreen(std::vector<uint32_t>& px) {
  px.clear();
  RECT win{};
  if (!GetWindowRect(hwnd_, &win)) return false;
  const int margin = static_cast<int>(std::lround(4 * scale_)) + 2;
  InflateRect(&win, margin, margin);
  const int pad = static_cast<int>(std::lround(90 * scale_));
  RECT r{visual_.l - pad, visual_.t - pad, visual_.r + pad, visual_.b + pad};
  MONITORINFO mi{sizeof(mi)};
  if (!GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi)) return false;
  if (!IntersectRect(&r, &r, &mi.rcMonitor) || r.right - r.left < 16 || r.bottom - r.top < 16) return false;
  const int w = r.right - r.left, h = r.bottom - r.top;
  const int gw = std::clamp(w / 8, 8, 96), gh = std::clamp(h / 8, 8, 64);  // cells of about 8 px
  HDC screen = GetDC(nullptr);
  if (!screen) return false;
  HDC mem = CreateCompatibleDC(screen);
  BITMAPINFO bi{};
  bi.bmiHeader = {sizeof(BITMAPINFOHEADER), gw, -gh, 1, 32, BI_RGB};
  void* bits = nullptr;
  HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  bool ok = false;
  if (dib && bits) {
    HGDIOBJ old = SelectObject(mem, dib);
    SetStretchBltMode(mem, HALFTONE);
    SetBrushOrgEx(mem, 0, 0, nullptr);
    ok = StretchBlt(mem, 0, 0, gw, gh, screen, r.left, r.top, w, h, SRCCOPY) != 0;
    GdiFlush();
    if (ok) {
      const auto* p = static_cast<const uint32_t*>(bits);
      for (int y = 0; y < gh; ++y)
        for (int x = 0; x < gw; ++x) {
          // This cell's area on screen (a cell touching Pebble may have averaged some of it in).
          const RECT cell{r.left + x * w / gw - 1, r.top + y * h / gh - 1, r.left + (x + 1) * w / gw + 1,
                          r.top + (y + 1) * h / gh + 1};
          RECT hit;
          if (!IntersectRect(&hit, &cell, &win)) px.push_back(p[y * gw + x] & 0xFFFFFF);
        }
    }
    SelectObject(mem, old);
    DeleteObject(dib);
  }
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
  return ok && px.size() >= 24;
}

void App::SampleAmbient() {
  if (!ambientOn_ || highContrast_ || hidden_ || suppressed_ || opt_.selfTest || !IsWindowVisible(hwnd_)) return;
  std::vector<uint32_t> px;
  if (SampleScreen(px)) ApplyAmbience(Analyze(px.data(), static_cast<int>(px.size())));
}

void App::SoonSampleAmbient() {
  if (hwnd_ && ambientOn_ && !opt_.selfTest) SetTimer(hwnd_, kTimerAmbientSoon, 250, nullptr);
}

void App::ApplyAmbience(const Ambience& a) {
  ambience_ = a;
  const Palette next = ambientOn_ && !highContrast_ ? AmbientPalette(a) : DefaultPalette();
  if (Difference(next, palTo_) < 0.012f) return;  // too small to notice: no churn
  palFrom_ = palShown_;
  palTo_ = next;
  motion_.Set(MKey("amb.t"), motion_.Reduced() ? 1.f : 0.f);
  Render();
}

void App::SetAmbientOn(bool on) {
  ambientOn_ = on;
  SavePrefs();
  if (on && !opt_.selfTest) {
    SetTimer(hwnd_, kTimerAmbient, kAmbientEveryMs, nullptr);
    SampleAmbient();
  } else {
    if (!on) KillTimer(hwnd_, kTimerAmbient);
    ApplyAmbience(ambience_);  // back to Pebble's own look (or on, in the self-test)
  }
}

bool App::SetStartWithWindows(bool on) {
  const std::wstring exe = ThisExe();
  if (opt_.selfTest || !persistent_) return on;  // tests and previews never touch the real sign-in entry
  SetStartup(on, exe);
  return StartupEnabled(exe);
}

// Settings is a normal window: it takes focus because you asked for it.
void App::OpenSettings(int page) {
  settings_.opacity = static_cast<int>(std::lround(idleOpacity_ * 100));
  settings_.opacityLocked = osOpaque_;
  settings_.startup = opt_.selfTest || !persistent_ ? false : StartupEnabled(ThisExe());
  settings_.onOpacity = [this](int percent, bool done) { SetIdleOpacity(percent, done); };
  settings_.onStartup = [this](bool on) { return SetStartWithWindows(on); };
  settings_.ambient = ambientOn_;
  settings_.autoUpdate = autoUpdate_;
  settings_.onAutoUpdate = [this](bool on) { SetAutoUpdate(on); };
  settings_.onAmbient = [this](bool on) { SetAmbientOn(on); };
  settings_.onAiStatus = [this](const EngineStatus& claude) { OnEngineStatus(claude); };
  if (ui_.mode != Mode::Capsule) Collapse(false);  // a draft in the field is kept
  settings_.Show(hwnd_, icon_, page);
}

void App::ConfirmVoice() {
  if (!realVoice_) {
    ui_.voice = Voice::Transcribing;
    ui_.voiceTicks = 0;
    SetTimer(hwnd_, kTimerTranscribe, voice_.transcribeMs, nullptr);
    return;
  }
  RecordError e = RecordError::None;
  std::vector<int16_t> s = recorder_.Stop(&e);
  if (e != RecordError::None && e != RecordError::Failed) {
    Wipe(s);
    return VoiceFail(L"Mic disconnected", true);
  }
  FinishRecording(std::move(s));
}

void App::FinishRecording(std::vector<int16_t> samples) {
  // Too short or silent: don't upload, offer to record again.
  if (samples.size() < kSpeechRate * 3 / 10 || PeakRms(samples, kSpeechRate / 10) < 0.003f) {
    Wipe(samples);
    return VoiceFail(L"Didn\u2019t hear anything", true);
  }
  audio_ = std::move(samples);
  SendAudio();
}

void App::SendAudio() {
  std::wstring key;
  if (!ReadDeepgramKey(key)) {
    DiscardAudio();
    return VoiceFail(L"Add a Deepgram key", false, true);
  }
  ui_.voice = Voice::Transcribing;
  ui_.voiceTicks = 0;
  SetTimer(hwnd_, kTimerVoice, ui_.voiceTickMs, nullptr);
  job_ = TranscribeJob::Start(hwnd_, WM_APP_VOICE, ++sttId_, EncodeWav(audio_), std::move(key));
}

// Retry resends the same speech when we still hold it; otherwise records again.
void App::RetryVoice() {
  if (realVoice_ && !audio_.empty()) return SendAudio();
  StartVoice();
}

void App::OnVoiceMessage(WPARAM wp, LPARAM lp) {
  if (wp == TranscribeJob::kTranscribed) {
    std::unique_ptr<SttResult> r(reinterpret_cast<SttResult*>(lp));
    if (r->id != sttId_ || ui_.voice != Voice::Transcribing) return;  // cancelled or superseded
    job_.reset();
    switch (r->error) {
      case SttError::None:
        DiscardAudio();
        KillTimer(hwnd_, kTimerVoice);
        ui_.voice = Voice::Off;
        ui_.edit.SetText(r->transcript);
        fromVoice_ = true;
        ui_.fieldFocused = true;
        Wipe(r->transcript);
        break;
      case SttError::Empty:
        DiscardAudio();
        VoiceFail(L"Didn\u2019t catch any words", true);
        break;
      case SttError::NoConnection: VoiceFail(L"No connection", true); break;
      case SttError::Timeout: VoiceFail(L"Deepgram timed out", true); break;
      case SttError::Busy: VoiceFail(L"Deepgram is busy", true); break;
      case SttError::Server: VoiceFail(L"Deepgram error", true); break;
      case SttError::KeyRejected:
        DiscardAudio();
        VoiceFail(L"Deepgram key rejected", false, true);
        break;
      case SttError::NoCredit:
        DiscardAudio();
        VoiceFail(L"Deepgram credit used up", false);
        break;
      default:
        DiscardAudio();
        VoiceFail(L"Couldn\u2019t transcribe", false);
        break;
    }
    Render();
    return;
  }
  if (wp == Recorder::kRecordStopped && ui_.voice == Voice::Listening) {
    const auto e = static_cast<RecordError>(lp);
    std::vector<int16_t> s = recorder_.Stop();
    if (e == RecordError::None) {
      FinishRecording(std::move(s));  // reached the length cap: transcribe what we have
    } else {
      Wipe(s);
      VoiceFail(L"Mic disconnected", true);
    }
    Render();
  }
}

void App::SetHidden(bool hidden) {
  hidden_ = hidden;
  if (hidden) {
    if (ui_.mode != Mode::Capsule) Collapse(false);
    Render();  // fades out; the window is hidden once it's transparent
    if (motion_.Reduced()) ShowWindow(hwnd_, SW_HIDE);
  } else {
    EnsureAnchorOnScreen();
    Render();
    if (!suppressed_) ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    SoonSampleAmbient();
  }
  UpdateHook();
}

void App::Activate(Act act, int arg, bool fromKeyboard) {
  const LocalTime now = clock_->Now();
  // An open view menu closes on any click that isn't one of its own items.
  if (ui_.menuOpen && act != Act::ViewMenu && act != Act::Tab && act != Act::Pin &&
      act != Act::GroupBy) {
    ui_.menuOpen = false;
    if (act == Act::List || act == Act::Surface) return Render();
  }
  switch (act) {
    case Act::Surface:
    case Act::Title:
      if (ui_.orbShown) {  // the orb brings the capsule back
        ui_.tucked = false;
        SavePrefs();
        break;
      }
      if (aiSetupFlash_ && !ui_.flash.empty() && ui_.mode == Mode::Capsule) {  // "sign in to Claude Code": go fix it
        aiSetupFlash_ = false;
        return OpenSettings(SettingsWindow::kAi);
      }
      if (ui_.mode == Mode::Capsule) return Expand();
      if (ui_.mode == Mode::Panel && act == Act::Title) return Collapse(true);  // the capsule toggles the list
      break;
    case Act::Tuck:
      ui_.tucked = true;
      ui_.peek = false;
      SavePrefs();
      if (ui_.mode == Mode::Panel) return Collapse(true);
      break;
    case Act::Add:
      if (ui_.mode == Mode::Panel) {
        ui_.fieldFocused = true;
        TakeFocus();
        break;
      }
      return OpenCapture();
    case Act::ViewMenu:
      ui_.menuOpen = !ui_.menuOpen;
      break;
    case Act::CapsuleMic:
    case Act::FieldMic:
      if (ui_.mode == Mode::Capsule) {
        ui_.flash.clear();
        ui_.mode = Mode::Capture;
      }
      StartVoice();
      TakeFocus();
      UpdateHook();
      break;
    case Act::Row:
      if (!fromKeyboard) {
        const ULONGLONG t = GetTickCount64();
        if (lastRowClick_ == arg && t - lastRowClickAt_ <= GetDoubleClickTime()) {
          lastRowClick_ = 0;
          return OpenEditor(arg);
        }
        lastRowClick_ = arg;
        lastRowClickAt_ = t;
        break;
      }
      [[fallthrough]];
    case Act::Check:
      if (const Task* t = store_.Find(arg)) {
        const bool nowDone = !t->done;
        if (SetTaskDone(arg, nowDone)) {
          auto& rd = ui_.recentDone;
          rd.erase(std::remove_if(rd.begin(), rd.end(), [&](const auto& d) { return d.first == arg; }), rd.end());
          if (nowDone) rd.push_back({arg, MotionNow()});  // the row shows its check, then folds away
        }
      }
      break;
    case Act::Tab:
      ui_.tab = static_cast<Tab>(arg);
      ui_.scroll = 0;
      ui_.menuOpen = false;
      SavePrefs();
      break;
    case Act::GroupBy:
      ui_.groupBy = arg == 1 ? GroupBy::List : GroupBy::Priority;
      ui_.menuOpen = false;
      SavePrefs();
      break;
    case Act::Pin:
      ui_.pinned = !ui_.pinned;
      ui_.menuOpen = false;
      UpdateHook();
      SavePrefs();
      break;
    case Act::Collapse:
      return Collapse(true);
    case Act::ToggleCompleted:
      ui_.completedOpen = !ui_.completedOpen;
      break;
    case Act::Field:
      ui_.fieldFocused = true;
      TakeFocus();
      break;
    case Act::VoiceCancel:
      StopVoice();
      if (ui_.mode == Mode::Capture && ui_.edit.text.empty()) return Collapse(true);
      ui_.fieldFocused = ui_.mode == Mode::Capture;
      if (ui_.mode == Mode::Panel) ReturnFocus();
      break;
    case Act::VoiceConfirm:
      ConfirmVoice();
      break;
    case Act::VoiceRetry:
      RetryVoice();
      break;
    case Act::VoiceSetup:
      StopVoice();
      OpenSettings(SettingsWindow::kVoice);
      return;
    case Act::VoiceType:
      StopVoice();
      ui_.fieldFocused = true;
      TakeFocus();
      break;
    case Act::Undo:
      UndoLast();
      return;
    case Act::RowMore:
      ShowTaskMenu(arg, MenuPart::All, nullptr);
      return;
    case Act::RowDue:
      ShowTaskMenu(arg, MenuPart::Deadline, nullptr);
      return;
    case Act::RowPriority:
      ShowTaskMenu(arg, MenuPart::Priority, nullptr);
      return;
    default:
      break;
  }
  Render();
}

void App::ArmMinuteTimer() {
  const UINT ms = MsUntilNextMinute(clock_->Now()) + 20;
  SetCoalescableTimer(hwnd_, kTimerMinute, ms, nullptr, 50);
}

void App::OnMinute() {
  KillTimer(hwnd_, kTimerMinute);
  ArmMinuteTimer();
  if (!hidden_) Render();
}

// ---------------------------------------------------------------- input

D2D1_POINT_2F App::ClientToDip(int x, int y) const {
  return D2D1::Point2F((x - padPx_) / scale_, (y - padPx_) / scale_);
}

const Hit* App::HitAt(float x, float y) const {
  for (auto it = hits_.rbegin(); it != hits_.rend(); ++it)
    if (x >= it->r.left && x < it->r.right && y >= it->r.top && y < it->r.bottom) return &*it;
  return nullptr;
}

void App::PointerPos(POINT& pt) const {
  if (testPointer_) pt = testPt_;
  else GetCursorPos(&pt);
}

void App::OnMouseMove(int x, int y) {
  if (!tracking_) {
    TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
    TrackMouseEvent(&tme);
    tracking_ = true;
  }
  if (ui_.drag.active) {
    PointerPos(dragPt_);
    Render();
    return;
  }
  if (mouseDown_) {
    POINT pt;
    PointerPos(pt);
    // A press anywhere on an open task that turns into a drag picks the row up; elsewhere it moves Pebble.
    const bool onRow = downAct_ == Act::Row || downAct_ == Act::Check || downAct_ == Act::RowPriority ||
                       downAct_ == Act::RowDue || downAct_ == Act::RowMore;
    const Task* rowTask = onRow && ui_.mode == Mode::Panel ? store_.Find(downArg_) : nullptr;
    if (!dragging_ && rowTask && !rowTask->done &&
        (std::abs(pt.x - downScreen_.x) > GetSystemMetrics(SM_CXDRAG) ||
         std::abs(pt.y - downScreen_.y) > GetSystemMetrics(SM_CYDRAG))) {
      dragPt_ = pt;
      StartRowDrag(downArg_);
      Render();
      return;
    }
    const bool draggable = downAct_ == Act::Surface || downAct_ == Act::Title || downAct_ == Act::List ||
                           downAct_ == Act::Row || downAct_ == Act::Tuck;
    if (!dragging_ && draggable &&
        (std::abs(pt.x - downScreen_.x) > GetSystemMetrics(SM_CXDRAG) ||
         std::abs(pt.y - downScreen_.y) > GetSystemMetrics(SM_CYDRAG))) {
      dragging_ = true;
      ui_.peek = false;
    }
    if (dragging_) {
      // The surface follows the pointer; it docks to the nearer side when dropped.
      dragLeft_ = downVisual_.l + (pt.x - downScreen_.x);
      const int sh = static_cast<int>(std::lround(theme::StripH * scale_));
      const int stripTop = (anchor_.v == VAlign::Top ? downVisual_.t : downVisual_.b - sh) + (pt.y - downScreen_.y);
      anchor_.x = pt.x;  // keeps the anchor on the monitor under the pointer
      anchor_.y = anchor_.v == VAlign::Top ? stripTop : stripTop + sh;
      Render();
      return;
    }
  }
  const D2D1_POINT_2F p = ClientToDip(x, y);
  const Hit* h = HitAt(p.x, p.y);
  Act act = h ? h->act : Act::None;
  const int arg = h ? h->arg : 0;
  if ((act == Act::Surface && !ui_.orbShown) || act == Act::List) act = Act::None;
  if (act != ui_.hoverAct || arg != ui_.hoverArg) {
    ui_.hoverAct = act;
    ui_.hoverArg = arg;
    // A long capsule title glides into view while hovered (drawn in Views); it no longer widens the capsule.
    Render();
  }
}

void App::OnButtonDown(int x, int y) {
  SetCapture(hwnd_);
  mouseDown_ = true;
  dragging_ = false;
  PointerPos(downScreen_);
  downVisual_ = visual_;
  const D2D1_POINT_2F p = ClientToDip(x, y);
  const Hit* h = HitAt(p.x, p.y);
  downAct_ = h ? h->act : Act::None;
  downArg_ = h ? h->arg : 0;
  ui_.pressAct = downAct_;
  if (downAct_ == Act::Field) {
    ui_.fieldFocused = true;
    ui_.focusVisible = false;
    ui_.edit.SetCaret(FieldHitTest(gfx_, ui_, p.x), KeyDown(VK_SHIFT));
    TakeFocus();
    Render();
  }
}

void App::OnButtonUp(int x, int y) {
  // Read state first: ReleaseCapture sends WM_CAPTURECHANGED synchronously, which clears it.
  const bool wasDown = mouseDown_, wasDragging = dragging_;
  mouseDown_ = dragging_ = false;
  if (ui_.drag.active) {
    EndRowDrag(true);
    if (GetCapture() == hwnd_) ReleaseCapture();
    OnMouseMove(x, y);  // what's under the pointer now
    return;
  }
  if (GetCapture() == hwnd_) ReleaseCapture();
  if (wasDragging) return DockAfterDrag();
  if (!wasDown) return;
  const D2D1_POINT_2F p = ClientToDip(x, y);
  const Hit* h = HitAt(p.x, p.y);
  if (h && h->act == downAct_ && h->arg == downArg_ && h->act != Act::Field) {
    ui_.focusVisible = false;
    Activate(h->act, h->arg, false);
  }
}

void App::OnWheel(int delta) {
  if (ui_.mode != Mode::Panel) return;
  ui_.scroll -= delta / 120.f * 40.f;
  Render();
}

void App::MoveFocus(int dir, bool rowsOnly) {
  std::vector<const Hit*> list;
  for (auto& h : hits_)
    if (h.focusable && (!rowsOnly || h.act == Act::Row)) list.push_back(&h);
  if (list.empty()) return;
  int idx = -1;
  const Act cur = ui_.fieldFocused ? Act::Field : ui_.focusAct;
  const int curArg = ui_.fieldFocused ? 0 : ui_.focusArg;
  for (int i = 0; i < static_cast<int>(list.size()); ++i)
    if (list[i]->act == cur && list[i]->arg == curArg) idx = i;
  const int n = static_cast<int>(list.size());
  idx = idx < 0 ? (dir > 0 ? 0 : n - 1) : ((idx + dir) % n + n) % n;
  ui_.focusAct = list[idx]->act;
  ui_.focusArg = list[idx]->arg;
  ui_.fieldFocused = ui_.focusAct == Act::Field;
  ui_.focusVisible = true;
  if (ui_.focusAct == Act::Row) ui_.revealId = ui_.focusArg;
  Render();
}

bool App::OnKey(WPARAM vk) {
  if (ui_.drag.active) {  // holding a row: Esc puts it back, other keys wait
    if (vk == VK_ESCAPE) EndRowDrag(false), mouseDown_ = false;
    return true;
  }
  const bool ctrl = KeyDown(VK_CONTROL), shift = KeyDown(VK_SHIFT);
  if (ui_.voice != Voice::Off) {
    if (vk == VK_ESCAPE) Activate(Act::VoiceCancel, 0, true);
    else if (vk == VK_TAB) MoveFocus(shift ? -1 : 1, false);
    else if (vk == VK_RETURN || vk == VK_SPACE) {
      if (ui_.focusVisible && ui_.focusAct >= Act::VoiceCancel && ui_.focusAct <= Act::VoiceType)
        Activate(ui_.focusAct, 0, true);
      else if (ui_.voice == Voice::Listening) Activate(Act::VoiceConfirm, 0, true);
      else if (ui_.voice == Voice::Failed) Activate(ui_.voiceNeedsKey ? Act::VoiceSetup : ui_.voiceCanRetry ? Act::VoiceRetry : Act::VoiceType, 0, true);
    } else return false;
    return true;
  }
  if (ui_.fieldFocused) {
    TextEdit& e = ui_.edit;
    switch (vk) {
      case VK_RETURN: Commit(); return true;
      case VK_ESCAPE: CancelCapture(); return true;
      case VK_TAB:
        if (ui_.mode == Mode::Panel || ui_.mode == Mode::Capture) MoveFocus(shift ? -1 : 1, false);
        return true;
      case VK_LEFT: e.Move(-1, ctrl, shift); break;
      case VK_RIGHT: e.Move(+1, ctrl, shift); break;
      case VK_HOME: e.Home(shift); break;
      case VK_END: e.End(shift); break;
      case VK_BACK: e.Backspace(ctrl); break;
      case VK_DELETE: e.Delete(ctrl); break;
      case 'A': if (!ctrl) return false; e.SelectAll(); break;
      case 'C': if (!ctrl) return false; if (e.HasSelection()) SetClipboard(hwnd_, e.Selected()); return true;
      case 'X':
        if (!ctrl) return false;
        if (e.HasSelection()) { SetClipboard(hwnd_, e.Selected()); e.Backspace(false); }
        break;
      case 'V': if (!ctrl) return false; e.Insert(GetClipboard(hwnd_)); break;
      default: return false;
    }
    Render();
    return true;
  }
  switch (vk) {
    case VK_ESCAPE:
      if (ui_.menuOpen) {
        ui_.menuOpen = false;
        Render();
      } else {
        Collapse(true);
      }
      return true;
    case VK_TAB: MoveFocus(shift ? -1 : 1, false); return true;
    case VK_DOWN: MoveFocus(+1, true); return true;
    case VK_UP: MoveFocus(-1, true); return true;
    case VK_RETURN:
    case VK_SPACE:
      // On a task, Enter opens its details and Space ticks it off.
      if (vk == VK_RETURN && ui_.focusAct == Act::Row && ui_.mode == Mode::Panel) {
        const Task* t = store_.Find(ui_.focusArg);
        if (t && !t->done) {
          OpenEditor(ui_.focusArg);
          return true;
        }
      }
      if (ui_.focusAct != Act::None) Activate(ui_.focusAct, ui_.focusArg, true);
      return true;
    case '1': case '2': case '3':
      if (ctrl && ui_.mode == Mode::Panel) { Activate(Act::Tab, static_cast<int>(vk - '1'), true); return true; }
      // On a focused task: 1 High, 2 Medium, 3 Low.
      if (!ctrl && ui_.mode == Mode::Panel && ui_.focusAct == Act::Row && !ui_.fieldFocused) {
        const Task* t = store_.Find(ui_.focusArg);
        if (t && !t->done) {
          const int p = vk == '1' ? kHigh : vk == '2' ? kMedium : kLow;
          if (t->priority != p) SetPriority(ui_.focusArg, p);
          return true;
        }
      }
      return false;
    case VK_APPS:  // also Shift+F10
      if (ui_.mode == Mode::Panel && ui_.focusAct == Act::Row) {
        const Task* t = store_.Find(ui_.focusArg);
        if (t && !t->done) ShowTaskMenu(ui_.focusArg, MenuPart::All, nullptr);
        return true;
      }
      return false;
    case VK_DELETE:
      if (ui_.mode == Mode::Panel && ui_.focusAct == Act::Row && store_.Find(ui_.focusArg)) {
        DeleteTask(ui_.focusArg);
        return true;
      }
      return false;
    case 'Z':
      if (ctrl && (editUndo_.armed || undoCapture_)) {
        UndoLast();
        return true;
      }
      return false;
    default: return false;
  }
}

void App::OnChar(wchar_t ch) {
  if (ui_.voice != Voice::Off) return;
  if (!ui_.fieldFocused) {
    if ((ch == L'n' || ch == L'N') && ui_.mode == Mode::Panel) {
      ui_.fieldFocused = true;
      ui_.focusVisible = false;
      Render();
    }
    return;
  }
  if (ch < 0x20 || ch == 0x7F) return;
  ui_.edit.Insert(std::wstring(1, ch));
  Render();
}

// ---------------------------------------------------------------- tray, menu, fullscreen

HICON App::MakeIcon(int size) {
  HDC dc = CreateCompatibleDC(nullptr);
  BITMAPINFO bi{};
  bi.bmiHeader = {sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB};
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = SelectObject(dc, bmp);
  ComPtr<ID2D1DCRenderTarget> rt;
  const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
  gfx_.Factory()->CreateDCRenderTarget(&props, &rt);
  RECT rc{0, 0, size, size};
  rt->BindDC(dc, &rc);
  rt->BeginDraw();
  rt->Clear(D2D1::ColorF(0, 0, 0, 0));
  gfx_.Begin(rt.Get());
  DrawMark(gfx_, size / 2.f, size / 2.f, size / 1.34f);
  rt->EndDraw();
  GdiFlush();
  // Icons expect straight alpha.
  auto* px = static_cast<uint8_t*>(bits);
  for (int i = 0; i < size * size; ++i, px += 4)
    if (px[3] && px[3] < 255)
      for (int c = 0; c < 3; ++c) px[c] = static_cast<uint8_t>(std::min(255, px[c] * 255 / px[3]));
  SelectObject(dc, old);
  HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
  ICONINFO ii{TRUE, 0, 0, mask, bmp};
  HICON icon = CreateIconIndirect(&ii);
  DeleteObject(mask);
  DeleteObject(bmp);
  DeleteDC(dc);
  return icon;
}

void App::AddTrayIcon() {
  nid_ = {};
  nid_.cbSize = sizeof(nid_);
  nid_.hWnd = hwnd_;
  nid_.uID = 1;
  nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
  nid_.uCallbackMessage = WM_APP_TRAY;
  nid_.hIcon = trayIcon_;
  wcscpy_s(nid_.szTip, (L"Pebble \u2014 " + ui_.shortcutLabel + L" to capture").c_str());
  Shell_NotifyIconW(NIM_ADD, &nid_);
  nid_.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &nid_);
}

void App::ShowMenu(POINT pt) {
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING, IDM_TOGGLE, hidden_ ? L"Show Pebble" : L"Hide Pebble");
  AppendMenuW(m, MF_STRING, IDM_OPEN, L"Open list");
  AppendMenuW(m, MF_STRING | (hotkeyOk_ ? 0 : 0), IDM_CAPTURE,
              hotkeyOk_ ? (L"Capture\t" + ui_.shortcutLabel).c_str() : L"Capture (no shortcut free)");
  AppendMenuW(m, MF_STRING | (ui_.pinned ? MF_CHECKED : 0), IDM_PIN, L"Keep list open");
  AppendMenuW(m, MF_STRING, IDM_TUCK, ui_.tucked ? L"Show capsule" : L"Tuck into edge");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, IDM_RESET, L"Reset position");
  if (clock_->IsPreview()) {
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_ADVANCE, L"Preview clock: +5 min");
    AppendMenuW(m, MF_STRING, IDM_REWIND, L"Preview clock: \u22125 min");
  }
  if (!realVoice_)
    AppendMenuW(m, MF_STRING | (voice_.failNext ? MF_CHECKED : 0), IDM_VOICEFAIL, L"Voice fixture: fail next");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  if (undoCapture_) AppendMenuW(m, MF_STRING, IDM_UNDO, L"Undo last capture");
  AppendMenuW(m, MF_STRING, IDM_SETTINGS, L"Settings\u2026");
  AppendMenuW(m, MF_STRING, IDM_QUIT, L"Quit Pebble");

  HWND before = GetForegroundWindow();
  menuOpen_ = true;
  SetForegroundWindow(hwnd_);
  const UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd_, nullptr);
  menuOpen_ = false;
  PostMessageW(hwnd_, WM_NULL, 0, 0);
  DestroyMenu(m);
  if (cmd != IDM_CAPTURE && before && before != hwnd_ && GetForegroundWindow() == hwnd_) SetForegroundWindow(before);

  switch (cmd) {
    case IDM_TOGGLE: SetHidden(!hidden_); break;
    case IDM_OPEN: if (hidden_) SetHidden(false); Expand(); break;
    case IDM_CAPTURE: prevForeground_ = before != hwnd_ ? before : nullptr; OpenCapture(); break;
    case IDM_PIN: ui_.pinned = !ui_.pinned; if (ui_.pinned && ui_.mode == Mode::Capsule) Expand(); UpdateHook(); SavePrefs(); Render(); break;
    case IDM_RESET: if (hidden_) SetHidden(false); ResetPosition(); SavePrefs(); break;
    case IDM_TUCK:
      if (hidden_) SetHidden(false);
      ui_.tucked = !ui_.tucked;
      if (ui_.tucked && ui_.mode == Mode::Panel) Collapse(false);
      SavePrefs();
      Render();
      break;
    case IDM_ADVANCE: clock_->Advance(300); OnMinute(); break;
    case IDM_REWIND: clock_->Advance(-300); OnMinute(); break;
    case IDM_VOICEFAIL: voice_.failNext = !voice_.failNext; break;
    case IDM_QUIT: DestroyWindow(hwnd_); break;
    case IDM_SETTINGS: OpenSettings(); break;
    case IDM_UNDO: UndoLast(); break;
    default: break;
  }
}

void App::CheckFullscreen() {
  HWND fg = GetForegroundWindow();
  if (!fg || fg == hwnd_) return;
  bool fs = false;
  QUERY_USER_NOTIFICATION_STATE st{};
  if (SUCCEEDED(SHQueryUserNotificationState(&st)))
    fs = st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_PRESENTATION_MODE;
  if (!fs) {
    wchar_t cls[64] = {};
    GetClassNameW(fg, cls, 64);
    if (wcscmp(cls, L"Progman") && wcscmp(cls, L"WorkerW") && wcscmp(cls, L"Shell_TrayWnd")) {
      RECT wr;
      GetWindowRect(fg, &wr);
      HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
      MONITORINFO mi{sizeof(mi)};
      if (mon && GetMonitorInfoW(mon, &mi) && EqualRect(&wr, &mi.rcMonitor) &&
          mon == MonitorFromPoint({anchor_.x, anchor_.y}, MONITOR_DEFAULTTONEAREST))
        fs = true;
    }
  }
  if (fs != suppressed_) {
    suppressed_ = fs;
    if (!hidden_) ShowWindow(hwnd_, fs ? SW_HIDE : SW_SHOWNOACTIVATE);
    if (!fs) Render();
  }
}

// ---------------------------------------------------------------- window procedure

LRESULT CALLBACK App::MouseHook(int code, WPARAM wp, LPARAM lp) {
  if (code == HC_ACTION && g_app && (wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN || wp == WM_MBUTTONDOWN)) {
    const auto* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
    RECT er{};
    const bool inEditor = g_app->editor_.hwnd() && GetWindowRect(g_app->editor_.hwnd(), &er) && PtInRect(&er, m->pt);
    if (!g_app->menuOpen_ && !inEditor && !g_app->visual_.Contains(m->pt.x, m->pt.y))
      PostMessageW(g_app->hwnd_, WM_APP_OUTSIDE, 0, 0);
  }
  return CallNextHookEx(nullptr, code, wp, lp);
}

void CALLBACK App::ForegroundHook(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
  if (g_app && g_app->hwnd_) PostMessageW(g_app->hwnd_, WM_APP_FOREGROUND, 0, 0);
}

LRESULT CALLBACK App::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  App* self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (msg == WM_NCCREATE) {
    self = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->hwnd_ = hwnd;
  }
  return self ? self->Handle(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT App::Handle(UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == taskbarCreated_ && taskbarCreated_) {
    AddTrayIcon();
    return 0;
  }
  if (msg == showExisting_ && showExisting_) {  // Pebble was launched again: bring this one forward
    if (hidden_) SetHidden(false);
    if (suppressed_) {
      suppressed_ = false;
      ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    }
    ui_.tucked = false;
    engagedAt_ = motion_.Now();
    SavePrefs();
    Render();
    return 0;
  }
  switch (msg) {
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_ACTIVATE:
      ui_.active = LOWORD(wp) != WA_INACTIVE;
      if (ui_.active) SetFocus(hwnd_);
      else if (ui_.mode == Mode::Capture && ui_.voice == Voice::Off && !menuOpen_) return Collapse(false), 0;
      Render();
      return 0;
    case WM_MOUSEMOVE:
      OnMouseMove(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = false;
      KillTimer(hwnd_, kTimerHover);
      ui_.hoverAct = Act::None;
      ui_.peek = false;
      Render();  // also starts the countdown to the idle opacity
      return 0;
    case WM_LBUTTONDOWN:
      OnButtonDown(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      return 0;
    case WM_LBUTTONUP:
      OnButtonUp(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      if (ui_.pressAct != Act::None) {
        ui_.pressAct = Act::None;
        Render();
      }
      return 0;
    case WM_CAPTURECHANGED:
      mouseDown_ = dragging_ = false;
      EndRowDrag(false);  // something took the mouse away: put the row back
      if (ui_.pressAct != Act::None) {
        ui_.pressAct = Act::None;
        Render();
      }
      return 0;
    case WM_RBUTTONUP: {
      if (ui_.drag.active) return 0;
      POINT pt;
      GetCursorPos(&pt);
      const D2D1_POINT_2F p = ClientToDip(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      const Hit* h = ui_.mode == Mode::Panel ? HitAt(p.x, p.y) : nullptr;
      if (h && (h->act == Act::Row || h->act == Act::Check || h->act == Act::RowMore || h->act == Act::RowDue ||
                h->act == Act::RowPriority)) {
        const Task* t = store_.Find(h->arg);
        if (t && !t->done) {
          ShowTaskMenu(h->arg, MenuPart::All, &pt);
          return 0;
        }
      }
      ShowMenu(pt);
      return 0;
    }
    case WM_SYSKEYDOWN:
      if (wp == VK_F10 && KeyDown(VK_SHIFT) && OnKey(VK_APPS)) return 0;
      // Alt+Up / Alt+Down move the focused task.
      if ((wp == VK_UP || wp == VK_DOWN) && ui_.mode == Mode::Panel && ui_.focusAct == Act::Row && !ui_.fieldFocused &&
          ui_.voice == Voice::Off && !ui_.drag.active) {
        ui_.focusVisible = true;
        MoveRow(ui_.focusArg, wp == VK_UP ? -1 : +1);
        return 0;
      }
      break;
    case WM_MOUSEWHEEL:
      OnWheel(GET_WHEEL_DELTA_WPARAM(wp));
      return 0;
    case WM_KEYDOWN:
      if (OnKey(wp)) return 0;
      break;
    case WM_CHAR:
      OnChar(static_cast<wchar_t>(wp));
      return 0;
    case WM_IME_STARTCOMPOSITION:
      PositionIme();
      break;
    case WM_HOTKEY:
      if (wp == kHotkeyCapture) OpenCapture();
      return 0;
    case WM_TIMER:
      switch (wp) {
        case kTimerMinute: OnMinute(); break;
        case kTimerFrame: Render(); break;
        case kTimerRowDrag:
          // The list usually doesn't have the keyboard, so Esc is looked for here.
          if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) EndRowDrag(false), mouseDown_ = false;
          else if (ui_.drag.again) Render();
          break;
        case kTimerRaise:
          KillTimer(hwnd_, kTimerRaise);
          if (!hidden_ && !suppressed_) RaiseTopmost();
          break;
        case kTimerFlash:
          KillTimer(hwnd_, kTimerFlash);
          ui_.flash.clear();
          ui_.flashError = false;
          ui_.flashUndo = false;
          ui_.flashBusy = false;
          aiSetupFlash_ = false;
          if (aiJob_) ShowSorting();
          Render();
          break;
        case kTimerIdle:
          KillTimer(hwnd_, kTimerIdle);
          Render();
          break;
        case kTimerUpdate:
          SetTimer(hwnd_, kTimerUpdate, kUpdateEveryMs, nullptr);
          CheckForUpdate();
          break;
        case kTimerUpdateIdle:
          if (!updateReady_.empty() && IdleForRestart()) RestartIntoUpdate();
          break;
        case kTimerAmbientSoon:
          KillTimer(hwnd_, kTimerAmbientSoon);
          SampleAmbient();
          break;
        case kTimerAmbient:
          SampleAmbient();
          break;
        case kTimerHover:
          KillTimer(hwnd_, kTimerHover);
          if (ui_.mode == Mode::Capsule && ui_.hoverAct == Act::Title && ui_.titleTruncated) {
            ui_.peek = true;
            Render();
          }
          break;
        case kTimerVoice:
          ++ui_.voiceTicks;
          if (realVoice_ && ui_.voice == Voice::Listening) {
            std::rotate(std::begin(ui_.voiceLevels), std::begin(ui_.voiceLevels) + 1, std::end(ui_.voiceLevels));
            ui_.voiceLevels[4] = recorder_.Level();
          }
          Render();
          break;
        case kTimerTranscribe:
          KillTimer(hwnd_, kTimerTranscribe);
          if (voice_.failNext) {
            voice_.failNext = false;
            VoiceFail(L"No connection", true);  // simulates the commonest retryable failure
          } else {
            StopVoice();
            ui_.edit.SetText(voice_.transcript);
            fromVoice_ = true;
            ui_.fieldFocused = true;
          }
          Render();
          break;
      }
      return 0;
    case WM_APP_VOICE:
      OnVoiceMessage(wp, lp);
      return 0;
    case WM_APP_AI:
      OnAiMessage(wp, lp);
      return 0;
    case WM_APP_UPDATE: {
      std::unique_ptr<UpdateOutcome> o(reinterpret_cast<UpdateOutcome*>(lp));
      OnUpdateOutcome(*o);
      return 0;
    }
    case WM_APP_ENGINE: {
      std::unique_ptr<EngineStatus> st(reinterpret_cast<EngineStatus*>(lp));
      OnEngineStatus(*st);
      return 0;
    }
    case WM_APP_OUTSIDE:
      if (ui_.mode == Mode::Capsule || (ui_.mode == Mode::Panel && ui_.pinned)) return 0;
      if (opt_.dragTest || opt_.shots) return 0;  // a click of yours elsewhere mustn't end these runs
      Collapse(false);
      return 0;
    case WM_APP_FOREGROUND:
      CheckFullscreen();
      SoonSampleAmbient();  // a different window is now behind or beside Pebble
      if (!hidden_ && !suppressed_) {
        RaiseTopmost();
        // Other topmost tools often re-raise on the same event; settle once more shortly after.
        SetTimer(hwnd_, kTimerRaise, 300, nullptr);
      }
      return 0;
    case WM_APP_TRAY:
      switch (LOWORD(lp)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:
          SetHidden(!hidden_);
          break;
        case WM_CONTEXTMENU:
          ShowMenu({GET_X_LPARAM(wp), GET_Y_LPARAM(wp)});
          break;
      }
      return 0;
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
      SoonSampleAmbient();
      EnsureAnchorOnScreen();
      Render();
      return 0;
    case WM_SETTINGCHANGE: {
      BOOL anim = TRUE;
      SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0);
      ui_.reducedMotion = !anim;
      ReadOsAppearance();
      SoonSampleAmbient();  // wallpaper, theme or contrast changes
      if (wp == SPI_SETWORKAREA) EnsureAnchorOnScreen();
      Render();
      return 0;
    }
    case WM_TIMECHANGE:
      OnMinute();
      return 0;
    case WM_POWERBROADCAST:
      if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) OnMinute();
      return TRUE;
    case WM_CLOSE:
      SetHidden(true);
      return 0;
    case WM_ENDSESSION:
      if (wp) SavePrefs();
      return 0;
    case WM_DESTROY:
      SavePrefs();
      StopVoice();  // close the mic and wipe any held audio before exit
      if (aiJob_) aiJob_->Cancel();  // the capture stays pending and is sorted at the next start
      aiJob_.reset();
      settings_.Close();
      Shell_NotifyIconW(NIM_DELETE, &nid_);
      if (mouseHook_) UnhookWindowsHookEx(mouseHook_);
      if (fgHook_) UnhookWinEvent(fgHook_);
      mouseHook_ = nullptr;
      fgHook_ = nullptr;
      UnregisterHotKey(hwnd_, kHotkeyCapture);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace pebble
