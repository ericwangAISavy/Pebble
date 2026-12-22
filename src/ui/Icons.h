#pragma once
#include <cstdint>

#include "Gfx.h"

namespace pebble {

// Pebble's orbital mark: a periwinkle pebble with a check, circled by a thin orbit.
void DrawMark(Gfx& g, float cx, float cy, float size);

// What the edge orb shows: the engine Pebble will use for its next sort, or Pebble itself when none
// is set up. The one place that maps an engine to its artwork and optical size.
enum class Identity { Pebble = 0, Claude = 1, Codex = 2 };
// Draws the identity centred on (cx, cy) inside a box of `box` DIPs (each logo has its own optical
// size within it, so all three carry the same visual weight). Falls back to DrawMark if the
// artwork can't be loaded.
void DrawIdentity(Gfx& g, Identity id, float cx, float cy, float box, float a = 1.f);

void IconMic(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a = 1.f, float w = 1.6f);
void IconClock(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a = 1.f, float w = 1.5f);
void IconPin(Gfx& g, float cx, float cy, float s, uint32_t rgb, bool filled, float w = 1.5f);
void IconMinus(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a = 1.f, float w = 1.6f);
void IconPlus(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a = 1.f, float w = 1.6f);
void IconCheck(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a = 1.f, float w = 1.8f);
void IconChevron(Gfx& g, float cx, float cy, float s, bool down, uint32_t rgb, float a = 1.f, float w = 1.5f);
void IconX(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a = 1.f, float w = 1.6f);
// Two arrows chasing each other: comes back on its own.
void IconRepeat(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a, float w);
void IconRetry(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a = 1.f, float w = 1.5f);
void ProgressRing(Gfx& g, float cx, float cy, float r, float fraction, uint32_t rgb, float w = 2.f);
// The capsule's progress arc: a faint track, then a cyan arc with a soft glow, starting at the top.
void ArcRing(Gfx& g, float cx, float cy, float r, float fraction, float w, float a = 1.f);
// Daily progress: one segment per task (2..16 tasks, else a continuous ring) filling clockwise from
// the top in a cyan-to-violet sweep, with a soft glow and a bright tip while a segment is filling.
// lift 0..1 brightens the track (hover). full 0..1 adds the "all done" halo.
void ProgressRing(Gfx& g, float cx, float cy, float r, float w, float fraction, int segments, float a, float lift,
                  float full);
// The ring's disc: lit from above (a brighter upper rim and a faint dome sheen), so it reads as raised.
void RingDisc(Gfx& g, float cx, float cy, float r, float a, float lift);
// Voice waveform: five rounded bars.
void IconWave(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a = 1.f);
// Indeterminate spinner: an arc of the given length turned to phase (0..1).
void Spinner(Gfx& g, float cx, float cy, float r, float phase, uint32_t rgb, float w = 2.f, float a = 1.f);

}  // namespace pebble
