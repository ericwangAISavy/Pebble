#include "Tasks.h"

#include <algorithm>
#include <cwctype>
#include <climits>
#include <map>
#include <vector>

#include "Format.h"

namespace pebble {

Store::Store() { Clear(); }

void Store::Clear() {
  categories.clear();
  tasks.clear();
  nextId_ = 1;
  nextCategory_ = 1;
  nextOrder_ = 1;
  categories.push_back({kInboxId, L"Inbox", 0x9CA3B8});
}

int Store::AddCategory(const std::wstring& name, uint32_t color) {
  const int id = nextCategory_++;
  categories.push_back({id, name, color});
  return id;
}

Task& Store::Add(const std::wstring& title, int category) {
  Task t;
  t.id = nextId_++;
  t.title = title;
  t.category = CategoryById(category) ? category : kInboxId;
  t.order = nextOrder_++;
  tasks.push_back(t);
  return tasks.back();
}

Task* Store::Find(int id) {
  for (auto& t : tasks)
    if (t.id == id) return &t;
  return nullptr;
}

const Task* Store::Find(int id) const {
  for (auto& t : tasks)
    if (t.id == id) return &t;
  return nullptr;
}

const Category* Store::CategoryById(int id) const {
  for (auto& c : categories)
    if (c.id == id) return &c;
  return nullptr;
}

static std::wstring Lower(std::wstring s) {
  for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
  return s;
}

int Store::MatchCategory(const std::wstring& token) const {
  const std::wstring t = Lower(token);
  if (t.empty()) return -1;
  for (auto& c : categories)
    if (Lower(c.name) == t) return c.id;
  if (t.size() >= 2)
    for (auto& c : categories)
      if (Lower(c.name).rfind(t, 0) == 0) return c.id;
  return -1;
}

void Store::Remove(int id) {
  tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [id](const Task& t) { return t.id == id; }), tasks.end());
}

void Store::Roll(int64_t today) {
  for (auto& t : tasks) RollRepeat(t, today);
}

void Store::SetDone(int id, bool done, int64_t today) {
  if (Task* t = Find(id)) {
    t->done = done;
    t->doneDay = done ? today : 0;
  }
}

void Store::Assign(std::vector<Category> cats, std::vector<Task> list) {
  categories = std::move(cats);
  tasks = std::move(list);
  if (!CategoryById(kInboxId)) categories.insert(categories.begin(), {kInboxId, L"Inbox", 0x9CA3B8});
  nextId_ = nextCategory_ = nextOrder_ = 1;
  for (auto& c : categories) nextCategory_ = std::max(nextCategory_, c.id + 1);
  for (auto& t : tasks) {
    nextId_ = std::max(nextId_, t.id + 1);
    nextOrder_ = std::max(nextOrder_, t.order + 1);
  }
}

Task& Store::Put(const Task& t) {
  tasks.push_back(t);
  nextId_ = std::max(nextId_, t.id + 1);
  nextOrder_ = std::max(nextOrder_, t.order + 1);
  return tasks.back();
}

static int WeekdayMon0(int64_t day) { return static_cast<int>(((day + 3) % 7 + 7) % 7); }  // Monday = 0

bool RepeatsOn(int repeat, int64_t day) { return (repeat >> WeekdayMon0(day)) & 1; }

void RollRepeat(Task& t, int64_t today) {
  t.repeat &= kEveryDay;
  if (!t.repeat) return;
  if (t.done && t.doneDay != today) t.done = false, t.doneDay = 0;
  int64_t day = std::max({today, t.hasDay ? t.day : 0, t.hasDue ? t.dueDay : 0});
  while (!RepeatsOn(t.repeat, day)) ++day;
  if (!t.hasDay && !t.hasDue) t.hasDay = true;  // it always has a day to come back on
  if (t.hasDay) t.day = day;
  if (t.hasDue) t.dueDay = day;
  t.hasStart = false, t.startDay = 0;  // each day stands alone: no longer period
}

std::wstring RepeatLabel(int repeat) {
  static const wchar_t* const full[] = {L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday", L"Sunday"};
  if (repeat == kEveryDay) return L"Every day";
  if (repeat == kWeekdays) return L"Weekdays";
  if (repeat == kWeekends) return L"Weekends";
  std::wstring s;
  int n = 0, last = 0;
  for (int i = 0; i < 7; ++i)
    if (repeat >> i & 1) s += (n++ ? L", " : L"") + std::wstring(full[i], 3), last = i;
  return n == 1 ? std::wstring(L"Every ") + full[last] : s;
}

int64_t DueAt(const Task& t) { return t.dueDay * 1440 + (t.hasDueTime ? t.dueMinute : 1439); }
int64_t NowAt(const LocalTime& now) { return now.day * 1440 + now.Minute(); }

bool IsPastDue(const Task& t, const LocalTime& now) { return !t.done && t.hasDue && DueAt(t) < NowAt(now); }

int64_t PeriodStartDay(const Task& t) {
  if (t.hasStart) return t.startDay;
  return t.createdDay ? std::min(t.createdDay, t.hasDue ? t.dueDay : t.createdDay) : (t.hasDue ? t.dueDay : 0);
}

// The minute Auto urgency begins, for a task with a deadline.
static int64_t UrgentAt(const Task& t) {
  if (t.repeat) return t.hasDueTime ? DueAt(t) - kSoonMinutes : t.dueDay * 1440;
  const int64_t span = std::max<int64_t>(0, t.dueDay - PeriodStartDay(t));
  const int64_t lead = std::clamp<int64_t>((span + 3) / 4, 1, 3);  // a quarter of the period, 1..3 days
  // Short and with a time: it presses near that time, not from the evening before.
  if (lead == 1 && t.hasDueTime) return DueAt(t) - kSoonMinutes;
  return (t.dueDay - lead) * 1440;
}

int64_t UrgentFromDay(const Task& t) {
  if (!t.hasDue || t.urgency != kUrgencyAuto) return 0;
  return UrgentAt(t) / 1440;
}

bool TimeIsNear(const Task& t, const LocalTime& now) {
  if (t.done) return false;
  const int64_t soon = NowAt(now) + kSoonMinutes;
  return (t.hasDue && t.hasDueTime && DueAt(t) <= soon) || (t.hasDay && t.hasTime && t.day * 1440 + t.minute <= soon);
}

bool IsUrgent(const Task& t, const LocalTime& now) {
  if (t.done) return false;
  if (t.urgency == kUrgent) return true;
  if (t.urgency == kNotUrgent || !t.hasDue) return false;
  return NowAt(now) >= UrgentAt(t);
}

int Rank(const Task& t, const LocalTime& now) {
  if (IsPastDue(t, now)) return 1;
  // A planned time coming up presses as much as a deadline does, whatever the priority.
  const bool near = t.urgency != kNotUrgent && TimeIsNear(t, now);
  const bool urgent = near || IsUrgent(t, now);
  switch (t.priority) {
    case kHigh: return urgent ? 2 : 4;
    case kLow: return near ? 3 : urgent ? 5 : 7;
    default: return urgent ? 3 : 6;
  }
}

bool RankBefore(const Task& a, const Task& b, const LocalTime& now) {
  const int ra = Rank(a, now), rb = Rank(b, now);
  if (ra != rb) return ra < rb;
  // Within a rank, whatever comes up first (its deadline or its planned time), then manual order.
  const auto next = [](const Task& t) {
    int64_t m = t.hasDue ? DueAt(t) : INT64_MAX;
    if (t.hasDay) m = std::min<int64_t>(m, t.day * 1440 + (t.hasTime ? t.minute : 1439));
    return m;
  };
  const int64_t na = next(a), nb = next(b);
  if (na != nb) return na < nb;
  return a.order < b.order;
}

float PeriodProgress(const Task& t, const LocalTime& now) {
  // Only while the period is running: once it's due today or overdue, the chip says it all.
  if (!t.hasDue || t.done || t.repeat || t.dueDay <= now.day) return -1.f;
  const int64_t from = PeriodStartDay(t) * 1440, to = DueAt(t);
  if (to - from < 2 * 1440 || NowAt(now) < from) return -1.f;  // too short, or not started, to show
  return std::clamp(static_cast<float>(NowAt(now) - from) / static_cast<float>(to - from), 0.f, 1.f);
}

std::wstring DeadlineLabel(const Task& t, const LocalTime& now) {
  if (!t.hasDue) return {};
  const int64_t days = t.dueDay - now.day;
  if (IsPastDue(t, now) && !t.done) {
    if (days < 0) return L"Overdue " + std::to_wstring(-days) + (days == -1 ? L" day" : L" days");
    return L"Overdue since " + FormatClock(t.dueMinute);
  }
  if (days == 0) return t.hasDueTime ? L"Due " + FormatClock(t.dueMinute) : L"Due today";
  if (days == 1) return L"Due tomorrow";
  if (!t.done && IsUrgent(t, now) && days <= 3) return std::to_wstring(days) + L" days left";
  if (days < 7) return L"Due " + FormatDate(t.dueDay, L"ddd");
  return L"Due " + FormatDate(t.dueDay, L"MMM d");
}

std::wstring UrgencyReason(const Task& t, const LocalTime& now) {
  if (t.urgency == kUrgent) return L"Marked urgent";
  if (t.urgency == kNotUrgent) return L"Marked not urgent";
  if (!t.hasDue) return L"No deadline, so never urgent on its own";
  if (IsPastDue(t, now)) return L"Urgent: past its deadline";
  const int64_t from = UrgentFromDay(t);
  if (NowAt(now) >= UrgentAt(t)) {
    if (t.dueDay <= now.day) return L"Urgent: due today";
    const int64_t left = t.dueDay - now.day;
    return L"Urgent: " + std::to_wstring(left) + (left == 1 ? L" day left" : L" days left");
  }
  if (from <= now.day) return L"Becomes urgent at " + FormatClock(static_cast<int>(UrgentAt(t) % 1440));
  return L"Becomes urgent " + (from == now.day + 1 ? std::wstring(L"tomorrow") : FormatDate(from, L"dddd"));
}

const Task* CapsuleTask(const Store& s, const LocalTime& now) {
  auto groups = BuildGroups(s, now, Tab::Today, 0, GroupBy::Priority);
  const Task* top = groups.empty() ? nullptr : groups.front().items.front();
  const Task* up = UpNext(s, now);
  if (up && MinutesUntil(*up, now) <= 60) return up;  // something starting within the hour
  if (top && Lane(*top, now) == 0) return top;       // overdue, urgent, or put in Now by you
  return up ? up : top;
}

// Today: planned for today or earlier, due today or overdue, urgent, or inside an explicit period.
bool IsTodayScope(const Task& t, const LocalTime& now) {
  if (t.done) return false;
  if (t.repeat) return (t.hasDue ? t.dueDay : t.day) <= now.day;  // only on its own days
  if (t.hasDay && t.day <= now.day) return true;
  if (t.hasDue && t.dueDay <= now.day) return true;
  if (t.hasStart && t.startDay <= now.day) return true;
  return IsUrgent(t, now);
}

bool IsOverdue(const Task& t, const LocalTime& now) {
  if (t.done || !t.hasDay) return false;
  if (t.day < now.day) return true;
  return t.day == now.day && t.hasTime && t.minute * 60 <= now.sec;
}

const Task* UpNext(const Store& s, const LocalTime& now) {
  const Task* best = nullptr;
  for (auto& t : s.tasks) {
    if (t.done || !t.hasDay || !t.hasTime || t.day != now.day) continue;
    if (t.minute * 60 <= now.sec) continue;
    if (!best || t.minute < best->minute || (t.minute == best->minute && t.order < best->order)) best = &t;
  }
  return best;
}

// Today's ring: what is planned or due today (or earlier), plus whatever you finished today. A period
// task counts only on the day it is finished, so a two-week project doesn't fill every day's ring.
Progress DailyProgress(const Store& s, const LocalTime& now) {
  Progress p;
  for (auto& t : s.tasks) {
    if (t.done && t.doneDay == now.day) {
      ++p.done;
      ++p.total;
    } else if (!t.done && ((t.hasDay && t.day <= now.day) || (t.hasDue && t.dueDay <= now.day))) {
      ++p.total;
    }
  }
  return p;
}

int MinutesUntil(const Task& t, const LocalTime& now) {
  return static_cast<int>((t.day - now.day) * 1440) + t.minute - now.Minute();
}

int LitSegments(int minutes, int segments, int windowMinutes) {
  if (minutes <= 0) return 0;
  const int per = windowMinutes / segments;
  const int lit = (minutes + per - 1) / per;
  return std::min(lit, segments);
}

const wchar_t* const kLaneNames[3] = {L"Now", L"Next", L"Later"};

int AutoLane(const Task& t, const LocalTime& now) {
  const int r = Rank(t, now);
  return r <= 3 ? 0 : r <= 5 ? 1 : 2;
}

bool Placed(const Task& t, const LocalTime& now) { return t.place > 0 && AutoLane(t, now) >= t.placeLane; }

int Lane(const Task& t, const LocalTime& now) {
  return t.lane > 0 && Placed(t, now) ? t.lane - 1 : AutoLane(t, now);
}

// Your order first; then each task you haven't placed goes in just after the last one that outranks
// it, so new arrivals find a sensible spot without disturbing what you arranged.
template <class Before>
static void Arrange(std::vector<const Task*>& items, const LocalTime& now, Before before) {
  std::vector<const Task*> out, rest;
  for (auto* t : items) (Placed(*t, now) ? out : rest).push_back(t);
  std::stable_sort(out.begin(), out.end(), [](const Task* a, const Task* b) { return a->place < b->place; });
  std::stable_sort(rest.begin(), rest.end(), before);
  for (auto* t : rest) {
    size_t at = out.size();
    while (at > 0 && !before(out[at - 1], t)) --at;
    // Equals keep their stored order: go after them, not before.
    while (at < out.size() && !before(t, out[at]) && !before(out[at], t)) ++at;
    out.insert(out.begin() + at, t);
  }
  items = std::move(out);
}

static std::vector<Group> ByCategory(const Store& s, const std::vector<const Task*>& items, const LocalTime& now) {
  std::vector<Group> groups;
  for (auto& c : s.categories) {
    Group g{c.name, c.color, {}, c.id};
    for (auto* t : items)
      if (t->category == c.id) g.items.push_back(t);
    Arrange(g.items, now, [&](const Task* a, const Task* b) { return RankBefore(*a, *b, now); });
    if (!g.items.empty()) groups.push_back(std::move(g));
  }
  return groups;
}

static std::vector<Group> ByPriority(const std::vector<const Task*>& items, const LocalTime& now) {
  Group g[3];
  for (int i = 0; i < 3; ++i) g[i].title = kLaneNames[i], g[i].key = i;
  for (auto* t : items) g[Lane(*t, now)].items.push_back(t);
  for (auto& x : g) Arrange(x.items, now, [&](const Task* a, const Task* b) { return RankBefore(*a, *b, now); });
  std::vector<Group> out;
  for (auto& x : g)
    if (!x.items.empty()) out.push_back(std::move(x));
  return out;
}

// The day a task belongs to in Upcoming: its plan, else its deadline.
static bool UpcomingDay(const Task& t, const LocalTime& now, int64_t& day) {
  if (t.done || t.repeat || IsTodayScope(t, now)) return false;  // a daily task would fill every day here
  if (t.hasDay) day = t.day;
  else if (t.hasDue) day = t.dueDay;
  else return false;
  return day > now.day;
}

std::vector<Group> BuildGroups(const Store& s, const LocalTime& now, Tab tab, int excludeId, GroupBy by) {
  std::vector<const Task*> items;
  if (tab == Tab::Upcoming) {
    std::map<int64_t, std::vector<const Task*>> byDay;
    for (auto& t : s.tasks) {
      int64_t day = 0;
      if (t.id != excludeId && UpcomingDay(t, now, day)) byDay[day].push_back(&t);
    }
    std::vector<Group> groups;
    for (auto& [day, list] : byDay) {
      Arrange(list, now, [&](const Task* a, const Task* b) {
        const int am = a->hasDay && a->hasTime ? a->minute : 1440, bm = b->hasDay && b->hasTime ? b->minute : 1440;
        return am != bm ? am < bm : RankBefore(*a, *b, now);
      });
      groups.push_back({FormatDayLabel(day, now.day), 0, list, day});
    }
    return groups;
  }
  for (auto& t : s.tasks) {
    if (t.done || t.id == excludeId) continue;
    if (tab == Tab::Today && !IsTodayScope(t, now)) continue;
    items.push_back(&t);
  }
  return by == GroupBy::Priority ? ByPriority(items, now) : ByCategory(s, items, now);
}

static const Group* GroupOf(const std::vector<Group>& groups, int id, size_t* at) {
  for (auto& g : groups)
    for (size_t i = 0; i < g.items.size(); ++i)
      if (g.items[i]->id == id) {
        if (at) *at = i;
        return &g;
      }
  return nullptr;
}

std::vector<Task> PlanMove(const Store& s, const LocalTime& now, const RowMove& m) {
  const Task* live = s.Find(m.id);
  if (!live || live->done) return {};
  const auto groups = BuildGroups(s, now, m.tab, 0, m.by);
  const Group* from = GroupOf(groups, m.id, nullptr);
  if (from && from->key == m.group) {  // back where it was: nothing to save
    std::vector<int> ids;
    for (auto* t : from->items) ids.push_back(t->id);
    if (ids == m.order) return {};
  }
  Task moved = *live;
  if (m.tab == Tab::Upcoming) {
    if (!from || from->key != m.group) {
      moved.hasDay = true, moved.day = m.group;
      moved.setBy |= kSetWhen, moved.aiSet &= ~kSetWhen;
    }
  } else if (m.by == GroupBy::List) {
    if (moved.category != static_cast<int>(m.group)) {
      if (!s.CategoryById(static_cast<int>(m.group))) return {};
      moved.category = static_cast<int>(m.group);
      moved.setBy |= kSetCategory, moved.aiSet &= ~kSetCategory;
    }
  } else {
    if (m.group < 0 || m.group > 2) return {};
    moved.lane = m.group == AutoLane(moved, now) ? 0 : static_cast<int>(m.group) + 1;
  }
  if (m.tab == Tab::Upcoming || m.by == GroupBy::List)
    if (!Placed(*live, now)) moved.lane = 0;  // a placement that had let go doesn't come back
  moved.placeLane = AutoLane(moved, now);

  // Your whole order as it stands, without the moved task; then the group's tasks join it in the order
  // shown. Tasks elsewhere keep their order among themselves.
  std::vector<const Task*> seq;
  for (auto& t : s.tasks)
    if (t.id != m.id && Placed(t, now)) seq.push_back(&t);
  std::stable_sort(seq.begin(), seq.end(), [](const Task* a, const Task* b) { return a->place < b->place; });
  std::vector<int> ids;
  for (auto* t : seq) ids.push_back(t->id);
  auto find = [&](int id) { return std::find(ids.begin(), ids.end(), id); };
  std::vector<int> joined;
  int prev = 0;
  for (size_t i = 0; i < m.order.size(); ++i) {
    const int id = m.order[i];
    const Task* t = s.Find(id);
    if (!t || t->done) continue;
    if (find(id) == ids.end()) {
      // Anywhere between its neighbours here reads the same in this view, so it goes as near as it can
      // to where it was: the other views change no more than they must.
      const ptrdiff_t lo = prev ? find(prev) - ids.begin() + 1 : 0;
      auto next = ids.end();
      for (size_t k = i + 1; k < m.order.size() && next == ids.end(); ++k) next = find(m.order[k]);
      ptrdiff_t at = next - ids.begin();
      if (id == m.id && Placed(*live, now)) {
        const ptrdiff_t was = std::count_if(seq.begin(), seq.end(), [&](const Task* q) { return q->place < live->place; });
        at = std::clamp(was, lo, std::max(lo, at));
      } else if (prev) {
        at = lo;
      }
      ids.insert(ids.begin() + at, id);
      joined.push_back(id);
    }
    prev = id;
  }
  std::vector<Task> out;
  for (size_t i = 0; i < ids.size(); ++i) {
    const Task* was = s.Find(ids[i]);
    Task t = ids[i] == m.id ? moved : *was;
    if (t.id != m.id && std::find(joined.begin(), joined.end(), t.id) != joined.end())
      t.lane = 0, t.placeLane = AutoLane(t, now);
    t.place = static_cast<int>(i) + 1;
    if (t.id == m.id || t.place != was->place || t.lane != was->lane || t.placeLane != was->placeLane) out.push_back(t);
  }
  return out;
}

bool StepMove(const Store& s, const LocalTime& now, int id, int dir, RowMove& m) {
  auto groups = BuildGroups(s, now, m.tab, 0, m.by);
  if (m.tab != Tab::Upcoming && m.by == GroupBy::Priority) {  // empty lanes count: you can step into them
    std::vector<Group> all(3);
    for (int i = 0; i < 3; ++i) all[i].key = i;
    for (auto& g : groups) all[static_cast<size_t>(g.key)] = std::move(g);
    groups = std::move(all);
  }
  size_t at = 0;
  const Group* from = GroupOf(groups, id, &at);
  if (!from) return false;
  const Group* to = from;
  const bool leaves = dir < 0 ? at == 0 : at + 1 == from->items.size();
  if (leaves) {
    const ptrdiff_t gi = (from - groups.data()) + (dir < 0 ? -1 : 1);
    if (gi < 0 || gi >= static_cast<ptrdiff_t>(groups.size())) return false;
    to = &groups[gi];
  }
  m.id = id;
  m.group = to->key;
  m.order.clear();
  for (auto* t : to->items)
    if (t->id != id) m.order.push_back(t->id);
  const size_t pos = !leaves ? at + dir : dir < 0 ? m.order.size() : 0;
  m.order.insert(m.order.begin() + pos, id);
  return true;
}

void EditKeepsPlace(Task& next, const Task& before, const LocalTime& now) {
  if (next.priority == before.priority && next.urgency == before.urgency && next.hasDue == before.hasDue &&
      next.dueDay == before.dueDay && next.hasDueTime == before.hasDueTime && next.dueMinute == before.dueMinute)
    return;
  next.lane = 0;
  if (AutoLane(next, now) != Lane(before, now)) next.place = 0;
  next.placeLane = next.place ? AutoLane(next, now) : 0;
}

std::vector<const Task*> Completed(const Store& s, const LocalTime& now, Tab tab) {
  std::vector<const Task*> out;
  if (tab == Tab::Upcoming) return out;
  for (auto& t : s.tasks)
    if (t.done && (tab == Tab::All || t.doneDay == now.day)) out.push_back(&t);
  std::sort(out.begin(), out.end(), [](const Task* a, const Task* b) { return a->order < b->order; });
  return out;
}

std::wstring Trim(const std::wstring& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::iswspace(s[a])) ++a;
  while (b > a && std::iswspace(s[b - 1])) --b;
  return s.substr(a, b - a);
}

bool ReadDayWords(const std::wstring& raw, int64_t today, int64_t& day) {
  std::wstring w = Lower(Trim(raw));
  for (auto& c : w)
    if (c == L'-' || c == L'_') c = L' ';
  if (w == L"today" || w == L"tod" || w == L"tonight" || w == L"eod") return day = today, true;
  if (w == L"tomorrow" || w == L"tmr" || w == L"tmrw" || w == L"tom") return day = today + 1, true;
  const int wd = WeekdayMon0(today);
  if (w == L"this week" || w == L"week" || w == L"eow" || w == L"end of week" || w == L"weekend")
    return day = today + (6 - wd), true;
  if (w == L"next week") return day = today + (6 - wd) + 7, true;
  if (w == L"end of month" || w == L"eom" || w == L"month" || w == L"this month") {
    int y;
    unsigned m, d;
    CivilFromDays(today, y, m, d);
    day = (m == 12 ? DaysFromCivil(y + 1, 1, 1) : DaysFromCivil(y, m + 1, 1)) - 1;
    return true;
  }
  static const wchar_t* names[7][2] = {{L"monday", L"mon"},   {L"tuesday", L"tue"}, {L"wednesday", L"wed"},
                                       {L"thursday", L"thu"}, {L"friday", L"fri"},  {L"saturday", L"sat"},
                                       {L"sunday", L"sun"}};
  std::wstring name = w;
  bool next = false;
  if (name.rfind(L"next ", 0) == 0) name = name.substr(5), next = true;
  for (int i = 0; i < 7; ++i)
    if (name == names[i][0] || name == names[i][1] || (name.size() >= 3 && std::wstring(names[i][0]).rfind(name, 0) == 0 &&
                                                       name.size() <= wcslen(names[i][0]) && name != L"t" )) {
      int ahead = (i - wd + 7) % 7;
      if (next && ahead == 0) ahead = 7;
      return day = today + ahead, true;
    }
  // "in 3 days", "3d", "in 2 weeks"
  {
    size_t p = w.rfind(L"in ", 0) == 0 ? 3 : 0;
    int n = 0, digits = 0;
    while (p < w.size() && iswdigit(w[p]) && digits < 4) n = n * 10 + (w[p++] - L'0'), ++digits;
    if (digits) {
      std::wstring unit = Trim(w.substr(p));
      if (unit == L"d" || unit == L"day" || unit == L"days") return day = today + n, true;
      if (unit == L"w" || unit == L"week" || unit == L"weeks") return day = today + 7 * n, true;
    }
  }
  // "Dec 31", "December 31 2027", "Fri Dec 25" (a weekday in front is just read past).
  {
    static const wchar_t* months[] = {L"jan", L"feb", L"mar", L"apr", L"may", L"jun",
                                      L"jul", L"aug", L"sep", L"oct", L"nov", L"dec"};
    std::wstring rest = w;
    for (auto& c : rest)
      if (c == L',' || c == L'.') c = L' ';
    std::vector<std::wstring> tok;
    for (size_t i = 0; i < rest.size();) {
      while (i < rest.size() && std::iswspace(rest[i])) ++i;
      size_t j = i;
      while (j < rest.size() && !std::iswspace(rest[j])) ++j;
      if (j > i) tok.push_back(rest.substr(i, j - i));
      i = j;
    }
    size_t k = 0;
    if (tok.size() >= 3 || (tok.size() == 2 && !iswdigit(tok[1][0]) && iswalpha(tok[0][0]))) {
      // a leading weekday name is allowed: skip it if it is one
      for (int i = 0; i < 7; ++i)
        if (tok.size() > 2 && tok[0].size() >= 3 && std::wstring(names[i][0]).rfind(tok[0], 0) == 0) k = 1;
    }
    if (tok.size() >= k + 2 && tok.size() <= k + 3 && tok[k].size() >= 3) {
      int month = 0;
      for (int i = 0; i < 12; ++i)
        if (tok[k].rfind(months[i], 0) == 0) month = i + 1;
      int dd = 0, yy = 0;
      bool ok = month > 0 && !tok[k + 1].empty();
      for (wchar_t c : tok[k + 1]) ok = ok && iswdigit(c) && (dd = dd * 10 + (c - L'0')) <= 31;
      if (ok && tok.size() == k + 3)
        for (wchar_t c : tok[k + 2]) ok = ok && iswdigit(c) && (yy = yy * 10 + (c - L'0')) < 10000;
      if (ok && dd >= 1) {
        int y;
        unsigned m, d;
        CivilFromDays(today, y, m, d);
        const int year = yy ? (yy < 100 ? 2000 + yy : yy) : y;
        int64_t v = DaysFromCivil(year, month, dd);
        int y2;
        unsigned m2, d2;
        CivilFromDays(v, y2, m2, d2);
        if (static_cast<int>(m2) != month || static_cast<int>(d2) != dd) return false;
        if (!yy && v < today) v = DaysFromCivil(year + 1, month, dd);
        return day = v, true;
      }
    }
  }
  // "12/31" or "12/31/2027": this year, or next year when already past.
  {
    int part[3] = {0, 0, 0}, count = 0, digits = 0;
    bool ok = !w.empty();
    for (wchar_t c : w) {
      if (iswdigit(c)) {
        part[count] = part[count] * 10 + (c - L'0');
        if (++digits > 4) ok = false;
      } else if (c == L'/' && digits && count < 2) {
        ++count, digits = 0;
      } else {
        ok = false;
      }
    }
    if (ok && digits && count >= 1 && part[0] >= 1 && part[0] <= 12 && part[1] >= 1 && part[1] <= 31) {
      int y;
      unsigned m, d;
      CivilFromDays(today, y, m, d);
      int year = count == 2 ? (part[2] < 100 ? 2000 + part[2] : part[2]) : y;
      int64_t v = DaysFromCivil(year, part[0], part[1]);
      int yy;
      unsigned mm, dd;
      CivilFromDays(v, yy, mm, dd);
      if (static_cast<int>(mm) != part[0] || static_cast<int>(dd) != part[1]) return false;  // Feb 30
      if (count == 1 && v < today) v = DaysFromCivil(year + 1, part[0], part[1]);
      return day = v, true;
    }
  }
  return false;
}

// A time of day: "5pm", "5 pm", "5:30pm", "17:00", "9.30", "noon", "midnight". Returns false otherwise.
static bool ReadClock(const std::wstring& raw, int& minute) {
  std::wstring w;
  for (wchar_t c : Lower(raw))
    if (!std::iswspace(c)) w += c;
  if (w == L"noon" || w == L"midday") return minute = 12 * 60, true;
  if (w == L"midnight") return minute = 0, true;
  bool am = false, pm = false;
  if (w.size() > 2 && (w.compare(w.size() - 2, 2, L"am") == 0 || w.compare(w.size() - 2, 2, L"pm") == 0)) {
    pm = w[w.size() - 2] == L'p';
    am = !pm;
    w.resize(w.size() - 2);
  } else if (w.size() > 1 && (w.back() == L'a' || w.back() == L'p')) {
    pm = w.back() == L'p';
    am = !pm;
    w.pop_back();
  }
  int h = 0, m = 0, digits = 0;
  size_t i = 0;
  for (; i < w.size() && iswdigit(w[i]); ++i, ++digits) h = h * 10 + (w[i] - L'0');
  if (digits < 1 || digits > 2) return false;
  if (i < w.size()) {
    if (w[i] != L':' && w[i] != L'.') return false;
    int md = 0;
    for (++i; i < w.size() && iswdigit(w[i]); ++i, ++md) m = m * 10 + (w[i] - L'0');
    if (md != 2 || i != w.size() || m > 59) return false;
  } else if (!am && !pm) {
    return false;  // a bare number isn't a time
  }
  if (am || pm) {
    if (h < 1 || h > 12) return false;
    h = h % 12 + (pm ? 12 : 0);
  } else if (h > 23) {
    return false;
  }
  return minute = h * 60 + m, true;
}

bool ReadWhen(const std::wstring& raw, int64_t today, int64_t& day, bool& hasTime, int& minute) {
  std::wstring w = Trim(raw);
  hasTime = false;
  if (w.empty()) return false;
  // Try the last one or two words as a time ("5 pm"), the rest as the day.
  std::vector<size_t> starts;
  for (size_t i = 0; i < w.size(); ++i)
    if (!std::iswspace(w[i]) && (i == 0 || std::iswspace(w[i - 1]))) starts.push_back(i);
  const std::wstring lw = Lower(w);
  for (size_t back = 1; back <= 2 && back <= starts.size(); ++back) {
    const size_t at = starts[starts.size() - back];
    std::wstring timePart = w.substr(at), dayPart = Trim(w.substr(0, at));
    if (dayPart.size() >= 2 && (Lower(dayPart).compare(dayPart.size() - 2, 2, L"at") == 0) &&
        (dayPart.size() == 2 || std::iswspace(dayPart[dayPart.size() - 3])))
      dayPart = Trim(dayPart.substr(0, dayPart.size() - 2));  // "fri at 5pm"
    int m;
    if (!ReadClock(timePart, m)) continue;
    int64_t d = today;
    if (!dayPart.empty() && !ReadDayWords(dayPart, today, d)) continue;
    day = d, hasTime = true, minute = m;
    return true;
  }
  (void)lw;
  return ReadDayWords(w, today, day);
}

std::wstring WhenText(int64_t day, bool hasTime, int minute) {
  std::wstring s = FormatDate(day, L"ddd MMM d");
  if (hasTime) s += L" " + FormatClock(minute);
  return s;
}

// Takes "!high", "!!", "!urgent" and "^deadline" tags out of the text. Unknown tags stay as written.
static void ReadTags(std::wstring& text, int64_t today, ParsedCapture& p, std::vector<TagSpan>* spans = nullptr) {
  std::wstring out;
  size_t i = 0;
  const size_t n = text.size();
  while (i < n) {
    const bool start = i == 0 || std::iswspace(text[i - 1]);
    if (start && (text[i] == L'!' || text[i] == L'^')) {
      size_t j = i + 1;
      std::wstring arg;
      if (text[i] == L'^' && j < n && text[j] == L'"') {
        const size_t q = text.find(L'"', j + 1);
        if (q != std::wstring::npos) arg = text.substr(j + 1, q - j - 1), j = q + 1;
      } else {
        while (j < n && !std::iswspace(text[j])) ++j;
        arg = text.substr(i + 1, j - i - 1);
      }
      bool used = false;
      if (text[i] == L'!') {
        const std::wstring a = Lower(arg);
        TagKind kind = TagKind::Priority;
        if (a == L"!" || a == L"high" || a == L"h" || a == L"hi") p.priority = kHigh, used = true;
        else if (a == L"med" || a == L"medium" || a == L"m") p.priority = kMedium, used = true;
        else if (a == L"low" || a == L"l" || a == L"lo") p.priority = kLow, used = true;
        else if (a == L"urgent" || a == L"u" || a == L"asap") p.urgent = true, used = true, kind = TagKind::Urgent;
        if (used && spans) spans->push_back({i, j - i, kind});
      } else if (int64_t d = 0; today && ReadDayWords(arg, today, d)) {
        p.hasDue = true, p.dueDay = d, used = true;
        if (spans) spans->push_back({i, j - i, TagKind::Deadline});
      }
      if (used) {
        p.explicitTags = true;
        i = j;
        continue;
      }
    }
    out += text[i++];
  }
  std::wstring collapsed;  // "Review  PR" -> "Review PR" where a tag was taken out
  for (wchar_t c : out)
    if (!(std::iswspace(c) && !collapsed.empty() && std::iswspace(collapsed.back()))) collapsed += c;
  text = Trim(collapsed);
}

std::vector<TagSpan> FindTags(const Store& s, const std::wstring& text, int64_t today) {
  std::vector<TagSpan> spans;
  std::wstring copy = text;
  ParsedCapture p;
  ReadTags(copy, today, p, &spans);
  // The list tag counts only as the first word that isn't another tag, and only for a list that exists.
  size_t i = 0;
  while (i < text.size()) {
    while (i < text.size() && std::iswspace(text[i])) ++i;
    size_t j = i;
    while (j < text.size() && !std::iswspace(text[j])) ++j;
    if (i >= text.size()) break;
    const bool isTag = std::any_of(spans.begin(), spans.end(), [&](const TagSpan& t) { return t.start == i; });
    if (isTag) {
      for (auto& t : spans)
        if (t.start == i) j = t.start + t.length;
      i = j;
      continue;
    }
    if (text[i] == L'#' && j > i + 1 && s.MatchCategory(text.substr(i + 1, j - i - 1)) >= 0)
      spans.push_back({i, j - i, TagKind::List});
    break;
  }
  return spans;
}

// A weekday by name: "monday", "mondays", "mon", "tues"; -1 otherwise.
static int WeekdayNamed(std::wstring w) {
  static const wchar_t* const names[] = {L"monday", L"tuesday", L"wednesday", L"thursday", L"friday", L"saturday", L"sunday"};
  if (w.size() > 6 && w.back() == L's') w.pop_back();
  for (int i = 0; i < 7; ++i)
    if (w.size() >= 3 && std::wstring(names[i]).rfind(w, 0) == 0) return i;
  return -1;
}

// Takes "every day", "every weekday", "every Mon and Thu" or a closing "daily" out of the title, with the
// time that goes with it: "by 9am" is a deadline, "at 9am" a plan. Anything else stays as written.
static void ReadRepeat(ParsedCapture& p, int64_t today) {
  std::vector<std::wstring> raw, w;
  for (size_t i = 0; i < p.title.size();) {
    while (i < p.title.size() && std::iswspace(p.title[i])) ++i;
    size_t j = i;
    while (j < p.title.size() && !std::iswspace(p.title[j])) ++j;
    if (j > i) {
      raw.push_back(p.title.substr(i, j - i));
      std::wstring k = Lower(raw.back());
      while (!k.empty() && (k.back() == L',' || k.back() == L'.' || k.back() == L';')) k.pop_back();
      w.push_back(k);
    }
    i = j;
  }
  const auto prep = [&](size_t i) { return i < w.size() && (w[i] == L"by" || w[i] == L"before" || w[i] == L"at"); };
  int days = 0;
  size_t from = 0, to = 0;
  for (size_t i = 0; i < w.size() && !days; ++i) {
    from = i, to = i + 1;
    if ((w[i] == L"every" || w[i] == L"each") && i + 1 < w.size()) {
      const std::wstring& n = w[i + 1];
      to = i + 2;
      if (n == L"day") days = kEveryDay;
      else if (n == L"weekday" || n == L"weekdays") days = kWeekdays;
      else if (n == L"weekend" || n == L"weekends") days = kWeekends;
      else if (int d = WeekdayNamed(n); d >= 0) {
        days = 1 << d;
        while (to < w.size()) {  // ", Wed and Fri"
          const size_t at = to + (w[to] == L"and" || w[to] == L"&" ? 1 : 0);
          if (at >= w.size() || (d = WeekdayNamed(w[at])) < 0) break;
          days |= 1 << d, to = at + 1;
        }
      }
    } else if ((w[i] == L"daily" || w[i] == L"weekdays") && i > 0 && (i + 1 == w.size() || prep(i + 1))) {
      days = w[i] == L"daily" ? kEveryDay : kWeekdays;
    }
  }
  if (!days) return;
  raw.erase(raw.begin() + from, raw.begin() + to);
  w.erase(w.begin() + from, w.begin() + to);

  // Its time: after by/before/at anywhere, or standing right where the phrase was ("every day 9am").
  bool timed = false, due = false;
  int minute = 0;
  for (size_t i = 0; i < w.size() && !timed; ++i) {
    const bool pre = prep(i);
    if (!pre && i != from) continue;
    const size_t at = pre ? i + 1 : i;
    for (size_t n = 2; n >= 1 && !timed; --n) {
      if (at + n > w.size() || !ReadClock(n == 2 ? w[at] + w[at + 1] : w[at], minute)) continue;
      timed = true, due = pre && w[i] != L"at";
      raw.erase(raw.begin() + i, raw.begin() + at + n);
    }
  }
  std::wstring title;
  for (auto& x : raw) title += (title.empty() ? L"" : L" ") + x;
  while (!title.empty() && (title.back() == L',' || title.back() == L';')) title.pop_back();
  if (title.empty()) return;  // nothing left to do: keep the words
  p.title = title;
  p.repeat = days;
  if (due) p.hasDue = true, p.dueDay = today, p.hasDueTime = true, p.dueMinute = minute;
  else if (timed) p.hasTime = true, p.minute = minute;
}

ParsedCapture ParseCapture(const Store& s, const std::wstring& text, int64_t today) {
  ParsedCapture p;
  p.title = Trim(text);
  ReadTags(p.title, today, p);
  if (p.title.empty()) {  // nothing but tags: keep the text as written
    p = ParsedCapture{};
    p.title = Trim(text);
  }
  if (p.title.size() > 1 && p.title[0] == L'#') {
    const size_t sp = p.title.find_first_of(L" \t");
    const std::wstring token = p.title.substr(1, sp == std::wstring::npos ? std::wstring::npos : sp - 1);
    const int cat = s.MatchCategory(token);
    if (cat >= 0) {
      const std::wstring rest = sp == std::wstring::npos ? L"" : Trim(p.title.substr(sp));
      if (!rest.empty()) {
        p.category = cat;
        p.title = rest;
        p.explicitCategory = true;
      }
    }
  }
  if (today) ReadRepeat(p, today);
  return p;
}

}  // namespace pebble
