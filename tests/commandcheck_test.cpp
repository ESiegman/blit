// The keymap's and the command list's checks (commandcheck.hpp): the nearest
// command to a name that is none, an old name, chords that cannot come, the
// same chord twice however it is written, one that is something else's
// first, and a list's own faults.
#include <cstdio>
#include <string>
#include <vector>

#include "commandcheck.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool got) { check(what, got ? "true" : "false", "true"); }

static std::string lines(const std::vector<KeyConflict>& v) {
    std::string s;
    for (const KeyConflict& x : v) s += x.line() + "\n";
    return s;
}

static const CommandNames kNames{{"Build the project", "Go to definition", "Search in files", "Reopen the closed tab"}, {{"Compile the project", "Build the project"}}};

static void test_names() {
    check("a letter off", command_nearest("Buidl the project", kNames.titles), "Build the project");
    check("case", command_nearest("go to Definition", kNames.titles), "Go to definition");
    check("its words", command_nearest("Search files", kNames.titles), "Search in files");
    check("none near", command_nearest("Zebra", kNames.titles), "");
    check("a command", command_name_wrong("Search in files", kNames), "");
    check("wrong", command_name_wrong("Buidl the project", kNames), "no command is called \"Buidl the project\" (the nearest: \"Build the project\")");
    check("before", command_name_wrong("Compile the project", kNames), "\"Compile the project\" is called \"Build the project\" now (the old name still works)");
}

static void test_chords() {
    check("comes", chord_never("<C-S-p>", true), "");
    check("a shifted character with Ctrl", !chord_never("<C-!>", true).empty());
    check("Cmd+Tab on a Mac", !chord_never("<D-Tab>", true).empty());
    check("not elsewhere", chord_never("<D-Tab>", false), "");
    check("however written", chord_same("<c-s-Y>", true), chord_same("<S-C-y>", true));
    check("Cmd is Ctrl where there is none", chord_same("<D-p>", false), chord_same("<C-p>", false));
    check("not on a Mac", chord_same("<D-p>", true) != chord_same("<C-p>", true));
    check("unreadable", chord_same("<Q-p>", true), "");
}

static void test_asks() {
    const std::vector<CommandAsk> asks = {
        {"blit.keys", "Build the project", {"<C-S-b>"}, "", "", "init.lua:3"},
        {"blit.keys", "Go to definition", {"<S-C-B>"}, "", "", "init.lua:9"},
        {"blit.keys", "Serach in files", {}, "", "", "init.lua:10"},
        {"blit.keys", "Search in files", {}, "there is no key called <Q-x>", "", "init.lua:11"},
        {"blit.menu.add", "Compile the project", {}, "", "tools", "tools/init.lua:2"},
    };
    const CommandFindings f = command_asks_check(asks, kNames, true, [](const std::string& c) { return c == "<C-S-b>" ? std::string("Vim's in Normal mode") : std::string(); });
    check("names", lines(f.names),
          "init.lua:10: blit.keys: no command is called \"Serach in files\" (the nearest: \"Search in files\")\n"
          "tools/init.lua:2 (plugin tools): blit.menu.add: \"Compile the project\" is called \"Build the project\" now (the old name still works)\n");
    check("chords", lines(f.chords), "init.lua:11: blit.keys[\"Search in files\"]: there is no key called <Q-x>\n");
    check("twice", lines(f.twice), "init.lua:9: <S-C-B> is given to \"Go to definition\", and was to \"Build the project\" at init.lua:3: only the last has it\n");
    check("shadowed", lines(f.shadowed), "init.lua:3: <C-S-b> for \"Build the project\" is Vim's in Normal mode\n");
}

static void test_problems() {
    const std::vector<KeyConflict> conflicts = {
        {"init.lua:10: ", "blit.keys: no command is called \"X\"", "init.lua:10", false, {}, {}},
        {"", "gx (n, init.lua) waits 1000 ms for gxy (init.lua)", "init.lua:4", false, "plugins/t/plugin/t.lua:7", "gxy is mapped here"},
        {"", "w (Normal mode, init.lua: b) over Vim's own w", "init.lua:6", true, {}, {}},
        {"", "gx (n, init.lua) waits 1000 ms for gxy (init.lua)", "init.lua:4", false, {}, {}},
        {"", "Q (n)  init.lua over plugin demo", "", false, {}, {}},
        {"", "typed", "(:lua)", false, {}, {}},
        {"", "of a file that is gone", "gone.lua:3", false, {}, {}},
    };
    const auto file = [](const std::string& name) { return name == "gone.lua" ? std::string() : "/c/" + name; };
    auto said = [&](bool meant) {
        std::string s;
        for (const BuildProblem& p : key_problems(conflicts, meant, file)) {
            s += p.path + ":" + std::to_string(p.line) + " " + std::to_string(p.severity) + " " + p.message + "\n";
            for (const BuildNote& n : p.notes) s += "  " + n.path + ":" + std::to_string(n.line) + " " + n.message + "\n";
        }
        return s;
    };
    const std::string faults =
        "/c/init.lua:4 2 gx (n, init.lua) waits 1000 ms for gxy (init.lua)\n"
        "  /c/plugins/t/plugin/t.lua:7 gxy is mapped here\n";
    const std::string last = "/c/init.lua:10 2 blit.keys: no command is called \"X\"\n";
    check("at their lines, each once, those with none left out", said(false), faults + last);
    check("with those that are meant", said(true), faults + "/c/init.lua:6 3 w (Normal mode, init.lua: b) over Vim's own w\n" + last);
}

static void test_table() {
    check("clean", command_table_check(kNames), "");
    check("faults", command_table_check({{"A b", "A b", "a B", " C", "D...", ""}, {{"A b", "a B"}, {"Was", "Gone"}}}),
          "two commands are called \"A b\"\n"
          "\"a B\" and \"A b\" differ only in case or punctuation\n"
          "\" C\" has spaces to spare\n"
          "\"D...\" has three dots for an ellipsis\n"
          "a command has no title\n"
          "\"A b\" is kept as an old name, but a command is called that\n"
          "\"Was\" is said to be \"Gone\" now, which no command is called\n");
}

int main() {
    test_names();
    test_chords();
    test_asks();
    test_problems();
    test_table();
    if (!failed) std::printf("commandcheck: ok\n");
    return failed ? 1 : 0;
}
