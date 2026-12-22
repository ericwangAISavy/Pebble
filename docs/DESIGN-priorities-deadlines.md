# Milestone 4: Deadlines, priorities and urgency

Status: proposal, waiting for approval. Nothing is built yet.

## The idea in one line

A task gets three new things. It can run **over a period** and end at a **deadline**. It has a **priority** (High, Medium or Low). From those two, Pebble works out whether it is **urgent** right now, unless you say otherwise. The AI fills all of this in from what you type or say. You can change any of it, and Pebble never undoes a change you made.

## 1. What a task holds

| Field | Meaning | Example |
|---|---|---|
| `when` (existing `day` + `minute`) | When you plan to do it: one day, optionally a time | "call James tomorrow at 3" |
| `start` (new, optional day) | The first day of its period | "this week" starts Monday |
| `due` (new, optional day + optional time) | The deadline: it must be done by then | "send the report by Friday 5pm" |
| `priority` (new) | High, Medium or Low. Medium is the default | "important", "critical", "whenever" |
| `urgency` (new) | Auto, Urgent or Not urgent. Auto is the default | "ASAP", "no rush" |
| `set_by` (new) | Who set each field: AI, you, or an explicit tag | Pebble's own bookkeeping |

`when` and `due` are different things. "Call James tomorrow at 3" is a plan, and missing it is not a failure. "Pay rent by the 1st" is a deadline. Most apps mix the two, so either everything looks overdue or nothing does. Pebble keeps them apart and shows them differently.

A **period** is `start` to `due`, for example "finish the slides this week" or "renew passport before March". A period task with no `start` begins on the day it was captured.

## 2. Urgency is calculated, not guessed

With urgency set to Auto, a task becomes urgent when either of these is true:
- its deadline has passed, or is today;
- the time left is less than a quarter of its period, with a floor of 1 day and a ceiling of 3 days.

A short task (a period of 4 days or less) whose deadline has a time waits instead until **2 hours before it**, so a day full of timed deadlines doesn't fill Now from midnight. A planned time does the same for the lane: the task moves to Now 2 hours before it, whatever its priority, and stays there if missed. "Not urgent" by hand still wins.

Examples:
- A 2-week project becomes urgent about 3 days before its deadline.
- A task due tomorrow with no time is urgent from today. Due tomorrow at 5 PM, it is urgent from 3 PM tomorrow.
- A task with no deadline is never urgent unless you or the AI said so ("ASAP", "urgent").

This mirrors how people feel deadlines: short tasks press late, long projects press earlier. You can always set Urgent or Not urgent by hand, and that choice sticks.

## 3. One clear order: what to do next

Every open task gets a rank. The list, the capsule's "current task" and the progress ring all use the same rank, so they never disagree.

1. **Overdue**: past its deadline.
2. **Urgent and High**
3. **Urgent and Medium**
4. **High, not urgent**: the important work that only gets done if it is protected.
5. **Urgent and Low**
6. **Medium**
7. **Low**

Ties are broken by: earlier deadline, then earlier planned time, then your manual order. A timed task starting within the hour always becomes the capsule's current task, as it does today. A meeting at 3 beats an important report due Friday.

This is the Eisenhower matrix (urgent and important first) with one deliberate change. "Important, not urgent" (4) sits above "urgent but low" (5). The work that matters most rarely shouts, and Pebble shouldn't bury it under small fires.

## 4. Which view shows what

- **Today**: everything planned for today or earlier, everything due today or overdue, every urgent task, and period tasks whose period includes today.
- **Upcoming**: everything with a future plan or deadline, grouped by day, with deadline days marked.
- **All**: everything.
- The **progress ring** counts what Today shows. A period task counts once, on the day you finish it, so a two-week project doesn't add to the ring every day.

The list gets a **Group by** choice in the Today menu:
- **Priority** (the default): sections "Now" (ranks 1–3), "Next" (4–5) and "Later" (6–7).
- **List**: by category, as now.

## 5. The AI's part

The sorter's reply gains four fields per item: `priority`, `urgent`, `start` and `due`. The rules are written to stop guessing:
- `due` is set only for deadline words: by, before, due, deadline, until, no later than, end of. "Tomorrow at 3" stays a plan.
- "This week", "this month" and "over the weekend" become periods: `start` plus `due`.
- `priority` is High only for words like important, critical, must or big deal, and Low only for whenever, someday, if I have time or no rush. Otherwise it is Medium. This keeps Medium from becoming meaningless.
- `urgent` is true only for urgent, ASAP, right away, today no matter what or similar. It is false for "no rush". Otherwise it is left to Auto.
- Each field also comes back as "stated" or "assumed". Only stated values can push a task above Medium or mark it urgent.

Pebble then checks the reply, as it already does for titles:
- dates must exist and sit within 2 years;
- the deadline can't be before the start;
- a date or time is kept only if the note actually contains a date or time word.

The existing guard against invented items stays.

The test sentence still has to give 2 Shopping items and 1 Personal call, with only the call dated. A new acceptance test: "Finish the board deck by Friday, it's critical, and buy coffee whenever" gives:
- *Finish the board deck*: Work, High, due Friday;
- *Buy coffee*: Shopping, Low, no date.

## 6. Typing it yourself, with no AI

Tags work offline and skip the AI entirely, like `#work` does today:
- `!high`, `!med`, `!low` (or `!!` for High) set the priority.
- `!urgent` marks the task urgent.
- `^fri`, `^tomorrow`, `^12/31` or `^"next week"` set the deadline.

Example: `#work Review PR !high ^fri`.

A small local date reader handles these words without the AI: today, tomorrow, weekday names, "next week", "end of month", M/D and "in 3 days". It is also the fallback whenever the AI is unavailable.

## 7. Changing things by hand

You can change anything in three ways, from quickest to fullest.

1. **Point at a row**: a "⋯" button slides in at its right end and opens the task menu. Clicking the deadline chip opens just the deadline choices.
2. **Right-click a row**, or press the Menu key on it, for the task menu: Priority, Deadline, Urgency (Automatic shows its reason), Move to, Edit details…, and Delete. There are no shortcut keys; Undo is on the message each change shows.
3. **Press Enter or double-click a row** to open **Task details** beside the list. (Built as a small window styled like Settings rather than a sheet inside the list: its native fields give typing, IME, screen readers and keyboard navigation for free.) It holds:
   - the title;
   - Priority: High, Medium, Low;
   - Urgency: Automatic, Urgent, Not urgent, with the reason underneath ("Becomes urgent Tuesday");
   - Deadline: type it ("fri 5pm", "12/31", "next week") and it reads back as you type, or use Today, Tomorrow, This week, Next week or Clear;
   - Starts: an optional start, which makes the task a period ("Day 3 of 6");
   - Plan to do it: the planned day and time;
   - List.

   Every change saves at once and the capsule offers Undo. Esc or Done closes it, keeping what was typed. Space still ticks a focused task off.

Anything you change is marked "set by you". The AI never overwrites it, and an AI field appears in the editor with a faint "AI" tag until you touch it. That way you can always tell a guess from a decision.

## 8. How rows show it

The list stays calm, so most rows show at most two small marks.
- **Priority**:
  - High: the check ring turns gold and slightly heavier (a dot before the title crowded the urgent bar).
  - Medium: nothing, to keep the list quiet.
  - Low: the title in a softer tone.
- **Urgent**: said in words, by the Now group and the deadline chip; an "Urgent" chip when there is no deadline. The row's left edge carries no colour codes (the earlier bars needed explaining). The capsule's task has a slightly heavier title.
- **Deadline chip**, on the right:
  - "Due Fri" when it is far off;
  - "Due 5 PM" on the day itself;
  - "2 days left" once urgent;
  - "Overdue 1 day" in the overdue colour.
- **Period tasks**: a hairline under the title fills from left to right as the period passes. You can see "I'm 70% through the time for this" without reading anything. It shows only while the period is running and at least two days long; once a task is due today or overdue, the chip says it.
- **Capsule**:
  - the current task's second line shows its deadline ("Due today 5 PM") instead of its list when it has one;
  - the orb's existing "due" glow also comes on when a deadline is within the hour.

Colours keep their meaning. Red-orange is only for overdue, amber is for High, and warm orange is for urgent. All three pass contrast checks against the dark glass, and high-contrast mode swaps them for icons with text labels.

## 9. Storage

The database moves to schema version 4. The migration adds these columns to `tasks`:
- `start_day`
- `due_day`, `due_minute`
- `priority` (1–3, default 2)
- `urgency` (0 Auto, 1 Urgent, 2 Not urgent)
- `set_by` (bit flags: fields you set yourself)
- `ai_set` (bit flags: fields the AI filled in, shown with the "AI" tag)

Existing tasks become Medium, Auto, with no deadline, so nothing changes for them until you edit them. The original capture is still saved first, so nothing is lost if anything fails.

## 10. Checks

- **Unit tests**:
  - urgency rule edges: 1-day floor, 3-day cap, the quarter rule, deadline today, overdue;
  - rank order for every pair of ranks;
  - local date words across month and year ends;
  - the 3→4 migration on a copy of a real database;
  - checking the AI reply: a deadline without a date word is dropped, a deadline before its start is rejected;
  - explicit tags.
- **Self-test**: `Pebble.exe --shots --fixture=priorities --out=<folder>` captures every row state, the view menu, the hover button and Task details. It also checks typing a deadline, the Low priority segment, Undo, and Delete then Undo. It drives Pebble directly, so moving the mouse can't spoil it.
- **Real AI runs**: the two acceptance sentences through your Claude Code. Each run uses your Claude plan, so I'll ask first.

## 11. Your own order (moving tasks by hand)

- **Pick up:** press anywhere on an open task and move. The row lifts and follows the pointer, the others glide aside, and a faint outline marks where it will land. Esc, or anything else taking the mouse, puts it back. Dragging Pebble itself still works from its header, the capsule and empty space.
- **Edges:** near the top or bottom the list scrolls. Past the last group, the next empty one (Next, Later) opens; past the first, the one above.
- **Another group:** in Now / Next / Later the task is kept where you put it, and its priority and deadline don't change. By list, it joins that list. In Upcoming, it's planned for that day; its deadline stays.
- **One order, every view:** `place` is shared. A move shifts a task only as far as the drop needs.
- **New tasks** go after the last task that outranks them, so your arrangement stays put.
- **It lets go when it should:** once a task becomes more pressing than when you placed it (it turns urgent or overdue), it rises by itself. Setting its priority, urgency or deadline by hand also decides its lane again.
- **From the task menu:** Move up / Move down. **Undo** covers every move. The task menu has "Sort everything automatically".
- **Storage:** schema version 5 adds `place`, `lane` and `place_lane`; 0 means Pebble sorts the task.
- **Check:** `Pebble.exe --drag --fixture=priorities --out=<folder>` uses its own pointer, and measures each frame.

## Order of work

1. Model, ranking, urgency and migration, with unit tests.
2. AI fields, checks and local tags, with unit tests and real runs.
3. Row visuals and Group by.
4. Hover controls and the right-click menu.
5. The in-list editor.
6. Self-test, visual review, then you try it.

## 12. Repeating tasks

A repeating task is an ordinary task with one more field: the weekdays it repeats on (`repeat_days`, schema 6).

- There is only ever one copy. `RollRepeat` puts its plan and deadline on today, or on the next day it repeats, and opens it again if it was ticked on another day. It runs whenever Pebble draws, so nothing has to happen at midnight and a PC that was off catches up by itself.
- A missed day is left behind: it is late until midnight, then the next one takes its place.
- It is in Today only on its days, always in All, and never in Upcoming, where a daily task would fill every day.
- Added after its time has passed ("every day by 9am" at 2 PM), it starts the next day.
- Set it by typing or saying "every day", "every weekday" or "every Mon and Thu", with "by 9am" (deadline) or "at 9am" (plan), or from the task menu's Repeat.
- Left out on purpose: monthly and every-other-week repeats, a history of days done, and "just this one" edits.
