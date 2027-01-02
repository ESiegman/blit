// A long refactor's plan (refactorsteps.hpp) read, changed a line at a
// time, started from a name's uses and shown; and what is left of its
// steps counted as the files change (refactorcount.hpp).
#include "../src/editor/refactorsteps.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../src/editor/refactorcount.hpp"
#include "scratch.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;
static void check(const char* what, bool ok) {
    if (!ok) std::printf("FAILED: %s\n", what), ++failed;
}
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got != want) std::printf("FAILED: %s\n   got: %s\n  want: %s\n", what, got.c_str(), want.c_str()), ++failed;
}

static RefactorLongPlan plan_of(const std::string& text) {
    RefactorLongPlan p;
    p.path = "refactors/x.toml";
    refactor_read(text, &p);
    return p;
}

static std::string mistakes(const RefactorLongPlan& p) {
    std::string out;
    for (const RefactorMistake& m : p.mistakes) out += (out.empty() ? "" : "\n") + std::to_string(m.line) + " " + m.why;
    return out;
}

static const char* const kPlan = R"(name = "Panels, not widgets"
why = "two words for one thing"
exclude = "gen/**"

[[step]]
name = "The core"
files = ["core/**"]
word = "Widget"   # the class
was = 4

[[step]]
name = "The views"
files = "view/*.c"
text = ["widget_new(", "widget_free("]
pattern = "\\<w_\\d\\+"
done = "2026-12-20"

[[step]]
name = "The old folder"
files = "old/"
gone = true

[[step]]
name = "Every header guarded"
files = "*.h"
lacks = ["#pragma once", "#ifndef"]

[[step]]
name = "Tell the others"
done = true
)";

static void reading() {
    const RefactorLongPlan p = plan_of(kPlan);
    check("no mistakes", mistakes(p), "");
    check("its name and why", p.name + "|" + p.why, "Panels, not widgets|two words for one thing");
    check("five steps", p.steps.size() == 5);
    check("a string is a list of one", p.steps[1].files == std::vector<std::string>{"view/*.c"} && p.steps[1].texts.size() == 2);
    check("the plan's exclude is every step's", p.steps[0].exclude == std::vector<std::string>{"gen/**"} && p.steps[4].exclude.size() == 1);
    check("was, done, their lines", p.steps[0].was == 4 && p.steps[1].done == "2026-12-20" && p.steps[4].done == "yes" && p.steps[1].line == 11);
    check("one ticked by hand", p.steps[3].counted() && !p.steps[4].counted());
    RefactorLongPlan none;
    check("another tool's file", !refactor_read("[tool]\nname = 1\n", &none));
    check("a date without quotes", plan_of("[[step]]\nname = \"a\"\ndone = 2026-12-24\n").steps[0].done, "2026-12-24");
    check("named by its file", plan_of("[[step]]\nname = \"a\"\n").name, "x");
    check("what is wrong with one", mistakes(plan_of("nam = 1\n[[step]]\nfiles = 3\nword = \"\"\nwas = -2\n[[step]]\nname = \"a\"\ngone = true\ndone = 3\n[[step]]\nname = \"a\"\nfind = \"x\"\n")),
          "1 No such setting: nam (name, why, exclude, [[step]])\n3 files is a string, or a list of them\n4 word has an empty string, which is everywhere\n"
          "5 was is how many there were at the start, a whole number\n2 A step has a name\n9 done is the day it was finished (done = \"2026-12-24\"), or true\n"
          "6 gone needs the files that are to go\n12 No such setting: find (name, why, files, exclude, word, text, pattern, lacks, to, gone, was, done)\n10 Two steps are named \"a\"");
    check("one not finished being typed", mistakes(plan_of("[[step]]\nname = \"a\"\n[[step]]\nname = \n")).starts_with("4 "));
    check("where plans are", refactor_plan_path("refactors/a.toml") && refactor_plan_path(".blit/refactors/a.toml") && !refactor_plan_path("refactors/b/a.toml") && !refactor_plan_path("refactors/a.md") && !refactor_plan_path("a.toml"));
}

// The new text a step may name, and what replaces what it searches for.
static void replacing() {
    const RefactorLongPlan p = plan_of("[[step]]\nname = \"a\"\nword = \"Widget\"\nto = \"Panel\"\n[[step]]\nname = \"b\"\ntext = \"old()\"\nto = \"\"\n[[step]]\nname = \"c\"\nword = \"x\"\n");
    check("no mistakes", mistakes(p), "");
    check("the new text, one of none, and none", *p.steps[0].to + "|" + *p.steps[1].to + "|" + (p.steps[2].to ? "some" : "none"), "Panel||none");
    check("what it counts is the same", p.steps[0].key(), plan_of("[[step]]\nname = \"a\"\nword = \"Widget\"\n").steps[0].key());
    check("what is wrong with one", mistakes(plan_of("[[step]]\nname = \"a\"\nword = \"x\"\nto = 3\n[[step]]\nname = \"b\"\nfiles = \"old/\"\ngone = true\nto = \"y\"\n"
                                                     "[[step]]\nname = \"c\"\ntext = \"call\"\nto = \"call_now\"\n")),
          "4 to is a string\n9 to needs a word, text or pattern to replace\n13 \"call_now\" has \"call\" in it: the step would never be finished");
    RefactorStep s;
    s.words = {"Widget"};
    check("a word in a longer one is another", refactor_to_wrong(s, "Widget2") + refactor_to_wrong(s, "my_Widget"), "");
    check("a word beside another is not", refactor_to_wrong(s, "ui::Widget"), "\"ui::Widget\" has \"Widget\" in it: the step would never be finished");
    auto made = [](const RefactorStep& step, const std::string& text) {
        std::string out;
        size_t from = 0;
        for (const RefactorReplace& r : refactor_replaced(step, text)) out += text.substr(from, r.start - from) + r.text, from = r.end;
        return out + text.substr(from);
    };
    s.to = "Panel";
    check("whole words, in their case", made(s, "Widget *a; Widgets b;\nwidget c; Widget\n"), "Panel *a; Widgets b;\nwidget c; Panel\n");
    s.to = "a&\\1";
    check("as it is written", made(s, "Widget\n"), "a&\\1\n");
    s.to = "", s.texts = {"get()", "Widget::get()"};
    check("texts too, the longer of two at one place, each once", made(s, "Widget::get() + get() + Widget\n"), " +  + \n");
    RefactorStep by;
    by.patterns = {"w_\\(\\d\\+\\)"}, by.to = "panel[\\1]";
    check("a pattern's groups", made(by, "w_12 = w_x;\r\n"), "panel[12] = w_x;\r\n");
    by.to.reset();
    s.to = "Panel";
    check("its title", refactor_title(s) + "|" + refactor_title(p.steps[1]), "Replace Widget and 2 more with Panel: |Replace old() with nothing: b");
    check("no new text: nothing", refactor_replaced(by, "w_12").empty());
    const std::string text = refactor_start("Widget", {{"core/a.c", 3}, {"view/v.c", 1}}, {"core/a.c", "view/v.c"}, {}, "ui::\"P\"");
    const RefactorLongPlan started = plan_of(text);
    check("a plan started with it", mistakes(started) + std::to_string(started.steps.size()) + *started.steps[0].to + *started.steps[2].to, "3ui::\"P\"ui::\"P\"");
    check("written in a step", *plan_of(refactor_set(kPlan, 0, "to", refactor_quoted("Panel"))).steps[0].to, "Panel");
}

static void setting() {
    const std::string text = kPlan;
    auto changed = [&](const std::string& from, const std::string& to) {
        std::string t = text;
        return t.replace(t.find(from), from.size(), to);
    };
    check("put after the name", refactor_set(text, 0, "done", "\"2026-12-24\""), changed("name = \"The core\"\n", "name = \"The core\"\ndone = \"2026-12-24\"\n"));
    check("changed where it is", refactor_set(text, 0, "was", "9"), changed("was = 4", "was = 9"));
    check("taken out", refactor_set(text, 1, "done", ""), changed("done = \"2026-12-20\"\n", ""));
    check("the last step's", refactor_set(text, 4, "done", "false"), changed("done = true", "done = false"));
    check("no such step", refactor_set(text, 5, "done", "true"), "");
    check("no line end after it", refactor_set("[[step]]\nname = \"a\"", 0, "done", "true"), "[[step]]\nname = \"a\"\ndone = true\n");
    check("a file with CRLF keeps it", refactor_set("[[step]]\r\nname = \"a\"\r\n", 0, "was", "3"), "[[step]]\r\nname = \"a\"\r\nwas = 3\r\n");
    check("a comment after the value stays", refactor_set("[[step]]\nname = \"a\"\ndone = \"x # y\" # by hand\n", 0, "done", "\"z\""), "[[step]]\nname = \"a\"\ndone = \"z\"  # by hand\n");
    check("steps written in one line: left alone", refactor_set("step = [{name = \"a\"}]\n", 0, "done", "true"), "");
    check("a file with a mistake: left alone", refactor_set("[[step]]\nname = \n", 0, "done", "true"), "");
}

static void starting() {
    const std::vector<std::string> all = {"main.c", "core/a.c", "core/deep/b.c", "view/v.c", "tools/t.py"};
    const std::string text = refactor_start("Widget", {{"core/a.c", 3}, {"core/deep/b.c", 2}, {"main.c", 1}, {"view/v.c", 1}}, all, {"vendor/"});
    const RefactorLongPlan p = plan_of(text);
    check("it reads", mistakes(p), "");
    std::string said;
    for (const RefactorStep& s : p.steps) said += s.name + " " + (s.files.empty() ? "-" : s.files[0]) + " " + std::to_string(s.was) + "; ";
    check("a step a part, and one for all", said, "The top folder /main.c 1; core core/** 5; view view/** 1; Nothing says Widget - 7; ");
    check("vendored code left out", p.steps[0].exclude == std::vector<std::string>{"vendor/"});
    check("a word", p.steps[0].words == std::vector<std::string>{"Widget"});
    check("a piece of text", plan_of(refactor_start("w->\"x\"", {{"main.c", 1}}, all, {})).steps[0].texts == std::vector<std::string>{"w->\"x\""});
    std::vector<std::pair<std::string, u64>> uses;
    std::vector<std::string> files;
    for (int i = 10; i < 40; ++i) files.push_back("d" + std::to_string(i) + "/a.c"), uses.emplace_back(files.back(), static_cast<u64>(i));
    const RefactorLongPlan many = plan_of(refactor_start("x", uses, files, {}));
    check("many parts: the largest, and the rest as one", many.steps.size() == 13 && many.steps[11].name == "The rest" && many.steps[11].files.size() == 19 && many.steps[0].name == "d29");
    check("its file", refactor_file_name("old_API::call()") + " " + refactor_file_name("->"), "old-api-call refactor");
    // One folder deep over most files: those right in src are a step beside its folders.
    const RefactorLongPlan deep = plan_of(refactor_start("x", {{"src/a.c", 1}, {"src/ui/b.c", 1}}, {"src/a.c", "src/ui/b.c", "src/io/c.c"}, {}));
    check("files right in a folder", deep.steps[0].files[0] + " " + deep.steps[1].files[0], "src/* src/ui/**");
}

static std::string dir;
static void write(const std::string& path, const std::string& text) {
    fs::create_directories(fs::path(dir + "/" + path).parent_path());
    std::ofstream(dir + "/" + path) << text;
}

static void counting() {
    dir = scratch_name("blit-refactor-XXXXXX");
    if (!::mkdtemp(dir.data())) return check("a folder", "none", "one");
    write("core/a.c", "Widget *a;\nWidgets b; Widget c, Widget;\nwidget w;\n");
    write("core/b.c", "int x;\n");
    write("core/gen.bin", std::string("Widget\0Widget", 13));
    write("gen/a.c", "Widget\n");
    write("view/v.c", "p = widget_new(1); w_12 = 3;\n");
    write("view/deep/v.c", "widget_new(1);\n");
    write("old/x.c", "\n");
    write("a.h", "#pragma once\n");
    write("b.h", "int b;\n");
    write("ignored/a.c", "Widget\n");
    write(".gitignore", "ignored/\n");
    write("refactors/x.toml", kPlan);
    RefactorCount c;
    std::vector<RefactorLongPlan> plans = {plan_of(kPlan)};
    auto now = [&] {
        std::string out;
        for (const RefactorLeft& l : c.left()[0]) out += std::to_string(l.left) + "/" + std::to_string(l.with) + "/" + std::to_string(l.files) + " ";
        return out;
    };
    auto look = [&](bool disk, const std::vector<RefactorTyped>& typed = {}) {
        c.follow(dir, {}, &plans, disk, typed);
        return now();
    };
    check("counted", look(true), "3/1/3 2/1/1 1/1/1 1/1/2 0/0/9 ");
    std::vector<std::vector<RefactorLeft>> left = c.left();
    const RefactorPlace& p = left[0][0].places[1];
    check("a place", p.path + ":" + std::to_string(p.line) + ":" + std::to_string(p.col) + " " + std::to_string(p.count) + " " + p.text, "core/a.c:1:11 2 Widgets b; Widget c, Widget;");
    check("a file that lacks something", left[0][3].places[0].path + ": " + refactor_said(left[0][3].places[0]), "b.h: the file lacks #pragma once or #ifndef");
    check("what each step is", refactor_state(plans[0].steps[0], left[0][0]) == RefactorState::kOpen && refactor_state(plans[0].steps[1], left[0][1]) == RefactorState::kBack &&
                                   refactor_state(plans[0].steps[4], left[0][4]) == RefactorState::kDone);
    look(true);
    check("nothing written: nothing read", c.read() == 0);
    const auto text = std::make_shared<const std::string>("Widget *a;\n");
    check("typed, not saved", look(false, {{"core/a.c", text}}), "1/1/3 2/1/1 1/1/1 1/1/2 0/0/9 ");
    check("undone", look(false, {{"core/a.c", nullptr}}), "3/1/3 2/1/1 1/1/1 1/1/2 0/0/9 ");
    write("core/a.c", "Panel *a;\n");
    write("core/new.c", "Widget\n");
    fs::remove_all(dir + "/old");
    check("written, made and taken away", look(true), "1/1/4 2/1/1 0/0/0 1/1/2 0/0/9 ");
    check("two files read", c.read() == 2);
    check("the files that were to go are gone", refactor_state(plans[0].steps[2], c.left()[0][2]) == RefactorState::kNothing);
    plans[0].steps[0].words = {"Panel"};
    check("a step that counts something else", look(false), "1/1/4 2/1/1 0/0/0 1/1/2 0/0/9 ");
    check("only its files read", c.read() == 4);
    plans[0].steps[0].files = {"nowhere/**"};
    look(false);
    check("files that match none", refactor_state(plans[0].steps[0], c.left()[0][0]) == RefactorState::kNoFiles);
    plans = {plan_of("[[step]]\nname = \"a\"\npattern = '\\(a'\n")};
    look(false);
    check("a pattern that cannot be read", mistakes(plans[0]), "1 Not a pattern: \\(a");
    fs::remove_all(dir);
}

static void showing() {
    std::vector<RefactorLongPlan> plans = {plan_of(kPlan)};
    plans[0].steps[0].to = "Panel";
    auto place = [](const char* path, u32 line, const char* text) { return RefactorPlace{path, line, 0, 6, 1, text, "Widget"}; };
    std::vector<std::vector<RefactorLeft>> left(1, std::vector<RefactorLeft>(5));
    left[0][0] = {3, 1, 2, {place("core/a.c", 0, "Widget *a;"), place("core/a.c", 6, "Widget *b;")}};
    left[0][1] = {5, 1, 1, {place("view/v.c", 2, "  widget_new(1);")}};
    left[0][3] = {2, 0, 0, {}};
    RefactorPage page = refactor_page(plans, left, {});
    check("the tab", page.text,
          "Panels, not widgets   refactors/x.toml\ntwo words for one thing\n1 of 5 steps finished, 3 places left in 2 files\n\n"
          "▾   The core              █████░░░░░  2 left of 4, in 1 of 3 files\n      core/**: 3 files, r: replace with \"Panel\"\n      core/a.c:1     2  Widget *a;\n"
          "▾ ! The views                         came back, 1 left in 1 of 5 files (finished 2026-12-20)\n      view/*.c: 5 files\n      view/v.c:3     1  widget_new(1);\n"
          "▸   The old folder                    nothing left, not noted as finished\n"
          "▸   Every header guarded              nothing left, not noted as finished\n"
          "▸ ✓ Tell the others                   finished\n\n"
          "Enter: open it, or fold a step   l: list a step's places   x: a step is finished, or is not\n"
          "r: replace what is left of a step, each change shown first\n"
          "e: the step in its plan   w: write how many there are as the start   n: a new plan\n");
    check("a row for every line", page.rows.size() == static_cast<size_t>(std::ranges::count(page.text, '\n')));
    check("what a row is", page.rows[6].kind == RefactorLongRow::kPlace && page.rows[6].place == 0 && page.rows[7].kind == RefactorLongRow::kStep && page.rows[7].step == 1);
    page = refactor_page(plans, left, {{"refactors/x.toml", "The core"}, {"refactors/x.toml", "Tell the others"}});
    check("shut and opened by hand", page.text.contains("▸   The core") && page.text.contains("▾ ✓ Tell the others"));
}

int main() {
    reading();
    replacing();
    setting();
    starting();
    counting();
    showing();
    if (!failed) std::printf("the refactors' steps: ok\n");
    return failed ? 1 : 0;
}
