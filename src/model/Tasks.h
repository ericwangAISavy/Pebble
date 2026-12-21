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

  // Milestone 4: a period with a deadline, a priority and urgency (docs/DESIGN-priorities-deadlines.md).
  // "when" above is the plan (when you mean to do it); "due" is the deadline (when it must be done).
  bool hasStart = false;  // the period's first day; without it the period starts when captured
  int64_t startDay = 0;
  bool hasDue = false;
  int64_t dueDay = 0;
  bool hasDueTime = false;  // without a time the deadline is the end of dueDay
  int dueMinute = 0;
  int priority = 2;         // 1 Low, 2 Medium, 3 High
  int urgency = 0;          // 0 Auto (worked out), 1 Urgent, 2 Not urgent
  int setBy = 0;            // SetBy bits: fields you set yourself (the AI never overwrites them)
  int aiSet = 0;            // SetBy bits: fields the AI filled in (shown with an "AI" tag until changed)
  int64_t createdDay = 0;
};

enum Priority { kLow = 1, kMedium = 2, kHigh = 3 };
enum Urgency { kUrgencyAuto = 0, kUrgent = 1, kNotUrgent = 2 };
enum SetBy { kSetCategory = 1, kSetPriority = 2, kSetUrgency = 4, kSetDue = 8, kSetStart = 16, kSetWhen = 32 };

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
  // Typed tags: "!high" "!med" "!low" "!!" (High), "!urgent", and a deadline "^fri" "^tomorrow" "^12/31"
  // "^\"next week\"". Any tag, like "#work", means the capture is taken as typed, with no AI.
  bool explicitTags = false;
  int priority = 2;
  bool urgent = false;
  bool hasDue = false;
  int64_t dueDay = 0;
  bool Explicit() const { return explicitCategory || explicitTags; }
};

// Where the typed tags are in what's being typed, so the add field can show them as they'll be read.
enum class TagKind { List, Priority, Urgent, Deadline };
struct TagSpan {
  size_t start = 0, length = 0;
  TagKind kind = TagKind::List;
};
std::vector<TagSpan> FindTags(const Store& s, const std::wstring& text, int64_t today);

// Reads a day from plain words, offline: today, tomorrow, weekday names (the next one, today included),
// "next week" / "this week" (that week's Sunday), "end of month", "M/D" and "in N days". Case is ignored.
bool ReadDayWords(const std::wstring& words, int64_t today, int64_t& day);
// A day with an optional time: "fri 5pm", "tomorrow 17:00", "Dec 31 9:30 am", "5pm" (today), "noon".
bool ReadWhen(const std::wstring& words, int64_t today, int64_t& day, bool& hasTime, int& minute);
// The same in words ReadWhen reads back: "Fri Dec 25" or "Fri Dec 25 5:00 PM".
std::wstring WhenText(int64_t day, bool hasTime, int minute);

// The deadline as an absolute minute (day * 1440 + minute); a deadline without a time is the end of its day.
int64_t DueAt(const Task& t);
int64_t NowAt(const LocalTime& now);
bool IsPastDue(const Task& t, const LocalTime& now);
int64_t PeriodStartDay(const Task& t);  // the explicit start, else the day it was captured
// Urgent now? Auto: the deadline is today or past, or less than a quarter of the period is left
// (never less than 1 day, never more than 3 days before the deadline). Urgent / Not urgent override.
bool IsUrgent(const Task& t, const LocalTime& now);
// The day Auto urgency begins (0 when it never will: no deadline, or set by hand).
int64_t UrgentFromDay(const Task& t);
// 1 Overdue, 2 Urgent+High, 3 Urgent+Medium, 4 High, 5 Urgent+Low, 6 Medium, 7 Low.
int Rank(const Task& t, const LocalTime& now);
// The one order used everywhere: rank, then earlier deadline, earlier plan, then manual order.
bool RankBefore(const Task& a, const Task& b, const LocalTime& now);
// How much of the period has passed, 0..1; negative when the task has no period to show.
float PeriodProgress(const Task& t, const LocalTime& now);
bool IsTodayScope(const Task& t, const LocalTime& now);
// The deadline in a few words: "Overdue 2 days", "Due 5:00 PM", "Due today", "Due tomorrow",
// "3 days left" (once urgent), "Due Fri" (this week), "Due Dec 31". Empty without a deadline.
std::wstring DeadlineLabel(const Task& t, const LocalTime& now);
// Why the task is (or isn't) urgent, for the editor: "Urgent: due today", "Becomes urgent Wed", ...
std::wstring UrgencyReason(const Task& t, const LocalTime& now);
// The capsule's task: an overdue or urgent task (ranks 1-3) first, then a timed task later today, then
// the top of Today. The list marks the same task.
const Task* CapsuleTask(const Store& s, const LocalTime& now);
bool IsOverdue(const Task& t, const LocalTime& now);
const Task* UpNext(const Store& s, const LocalTime& now);
Progress DailyProgress(const Store& s, const LocalTime& now);
int MinutesUntil(const Task& t, const LocalTime& now);
int LitSegments(int minutes, int segments = 6, int windowMinutes = 60);
enum class GroupBy { Priority = 0, List = 1 };
std::vector<Group> BuildGroups(const Store& s, const LocalTime& now, Tab tab, int excludeId,
                               GroupBy by = GroupBy::List);
std::vector<const Task*> Completed(const Store& s, const LocalTime& now, Tab tab);
ParsedCapture ParseCapture(const Store& s, const std::wstring& text, int64_t today = 0);
std::wstring Trim(const std::wstring& s);

}  // namespace pebble
