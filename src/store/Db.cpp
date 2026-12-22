#include "Db.h"

#include <cstring>

#include <windows.h>
#include <shlobj.h>
#include <winsqlite/winsqlite3.h>

#include "../model/Time.h"

namespace pebble {

namespace {

constexpr size_t kMaxTitle = 500;

int64_t UtcMs() {
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  ULARGE_INTEGER u{{ft.dwLowDateTime, ft.dwHighDateTime}};
  return static_cast<int64_t>((u.QuadPart - 116444736000000000ULL) / 10000ULL);
}

std::string ToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

// Prepared statement with RAII finalisation. Text is bound and read as UTF-16.
class Stmt {
 public:
  Stmt(sqlite3* db, const char* sql) {
    if (!db || sqlite3_prepare_v2(db, sql, -1, &s_, nullptr) != SQLITE_OK) s_ = nullptr;
  }
  ~Stmt() { sqlite3_finalize(s_); }
  Stmt(const Stmt&) = delete;
  Stmt& operator=(const Stmt&) = delete;

  bool Ok() const { return s_ != nullptr; }
  Stmt& Int(int i, int64_t v) {
    sqlite3_bind_int64(s_, i, v);
    return *this;
  }
  Stmt& Text(int i, const std::wstring& v) {
    sqlite3_bind_text16(s_, i, v.c_str(), static_cast<int>(v.size() * sizeof(wchar_t)), SQLITE_TRANSIENT);
    return *this;
  }
  Stmt& Null(int i) {
    sqlite3_bind_null(s_, i);
    return *this;
  }
  Stmt& IntOrNull(int i, bool has, int64_t v) { return has ? Int(i, v) : Null(i); }
  int Step() { return s_ ? sqlite3_step(s_) : SQLITE_ERROR; }
  bool Run() { return Step() == SQLITE_DONE; }
  void Reset() {
    sqlite3_reset(s_);
    sqlite3_clear_bindings(s_);
  }

  int64_t ColInt(int c) const { return sqlite3_column_int64(s_, c); }
  bool ColNull(int c) const { return sqlite3_column_type(s_, c) == SQLITE_NULL; }
  std::wstring ColText(int c) const {
    const void* p = sqlite3_column_text16(s_, c);
    const int bytes = sqlite3_column_bytes16(s_, c);
    return p ? std::wstring(static_cast<const wchar_t*>(p), bytes / sizeof(wchar_t)) : std::wstring();
  }

 private:
  sqlite3_stmt* s_ = nullptr;
};

const char* kSchema = R"sql(
CREATE TABLE categories(
  id INTEGER PRIMARY KEY,
  name TEXT NOT NULL UNIQUE COLLATE NOCASE,
  color INTEGER NOT NULL,
  position INTEGER NOT NULL);
CREATE TABLE captures(
  id INTEGER PRIMARY KEY,
  text TEXT NOT NULL,
  source TEXT NOT NULL CHECK(source IN ('typed','voice')),
  status TEXT NOT NULL DEFAULT 'pending' CHECK(status IN ('pending','applied','failed')),
  created_utc INTEGER NOT NULL);
CREATE TABLE tasks(
  id INTEGER PRIMARY KEY,
  title TEXT NOT NULL CHECK(length(title) > 0),
  category_id INTEGER NOT NULL REFERENCES categories(id),
  day INTEGER,
  minute INTEGER CHECK(minute IS NULL OR (minute BETWEEN 0 AND 1439 AND day IS NOT NULL)),
  done_day INTEGER,
  position INTEGER NOT NULL,
  capture_id INTEGER REFERENCES captures(id),
  created_utc INTEGER NOT NULL,
  updated_utc INTEGER NOT NULL);
CREATE INDEX tasks_capture ON tasks(capture_id);
CREATE INDEX captures_pending ON captures(status) WHERE status = 'pending';
INSERT INTO categories(id, name, color, position) VALUES (0, 'Inbox', 10265528, 0);
PRAGMA user_version = 1;
)sql";

// Version 2: batch undo keeps the capture row and records when its tasks were removed.
const char* kMigrate2 = R"sql(
ALTER TABLE captures ADD COLUMN undone_utc INTEGER;
PRAGMA user_version = 2;
)sql";

// Version 3: preferences (dock position, opacity, view) survive restarts.
std::wstring FromUtf8Key(const char* k) { return std::wstring(k, k + strlen(k)); }  // keys are ASCII

const char* kMigrate3 = R"sql(
CREATE TABLE prefs(key TEXT PRIMARY KEY, value TEXT NOT NULL);
PRAGMA user_version = 3;
)sql";

// Version 4: a period with a deadline, priority and urgency, and who set each of them.
const char* kMigrate4 = R"sql(
ALTER TABLE tasks ADD COLUMN start_day INTEGER;
ALTER TABLE tasks ADD COLUMN due_day INTEGER;
ALTER TABLE tasks ADD COLUMN due_minute INTEGER CHECK(due_minute IS NULL OR (due_minute BETWEEN 0 AND 1439 AND due_day IS NOT NULL));
ALTER TABLE tasks ADD COLUMN priority INTEGER NOT NULL DEFAULT 2 CHECK(priority BETWEEN 1 AND 3);
ALTER TABLE tasks ADD COLUMN urgency INTEGER NOT NULL DEFAULT 0 CHECK(urgency BETWEEN 0 AND 2);
ALTER TABLE tasks ADD COLUMN set_by INTEGER NOT NULL DEFAULT 0;
ALTER TABLE tasks ADD COLUMN ai_set INTEGER NOT NULL DEFAULT 0;
PRAGMA user_version = 4;
)sql";

// Version 5: your own order (dragged rows): the position, the lane it is kept in, and the lane its rank
// gave at the time. 0 everywhere means "Pebble sorts it", as before.
const char* kMigrate5 = R"sql(
ALTER TABLE tasks ADD COLUMN place INTEGER NOT NULL DEFAULT 0;
ALTER TABLE tasks ADD COLUMN lane INTEGER NOT NULL DEFAULT 0 CHECK(lane BETWEEN 0 AND 3);
ALTER TABLE tasks ADD COLUMN place_lane INTEGER NOT NULL DEFAULT 0;
PRAGMA user_version = 5;
)sql";

// Version 6: the weekdays a task repeats on (bit 0 Monday .. bit 6 Sunday); 0 = it doesn't.
const char* kMigrate6 = R"sql(
ALTER TABLE tasks ADD COLUMN repeat_days INTEGER NOT NULL DEFAULT 0 CHECK(repeat_days BETWEEN 0 AND 127);
PRAGMA user_version = 6;
)sql";

// The local calendar day (days since 1970-01-01) of a UTC time in milliseconds.
int64_t LocalDayOf(int64_t utcMs) {
  if (utcMs <= 0) return 0;
  ULARGE_INTEGER u;
  u.QuadPart = static_cast<ULONGLONG>(utcMs) * 10000ULL + 116444736000000000ULL;
  FILETIME ft{u.LowPart, u.HighPart};
  SYSTEMTIME utc, local;
  if (!FileTimeToSystemTime(&ft, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) return 0;
  return DaysFromCivil(local.wYear, local.wMonth, local.wDay);
}

bool ValidFields(bool hasDay, bool hasTime, int minute, bool hasStart, int64_t startDay, bool hasDue, int64_t dueDay,
                 bool hasDueTime, int dueMinute, int priority, int urgency) {
  if (hasTime && (!hasDay || minute < 0 || minute >= 1440)) return false;
  if (hasDueTime && (!hasDue || dueMinute < 0 || dueMinute >= 1440)) return false;
  if (hasStart && hasDue && startDay > dueDay) return false;
  return priority >= 1 && priority <= 3 && urgency >= 0 && urgency <= 2;
}

bool ValidItem(const NewTask& t) {
  return !t.title.empty() && t.title.size() <= kMaxTitle &&
         ValidFields(t.hasDay, t.hasTime, t.minute, t.hasStart, t.startDay, t.hasDue, t.dueDay, t.hasDueTime,
                     t.dueMinute, t.priority, t.urgency);
}

}  // namespace

// A typed capture ("#work Review PR !high ^fri"): what you typed is yours, so the AI never changes it.
// Without a deadline it's planned for today, as before; with one, the deadline decides when it shows.
NewTask TypedTask(const ParsedCapture& p, int64_t today) {
  NewTask t;
  t.title = p.title;
  t.category = p.category;
  t.hasDay = !p.hasDue;
  t.day = today;
  t.priority = p.priority;
  t.urgency = p.urgent ? kUrgent : kUrgencyAuto;
  t.hasDue = p.hasDue;
  t.dueDay = p.dueDay;
  t.hasDueTime = p.hasDue && p.hasDueTime;
  t.dueMinute = p.dueMinute;
  t.hasTime = t.hasDay && p.hasTime;
  t.minute = p.minute;
  t.repeat = p.repeat;
  t.setBy = (p.explicitCategory ? kSetCategory : 0) | (p.priority != kMedium ? kSetPriority : 0) |
            (p.urgent ? kSetUrgency : 0) | (p.hasDue ? kSetDue : 0);
  return t;
}

Db::~Db() { Close(); }

void Db::Close() {
  if (db_) sqlite3_close_v2(db_);
  db_ = nullptr;
}

bool Db::Fail(const char* what) {
  error_ = std::wstring(what, what + strlen(what));
  if (db_) {
    error_ += L": ";
    error_ += static_cast<const wchar_t*>(sqlite3_errmsg16(db_));
  }
  return false;
}

bool Db::Exec(const char* sql) {
  if (!db_) {
    error_ = L"The task file is not open.";
    return false;
  }
  return sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) == SQLITE_OK || Fail("exec");
}
bool Db::Begin() { return Exec("BEGIN IMMEDIATE"); }
bool Db::Commit() {
  if (Exec("COMMIT")) return true;
  Rollback();
  return false;
}
void Db::Rollback() {
  if (db_ && !sqlite3_get_autocommit(db_)) sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
}

bool Db::Open(const std::wstring& path) {
  Close();
  created_ = false;
  error_.clear();
  const std::string u8 = ToUtf8(path);
  if (sqlite3_open_v2(u8.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr) !=
      SQLITE_OK) {
    Fail("open");
    Close();
    return false;
  }
  sqlite3_busy_timeout(db_, 2000);
  // Small page cache keeps idle memory low; the data set is tiny.
  if (!Exec("PRAGMA foreign_keys = ON") || !Exec("PRAGMA cache_size = -256") || !Exec("PRAGMA journal_mode = WAL") ||
      !Exec("PRAGMA synchronous = NORMAL") || !Migrate()) {
    Close();
    return false;
  }
  return true;
}

bool Db::Migrate() {
  Stmt v(db_, "PRAGMA user_version");
  if (!v.Ok() || v.Step() != SQLITE_ROW) return Fail("read schema version");
  const int64_t version = v.ColInt(0);
  if (version == kSchemaVersion) return true;
  if (version > kSchemaVersion) {
    error_ = L"This task file was made by a newer Pebble.";
    return false;
  }
  if (!Begin()) return false;
  if ((version == 0 && !Exec(kSchema)) || (version < 2 && !Exec(kMigrate2)) || (version < 3 && !Exec(kMigrate3)) ||
      (version < 4 && !Exec(kMigrate4)) || (version < 5 && !Exec(kMigrate5)) ||
      (version < 6 && !Exec(kMigrate6))) {
    Rollback();
    return false;
  }
  if (!Commit()) return false;
  created_ = version == 0;
  return true;
}

bool Db::SeedDefaults() {
  if (!Begin()) return false;
  Stmt ins(db_, "INSERT INTO categories(name, color, position) VALUES (?, ?, ?)");
  const struct { const wchar_t* name; uint32_t color; } defaults[] = {
      {L"Work", 0xB3A1FA}, {L"Shopping", 0x82DCC6}, {L"Personal", 0xF1AF8D}};
  int pos = 1;
  for (auto& d : defaults) {
    ins.Text(1, d.name).Int(2, d.color).Int(3, pos++);
    if (!ins.Run()) {
      Fail("seed categories");
      Rollback();
      return false;
    }
    ins.Reset();
  }
  return Commit();
}

bool Db::ReplaceAll(const Store& s) {
  if (!Begin()) return false;
  if (!Exec("DELETE FROM tasks; DELETE FROM captures; DELETE FROM categories;")) {
    Rollback();
    return false;
  }
  Stmt cat(db_, "INSERT INTO categories(id, name, color, position) VALUES (?, ?, ?, ?)");
  int pos = 0;
  for (auto& c : s.categories) {
    cat.Int(1, c.id).Text(2, c.name).Int(3, c.color).Int(4, pos++);
    if (!cat.Run()) {
      Fail("write category");
      Rollback();
      return false;
    }
    cat.Reset();
  }
  const int64_t now = UtcMs();
  Stmt task(db_,
            "INSERT INTO tasks(id, title, category_id, day, minute, done_day, position, created_utc, updated_utc, "
            "start_day, due_day, due_minute, priority, urgency, set_by, ai_set, place, lane, place_lane, repeat_days) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
  for (auto& t : s.tasks) {
    task.Int(1, t.id).Text(2, t.title).Int(3, t.category).IntOrNull(4, t.hasDay, t.day)
        .IntOrNull(5, t.hasTime, t.minute).IntOrNull(6, t.done, t.doneDay).Int(7, t.order).Int(8, now).Int(9, now)
        .IntOrNull(10, t.hasStart, t.startDay).IntOrNull(11, t.hasDue, t.dueDay).IntOrNull(12, t.hasDueTime, t.dueMinute)
        .Int(13, t.priority).Int(14, t.urgency).Int(15, t.setBy).Int(16, t.aiSet).Int(17, t.place).Int(18, t.lane)
        .Int(19, t.placeLane).Int(20, t.repeat);
    if (!task.Run()) {
      Fail("write task");
      Rollback();
      return false;
    }
    task.Reset();
  }
  return Commit();
}

bool Db::Load(Store& s) {
  std::vector<Category> cats;
  Stmt c(db_, "SELECT id, name, color FROM categories ORDER BY position, id");
  if (!c.Ok()) return Fail("read categories");
  int rc;
  while ((rc = c.Step()) == SQLITE_ROW)
    cats.push_back({static_cast<int>(c.ColInt(0)), c.ColText(1), static_cast<uint32_t>(c.ColInt(2))});
  if (rc != SQLITE_DONE) return Fail("read categories");

  std::vector<Task> list;
  // The day each task was captured, in the local calendar (the default start of its period).
  Stmt t(db_,
         "SELECT id, title, category_id, day, minute, done_day, position, start_day, due_day, due_minute, priority, "
         "urgency, set_by, ai_set, created_utc, place, lane, place_lane, repeat_days "
         "FROM tasks ORDER BY position, id");
  if (!t.Ok()) return Fail("read tasks");
  while ((rc = t.Step()) == SQLITE_ROW) {
    Task k;
    k.id = static_cast<int>(t.ColInt(0));
    k.title = t.ColText(1);
    k.category = static_cast<int>(t.ColInt(2));
    k.hasDay = !t.ColNull(3);
    k.day = k.hasDay ? t.ColInt(3) : 0;
    k.hasTime = !t.ColNull(4);
    k.minute = k.hasTime ? static_cast<int>(t.ColInt(4)) : 0;
    k.done = !t.ColNull(5);
    k.doneDay = k.done ? t.ColInt(5) : 0;
    k.order = static_cast<int>(t.ColInt(6));
    k.hasStart = !t.ColNull(7);
    k.startDay = k.hasStart ? t.ColInt(7) : 0;
    k.hasDue = !t.ColNull(8);
    k.dueDay = k.hasDue ? t.ColInt(8) : 0;
    k.hasDueTime = !t.ColNull(9);
    k.dueMinute = k.hasDueTime ? static_cast<int>(t.ColInt(9)) : 0;
    k.priority = static_cast<int>(t.ColInt(10));
    k.urgency = static_cast<int>(t.ColInt(11));
    k.setBy = static_cast<int>(t.ColInt(12));
    k.aiSet = static_cast<int>(t.ColInt(13));
    k.createdDay = LocalDayOf(t.ColInt(14));
    k.place = static_cast<int>(t.ColInt(15));
    k.lane = static_cast<int>(t.ColInt(16));
    k.placeLane = static_cast<int>(t.ColInt(17));
    k.repeat = static_cast<int>(t.ColInt(18));
    list.push_back(std::move(k));
  }
  if (rc != SQLITE_DONE) return Fail("read tasks");
  s.Assign(std::move(cats), std::move(list));
  return true;
}

int64_t Db::SaveCapture(const std::wstring& text, CaptureSource source) {
  Stmt ins(db_, "INSERT INTO captures(text, source, status, created_utc) VALUES (?, ?, 'pending', ?)");
  ins.Text(1, text).Text(2, source == CaptureSource::Voice ? L"voice" : L"typed").Int(3, UtcMs());
  if (!ins.Run()) {
    Fail("save capture");
    return 0;
  }
  return sqlite3_last_insert_rowid(db_);
}

bool Db::ApplyCapture(int64_t captureId, const std::vector<NewTask>& items, std::vector<Task>* created) {
  if (created) created->clear();
  for (auto& it : items)
    if (!ValidItem(it)) {
      error_ = L"apply capture: invalid task";
      return false;
    }
  if (!Begin()) return false;
  Stmt st(db_, "SELECT status FROM captures WHERE id = ?");
  st.Int(1, captureId);
  if (st.Step() != SQLITE_ROW) {
    Fail("apply capture: unknown capture");
    Rollback();
    return false;
  }
  if (st.ColText(0) != L"pending") {  // already applied or failed: never apply twice
    Rollback();
    return true;
  }
  Stmt mx(db_, "SELECT COALESCE(MAX(position), 0) FROM tasks");
  if (mx.Step() != SQLITE_ROW) {
    Fail("apply capture");
    Rollback();
    return false;
  }
  int64_t pos = mx.ColInt(0);
  const int64_t now = UtcMs();
  const int64_t createdDay = LocalDayOf(now);
  std::vector<Task> made;
  Stmt ins(db_,
           "INSERT INTO tasks(title, category_id, day, minute, position, capture_id, created_utc, updated_utc, "
           "start_day, due_day, due_minute, priority, urgency, set_by, ai_set, repeat_days) "
           "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
  for (auto& it : items) {
    ins.Text(1, it.title).Int(2, it.category).IntOrNull(3, it.hasDay, it.day).IntOrNull(4, it.hasTime, it.minute)
        .Int(5, ++pos).Int(6, captureId).Int(7, now).Int(8, now).IntOrNull(9, it.hasStart, it.startDay)
        .IntOrNull(10, it.hasDue, it.dueDay).IntOrNull(11, it.hasDueTime, it.dueMinute).Int(12, it.priority)
        .Int(13, it.urgency).Int(14, it.setBy).Int(15, it.aiSet).Int(16, it.repeat);
    if (!ins.Run()) {
      Fail("apply capture: insert task");
      Rollback();
      return false;
    }
    ins.Reset();
    Task t;
    t.id = static_cast<int>(sqlite3_last_insert_rowid(db_));
    t.title = it.title;
    t.category = it.category;
    t.hasDay = it.hasDay;
    t.day = it.day;
    t.hasTime = it.hasTime;
    t.minute = it.minute;
    t.order = static_cast<int>(pos);
    t.hasStart = it.hasStart;
    t.startDay = it.startDay;
    t.hasDue = it.hasDue;
    t.dueDay = it.dueDay;
    t.hasDueTime = it.hasDueTime;
    t.dueMinute = it.dueMinute;
    t.priority = it.priority;
    t.urgency = it.urgency;
    t.setBy = it.setBy;
    t.aiSet = it.aiSet;
    t.repeat = it.repeat;
    t.createdDay = createdDay;
    made.push_back(std::move(t));
  }
  Stmt up(db_, "UPDATE captures SET status = 'applied' WHERE id = ? AND status = 'pending'");
  up.Int(1, captureId);
  if (!up.Run() || sqlite3_changes(db_) != 1) {
    Fail("apply capture: mark applied");
    Rollback();
    return false;
  }
  if (!Commit()) return false;
  if (created) *created = std::move(made);
  return true;
}

bool Db::UndoCapture(int64_t captureId, std::vector<int>* removed) {
  if (removed) removed->clear();
  if (!Begin()) return false;
  Stmt st(db_, "SELECT status, undone_utc FROM captures WHERE id = ?");
  st.Int(1, captureId);
  if (st.Step() != SQLITE_ROW) {
    Fail("undo: unknown capture");
    Rollback();
    return false;
  }
  if (st.ColText(0) != L"applied" || !st.ColNull(1)) {  // nothing to undo, or undone already
    Rollback();
    return true;
  }
  std::vector<int> ids;
  Stmt q(db_, "SELECT id FROM tasks WHERE capture_id = ? ORDER BY position");
  q.Int(1, captureId);
  while (q.Step() == SQLITE_ROW) ids.push_back(static_cast<int>(q.ColInt(0)));
  Stmt del(db_, "DELETE FROM tasks WHERE capture_id = ?");
  del.Int(1, captureId);
  Stmt up(db_, "UPDATE captures SET undone_utc = ? WHERE id = ?");
  up.Int(1, UtcMs()).Int(2, captureId);
  if (!del.Run() || !up.Run()) {
    Fail("undo capture");
    Rollback();
    return false;
  }
  if (!Commit()) return false;
  if (removed) *removed = std::move(ids);
  return true;
}

bool Db::MarkCaptureFailed(int64_t captureId) {
  Stmt up(db_, "UPDATE captures SET status = 'failed' WHERE id = ? AND status = 'pending'");
  up.Int(1, captureId);
  return up.Run() || Fail("mark capture failed");
}

std::vector<PendingCapture> Db::Pending() {
  std::vector<PendingCapture> out;
  Stmt q(db_, "SELECT id, text, source FROM captures WHERE status = 'pending' ORDER BY id");
  while (q.Step() == SQLITE_ROW)
    out.push_back({q.ColInt(0), q.ColText(1), q.ColText(2) == L"voice" ? CaptureSource::Voice : CaptureSource::Typed});
  return out;
}

bool Db::UpdateTask(const Task& t) {
  if (t.title.empty() || t.title.size() > kMaxTitle ||
      !ValidFields(t.hasDay, t.hasTime, t.minute, t.hasStart, t.startDay, t.hasDue, t.dueDay, t.hasDueTime, t.dueMinute,
                   t.priority, t.urgency)) {
    error_ = L"update task: invalid task";
    return false;
  }
  Stmt up(db_,
          "UPDATE tasks SET title = ?, category_id = ?, day = ?, minute = ?, start_day = ?, due_day = ?, due_minute = ?, "
          "priority = ?, urgency = ?, set_by = ?, ai_set = ?, updated_utc = ?, place = ?, lane = ?, place_lane = ?, "
          "repeat_days = ? "
          "WHERE id = ?");
  up.Text(1, t.title).Int(2, t.category).IntOrNull(3, t.hasDay, t.day).IntOrNull(4, t.hasTime, t.minute)
      .IntOrNull(5, t.hasStart, t.startDay).IntOrNull(6, t.hasDue, t.dueDay).IntOrNull(7, t.hasDueTime, t.dueMinute)
      .Int(8, t.priority).Int(9, t.urgency).Int(10, t.setBy).Int(11, t.aiSet).Int(12, UtcMs())
      .Int(13, t.place).Int(14, t.lane).Int(15, t.placeLane).Int(16, t.repeat).Int(17, t.id);
  if (!up.Run()) return Fail("update task");
  if (sqlite3_changes(db_) != 1) {
    error_ = L"update task: no such task";
    return false;
  }
  return true;
}

bool Db::UpdateTasks(const std::vector<Task>& list) {
  if (!Begin()) return false;
  for (auto& t : list)
    if (!UpdateTask(t)) {
      Rollback();
      return false;
    }
  return Commit();
}

bool Db::DeleteTask(int taskId) {
  Stmt del(db_, "DELETE FROM tasks WHERE id = ?");
  del.Int(1, taskId);
  if (!del.Run()) return Fail("delete task");
  if (sqlite3_changes(db_) != 1) {
    error_ = L"delete task: no such task";
    return false;
  }
  return true;
}

bool Db::RestoreTask(const Task& t) {
  Stmt ins(db_,
           "INSERT INTO tasks(id, title, category_id, day, minute, done_day, position, created_utc, updated_utc, "
           "start_day, due_day, due_minute, priority, urgency, set_by, ai_set, place, lane, place_lane, repeat_days) "
           "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
  const int64_t now = UtcMs();
  ins.Int(1, t.id).Text(2, t.title).Int(3, t.category).IntOrNull(4, t.hasDay, t.day).IntOrNull(5, t.hasTime, t.minute)
      .IntOrNull(6, t.done, t.doneDay).Int(7, t.order).Int(8, now).Int(9, now).IntOrNull(10, t.hasStart, t.startDay)
      .IntOrNull(11, t.hasDue, t.dueDay).IntOrNull(12, t.hasDueTime, t.dueMinute).Int(13, t.priority)
      .Int(14, t.urgency).Int(15, t.setBy).Int(16, t.aiSet).Int(17, t.place).Int(18, t.lane).Int(19, t.placeLane).Int(20, t.repeat);
  if (!ins.Run()) return Fail("restore task");
  return true;
}

bool Db::SetDone(int taskId, bool done, int64_t today) {
  Stmt up(db_, "UPDATE tasks SET done_day = ?, updated_utc = ? WHERE id = ?");
  up.IntOrNull(1, done, today).Int(2, UtcMs()).Int(3, taskId);
  if (!up.Run()) return Fail("update task");
  if (sqlite3_changes(db_) != 1) {
    error_ = L"update task: no such task";
    return false;
  }
  return true;
}

int64_t Db::Count(const char* table) {
  const std::string sql = std::string("SELECT COUNT(*) FROM ") + table;
  Stmt q(db_, sql.c_str());
  return q.Step() == SQLITE_ROW ? q.ColInt(0) : -1;
}

std::wstring Db::CaptureStatus(int64_t captureId) {
  Stmt q(db_, "SELECT status FROM captures WHERE id = ?");
  q.Int(1, captureId);
  return q.Step() == SQLITE_ROW ? q.ColText(0) : L"";
}

std::wstring Db::GetPref(const char* key, const std::wstring& fallback) {
  if (!db_) return fallback;
  Stmt q(db_, "SELECT value FROM prefs WHERE key = ?");
  q.Text(1, FromUtf8Key(key));
  return q.Ok() && q.Step() == SQLITE_ROW ? q.ColText(0) : fallback;
}

int Db::GetPrefInt(const char* key, int fallback) {
  const std::wstring v = GetPref(key);
  if (v.empty()) return fallback;
  wchar_t* end = nullptr;
  const long n = wcstol(v.c_str(), &end, 10);
  return end && *end == 0 ? static_cast<int>(n) : fallback;
}

bool Db::SetPref(const char* key, const std::wstring& value) {
  if (!db_) return false;
  Stmt q(db_, "INSERT INTO prefs(key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value");
  q.Text(1, FromUtf8Key(key)).Text(2, value);
  return q.Run() || Fail("save a preference");
}

std::wstring DefaultDbPath() {
  PWSTR base = nullptr;
  std::wstring dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &base))) dir = base;
  CoTaskMemFree(base);
  if (dir.empty()) return L"pebble.db";
  dir += L"\\Pebble";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\pebble.db";
}

}  // namespace pebble
