#pragma once
#include <cstdint>

namespace pebble {

// Local wall-clock time split into a civil day number and seconds of that day.
struct LocalTime {
  int64_t day = 0;  // days since 1970-01-01 (local calendar)
  int sec = 0;      // 0..86399
  int ms = 0;       // 0..999
  int Minute() const { return sec / 60; }
};

int64_t DaysFromCivil(int y, unsigned m, unsigned d);
void CivilFromDays(int64_t z, int& y, unsigned& m, unsigned& d);
uint32_t MsUntilNextMinute(const LocalTime& t);

class Clock {
 public:
  virtual ~Clock() = default;
  virtual LocalTime Now() const = 0;
  virtual bool IsPreview() const { return false; }
  virtual void Advance(int /*seconds*/) {}
};

class SystemClock final : public Clock {
 public:
  LocalTime Now() const override;
};

// Reproducible clock: starts at a fixed local time, then runs (or stays frozen).
class PreviewClock final : public Clock {
 public:
  PreviewClock(LocalTime start, bool frozen);
  LocalTime Now() const override;
  bool IsPreview() const override { return true; }
  void Advance(int seconds) override { advanceSec_ += seconds; }

 private:
  LocalTime start_;
  bool frozen_;
  uint64_t startTick_;
  int64_t advanceSec_ = 0;
};

}  // namespace pebble
