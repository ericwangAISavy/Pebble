#include "Tasks.h"

#include <algorithm>
#include <cwctype>
#include <map>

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

bool IsTodayScope(const Task& t, const LocalTime& now) {
  return !t.done && t.hasDay && t.day <= now.day;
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

Progress DailyProgress(const Store& s, const LocalTime& now) {
  Progress p;
  for (auto& t : s.tasks) {
    if (t.done && t.doneDay == now.day) {
      ++p.done;
      ++p.total;
    } else if (IsTodayScope(t, now)) {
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

static std::vector<Group> ByCategory(const Store& s, const std::vector<const Task*>& items) {
  std::vector<Group> groups;
  for (auto& c : s.categories) {
    Group g{c.name, c.color, {}};
    for (auto* t : items)
      if (t->category == c.id) g.items.push_back(t);
    std::sort(g.items.begin(), g.items.end(), [](const Task* a, const Task* b) { return a->order < b->order; });
    if (!g.items.empty()) groups.push_back(std::move(g));
  }
  return groups;
}

std::vector<Group> BuildGroups(const Store& s, const LocalTime& now, Tab tab, int excludeId) {
  std::vector<const Task*> items;
  if (tab == Tab::Upcoming) {
    std::map<int64_t, std::vector<const Task*>> byDay;
    for (auto& t : s.tasks)
      if (!t.done && t.hasDay && t.day > now.day && t.id != excludeId) byDay[t.day].push_back(&t);
    std::vector<Group> groups;
    for (auto& [day, list] : byDay) {
      std::sort(list.begin(), list.end(), [](const Task* a, const Task* b) {
        const int am = a->hasTime ? a->minute : 1440, bm = b->hasTime ? b->minute : 1440;
        return am != bm ? am < bm : a->order < b->order;
      });
      groups.push_back({FormatDayLabel(day, now.day), 0, list});
    }
    return groups;
  }
  for (auto& t : s.tasks) {
    if (t.done || t.id == excludeId) continue;
    if (tab == Tab::Today && !IsTodayScope(t, now)) continue;
    items.push_back(&t);
  }
  return ByCategory(s, items);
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

ParsedCapture ParseCapture(const Store& s, const std::wstring& text) {
  ParsedCapture p;
  p.title = Trim(text);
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
  return p;
}

}  // namespace pebble
