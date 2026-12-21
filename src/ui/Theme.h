#pragma once
#include <cstdint>

// Visual tokens for the edge-docked design: dark navy-graphite glass, cyan for time and progress,
// lavender for Pebble's mark, voice and focus.
namespace pebble::theme {

// Pebble's own palette. The colours below it marked "adaptive" start as these and are retuned at run
// time to suit what is behind Pebble (see Ambient.h); everything else is fixed.
namespace base {
constexpr uint32_t Surface = 0x151925;
constexpr uint32_t SurfaceTop = 0x1D2232;
constexpr uint32_t Disc = 0x10131D;
constexpr uint32_t Card = 0x232838;
constexpr uint32_t CardEdge = 0x3A4157;
constexpr uint32_t Field = 0x1D2231;
constexpr uint32_t Cyan = 0x63D7F6;
constexpr uint32_t CyanDeep = 0x3B8FF0;
}  // namespace base

// Adaptive (the UI thread sets them before each frame).
inline uint32_t Surface = base::Surface;
inline uint32_t SurfaceTop = base::SurfaceTop;
inline uint32_t Disc = base::Disc;          // the progress ring's disc
inline uint32_t Card = base::Card;          // menus
inline uint32_t CardEdge = base::CardEdge;
inline uint32_t Field = base::Field;
inline uint32_t Cyan = base::Cyan;          // the accent: times, progress, voice
inline uint32_t CyanDeep = base::CyanDeep;
inline float BgLight = 0;                   // 0 dark surroundings .. 1 bright (edge and shadow)

constexpr uint32_t White = 0xFFFFFF;
constexpr uint32_t Black = 0x000000;
constexpr uint32_t TextPrimary = 0xF3F5FA;
constexpr uint32_t TextSecondary = 0xA8AEC3;
constexpr uint32_t TextTertiary = 0x717892;
constexpr uint32_t Accent = 0xB2A4FF;        // lavender: focus, selection, mark
constexpr uint32_t AccentFill = 0xBBACFF;    // voice and confirm buttons
constexpr uint32_t AccentDeep = 0x8C7AF2;
constexpr uint32_t OnAccent = 0x1A1826;
constexpr uint32_t Overdue = 0xE9A08F;
constexpr uint32_t UrgentCol = 0xF2A867;     // urgent: the row's bar and its deadline chip
constexpr uint32_t HighCol = 0xF1C46B;       // High priority: the check ring
constexpr uint32_t Success = 0x8ADDBD;
constexpr uint32_t Simulated = 0xE6C07A;

// Pebble's overall size relative to the design: every font and metric below is multiplied by
// this on top of the display's DPI scale, so the whole surface shrinks in proportion. Pebble is a
// glanceable corner companion, so it is drawn smaller than standard app chrome.
constexpr float UiScale = 0.8f;

// Metrics in design DIPs (before UiScale).
constexpr float StripH = 72;       // the capsule strip: the ring's diameter
constexpr float RingR = 36;
constexpr float PillH = 58;        // the capsule body behind the ring
constexpr float CapsuleH = StripH;
constexpr float CapsuleMinW = 300;
constexpr float CapsuleMaxW = 400;
constexpr float CaptureW = 390;
constexpr float OrbW = 66;
constexpr float PanelW = 404;      // surface width while the list is open
constexpr float PanelInset = 46;   // the list card starts this far in from the free end
constexpr float PanelMaxListH = 420;
constexpr float ScreenMargin = 16; // kept from the top and bottom of the screen
constexpr float ShadowPad = 18;    // transparent border that holds the soft shadow

}  // namespace pebble::theme
