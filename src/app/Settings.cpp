#include "Settings.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <thread>
#include <vector>

#include "../ui/Theme.h"
#include "Version.h"
#include "../voice/Audio.h"
#include "../voice/Deepgram.h"

// Common Controls 6 so the dark control themes apply.
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace pebble {

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT WM_APP_CHECKED = WM_APP + 1;
constexpr UINT WM_APP_AI = WM_APP + 2;        // wp: generation, lp: EngineStatus[2] (receiver deletes)
constexpr UINT WM_APP_SIGNED_IN = WM_APP + 3; // the sign-in window closed
constexpr int kIdRemove = 101, kIdLink = 102, kIdSlider = 103, kIdSwitch = 104, kIdStartupLabel = 105, kIdAmbSwitch = 106,
              kIdAmbLabel = 107, kIdUpdSwitch = 108, kIdUpdLabel = 109, kIdTab = 110 /*110..112*/, kIdAiCheck = 120, kIdAiSignIn = 121, kIdAiLink = 122;
constexpr int kNotChecked = 99;
constexpr float kW = 460, kH = 480, kPad = 24;
constexpr float kTop = 66;  // pages start below the tabs
constexpr wchar_t kClass[] = L"PebbleSettings";
constexpr wchar_t kConsoleUrl[] = L"https://console.deepgram.com/";
constexpr wchar_t kClaudeSetupUrl[] = L"https://code.claude.com/docs/en/setup";
constexpr const wchar_t* kTabNames[] = {L"General", L"Voice", L"AI sorting"};

COLORREF Rgb(uint32_t c) { return RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

}  // namespace

SettingsWindow::~SettingsWindow() {
  Close();
  if (body_) DeleteObject(body_);
  if (bold_) DeleteObject(bold_);
  if (small_) DeleteObject(small_);
  if (strong_) DeleteObject(strong_);
  if (bg_) DeleteObject(bg_);
  if (field_) DeleteObject(field_);
}

int SettingsWindow::Px(float dip) const { return static_cast<int>(std::lround(dip * dpi_ / 96.f)); }

void SettingsWindow::Show(HWND owner, HICON icon, int page) {
  icon_ = icon;
  if (!hwnd_) Create(owner);
  if (!hwnd_) return;
  Refresh();
  ShowPage(page < 0 ? page_ : page);
  ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
  SetForegroundWindow(hwnd_);
  SetFocus(page_ == kVoice ? edit_ : tabs_[page_]);
}

void SettingsWindow::ShowPage(int page) {
  page_ = std::clamp(page, 0, 2);
  if (!hwnd_) return;
  for (int i = 0; i < 3; ++i)
    for (HWND h : pages_[i]) ShowWindow(h, i == page_ ? SW_SHOWNA : SW_HIDE);
  for (HWND t : tabs_) InvalidateRect(t, nullptr, TRUE);
  ShowAi();  // the AI page's optional controls follow the page
  if (!checking_) SetResult(L"", Rgb(theme::TextSecondary));  // a message belongs to the page it came from
  InvalidateRect(hwnd_, nullptr, TRUE);
  if (page_ == kAi && !aiChecked_ && !aiChecking_) CheckAi();
}

// Asks both CLIs for their status on a worker thread (each takes a second or two).
void SettingsWindow::CheckAi() {
  aiChecking_ = true;
  const int gen = ++aiGen_;
  ShowAi();
  HWND target = hwnd_;
  std::thread([target, gen] {
    auto* r = new EngineStatus[2]{CheckEngine(Engine::Claude), CheckEngine(Engine::Codex)};
    if (!PostMessageW(target, WM_APP_AI, gen, reinterpret_cast<LPARAM>(r))) delete[] r;
  }).detach();
}

std::wstring SettingsWindow::AiText() const {
  wchar_t a[256], b[256];
  GetWindowTextW(aiStatus_, a, 256);
  GetWindowTextW(aiDetail_, b, 256);
  return std::wstring(a) + L" | " + b;
}

void SettingsWindow::ShowAi() {
  if (!hwnd_) return;
  std::wstring status, detail, codex;
  bool canSignIn = false;
  if (aiChecking_ && !aiChecked_) {
    status = L"Checking Claude Code\u2026";
  } else if (!claude_.installed) {
    status = L"Claude Code isn\u2019t installed";
    detail = L"Install it, then choose Check again. Until then, notes are saved to Inbox as written.";
  } else if (!claude_.signInKnown) {
    status = L"Claude Code didn\u2019t answer";
    detail = L"Pebble couldn\u2019t ask whether you\u2019re signed in. Try Check again.";
    canSignIn = true;
  } else if (!claude_.signedIn) {
    status = L"Claude Code needs you to sign in";
    detail = L"Sign in opens Claude\u2019s own sign-in in a window. Pebble never sees your details.";
    canSignIn = true;
  } else {
    status = L"Ready \u00b7 Claude Code " + claude_.version.substr(0, claude_.version.find(L' '));
    detail = L"Signed in";
    if (!claude_.plan.empty()) detail += L" \u00b7 " + claude_.plan + L" plan";
    if (claude_.daysLeft >= 0 && claude_.daysLeft <= 7)
      detail += L" \u00b7 sign-in renews in " + std::to_wstring(claude_.daysLeft) + (claude_.daysLeft == 1 ? L" day" : L" days");
    canSignIn = claude_.daysLeft >= 0 && claude_.daysLeft <= 3;
  }
  if (signingIn_) detail = L"Finish signing in in the window that opened. Pebble checks again when it closes.";
  if (!aiChecked_) codex = L"Checking\u2026";
  else if (!codex_.installed) codex = L"Not installed on this PC. Pebble sorts with Claude Code.";
  else
    codex = L"Installed" + (codex_.version.empty() ? L"" : L" (" + codex_.version + L")") +
            (codex_.signInKnown ? (codex_.signedIn ? L", signed in." : L", not signed in.") : L".") +
            L" Pebble sorts with Claude Code; Codex isn\u2019t wired in yet.";
  SetWindowTextW(aiStatus_, status.c_str());
  SetWindowTextW(aiDetail_, detail.c_str());
  SetWindowTextW(codexStatus_, codex.c_str());
  EnableWindow(aiCheck_, !aiChecking_ && !signingIn_);
  EnableWindow(aiSignIn_, canSignIn && !signingIn_);
  ShowWindow(aiSignIn_, page_ == kAi && (canSignIn || signingIn_) ? SW_SHOWNA : SW_HIDE);
  ShowWindow(aiLink_, page_ == kAi && aiChecked_ && !claude_.installed ? SW_SHOWNA : SW_HIDE);
  RECT dot{Px(kPad), Px(kTop + 92), Px(kPad + 14), Px(kTop + 120)};
  InvalidateRect(hwnd_, &dot, TRUE);
}

void SettingsWindow::SignIn() {
  HANDLE proc = StartSignIn(Engine::Claude);
  if (!proc) {
    SetResult(L"Couldn\u2019t open Claude Code\u2019s sign-in.", Rgb(theme::Overdue));
    return;
  }
  signingIn_ = true;
  ShowAi();
  HWND target = hwnd_;
  std::thread([target, proc] {
    WaitForSingleObject(proc, INFINITE);
    CloseHandle(proc);
    PostMessageW(target, WM_APP_SIGNED_IN, 0, 0);
  }).detach();
}

// The page tabs: the chosen one sits on a raised pill.
void SettingsWindow::DrawTab(const DRAWITEMSTRUCT* d, int index) {
  const bool on = index == page_;
  ID2D1DCRenderTarget* rt = BeginD2D(d->hDC, d->rcItem);
  if (rt) {
    ComPtr<ID2D1SolidColorBrush> b;
    const float w = static_cast<float>(d->rcItem.right - d->rcItem.left), h = static_cast<float>(d->rcItem.bottom - d->rcItem.top);
    auto col = [](uint32_t c, float a = 1.f) {
      return D2D1::ColorF(((c >> 16) & 0xFF) / 255.f, ((c >> 8) & 0xFF) / 255.f, (c & 0xFF) / 255.f, a);
    };
    rt->CreateSolidColorBrush(col(theme::base::Surface), &b);
    rt->Clear(col(theme::base::Surface));
    const float r = h / 2 - 1;
    const D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(D2D1::RectF(1, 1, w - 1, h - 1), r, r);
    if (on) {
      b->SetColor(col(theme::base::Card));
      rt->FillRoundedRectangle(pill, b.Get());
      b->SetColor(col(theme::base::CardEdge));
      rt->DrawRoundedRectangle(pill, b.Get(), 1.f);
    }
    if (d->itemState & ODS_FOCUS) {
      b->SetColor(col(theme::Accent, 0.9f));
      rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.75f, 0.75f, w - 0.75f, h - 0.75f), r + 0.5f, r + 0.5f),
                               b.Get(), 1.5f);
    }
    rt->EndDraw();
  }
  SetBkMode(d->hDC, TRANSPARENT);
  SetTextColor(d->hDC, Rgb(on ? theme::TextPrimary : theme::TextSecondary));
  HGDIOBJ of = SelectObject(d->hDC, on ? strong_ : body_);
  RECT tr = d->rcItem;
  DrawTextW(d->hDC, kTabNames[index], -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(d->hDC, of);
}

void SettingsWindow::Close() {
  ++generation_;  // a check still in flight is ignored
  checking_ = false;
  Wipe(pendingKey_);
  if (hwnd_) DestroyWindow(hwnd_);
}

void SettingsWindow::Create(HWND owner) {
  owner_ = owner;
  HINSTANCE inst = GetModuleHandleW(nullptr);
  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = Proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    registered = true;
  }
  INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES};
  InitCommonControlsEx(&icc);
  if (!bg_) bg_ = CreateSolidBrush(Rgb(theme::base::Surface));
  if (!field_) field_ = CreateSolidBrush(Rgb(theme::base::Field));

  HMONITOR mon = MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(mon, &mi);
  dpi_ = owner ? GetDpiForWindow(owner) : 96;
  const DWORD style = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
  const DWORD ex = WS_EX_APPWINDOW | WS_EX_CONTROLPARENT;
  RECT r{0, 0, Px(kW), Px(kH)};
  AdjustWindowRectExForDpi(&r, style, FALSE, ex, dpi_);
  const int w = r.right - r.left, h = r.bottom - r.top;
  const RECT& wa = mi.rcWork;
  const int x = wa.left + (wa.right - wa.left - w) / 2, y = wa.top + (wa.bottom - wa.top - h) / 2;
  hwnd_ = CreateWindowExW(ex, kClass, L"Pebble settings", style, x, y, w, h, owner, nullptr, inst, this);
  if (!hwnd_) return;

  BOOL dark = TRUE;
  DwmSetWindowAttribute(hwnd_, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
  COLORREF caption = Rgb(theme::base::Surface);
  DwmSetWindowAttribute(hwnd_, 35 /*DWMWA_CAPTION_COLOR*/, &caption, sizeof(caption));
  if (HICON icon = icon_) {
    SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
    SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
  }

  auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD st, int id, DWORD exStyle = 0) {
    return CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | st, 0, 0, 10, 10, hwnd_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
  };
  appearance_ = make(L"STATIC", L"Appearance", SS_LEFT, 0);
  opacityLabel_ = make(L"STATIC", L"Opacity when idle", SS_LEFT, 0);
  opacityValue_ = make(L"STATIC", L"", SS_RIGHT, 0);
  slider_ = make(TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS | TBS_BOTH, kIdSlider);
  SendMessageW(slider_, TBM_SETRANGE, FALSE, MAKELPARAM(40, 100));
  SendMessageW(slider_, TBM_SETLINESIZE, 0, 5);
  SendMessageW(slider_, TBM_SETPAGESIZE, 0, 10);
  opacityNote_ = make(L"STATIC", L"", SS_LEFT, 0);
  startupTitle_ = make(L"STATIC", L"Startup", SS_LEFT, 0);
  startupLabel_ = make(L"STATIC", L"Start Pebble when I sign in to Windows", SS_LEFT | SS_NOTIFY, kIdStartupLabel);
  ambLabel_ = make(L"STATIC", L"Match my background", SS_LEFT | SS_NOTIFY, kIdAmbLabel);
  ambNote_ = make(L"STATIC", L"Pebble takes on the colours around it. Text stays readable.", SS_LEFT, 0);
  ambSwitch_ = make(L"BUTTON", L"Match my background", WS_TABSTOP | BS_OWNERDRAW, kIdAmbSwitch);
  updLabel_ = make(L"STATIC", L"Keep Pebble up to date", SS_LEFT | SS_NOTIFY, kIdUpdLabel);
  updNote_ = make(L"STATIC", L"Version " PEBBLE_VERSION L". Updates install while you\u2019re away from Pebble.", SS_LEFT, 0);
  updSwitch_ = make(L"BUTTON", L"Keep Pebble up to date", WS_TABSTOP | BS_OWNERDRAW, kIdUpdSwitch);
  switch_ = make(L"BUTTON", L"Start with Windows", WS_TABSTOP | BS_OWNERDRAW, kIdSwitch);
  for (int i = 0; i < 3; ++i) tabs_[i] = make(L"BUTTON", kTabNames[i], WS_TABSTOP | BS_OWNERDRAW, kIdTab + i);
  aiTitle_ = make(L"STATIC", L"Task sorting", SS_LEFT, 0);
  aiDesc_ = make(L"STATIC",
                 L"When a note holds several tasks, Pebble asks your own Claude Code to split and file them. It "
                 L"runs only when you add a note and uses your Claude sign-in; Pebble never sees it.",
                 SS_LEFT, 0);
  aiStatus_ = make(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 0);
  aiDetail_ = make(L"STATIC", L"", SS_LEFT, 0);
  aiCheck_ = make(L"BUTTON", L"Check again", WS_TABSTOP | BS_PUSHBUTTON, kIdAiCheck);
  aiSignIn_ = make(L"BUTTON", L"Sign in\u2026", WS_TABSTOP | BS_PUSHBUTTON, kIdAiSignIn);
  aiLink_ = make(L"STATIC", L"Install Claude Code \u2197", SS_RIGHT | SS_NOTIFY, kIdAiLink);
  codexTitle_ = make(L"STATIC", L"Codex", SS_LEFT, 0);
  codexStatus_ = make(L"STATIC", L"", SS_LEFT, 0);
  title_ = make(L"STATIC", L"Voice transcription", SS_LEFT, 0);
  desc_ = make(L"STATIC",
               L"Pebble sends what you record to Deepgram to turn it into text. Your key is kept in Windows "
               L"Credential Manager for your account only and is never shown again.",
               SS_LEFT, 0);
  statusLabel_ = make(L"STATIC", L"", SS_LEFT, 0);
  link_ = make(L"STATIC", L"Get a key \u2197", SS_RIGHT | SS_NOTIFY, kIdLink);
  edit_ = make(L"EDIT", L"", WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, 0, WS_EX_CLIENTEDGE);
  resultLabel_ = make(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 0);
  remove_ = make(L"BUTTON", L"Remove key", WS_TABSTOP | BS_PUSHBUTTON, kIdRemove);
  close_ = make(L"BUTTON", L"Close", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL);
  save_ = make(L"BUTTON", L"Save", WS_TABSTOP | BS_OWNERDRAW, IDOK);  // drawn as the accent primary button
  SendMessageW(edit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Paste your Deepgram API key"));
  SendMessageW(edit_, EM_LIMITTEXT, 200, 0);
  SetWindowTheme(edit_, L"DarkMode_CFD", nullptr);
  for (HWND b : {remove_, close_, aiCheck_, aiSignIn_}) SetWindowTheme(b, L"DarkMode_Explorer", nullptr);
  pages_[kGeneral] = {appearance_, opacityLabel_, opacityValue_, slider_, opacityNote_, ambLabel_, ambSwitch_, ambNote_,
                      startupTitle_, startupLabel_, switch_, updLabel_, updSwitch_, updNote_};
  pages_[kVoice] = {title_, desc_, statusLabel_, link_, edit_, remove_, save_};
  pages_[kAi] = {aiTitle_, aiDesc_, aiStatus_, aiDetail_, aiCheck_, codexTitle_, codexStatus_};
  ShowWindow(aiSignIn_, SW_HIDE);  // shown by ShowAi only when there is something to sign in to
  ShowWindow(aiLink_, SW_HIDE);
  MakeFonts();
  Layout();
}

void SettingsWindow::MakeFonts() {
  for (HFONT* f : {&body_, &bold_, &small_})
    if (*f) DeleteObject(*f), *f = nullptr;
  auto font = [&](float px, int weight, const wchar_t* face) {
    return CreateFontW(-Px(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
  };
  body_ = font(14.5f, FW_NORMAL, L"Segoe UI Variable Text");
  if (strong_) DeleteObject(strong_);
  strong_ = font(14.5f, FW_SEMIBOLD, L"Segoe UI Variable Text");
  bold_ = font(18.f, FW_SEMIBOLD, L"Segoe UI Variable Display");
  small_ = font(13.5f, FW_NORMAL, L"Segoe UI Variable Text");
  auto set = [](HWND h, HFONT f) { SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE); };
  set(title_, bold_);
  set(aiTitle_, bold_);
  set(aiDesc_, small_);
  set(aiStatus_, strong_);
  set(aiDetail_, small_);
  set(aiLink_, body_);
  set(codexTitle_, strong_);
  set(codexStatus_, small_);
  for (HWND b : {aiCheck_, aiSignIn_}) set(b, body_);
  set(appearance_, bold_);
  set(startupTitle_, bold_);
  set(opacityLabel_, body_);
  set(opacityValue_, strong_);
  set(opacityNote_, small_);
  set(startupLabel_, body_);
  set(ambLabel_, body_);
  set(ambNote_, small_);
  set(updLabel_, body_);
  set(updNote_, small_);
  set(desc_, small_);
  set(statusLabel_, body_);
  set(link_, body_);
  set(edit_, body_);
  set(resultLabel_, small_);
  for (HWND b : {remove_, close_, save_}) set(b, body_);
}

void SettingsWindow::Layout() {
  auto place = [&](HWND h, float x, float y, float w, float hh) {
    MoveWindow(h, Px(x), Px(y), Px(w), Px(hh), TRUE);
  };
  const float inner = kW - 2 * kPad;
  for (int i = 0; i < 3; ++i) place(tabs_[i], kPad - 4 + i * 112, 16, 106, 34);
  // General
  const float g = kTop;
  place(appearance_, kPad, g, inner, 28);
  place(opacityLabel_, kPad, g + 38, inner - 60, 22);
  place(opacityValue_, kW - kPad - 60, g + 38, 60, 22);
  place(slider_, kPad - 6, g + 64, inner + 12, 30);
  place(opacityNote_, kPad, g + 98, inner, 20);
  place(ambLabel_, kPad, g + 134, inner - 60, 22);
  place(ambSwitch_, kW - kPad - 44, g + 133, 44, 24);
  place(ambNote_, kPad, g + 160, inner - 50, 20);
  place(startupTitle_, kPad, g + 204, inner, 28);
  place(startupLabel_, kPad, g + 244, inner - 60, 22);
  place(switch_, kW - kPad - 44, g + 243, 44, 24);
  place(updLabel_, kPad, g + 282, inner - 60, 22);
  place(updSwitch_, kW - kPad - 44, g + 281, 44, 24);
  place(updNote_, kPad, g + 308, inner - 50, 20);
  // Voice
  place(title_, kPad, g, inner, 28);
  place(desc_, kPad, g + 34, inner, 56);
  place(statusLabel_, kPad, g + 98, inner - 110, 22);
  place(link_, kW - kPad - 110, g + 98, 110, 22);
  place(edit_, kPad, g + 128, inner, 32);
  place(remove_, kPad, g + 176, 112, 32);
  place(save_, kW - kPad - 96, g + 176, 96, 32);
  // AI sorting
  place(aiTitle_, kPad, g, inner, 28);
  place(aiDesc_, kPad, g + 34, inner, 56);
  place(aiStatus_, kPad + 20, g + 94, inner - 20, 24);
  place(aiDetail_, kPad + 20, g + 120, inner - 20, 38);
  place(aiCheck_, kPad + 20, g + 164, 116, 32);
  place(aiSignIn_, kPad + 20 + 124, g + 164, 100, 32);
  place(aiLink_, kW - kPad - 170, g + 170, 170, 22);
  place(codexTitle_, kPad, g + 222, inner, 22);
  place(codexStatus_, kPad, g + 246, inner, 38);
  // Footer
  place(resultLabel_, kPad, kH - 46, inner - 110, 20);
  place(close_, kW - kPad - 96, kH - 52, 96, 32);
}

void SettingsWindow::SetOpacityText() {
  const int pos = static_cast<int>(SendMessageW(slider_, TBM_GETPOS, 0, 0));
  SetWindowTextW(opacityValue_, opacityLocked ? L"100%" : (std::to_wstring(pos) + L"%").c_str());
  SetWindowTextW(opacityNote_, opacityLocked
                                   ? L"Windows has transparency effects off, so Pebble stays fully opaque."
                                   : L"Pebble is fully visible whenever you point at it or use it.");
}

void SettingsWindow::ToggleStartup() {
  const bool want = !startup;
  startup = onStartup ? onStartup(want) : want;
  InvalidateRect(switch_, nullptr, TRUE);
  if (startup != want) SetResult(L"Windows didn\u2019t accept the startup change.", Rgb(theme::Overdue));
}

ID2D1DCRenderTarget* SettingsWindow::BeginD2D(HDC dc, const RECT& rc) {
  if (!d2d_ && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf()))) return nullptr;
  if (!d2dRt_) {
    const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
                                                    96.f, 96.f);
    if (FAILED(d2d_->CreateDCRenderTarget(&props, &d2dRt_))) return nullptr;
  }
  if (FAILED(d2dRt_->BindDC(dc, &rc))) return nullptr;
  d2dRt_->BeginDraw();
  return d2dRt_.Get();
}

namespace {
D2D1_COLOR_F Col(uint32_t c, float a = 1.f) {
  return D2D1::ColorF(((c >> 16) & 0xFF) / 255.f, ((c >> 8) & 0xFF) / 255.f, (c & 0xFF) / 255.f, a);
}
}  // namespace

// The opacity slider in Pebble's colours: a thin track filled in cyan up to a round thumb.
LRESULT SettingsWindow::DrawSlider(NMCUSTOMDRAW* cd) {
  if (cd->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
  RECT rc;
  GetClientRect(slider_, &rc);
  RECT ch{}, th{};
  SendMessageW(slider_, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&ch));
  SendMessageW(slider_, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&th));
  ID2D1DCRenderTarget* rt = BeginD2D(cd->hdc, rc);
  if (!rt) return CDRF_DODEFAULT;
  const bool enabled = IsWindowEnabled(slider_);
  const bool focus = GetFocus() == slider_;
  ComPtr<ID2D1SolidColorBrush> b;
  rt->CreateSolidColorBrush(Col(theme::base::Surface), &b);
  rt->Clear(Col(theme::base::Surface));
  const float cy = (rc.top + rc.bottom) / 2.f, left = static_cast<float>(ch.left + 2), right = static_cast<float>(ch.right - 2);
  const float tx = enabled ? (th.left + th.right) / 2.f : right;
  const float h = static_cast<float>(Px(4)), r = static_cast<float>(Px(9));
  b->SetColor(Col(theme::base::CardEdge));
  rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, cy - h / 2, right, cy + h / 2), h / 2, h / 2), b.Get());
  b->SetColor(Col(enabled ? theme::base::Cyan : theme::TextTertiary));
  rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, cy - h / 2, tx, cy + h / 2), h / 2, h / 2), b.Get());
  if (focus) {
    b->SetColor(Col(theme::Accent, 0.9f));
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(tx, cy), r + Px(3), r + Px(3)), b.Get(), static_cast<float>(Px(1.5f)));
  }
  b->SetColor(Col(enabled ? theme::TextPrimary : theme::TextSecondary));
  rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(tx, cy), r, r), b.Get());
  b->SetColor(Col(enabled ? theme::CyanDeep : theme::base::CardEdge));
  rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(tx, cy), r * 0.38f, r * 0.38f), b.Get());
  rt->EndDraw();
  return CDRF_SKIPDEFAULT;
}

// The startup switch: a pill that fills cyan with the knob on the right when on.
void SettingsWindow::DrawSwitch(const DRAWITEMSTRUCT* d, bool on) {
  ID2D1DCRenderTarget* rt = BeginD2D(d->hDC, d->rcItem);
  if (!rt) return;
  ComPtr<ID2D1SolidColorBrush> b;
  rt->CreateSolidColorBrush(Col(theme::base::Surface), &b);
  rt->Clear(Col(theme::base::Surface));
  const float w = static_cast<float>(d->rcItem.right - d->rcItem.left), hh = static_cast<float>(d->rcItem.bottom - d->rcItem.top);
  const float m = static_cast<float>(Px(2)), rad = (hh - 2 * m) / 2;
  const D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(D2D1::RectF(m, m, w - m, hh - m), rad, rad);
  if (on) {
    b->SetColor(Col(theme::base::Cyan));
    rt->FillRoundedRectangle(pill, b.Get());
  } else {
    b->SetColor(Col(theme::base::Field));
    rt->FillRoundedRectangle(pill, b.Get());
    b->SetColor(Col(theme::TextTertiary));
    rt->DrawRoundedRectangle(pill, b.Get(), 1.f);
  }
  if (d->itemState & ODS_FOCUS) {
    b->SetColor(Col(theme::Accent, 0.9f));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.75f, 0.75f, w - 0.75f, hh - 0.75f), rad + m, rad + m), b.Get(), 1.5f);
  }
  const float kr = rad - Px(3), kx = on ? w - m - rad : m + rad;
  b->SetColor(Col(on ? theme::OnAccent : theme::TextSecondary));
  rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(kx, hh / 2), kr, kr), b.Get());
  rt->EndDraw();
}

void SettingsWindow::Refresh() {
  SendMessageW(slider_, TBM_SETPOS, TRUE, opacityLocked ? 100 : opacity);
  EnableWindow(slider_, !opacityLocked);
  SetOpacityText();
  InvalidateRect(slider_, nullptr, TRUE);
  InvalidateRect(switch_, nullptr, TRUE);
  InvalidateRect(ambSwitch_, nullptr, TRUE);
  InvalidateRect(updSwitch_, nullptr, TRUE);
  const bool has = HasDeepgramKey();
  status_ = has ? L"\u25CF  Key saved" : L"No key saved yet";
  statusColor_ = Rgb(has ? theme::Success : theme::TextTertiary);
  SetWindowTextW(statusLabel_, status_.c_str());
  EnableWindow(remove_, has);
  SetWindowTextW(save_, has ? L"Replace" : L"Save");
}

void SettingsWindow::SetResult(const std::wstring& text, COLORREF color) {
  result_ = text;
  resultColor_ = color;
  SetWindowTextW(resultLabel_, text.c_str());
}

void SettingsWindow::Save() {
  if (checking_) return;
  const int len = GetWindowTextLengthW(edit_);
  std::wstring raw(static_cast<size_t>(len) + 1, L'\0');
  GetWindowTextW(edit_, raw.data(), len + 1);
  raw.resize(len);
  std::wstring key = CleanKey(raw);
  Wipe(raw);
  if (key.empty()) {
    SetResult(L"Paste your key first.", Rgb(theme::Overdue));
    SetFocus(edit_);
    return;
  }
  if (key.size() < 16 || key.find_first_of(L" \t\r\n") != std::wstring::npos) {
    Wipe(key);
    SetResult(L"That doesn\u2019t look like a Deepgram API key.", Rgb(theme::Overdue));
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    SetFocus(edit_);
    return;
  }
  pendingKey_ = std::move(key);
  const int gen = ++generation_;
  if (skipCheck) return OnChecked(kNotChecked, gen);
  checking_ = true;
  EnableWindow(save_, FALSE);
  SetResult(L"Checking the key with Deepgram\u2026", Rgb(theme::TextSecondary));
  HWND h = hwnd_;
  std::thread([h, gen, copy = pendingKey_]() mutable {
    int status = 0;
    const int r = static_cast<int>(CheckDeepgramKey(std::move(copy), &status));
    PostMessageW(h, WM_APP_CHECKED, static_cast<WPARAM>(r | (status << 8)), gen);
  }).detach();
}

void SettingsWindow::OnChecked(int check, int generation, int status) {
  if (generation != generation_) return;
  checking_ = false;
  EnableWindow(save_, TRUE);
  if (check == static_cast<int>(KeyCheck::Rejected)) {
    Wipe(pendingKey_);
    SetResult(L"Deepgram rejected this key (HTTP " + std::to_wstring(status) + L"), so it wasn\u2019t saved.",
              Rgb(theme::Overdue));
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    SetFocus(edit_);
    return;
  }
  const bool stored = WriteDeepgramKey(pendingKey_);
  Wipe(pendingKey_);
  if (!stored) {
    SetResult(L"Windows couldn\u2019t store the key.", Rgb(theme::Overdue));
    return;
  }
  SetWindowTextW(edit_, L"");
  if (check == static_cast<int>(KeyCheck::Works))
    SetResult(L"Saved. Deepgram accepted the key.", Rgb(theme::Success));
  else if (check == static_cast<int>(KeyCheck::Unreachable))
    SetResult(status ? L"Saved, but Deepgram couldn\u2019t confirm it (HTTP " + std::to_wstring(status) + L")."
                     : L"Saved, but Deepgram couldn\u2019t be reached to check it.",
              Rgb(theme::TextSecondary));
  else
    SetResult(L"Saved.", Rgb(theme::Success));
  Refresh();
}

void SettingsWindow::Remove() {
  DeleteDeepgramKey();
  Refresh();
  SetResult(HasDeepgramKey() ? L"Windows couldn\u2019t remove the key." : L"Key removed from this PC.",
            Rgb(theme::TextSecondary));
}

LRESULT CALLBACK SettingsWindow::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* self = static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->hwnd_ = h;
  }
  auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (msg == WM_NCDESTROY) {
    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    if (self) self->hwnd_ = nullptr;
    return DefWindowProcW(h, msg, wp, lp);
  }
  return self && self->hwnd_ == h ? self->Handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

LRESULT SettingsWindow::Handle(UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ERASEBKGND: {
      RECT rc;
      GetClientRect(hwnd_, &rc);
      HDC dc = reinterpret_cast<HDC>(wp);
      FillRect(dc, &rc, bg_);
      HBRUSH line = CreateSolidBrush(Rgb(theme::base::CardEdge));
      std::vector<float> lines = {kTop - 8};
      if (page_ == kGeneral) lines.push_back(kTop + 190);
      if (page_ == kAi) lines.push_back(kTop + 208);
      lines.push_back(kH - 64);
      for (float y : lines) {
        RECT l{Px(kPad), Px(y), rc.right - Px(kPad), Px(y) + 1};
        FillRect(dc, &l, line);
      }
      DeleteObject(line);
      if (page_ == kAi) {  // status dot: green ready, warm when something needs doing, grey while checking
        const uint32_t c = !aiChecked_ ? theme::TextTertiary : aiReady() ? theme::Success : theme::Overdue;
        HBRUSH b = CreateSolidBrush(Rgb(c));
        HPEN pen = CreatePen(PS_SOLID, 1, Rgb(c));
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pen);
        const int cx = Px(kPad + 6), cy = Px(kTop + 106), r = Px(4.5f);
        Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        DeleteObject(pen);
      }
      return 1;
    }
    case WM_CTLCOLORSTATIC: {
      HDC dc = reinterpret_cast<HDC>(wp);
      const HWND c = reinterpret_cast<HWND>(lp);
      COLORREF text = Rgb(theme::TextSecondary);
      if (c == title_ || c == appearance_ || c == startupTitle_ || c == opacityValue_ || c == opacityLabel_ ||
          c == startupLabel_ || c == ambLabel_ || c == updLabel_ || c == aiTitle_ || c == aiStatus_ || c == codexTitle_)
        text = Rgb(theme::TextPrimary);
      else if (c == statusLabel_) text = statusColor_;
      else if (c == link_ || c == aiLink_) text = Rgb(theme::Accent);
      else if (c == resultLabel_) text = resultColor_;
      SetTextColor(dc, text);
      SetBkColor(dc, Rgb(theme::base::Surface));
      return reinterpret_cast<LRESULT>(bg_);
    }
    case WM_CTLCOLOREDIT: {
      HDC dc = reinterpret_cast<HDC>(wp);
      SetTextColor(dc, Rgb(theme::TextPrimary));
      SetBkColor(dc, Rgb(theme::base::Field));
      return reinterpret_cast<LRESULT>(field_);
    }
    case WM_DRAWITEM: {
      const auto* d = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
      for (int i = 0; i < 3; ++i)
        if (d->hwndItem == tabs_[i]) {
          DrawTab(d, i);
          return TRUE;
        }
      if (d->hwndItem == updSwitch_) {
        DrawSwitch(d, autoUpdate);
        return TRUE;
      }
      if (d->hwndItem == ambSwitch_) {
        DrawSwitch(d, ambient);
        return TRUE;
      }
      if (d->hwndItem == switch_) {
        DrawSwitch(d, startup);
        return TRUE;
      }
      if (d->hwndItem != save_) break;
      const bool disabled = d->itemState & ODS_DISABLED, pressed = d->itemState & ODS_SELECTED;
      FillRect(d->hDC, &d->rcItem, bg_);
      const uint32_t fill = disabled ? theme::base::CardEdge : pressed ? theme::AccentDeep : theme::AccentFill;
      HBRUSH b = CreateSolidBrush(Rgb(fill));
      HPEN pen = CreatePen(PS_SOLID, 1, Rgb((d->itemState & ODS_FOCUS) ? theme::White : fill));
      HGDIOBJ ob = SelectObject(d->hDC, b), op = SelectObject(d->hDC, pen);
      const int rad = Px(8);
      RoundRect(d->hDC, d->rcItem.left, d->rcItem.top, d->rcItem.right, d->rcItem.bottom, rad, rad);
      SelectObject(d->hDC, ob);
      SelectObject(d->hDC, op);
      DeleteObject(b);
      DeleteObject(pen);
      wchar_t text[32];
      GetWindowTextW(save_, text, 32);
      SetBkMode(d->hDC, TRANSPARENT);
      SetTextColor(d->hDC, Rgb(disabled ? theme::TextSecondary : theme::OnAccent));
      HGDIOBJ of = SelectObject(d->hDC, strong_);
      RECT tr = d->rcItem;
      DrawTextW(d->hDC, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      SelectObject(d->hDC, of);
      return TRUE;
    }
    case WM_NOTIFY: {
      auto* nm = reinterpret_cast<NMHDR*>(lp);
      if (nm->hwndFrom == slider_ && nm->code == NM_CUSTOMDRAW) return DrawSlider(reinterpret_cast<NMCUSTOMDRAW*>(lp));
      break;
    }
    case WM_HSCROLL:
      if (reinterpret_cast<HWND>(lp) == slider_) {
        const int code = LOWORD(wp);
        opacity = static_cast<int>(SendMessageW(slider_, TBM_GETPOS, 0, 0));
        SetOpacityText();
        InvalidateRect(slider_, nullptr, FALSE);
        if (code != TB_ENDTRACK && onOpacity) onOpacity(opacity, code != TB_THUMBTRACK);
        if (code == TB_ENDTRACK && onOpacity) onOpacity(opacity, true);
        return 0;
      }
      break;
    case WM_SETCURSOR:
      if (reinterpret_cast<HWND>(wp) == switch_ || reinterpret_cast<HWND>(wp) == startupLabel_ ||
          reinterpret_cast<HWND>(wp) == ambSwitch_ || reinterpret_cast<HWND>(wp) == ambLabel_ ||
          reinterpret_cast<HWND>(wp) == updSwitch_ || reinterpret_cast<HWND>(wp) == updLabel_) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
      }
      if (reinterpret_cast<HWND>(wp) == link_ || reinterpret_cast<HWND>(wp) == aiLink_) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
      }
      break;
    case WM_COMMAND:
      switch (LOWORD(wp)) {
        case IDOK: Save(); return 0;
        case IDCANCEL: Close(); return 0;
        case kIdRemove: Remove(); return 0;
        case kIdSwitch: ToggleStartup(); return 0;
        case kIdTab:
        case kIdTab + 1:
        case kIdTab + 2:
          ShowPage(LOWORD(wp) - kIdTab);
          return 0;
        case kIdAiCheck: CheckAi(); return 0;
        case kIdAiSignIn: SignIn(); return 0;
        case kIdAiLink:
          if (HIWORD(wp) == STN_CLICKED) ShellExecuteW(hwnd_, L"open", kClaudeSetupUrl, nullptr, nullptr, SW_SHOWNORMAL);
          return 0;
        case kIdUpdSwitch:
        case kIdUpdLabel:
          if (LOWORD(wp) == kIdUpdLabel && HIWORD(wp) != STN_CLICKED) return 0;
          autoUpdate = !autoUpdate;
          InvalidateRect(updSwitch_, nullptr, TRUE);
          if (onAutoUpdate) onAutoUpdate(autoUpdate);
          return 0;
        case kIdAmbSwitch:
        case kIdAmbLabel:
          if (LOWORD(wp) == kIdAmbLabel && HIWORD(wp) != STN_CLICKED) return 0;
          ambient = !ambient;
          InvalidateRect(ambSwitch_, nullptr, TRUE);
          if (onAmbient) onAmbient(ambient);
          return 0;
        case kIdStartupLabel:
          if (HIWORD(wp) == STN_CLICKED) ToggleStartup();
          return 0;
        case kIdLink:
          if (HIWORD(wp) == STN_CLICKED) ShellExecuteW(hwnd_, L"open", kConsoleUrl, nullptr, nullptr, SW_SHOWNORMAL);
          return 0;
      }
      break;
    case WM_APP_AI: {
      auto* r = reinterpret_cast<EngineStatus*>(lp);
      if (static_cast<int>(wp) == aiGen_) {
        claude_ = r[0];
        codex_ = r[1];
        aiChecked_ = true;
        aiChecking_ = false;
        ShowAi();
        if (onAiStatus) onAiStatus(claude_);
        InvalidateRect(hwnd_, nullptr, TRUE);
      }
      delete[] r;
      return 0;
    }
    case WM_APP_SIGNED_IN:
      signingIn_ = false;
      CheckAi();
      return 0;
    case WM_APP_CHECKED:
      OnChecked(static_cast<int>(wp & 0xFF), static_cast<int>(lp), static_cast<int>(wp >> 8));
      return 0;
    case WM_DPICHANGED: {
      dpi_ = HIWORD(wp);
      const RECT* s = reinterpret_cast<const RECT*>(lp);
      SetWindowPos(hwnd_, nullptr, s->left, s->top, s->right - s->left, s->bottom - s->top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      MakeFonts();
      Layout();
      return 0;
    }
    case WM_CLOSE:
      Close();
      return 0;
    case WM_DESTROY:
      Wipe(pendingKey_);
      return 0;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace pebble
