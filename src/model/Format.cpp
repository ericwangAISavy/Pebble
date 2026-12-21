#include "Format.h"

#include <windows.h>

#include "Time.h"

namespace pebble {

std::wstring FormatClock(int minuteOfDay) {
  SYSTEMTIME st{};
  st.wYear = 2026;
  st.wMonth = 1;
  st.wDay = 1;
  st.wHour = static_cast<WORD>(minuteOfDay / 60);
  st.wMinute = static_cast<WORD>(minuteOfDay % 60);
  wchar_t buf[64];
  if (GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, buf, 64) > 0) return buf;
  return std::to_wstring(st.wHour) + L":" + (st.wMinute < 10 ? L"0" : L"") + std::to_wstring(st.wMinute);
}

std::wstring FormatDayLabel(int64_t day, int64_t today) {
  if (day == today) return L"Today";
  if (day == today + 1) return L"Tomorrow";
  int y;
  unsigned m, d;
  CivilFromDays(day, y, m, d);
  SYSTEMTIME st{};
  st.wYear = static_cast<WORD>(y);
  st.wMonth = static_cast<WORD>(m);
  st.wDay = static_cast<WORD>(d);
  wchar_t buf[64];
  if (GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, L"ddd, MMM d", buf, 64, nullptr) > 0) return buf;
  return std::to_wstring(m) + L"/" + std::to_wstring(d);
}

std::wstring FormatDate(int64_t day, const wchar_t* picture) {
  int y;
  unsigned m, d;
  CivilFromDays(day, y, m, d);
  SYSTEMTIME st{};
  st.wYear = static_cast<WORD>(y);
  st.wMonth = static_cast<WORD>(m);
  st.wDay = static_cast<WORD>(d);
  wchar_t buf[64];
  if (GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, picture, buf, 64, nullptr) > 0) return buf;
  return std::to_wstring(m) + L"/" + std::to_wstring(d);
}

std::wstring RelativeLabel(int minutes, bool capitalized) {
  std::wstring s = capitalized ? L"In " : L"in ";
  if (minutes < 60) return s + std::to_wstring(minutes) + L" min";
  const int h = minutes / 60, m = minutes % 60;
  s += std::to_wstring(h) + L" hr";
  if (m) s += L" " + std::to_wstring(m) + L" min";
  return s;
}

}  // namespace pebble
