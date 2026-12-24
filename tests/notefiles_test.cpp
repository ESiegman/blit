// The notes blit makes and writes in (notefiles.hpp): names typed, what a
// new note starts with, a captured line and that its link reads back, the
// links and tasks to choose from.
#include "notefiles.hpp"

#include <cstdio>
#include <string>

using namespace blit;

namespace {

int failures = 0;
void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what, got.c_str(), want.c_str());
}

std::string named(const char* typed) {
    std::string why;
    const std::string f = note_new_file(typed, &why);
    return f.empty() ? "no" + std::string(why.empty() ? "" : ": why") : f;
}

NoteInfo note(const char* path, std::vector<std::string> aliases = {}) {
    NoteInfo n;
    n.path = path;
    n.aliases = std::move(aliases);
    return n;
}

NoteTodo task(const char* path, const char* text, const char* due, const char* why = "") {
    NoteTodo t;
    t.why = why;
    t.path = path;
    t.task.text = text;
    t.task.due = due;
    return t;
}

}  // namespace

int main() {
    check("a name", named("Compilers"), "Compilers.md");
    check("with .md, and spaces round it", named("  Compilers.md "), "Compilers.md");
    check("in folders", named("/classes//COP 4020 / Parsing"), "classes/COP 4020/Parsing.md");
    check("nothing typed", named("  "), "no");
    check("only slashes", named("//"), "no");
    check("out of the folder", named("../other"), "no: why");
    check("a hidden folder", named("a/.git/b"), "no: why");
    check("what a link cannot say", named("C#"), "no: why");
    check("two lines", named("a\nb"), "no: why");
    check("its text", note_new_text("classes/Parsing.md"), "# Parsing\n\n");
    check("a day's", note_day_file("2026-12-22"), "daily/2026-12-22.md");
    check("today is a day", note_date(note_today()) ? "yes" : "no", "yes");

    check("captured", note_captured(" look at this\n", "/src/main.cpp", 11), "- look at this ([main.cpp:12](/src/main.cpp#L12))\n");
    check("of no file", note_captured("a thought", "", 0), "- a thought\n");
    check("nothing said", note_captured(" \n", "/src/main.cpp", 3), "");
    for (const char* path : {"/src/main.cpp", "/my src/a (1).cpp", "/src/[x]_y.c"}) {
        const Note n = note_read(note_captured("see", path, 4));
        check("its link reads back", n.links.size() == 1 ? n.links[0].target + "#" + n.links[0].heading : "none", std::string(path) + "#L5");
    }
    check("after text", note_line_after("one", "- two\n"), "\n- two\n");
    check("after a whole line", note_line_after("one\n", "- two\n"), "- two\n");
    check("in an empty file", note_line_after("", "- two\n"), "- two\n");
    check("a part, after text", note_part_after("one", "> two\n") + note_part_after("one\n", "> two\n"), "\n\n> two\n\n> two\n");
    check("a part, after an empty line of CRLF", note_part_after("one\r\n\r\n", "> two\n"), "> two\n");
    check("a part, after an empty line", note_part_after("one\n\n", "> two\n") + note_part_after("", "> two\n"), "> two\n> two\n");

    std::string rows;
    for (const NoteChoice& c : note_choices(NoteNames({note("Compilers.md", {"COP 4020"}), note("math/Groups.md"), note("music/groups.md")}, "/n"), {})) rows += c.row + "=" + c.link + ";";
    check("the notes to link to", rows, "Compilers=Compilers;COP 4020   Compilers=Compilers|COP 4020;math/Groups=math/Groups;music/groups=music/groups;");
    check("a link", note_link("Compilers", ""), "[[Compilers]]");
    check("showing what was selected", note_link("Compilers", "the class"), "[[Compilers|the class]]");
    check("in place of its other name", note_link("Compilers|COP 4020", "the class"), "[[Compilers|the class]]");
    check("the same text: none", note_link("Compilers", "Compilers"), "[[Compilers]]");
    check("text a link cannot show", note_link("Compilers", "a]b"), "[[Compilers]]");

    rows.clear();
    for (const NoteTaskRow& r : note_task_rows({task("a.md", "Late", "2026-12-01"), task("b/c.md", "Now", "2026-12-22"), task("a.md", "Soon enough", "2027-01-02"), task("a.md", "Some day", "")}, "2026-12-22")) rows += r.row + " @" + r.note + "\n";
    check("the tasks", rows,
          "overdue 2026-12-01   Late @a\n"
          "today                Now @b/c\n"
          "2027-01-02           Soon enough @a\n"
          "                     Some day @a\n");
    rows.clear();
    for (const NoteTaskRow& r : note_task_rows({task("a.md", "Some day", "", "In a loop: a needs a")}, "2026-12-22")) rows += r.row;
    check("none due: no column for it; and why it cannot be done", rows, "Some day   (In a loop: a needs a)");

    if (failures) return std::printf("%d failed\n", failures), 1;
    std::printf("notefiles: all passed\n");
    return 0;
}
