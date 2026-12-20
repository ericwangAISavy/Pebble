#include "Time.h"

#include <windows.h>

namespace pebble {

// Howard Hinnant's civil-date algorithms.
int64_t DaysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

void CivilFromDays(int64_t z, int& y, unsigned& m, unsigned& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = static_cast<int>(yoe + era * 400) + (m <= 2);
}

uint32_t MsUntilNextMinute(const LocalTime& t) {
  return static_cast<uint32_t>(60000 - ((t.sec % 60) * 1000 + t.ms));
}

LocalTime SystemClock::Now() const {
  SYSTEMTIME st;
  GetLocalTime(&st);
  LocalTime t;
  t.day = DaysFromCivil(st.wYear, st.wMonth, st.wDay);
  t.sec = st.wHour * 3600 + st.wMinute * 60 + st.wSecond;
  t.ms = st.wMilliseconds;
  return t;
}

PreviewClock::PreviewClock(LocalTime start, bool frozen)
    : start_(start), frozen_(frozen), startTick_(GetTickCount64()) {}

LocalTime PreviewClock::Now() const {
  const int64_t elapsedMs = frozen_ ? 0 : static_cast<int64_t>(GetTickCount64() - startTick_);
  int64_t totalMs = static_cast<int64_t>(start_.sec) * 1000 + start_.ms + elapsedMs + advanceSec_ * 1000;
  int64_t day = start_.day;
  const int64_t msPerDay = 86400LL * 1000;
  while (totalMs < 0) { totalMs += msPerDay; --day; }
  day += totalMs / msPerDay;
  totalMs %= msPerDay;
  LocalTime t;
  t.day = day;
  t.sec = static_cast<int>(totalMs / 1000);
  t.ms = static_cast<int>(totalMs % 1000);
  return t;
}

}  // namespace pebble
