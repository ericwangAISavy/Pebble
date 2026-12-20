#pragma once
#include <cstdint>
#include <string>

namespace pebble {

std::wstring FormatClock(int minuteOfDay);                 // locale short time, e.g. "3:00 PM"
std::wstring FormatDayLabel(int64_t day, int64_t today);   // "Tomorrow" or "Mon, Dec 21"
std::wstring RelativeLabel(int minutes, bool capitalized); // "in 15 min", "In 1 hr 5 min"

}  // namespace pebble
