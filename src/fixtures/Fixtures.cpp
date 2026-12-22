#include "Fixtures.h"

#include <cmath>

namespace pebble {

bool ParseFixture(const std::wstring& n, FixtureKind& out) {
  if (n == L"preview") out = FixtureKind::Preview;
  else if (n == L"empty") out = FixtureKind::Empty;
  else if (n == L"long") out = FixtureKind::LongTitles;
  else if (n == L"many") out = FixtureKind::Many;
  else if (n == L"edge") out = FixtureKind::Edge;
  else if (n == L"priorities") out = FixtureKind::Priorities;
  else return false;
  return true;
}

LocalTime PreviewStart() {
  LocalTime t;
  t.day = DaysFromCivil(2026, 12, 18);
  t.sec = 14 * 3600 + 45 * 60;
  return t;
}

namespace {
struct Cats { int work, shopping, personal; };

Cats AddCategories(Store& s) {
  Cats c;
  c.work = s.AddCategory(L"Work", 0xB3A1FA);
  c.shopping = s.AddCategory(L"Shopping", 0x82DCC6);
  c.personal = s.AddCategory(L"Personal", 0xF1AF8D);
  return c;
}

Task& Today(Store& s, const wchar_t* title, int cat, int64_t today, int minute = -1) {
  Task& t = s.Add(title, cat);
  t.hasDay = true;
  t.day = today;
  if (minute >= 0) {
    t.hasTime = true;
    t.minute = minute;
  }
  return t;
}
}  // namespace

void LoadFixture(Store& s, FixtureKind kind, int64_t today) {
  s.Clear();
  const Cats c = AddCategories(s);
  if (kind == FixtureKind::Empty) return;

  // Deadlines, periods, priority and urgency at the preview moment (Fri Dec 18, 2:45 PM).
  if (kind == FixtureKind::Priorities) {
    auto due = [&](const wchar_t* title, int cat, int64_t dueDay, int64_t created, int priority) -> Task& {
      Task& t = s.Add(title, cat);
      t.hasDue = true;
      t.dueDay = dueDay;
      t.createdDay = created;
      t.priority = priority;
      return t;
    };
    due(L"Pay electricity bill", c.personal, today - 1, today - 12, kMedium);
    Task& report = due(L"Send the Q3 report", c.work, today, today - 3, kHigh);
    report.hasDueTime = true;
    report.dueMinute = 17 * 60;
    report.aiSet = kSetDue | kSetPriority | kSetCategory;
    due(L"Renew passport", c.personal, today + 2, today - 10, kMedium);
    Task& deck = due(L"Finish the board deck", c.work, today + 6, today - 2, kHigh);
    deck.hasStart = true;
    deck.startDay = today - 2;
    deck.aiSet = kSetDue | kSetPriority | kSetCategory;
    Today(s, L"Call James", c.personal, today, 15 * 60);
    Today(s, L"Review prototype", c.work, today);
    Task& coffee = Today(s, L"Buy coffee", c.shopping, today);
    coffee.priority = kLow;
    coffee.aiSet = kSetPriority | kSetCategory;
    due(L"Plan the team offsite", c.work, today + 28, today, kMedium);
    Task& tax = s.Add(L"Sort out tax documents", c.personal);
    tax.priority = kHigh;
    // Repeating: later today, already ticked, and not today (Friday).
    Task& hours = due(L"Log my hours", c.work, today, today - 9, kMedium);
    hours.hasDueTime = true, hours.dueMinute = 18 * 60, hours.repeat = kWeekdays;
    Task& vitamins = due(L"Take vitamins", c.personal, today, today - 9, kMedium);
    vitamins.hasDueTime = true, vitamins.dueMinute = 9 * 60, vitamins.repeat = kEveryDay;
    vitamins.done = true, vitamins.doneDay = today;
    Today(s, L"Water the plants", c.personal, today + 3).repeat = 1;  // every Monday
    return;
  }

  if (kind == FixtureKind::LongTitles) {
    Today(s, L"Review the prototype build against the reference captures and file every visual gap", c.work, today);
    Today(s, L"Send proposal", c.work, today);
    Today(s, L"Call James about the vendor contract renewal and the revised delivery schedule", c.personal, today, 15 * 60);
    Today(s, L"Coffee beans — the medium roast from the place on Harbour Street, two bags", c.shopping, today);
    return;
  }

  Today(s, L"Review prototype", c.work, today);
  Today(s, L"Send proposal", c.work, today);
  Today(s, L"Call James", c.personal, today, 15 * 60);
  Today(s, L"Coffee beans", c.shopping, today);

  if (kind == FixtureKind::Many) {
    const wchar_t* work[] = {L"Prepare sprint notes", L"Reply to design feedback", L"Update roadmap slide",
                             L"Book room for retro", L"Draft release checklist", L"Merge accessibility fixes",
                             L"Check analytics export", L"Plan onboarding session"};
    const wchar_t* shop[] = {L"Eggs", L"Milk", L"Dish soap", L"Batteries (AA)", L"Birthday card", L"Olive oil"};
    const wchar_t* pers[] = {L"Renew library books", L"Water the plants", L"Book dentist", L"Pay electricity bill",
                             L"Pick up dry cleaning", L"Text Mum back"};
    for (int i = 0; i < 8; ++i) Today(s, work[i], c.work, today, i == 2 ? 16 * 60 + 30 : (i == 5 ? 13 * 60 : -1));
    for (auto* t : shop) Today(s, t, c.shopping, today);
    for (int i = 0; i < 6; ++i) Today(s, pers[i], c.personal, today, i == 3 ? 17 * 60 + 15 : -1);
    Task& y = Today(s, L"Submit expense report", c.work, today - 1);
    (void)y;
    Today(s, L"Team lunch", c.work, today + 1, 12 * 60 + 30);
    Today(s, L"Call the landlord", c.personal, today + 1, 10 * 60);
    Today(s, L"Quarterly review prep", c.work, today + 3);
    s.Add(L"Learn a new recipe", c.personal);  // unscheduled
    s.Add(L"Look into standing desk", kInboxId);
  }
}

float VoiceFixture::Level(int tick, int bar) {
  const double t = tick * 0.55 + bar * 1.3;
  const double v = 0.5 + 0.32 * std::sin(t) + 0.18 * std::sin(t * 2.7 + bar);
  return static_cast<float>(v < 0.08 ? 0.08 : (v > 1 ? 1 : v));
}

}  // namespace pebble
