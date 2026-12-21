#pragma once
// The pieces Pebble's own windows (Task details, Settings) share, so they read like the list does:
// rounded buttons in three weights, rounded text fields that light up when typed in, and dark menus.
#include <windows.h>

#include <cstdint>
#include <initializer_list>

namespace pebble::darkui {

// Native popup menus (the task menu, the tray menu, the list picker) drawn dark. Call once at start.
void EnableDarkMenus();

enum class Button {
  Primary,    // the one action the window is for: accent fill
  Secondary,  // everything else: a raised card
  Danger,     // removes something: quiet coral text, coral edge only while pressed or focused
};
// Draws an owner-drawn BUTTON (BS_OWNERDRAW) in Pebble's style. bg: the window's background colour.
// dpi: the window's DPI.
void DrawButton(const DRAWITEMSTRUCT* d, Button kind, HFONT font, uint32_t bg, UINT dpi);

// Text fields: an EDIT without a border sits inside a rounded frame the parent paints. The EDIT is
// placed inset in the frame by FieldInset; PaintFields draws every frame (the focused one in the
// accent colour) on the parent's DC, behind the children.
RECT FieldInset(RECT frame, UINT dpi);
void PaintFields(HWND parent, HDC dc, std::initializer_list<HWND> fields, UINT dpi);
// The frame around an inset field, in the parent's client coordinates (to invalidate on focus changes).
RECT FieldFrame(HWND field, UINT dpi);

}  // namespace pebble::darkui
