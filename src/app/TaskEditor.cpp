#include "TaskEditor.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>

#include "../model/Format.h"
#include "../ui/Theme.h"

namespace pebble {

namespace {

constexpr wchar_t kClass[] = L"PebbleTaskDetails";
constexpr float kW = 384, kH = 566, kPad = 22;
constexpr int kIdTitle = 201, kIdSeg = 210 /*210..215*/, kIdDue = 220, kIdStart = 221, kIdPlan = 222,
              kIdChip = 230 /*230..234*/, kIdList = 240, kIdDelete = 241;
constexpr const wchar_t* kSegNames[2][3] = {{L"High", L"Medium", L"Low"}, {L"Automatic", L"Urgent", L"Not urgent"}};
constexpr const wchar_t* kChipNames[] = {L"Today", L"Tomorrow", L"This week", L"Next week", L"Clear"};
constexpr const wchar_t* kChipWords[] = {L"today", L"tomorrow", L"this week", L"next week", L""};
constexpr const wchar_t* kLabels[] = {L"Priority", L"Urgency", L"Deadline", L"Starts", L"Plan to do it", L"List"};
constexpr const wchar_t* kCue[] = {L"fri 5pm, 12/31 or next week", L"mon or 1/4", L"today 3pm or sat"};

COLORREF Rgb(uint32_t c) { return RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

std::wstring Text(HWND h) {
  const int n = GetWindowTextLengthW(h);
  std::wstring s(n, L'\0');
  if (n) GetWindowTextW(h, s.data(), n + 1);
  return Trim(s);
}

void RoundFill(HDC dc, const RECT& r, int radius, uint32_t fill, uint32_t edge) {
  HBRUSH b = CreateSolidBrush(Rgb(fill));
  HPEN pen = CreatePen(PS_SOLID, 1, Rgb(edge));
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pen);
  RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
  SelectObject(dc, ob);
  SelectObject(dc, op);
  DeleteObject(b);
  DeleteObject(pen);
}

}  // namespace

TaskEditor::~TaskEditor() {
  Close();
  for (HFONT f : {body_, strong_, small_, titleFont_, tiny_})
    if (f) DeleteObject(f);
  if (bg_) DeleteObject(bg_);
  if (field_) DeleteObject(field_);
}

int TaskEditor::Px(float dip) const { return static_cast<int>(std::lround(dip * dpi_ / 96.f)); }

void TaskEditor::Show(HWND owner, HICON icon, int taskId, RECT beside, bool dockedRight) {
  icon_ = icon;
  if (hwnd_ && id_ != taskId) {  // switching tasks: whatever was typed for the last one is kept first
    CommitTitle();
    for (int i = 0; i < 3; ++i) CommitWhen(i);
  }
  id_ = taskId;
  if (!hwnd_) Create(owner);
  if (!hwnd_) return;
  RECT wr;
  GetWindowRect(hwnd_, &wr);
  const int w = wr.right - wr.left, h = wr.bottom - wr.top, gap = Px(12);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(MonitorFromRect(&beside, MONITOR_DEFAULTTONEAREST), &mi);
  const RECT& wa = mi.rcWork;
  int x = dockedRight ? beside.left - w - gap : beside.right + gap;
  x = std::clamp(x, static_cast<int>(wa.left), static_cast<int>(wa.right) - w);
  const int y = std::clamp(static_cast<int>(beside.top), static_cast<int>(wa.top), static_cast<int>(wa.bottom) - h);
  SetWindowPos(hwnd_, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  Refresh();
  ShowWindow(hwnd_, SW_SHOW);
  SetForegroundWindow(hwnd_);
  SetFocus(title_);
  SendMessageW(title_, EM_SETSEL, static_cast<WPARAM>(-1), 0);  // caret at the end, nothing selected
}

void TaskEditor::Close() {
  if (!hwnd_) return;
  CommitTitle();
  for (int i = 0; i < 3; ++i) CommitWhen(i);
  DestroyWindow(hwnd_);
}

void TaskEditor::Create(HWND owner) {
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
  if (!bg_) bg_ = CreateSolidBrush(Rgb(theme::base::Surface));
  if (!field_) field_ = CreateSolidBrush(Rgb(theme::base::Field));
  dpi_ = owner ? GetDpiForWindow(owner) : 96;
  const DWORD style = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
  const DWORD ex = WS_EX_CONTROLPARENT | WS_EX_TOOLWINDOW;
  RECT r{0, 0, Px(kW), Px(kH)};
  AdjustWindowRectExForDpi(&r, style, FALSE, ex, dpi_);
  hwnd_ = CreateWindowExW(ex, kClass, L"Task details", style, 0, 0, r.right - r.left, r.bottom - r.top, owner,
                          nullptr, inst, this);
  if (!hwnd_) return;
  BOOL dark = TRUE;
  DwmSetWindowAttribute(hwnd_, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
  COLORREF caption = Rgb(theme::base::Surface);
  DwmSetWindowAttribute(hwnd_, 35 /*DWMWA_CAPTION_COLOR*/, &caption, sizeof(caption));
  if (icon_) SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon_));

  auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD st, int id, DWORD exStyle = 0) {
    return CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | st, 0, 0, 10, 10, hwnd_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
  };
  title_ = make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kIdTitle);
  SendMessageW(title_, EM_LIMITTEXT, 500, 0);
  SendMessageW(title_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Task name"));
  for (int i = 0; i < 6; ++i) label_[i] = make(L"STATIC", kLabels[i], SS_LEFT, 0);
  for (int i = 0; i < 3; ++i) {
    aiTag_[i] = make(L"STATIC", L"AI", SS_CENTER, 0);
    ShowWindow(aiTag_[i], SW_HIDE);
  }
  for (int g = 0; g < 2; ++g)
    for (int i = 0; i < 3; ++i)
      seg_[g][i] = make(L"BUTTON", kSegNames[g][i], WS_TABSTOP | BS_OWNERDRAW | (i == 0 ? WS_GROUP : 0),
                        kIdSeg + g * 3 + i);
  reason_ = make(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 0);
  dueEdit_ = make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | WS_GROUP, kIdDue, WS_EX_CLIENTEDGE);
  startEdit_ = make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kIdStart, WS_EX_CLIENTEDGE);
  planEdit_ = make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kIdPlan, WS_EX_CLIENTEDGE);
  HWND edits[3] = {dueEdit_, startEdit_, planEdit_};
  for (int i = 0; i < 3; ++i) {
    SendMessageW(edits[i], EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(kCue[i]));
    SendMessageW(edits[i], EM_LIMITTEXT, 60, 0);
    hint_[i] = make(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 0);
  }
  for (int i = 0; i < 5; ++i) chip_[i] = make(L"BUTTON", kChipNames[i], WS_TABSTOP | BS_OWNERDRAW, kIdChip + i);
  list_ = make(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST | WS_GROUP, kIdList);
  footer_ = make(L"STATIC", L"Saves as you go", SS_LEFT, 0);
  delete_ = make(L"BUTTON", L"Delete task", WS_TABSTOP | BS_PUSHBUTTON, kIdDelete);
  done_ = make(L"BUTTON", L"Done", WS_TABSTOP | BS_OWNERDRAW, IDOK);
  for (HWND e : {title_, dueEdit_, startEdit_, planEdit_}) SetWindowTheme(e, L"DarkMode_CFD", nullptr);
  SetWindowTheme(list_, L"DarkMode_CFD", nullptr);
  SetWindowTheme(delete_, L"DarkMode_Explorer", nullptr);
  MakeFonts();
  Layout();
}

void TaskEditor::MakeFonts() {
  for (HFONT* f : {&body_, &strong_, &small_, &titleFont_, &tiny_})
    if (*f) DeleteObject(*f), *f = nullptr;
  auto font = [&](float px, int weight, const wchar_t* face) {
    return CreateFontW(-Px(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
  };
  body_ = font(14.5f, FW_NORMAL, L"Segoe UI Variable Text");
  strong_ = font(14.5f, FW_SEMIBOLD, L"Segoe UI Variable Text");
  small_ = font(13.f, FW_NORMAL, L"Segoe UI Variable Text");
  tiny_ = font(11.5f, FW_SEMIBOLD, L"Segoe UI Variable Text");
  titleFont_ = font(17.f, FW_SEMIBOLD, L"Segoe UI Variable Display");
  auto set = [](HWND h, HFONT f) { SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE); };
  set(title_, titleFont_);
  for (HWND l : label_) set(l, strong_);
  for (HWND t : aiTag_) set(t, tiny_);
  set(reason_, small_);
  for (HWND e : {dueEdit_, startEdit_, planEdit_, list_, delete_}) set(e, body_);
  for (HWND hnt : hint_) set(hnt, small_);
  set(footer_, small_);
  for (HWND e : {title_, dueEdit_, startEdit_, planEdit_})
    SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(Px(6), Px(6)));
}

void TaskEditor::Layout() {
  const int W = Px(kW), pad = Px(kPad), inner = W - 2 * pad;
  auto place = [&](HWND h, float x, float y, float w, float hgt) {
    SetWindowPos(h, nullptr, Px(x), Px(y), Px(w), Px(hgt), SWP_NOZORDER | SWP_NOACTIVATE);
  };
  const float iw = kW - 2 * kPad;
  place(title_, kPad, 18, iw, 36);
  // Priority and urgency: two rows of three segments.
  const float segW = (iw - 8) / 3;
  const float rows[2] = {88, 152};
  for (int g = 0; g < 2; ++g) {
    place(label_[g], kPad, rows[g] - 22, 120, 20);
    for (int i = 0; i < 3; ++i) place(seg_[g][i], kPad + i * (segW + 4), rows[g], segW, 32);
  }
  place(aiTag_[0], kPad + 64, 68, 24, 16);
  place(reason_, kPad + 2, 188, iw - 2, 18);
  place(label_[2], kPad, 218, 120, 20);
  place(aiTag_[1], kPad + 70, 220, 24, 16);
  place(dueEdit_, kPad, 240, iw, 32);
  place(hint_[0], kPad + 2, 276, iw - 2, 18);
  // Deadline shortcuts, as wide as their words.
  HDC dc = GetDC(hwnd_);
  HGDIOBJ of = SelectObject(dc, small_);
  int x = pad;
  for (int i = 0; i < 5; ++i) {
    SIZE sz{};
    GetTextExtentPoint32W(dc, kChipNames[i], static_cast<int>(wcslen(kChipNames[i])), &sz);
    const int cw = sz.cx + Px(i == 4 ? 14.f : 16.f);
    SetWindowPos(chip_[i], nullptr, x, Px(298), cw, Px(28), SWP_NOZORDER | SWP_NOACTIVATE);
    x += cw + Px(5);
  }
  SelectObject(dc, of);
  ReleaseDC(hwnd_, dc);
  (void)inner;
  const float colW = (iw - 12) / 2;
  place(label_[3], kPad, 340, colW, 20);
  place(label_[4], kPad + colW + 12, 340, colW, 20);
  place(startEdit_, kPad, 362, colW, 32);
  place(planEdit_, kPad + colW + 12, 362, colW, 32);
  place(hint_[1], kPad + 2, 398, colW - 2, 18);
  place(hint_[2], kPad + colW + 14, 398, colW - 2, 18);
  place(label_[5], kPad, 428, 120, 20);
  place(aiTag_[2], kPad + 36, 430, 24, 16);
  place(list_, kPad, 450, iw, 240);
  place(footer_, kPad, 522, iw - 210, 20);
  place(delete_, kW - kPad - 96 - 8 - 104, 514, 104, 34);
  place(done_, kW - kPad - 96, 514, 96, 34);
}

void TaskEditor::Refresh() {
  if (!hwnd_ || !get) return;
  const Task* t = get(id_);
  if (!t) {  // deleted (or undone away): nothing left to edit
    DestroyWindow(hwnd_);
    return;
  }
  loading_ = true;
  const HWND focus = GetFocus();
  if (focus != title_ && Text(title_) != t->title) SetWindowTextW(title_, t->title.c_str());
  for (int i = 0; i < 3; ++i) {
    const HWND e = i == 0 ? dueEdit_ : i == 1 ? startEdit_ : planEdit_;
    if (focus != e) SetWhenText(i);
  }
  const LocalTime n = now ? now() : LocalTime{};
  SetWindowTextW(reason_, UrgencyReason(*t, n).c_str());
  ShowWindow(aiTag_[0], (t->aiSet & kSetPriority) ? SW_SHOWNA : SW_HIDE);
  ShowWindow(aiTag_[1], (t->aiSet & kSetDue) ? SW_SHOWNA : SW_HIDE);
  ShowWindow(aiTag_[2], (t->aiSet & kSetCategory) ? SW_SHOWNA : SW_HIDE);
  EnableWindow(startEdit_, t->hasDue);  // a period needs a deadline to end at
  SendMessageW(list_, CB_RESETCONTENT, 0, 0);
  int sel = 0;
  for (size_t i = 0; i < lists.size(); ++i) {
    SendMessageW(list_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lists[i].second.c_str()));
    if (lists[i].first == t->category) sel = static_cast<int>(i);
  }
  SendMessageW(list_, CB_SETCURSEL, sel, 0);
  for (auto& g : seg_)
    for (HWND b : g) InvalidateRect(b, nullptr, FALSE);
  for (HWND c : chip_) InvalidateRect(c, nullptr, FALSE);
  loading_ = false;
}

void TaskEditor::SetWhenText(int which) {
  const Task* t = get ? get(id_) : nullptr;
  if (!t) return;
  std::wstring s;
  if (which == 0 && t->hasDue) s = WhenText(t->dueDay, t->hasDueTime, t->dueMinute);
  if (which == 1 && t->hasStart) s = WhenText(t->startDay, false, 0);
  if (which == 2 && t->hasDay) s = WhenText(t->day, t->hasTime, t->minute);
  const HWND e = which == 0 ? dueEdit_ : which == 1 ? startEdit_ : planEdit_;
  const bool was = loading_;
  loading_ = true;
  SetWindowTextW(e, s.c_str());
  loading_ = was;
  shown_[which] = s;
  hintBad_[which] = false;
  const LocalTime n = now ? now() : LocalTime{};
  // The hints add what the field doesn't say: time left, how far into the period, when.
  std::wstring hint;
  if (which == 0) {
    const int64_t left = t->dueDay - n.day;
    hint = !t->hasDue ? L"No deadline"
           : IsPastDue(*t, n) || left <= 1 ? DeadlineLabel(*t, n)
           : std::to_wstring(left) + L" days left";
  }
  if (which == 1) {
    if (!t->hasDue) {
      hint = L"Set a deadline first";
    } else {
      const int64_t from = PeriodStartDay(*t), span = t->dueDay - from + 1, at = n.day - from + 1;
      hint = at < 1 ? L"Starts in " + std::to_wstring(1 - at) + (1 - at == 1 ? L" day" : L" days")
           : at > span ? L"Period over"
                       : L"Day " + std::to_wstring(at) + L" of " + std::to_wstring(span);
      if (!t->hasStart) hint += L", from when added";
    }
  }
  if (which == 2) {
    const int64_t d = t->day - n.day;
    hint = !t->hasDay ? L"Not planned" : d == 0 ? L"Today" : d == 1 ? L"Tomorrow" : d < 0 ? L"Was planned earlier"
         : L"In " + std::to_wstring(d) + L" days";
  }
  SetWindowTextW(hint_[which], hint.c_str());
  InvalidateRect(hint_[which], nullptr, TRUE);
}

void TaskEditor::UpdateHint(int which) {
  const HWND e = which == 0 ? dueEdit_ : which == 1 ? startEdit_ : planEdit_;
  const std::wstring s = Text(e);
  const LocalTime n = now ? now() : LocalTime{};
  std::wstring hint;
  bool bad = false;
  if (s.empty()) {
    hint = which == 0 ? L"No deadline" : which == 1 ? L"From when it was added" : L"Not planned";
  } else {
    int64_t day = 0;
    bool hasTime = false;
    int minute = 0;
    if (ReadWhen(s, n.day, day, hasTime, minute)) {
      hint = FormatDate(day, L"dddd, MMM d");
      if (hasTime && which != 1) hint += L", " + FormatClock(minute);
    } else {
      hint = L"Try fri, 12/31, next week or tomorrow 5pm";
      bad = true;
    }
  }
  hintBad_[which] = bad;
  SetWindowTextW(hint_[which], hint.c_str());
  InvalidateRect(hint_[which], nullptr, TRUE);
}

void TaskEditor::Apply(int fields, const Change& change, const std::wstring& label) {
  if (edit) edit(id_, fields, change, label);
  Refresh();
}

void TaskEditor::CommitTitle() {
  if (!hwnd_ || !get) return;
  const Task* t = get(id_);
  const std::wstring s = Text(title_);
  if (!t || s.empty() || s == t->title) {
    if (t && s.empty()) SetWindowTextW(title_, t->title.c_str());  // a task keeps a name
    return;
  }
  Apply(0, [s](Task& x) { x.title = s; }, L"Renamed");
}

void TaskEditor::CommitWhen(int which) {
  if (!hwnd_ || !get) return;
  const Task* t = get(id_);
  if (!t) return;
  const HWND e = which == 0 ? dueEdit_ : which == 1 ? startEdit_ : planEdit_;
  const std::wstring s = Text(e);
  if (s == shown_[which]) return;
  const LocalTime n = now ? now() : LocalTime{};
  if (s.empty()) {
    if (which == 0)
      Apply(kSetDue | kSetStart, [](Task& x) { x.hasDue = x.hasDueTime = x.hasStart = false; }, L"No deadline");
    else if (which == 1)
      Apply(kSetStart, [](Task& x) { x.hasStart = false; }, L"Period starts when added");
    else
      Apply(kSetWhen, [](Task& x) { x.hasDay = x.hasTime = false; }, L"Not planned");
    return;
  }
  int64_t day = 0;
  bool hasTime = false;
  int minute = 0;
  if (!ReadWhen(s, n.day, day, hasTime, minute)) {
    UpdateHint(which);  // says what it can read; nothing is saved
    return;
  }
  if (which == 0) {
    Apply(kSetDue, [=](Task& x) {
      x.hasDue = true, x.dueDay = day, x.hasDueTime = hasTime, x.dueMinute = hasTime ? minute : 0;
      if (x.hasStart && x.startDay > day) x.hasStart = false;
    }, L"Due " + FormatDayLabel(day, n.day));
  } else if (which == 1) {
    if (!t->hasDue || day > t->dueDay) {
      SetWindowTextW(hint_[1], t->hasDue ? L"Starts after the deadline" : L"Set a deadline first");
      hintBad_[1] = true;
      InvalidateRect(hint_[1], nullptr, TRUE);
      return;
    }
    Apply(kSetStart, [=](Task& x) { x.hasStart = true, x.startDay = day; }, L"Period starts " + FormatDayLabel(day, n.day));
  } else {
    Apply(kSetWhen, [=](Task& x) { x.hasDay = true, x.day = day, x.hasTime = hasTime, x.minute = hasTime ? minute : 0; },
          L"Planned for " + FormatDayLabel(day, n.day));
  }
}

std::wstring TaskEditor::DueHint() const {
  wchar_t b[256] = L"";
  if (hint_[0]) GetWindowTextW(hint_[0], b, 256);
  return b;
}

std::wstring TaskEditor::UrgencyText() const {
  wchar_t b[256] = L"";
  if (reason_) GetWindowTextW(reason_, b, 256);
  return b;
}

void TaskEditor::DrawSegment(const DRAWITEMSTRUCT* d, int group, int i) {
  const Task* t = get ? get(id_) : nullptr;
  bool on = false;
  if (t) on = group == 0 ? (t->priority == 3 - i) : (t->urgency == i);
  HDC dc = d->hDC;
  FillRect(dc, &d->rcItem, bg_);
  const uint32_t accent = group == 0 ? (i == 0 ? theme::HighCol : i == 2 ? theme::TextSecondary : theme::Cyan)
                                     : (i == 1 ? theme::UrgentCol : theme::Cyan);
  const bool focus = d->itemState & ODS_FOCUS;
  RoundFill(dc, d->rcItem, Px(16), on ? theme::base::Card : theme::base::Field,
            focus ? theme::Accent : on ? accent : theme::base::CardEdge);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, Rgb(on ? theme::TextPrimary : theme::TextSecondary));
  HGDIOBJ of = SelectObject(dc, on ? strong_ : body_);
  RECT tr = d->rcItem;
  if (group == 0) {  // the same signal bars as the list, before the word
    SIZE sz{};
    GetTextExtentPoint32W(dc, kSegNames[group][i], static_cast<int>(wcslen(kSegNames[group][i])), &sz);
    const int level = 3 - i, bw = Px(3.f), gap = Px(1.6f), iconW = 3 * bw + 2 * gap;
    const int x0 = (tr.left + tr.right - sz.cx - iconW - Px(7)) / 2, base = (tr.top + tr.bottom) / 2 + Px(5.5f);
    const uint32_t lit = i == 0 ? theme::HighCol : on ? theme::TextPrimary : theme::TextSecondary;
    const uint32_t back = on ? theme::base::Card : theme::base::Field;
    auto mix = [](uint32_t a, uint32_t b, float f) {
      auto ch = [&](int sh) { return static_cast<uint32_t>(((a >> sh) & 255) * f + ((b >> sh) & 255) * (1 - f)) << sh; };
      return ch(16) | ch(8) | ch(0);
    };
    for (int k = 0; k < 3; ++k) {
      const int h = Px(5.f + 3.f * k), x = x0 + k * (bw + gap);
      RECT br{x, base - h, x + bw, base};
      HBRUSH b = CreateSolidBrush(Rgb(k < level ? lit : mix(theme::TextSecondary, back, 0.25f)));
      FillRect(dc, &br, b);
      DeleteObject(b);
    }
    tr.left = x0 + iconW + Px(7);
    tr.right = tr.left + sz.cx + Px(2);
  } else if (on) {  // a small mark in the segment's colour before the word
    SIZE sz{};
    GetTextExtentPoint32W(dc, kSegNames[group][i], static_cast<int>(wcslen(kSegNames[group][i])), &sz);
    const int cx = (tr.left + tr.right - sz.cx) / 2 - Px(9), cy = (tr.top + tr.bottom) / 2, r = Px(3.5f);
    HBRUSH b = CreateSolidBrush(Rgb(accent));
    HPEN pen = CreatePen(PS_SOLID, 1, Rgb(accent));
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pen);
    Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(pen);
    OffsetRect(&tr, Px(5), 0);
  }
  DrawTextW(dc, kSegNames[group][i], -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(dc, of);
}

void TaskEditor::DrawChip(const DRAWITEMSTRUCT* d, int i) {
  const Task* t = get ? get(id_) : nullptr;
  bool on = false;
  if (t && now) {
    const LocalTime n = now();
    int64_t day = 0;
    if (i == 4) on = !t->hasDue;
    else on = t->hasDue && !t->hasDueTime && ReadDayWords(kChipWords[i], n.day, day) && day == t->dueDay;
  }
  HDC dc = d->hDC;
  FillRect(dc, &d->rcItem, bg_);
  const bool focus = d->itemState & ODS_FOCUS;
  RoundFill(dc, d->rcItem, Px(26), on ? theme::base::Card : theme::base::Surface,
            focus ? theme::Accent : on ? theme::Cyan : theme::base::CardEdge);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, Rgb(on ? theme::TextPrimary : theme::TextSecondary));
  HGDIOBJ of = SelectObject(dc, small_);
  RECT tr = d->rcItem;
  DrawTextW(dc, kChipNames[i], -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(dc, of);
}

void TaskEditor::DrawPrimary(const DRAWITEMSTRUCT* d) {
  const bool pressed = d->itemState & ODS_SELECTED;
  FillRect(d->hDC, &d->rcItem, bg_);
  const uint32_t fill = pressed ? theme::AccentDeep : theme::AccentFill;
  RoundFill(d->hDC, d->rcItem, Px(8), fill, (d->itemState & ODS_FOCUS) ? theme::White : fill);
  SetBkMode(d->hDC, TRANSPARENT);
  SetTextColor(d->hDC, Rgb(theme::OnAccent));
  HGDIOBJ of = SelectObject(d->hDC, strong_);
  RECT tr = d->rcItem;
  DrawTextW(d->hDC, L"Done", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(d->hDC, of);
}

LRESULT CALLBACK TaskEditor::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* self = static_cast<TaskEditor*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->hwnd_ = h;
  }
  auto* self = reinterpret_cast<TaskEditor*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (msg == WM_NCDESTROY) {
    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    if (self) self->hwnd_ = nullptr;
    return DefWindowProcW(h, msg, wp, lp);
  }
  return self && self->hwnd_ == h ? self->Handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

LRESULT TaskEditor::Handle(UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ERASEBKGND: {
      RECT rc;
      GetClientRect(hwnd_, &rc);
      HDC dc = reinterpret_cast<HDC>(wp);
      FillRect(dc, &rc, bg_);
      HBRUSH line = CreateSolidBrush(Rgb(theme::base::CardEdge));
      for (float y : {62.f, 330.f, 502.f}) {
        RECT l{Px(kPad), Px(y), rc.right - Px(kPad), Px(y) + 1};
        FillRect(dc, &l, line);
      }
      DeleteObject(line);
      return 1;
    }
    case WM_CTLCOLORSTATIC: {
      HDC dc = reinterpret_cast<HDC>(wp);
      const HWND c = reinterpret_cast<HWND>(lp);
      COLORREF text = Rgb(theme::TextSecondary);
      for (HWND l : label_)
        if (c == l) text = Rgb(theme::TextPrimary);
      for (HWND t : aiTag_)
        if (c == t) text = Rgb(theme::Accent);
      for (int i = 0; i < 3; ++i)
        if (c == hint_[i] && hintBad_[i]) text = Rgb(theme::Overdue);
      if (c == footer_) text = Rgb(theme::TextTertiary);
      if (c == reason_ && get) {
        const Task* t = get(id_);
        if (t && now && IsUrgent(*t, now())) text = Rgb(theme::UrgentCol);
      }
      SetTextColor(dc, text);
      SetBkColor(dc, Rgb(theme::base::Surface));
      return reinterpret_cast<LRESULT>(bg_);
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
      HDC dc = reinterpret_cast<HDC>(wp);
      SetTextColor(dc, Rgb(theme::TextPrimary));
      SetBkColor(dc, Rgb(theme::base::Field));
      return reinterpret_cast<LRESULT>(field_);
    }
    case WM_DRAWITEM: {
      const auto* d = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
      if (d->hwndItem == done_) return DrawPrimary(d), TRUE;
      for (int g = 0; g < 2; ++g)
        for (int i = 0; i < 3; ++i)
          if (d->hwndItem == seg_[g][i]) return DrawSegment(d, g, i), TRUE;
      for (int i = 0; i < 5; ++i)
        if (d->hwndItem == chip_[i]) return DrawChip(d, i), TRUE;
      break;
    }
    case WM_SETCURSOR: {
      const HWND c = reinterpret_cast<HWND>(wp);
      bool hand = c == done_;
      for (auto& g : seg_)
        for (HWND b : g) hand = hand || c == b;
      for (HWND b : chip_) hand = hand || c == b;
      if (hand) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
      }
      break;
    }
    case WM_COMMAND: {
      const int id = LOWORD(wp), code = HIWORD(wp);
      if (id == IDOK) {
        Close();  // keeps what was typed, then closes
        return 0;
      }
      if (id == IDCANCEL) {
        Close();
        return 0;
      }
      if (id == kIdTitle && code == EN_KILLFOCUS) CommitTitle();
      if ((id == kIdDue || id == kIdStart || id == kIdPlan) && !loading_) {
        const int which = id - kIdDue;
        if (code == EN_CHANGE) UpdateHint(which);
        if (code == EN_KILLFOCUS) CommitWhen(which);
      }
      if (id >= kIdSeg && id < kIdSeg + 6 && code == BN_CLICKED) {
        const int g = (id - kIdSeg) / 3, i = (id - kIdSeg) % 3;
        if (g == 0) {
          const int p = 3 - i;
          Apply(kSetPriority, [p](Task& x) { x.priority = p; }, std::wstring(kSegNames[0][i]) + L" priority");
        } else {
          const wchar_t* labels[] = {L"Urgency: automatic", L"Marked urgent", L"Marked not urgent"};
          Apply(kSetUrgency, [i](Task& x) { x.urgency = i; }, labels[i]);
        }
        return 0;
      }
      if (id >= kIdChip && id < kIdChip + 5 && code == BN_CLICKED) {
        const int i = id - kIdChip;
        loading_ = true;
        SetWindowTextW(dueEdit_, i == 4 ? L"" : kChipWords[i]);
        loading_ = false;
        CommitWhen(0);
        SetWhenText(0);
        return 0;
      }
      if (id == kIdList && code == CBN_SELCHANGE && !loading_) {
        const int sel = static_cast<int>(SendMessageW(list_, CB_GETCURSEL, 0, 0));
        if (sel >= 0 && sel < static_cast<int>(lists.size())) {
          const auto l = lists[sel];
          Apply(kSetCategory, [l](Task& x) { x.category = l.first; }, L"Moved to " + l.second);
        }
        return 0;
      }
      if (id == kIdDelete) {
        const int victim = id_;
        DestroyWindow(hwnd_);  // nothing left to save
        if (onDelete) onDelete(victim);
        return 0;
      }
      break;
    }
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
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace pebble
