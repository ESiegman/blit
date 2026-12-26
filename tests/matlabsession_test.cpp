// The MATLAB blit keeps at its prompt (matlabsession.hpp): what the real one
// wrote, byte for byte (tests/matlab/real/session.out, its README), read as
// the command window shows it, and the places of its errors; and what
// blit_session.m must have, each found by running it in the real MATLAB,
// which no test has. Run in the source folder.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "matlabsession.hpp"
#include "matlive.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static size_t count(std::string_view in, std::string_view what) {
    size_t n = 0;
    for (size_t at = in.find(what); at != std::string_view::npos; at = in.find(what, at + 1)) ++n;
    return n;
}

// All that was printed for request `id`, and then its error's report, each
// line of it after where it leads.
static std::string shown(const std::vector<MatlabSaid>& all, std::string_view id) {
    std::string out;
    for (const MatlabSaid& e : all) {
        if (e.id != id) continue;
        if (e.kind == MatlabSaid::kText) out += e.text;
        if (e.kind != MatlabSaid::kError) continue;
        std::istringstream lines(e.text);
        std::string line;
        for (const std::string& to : matlab_report_links(e.text, e.places)) {
            std::getline(lines, line);
            out += "(" + to + ") " + line + "\n";
        }
    }
    return out;
}

static void real() {
    const std::string bytes = slurp("tests/matlab/real/session.out");
    check("the capture", bytes.empty() ? "none" : "there", "there");
    // (Whole, and a byte at a time, as a pipe may give it.)
    std::vector<MatlabSaid> all, slow;
    MatlabStream s, t;
    s.feed(bytes, &all);
    for (const char& c : bytes) t.feed({&c, 1}, &slow);
    for (const std::vector<MatlabSaid>* v : {&all, &slow}) {
        check("a value", shown(*v, "q3"), "\nans =\n\n     7\n\n");
        check("a warning, without the marks of its colour", shown(*v, "q4"), "Warning: careful with 2\n> In inner (line 2)\n");
        check("an error at its line", shown(*v, "q5"), "Warning: careful with 9\n> In inner (line 2)\n(@P@/my code/inner.m:3) Error using inner (line 3)\n() Too big: 9\n");
        check("a file that does not parse, its path wrapped at its space", shown(*v, "q7"),
              "(@P@/my code/broken.m:2) Error: File: @P@/my\n(@P@/my code/broken.m:2) code/broken.m Line: 2 Column: 8\n"
              "() Unexpected '2' in parentheses. When creating a matrix, use square brackets [].\n");
        check("a counter that writes over itself", shown(*v, "q9"), "at 50%\n");
        check("no place in what was typed", shown(*v, "q10"), "() Error: Unexpected '2' in parentheses. When creating a matrix, use square\n() brackets [].\n");
    }
}

static void lines() {
    const auto links = [](std::string_view report, const std::vector<MatlabPlace>& places) {
        std::string out;
        for (const std::string& l : matlab_report_links(report, places)) out += l + "|";
        return out;
    };
    // (R2026b's own wrapping of a long path, seen with one of 90 characters.)
    check("a place on three lines", links("Error: File:\n/w/long names/bad.m\nLine: 2 Column: 8\nNo.", {{"/w/long names/bad.m", "/w/long names/bad.m", 2}}),
          "/w/long names/bad.m:2|/w/long names/bad.m:2|/w/long names/bad.m:2||");
    check("another file's is not it", links("Error: File: /w/a.m Line: 2 Column: 8\nNo.", {{"/w/b.m", "/w/b.m", 2}}), "||");
    MatlabStream s;
    std::vector<MatlabSaid> all;
    s.feed("\x01" "Bq1\n{\bstop here\n}\b \n\xC3\xA9\b\xC3\xA8!\n\x01" "Eq1 0\n", &all);
    check("an error's marks, on lines of their own; a character of two bytes", shown(all, "q1"), "stop here\n\xC3\xA8!\n");
}

static void helper() {
    const std::string_view h = matlab_session_helper();
    const std::string figures = slurp("src/app/appplots.cpp");
    // An output given when none is asked for is the workspace's `ans`.
    check("blit_session gives nothing unasked", h.starts_with("function varargout = blit_session(") ? "yes" : "no", "yes");
    // MATLAB warns of a timer deleted as it runs, after every command.
    check("no timer is deleted but by live_stop", std::to_string(count(h, "delete(timerfind")) + std::to_string(count(figures, "delete(timerfind")), "00");
    const size_t stop = h.find("stop(t);"), gone = h.find("delete(t);");
    check("which stops it first", stop != std::string_view::npos && stop < gone ? "yes" : "no", "yes");
    // A picture taken from a timer while MATLAB draws its first figure never
    // ends: one is drawn before the timer starts, and only live_timer starts it.
    check("one place starts the timer", std::to_string(count(h, "timer('Name', 'blit_live'")) + std::to_string(count(figures, "timer('Name', 'blit_live'")), "10");
    const size_t first = h.find("function live_first("), drawn = h.find("drawnow", first), started = h.find("live_timer(draw)", first);
    check("after a figure was drawn", first != std::string_view::npos && drawn < started ? "yes" : "no", "yes");
    // Values whose own class cannot be read back outside MATLAB, or turned into a struct.
    for (const char* const c : {"'dictionary'", "'containers.Map'", "isenum(v)"}) check(c, h.contains(c) ? "read" : "", "read");
    check("live values draw before they are ready", matlive_helper().find("drawnow") < matlive_helper().find("tell(s, 'R ')") ? "yes" : "no", "yes");
}

int main() {
    real();
    lines();
    helper();
    if (!failed) std::printf("matlabsession: all passed\n");
    return failed ? 1 : 0;
}
