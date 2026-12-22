// New notes from templates and the daily notes' days (notetemplate.hpp),
// and the Tasks tab's rows and a task ticked in its note (notetasks.hpp).
#include "notetasks.hpp"

#include <cstdio>
#include <string>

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
    const std::optional<NoteTick> t = note_task_tick(text, task("", what, due, done, line).task);
    if (!t) return "none";
    text[t->at] = t->to;
    return text;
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

    std::vector<NoteTaskIn> tasks = {task("b.md", "Some day", ""), task("b.md", "Second", "2026-12-21", false, 9), task("b.md", "First", "2026-12-21", true, 2), task("a.md", "Oldest", "2025-01-01"),
                                     task("a.md", "Now", "2026-12-22"), task("a.md", "In a week", "2026-12-29"), task("a.md", "Later", "2026-12-30")};
    note_tasks_sort(&tasks);
    std::string rows;
    for (const NoteTaskLine& l : note_task_lines(tasks, "2026-12-22")) rows += l.heading ? std::string(note_due_name(l.due)) + " " + std::to_string(l.open) + ": " : tasks[l.task].task.text + "; ";
    check("the rows, overdue first", rows, "Overdue 2: Oldest; First; Second; Today 1: Now; Next 7 days 1: In a week; Later 1: Later; No due date 1: Some day; ");
    check("no tasks, no rows", std::to_string(note_task_lines({}, "2026-12-22").size()), "0");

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
