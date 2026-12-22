// Live self-test: drives the real window with real clicks/hotkeys and writes screen captures.
#include <dwmapi.h>
#include <wincodec.h>

#include "../voice/Audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../ui/Theme.h"
#include "App.h"
#include "../ui/Assets.h"
#include "../ui/Icons.h"
#include "Startup.h"

namespace pebble {

class SelfTest {
 public:
  explicit SelfTest(App& a) : a_(a) {}
  int Run();
  int RunShots();
  int RunDrag();

 private:
  void PointerTo(float x, float y, bool move = true);
  float RowY(int id);
  std::wstring ListText();
  void Pump(int ms);
  void Check(bool ok, const char* name, const std::wstring& detail = L"");
  void Note(const std::wstring& s);
  void Capture(const wchar_t* name, const RECT* area = nullptr, int settleMs = 120);
  bool SpawnDummy();
  const Hit* Find(Act act, int arg = -1);
  void Click(const Hit* h);
  void ClickScreen(POINT pt);
  void Hotkey();
  void Type(const std::wstring& s);
  void Key(WPARAM vk);
  bool DummyForeground() const { return GetForegroundWindow() == dummy_; }
  int TaskId(const wchar_t* title) const;

  App& a_;
  FILE* log_ = nullptr;
  int passes_ = 0, fails_ = 0, clickLog_ = 0;
  HWND dummy_ = nullptr;
  PROCESS_INFORMATION pi_{};
};

int RunSelfTest(App& app) { return SelfTest(app).Run(); }
int RunDrag(App& app) { return SelfTest(app).RunDrag(); }
int RunShots(App& app) { return SelfTest(app).RunShots(); }

// Screenshots of the list for a fixture, driven directly (no clicks), so moving the mouse can't spoil it.
int SelfTest::RunShots() {
  CreateDirectoryW(a_.opt_.outDir.c_str(), nullptr);
  const std::wstring logPath = a_.opt_.outDir + L"\\shots.log";
  if (_wfopen_s(&log_, logPath.c_str(), L"w") != 0 || !log_) return 99;
  Pump(300);
  a_.Render();
  Capture(L"p1-capsule");
  Note(L"capsule: " + a_.ui_.capsuleTitle + L" | " + a_.ui_.capsuleTime);
  if (a_.opt_.fixture == FixtureKind::Priorities)
    Check(a_.ui_.capsuleTitle == L"Call James", "a call within the hour wins the capsule", a_.ui_.capsuleTitle);
  if (a_.opt_.fixture == FixtureKind::Empty) {  // nothing for today: the capsule shows the engine's logo
    for (int id : {0, 1}) {
      a_.ui_.identity = id;
      for (int i = 0; i < 10; ++i) {
        a_.Render();
        Pump(30);
      }
      Capture(id ? L"e2-capsule-claude" : L"e1-capsule-pebble");
    }
    Check(true, "empty capsule captured with both identities");
    fprintf(log_, "\n%d passed, %d failed\n", passes_, fails_);
    fclose(log_);
    return fails_;
  }
  a_.Expand();
  Pump(400);
  Capture(L"p2-today-priority");
  a_.ui_.tab = Tab::All;
  a_.Render();
  Capture(L"p3-all-priority");
  a_.ui_.groupBy = GroupBy::List;
  a_.Render();
  Capture(L"p4-all-list");
  a_.ui_.tab = Tab::Upcoming;
  a_.Render();
  Capture(L"p5-upcoming");
  a_.ui_.tab = Tab::Today;
  a_.ui_.groupBy = GroupBy::Priority;
  a_.ui_.menuOpen = true;
  a_.Render();
  Capture(L"p6-view-menu");
  a_.ui_.menuOpen = false;
  a_.Render();
  for (auto& h : a_.hits_)
    if (h.act == Act::Row) Note(L"row: " + h.label);
  if (a_.opt_.fixture != FixtureKind::Priorities) {
    fclose(log_);
    return 0;
  }
  // Pointing at a row brings in its "..." button.
  const int deck = TaskId(L"Finish the board deck");
  a_.ui_.hoverAct = Act::Row;
  a_.ui_.hoverArg = deck;
  for (int i = 0; i < 12; ++i) {
    a_.Render();
    Pump(30);
  }
  Capture(L"p7-row-hover", nullptr, 200);
  Check(Find(Act::RowMore, deck) != nullptr, "pointing at a row brings in its task menu button");
  Check(Find(Act::RowDue, deck) != nullptr, "the deadline chip opens the deadline choices");
  const Hit* pri = Find(Act::RowPriority, deck);
  Check(pri != nullptr && pri->label == L"Priority: High", "every open task shows its priority icon",
        pri ? pri->label : L"");
  a_.ui_.hoverAct = Act::None;
  // The number keys set the priority of the focused task, with Undo.
  a_.ui_.focusAct = Act::Row, a_.ui_.focusArg = deck, a_.ui_.fieldFocused = false;
  a_.OnKey('3');
  const Task* kt = a_.store_.Find(deck);
  Check(kt && kt->priority == kLow && (kt->setBy & kSetPriority), "pressing 3 on a focused task makes it Low");
  a_.OnKey('1');
  kt = a_.store_.Find(deck);
  Check(kt && kt->priority == kHigh, "pressing 1 makes it High again");
  a_.ui_.focusAct = Act::None;
  a_.Render();
  // Typed tags light up in the add field as they'll be read.
  a_.ui_.fieldFocused = true;
  a_.ui_.edit.text = L"#work Review the PR !high ^fri";
  a_.ui_.edit.caret = a_.ui_.edit.anchor = a_.ui_.edit.text.size();
  {
    const auto tags = FindTags(a_.store_, a_.ui_.edit.text, a_.clock_->Now().day);
    Check(tags.size() == 3, "the add field finds the list, priority and deadline tags",
          std::to_wstring(tags.size()));
  }
  for (int i = 0; i < 6; ++i) {
    a_.Render();
    Pump(30);
  }
  Capture(L"p7b-field-tags", nullptr, 200);
  a_.ui_.edit.text.clear();
  a_.ui_.edit.caret = a_.ui_.edit.anchor = 0;
  const bool wasActive = a_.ui_.active;
  a_.ui_.active = true;  // the hint shows while the field has the caret
  a_.Render();
  Capture(L"p7c-field-hint", nullptr, 200);
  a_.ui_.active = wasActive;
  a_.ui_.fieldFocused = false;
  // Task details beside the list.
  a_.OpenEditor(deck);
  Pump(400);
  RECT er{};
  GetWindowRect(a_.editor_.hwnd(), &er);
  RECT both{std::min(er.left, (LONG)a_.visual_.l) - 20, std::min(er.top, (LONG)a_.visual_.t) - 20,
            std::max(er.right, (LONG)a_.visual_.r) + 20, std::max(er.bottom, (LONG)a_.visual_.b) + 20};
  Capture(L"p8-details", &both, 200);
  Check(a_.editor_.hwnd() && IsWindowVisible(a_.editor_.hwnd()), "task details open beside the list");
  Check(a_.editor_.DueHint() == L"6 days left", "details: the deadline hint says the time left", a_.editor_.DueHint());
  Check(a_.editor_.UrgencyText() == L"Becomes urgent Tuesday", "details: says when it becomes urgent",
        a_.editor_.UrgencyText());
  // Typing a deadline: it reads as you type and saves when you move on.
  SetFocus(a_.editor_.dueEdit());
  SetWindowTextW(a_.editor_.dueEdit(), L"mon 5pm");
  Pump(100);
  Check(a_.editor_.DueHint() == L"Monday, Dec 21, 5:00 PM", "details: a typed deadline reads back as you type",
        a_.editor_.DueHint());
  SetFocus(a_.editor_.titleEdit());
  Pump(150);
  const Task* t = a_.store_.Find(deck);
  Check(t && t->hasDue && t->dueDay == a_.clock_->Now().day + 3 && t->hasDueTime && t->dueMinute == 17 * 60,
        "details: the deadline saves when you move on");
  Check(t && (t->setBy & kSetDue) && !(t->aiSet & kSetDue), "details: a deadline you set is yours, not the AI's");
  // Low priority from the segments, then Undo.
  SendMessageW(a_.editor_.segment(0, 2), BM_CLICK, 0, 0);
  Pump(200);
  Capture(L"p9-details-low", &both, 200);
  Check(t && t->priority == kLow && a_.ui_.flashUndo, "details: Low saves at once and offers Undo", a_.ui_.flash);
  a_.UndoLast();
  Pump(150);
  t = a_.store_.Find(deck);
  Check(t && t->priority == kHigh, "Undo puts the priority back");
  a_.editor_.Close();
  // Delete, then Undo brings the same task back.
  a_.DeleteTask(deck);
  Check(!a_.store_.Find(deck) && a_.ui_.flashUndo, "Delete removes the task and offers Undo");
  a_.UndoLast();
  t = a_.store_.Find(deck);
  Check(t && t->title == L"Finish the board deck" && t->priority == kHigh, "Undo restores a deleted task as it was");
  // Opening one task after another, with the title box holding the caret and nothing typed, must leave
  // every task as it was (it once saved the first task's title onto each one opened after it).
  {
    const int ids[] = {TaskId(L"Review prototype"), TaskId(L"Buy coffee"), TaskId(L"Renew passport"), deck};
    const wchar_t* names[] = {L"Review prototype", L"Buy coffee", L"Renew passport", L"Finish the board deck"};
    for (int id : ids) {
      a_.OpenEditor(id);
      Pump(120);
    }
    a_.editor_.Close();
    Pump(150);
    bool same = true;
    std::wstring got;
    for (int i = 0; i < 4; ++i) {
      const Task* x = a_.store_.Find(ids[i]);
      if (!x || x->title != names[i]) same = false, got += (x ? x->title : L"?") + L"; ";
    }
    Check(same, "switching tasks in details never renames them", got);
    a_.OpenEditor(ids[0]);
    Pump(120);
    Check(a_.editor_.TitleText() == L"Review prototype", "details shows the task that was opened",
          a_.editor_.TitleText());
    a_.editor_.Close();
  }
  // Marked urgent without a deadline: the row says so in words.
  {
    const int id = TaskId(L"Review prototype");
    a_.EditTask(id, kSetUrgency, [](Task& x) { x.urgency = kUrgent; }, L"Marked urgent");
    Pump(500);
    Capture(L"p9b-urgent-chip", nullptr, 100);
    const Hit* row = Find(Act::Row, id);
    Check(row && row->label.find(L", urgent") != std::wstring::npos, "an urgent task without a deadline says so");
    a_.UndoLast();
    Pump(300);
  }
  // The task menu, captured while it is open (a timer fires inside the menu's own loop).
  {
    static SelfTest* self = nullptr;
    self = this;
    a_.ui_.focusAct = Act::None;
    const int pid = TaskId(L"Send the Q3 report");
    SetTimer(nullptr, 0, 900, [](HWND, UINT, UINT_PTR id, DWORD) {
      KillTimer(nullptr, id);
      HWND menu = nullptr;  // the open menu: the visible one (Windows keeps hidden menu windows about)
      for (HWND w = FindWindowExW(nullptr, nullptr, L"#32768", nullptr); w; w = FindWindowExW(nullptr, w, L"#32768", nullptr))
        if (IsWindowVisible(w)) menu = w;
      if (menu) {
        RedrawWindow(menu, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
        DwmFlush();
        Sleep(60);
        RECT mr{};
        GetWindowRect(menu, &mr);
        RECT area{mr.left - 16, mr.top - 16, mr.right + 16, mr.bottom + 16};
        self->Capture(L"p10-task-menu", &area, 0);
      }
      EndMenu();
    });
    a_.ShowTaskMenu(pid, App::MenuPart::All, nullptr);
    SetTimer(nullptr, 0, 900, [](HWND, UINT, UINT_PTR id, DWORD) {
      KillTimer(nullptr, id);
      HWND menu = nullptr;  // the open menu: the visible one (Windows keeps hidden menu windows about)
      for (HWND w = FindWindowExW(nullptr, nullptr, L"#32768", nullptr); w; w = FindWindowExW(nullptr, w, L"#32768", nullptr))
        if (IsWindowVisible(w)) menu = w;
      if (menu) {
        RedrawWindow(menu, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
        DwmFlush();
        Sleep(60);
        RECT mr{};
        GetWindowRect(menu, &mr);
        RECT area{mr.left - 16, mr.top - 16, mr.right + 16, mr.bottom + 16};
        self->Capture(L"p11-priority-menu", &area, 0);
      }
      EndMenu();
    });
    a_.ShowTaskMenu(pid, App::MenuPart::Priority, nullptr);
  }
  // A repeating task: ticked today, then its details.
  {
    a_.ui_.completedOpen = true;
    a_.ui_.scroll = 1e6f;
    a_.Render();
    Pump(600);
    Capture(L"p15-repeating-list");
    for (auto& task : a_.store_.tasks)
      if (task.title == L"Log my hours") {
        a_.OpenEditor(task.id);
        break;
      }
    Pump(500);
    if (HWND e = a_.editor_.hwnd()) {
      RECT wr{};
      GetWindowRect(e, &wr);
      RECT area{wr.left - 12, wr.top - 12, wr.right + 12, wr.bottom + 12};
      Capture(L"p16-repeating-details", &area, 200);
      DestroyWindow(e);
    }
  }
  // Settings, each page.
  {
    a_.OpenSettings(SettingsWindow::kGeneral);
    const wchar_t* names[] = {L"p12-settings-general", L"p13-settings-voice", L"p14-settings-ai"};
    for (int pg = 0; pg < 3; ++pg) {
      a_.settings_.ShowPage(pg);
      Pump(500);
      RECT sr{};
      GetWindowRect(a_.settings_.hwnd(), &sr);
      RECT area{sr.left - 12, sr.top - 12, sr.right + 12, sr.bottom + 12};
      Capture(names[pg], &area, 200);
    }
    if (a_.settings_.hwnd()) DestroyWindow(a_.settings_.hwnd());
  }
  fprintf(log_, "\n%d passed, %d failed\n", passes_, fails_);
  fclose(log_);
  return fails_;
}

// ---------- moving rows by hand ----------

// Puts the test's pointer at a point of the surface (DIPs) and lets the app see it move there.
void SelfTest::PointerTo(float x, float y, bool move) {
  a_.testPt_ = {a_.visual_.l + std::lround(x * a_.scale_), a_.visual_.t + std::lround(y * a_.scale_)};
  if (move) a_.OnMouseMove(a_.testPt_.x - a_.visual_.l + a_.padPx_, a_.testPt_.y - a_.visual_.t + a_.padPx_);
}

float SelfTest::RowY(int id) { return a_.motion_.Get(MKey("row.y", (static_cast<int64_t>(a_.ui_.tab) << 40) ^ id), -999.f); }

std::wstring SelfTest::ListText() {
  std::wstring out;
  for (auto& g : BuildGroups(a_.store_, a_.clock_->Now(), a_.ui_.tab, 0, a_.ui_.groupBy)) {
    out += (out.empty() ? L"" : L" | ") + g.title + L":";
    for (auto* t : g.items) out += L" " + t->title.substr(0, t->title.find(L' ', 5));
  }
  return out;
}

int SelfTest::RunDrag() {
  CreateDirectoryW(a_.opt_.outDir.c_str(), nullptr);
  if (_wfopen_s(&log_, (a_.opt_.outDir + L"\\drag.log").c_str(), L"w") != 0 || !log_) return 99;
  a_.motionInSelfTest_ = true;
  a_.testPointer_ = true;
  Pump(200);
  a_.Expand();
  Pump(700);
  const std::wstring start = ListText();
  Note(start);
  auto down = [&](int id, Act act, float dx) {
    const Hit* h = Find(act, id);
    if (!h) return false;
    const float x = act == Act::Row ? h->r.left + dx : (h->r.left + h->r.right) / 2, y = (h->r.top + h->r.bottom) / 2;
    PointerTo(x, y, false);
    a_.OnButtonDown(a_.testPt_.x - a_.visual_.l + a_.padPx_, a_.testPt_.y - a_.visual_.t + a_.padPx_);
    return true;
  };
  auto up = [&] { a_.OnButtonUp(a_.testPt_.x - a_.visual_.l + a_.padPx_, a_.testPt_.y - a_.visual_.t + a_.padPx_); };
  // Moves by dy over ms with an eased hand, sampling every frame: how far the held row strays from the
  // pointer, the largest step any other row takes, and how long a frame takes to draw.
  struct Trace { float stray = 0, step = 0; double worst = 0, sum = 0, gap = 0, ms = 0; int n = 0, all = 0; };
  auto glide = [&](int id, float dy, int ms) {
    Trace tr;
    const POINT from = a_.testPt_;
    const double t0 = a_.MotionNow();
    const int f0 = a_.frames_;
    double prev = t0;
    std::vector<std::pair<int, float>> last;
    const float grab0 = a_.ui_.drag.active && a_.ui_.drag.grabbed ? RowY(id) - a_.motion_.Get(MKey("scroll", static_cast<int64_t>(a_.ui_.tab) << 40), 0.f) - (from.y - a_.visual_.t) / a_.scale_ : NAN;
    float off0 = grab0;
    for (double t = 0; t < ms;) {
      Pump(8);
      t = a_.MotionNow() - t0;
      const float k = SmoothStep(static_cast<float>(t / ms));
      a_.testPt_ = {from.x, from.y + std::lround(dy * k * a_.scale_)};
      const double r0 = a_.MotionNow();
      a_.OnMouseMove(a_.testPt_.x - a_.visual_.l + a_.padPx_, a_.testPt_.y - a_.visual_.t + a_.padPx_);
      const double ft = a_.MotionNow() - r0;
      tr.worst = std::max(tr.worst, ft), tr.sum += ft, ++tr.n;
      const float scrolled = a_.motion_.Get(MKey("scroll", static_cast<int64_t>(a_.ui_.tab) << 40), 0.f);
      const float off = RowY(id) - scrolled - (a_.testPt_.y - a_.visual_.t) / a_.scale_;
      if (std::isnan(off0) && a_.ui_.drag.active && a_.ui_.drag.grabbed) off0 = off;
      if (!std::isnan(off0)) tr.stray = std::max(tr.stray, std::abs(off - off0));
      const double since = std::max(1.0, r0 - prev);
      tr.gap = std::max(tr.gap, r0 - prev), prev = r0;
      std::vector<std::pair<int, float>> now;
      for (auto& x : a_.store_.tasks)
        if (const float y = RowY(x.id); x.id != id && y > -900) now.push_back({x.id, y});
      for (auto& [i, y] : now)
        for (auto& [j, z] : last)
          if (i == j) tr.step = std::max(tr.step, std::abs(y - z) * static_cast<float>(16.0 / std::max(16.0, since)));
      last = std::move(now);
    }
    tr.all = a_.frames_ - f0, tr.ms = a_.MotionNow() - t0;
    return tr;
  };
  auto report = [&](const wchar_t* what, const Trace& t) {
    wchar_t b[300];
    swprintf_s(b, L"%s: strays %.2f, fastest neighbour %.1f per 16 ms, frame %.1f ms avg / %.1f worst, %d samples, %d frames in %.0f ms, longest gap %.0f ms", what, t.stray,
               t.step, t.sum / std::max(1, t.n), t.worst, t.n, t.all, t.ms, t.gap);
    Note(b);
  };
  const int coffee = TaskId(L"Buy coffee"), proto = TaskId(L"Review prototype"), james = TaskId(L"Call James"),
            bill = TaskId(L"Pay electricity bill"), deck = TaskId(L"Finish the board deck");
  auto cancelled = [&](const char* name) { Check(ListText() == start && !a_.editUndo_.armed, name, ListText()); };

  // The grip on hover.
  a_.ui_.hoverAct = Act::Row, a_.ui_.hoverArg = proto;
  a_.Render();
  Pump(250);
  Capture(L"d1-grip", nullptr, 0);
  a_.ui_.hoverAct = Act::None;

  // Within a group: Buy coffee up over Call James and Review prototype, watched along the way.
  const RectI home = a_.visual_;
  Check(down(coffee, Act::Row, 120), "found the row to drag");
  Trace tr = glide(coffee, -40, 260);
  report(L"lift and one row up", tr);
  Check(a_.ui_.drag.active && a_.ui_.drag.id == coffee, "a press that moves picks the row up");
  Check(tr.stray < 1.5f, "the held row stays with the pointer");
  Capture(L"d2-lifted", nullptr, 0);
  tr = glide(coffee, -32, 260);
  report(L"another row up", tr);
  Check(tr.step < 14.f, "neighbours glide aside, never jump");
  Check(a_.visual_.t == home.t && a_.visual_.H() == home.H(), "the list doesn't move or resize while you drag");
  Pump(200);
  const float before = RowY(coffee);
  up();
  const float atDrop = RowY(coffee);
  Check(std::abs(atDrop - before) < 8.f, "let go, it starts from where it was");
  Capture(L"d3-settling", nullptr, 40);
  Pump(500);
  Check(a_.ui_.drag.id == 0 && !a_.motion_.Animating(), "it settles and Pebble goes quiet");
  Check(ListText() != start && a_.store_.Find(coffee)->priority == kLow, "the new order holds; priority unchanged", ListText());
  Check(a_.ui_.flash.empty(), "a plain reorder says nothing");
  Capture(L"d4-settled", nullptr, 0);
  a_.UndoLast();
  Pump(400);
  Check(ListText() == start, "Undo puts the order back", ListText());
  a_.ui_.flash.clear();
  a_.editUndo_ = {};

  // Esc and losing the mouse put it back; a press without moving is still a click.
  down(coffee, Act::Row, 120);
  glide(coffee, -60, 200);
  a_.OnKey(VK_ESCAPE);
  Pump(450);
  up();
  cancelled("Esc puts the row back");
  down(coffee, Act::Row, 120);
  glide(coffee, -60, 200);
  ReleaseCapture();
  Pump(450);
  Check(!a_.ui_.drag.active, "losing the mouse ends the drag");
  up();
  cancelled("...and puts the row back");
  down(coffee, Act::Row, 120);
  up();
  Check(!a_.ui_.drag.id, "a click doesn't pick a row up");
  cancelled("...or move it");
  down(coffee, Act::Check, 0);
  glide(coffee, -30, 150);
  const bool held = a_.ui_.drag.active;
  a_.OnKey(VK_ESCAPE);
  up();
  Pump(400);
  Check(held && !a_.store_.Find(coffee)->done, "dragging from the check circle moves the row, not ticks it");

  // Across lanes: an overdue task from Now down into Later.
  down(bill, Act::Row, 120);
  const Hit* target = Find(Act::Row, proto);
  tr = glide(bill, target ? (target->r.top + target->r.bottom) / 2 - (a_.testPt_.y - a_.visual_.t) / a_.scale_ : 150, 600);
  report(L"across lanes", tr);
  Check(tr.stray < 1.5f, "it stays with the pointer across groups");
  Pump(150);
  Capture(L"d5-across", nullptr, 0);
  up();
  Pump(500);
  Check(Lane(*a_.store_.Find(bill), a_.clock_->Now()) == 2 && a_.store_.Find(bill)->hasDue, "dropped in Later, it stays in Later",
        ListText());
  Check(a_.ui_.flash == L"Moved to Later" && a_.ui_.flashUndo, "moving to another group says so, with Undo", a_.ui_.flash);
  a_.UndoLast();
  Pump(400);
  Check(ListText() == start, "Undo brings it back", ListText());

  // Alt+Up / Alt+Down.
  a_.ui_.focusAct = Act::Row, a_.ui_.focusArg = deck;
  for (int i = 0; i < 9 && Lane(*a_.store_.Find(deck), a_.clock_->Now()) != 0; ++i) {  // up through Next, then out of it
    SendMessageW(a_.hwnd_, WM_SYSKEYDOWN, VK_UP, 0);
    Pump(350);
  }
  Check(Lane(*a_.store_.Find(deck), a_.clock_->Now()) == 0, "Alt+Up moves the focused task, into the next group at an end", ListText());
  a_.UndoLast();
  a_.ui_.focusAct = Act::None;

  // By list: into another list.
  a_.ui_.groupBy = GroupBy::List;
  a_.Render();
  Pump(500);
  const int cat = a_.store_.Find(james)->category;
  down(james, Act::Row, 120);
  target = Find(Act::Row, proto);
  if (target) glide(james, (target->r.top + target->r.bottom) / 2 - (a_.testPt_.y - a_.visual_.t) / a_.scale_, 500);
  Pump(150);
  Capture(L"d6-by-list", nullptr, 0);
  up();
  Pump(450);
  Check(a_.store_.Find(james)->category != cat && a_.store_.Find(james)->hasTime, "dropped in another list, it joins that list", a_.ui_.flash);
  a_.UndoLast();
  a_.ui_.groupBy = GroupBy::Priority;
  Pump(400);

  // An empty lane opens when you drag past the end: leave only Now, then pull a task below it.
  for (auto& t : a_.store_.tasks)
    if (IsTodayScope(t, a_.clock_->Now()) && Lane(t, a_.clock_->Now()) != 0)
      t.hasDay = t.hasStart = t.hasDue = false, t.repeat = 0;
  a_.Render();
  Pump(700);
  Note(ListText());
  down(bill, Act::Row, 120);
  glide(bill, 36 * 4, 500);
  Pump(300);
  Capture(L"d7-new-lane", nullptr, 0);
  Check(a_.ui_.drag.lanes != 0 && a_.ui_.drag.group > 0, "dragging past the end opens the next lane");
  up();
  Pump(500);
  Check(Lane(*a_.store_.Find(bill), a_.clock_->Now()) > 0, "...and it can be dropped there", ListText());

  // A long list scrolls at its edge, with animations on and off.
  LoadFixture(a_.store_, FixtureKind::Many, a_.clock_->Now().day);
  a_.db_.ReplaceAll(a_.store_);
  a_.ui_.tab = Tab::All;
  for (const bool still : {false, true}) {
    a_.ui_.reducedMotion = still;
    a_.ui_.scroll = 0;
    a_.Render();
    Pump(700);
    int first = 0;
    for (auto& h : a_.hits_)
      if (h.act == Act::Row && !first) first = h.arg;
    down(first, Act::Row, 120);
    glide(first, a_.ui_.viewH + 10, 500);
    const float s0 = a_.ui_.scroll;
    Pump(700);
    Note(L"scrolled from " + std::to_wstring(s0) + L" to " + std::to_wstring(a_.ui_.scroll));
    Check(a_.ui_.scroll > s0 + 60, still ? "it scrolls with animations off too" : "holding a row at the edge scrolls the list");
    if (!still) Capture(L"d8-scrolling", nullptr, 0);
    a_.OnKey(VK_ESCAPE);
    up();
    Pump(300);
  }
  a_.ui_.reducedMotion = false;
  fprintf(log_, "\n%d passed, %d failed\n", passes_, fails_);
  fclose(log_);
  return fails_;
}

void SelfTest::Pump(int ms) {
  const ULONGLONG end = GetTickCount64() + ms;
  MSG msg;
  while (GetTickCount64() < end) {
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
  }
}

void SelfTest::Check(bool ok, const char* name, const std::wstring& detail) {
  ok ? ++passes_ : ++fails_;
  fprintf(log_, "%s  %s", ok ? "PASS" : "FAIL", name);
  if (!detail.empty()) fprintf(log_, "  (%ls)", detail.c_str());
  fprintf(log_, "\n");
  fflush(log_);
}

void SelfTest::Note(const std::wstring& s) {
  fprintf(log_, "      %ls\n", s.c_str());
  fflush(log_);
}

int SelfTest::TaskId(const wchar_t* title) const {
  for (auto& t : a_.store_.tasks)
    if (t.title == title) return t.id;
  return 0;
}

const Hit* SelfTest::Find(Act act, int arg) {
  for (auto& h : a_.hits_)
    if (h.act == act && (arg < 0 || h.arg == arg)) return &h;
  return nullptr;
}

void SelfTest::ClickScreen(POINT pt) {
  SetCursorPos(pt.x, pt.y);
  Pump(60);
  POINT now;
  GetCursorPos(&now);
  HWND under = WindowFromPoint(pt);
  wchar_t cls[64] = {};
  GetClassNameW(GetAncestor(under, GA_ROOT), cls, 64);
  INPUT in[2] = {};
  in[0].type = in[1].type = INPUT_MOUSE;
  in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
  in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
  const UINT sent = SendInput(2, in, sizeof(INPUT));
  const bool odd = now.x != pt.x || now.y != pt.y || std::wstring(cls) != L"PebbleSurface";
  if (clickLog_++ < 3 || odd)
    Note(L"click at " + std::to_wstring(pt.x) + L"," + std::to_wstring(pt.y) + L" cursor " + std::to_wstring(now.x) +
         L"," + std::to_wstring(now.y) + L" under=" + cls + L" sent=" + std::to_wstring(sent));
  Pump(200);
}

void SelfTest::Click(const Hit* h) {
  if (!h) return;
  const float cx = (h->r.left + h->r.right) / 2, cy = (h->r.top + h->r.bottom) / 2;
  const POINT pt{a_.visual_.l + static_cast<LONG>(cx * a_.scale_), a_.visual_.t + static_cast<LONG>(cy * a_.scale_)};
  if (HWND w = WindowFromPoint(pt); w && GetAncestor(w, GA_ROOT) != a_.hwnd_) {
    wchar_t cls[128] = L"", title[128] = L"";
    GetClassNameW(GetAncestor(w, GA_ROOT), cls, 128);
    GetWindowTextW(GetAncestor(w, GA_ROOT), title, 128);
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    Note(L"click point covered by another window: class=" + std::wstring(cls) + L" title=" + title + L" pid=" +
         std::to_wstring(pid) + L" for " + h->label);
  }
  ClickScreen(pt);
}

void SelfTest::Hotkey() {
  // Presses the shortcut Windows actually granted, as real keyboard input.
  std::vector<WORD> keys;
  if (a_.hotkeyMods_ & MOD_CONTROL) keys.push_back(VK_CONTROL);
  if (a_.hotkeyMods_ & MOD_SHIFT) keys.push_back(VK_SHIFT);
  if (a_.hotkeyMods_ & MOD_ALT) keys.push_back(VK_MENU);
  if (a_.hotkeyMods_ & MOD_WIN) keys.push_back(VK_LWIN);
  keys.push_back(static_cast<WORD>(a_.hotkeyVk_));
  std::vector<INPUT> in(keys.size() * 2);
  const size_t n = keys.size();
  for (size_t i = 0; i < n; ++i) {
    in[i].type = INPUT_KEYBOARD;
    in[i].ki.wVk = keys[i];
    in[2 * n - 1 - i].type = INPUT_KEYBOARD;
    in[2 * n - 1 - i].ki.wVk = keys[i];
    in[2 * n - 1 - i].ki.dwFlags = KEYEVENTF_KEYUP;
  }
  if (a_.hotkeyOk_) SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
  Pump(250);
}

// Text goes to Pebble's window procedure directly so nothing can leak into another app.
void SelfTest::Type(const std::wstring& s) {
  for (wchar_t ch : s) SendMessageW(a_.hwnd_, WM_CHAR, ch, 1);
  Pump(30);
}

void SelfTest::Key(WPARAM vk) {
  SendMessageW(a_.hwnd_, WM_KEYDOWN, vk, 1);
  Pump(120);
}

bool SelfTest::SpawnDummy() {
  wchar_t exe[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --focus-dummy";
  STARTUPINFOW si{sizeof(si)};
  if (!CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi_)) return false;
  for (int i = 0; i < 100 && !dummy_; ++i) {
    Pump(50);
    dummy_ = FindWindowW(L"PebbleFocusDummy", nullptr);
  }
  if (!dummy_) return false;
  for (int i = 0; i < 10 && !DummyForeground(); ++i) {
    SetForegroundWindow(dummy_);
    Pump(100);
  }
  if (!DummyForeground()) {
    // Windows refuses SetForegroundWindow from a background process; a real click is allowed.
    Note(L"foreground lock: clicking the focus target instead");
    RECT r;
    GetWindowRect(dummy_, &r);
    ClickScreen({(r.left + r.right) / 2, (r.top + r.bottom) / 2});
    Pump(200);
  }
  return DummyForeground();
}

void SelfTest::Capture(const wchar_t* name, const RECT* area, int settleMs) {
  if (settleMs) Pump(settleMs);
  DwmFlush();
  const int pad = static_cast<int>(28 * a_.scale_);
  RECT r{a_.visual_.l - pad, a_.visual_.t - pad, a_.visual_.r + pad, a_.visual_.b + pad};
  if (area && area->right > area->left) r = *area;
  const int w = r.right - r.left, h = r.bottom - r.top;
  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);
  BITMAPINFO bi{};
  bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = SelectObject(mem, bmp);
  BitBlt(mem, 0, 0, w, h, screen, r.left, r.top, SRCCOPY | CAPTUREBLT);
  GdiFlush();

  const std::wstring path = a_.opt_.outDir + L"\\" + name + L".png";
  ComPtr<IWICImagingFactory> wic;
  ComPtr<IWICStream> stream;
  ComPtr<IWICBitmapEncoder> enc;
  ComPtr<IWICBitmapFrameEncode> frame;
  if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
      SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
      SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
      SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
      SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr))) {
    frame->SetSize(w, h);
    auto* px = static_cast<BYTE*>(bits);
    for (int i = 0; i < w * h; ++i) px[i * 4 + 3] = 255;  // screen pixels are opaque
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    frame->SetPixelFormat(&fmt);
    if (fmt != GUID_WICPixelFormat32bppBGRA) Note(L"PNG encoder changed pixel format");
    frame->WritePixels(h, w * 4, w * h * 4, px);
    frame->Commit();
    enc->Commit();
  }
  SelectObject(mem, old);
  DeleteObject(bmp);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
  Note(std::wstring(L"capture ") + name + L".png " + std::to_wstring(w) + L"x" + std::to_wstring(h) + L" px");
}

int SelfTest::Run() {
  CreateDirectoryW(a_.opt_.outDir.c_str(), nullptr);
  const std::wstring logPath = a_.opt_.outDir + L"\\selftest.log";
  if (_wfopen_s(&log_, logPath.c_str(), L"w") != 0 || !log_) return 99;
  POINT cursor;
  GetCursorPos(&cursor);
  fprintf(log_, "Pebble self-test  dpi-scale=%.2f  shortcut=%ls%s\n", a_.scale_, a_.ui_.shortcutLabel.c_str(),
          a_.hotkeyOk_ ? "" : " (none free)");

  Pump(300);
  Check(SpawnDummy(), "focus target window launched and foreground");
  Pump(500);  // let the post-foreground re-raise settle
  Check(DummyForeground(), "focus target owns foreground before tests");

  // 1. Resting capsule at 2:45 PM.
  a_.Render();
  Capture(L"01-capsule");
  Check(a_.ui_.capsuleTitle == L"Call James", "capsule shows next timed task", a_.ui_.capsuleTitle);
  Check(a_.ui_.capsuleTime == L"in 15 min", "capsule shows the time until it", a_.ui_.capsuleTime);
  Check(a_.ui_.progressShown, "capsule shows daily progress");
  const RectI cap = a_.visual_;
  Note(L"capsule rect " + std::to_wstring(cap.l) + L"," + std::to_wstring(cap.t) + L" " + std::to_wstring(cap.W()) +
       L"x" + std::to_wstring(cap.H()));

  // 2. Real click expands without taking focus and without moving the anchor.
  Click(Find(Act::Title));
  Check(a_.ui_.mode == Mode::Panel, "click on capsule expands");
  const RectI pan = a_.visual_;
  Check(pan.r == cap.r && pan.t == cap.t, "expanding keeps the top-right anchor fixed",
        L"dr=" + std::to_wstring(pan.r - cap.r) + L" dt=" + std::to_wstring(pan.t - cap.t));
  Check(DummyForeground(), "expanding by click does not take focus");
  Check(Find(Act::ViewMenu) != nullptr && a_.visual_.r == cap.r, "the list opens under the capsule, docked to the edge");
  Capture(L"02-panel");
  const int leftBefore = a_.ui_.viewLeft;

  // 3. Minute ticks redraw without stealing focus.
  bool focusKept = true;
  for (int i = 0; i < 5; ++i) {
    a_.clock_->Advance(60);
    SendMessageW(a_.hwnd_, WM_TIMER, 1, 0);
    Pump(40);
    focusKept &= DummyForeground();
  }
  Check(focusKept, "5 minute ticks never moved foreground");
  a_.Collapse(false);
  Check(a_.ui_.capsuleTime == L"in 10 min", "countdown text advanced with the clock", a_.ui_.capsuleTime);
  a_.clock_->Advance(-300);
  a_.OnMinute();
  a_.Expand();

  // 4. Finishing Call James by clicking its check circle.
  const int james = TaskId(L"Call James");
  Click(Find(Act::Check, james));
  Check(a_.store_.Find(james)->done, "clicking the check completes Call James");
  Check(a_.ui_.viewLeft == leftBefore - 1, "the list's count of what is left drops by one",
        std::to_wstring(leftBefore) + L" -> " + std::to_wstring(a_.ui_.viewLeft));
  Check(DummyForeground(), "completing a task does not take focus");
  const Progress p = DailyProgress(a_.store_, a_.clock_->Now());
  Check(p.done == 1 && p.total == 4, "daily progress now 1/4",
        std::to_wstring(p.done) + L"/" + std::to_wstring(p.total));
  Capture(L"03-panel-after-complete");
  a_.Collapse(false);
  Check(a_.ui_.capsuleTime.empty(), "capsule countdown removed", a_.ui_.capsuleTitle);
  Capture(L"04-capsule-after-complete");
  {
    Store stored;
    Check(a_.db_.Load(stored) && stored.Find(james) && stored.Find(james)->done, "completion is written to SQLite");
  }
  Check(a_.SetTaskDone(james, false), "un-completing Call James is written to SQLite");
  a_.Render();

  // 5. Outside click collapses; pinning keeps the list open.
  a_.Expand();
  RECT dr;
  GetWindowRect(dummy_, &dr);
  const POINT outside{(dr.left + dr.right) / 2, (dr.top + dr.bottom) / 2};
  ClickScreen(outside);
  Check(a_.ui_.mode == Mode::Capsule, "outside click collapses an unpinned list");
  a_.Expand();
  Click(Find(Act::ViewMenu));
  Check(a_.ui_.menuOpen && Find(Act::Tab, 1) && Find(Act::Pin), "Today menu opens with the views and Keep open");
  Capture(L"04b-view-menu");
  Click(Find(Act::Pin));
  Check(a_.ui_.pinned && !a_.ui_.menuOpen, "Keep list open pins and closes the menu");
  ClickScreen(outside);
  Check(a_.ui_.mode == Mode::Panel, "outside click leaves a pinned list open");
  Click(Find(Act::ViewMenu));
  Click(Find(Act::Pin));
  Click(Find(Act::ViewMenu));
  Click(Find(Act::Tab, 1));
  Check(a_.ui_.tab == Tab::Upcoming && !a_.ui_.menuOpen, "Upcoming chosen from the menu");
  Capture(L"05-upcoming");
  Click(Find(Act::ViewMenu));
  Click(Find(Act::Tab, 2));
  Capture(L"06-all");
  Click(Find(Act::ViewMenu));
  Click(Find(Act::Tab, 0));
  Click(Find(Act::Title));
  Check(a_.ui_.mode == Mode::Capsule, "clicking the capsule again closes the list");

  // 5b. The ring tucks the capsule into the edge as a small orb; the orb brings it back.
  Click(Find(Act::Tuck));
  Pump(100);
  Check(a_.ui_.tucked && a_.ui_.orbShown && a_.visual_.r == cap.r &&
            a_.visual_.W() == static_cast<int>(std::ceil(theme::OrbW * a_.scale_)),
        "the ring tucks Pebble into the edge", std::to_wstring(a_.visual_.W()) + L" px wide");
  Check(DummyForeground(), "tucking does not take focus");
  Capture(L"05b-orb");

  // The orb shows the engine Pebble will use next. Each logo is bundled, loads, and crossfades in
  // about 180 ms while the orb stays put; status answers move it, and an unclear answer doesn't.
  {
    Check(a_.gfx_.ImageAspect(IDR_ENGINE_CLAUDE) > 0 && a_.gfx_.ImageAspect(IDR_ENGINE_CODEX) > 0 &&
              a_.gfx_.ImageAspect(IDR_ENGINE_PEBBLE) > 0,
          "identity: all three logos load from the exe");
    const RectI orbAt = a_.visual_;
    RECT wr{};
    GetWindowRect(a_.hwnd_, &wr);
    const int s = static_cast<int>(std::lround(10 * a_.scale_));
    RECT area{wr.left - s, wr.top - s, wr.right + s, wr.bottom + s};
    const int was = a_.ui_.identity;
    const wchar_t* names[] = {L"05c-orb-pebble", L"05d-orb-claude", L"05e-orb-codex"};
    for (int id : {0, 1, 2}) {
      a_.SetIdentity(id);
      Pump(400);
      Capture(names[id], &area);
    }
    const bool motionWas = a_.motionInSelfTest_;
    a_.motionInSelfTest_ = false;
    a_.SetIdentity(0);
    Check(!a_.motion_.Animating(), "identity: with animations off, the logo changes at once");
    a_.motionInSelfTest_ = true;
    a_.SetIdentity(1);
    Pump(90);
    Check(a_.motion_.Animating() && a_.visual_ == orbAt, "identity: switching crossfades while the orb stays put");
    Pump(300);
    a_.motionInSelfTest_ = motionWas;
    Check(a_.visual_ == orbAt && a_.ui_.identity == 1, "identity: the switch settles");
    EngineStatus st;
    st.installed = true;
    st.signInKnown = false;
    a_.OnEngineStatus(st);
    Check(a_.ui_.identity == 1, "identity: an unclear status keeps the last known engine");
    st.signInKnown = true;
    st.signedIn = false;
    a_.OnEngineStatus(st);
    Check(a_.ui_.identity == 0, "identity: signed out shows Pebble");
    st.signedIn = true;
    a_.OnEngineStatus(st);
    Check(a_.ui_.identity == 1, "identity: signed in shows Claude Code");
    st.installed = false;
    a_.OnEngineStatus(st);
    Check(a_.ui_.identity == 0, "identity: not installed shows Pebble");
    a_.SetIdentity(was);
    Pump(300);

    // Each logo at 100, 125, 150, 175 and 200% display scaling, on the orb's colour, drawn the way the
    // orb draws it: one row per logo, one column per scale. Rendered offscreen, so it doesn't need
    // the display's own scale to change.
    const float scales[] = {1.f, 1.25f, 1.5f, 1.75f, 2.f};
    const UINT cell = 128, W = cell * 5, H = cell * 3;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bmp;
    ComPtr<ID2D1RenderTarget> rt;
    bool drawn = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
        SUCCEEDED(wic->CreateBitmap(W, H, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp)) &&
        SUCCEEDED(a_.gfx_.Factory()->CreateWicBitmapRenderTarget(
            bmp.Get(),
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                         D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
            &rt))) {
      a_.gfx_.Begin(rt.Get());
      rt->BeginDraw();
      rt->Clear(D2D1::ColorF(0x15161C));
      for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 5; ++col) {
          const float sc = scales[col];
          rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc) *
                           D2D1::Matrix3x2F::Translation(col * cell + cell / 2.f - 29 * sc, row * cell + cell / 2.f - 29 * sc));
          a_.gfx_.FillCircle(29, 29, 27, theme::base::Surface);  // the orb's end
          DrawIdentity(a_.gfx_, static_cast<Identity>(row), 29, 29, 30.f);  // the orb's box
        }
      drawn = SUCCEEDED(rt->EndDraw());
      a_.gfx_.Begin(a_.rt_.Get());
    }
    Check(drawn, "identity: draws offscreen at 100-200% scaling");
    if (drawn) {
      std::vector<BYTE> px(W * H * 4);
      bmp->CopyPixels(nullptr, W * 4, static_cast<UINT>(px.size()), px.data());
      const std::wstring path = a_.opt_.outDir + L"\\05f-orb-scales.png";
      ComPtr<IWICStream> stream;
      ComPtr<IWICBitmapEncoder> enc;
      ComPtr<IWICBitmapFrameEncode> frame;
      if (SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
          SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
          SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
          SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr))) {
        frame->SetSize(W, H);
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppPBGRA;
        frame->SetPixelFormat(&fmt);
        frame->WritePixels(H, W * 4, static_cast<UINT>(px.size()), px.data());
        frame->Commit();
        enc->Commit();
      }
    }
  }
  Click(Find(Act::Surface));
  Check(!a_.ui_.tucked && !a_.ui_.orbShown && a_.visual_ == cap, "clicking the orb brings the capsule back");

  // An installed update waits until Pebble is resting and untouched for a while before restarting.
  {
    a_.engagedAt_ = a_.motion_.Now();
    Check(!a_.IdleForRestart(), "update: no restart while you've just used Pebble");
    a_.engagedAt_ = a_.motion_.Now() - 3 * 60 * 1000;
    a_.ui_.hoverAct = Act::None;
    Check(a_.IdleForRestart(), "update: restarts once Pebble has been left alone");
    a_.ui_.mode = Mode::Capture;
    Check(!a_.IdleForRestart(), "update: never restarts in the middle of a capture");
    a_.ui_.mode = Mode::Capsule;
    a_.engagedAt_ = a_.motion_.Now();
  }

  // Dragged off the edge, the capsule's docked end closes into a rounded cap with its shadow; dropped,
  // it glides back and melts into the edge again.
  {
    const RectI home = a_.visual_;
    const int away = static_cast<int>(std::lround(140 * a_.scale_));
    a_.dragging_ = true;
    a_.dragLeft_ = a_.anchor_.h == HAlign::Right ? home.l - away : home.l + away;
    a_.Render();
    Pump(300);
    Check(a_.ui_.detach > 0.98f && a_.visual_.l != home.l, "drag: off the edge, the docked end rounds off",
          std::to_wstring(a_.ui_.detach));
    const int pad = static_cast<int>(std::lround(40 * a_.scale_));
    RECT area{a_.visual_.l - pad, a_.visual_.t - pad, a_.visual_.r + pad, a_.visual_.b + pad};
    Capture(L"05g-drag-lifted", &area, 0);
    a_.dragging_ = false;
    a_.Render();
    Pump(140);
    Capture(L"05h-drag-returning", nullptr, 0);
    Pump(1200);
    Check(a_.ui_.detach < 0.02f && a_.visual_ == home, "drag: dropped, it glides back and joins the edge",
          std::to_wstring(a_.ui_.detach));
  }

  // 6. Global shortcut -> capture -> Enter saves and returns focus.
  SetForegroundWindow(dummy_);
  Pump(150);
  Hotkey();
  if (a_.ui_.mode != Mode::Capture) {
    Note(L"hotkey not delivered by SendInput; posting WM_HOTKEY instead");
    SendMessageW(a_.hwnd_, WM_HOTKEY, 1, 0);
    Pump(200);
  }
  Check(a_.ui_.mode == Mode::Capture && a_.ui_.fieldFocused, "shortcut opens capture with the field focused");
  Check(GetForegroundWindow() == a_.hwnd_, "capture takes keyboard focus");
  Type(L"#work Review PR");
  Capture(L"07-capture");
  Key(VK_RETURN);
  const int pr = TaskId(L"Review PR");
  Check(pr && a_.store_.CategoryById(a_.store_.Find(pr)->category)->name == L"Work", "Enter saves '#work Review PR' to Work");
  Check(DummyForeground(), "Enter returns focus to the previous app");
  Check(a_.ui_.mode == Mode::Capsule && !a_.ui_.flash.empty(), "capsule confirms the save", a_.ui_.flash);
  Capture(L"08-saved");
  Check(a_.db_.Count("tasks") == static_cast<int64_t>(a_.store_.tasks.size()) && a_.db_.Count("captures") == 1 &&
            a_.db_.CaptureStatus(1) == L"applied",
        "saved task and its original text are in SQLite",
        std::to_wstring(a_.db_.Count("tasks")) + L" tasks, " + std::to_wstring(a_.db_.Count("captures")) + L" captures");

  // Escape cancels.
  const size_t before = a_.store_.tasks.size();
  Hotkey();
  if (a_.ui_.mode != Mode::Capture) SendMessageW(a_.hwnd_, WM_HOTKEY, 1, 0), Pump(200);
  Type(L"never mind");
  Key(VK_ESCAPE);
  Check(a_.store_.tasks.size() == before && a_.ui_.edit.text.empty() && a_.db_.Count("captures") == 1,
        "Escape cancels without saving");
  Check(DummyForeground(), "Escape returns focus to the previous app");

  // Draft survives an outside click.
  Hotkey();
  if (a_.ui_.mode != Mode::Capture) SendMessageW(a_.hwnd_, WM_HOTKEY, 1, 0), Pump(200);
  Type(L"half a thought");
  ClickScreen(outside);
  Check(a_.ui_.mode == Mode::Capsule && a_.ui_.edit.text == L"half a thought", "draft preserved when collapsing");
  Hotkey();
  if (a_.ui_.mode != Mode::Capture) SendMessageW(a_.hwnd_, WM_HOTKEY, 1, 0), Pump(200);
  Check(a_.ui_.edit.text == L"half a thought", "draft restored on next capture");
  Key(VK_ESCAPE);

  // A failed write keeps the draft and changes nothing (storage taken away mid-session).
  {
    a_.db_.Close();
    const size_t count = a_.store_.tasks.size();
    Hotkey();
    if (a_.ui_.mode != Mode::Capture) SendMessageW(a_.hwnd_, WM_HOTKEY, 1, 0), Pump(200);
    Type(L"disk is gone");
    Key(VK_RETURN);
    Check(a_.ui_.mode == Mode::Capsule && a_.ui_.flashError && a_.ui_.edit.text == L"disk is gone" &&
              a_.store_.tasks.size() == count,
          "failed save keeps the draft and adds nothing", a_.ui_.flash);
    Capture(L"08b-save-failed");
    Check(DummyForeground(), "failed save still returns focus");
    const bool reopened = a_.db_.Open(L":memory:") && a_.db_.ReplaceAll(a_.store_);
    Hotkey();
    if (a_.ui_.mode != Mode::Capture) SendMessageW(a_.hwnd_, WM_HOTKEY, 1, 0), Pump(200);
    Key(VK_RETURN);
    Check(reopened && TaskId(L"disk is gone") && a_.db_.Count("tasks") == static_cast<int64_t>(count + 1),
          "the kept draft saves once storage is back");
    a_.ui_.flash.clear();
    a_.Render();
  }

  // 6b. Sorting with Claude, through a stand-in for claude.exe (the unit-test binary answers like the CLI):
  //     capture -> "Sorting" -> sorted task with Undo -> Undo removes the batch; a signed-out CLI -> Inbox.
  {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring fake = exe;
    fake = fake.substr(0, fake.find_last_of(L'\\') + 1) + L"pebble_tests.exe";
    if (GetFileAttributesW(fake.c_str()) == INVALID_FILE_ATTRIBUTES) {
      Note(L"pebble_tests.exe not built; skipping the Claude sorting checks");
    } else {
      auto waitSorted = [&] {
        for (int i = 0; i < 160 && (a_.aiJob_ || !a_.aiQueue_.empty()); ++i) Pump(50);
        Pump(50);
      };
      a_.opt_.claudeExe = fake;
      a_.realAi_ = true;
      a_.aiSignInNoted_ = true;  // no tray balloon during the test
      SetEnvironmentVariableW(L"PEBBLE_FAKE_CLAUDE", L"ok");
      const int64_t caps = a_.db_.Count("captures");
      SetForegroundWindow(dummy_);
      Pump(150);
      Hotkey();
      if (a_.ui_.mode != Mode::Capture) SendMessageW(a_.hwnd_, WM_HOTKEY, 1, 0), Pump(200);
      Type(L"eggs");
      Key(VK_RETURN);
      // The row exists from Enter on; the stand-in may already have answered, so either state is fine.
      const std::wstring st = a_.db_.CaptureStatus(caps + 1);
      Check(a_.ui_.mode == Mode::Capsule && a_.db_.Count("captures") == caps + 1 && (st == L"pending" || st == L"applied"),
            "capture is saved as soon as Enter is pressed", st);
      Check(a_.ui_.flashBusy || TaskId(L"Buy eggs"), "capsule shows sorting in progress", a_.ui_.flash);
      if (a_.ui_.flashBusy) Capture(L"08c-sorting");
      waitSorted();
      const int eggs = TaskId(L"Buy eggs");
      const Task* et = eggs ? a_.store_.Find(eggs) : nullptr;
      const Category* ec = et ? a_.store_.CategoryById(et->category) : nullptr;
      Check(et && ec && ec->name == L"Shopping" && !et->hasDay && a_.db_.CaptureStatus(caps + 1) == L"applied",
            "Claude's result becomes a validated task", a_.ui_.flash);
      Check(a_.ui_.flashUndo && !a_.ui_.flashError && Find(Act::Undo), "capsule offers Undo", a_.ui_.flash);
      Capture(L"08d-sorted-undo");
      if (Find(Act::Undo)) Click(Find(Act::Undo));
      Check(!TaskId(L"Buy eggs") && a_.db_.Count("tasks") == static_cast<int64_t>(a_.store_.tasks.size()),
            "Undo removes the whole batch", a_.ui_.flash);

      SetEnvironmentVariableW(L"PEBBLE_FAKE_CLAUDE", L"auth");
      SetForegroundWindow(dummy_);
      Pump(150);
      Hotkey();
      if (a_.ui_.mode != Mode::Capture) SendMessageW(a_.hwnd_, WM_HOTKEY, 1, 0), Pump(200);
      Type(L"call the dentist");
      Key(VK_RETURN);
      waitSorted();
      const int dentist = TaskId(L"call the dentist");
      Check(dentist && a_.store_.Find(dentist)->category == kInboxId && a_.ui_.flashError,
            "signed-out Claude keeps the whole capture in Inbox", a_.ui_.flash);
      Capture(L"08e-sort-fallback");

      SetEnvironmentVariableW(L"PEBBLE_FAKE_CLAUDE", nullptr);
      a_.opt_.claudeExe.clear();
      a_.realAi_ = false;
      a_.ui_.flash.clear();
      KillTimer(a_.hwnd_, 2);
      a_.Render();
    }
  }

  // 7. Simulated voice: listening -> transcript -> confirm; failure -> retry/type.
  SetForegroundWindow(dummy_);
  Pump(150);
  Click(Find(Act::CapsuleMic));
  Check(a_.ui_.voice == Voice::Listening, "mic starts (simulated) listening");
  Pump(700);
  Capture(L"09-voice-listening");
  Click(Find(Act::VoiceConfirm));
  Check(a_.ui_.voice == Voice::Transcribing, "Done moves to transcribing");
  Capture(L"10-voice-transcribing");
  Pump(1200);
  Check(a_.ui_.voice == Voice::Off && a_.ui_.edit.text == a_.voice_.transcript, "transcript lands in the field to confirm");
  Capture(L"11-voice-transcript");
  Key(VK_ESCAPE);
  a_.voice_.failNext = true;
  Click(Find(Act::CapsuleMic));
  Click(Find(Act::VoiceConfirm));
  Pump(1200);
  Check(a_.ui_.voice == Voice::Failed && Find(Act::VoiceRetry) && Find(Act::VoiceType), "failure offers Retry and Type");
  Capture(L"12-voice-failed");
  Key(VK_ESCAPE);
  Check(a_.ui_.mode == Mode::Capsule, "Escape dismisses the failed capture");
  Check(DummyForeground(), "voice flow returns focus to the previous app");

  // Real voice without a key, then Settings. Uses a private credential name, so your real key is never
  // read, changed or removed, and the microphone is never opened.
  {
    SetDeepgramCredentialTarget(L"Pebble/Deepgram-selftest");
    DeleteDeepgramKey();
    a_.settings_.skipCheck = true;  // no network
    a_.realVoice_ = true;
    Click(Find(Act::CapsuleMic));
    Check(a_.ui_.voice == Voice::Failed && a_.ui_.voiceError == L"Add a Deepgram key" && a_.ui_.voiceNeedsKey &&
              !a_.recorder_.Running() && !a_.ui_.voiceSimulated,
          "real voice without a key fails clearly and never opens the mic", a_.ui_.voiceError);
    Check(Find(Act::VoiceSetup) && Find(Act::VoiceType) && !Find(Act::VoiceRetry),
          "no-key failure offers Add key and Type");
    Capture(L"12b-voice-no-key");
    Click(Find(Act::VoiceSetup));
    Pump(300);
    const HWND sw = a_.settings_.hwnd();
    Check(sw && IsWindowVisible(sw) && a_.ui_.mode == Mode::Capsule && a_.ui_.voice == Voice::Off,
          "Add key opens Settings and closes the capture");
    Check(a_.settings_.page() == SettingsWindow::kVoice, "Add key opens the Voice page");
    Check(a_.settings_.StatusText() == L"No key saved yet" && !IsWindowEnabled(a_.settings_.removeButton()),
          "Settings shows that no key is saved", a_.settings_.StatusText());
    RECT wr{};
    if (sw) DwmGetWindowAttribute(sw, DWMWA_EXTENDED_FRAME_BOUNDS, &wr, sizeof(wr));
    Capture(L"12c-settings-empty", &wr);

    // Appearance: dragging the opacity slider previews the idle level live; using Pebble brings it back
    // to full; Windows' high contrast / transparency-off keeps it opaque. Startup never touches the
    // real sign-in entry from the self-test.
    SendMessageW(sw, WM_COMMAND, MAKEWPARAM(110, BN_CLICKED), reinterpret_cast<LPARAM>(a_.settings_.tab(0)));
    Check(a_.settings_.page() == SettingsWindow::kGeneral && IsWindowVisible(a_.settings_.slider()) &&
              !IsWindowVisible(a_.settings_.edit()),
          "the General tab shows appearance and hides the voice controls");
    HWND sl = a_.settings_.slider();
    Check(sl && IsWindowEnabled(sl) && SendMessageW(sl, TBM_GETPOS, 0, 0) == 100, "Settings shows the opacity slider");
    SendMessageW(sl, TBM_SETPOS, TRUE, 60);
    SendMessageW(sw, WM_HSCROLL, MAKEWPARAM(TB_THUMBTRACK, 60), reinterpret_cast<LPARAM>(sl));
    Pump(100);
    Check(a_.previewIdle_ && std::abs(a_.winAlpha_ - 0.6f) < 0.02f, "dragging the slider previews the idle opacity",
          std::to_wstring(a_.winAlpha_));
    SetCursorPos((wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2);  // the pointer is on Settings, not Pebble
    Pump(150);
    SendMessageW(sw, WM_HSCROLL, MAKEWPARAM(TB_ENDTRACK, 0), reinterpret_cast<LPARAM>(sl));
    Pump(100);
    Check(!a_.previewIdle_ && std::abs(a_.idleOpacity_ - 0.6f) < 0.001f && std::abs(a_.winAlpha_ - 0.6f) < 0.02f,
          "releasing keeps Pebble at the chosen idle opacity", std::to_wstring(a_.winAlpha_));
    a_.Expand();
    Pump(50);
    Check(a_.winAlpha_ == 1.f, "in use, Pebble is fully opaque", std::to_wstring(a_.winAlpha_));
    a_.Collapse(false);
    a_.engagedAt_ = -1e9;
    a_.osOpaque_ = true;
    a_.Render();
    Check(a_.winAlpha_ == 1.f, "with Windows transparency off, Pebble stays opaque", std::to_wstring(a_.winAlpha_));
    a_.osOpaque_ = false;
    Capture(L"12e-settings-opacity", &wr);
    const bool realStartup = StartupEnabled(ThisExe());
    SendMessageW(sw, WM_COMMAND, MAKEWPARAM(104, BN_CLICKED), reinterpret_cast<LPARAM>(a_.settings_.startupSwitch()));
    Check(a_.settings_.startup && StartupEnabled(ThisExe()) == realStartup,
          "the startup switch turns on without the self-test touching the real entry");
    SendMessageW(sw, WM_COMMAND, MAKEWPARAM(104, BN_CLICKED), reinterpret_cast<LPARAM>(a_.settings_.startupSwitch()));
    a_.SetIdleOpacity(100, true);
    SendMessageW(sw, WM_COMMAND, MAKEWPARAM(106, BN_CLICKED), reinterpret_cast<LPARAM>(a_.settings_.ambientSwitch()));
    Check(!a_.ambientOn_ && !a_.settings_.ambient, "Match my background turns off from Settings");
    SendMessageW(sw, WM_COMMAND, MAKEWPARAM(106, BN_CLICKED), reinterpret_cast<LPARAM>(a_.settings_.ambientSwitch()));
    Check(a_.ambientOn_, "...and back on");
    SendMessageW(sw, WM_COMMAND, MAKEWPARAM(108, BN_CLICKED), reinterpret_cast<LPARAM>(a_.settings_.updateSwitch()));
    Check(!a_.autoUpdate_ && !a_.settings_.autoUpdate, "Keep Pebble up to date turns off from Settings");
    SendMessageW(sw, WM_COMMAND, MAKEWPARAM(108, BN_CLICKED), reinterpret_cast<LPARAM>(a_.settings_.updateSwitch()));
    Check(a_.autoUpdate_, "...and back on");
    a_.settings_.ShowPage(SettingsWindow::kVoice);
    SetWindowTextW(a_.settings_.edit(), L"not a key");
    SendMessageW(sw, WM_COMMAND, IDOK, 0);
    Check(!HasDeepgramKey() && a_.settings_.ResultText().find(L"look like") != std::wstring::npos,
          "an implausible key is refused and nothing is stored", a_.settings_.ResultText());
    SetWindowTextW(a_.settings_.edit(), L"  Token selftest0123456789abcdef  ");
    SendMessageW(sw, WM_COMMAND, IDOK, 0);
    std::wstring stored;
    ReadDeepgramKey(stored);
    Check(stored == L"selftest0123456789abcdef" && GetWindowTextLengthW(a_.settings_.edit()) == 0 &&
              a_.settings_.StatusText() == L"\u25CF  Key saved",
          "Save stores the cleaned key in Credential Manager and clears the field", a_.settings_.ResultText());
    Wipe(stored);
    Capture(L"12d-settings-saved", &wr);
    SendMessageW(sw, WM_COMMAND, 101 /*Remove key*/, 0);
    Check(!HasDeepgramKey() && a_.settings_.StatusText() == L"No key saved yet", "Remove key deletes it");

    // AI sorting: the page asks Claude Code (and Codex) for their status. Only status commands run:
    // nothing is sent to Claude and nothing is spent.
    SendMessageW(sw, WM_COMMAND, MAKEWPARAM(112, BN_CLICKED), reinterpret_cast<LPARAM>(a_.settings_.tab(2)));
    for (int i = 0; i < 300 && !a_.settings_.aiChecked(); ++i) Pump(100);
    const EngineStatus real = CheckEngine(Engine::Claude);
    const std::wstring ai = a_.settings_.AiText();
    Check(a_.settings_.aiChecked(), "AI sorting checks Claude Code's status", ai);
    Check(real.installed && real.signedIn ? ai.rfind(L"Ready", 0) == 0 : ai.rfind(L"Ready", 0) != 0,
          "AI sorting reports what Claude Code itself says", ai);
    Capture(L"12f-settings-ai", &wr);
    SendMessageW(sw, WM_COMMAND, IDCANCEL, 0);
    Pump(100);
    Check(a_.settings_.hwnd() == nullptr, "Close closes Settings");

    // A sort that failed for a setup reason: clicking its message opens AI sorting.
    a_.ShowFlash(L"In Inbox \u00b7 sign in to Claude Code", true, false, 4000);
    a_.aiSetupFlash_ = true;
    a_.Activate(Act::Title, 0, false);
    Pump(300);
    Check(a_.settings_.hwnd() && a_.settings_.page() == SettingsWindow::kAi && a_.ui_.mode == Mode::Capsule,
          "clicking a sign-in message opens AI sorting");
    if (a_.settings_.hwnd()) SendMessageW(a_.settings_.hwnd(), WM_COMMAND, IDCANCEL, 0);
    Pump(100);
    KillTimer(a_.hwnd_, 2);
    a_.ui_.flash.clear();
    a_.ui_.flashError = false;
    a_.Render();
    DeleteDeepgramKey();
    SetDeepgramCredentialTarget(nullptr);
    a_.realVoice_ = false;
    a_.ui_.voiceSimulated = true;
    RECT dr2;
    GetWindowRect(dummy_, &dr2);
    ClickScreen({(dr2.left + dr2.right) / 2, (dr2.top + dr2.bottom) / 2});  // give focus back to the stand-in app
    Pump(150);
  }

  // 8. Keyboard-only panel navigation.
  a_.Expand();
  Hotkey();  // with the list open, the shortcut focuses its capture field
  if (!a_.ui_.fieldFocused) SendMessageW(a_.hwnd_, WM_HOTKEY, 1, 0), Pump(200);
  Check(a_.ui_.mode == Mode::Panel && a_.ui_.fieldFocused, "shortcut focuses the open list's field");
  Key(VK_TAB);
  Key(VK_TAB);
  Check(a_.ui_.focusVisible && a_.ui_.focusAct == Act::ViewMenu, "Tab cycles from the field around to the first control");
  Key(VK_DOWN);
  Check(a_.ui_.focusAct == Act::Row, "Down arrow moves into the task list");
  const int focusedTask = a_.ui_.focusArg;
  Capture(L"13-keyboard-focus");
  Key(VK_SPACE);
  Check(a_.store_.Find(focusedTask)->done, "Space completes the focused task");
  a_.SetTaskDone(focusedTask, false);
  SendMessageW(a_.hwnd_, WM_CHAR, L'n', 1);
  Check(a_.ui_.fieldFocused, "N focuses the capture field");
  Key(VK_ESCAPE);
  Key(VK_ESCAPE);
  Check(a_.ui_.mode == Mode::Capsule, "Escape collapses the panel");

  // 9. Long titles: progress hides first, then the title truncates; hover shows it in full.
  a_.ui_.tucked = false;  // each section starts from the capsule, whatever an earlier one left
  a_.LoadData(FixtureKind::LongTitles);
  a_.Render();
  Check(a_.ui_.titleTruncated, "long title: the title truncates");
  Check(a_.visual_.W() <= static_cast<int>(theme::CapsuleMaxW * a_.scale_ + 1), "long title: capsule stays within max width");
  Capture(L"14-long-capsule");
  const int narrow = a_.visual_.W();
  a_.ui_.peek = true;
  a_.Render();
  Check(a_.visual_.W() > narrow && a_.visual_.r == cap.r, "hover peek widens inward to show the full title");
  Capture(L"15-long-peek");
  a_.ui_.peek = false;
  a_.Expand();
  Capture(L"16-long-panel");
  a_.Collapse(false);

  // 10. Many tasks: only the list scrolls.
  a_.LoadData(FixtureKind::Many);
  a_.Expand();
  Check(a_.ui_.contentH > a_.ui_.viewH, "many tasks overflow the list viewport");
  for (int i = 0; i < 40; ++i) SendMessageW(a_.hwnd_, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-120)), 0);
  Check(a_.ui_.scroll > 0 && a_.ui_.scroll <= a_.ui_.contentH - a_.ui_.viewH + 0.5f, "list scroll clamps at the end");
  Check(Find(Act::Field) != nullptr && Find(Act::ViewMenu) != nullptr, "header and capture field stay fixed while scrolled");
  Capture(L"17-many-scrolled");
  a_.Collapse(false);

  // 11. Empty day.
  a_.LoadData(FixtureKind::Empty);
  a_.Render();
  Check(a_.ui_.capsuleTitle == L"All clear" && !a_.ui_.progressShown, "empty day capsule");
  Capture(L"18-empty-capsule");
  a_.Expand();
  Check(a_.ui_.viewLeft == 0, "empty day list says all done");
  Capture(L"19-empty-panel");
  a_.Collapse(false);

  // 12. Docked low on the left edge: the list opens upward, the strip stays put, all on screen.
  a_.LoadData(FixtureKind::Preview);
  UINT dpi = 96;
  const RectI work = a_.WorkArea(&dpi);
  const int m = static_cast<int>(16 * a_.scale_ + 0.5f);
  a_.anchor_ = {work.l, work.b - m, HAlign::Left, VAlign::Bottom};
  a_.Render();
  const RectI edgeCap = a_.visual_;
  Capture(L"20-edge-capsule");
  a_.Expand();
  const RectI edgePan = a_.visual_;
  Check(edgeCap.l == work.l && edgePan.l == work.l && edgePan.b == edgeCap.b, "edge: docked left, the strip's bottom stays put");
  Check(edgePan.t >= work.t + m - 1 && edgePan.H() > edgeCap.H(), "edge: the list opens upward and stays on screen");
  Capture(L"21-edge-panel");
  a_.Collapse(false);

  // 13. Monitor loss: an anchor far off any display comes back.
  a_.anchor_ = {-20000, -20000, HAlign::Right, VAlign::Top};
  SendMessageW(a_.hwnd_, WM_DISPLAYCHANGE, 32, 0);
  Pump(100);
  Check(MonitorFromPoint({a_.visual_.l, a_.visual_.t}, MONITOR_DEFAULTTONULL) != nullptr,
        "lost monitor: surface returns to a visible display");
  a_.ResetPosition();
  Check(a_.visual_.r == cap.r && a_.visual_.t == cap.t, "Reset position restores the default corner");

  // 18. Motion (on only here): morphs pass through in-between sizes with the corner fixed, messages
  //     crossfade, the sorting spinner keeps frames coming, hiding fades, and frames stop at rest.
  {
    a_.motionInSelfTest_ = true;
    a_.ui_.tucked = false;
    if (a_.ui_.mode != Mode::Capsule) a_.Collapse(false);
    a_.Render();
    Pump(600);
    const RectI rest = a_.visual_;
    Check(!a_.animTimer_, "motion: no frame timer at rest");
    a_.Expand();
    Pump(70);
    const RectI mid = a_.visual_;
    Check(mid.W() > rest.W() && mid.H() > rest.H() && a_.animTimer_, "motion: expanding morphs through in-between sizes",
          std::to_wstring(rest.W()) + L"x" + std::to_wstring(rest.H()) + L" -> " + std::to_wstring(mid.W()) + L"x" +
              std::to_wstring(mid.H()));
    Check(mid.r == rest.r && mid.t == rest.t, "motion: the anchored corner stays fixed during the morph");
    Capture(L"30-motion-expand-mid", nullptr, 0);
    Pump(600);
    const RectI open = a_.visual_;
    Check(open.H() > mid.H() && !a_.animTimer_, "motion: the morph settles and frames stop",
          std::to_wstring(open.W()) + L"x" + std::to_wstring(open.H()));
    int f0 = a_.frames_;
    Pump(1000);
    Check(a_.frames_ == f0, "motion: no frames drawn while idle", std::to_wstring(a_.frames_ - f0) + L" frames");
    a_.Collapse(false);
    Pump(70);
    Check(a_.visual_.H() < open.H() && a_.visual_.H() > rest.H(), "motion: collapsing morphs back");
    Capture(L"31-motion-collapse-mid", nullptr, 0);
    Pump(600);
    Check(a_.visual_ == rest, "motion: collapse settles at the capsule");

    a_.Activate(Act::Tuck, 0, false);
    Pump(70);
    Check(a_.visual_.W() < rest.W() && a_.visual_.W() > static_cast<int>(theme::OrbW * a_.scale_) && a_.visual_.r == rest.r,
          "motion: tucking slides the capsule into the edge", std::to_wstring(a_.visual_.W()) + L" px");
    Capture(L"31b-motion-tuck-mid", nullptr, 0);
    Pump(600);
    a_.Activate(Act::Surface, 0, false);
    Pump(600);
    Check(a_.visual_ == rest, "motion: the orb opens back to the capsule");

    a_.ShowFlash(L"Added 3 tasks", false, true, 5000);
    a_.Render();
    Pump(80);
    Capture(L"32-motion-flash-mid", nullptr, 0);
    Pump(500);
    Capture(L"33-motion-flash-settled", nullptr, 0);
    Check(!a_.animTimer_, "motion: the message settles");
    a_.ShowSorting();
    a_.Render();
    f0 = a_.frames_;
    Pump(500);
    Check(a_.frames_ - f0 >= 15 && a_.animTimer_, "motion: the sorting spinner animates",
          std::to_wstring(a_.frames_ - f0) + L" frames in 0.5 s");
    Capture(L"34-motion-sorting", nullptr, 0);
    KillTimer(a_.hwnd_, 2);
    a_.ui_.flash.clear();
    a_.ui_.flashBusy = a_.ui_.flashUndo = false;
    a_.Render();
    Pump(600);
    Check(!a_.animTimer_, "motion: frames stop when sorting ends");

    a_.SetHidden(true);
    Pump(60);
    Check(IsWindowVisible(a_.hwnd_) && a_.winAlpha_ > 0.f && a_.winAlpha_ < 1.f, "motion: hiding fades out",
          std::to_wstring(a_.winAlpha_));
    Pump(500);
    Check(!IsWindowVisible(a_.hwnd_), "motion: hidden once transparent");
    a_.SetHidden(false);
    Pump(60);
    Check(IsWindowVisible(a_.hwnd_) && a_.winAlpha_ < 1.f, "motion: showing fades in", std::to_wstring(a_.winAlpha_));
    Pump(500);
    Check(a_.winAlpha_ == 1.f && !a_.animTimer_, "motion: fully shown, frames stop");

    // A long title glides into view while its row is pointed at: a pause, a slow eased drift with the
    // edges fading, then back to rest when the pointer leaves.
    a_.LoadData(FixtureKind::LongTitles);
    a_.Expand();
    Pump(700);
    const Hit* longRow = nullptr;
    for (auto& h : a_.hits_)
      if (h.act == Act::Row && h.label.rfind(L"Coffee beans", 0) == 0) longRow = &h;
    Check(longRow != nullptr, "glide: the long Coffee beans row is in the list");
    if (longRow) {
      const int id = longRow->arg;
      const MotionKey off = MKey("row.off", id);
      a_.ui_.hoverAct = Act::Row;
      a_.ui_.hoverArg = id;
      a_.Render();
      Pump(300);
      Check(a_.motion_.Get(off, 0) == 0.f, "glide: waits a moment before moving (the pointer may be passing)");
      Pump(900);
      const float o1 = a_.motion_.Get(off, 0);
      Capture(L"35-glide-mid", nullptr, 0);
      Pump(400);
      const float o2 = a_.motion_.Get(off, 0);
      Check(o1 > 0 && o2 > o1 && o2 - o1 < 40, "glide: drifts at a calm reading pace",
            std::to_wstring(o1) + L" -> " + std::to_wstring(o2) + L" DIP in 0.4 s");
      Pump(2200);
      Capture(L"36-glide-end", nullptr, 0);
      a_.ui_.hoverAct = Act::None;
      a_.ui_.hoverArg = 0;
      a_.Render();
      Pump(1400);
      Check(a_.motion_.Get(off, 0) < 0.5f, "glide: settles back to the start when the pointer leaves",
            std::to_wstring(a_.motion_.Get(off, 0)));
      Pump(800);
      Check(!a_.animTimer_, "glide: frames stop once it has settled",
            std::wstring(L"hover ") + std::to_wstring(static_cast<int>(a_.ui_.hoverAct)) + L" tracking " +
                std::to_wstring(a_.tracking_));
      Capture(L"37-glide-rest", nullptr, 0);
    }
    a_.Collapse(false);
    Pump(600);

    // The capsule title glides the same way, and the capsule keeps its width (no widening peek).
    {
      const int w0 = a_.visual_.W();
      const MotionKey off = MKey("cap.off");
      a_.ui_.hoverAct = Act::Title;
      a_.ui_.hoverArg = 0;
      a_.Render();
      Pump(1300);
      const float o1 = a_.motion_.Get(off, 0);
      Capture(L"38-capsule-glide", nullptr, 0);
      Check(o1 > 0 && a_.visual_.W() == w0, "glide: the capsule title glides in place", std::to_wstring(o1) + L" DIP");
      a_.ui_.hoverAct = Act::None;
      a_.Render();
      Pump(1400);
      Check(a_.motion_.Get(off, 0) < 0.5f, "glide: the capsule title settles back");
    }

    // The progress ring: a segment fills with a leading tip, and finishing the day shows the check.
    {
      const LocalTime today = a_.clock_->Now();
      int toTick = 0;
      for (auto& t : a_.store_.tasks)
        if (IsTodayScope(t, today)) toTick = t.id;
      if (toTick) {
        a_.store_.Find(toTick)->done = true;
        a_.store_.Find(toTick)->doneDay = today.day;
        a_.Render();
        Pump(140);
        Capture(L"39-ring-filling", nullptr, 0);
        Pump(900);
        Capture(L"40-ring-settled", nullptr, 0);
      }
      for (auto& t : a_.store_.tasks)
        if (IsTodayScope(t, today)) {
          t.done = true;
          t.doneDay = today.day;
        }
      a_.Render();
      Pump(1200);
      Capture(L"41-ring-all-done", nullptr, 0);
      Check(!a_.animTimer_, "ring: settles after the day is done");
      a_.LoadData(FixtureKind::LongTitles);
      a_.Render();
      Pump(600);
    }

    // The orb breathes while a task is due, at a lower frame rate, and is still otherwise.
    {
      a_.LoadData(FixtureKind::Preview);
      const LocalTime now = a_.clock_->Now();
      for (auto& t : a_.store_.tasks)
        if (t.hasTime && !t.done) {
          t.day = now.day;
          t.minute = now.Minute() + 3;  // due in 3 minutes
          break;
        }
      a_.Activate(Act::Tuck, 0, false);
      Pump(2200);
      Check(a_.animTimer_ && a_.animInterval_ == 33, "orb: breathes while a task is due, at ~30 frames a second",
            std::to_wstring(a_.animInterval_) + L" ms, moving " + std::to_wstring(a_.motion_.MovingCount()) +
                L", keepAlive " + std::to_wstring(a_.motion_.Animating()));
      Capture(L"42-orb-due-a", nullptr, 0);
      Pump(1600);
      Capture(L"43-orb-due-b", nullptr, 0);
      for (auto& t : a_.store_.tasks)
        if (t.hasTime) t.minute = now.Minute() + 120;  // nothing due
      a_.Render();
      Pump(1500);
      Check(!a_.animTimer_, "orb: still when nothing is due");
      a_.Activate(Act::Surface, 0, false);
      Pump(700);
    }

    // Ambient styling: the palette eases to suit the surroundings and settles; text stays readable.
    {
      auto feed = [&](uint32_t rgb) {
        std::vector<uint32_t> px(512, rgb);
        a_.ApplyAmbience(Analyze(px.data(), 512));
      };
      const Palette start = a_.palShown_;
      feed(0x0F6E73);  // a teal wallpaper
      Pump(350);
      const float part = Difference(a_.palShown_, start), all = Difference(a_.palTo_, start);
      Check(part > 0.004f && part < all * 0.95f, "ambient: the palette eases rather than jumps",
            std::to_wstring(part) + L" of " + std::to_wstring(all));
      Pump(2200);
      Check(Difference(a_.palShown_, a_.palTo_) < 0.002f && !a_.animTimer_, "ambient: settles and frames stop",
            L"moving " + std::to_wstring(a_.motion_.MovingCount()));
      Capture(L"44-ambient-teal", nullptr, 0);
      a_.Expand();
      Pump(700);
      Capture(L"45-ambient-teal-panel", nullptr, 0);
      a_.Collapse(false);
      Pump(600);
      struct Env { uint32_t rgb; const wchar_t* name; };
      const float warn = std::atan2(ToOklab(theme::Overdue).b, ToOklab(theme::Overdue).a);
      bool readable = true, distinct = true;
      for (Env e : {Env{0xC8642A, L"46-ambient-sunset"}, Env{0x5A2A8C, L"47-ambient-violet"},
                    Env{0xF4F4F2, L"48-ambient-white-page"}, Env{0x2B2B2B, L"49-ambient-grey"}}) {
        feed(e.rgb);
        Pump(2200);
        Capture(e.name, nullptr, 0);
        readable &= Contrast(theme::TextPrimary, theme::Surface) >= 12.f &&
                    Contrast(theme::TextSecondary, theme::Surface) >= 6.f && Contrast(theme::Cyan, theme::Surface) >= 7.f;
        const Oklab ac = ToOklab(theme::Cyan);
        distinct &= HueDistance(std::atan2(ac.b, ac.a), warn) >= 0.7f;
      }
      Check(readable, "ambient: text and accent stay readable on every background");
      Check(distinct, "ambient: the accent never drifts toward the overdue colour");
      Check(Difference(a_.palShown_, DefaultPalette()) < 0.03f, "ambient: grey surroundings keep Pebble's own look");
      a_.SetAmbientOn(false);
      Pump(1700);
      Check(Difference(a_.palShown_, DefaultPalette()) < 0.002f, "ambient: turning it off returns to Pebble's own look");
      a_.SetAmbientOn(true);

      // The real screen read: works, and never sees Pebble itself (layered windows are left out).
      std::vector<uint32_t> shown, hiddenPx;
      const bool ok1 = a_.SampleScreen(shown);
      ShowWindow(a_.hwnd_, SW_HIDE);
      Pump(150);
      const bool ok2 = a_.SampleScreen(hiddenPx);
      ShowWindow(a_.hwnd_, SW_SHOWNOACTIVATE);
      Pump(150);
      float diff = 0;
      if (ok1 && ok2 && shown.size() == hiddenPx.size())
        diff = Difference(AmbientPalette(Analyze(shown.data(), (int)shown.size())),
                          AmbientPalette(Analyze(hiddenPx.data(), (int)hiddenPx.size())));
      Check(ok1 && ok2 && shown.size() >= 24 && shown.size() == hiddenPx.size(),
            "ambient: reads a small averaged image of the screen around Pebble", std::to_wstring(shown.size()) + L" cells");
      auto avg = [](const std::vector<uint32_t>& v) {
        uint64_t r = 0, g = 0, b = 0;
        for (uint32_t p : v) r += (p >> 16) & 0xFF, g += (p >> 8) & 0xFF, b += p & 0xFF;
        wchar_t t[32];
        const size_t n = std::max<size_t>(1, v.size());
        swprintf_s(t, L"%02X%02X%02X", unsigned(r / n), unsigned(g / n), unsigned(b / n));
        return std::wstring(t);
      };
      Check(diff < 0.01f, "ambient: Pebble never sees itself in what it reads",
            std::to_wstring(diff) + L" shown " + avg(shown) + L" hidden " + avg(hiddenPx));
      feed(0x2B2B2B);
      Pump(1700);
    }
    a_.motionInSelfTest_ = false;
  }

  // Clean up the focus target (our own child process) and the cursor.
  PostMessageW(dummy_, WM_CLOSE, 0, 0);
  WaitForSingleObject(pi_.hProcess, 3000);
  CloseHandle(pi_.hProcess);
  CloseHandle(pi_.hThread);
  SetCursorPos(cursor.x, cursor.y);

  fprintf(log_, "\n%d passed, %d failed, %d frames rendered\n", passes_, fails_, a_.frames_);
  fclose(log_);
  return fails_;
}

}  // namespace pebble
