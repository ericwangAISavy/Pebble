#pragma once
#include <windows.h>
#include <shellapi.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../fixtures/Fixtures.h"
#include "../layout/Layout.h"
#include "../model/Tasks.h"
#include "../store/Db.h"
#include "../ui/Ambient.h"
#include "../ui/Gfx.h"
#include "../ui/Motion.h"
#include "../ui/Views.h"
#include "../ai/Claude.h"
#include "../voice/Deepgram.h"
#include "Settings.h"
#include "TaskEditor.h"
#include "Update.h"
#include "../voice/Recorder.h"

namespace pebble {

struct Options {
  bool preview = false;
  bool frozenClock = false;
  FixtureKind fixture = FixtureKind::Preview;
  bool fixtureGiven = false;
  bool selfTest = false;
  bool voiceFail = false;
  std::wstring dbPath;  // real mode only; empty = %LOCALAPPDATA%\Pebble\pebble.db
  std::wstring claudeExe;  // overrides the claude.exe lookup (also turns sorting on in fixture modes)
  std::wstring perfLog;
  std::wstring outDir;  // self-test captures and log
  bool dragTest = false;  // --drag: only the row-moving test (its own pointer, no real mouse)
  bool shots = false;   // --shots: only the screenshot run for a fixture (no input, no focus checks)
};

class App;
int RunSelfTest(App& app);
int RunShots(App& app);
int RunDrag(App& app);

class App {
 public:
  int Run(const Options& opt);

 private:
  friend class SelfTest;
  static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
  static LRESULT CALLBACK MouseHook(int, WPARAM, LPARAM);
  static void CALLBACK ForegroundHook(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
  LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp);

  // Rendering and placement.
  bool CreateWindowAndDevice();
  void Render();
  bool EnsureSurface(int w, int h, bool exact);
  double MotionNow() const;
  void DockAfterDrag();
  // Preferences: dock position, tucked, pinned, view, idle opacity (persistent mode only).
  void LoadPrefs();
  void SavePrefs();
  void ReadOsAppearance();  // high contrast / transparency effects off: Pebble stays opaque
  void SetIdleOpacity(int percent, bool done);
  // Ambient styling: read what is around Pebble and ease its palette to suit it.
  bool SampleScreen(std::vector<uint32_t>& pixels);
  void SampleAmbient();
  void ApplyAmbience(const Ambience& a);
  void SetAmbientOn(bool on);
  void SoonSampleAmbient();
  bool SetStartWithWindows(bool on);       // snaps a dropped surface to the nearer side edge, gliding there
  void ScheduleFrames();
  RectI WorkArea(UINT* dpi) const;
  void EnsureAnchorOnScreen();
  void ResetPosition();

  // State changes.
  void Activate(Act act, int arg, bool fromKeyboard);
  void Expand();
  void Collapse(bool restoreFocus);
  void OpenCapture();
  void Commit();
  void CancelCapture();
  void StartVoice();
  void StopVoice();
  void ConfirmVoice();
  void RetryVoice();
  void FinishRecording(std::vector<int16_t> samples);
  void SendAudio();
  void VoiceFail(const std::wstring& label, bool canRetry, bool needsKey = false);
  void OpenSettings(int page = -1);
  // The orb's identity follows the engine Pebble will actually use next. Sources, all event-driven:
  // the last known value at start, a status check after start (and again when the list is opened, if
  // the last answer is over 10 minutes old: Claude Code may have been installed or signed in since),
  // each sort's outcome, and the AI sorting page's checks. Pebble sorts with Claude Code only, so it resolves to Claude or Pebble.
  void SetIdentity(int identity);
  void CheckEngineSoon();
  // Self-update (Update.h): checks GitHub a minute after start and every 6 hours, stages a verified
  // newer exe in place, then restarts into it once Pebble has been left alone for a while.
  void CheckForUpdate();
  void OnUpdateOutcome(const UpdateOutcome& o);
  bool IdleForRestart() const;
  void RestartIntoUpdate();
  void SetAutoUpdate(bool on);
  void OnEngineStatus(const EngineStatus& claude);
  void OnVoiceMessage(WPARAM wp, LPARAM lp);
  void DiscardAudio();
  void TakeFocus();
  void ReturnFocus();
  void UpdateHook();
  void SetHidden(bool hidden);
  void LoadData();
  void LoadData(FixtureKind kind);  // switch fixture (preview/self-test only)
  void OpenUserData();
  void RecoverPending();
  // Sorting captures with Claude Code: one at a time, in capture order.
  void ApplyNow(int64_t capture, const std::vector<NewTask>& items, const std::wstring& addedLabel, bool error);
  void PumpAi();
  void OnAiMessage(WPARAM wp, LPARAM lp);
  void UndoLast();
  // Hand edits. Each saves at once, marks the fields as set by you (the AI never changes them) and
  // offers Undo in the capsule. Returns false (and says so) when the change couldn't be saved.
  bool EditTask(int id, int fields, const std::function<void(Task&)>& change, const std::wstring& label);
  void DeleteTask(int id);
  // The task menu: priority, deadline, urgency, list, edit and delete. part: the whole menu, or just the
  // deadline choices (the row's deadline chip) or the priority choices (its priority icon). at: screen
  // point; when null, under the task's row (or the chip or icon).
  enum class MenuPart { All, Deadline, Priority };
  void ShowTaskMenu(int id, MenuPart part, const POINT* at);
  void SetPriority(int id, int priority);
  // Moving rows by hand: pick up, let go (or put back), or one step with Alt+Up / Alt+Down.
  void StartRowDrag(int id);
  void EndRowDrag(bool commit);
  bool MoveRow(int id, int dir);
  bool SaveMove(const RowMove& m, const std::wstring& groupName, bool otherGroup);
  void ResetOrder();
  void OpenEditor(int id);
  bool RowScreenPoint(int id, Act act, POINT& pt) const;
  UINT TrackMenu(HMENU m, POINT pt);
  void ShowFlash(const std::wstring& text, bool error, bool undo, UINT ms);
  void ShowSorting();
  bool SetTaskDone(int id, bool done);
  void Notify(const wchar_t* title, const std::wstring& text);
  void ArmMinuteTimer();
  void OnMinute();

  // Input.
  const Hit* HitAt(float x, float y) const;
  D2D1_POINT_2F ClientToDip(int x, int y) const;
  void PointerPos(POINT& pt) const;
  void OnMouseMove(int x, int y);
  void OnButtonDown(int x, int y);
  void OnButtonUp(int x, int y);
  void OnWheel(int delta);
  bool OnKey(WPARAM vk);
  void OnChar(wchar_t ch);
  void MoveFocus(int dir, bool rowsOnly);
  void PositionIme();

  // Tray, menu, fullscreen.
  void AddTrayIcon();
  void ShowMenu(POINT pt);
  void CheckFullscreen();
  HICON MakeIcon(int size);
  HICON trayIcon_ = nullptr;  // the small logo for the notification area

  Options opt_;
  HINSTANCE inst_ = nullptr;
  HWND hwnd_ = nullptr;
  Store store_;
  Db db_;
  bool persistent_ = false;     // writes reach the task file on disk
  std::wstring storageWarning_;
  bool fromVoice_ = false;      // the field holds a confirmed transcript
  std::unique_ptr<Clock> clock_;
  Gfx gfx_;
  UiState ui_;
  std::vector<Hit> hits_;
  VoiceFixture voice_;
  bool realVoice_ = false;               // microphone + Deepgram (normal mode only)
  Recorder recorder_;
  std::shared_ptr<TranscribeJob> job_;
  std::vector<int16_t> audio_;           // last recording, held in memory only for Retry
  int sttId_ = 0;                        // drops late or cancelled results
  SettingsWindow settings_;
  TaskEditor editor_;
  int lastRowClick_ = 0;           // a second click on the same row soon after opens its details
  ULONGLONG lastRowClickAt_ = 0;
  struct QueuedCapture {
    int64_t id = 0;
    std::wstring text;
  };
  bool realAi_ = false;                  // captures without a #category go through Claude Code
  std::vector<QueuedCapture> aiQueue_;   // saved captures waiting for Claude, oldest first
  QueuedCapture aiCurrent_;
  std::shared_ptr<ParseJob> aiJob_;
  int aiId_ = 0;
  bool aiSignInNoted_ = false;
  bool engineChecked_ = false;
  ULONGLONG engineCheckedAt_ = 0;  // when the engine was last known (a status check or a sort)
  bool engineChecking_ = false;
  bool autoUpdate_ = true;
  bool updateChecking_ = false;
  std::wstring updateReady_;  // the version now in place, waiting for a restart
  bool aiSetupFlash_ = false;  // the message on show is a setup problem: clicking it opens AI settings
  // The last hand edit, for Undo: the tasks as they were (deleted: put back).
  struct EditUndo {
    bool armed = false;
    bool deleted = false;
    std::vector<Task> before;
  } editUndo_;
  int64_t undoCapture_ = 0;              // last capture that added tasks (tray menu and the flash's Undo)

  Anchor anchor_;
  bool anchorSet_ = false;
  RectI visual_{};  // surface rect on screen (px), excluding shadow pad
  int padPx_ = 0;
  float scale_ = 1.f;

  // Motion: frames are drawn only while something moves.
  Motion motion_;
  bool animTimer_ = false;
  bool motionInSelfTest_ = false;  // the self-test runs with motion off except in its motion checks
  int lastScene_ = -1;
  float winAlpha_ = 0;
  UINT animInterval_ = 0;
  bool ambientOn_ = true;
  bool highContrast_ = false;    // Windows high contrast: Pebble keeps its own fixed palette        // "Match my background" (Settings)
  Ambience ambience_;            // what was last seen behind Pebble
  Palette palFrom_ = DefaultPalette(), palTo_ = DefaultPalette(), palShown_ = DefaultPalette();
  float idleOpacity_ = 1.f;    // how visible Pebble is at rest (0.4..1); full whenever it is in use
  bool osOpaque_ = false;      // Windows asks for no transparency (high contrast, transparency effects off)
  bool previewIdle_ = false;   // Settings' slider is being dragged: show the idle level now
  double engagedAt_ = -1e9;    // last time Pebble was pointed at or in use (Motion ms)
  UINT showExisting_ = 0;      // a second launch asks this instance to show itself
  void* bits_ = nullptr;

  HDC memDC_ = nullptr;
  HBITMAP dib_ = nullptr;
  HGDIOBJ oldBmp_ = nullptr;
  int dibW_ = 0, dibH_ = 0;
  ComPtr<ID2D1DCRenderTarget> rt_;

  HWND prevForeground_ = nullptr;
  HHOOK mouseHook_ = nullptr;
  HWINEVENTHOOK fgHook_ = nullptr;
  bool hidden_ = false;
  bool suppressed_ = false;  // a fullscreen app owns our monitor
  bool menuOpen_ = false;
  bool hotkeyOk_ = false;
  UINT hotkeyMods_ = 0, hotkeyVk_ = 0;
  void RegisterShortcut();
  void RaiseTopmost();
  NOTIFYICONDATAW nid_{};
  HICON icon_ = nullptr;
  UINT taskbarCreated_ = 0;

  bool mouseDown_ = false, dragging_ = false, tracking_ = false;
  POINT downScreen_{};
  RectI downVisual_{};
  POINT dragPt_{};    // the pointer while a row is held (screen px)
  int dragLeft_ = 0;  // where the dragged surface's left edge follows the pointer (px)
  Act downAct_ = Act::None;
  int downArg_ = 0;

  bool testPointer_ = false;  // the self-test holds the pointer (testPt_), so your mouse can't disturb it
  POINT testPt_{};

  bool firstFrame_ = true;
  int frames_ = 0;
};

}  // namespace pebble
