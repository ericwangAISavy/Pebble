#pragma once
#include <string>
#include <vector>

#include "../app/TextEdit.h"
#include "../model/Tasks.h"
#include "Gfx.h"
#include "Motion.h"

namespace pebble {

enum class Mode { Capsule, Capture, Panel };
enum class Voice { Off, Listening, Transcribing, Failed };
enum class Act {
  None, Surface, Title, CapsuleMic, Check, Row, Tab, Pin, Collapse, ToggleCompleted,
  Field, FieldMic, VoiceCancel, VoiceConfirm, VoiceRetry, VoiceSetup, VoiceType, Undo, List,
  Tuck,      // the progress ring: tucks the capsule into the edge
  Add,       // the capsule's + button
  ViewMenu,  // "Today ⌄": opens the view menu
  GroupBy,   // view menu: group the list by priority (arg 0) or by list (arg 1)
  RowMore,   // a row's "..." button: the task menu (priority, deadline, urgency, list, edit, delete)
  RowDue,    // a row's deadline chip: the deadline choices
  RowPriority  // a row's priority icon: the priority choices
};

// Interactive region produced while drawing; input is routed through these.
struct Hit {
  D2D1_RECT_F r{};
  Act act = Act::None;
  int arg = 0;
  bool focusable = false;
  std::wstring label;  // accessible name (also used by the self-test)
};

// A row being moved by hand. The app starts and ends it and says where the pointer is; drawing works
// out where the row would land and leaves that here.
struct RowDrag {
  int id = 0;             // the row held, or (active false) gliding into place after it was let go
  bool active = false;
  float ptrX = 0, ptrY = 0;      // pointer, in surface DIPs
  float startX = 0, startY = 0;  // where it was picked up
  float grab = 0;         // from the row's top to the pointer
  bool grabbed = false;   // grab is known (set by the first frame)
  bool slotted = false;   // group and index are known
  int64_t group = 0;      // where it would land: Group::key, and how many rows come before it
  int index = 0;
  int64_t fromGroup = 0;
  int lanes = 0;          // empty lanes opened by dragging past an end (bits); they stay until it's dropped
  double lastMs = 0;      // for scrolling at the edges
  bool again = false;     // something moved on without the pointer: draw another frame soon
  std::vector<int> order;  // the landing group's rows, this one included
  std::wstring groupName;
};

struct UiState {
  Mode mode = Mode::Capsule;
  Voice voice = Voice::Off;
  int voiceTicks = 0;
  int voiceTickMs = 100;
  bool voiceSimulated = true;     // fixture voice (preview/self-test): shows the SIMULATED chip
  float voiceLevels[5] = {};      // real microphone meter, oldest first
  std::wstring voiceError;        // Failed label
  bool voiceCanRetry = true;      // Failed offers Retry as well as Type
  bool voiceNeedsKey = false;     // Failed offers "Add key" (opens Settings) as well as Type
  bool pinned = false;
  int glideId = -1;           // list row whose long title is gliding into view (hovered or focused)
  double glideSince = 0;     // when that started (Motion ms)
  bool glideSeen = false;
  double titleGlideSince = -1;  // capsule title gliding since (Motion ms), -1 when at rest    // set while drawing; a frame without it ends the reveal
  bool tucked = false;    // resting as the small orb at the edge (the capsule comes back on demand)
  bool menuOpen = false;  // the Today/Upcoming/All menu
  Tab tab = Tab::Today;
  GroupBy groupBy = GroupBy::Priority;
  bool completedOpen = false;
  float scroll = 0, contentH = 0, viewH = 0;
  TextEdit edit;
  bool fieldFocused = false;
  bool active = false;  // window has keyboard focus
  Act hoverAct = Act::None;
  int hoverArg = 0;
  Act focusAct = Act::None;
  int focusArg = 0;
  bool focusVisible = false;
  bool peek = false;
  std::wstring flash;
  bool flashError = false;  // flash reports a failure (coral mark instead of a check)
  bool flashBusy = false;   // flash reports work in progress (Claude is sorting a capture)
  bool flashUndo = false;   // flash offers Undo for the batch it reports
  bool reducedMotion = false;
  bool sceneFresh = false;   // first frame after a mode or voice-state change (no per-item fade-ins)
  std::vector<std::pair<int, double>> recentDone;  // task id, Motion time it was completed: stays in place briefly
  int revealId = 0;
  RowDrag drag;
  std::wstring shortcutLabel = L"Ctrl+Alt+Space";

  // Outputs of the last render.
  bool titleTruncated = false;
  bool progressShown = false;
  bool orbShown = false;     // resting as the orb this frame
  Act pressAct = Act::None;
  float detach = 0;          // 0 docked .. 1 lifted off the edge (dragged): the edge end rounds off  // the control held down right now
  int identity = 0;          // Identity: the engine the orb shows (see DrawIdentity)
  int viewLeft = 0;          // open tasks in the list's current view ("4 left")
  std::wstring capsuleTitle, capsuleTime;
  float fieldScrollX = 0;
  D2D1_RECT_F fieldRect{};
  D2D1_POINT_2F caretPt{};
};

struct ViewCtx {
  Gfx& g;
  const Store& store;
  LocalTime now;
  UiState& ui;
  std::vector<Hit>& hits;
  Motion& m;
};

// How long a completed row stays in place (done styling) before it folds away.
constexpr double kDoneHoldMs = 420, kDoneGoneMs = 900;

// The size the surface should settle at for the current state. maxH: room from the strip to the
// far margin, the strip included.
D2D1_SIZE_F SurfaceSize(ViewCtx& c, float maxW, float maxH);
// Draws the docked surface at its current (animated) size: the capsule strip (or the orb), and below
// or above it the list card. Content stays pinned to the docked edge and the strip while it morphs.
// dockRight: flush with the right screen edge. opensUp: the list opens above the strip.
void DrawSurface(ViewCtx& c, D2D1_SIZE_F body, D2D1_SIZE_F target, bool dockRight, bool opensUp);
size_t FieldHitTest(Gfx& g, const UiState& ui, float x);

}  // namespace pebble
