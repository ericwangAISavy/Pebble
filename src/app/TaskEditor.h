#pragma once
// Task details: everything about one task, changed by hand. Opened from a row (Enter, double-click or
// the task menu's "Edit details"). Each change is saved the moment it's made, through the app, which
// marks the field as set by you and offers Undo; Esc or Done closes. Styled like Settings.
#include <windows.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "../model/Tasks.h"

namespace pebble {

class TaskEditor {
 public:
  ~TaskEditor();
  using Change = std::function<void(Task&)>;

  // Set by the app before Show.
  std::function<const Task*(int id)> get;
  std::function<bool(int id, int fields, const Change& change, const std::wstring& label)> edit;
  std::function<void(int id)> onDelete;
  std::function<LocalTime()> now;
  std::vector<std::pair<int, std::wstring>> lists;  // category id, name

  // Opens (or moves to) the task, beside the given screen rect (Pebble), on its inner side.
  void Show(HWND owner, HICON icon, int taskId, RECT beside, bool dockedRight);
  void Close();
  // The task changed elsewhere (Undo, a menu): show it as it is now. A field being typed in keeps its
  // text, unless reload: a different task is being shown, so every field must be its.
  void Refresh(bool reload = false);
  HWND hwnd() const { return hwnd_; }
  int taskId() const { return id_; }

  // For the self-test.
  HWND titleEdit() const { return title_; }
  HWND dueEdit() const { return dueEdit_; }
  HWND segment(int group, int i) const { return seg_[group][i]; }
  std::wstring DueHint() const;
  std::wstring TitleText() const;
  std::wstring UrgencyText() const;

 private:
  static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
  LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp);
  void Create(HWND owner);
  void MakeFonts();
  void Layout();
  void DrawSegment(const DRAWITEMSTRUCT* d, int group, int i);
  void DrawChip(const DRAWITEMSTRUCT* d, int i);
  void DrawListButton(const DRAWITEMSTRUCT* d);
  void PickList();
  void PlaceField(HWND h, float x, float y, float w, float hgt);
  int Px(float dip) const;

  // Field commits. Each returns quietly when nothing changed.
  void CommitTitle();
  void CommitWhen(int which);  // 0 deadline, 1 start, 2 plan
  void UpdateHint(int which);  // live reading of what's typed
  void SetWhenText(int which);
  void Apply(int fields, const Change& change, const std::wstring& label);

  HWND hwnd_ = nullptr, owner_ = nullptr;
  HWND title_ = nullptr;
  HWND label_[6] = {};       // Priority, Urgency, Deadline, Starts, Plan to do, List
  HWND aiTag_[3] = {};       // the faint "AI" by Priority, Deadline and List while the AI's guess stands
  HWND seg_[2][3] = {};      // priority High/Medium/Low, urgency Auto/Urgent/Not urgent
  HWND reason_ = nullptr;    // why it is (or isn't) urgent
  HWND dueEdit_ = nullptr, startEdit_ = nullptr, planEdit_ = nullptr;
  HWND hint_[3] = {};        // what each date field reads as
  HWND chip_[5] = {};        // deadline shortcuts
  HWND list_ = nullptr;      // a button showing the list; opens a menu of the lists
  HWND delete_ = nullptr, done_ = nullptr, footer_ = nullptr;
  HFONT body_ = nullptr, strong_ = nullptr, small_ = nullptr, titleFont_ = nullptr, tiny_ = nullptr;
  HBRUSH bg_ = nullptr, field_ = nullptr;
  HICON icon_ = nullptr;
  UINT dpi_ = 96;
  int id_ = 0;
  bool hintBad_[3] = {};
  bool loading_ = false;
  int fieldsFor_ = 0;  // the task whose text the fields hold; nothing typed is saved to any other
  std::wstring shown_[3];    // the text each date field had when last shown (unchanged: nothing to save)
};

}  // namespace pebble
