#pragma once
// Persistent task storage on Windows' built-in SQLite (winsqlite3.dll).
#include <cstdint>
#include <string>
#include <vector>

#include "../model/Tasks.h"

struct sqlite3;

namespace pebble {

enum class CaptureSource { Typed, Voice };

struct PendingCapture {
  int64_t id = 0;
  std::wstring text;
  CaptureSource source = CaptureSource::Typed;
};

struct NewTask {
  std::wstring title;
  int category = kInboxId;
  bool hasDay = false;
  int64_t day = 0;
  bool hasTime = false;
  int minute = 0;
  bool hasStart = false;
  int64_t startDay = 0;
  bool hasDue = false;
  int64_t dueDay = 0;
  bool hasDueTime = false;
  int dueMinute = 0;
  int priority = 2;  // Priority
  int urgency = 0;   // Urgency
  int setBy = 0;     // SetBy bits set by you (explicit tags count as yours)
  int aiSet = 0;     // SetBy bits the AI filled in
  int repeat = 0;    // weekdays it repeats on (Task::repeat)
};

// A typed capture ("#work Review PR !high ^fri") as a row: what you typed counts as set by you.
NewTask TypedTask(const ParsedCapture& p, int64_t today);

class Db {
 public:
  static constexpr int kSchemaVersion = 6;

  Db() = default;
  Db(const Db&) = delete;
  Db& operator=(const Db&) = delete;
  ~Db();

  // Opens (creating if needed) and migrates. path ":memory:" gives a private in-memory database.
  bool Open(const std::wstring& path);
  void Close();
  bool IsOpen() const { return db_ != nullptr; }
  bool Created() const { return created_; }  // the schema was created by this Open
  const std::wstring& Error() const { return error_; }

  // Adds Work, Shopping and Personal after Inbox. Only meaningful on a new database.
  bool SeedDefaults();
  // Replaces every row with the store's contents (fixtures use this on an in-memory database).
  bool ReplaceAll(const Store& s);
  // Replaces the store's contents with the database rows.
  bool Load(Store& s);

  // Saves the original text before any parsing. Returns the capture id, or 0 on failure.
  int64_t SaveCapture(const std::wstring& text, CaptureSource source);
  // Inserts the capture's tasks and marks it applied, atomically. A capture that is no longer
  // pending is left alone (returns true, adds nothing), so a repeated apply never duplicates.
  bool ApplyCapture(int64_t captureId, const std::vector<NewTask>& items, std::vector<Task>* created);
  // Removes every task the capture added, as one step. Repeating it, or undoing a capture that was
  // never applied, changes nothing and returns true. removed gets the ids that were deleted.
  bool UndoCapture(int64_t captureId, std::vector<int>* removed);
  bool MarkCaptureFailed(int64_t captureId);
  std::vector<PendingCapture> Pending();

  bool SetDone(int taskId, bool done, int64_t today);
  // Saves a hand edit: title, list, plan, period, deadline, priority, urgency and who set them.
  bool UpdateTask(const Task& t);
  // The same for several tasks, all or none (a new order touches more than the task that moved).
  bool UpdateTasks(const std::vector<Task>& list);
  // Deletes one task. RestoreTask puts it back exactly (same id, place and fields) for Undo.
  bool DeleteTask(int taskId);
  bool RestoreTask(const Task& t);

  // Preferences (key/value, kept with the tasks so one file holds everything).
  std::wstring GetPref(const char* key, const std::wstring& fallback = L"");
  int GetPrefInt(const char* key, int fallback);
  bool SetPref(const char* key, const std::wstring& value);
  bool SetPrefInt(const char* key, int value) { return SetPref(key, std::to_wstring(value)); }

  // Diagnostics for tests.
  int64_t Count(const char* table);
  std::wstring CaptureStatus(int64_t captureId);

 private:
  bool Exec(const char* sql);
  bool Fail(const char* what);
  bool Migrate();
  bool Begin();
  bool Commit();
  void Rollback();

  sqlite3* db_ = nullptr;
  bool created_ = false;
  std::wstring error_;
};

std::wstring DefaultDbPath();  // %LOCALAPPDATA%\Pebble\pebble.db (folder created on demand)

}  // namespace pebble
