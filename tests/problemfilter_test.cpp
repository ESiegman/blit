// What the Problems tab leaves out (problemfilter.hpp): by severity, by file
// and by rule; a filter kept on a line and read back; a rule's name; and a
// problem as it is copied.
#include <cstdio>
#include <string>

#include "problemfilter.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// An error, a warning, an information and a hint, in the file in front and in another: what is shown.
static std::string shown(const ProblemFilter& f, const char* code = "") {
    std::string out;
    for (const bool here : {true, false})
        for (u8 severity = 1; severity <= 4; ++severity) out += f.shows(severity, code, here) ? "EWIH"[severity - 1] : '.';
    return out;
}

int main() {
    ProblemFilter f;
    check("none: all", shown(f) + (f.on() ? " on" : " off"), "EWIHEWIH off");
    check("nothing said of it, nothing kept", f.said() + f.kept(), "");
    f.fewer();
    check("fewer: errors and warnings", shown(f) + " " + f.said(), "EW..EW.. errors and warnings");
    f.fewer();
    check("fewer: errors", shown(f) + " " + f.said(), "E...E... errors only");
    f.fewer();
    check("and round to all", shown(f), "EWIHEWIH");
    f.here = true;
    check("this file's", shown(f) + " " + f.said(), "EWIH.... this file");
    f.here = false;
    check("a rule hidden", f.toggle("unused-includes") ? shown(f, "unused-includes") + " " + shown(f, "other") + " " + shown(f) : "no", "........ EWIHEWIH EWIHEWIH");
    check("named", f.said(), "unused-includes hidden");
    f.here = true, f.most = ProblemFilter::kWarnings;
    (void)f.toggle("C4244");
    check("all of it said", f.said(), "errors and warnings, this file, 2 rules hidden");
    check("kept", f.kept(), "2\t1\tunused-includes\tC4244");
    check("and read back", ProblemFilter::read(f.kept()) == f ? "the same" : "not the same", "the same");
    check("shown again", f.toggle("unused-includes") ? "hidden" : shown(f, "unused-includes"), "EW......");
    check("a problem with no rule, or one no line can hold: not hidden", f.toggle("") || f.toggle("a\tb") || f.toggle("a\nb") ? "hidden" : std::to_string(f.hidden.size()), "1");
    check("a line that says nothing: all", ProblemFilter::read("").on() || ProblemFilter::read("9\tx\t\t").on() ? "on" : "off", "off");
    check("a rule on the line twice: hidden once", std::to_string(ProblemFilter::read("4\t0\ta\ta").hidden.size()), "1");

    check("a rule: the code", problem_rule_of("unused-includes", "x [-Wall]"), "unused-includes");
    check("a compiler's option", problem_rule_of("", "unused variable 'x' [-Wunused-variable]\nmore"), "-Wunused-variable");
    check("made an error: the same rule", problem_rule_of("", "unused variable 'x' [-Werror=unused-variable]"), "-Wunused-variable");
    check("no rule", problem_rule_of("", "no match for a[-W 1]") + problem_rule_of("", "expected ';'") + problem_rule_of("", "a [-Wx] b"), "");

    check("copied", problem_copied("src/a.c", 3, 7, "unused variable 'x'\n"), "src/a.c:3:7: unused variable 'x'");
    check("no column", problem_copied("src/a.c", 3, 0, "bad"), "src/a.c:3: bad");
    check("no line", problem_copied("src/a.c", 0, 0, "bad"), "src/a.c: bad");
    check("no file: the message", problem_copied("", 3, 7, "bad\nand why"), "bad\nand why");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("problemfilter: all passed\n");
    return failed ? 1 : 0;
}
