#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "Time.h"

namespace pebble {

struct Category {
  int id = 0;
  std::wstring name;
  uint32_t color = 0;  // 0xRRGGBB
};

struct Task {
  int id = 0;
  std::wstring title;
  int category = 0;
  bool hasDay = false;   // false = unscheduled
  int64_t day = 0;
  bool hasTime = false;
  int minute = 0;        // minute of day when hasTime
  bool done = false;
  int64_t doneDay = 0;
  int order = 0;         // manual order (insertion order in the prototype)
};

constexpr int kInboxId = 0;

class Store {
 public:
  Store();
  void Clear();
  int AddCategory(const std::wstring& name, uint32_t color);
  Task& Add(const std::wstring& title, int category);
  Task* Find(int id);
  const Task* Find(int id) const;
  const Category* CategoryById(int id) const;
  int MatchCategory(const std::wstring& token) const;  // -1 when none
  void SetDone(int id, bool done, int64_t today);
  // Replace the contents with stored rows (keeps ids; the next ids continue after them).
  void Assign(std::vector<Category> cats, std::vector<Task> list);
  Task& Put(const Task& t);  // add a task that already has its stored id
  void Remove(int id);

  std::vector<Category> categories;  // display order
  std::vector<Task> tasks;

 private:
  int nextId_ = 1;
  int nextCategory_ = 1;
  int nextOrder_ = 1;
};

enum class Tab { Today = 0, Upcoming = 1, All = 2 };

struct Group {
  std::wstring title;
  uint32_t color = 0;
  std::vector<const Task*> items;
};

struct Progress {
  int done = 0;
  int total = 0;
};

struct ParsedCapture {
  int category = kInboxId;
  std::wstring title;
  bool explicitCategory = false;
};

bool IsTodayScope(const Task& t, const LocalTime& now);
bool IsOverdue(const Task& t, const LocalTime& now);
const Task* UpNext(const Store& s, const LocalTime& now);
Progress DailyProgress(const Store& s, const LocalTime& now);
int MinutesUntil(const Task& t, const LocalTime& now);
int LitSegments(int minutes, int segments = 6, int windowMinutes = 60);
std::vector<Group> BuildGroups(const Store& s, const LocalTime& now, Tab tab, int excludeId);
std::vector<const Task*> Completed(const Store& s, const LocalTime& now, Tab tab);
ParsedCapture ParseCapture(const Store& s, const std::wstring& text);
std::wstring Trim(const std::wstring& s);

}  // namespace pebble
