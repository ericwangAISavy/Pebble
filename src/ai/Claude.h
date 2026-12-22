#pragma once
// Natural-language task parsing through the user's own Claude Code CLI ("claude -p"), started on demand.
// Pebble never reads or stores Claude credentials: the CLI uses its own sign-in. Claude gets no tools,
// the note is passed as a JSON string value (data, not instructions), and every result is validated here.
// Only Pebble writes tasks.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../model/Tasks.h"
#include "../store/Db.h"

namespace pebble {

enum class AiError { None, NotInstalled, SignedOut, Limit, Timeout, Failed, BadOutput, Cancelled };

struct AiItem {
  std::wstring title;
  std::wstring category;  // as Claude named it; resolved against the live categories when applied
  bool sure = true;       // false: goes to Inbox
  bool hasDay = false;
  int64_t day = 0;
  bool hasTime = false;
  int minute = 0;
  // Milestone 4: priority, urgency and a deadline period, only as the note states them.
  int priority = 2;  // Priority
  bool urgent = false;
  bool hasStart = false;
  int64_t startDay = 0;
  bool hasDue = false;
  int64_t dueDay = 0;
  bool hasDueTime = false;
  int dueMinute = 0;
  int repeat = 0;  // weekdays it repeats on (Task::repeat)
};

struct AiResult {
  AiError error = AiError::None;
  std::vector<AiItem> items;
  std::wstring detail;  // short reason for logs and the self-check (never shown raw in the capsule)
  int ms = 0;
  std::string raw;  // the CLI's stdout, for the --parse check only
  int64_t captureId = 0;
  int id = 0;
};

constexpr size_t kMaxAiItems = 20;

// Pieces of the request (UTF-8), exposed for tests and the --parse check.
std::string AiSchema();
std::string AiSystemPrompt();
std::string AiRequest(const std::wstring& note, const std::vector<std::wstring>& categories, const LocalTime& now);
std::string JsonQuote(const std::wstring& s);  // a JSON string literal, UTF-8

// Reads the CLI's --output-format json envelope and validates the structured result.
AiResult ReadClaudeOutput(const std::string& stdoutUtf8, const LocalTime& now);

// Turns validated items into rows, matching categories by name against the store as it is now.
// Unsure items and unknown categories go to Inbox. Order is kept (spoken order).
std::vector<NewTask> ToNewTasks(const std::vector<AiItem>& items, const Store& s);

// Windows command-line quoting for one argument (CommandLineToArgvW rules).
std::wstring QuoteArg(const std::wstring& a);

// Path of claude.exe, or empty. Looks on PATH, then in %USERPROFILE%\.local\bin (Claude Code's own
// installer), then inside the Claude desktop app, which carries its own Claude Code: the newest version
// under %LOCALAPPDATA%\Claude-Data\<app>\claude-code\<version>\<build>\ (older apps used
// %APPDATA%\Claude\claude-code\<version>\). Looked up for every note, so an app update that replaces
// its copy is followed.
std::wstring FindClaude();
// Just the Claude desktop app's copy (the last place FindClaude looks), or empty.
std::wstring FindClaudeAppCopy();
// True when exe is the copy inside the Claude desktop app.
bool IsClaudeAppCopy(const std::wstring& exe);
// The newest claude.exe under root, looking depth folders down (version folders compared by number).
std::wstring NewestClaudeUnder(const std::wstring& root, int depth);

// True when every item plainly comes from the note: each title shares a word (or, for scripts written
// without spaces, a character) with it. A result that doesn't is treated as invented and rejected, so
// the capture stays in Inbox as written.
bool Grounded(const std::vector<AiItem>& items, const std::wstring& note);
// Keeps only what the note actually says: dates and times are dropped when the note has no date or
// time words, and "urgent" is dropped unless the note asks for it. Notes in scripts these word lists
// don't cover (Chinese, Japanese and the like) are left as Claude read them.
void KeepStated(std::vector<AiItem>& items, const std::wstring& note);

// ---- Setup status (for Settings). Runs only the CLIs' own status commands: no prompt is sent, nothing
// is spent, and Pebble never reads their credentials.
enum class Engine { Claude, Codex };
struct EngineStatus {
  Engine engine = Engine::Claude;
  bool installed = false;
  std::wstring exe, version;
  bool signInKnown = false, signedIn = false;
  std::wstring plan;     // e.g. "Pro", when the CLI reports it
  int daysLeft = -1;     // until the sign-in needs renewing, when reported
  std::wstring problem;  // why it can't be used, in plain words (empty when ready)
};
EngineStatus CheckEngine(Engine e);
std::wstring FindCodex();  // codex.exe on PATH or in npm's global install, or empty
// Opens a console window running the CLI's own sign-in, so you sign in there yourself. Returns the
// process handle (caller closes it) or null.
HANDLE StartSignIn(Engine e);
// Reads an ISO-8601 UTC time ("2027-01-16T02:53:17.167Z") as days from now (negative when past).
int DaysUntilIso(const std::wstring& iso, int64_t nowUnixSec);

struct AiRunOptions {
  std::wstring exe;             // claude.exe (or a test double)
  std::vector<std::wstring> extraArgs;  // tests only: replaces the Claude arguments when non-empty
  int timeoutMs = 90000;
  bool keepRaw = false;
};

class ParseJob {
 public:
  static constexpr WPARAM kParsed = 3;  // lParam: AiResult* (the receiver deletes it)

  static std::shared_ptr<ParseJob> Start(HWND notify, UINT msg, int id, int64_t captureId, std::wstring note,
                                         std::vector<std::wstring> categories, LocalTime now, AiRunOptions opt);
  static AiResult RunSync(const std::wstring& note, const std::vector<std::wstring>& categories, const LocalTime& now,
                          const AiRunOptions& opt);
  void Cancel();  // ends the process; the result arrives as Cancelled
  ~ParseJob();

 private:
  AiResult Run(const std::wstring& note, const std::vector<std::wstring>& categories, const LocalTime& now,
               const AiRunOptions& opt);
  std::mutex mu_;
  HANDLE job_ = nullptr;  // Job object holding claude and its children
  std::atomic<bool> cancelled_{false};
};

}  // namespace pebble
