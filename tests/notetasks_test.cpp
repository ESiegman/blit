// New notes from templates and the daily notes' days (notetemplate.hpp),
// the Tasks tab's rows, what waits for what and a task ticked in its note
// (notetasks.hpp), and the days one that repeats is due (noterepeat.hpp).
#include "notetasks.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

#include "noterepeat.hpp"
#include "notetemplate.hpp"

using namespace blit;

namespace {

int failures = 0;
void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what, got.c_str(), want.c_str());
}

std::string filled(const char* text) {
    const NoteStart s = note_from_template(text, "COP 4020", "2026-12-22", "14:05");
    return s.text + "@" + std::to_string(s.line) + ":" + std::to_string(s.col);
}

NoteTaskIn task(const char* path, const char* text, const char* due, bool done = false, u32 line = 0) {
    NoteTaskIn t;
    t.path = path;
    t.task.text = text;
    t.task.due = due;
    t.task.done = done;
    t.task.line = line;
    return t;
}

// The text with `was` ticked in it.
std::string ticked(std::string text, const char* what, const char* due = "", bool done = false, u32 line = 0) {
    const std::optional<NoteTick> t = note_task_tick(text, task("", what, due, done, line).task, "2026-12-22");
    if (!t) return "none";
    return text.replace(t->from, t->to - t->from, t->put);
}

std::string next(const char* rule, const char* due, const char* today) {
    const std::optional<NoteRepeat> r = note_repeat(rule);
    const NoteNext n = r ? note_repeat_next(*r, due, today) : NoteNext{"no rule", 0};
    return n.day + (n.on ? "@" + std::to_string(n.on) : "");
}

// A line ticked on each of some days, each time as the last left it.
std::string over(std::string line, std::initializer_list<const char*> days) {
    for (const char* day : days) {
        const std::optional<NoteTask> t = note_task_on(line, 0);
        const std::optional<NoteTick> k = t ? note_task_tick(line, *t, day) : std::nullopt;
        if (!k) return "none";
        line.replace(k->from, k->to - k->from, k->put);
    }
    return line;
}

// The tasks of some notes, each with what is said of whether it can be done.
std::string waits(std::initializer_list<std::pair<const char*, const char*>> notes, const char* today = "2026-12-22") {
    std::vector<NoteTaskIn> in;
    for (const auto& [path, text] : notes)
        for (NoteTask& t : note_read(text).tasks) in.push_back({path, std::move(t)});
    std::string out;
    for (const NoteTodo& t : note_todos(std::move(in), today))
        if (t.wait != NoteTodo::kReady || !t.why.empty()) out += t.task.text + (t.wait == NoteTodo::kLoop ? " LOOP " : t.wait == NoteTodo::kWaits ? " waits " : " ready ") + "(" + t.why + ") ";
    return out;
}

std::string rows(std::string_view text, NoteGroup by, bool waiting) {
    std::vector<NoteTaskIn> in;
    for (NoteTask& t : note_read(text).tasks) in.push_back({t.line % 2 ? "b/B.md" : "a.md", std::move(t)});
    std::vector<NoteTodo> tasks = note_todos(std::move(in), "2026-12-22");
    note_todos_sort(&tasks, by);
    std::string out;
    for (const NoteTaskLine& l : note_task_lines(tasks, "2026-12-22", by, waiting)) out += l.heading ? l.name + " " + std::to_string(l.open) + (l.effort ? " " + note_effort_text(l.effort) : "") + ": " : tasks[l.task].task.text + "; ";
    return out;
}

}  // namespace

int main() {
    check("a template filled in, the cursor at the end", filled("# {{title}}\n\n{{date}}, {{weekday}} at {{ Time }}\n"), "# COP 4020\n\n2026-12-22, Tuesday at 14:05\n@3:0");
    check("the cursor where it says", filled("# {{title}}\n- {{cursor}}\n\n## Log\n{{cursor}}"), "# COP 4020\n- \n\n## Log\n@1:2");
    check("other braces are text", filled("{{x}} {{ {{date}} }} {{"), "{{x}} {{ 2026-12-22 }} {{@0:25");
    check("an empty one", filled(""), "@0:0");
    check("a template's file", note_template_file("daily"), "templates/daily.md");
    check("a template or not", std::string(note_is_template("templates/daily.md") ? "yes" : "no") + (note_is_template("Templates/a.md") ? " yes" : " no") + (note_is_template("templates.md") ? " yes" : " no") + (note_is_template("a/templates/b.md") ? " yes" : " no"), "yes yes no no");

    check("the day after a year's last", note_day_plus("2026-12-31", 1), "2027-01-01");
    check("the day before March, in a leap year", note_day_plus("2028-03-01", -1), "2028-02-29");
    check("over a change of the clocks", note_day_plus("2026-03-07", 2) + " " + note_day_plus("2026-11-02", -2), "2026-03-09 2026-10-31");
    check("no day", note_day_plus("2026-02-30", 1) + note_weekday("soon"), "");
    check("a daily note's day", note_day_of("/home/me/Notes/daily/2026-12-22.md") + " " + note_day_of("daily/2026-12-22.md"), "2026-12-22 2026-12-22");
    check("not one", note_day_of("daily/plan.md") + note_day_of("classes/2026-12-22.md") + note_day_of("notdaily/2026-12-22.md") + note_day_of("daily/2026-12-22.txt") + note_day_of(""), "");
    const std::vector<std::string> have = {"2026-12-24", "2026-12-18", "2026-12-15"};
    auto step = [&](const char* from, bool after) { return note_day_step(have, from, "2026-12-22", after); };
    check("before today: the last there is", step("2026-12-22", false), "2026-12-18");
    check("before the first: none", step("2026-12-15", false), "");
    check("after a day: today, there or not", step("2026-12-18", true), "2026-12-22");
    check("after today: the next there is", step("2026-12-22", true), "2026-12-24");
    check("after the last: the day after it", step("2026-12-24", true), "2026-12-25");
    check("and back to today", step("2026-12-24", false), "2026-12-22");

    std::vector<NoteTodo> tasks = note_todos({task("b.md", "Some day", ""), task("b.md", "Second", "2026-12-21", false, 9), task("b.md", "First", "2026-12-21", true, 2), task("a.md", "Oldest", "2025-01-01"),
                                              task("a.md", "Now", "2026-12-22"), task("a.md", "In a week", "2026-12-29"), task("a.md", "Later", "2026-12-30")}, "2026-12-22");
    note_todos_sort(&tasks, NoteGroup::kDue);
    std::string all;
    for (const NoteTaskLine& l : note_task_lines(tasks, "2026-12-22", NoteGroup::kDue, false)) all += l.heading ? l.name + " " + std::to_string(l.open) + ": " : tasks[l.task].task.text + "; ";
    check("the rows, overdue first", all, "Overdue 2: Oldest; First; Second; Today 1: Now; Next 7 days 1: In a week; Later 1: Later; No due date 1: Some day; ");
    check("no tasks, no rows", std::to_string(note_task_lines({}, "2026-12-22", NoteGroup::kDue, true).size()), "0");

    // Efforts added up, by when they are due, by day and by note.
    const char* const some = "- [ ] A due:2026-12-20 effort:1h\n- [ ] B due:2026-12-22 effort:45m\n- [ ] C due:2026-12-22 effort:30m\n- [x] D due:2026-12-22 effort:9h\n- [ ] E due:2026-12-24 id:e\n- [ ] F due:2026-12-25 effort:2h\n- [ ] G needs:e effort:1.5h\n- [ ] H id:h needs:h\n- [ ] I due:2027-01-31 effort:5m";
    check("efforts by when due", rows(some, NoteGroup::kDue, false), "In a loop 1: H; Overdue 1 1h: A; Today 2 1h 15m: C; B; D; Next 7 days 2 2h: E; F; Later 1 5m: I; ");
    check("by day", rows(some, NoteGroup::kDay, true), "In a loop 1: H; Overdue 1 1h: A; Today 2 1h 15m: C; B; D; Thu Dec 24 1: E; Fri Dec 25 1 2h: F; Sun Jan 31 2027 1 5m: I; Waiting 1 1h 30m: G; ");
    check("by note", rows(some, NoteGroup::kNote, false), "In a loop 1: H; a 4 1h 35m: A; C; E; I; b/B 2 2h 45m: B; D; F; ");
    check("by note, with those that wait", rows(some, NoteGroup::kNote, true), "In a loop 1: H; a 5 3h 5m: A; C; E; G; I; b/B 2 2h 45m: B; D; F; ");

    // When one is due again: month ends, leap years.
    check("a week on, two, ten days", next("every:week", "2026-12-28", "2026-12-28") + " " + next("every:2weeks", "2026-12-28", "2026-12-28") + " " + next("every:10days", "2026-12-28", "2026-12-28"), "2027-01-04 2027-01-11 2027-01-07");
    check("a month's last day", next("every:month", "2026-01-31", "2026-01-31"), "2026-02-28@31");
    check("and back to it", next("every:month@31", "2026-02-28", "2026-02-28") + " " + next("every:month@31", "2026-03-31", "2026-04-01"), "2026-03-31 2026-04-30");
    check("in a leap year", next("every:month", "2028-01-30", "2028-01-30") + " " + next("every:day", "2028-02-28", "2028-02-28") + " " + next("every:day", "2100-02-28", "2100-02-28"), "2028-02-29@30 2028-02-29 2100-03-01");
    check("a leap day's year", next("every:year", "2028-02-29", "2028-02-29") + " " + next("every:year@29", "2029-02-28", "2029-02-28") + " " + next("every:year@29", "2031-02-28", "2031-02-28") + " " + next("every:4years", "2028-02-29", "2028-02-29"), "2029-02-28@29 2030-02-28 2032-02-29 2032-02-29");
    check("over a year's end", next("every:month", "2026-12-31", "2026-12-31") + " " + next("every:3months", "2026-11-30", "2026-11-30"), "2027-01-31 2027-02-28@30");
    check("late: those missed are passed over", next("every:week", "2026-12-01", "2026-12-22") + " " + next("every:week", "2026-12-01", "2026-12-23") + " " + next("every:month", "2026-01-31", "2026-06-15") + " " + next("every:day", "0001-01-01", "2026-12-22"), "2026-12-29 2026-12-29 2026-06-30@31 2026-12-23");
    check("early: the one after", next("every:week", "2026-12-28", "2026-12-22") + " " + next("every:month", "2027-01-31", "2026-12-22"), "2027-01-04 2027-02-28@31");
    check("from the day it is done", next("after:week", "2026-12-01", "2026-12-22") + " " + next("after:month", "2026-12-01", "2027-01-31") + " " + next("after:3days", "", "2028-02-27"), "2026-12-29 2027-02-28 2028-03-01");
    check("on days of the week", next("every:mon,thu", "2026-12-21", "2026-12-21") + " " + next("every:weekday", "2026-12-25", "2026-12-25") + " " + next("every:sun", "2026-12-20", "2026-12-22") + " " + next("every:tue", "2026-12-22", "2026-12-22"), "2026-12-24 2026-12-28 2026-12-27 2026-12-29");
    check("no day yet: from today", next("every:month", "", "2026-12-22") + " " + next("every:month@31", "", "2026-12-22"), "2027-01-22 2026-12-31");
    check("past the last year", next("every:year", "9999-12-31", "2026-12-22"), "");
    check("in words", note_repeat_text(*note_repeat("every:2weeks")) + ", " + note_repeat_text(*note_repeat("every:month@31")) + ", " + note_repeat_text(*note_repeat("every:sun,mon")) + ", " + note_repeat_text(*note_repeat("after:day")) + ", " + note_repeat_text(*note_repeat("after:3days")), "every 2 weeks, every month on day 31, every Mon, Sun, a day after it is done, 3 days after it is done");
    // The changes of the clocks, where days are 23 and 25 hours long, and where one was left out.
    const char* const was = std::getenv("TZ");
    const std::string zone = was ? was : "";
    for (const char* tz : {"America/New_York", "Pacific/Apia", "Africa/Cairo", "UTC"}) {
        ::setenv("TZ", tz, 1);
        ::tzset();
        check(tz, next("every:day", "2026-03-07", "2026-03-07") + " " + next("every:day", "2026-03-08", "2026-03-08") + " " + next("every:week", "2026-10-26", "2026-10-26") + " " + next("every:day", "2026-11-01", "2026-11-01") + " " + next("every:day", "2011-12-29", "2011-12-29") + " " + next("after:day", "", "2026-04-23"),
              "2026-03-08 2026-03-09 2026-11-02 2026-11-02 2011-12-30 2026-04-24");
    }
    if (was) ::setenv("TZ", zone.c_str(), 1);
    else ::unsetenv("TZ");
    ::tzset();

    // One that repeats, ticked: moved on in its line, and a habit's count.
    check("moved on", over("- [ ] Rent every:month due:2026-01-31 \r\n", {"2026-01-31"}), "- [ ] Rent every:month@31 due:2026-02-28 done:2026-01-31 \r\n");
    check("month after month", over("- [ ] Rent every:month due:2026-01-31", {"2026-01-31", "2026-02-27", "2026-03-31"}), "- [ ] Rent every:month@31 due:2026-04-30 done:2026-03-31");
    check("the first time gives it a day", over("- [ ] Water after:3days, well", {"2026-12-22"}), "- [ ] Water after:3days, well due:2026-12-25 done:2026-12-22");
    check("a habit", over("- [ ] Scales every:day streak:0", {"2026-12-22", "2026-12-23", "2026-12-24"}), "- [ ] Scales every:day streak:3 due:2026-12-25 done:2026-12-24");
    check("a day missed: from one again", over("- [ ] Scales every:day streak:3 due:2026-12-25 done:2026-12-24", {"2026-12-26"}), "- [ ] Scales every:day streak:1 due:2026-12-27 done:2026-12-26");
    check("on its due day still in a row", over("- [ ] Run every:mon,thu streak:9 due:2026-12-24", {"2026-12-24"}), "- [ ] Run every:mon,thu streak:10 due:2026-12-28 done:2026-12-24");
    const NoteTask habit = *note_task_on("- [ ] Scales every:day due:2026-12-22 streak:12", 0);
    check("in a row until its day has passed", std::to_string(note_streak(habit, "2026-12-22")) + " " + std::to_string(note_streak(habit, "2026-12-23")), "12 0");
    check("no more days: ticked for good", over("- [ ] a every:year due:9999-12-31", {"2026-12-22"}), "- [x] a every:year due:9999-12-31");
    {
        const std::string before = "x\n- [ ] Scales every:day due:2026-12-22 streak:4\n- [ ] b\n";
        const std::optional<NoteTask> t = note_task_on(before, 1);
        const std::optional<NoteTick> k = t ? note_task_tick(before, *t, "2026-12-22") : std::nullopt;
        std::string text = before;
        if (k) text.replace(k->from, k->to - k->from, k->put);
        check("what it says of it", k ? k->again + " " + std::to_string(k->streak) : "", "2026-12-23 5");
        const std::optional<NoteTask> now = note_task_on(text, 1);
        const std::string more = "New\n" + text;
        const std::optional<NoteTick> back = k && now ? note_task_back(more, *now, *k) : std::nullopt;
        check("put back as it was, where it is now", back ? std::string(more).replace(back->from, back->to - back->from, back->put) : "none", "New\n" + before);
        check("changed since: not put back", k && now && note_task_back(before, *now, *k) ? "yes" : "no", "no");
        check("no task on a line", note_task_on(before, 0) || note_task_on(before, 9) ? "yes" : "no", "no");
    }

    // What waits for what.
    check("until it is done", waits({{"a.md", "- [ ] Lexer id:lex\n- [ ] Parser needs:lex id:parse\n- [ ] Docs needs:LEX,parse"}}), "Parser waits (Waits for: Lexer) Docs waits (Waits for: Lexer, Parser) ");
    check("done: free", waits({{"a.md", "- [x] Lexer id:lex\n- [ ] Parser needs:lex id:parse\n- [ ] Docs needs:lex,parse"}}), "Docs waits (Waits for: Parser) ");
    check("in another note", waits({{"a.md", "- [ ] Lexer id:lex"}, {"b.md", "- [ ] Parser needs:lex"}}), "Parser waits (Waits for: Lexer) ");
    check("its own note's first", waits({{"a.md", "- [ ] Other id:lex"}, {"b.md", "- [ ] Parser needs:lex\n- [x] Lexer id:lex"}}), "");
    check("all that have it", waits({{"a.md", "- [ ] One id:lab"}, {"b.md", "- [x] Two id:lab"}, {"c.md", "- [ ] Three id:lab"}, {"d.md", "- [ ] Report needs:lab"}}), "Report waits (Waits for: One, Three) ");
    check("one that is not there: said, and not waited for", waits({{"a.md", "- [ ] Parser needs:lxe,x\n- [ ] b id:b\n- [ ] c needs:gone,b"}}), "Parser ready (No task has id:lxe, nor id:x) c waits (Waits for: b. No task has id:gone) ");
    check("a loop, and one that needs it", waits({{"a.md", "- [ ] A id:a needs:b\n- [ ] B id:b needs:c"}, {"b.md", "- [ ] C id:c needs:a\n- [ ] D needs:a\n- [ ] E id:e"}}), "A LOOP (In a loop: a needs b needs c needs a) B LOOP (In a loop: b needs c needs a needs b) C LOOP (In a loop: c needs a needs b needs c) D waits (Waits for: A) ");
    check("one that needs itself", waits({{"a.md", "- [ ] A id:a needs:a"}}), "A LOOP (In a loop: a needs a) ");
    check("one between two loops is in neither", waits({{"a.md", "- [ ] A id:a needs:a\n- [ ] M id:m needs:a\n- [ ] Z id:z needs:z,m"}}), "A LOOP (In a loop: a needs a) M waits (Waits for: A) Z LOOP (In a loop: z needs z) ");
    check("one of them done: no loop", waits({{"a.md", "- [x] A id:a needs:b\n- [ ] B id:b needs:a"}}), "");
    const char* const weekly = "- [ ] Shop id:shop every:sat due:2026-12-26 done:2026-12-19\n- [ ] Cook needs:shop";
    check("one that repeats: done until it is due again", waits({{"a.md", weekly}}, "2026-12-25") + "/" + waits({{"a.md", weekly}}, "2026-12-26"), "/Cook waits (Waits for: Shop) ");
    check("never done yet: waited for", waits({{"a.md", "- [ ] Shop id:shop every:sat due:2026-12-26\n- [ ] Cook needs:shop"}}), "Cook waits (Waits for: Shop) ");
    {
        std::vector<NoteTaskIn> chain;  // (a long one ends)
        for (int i = 0; i < 20000; ++i) {
            chain.push_back(task("a.md", "t", ""));
            chain.back().task.id = std::to_string(i);
            chain.back().task.needs = {std::to_string(i + 1)};
        }
        const std::vector<NoteTodo> out = note_todos(std::move(chain), "2026-12-22");
        check("a long chain", std::to_string(std::ranges::count(out, NoteTodo::kWaits, &NoteTodo::wait)) + " " + out.back().why, "19999 No task has id:20000");
    }

    const std::string note = "# A\n- [ ] Read due:2026-01-20\n  * [x] Done\r\n```\n- [ ] Read due:2026-01-20\n```\n> 1. [ ] Same\n- [ ] Same\n";
    check("ticked", ticked(note, "Read", "2026-01-20").substr(0, 33), "# A\n- [x] Read due:2026-01-20\n  *");
    check("only that byte", std::to_string(ticked(note, "Read", "2026-01-20").size()), std::to_string(note.size()));
    check("its tick taken away", ticked("* [X] Done\r\n", "Done", "", true), "* [ ] Done\r\n");
    check("of two the same, the nearest", ticked("- [ ] Same\n\n\n- [ ] Same\n", "Same", "", false, 4), "- [ ] Same\n\n\n- [x] Same\n");
    check("moved down since", ticked("New\nlines\n- [ ] Same\n", "Same"), "New\nlines\n- [x] Same\n");
    check("ticked by something else: none", ticked("- [x] Same\n", "Same"), "none");
    check("another day now: none", ticked("- [ ] Same due:2026-01-21\n", "Same", "2026-01-20"), "none");
    check("in code: none", ticked("```\n- [ ] Same\n```\n", "Same"), "none");

    if (failures) return std::printf("%d failed\n", failures), 1;
    std::printf("notetasks: all passed\n");
    return 0;
}
