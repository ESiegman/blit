// The notes' tasks on a grid of days and hours (src/editor/noteplan.hpp):
// at: read and written, where each task is and how long, those at one time
// side by side, those with no day, the next free time, and a task put
// elsewhere in its line and nothing else of it changed.
#include "noteplan.hpp"

#include <cstdio>
#include <string>

#include "notetemplate.hpp"

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
}

std::vector<NoteTodo> todos(const std::string& text) {
    std::vector<NoteTaskIn> in;
    for (NoteTask& t : note_read(text).tasks) in.push_back({"a.md", std::move(t)});
    return note_todos(std::move(in), "2027-01-20");
}

// "day from-to lane/lanes Task" each, then the rest.
std::string planned(const std::string& text, bool done = true, u32 days = 7) {
    const std::vector<NoteTodo> t = todos(text);
    const NotePlan p = note_plan(t, "2027-01-18", days, "2027-01-20", done);
    std::string out;
    for (const NotePlanBlock& b : p.blocks)
        out += std::to_string(b.day) + (b.from < 0 ? "" : " " + note_time_text(b.from, b.to)) + (b.lanes > 1 ? " " + std::to_string(b.lane + 1) + "/" + std::to_string(b.lanes) : "") + " " + t[b.task].task.text + "; ";
    out += "|";
    for (const size_t i : p.rest) out += " " + t[i].task.text + ";";
    return out;
}

std::string put(const std::string& line, std::optional<NoteAt> at, std::optional<u32> effort = {}) {
    const std::string text = "# T\n\n" + line + "\nmore\n";
    const std::optional<NoteTask> t = note_task_on(text, 2);
    const std::optional<NotePut> p = t ? note_plan_put(text, *t, at, effort) : std::nullopt;
    if (!p) return "none";
    std::string out = text;
    out.replace(p->from, p->to - p->from, p->put);
    if (!out.starts_with("# T\n\n") || !out.ends_with("\nmore\n")) return "more than its line: " + out;
    return out.substr(5, out.size() - 11);
}

void test_read() {
    for (const char* good : {"2027-01-18T14:00", "2027-01-18", "14:00", "00:00", "23:59"}) {
        const std::optional<NoteAt> at = note_at(good);
        check(good, at ? note_at_text(*at) : "none", good);
    }
    check("one digit", note_at_text(note_at("9:05").value_or(NoteAt{})), "09:05");
    for (const char* bad : {"", "24:00", "14:60", "14", "14:0", ":30", "2027-02-30", "2027-01-18T", "2027-01-18 14:00", "1a:00", "2027-01-18T9:7", "T14:00", "123:00"})
        check(std::string("not one: ") + bad, note_at(bad) ? "one" : "none", "none");
    const Note n = note_read("- [ ] Meet at:14:00, then at:15:00 due:2027-01-20\n- [ ] Look at: this\n");
    check("taken out of what it says", n.tasks[0].text + "|" + n.tasks[0].at + "|" + n.tasks[1].text, "Meet, then at:15:00|14:00|Look at: this");
}

void test_when() {
    const auto when = [](const char* line) { return note_when_text(*note_task_on(line, 0), "2027-01-20"); };
    check("its day and time", when("- [ ] a at:2027-01-19T14:00 effort:1h30m due:2027-01-22"), "Tue Jan 19, 14:00 to 15:30");
    check("on the day it is due", when("- [ ] a at:14:00 due:2027-01-22"), "Fri Jan 22, 14:00 to 14:30");
    check("due, no more", when("- [ ] a due:2027-01-22"), "Fri Jan 22");
    check("a time and no day", when("- [ ] a at:14:00"), "");
    check("cut at the day's end", when("- [ ] a at:2027-01-19T23:00 effort:3h"), "Tue Jan 19, 23:00 to 24:00");
    check("the week's Monday", note_week_start("2027-01-24") + " " + note_week_start("2027-01-18") + " " + note_week_start("2027-01-01"), "2027-01-18 2027-01-18 2026-12-28");
    check("days between", std::to_string(note_days_between("2026-12-28", "2027-03-01")) + " " + std::to_string(note_days_between("2027-01-02", "2027-01-01")), "63 -1");
}

void test_plan() {
    check("by day and time, all-day first",
          planned("- [ ] b at:2027-01-19T14:00\n- [ ] a at:2027-01-19T09:00 effort:2h\n- [ ] c due:2027-01-19\n- [ ] d\n- [ ] next week due:2027-01-25\n- [ ] late due:2027-01-10\n- [ ] planned late at:2027-01-11T10:00 due:2027-02-01\n"),
          "1 c; 1 09:00 to 11:00 a; 1 14:00 to 14:30 b; | late; planned late; d;");
    check("side by side, in as few columns as they need",
          planned("- [ ] a at:2027-01-18T09:00 effort:3h\n- [ ] b at:2027-01-18T10:00 effort:1h\n- [ ] c at:2027-01-18T11:00 effort:1h\n- [ ] d at:2027-01-18T12:00 effort:1h\n"),
          "0 09:00 to 12:00 1/2 a; 0 10:00 to 11:00 2/2 b; 0 11:00 to 12:00 2/2 c; 0 12:00 to 13:00 d; |");
    check("one too short to read has room", planned("- [ ] a at:2027-01-18T09:00 effort:5m\n- [ ] b at:2027-01-18T09:15 effort:1h\n"), "0 09:00 to 09:05 1/2 a; 0 09:15 to 10:15 2/2 b; |");
    check("those done, and not", planned("- [x] a at:2027-01-18T09:00\n- [x] b\n") + planned("- [x] a at:2027-01-18T09:00\n", false), "0 09:00 to 09:30 a; ||");
    check("one that waits: only where it has a day", planned("- [ ] a id:a\n- [ ] b needs:a\n- [ ] c needs:a at:2027-01-21\n"), "3 c; | a;");
    const std::vector<NoteTodo> t = todos("- [ ] a at:2027-01-18T09:00 effort:50m\n- [ ] b at:2027-01-18T10:15 effort:1h\n- [ ] c at:2027-01-18T23:00 effort:1h\n");
    const NotePlan p = note_plan(t, "2027-01-18", 1, "2027-01-20", true);
    const auto free = [&](i32 from, i32 length, size_t but = 99) { return note_time_text(note_plan_free(p, 0, from, length, but)); };
    check("free times", free(540, 15) + " " + free(540, 30) + " " + free(540, 30, 0) + " " + free(601, 30) + " " + free(1370, 30) + " " + free(0, 30), "10:00 11:15 09:00 11:15  00:00");
}

void test_put() {
    const NoteAt tue{"2027-01-19", 14 * 60}, day{"2027-01-19", -1}, none;
    check("given a time", put("- [ ] Read ch 4", tue), "- [ ] Read ch 4 at:2027-01-19T14:00");
    check("only the time on the day it is due", put("- [ ] Read due:2027-01-19 id:x", tue), "- [ ] Read due:2027-01-19 id:x at:14:00");
    check("another time, where it is said", put("- [ ] Read at:2027-01-18T09:00 due:2027-01-22, soon", tue), "- [ ] Read at:2027-01-19T14:00 due:2027-01-22, soon");
    check("a day", put("- [ ] Read at:9:00 due:2027-01-22", day), "- [ ] Read at:2027-01-19 due:2027-01-22");
    check("the day it is due: nothing said", put("- [ ] Read at:9:00 due:2027-01-19", day), "- [ ] Read due:2027-01-19");
    check("no day at all", put("- [ ] at:2027-01-18T09:00 Read", none), "- [ ] Read");
    check("a length", put("- [ ] Read effort:1h", {}, 105), "- [ ] Read effort:1h45m");
    check("a length first said", put("- [ ] Read", {}, 45), "- [ ] Read effort:45m");
    check("both, whichever is first", put("- [ ] Read effort:1h at:2027-01-18T09:00 x", tue, 30) + put("- [ ] Read at:2027-01-18T09:00 effort:1h x", tue, 30),
          "- [ ] Read effort:30m at:2027-01-19T14:00 x- [ ] Read at:2027-01-19T14:00 effort:30m x");
    check("so already", put("- [ ] Read at:2027-01-19T14:00", tue), "none");
    check("a task of no words", put("- [ ]", tue), "- [ ] at:2027-01-19T14:00");
}

// One that repeats, done: its time moves on with its day.
void test_repeats() {
    const auto ticked = [](std::string line) {
        const std::optional<NoteTick> k = note_task_tick(line, *note_task_on(line, 0), "2027-01-20");
        if (!k) return std::string("none");
        return line.replace(k->from, k->to - k->from, k->put);
    };
    check("as long before it is due", ticked("- [ ] a every:week at:2027-01-18T10:00 due:2027-01-20"), "- [ ] a every:week at:2027-01-25T10:00 due:2027-01-27 done:2027-01-20");
    check("at the same time", ticked("- [ ] a every:day at:07:00 due:2027-01-20"), "- [ ] a every:day at:07:00 due:2027-01-21 done:2027-01-20");
    check("with a day of its own only", ticked("- [ ] a every:week at:2027-01-19T10:00"), "- [ ] a every:week at:2027-01-26T10:00 due:2027-01-26 done:2027-01-20");
}

}  // namespace

int main() {
    test_read();
    test_when();
    test_plan();
    test_put();
    test_repeats();
    if (failures) return std::printf("%d failed\n", failures), 1;
    std::puts("noteplan: all passed");
    return 0;
}
