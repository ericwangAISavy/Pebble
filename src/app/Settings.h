#pragma once
// Settings window: appearance (idle opacity), startup, and the Deepgram key (checked, then stored in
// Windows Credential Manager).
#include <windows.h>
#include <commctrl.h>
#include <d2d1.h>
#include <wrl/client.h>

#include <functional>
#include <string>

namespace pebble {

class SettingsWindow {
 public:
  ~SettingsWindow();
  void Show(HWND owner, HICON icon);  // creates or brings forward, centred on the owner's monitor
  void Close();
  HWND hwnd() const { return hwnd_; }
  bool skipCheck = false;  // self-test: store without asking Deepgram

  // Set by the app before Show.
  int opacity = 85;             // idle opacity, percent (40..100)
  bool opacityLocked = false;   // Windows asks for no transparency: the slider is off
  bool startup = false;         // starts when you sign in to Windows
  bool ambient = true;          // match the background behind Pebble
  std::function<void(int percent, bool done)> onOpacity;  // live while dragging; done on release
  std::function<bool(bool on)> onStartup;                // returns the state that took effect
  std::function<void(bool on)> onAmbient;

  // For the self-test.
  HWND edit() const { return edit_; }
  HWND saveButton() const { return save_; }
  HWND removeButton() const { return remove_; }
  HWND slider() const { return slider_; }
  HWND startupSwitch() const { return switch_; }
  HWND ambientSwitch() const { return ambSwitch_; }
  std::wstring StatusText() const { return status_; }
  std::wstring ResultText() const { return result_; }

 private:
  static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
  LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp);
  void Create(HWND owner);
  void Layout();
  void MakeFonts();
  void Refresh();  // status line and button states from the stored credential
  void Save();
  void Remove();
  void OnChecked(int check, int generation, int status = 0);
  void SetResult(const std::wstring& text, COLORREF color);
  void SetOpacityText();
  void ToggleStartup();
  LRESULT DrawSlider(NMCUSTOMDRAW* cd);
  void DrawSwitch(const DRAWITEMSTRUCT* d, bool on);
  ID2D1DCRenderTarget* BeginD2D(HDC dc, const RECT& rc);
  int Px(float dip) const;

  HWND hwnd_ = nullptr, owner_ = nullptr;
  HWND title_ = nullptr, desc_ = nullptr, statusLabel_ = nullptr, link_ = nullptr, edit_ = nullptr,
       resultLabel_ = nullptr, remove_ = nullptr, close_ = nullptr, save_ = nullptr;
  HWND appearance_ = nullptr, opacityLabel_ = nullptr, opacityValue_ = nullptr, slider_ = nullptr,
       opacityNote_ = nullptr, startupTitle_ = nullptr, startupLabel_ = nullptr, switch_ = nullptr,
       ambLabel_ = nullptr, ambNote_ = nullptr, ambSwitch_ = nullptr;
  Microsoft::WRL::ComPtr<ID2D1Factory> d2d_;
  Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> d2dRt_;
  HFONT body_ = nullptr, bold_ = nullptr, small_ = nullptr, strong_ = nullptr;
  HICON icon_ = nullptr;
  HBRUSH bg_ = nullptr, field_ = nullptr;
  UINT dpi_ = 96;
  std::wstring status_, result_;
  COLORREF statusColor_ = 0, resultColor_ = 0;
  std::wstring pendingKey_;  // held only while Deepgram is checking it
  int generation_ = 0;
  bool checking_ = false;
};

}  // namespace pebble
