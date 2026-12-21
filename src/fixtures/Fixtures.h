#pragma once
#include <string>

#include "../model/Tasks.h"

namespace pebble {

enum class FixtureKind { Preview, Empty, LongTitles, Many, Edge, Priorities };

bool ParseFixture(const std::wstring& name, FixtureKind& out);
LocalTime PreviewStart();  // fixed reproducible moment: Fri 2026-12-18, 2:45:00 PM
void LoadFixture(Store& store, FixtureKind kind, int64_t today);

// VOICE FIXTURE — simulated speech for the prototype. No microphone is opened.
struct VoiceFixture {
  std::wstring transcript = L"Buy eggs and milk, then call James tomorrow at three PM";
  bool failNext = false;
  unsigned transcribeMs = 900;
  static float Level(int tick, int bar);  // deterministic 0..1 meter levels
};

}  // namespace pebble
