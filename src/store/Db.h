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
};

class Db {
 public:
  static constexpr int kSchemaVersion = 3;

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
