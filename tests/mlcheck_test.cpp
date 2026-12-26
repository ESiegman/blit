// What MATLAB's checker prints (mlcheck.hpp): its messages, the fixes it
// writes, several made at once, and a message held back by a comment.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "mlcheck.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static std::string shown(const std::vector<MlFinding>& found, std::string_view text) {
    std::string s;
    for (const MlFinding& f : found)
        s += std::to_string(f.line + 1) + " " + f.id + " " + std::to_string(f.severity) + " <" + std::string(text.substr(f.from, f.to - f.from)) + "> " + f.message + (f.fix.empty() ? "" : " [" + f.fix + "]") + "\n";
    return s;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static i64 lines_of(const std::string& text, std::string_view start) {
    std::istringstream in(text);
    i64 n = 0;
    for (std::string l; std::getline(in, l);) n += l.starts_with(start);
    return n;
}

int main() {
    const std::string text = "function y = f(x)\n  y = 0\n  if x == 1 | y\n    z = 3;\n  end\n  s = '\xC3\xA9\xF0\x9F\x99\x82' + x\nend\n";
    const std::string said =
        "L 2 (C 5): NOPRT: ML1: Terminate statement with semicolon to suppress output (in functions). (CAN FIX)\n"
        "----FIX MESSAGE<NOPRT>  <Add a semicolon>\n"
        "----CHANGE MESSAGE L 2 (C 7);  L 2 (C 6):  <;>\n"
        "L 3 (C 13): OR2: ML0: Use || instead of |. (CAN FIX)\r\n"
        "----FIX MESSAGE<OR2>  <Replace | with ||>\r\n"
        "----CHANGE MESSAGE L 3 (C 6);  L 3 (C 15):  <x > 0 || y>\r\n"
        "L 4 (C 5): NASGU: ML1: The value assigned to variable 'z' might be unused.\n"
        "L 6 (C 15): NOPRT: ML1: Terminate statement with semicolon to suppress output (in functions). (CAN FIX)\n"
        "----FIX MESSAGE<NOPRT>  <Add a semicolon>\n"
        "----CHANGE MESSAGE L 6 (C 15);  L 6 (C 14):  <;>\n"
        "L 7 (C 1-3): ENDCT: ML3: An END might be missing, possibly matching FUNCTION.\n"
        "something else it says\n";
    const std::vector<MlFinding> found = matlab_check_read(said, text);
    check("messages", shown(found, text),
          "2 NOPRT 2 <=> Terminate statement with semicolon to suppress output (in functions). [Add a semicolon]\n"
          "3 OR2 3 <|> Use || instead of |. [Replace | with ||]\n"
          "4 NASGU 2 <z> The value assigned to variable 'z' might be unused.\n"
          "6 NOPRT 2 <x> Terminate statement with semicolon to suppress output (in functions). [Add a semicolon]\n"
          "7 ENDCT 1 <end> An END might be missing, possibly matching FUNCTION.\n");
    size_t n = 0;
    check("one kind fixed", apply_changes(text, matlab_fixes(found, "NOPRT", &n)),
          "function y = f(x)\n  y = 0;\n  if x == 1 | y\n    z = 3;\n  end\n  s = '\xC3\xA9\xF0\x9F\x99\x82' + x;\nend\n");
    check("how many", std::to_string(n), "2");
    check("all fixed", apply_changes(text, matlab_fixes(found, "", &n)),
          "function y = f(x)\n  y = 0;\n  if x > 0 || y\n    z = 3;\n  end\n  s = '\xC3\xA9\xF0\x9F\x99\x82' + x;\nend\n");

    // The real checker's words and fixes (tests/matlab/real/check): the
    // same file as MATLAB's own fix(codeIssues(FILE), ID) made of it, message by message.
    const std::string unfixed = slurp("tests/matlab/real/check/unfixed.m"), its = slurp("tests/matlab/real/check/unfixed.lint");
    const std::vector<MlFinding> real = matlab_check_read(its, unfixed);
    check("real: read", std::to_string(real.size()), std::to_string(std::ranges::count(its, '\n') - lines_of(its, "----")));
    check("real: all fixed as MATLAB does", apply_changes(unfixed, matlab_fixes(real, "", &n)), slurp("tests/matlab/real/check/fixed.m"));
    // (A character outside the BMP: two columns to the program, one to checkcode given a text.)
    const std::string face = "e = '\xF0\x9F\x99\x82', k = 1\n", semi = "e = '\xF0\x9F\x99\x82'; k = 1\n";
    const auto comma = [](const char* c) { return std::string("L 1 (C 3): NOPRT: ML0: m  (CAN FIX)\n----FIX MESSAGE<NOPRTg>  <Replace comma by semicolon.>\n----CHANGE MESSAGE L 1 (C ") + c + ");  L 1 (C " + c + "):   <;>\n"; };
    check("real: the program's columns", apply_changes(face, matlab_fixes(matlab_check_read(comma("9"), face), "")), semi);
    check("real: checkcode's", apply_changes(face, matlab_fixes(matlab_check_read(comma("8"), face, true), "")), semi);

    // A fix of several changes, one that takes a character out, and one over lines.
    const std::string t2 = "a = [1,];\nif (b)\n  c\nend\n";
    const std::vector<MlFinding> two = matlab_check_read(
        "L 1 (C 7): X1: ML1: m (CAN FIX)\n----FIX MESSAGE<X1> <Take it out>\n----CHANGE MESSAGE L 1 (C 7);  L 1 (C 7):  <>\n"
        "L 2 (C 1-2): X2: ML1: m (CAN FIX)\n----FIX MESSAGE<X2> <Both>\n----CHANGE MESSAGE L 2 (C 6);  L 2 (C 6):  <>\n----CHANGE MESSAGE L 2 (C 4);  L 2 (C 4):  <>\n"
        "L 3 (C 3): X3: ML1: m (CAN FIX)\n----FIX MESSAGE<X3> <Over lines>\n----CHANGE MESSAGE L 3 (C 3);  L 4 (C 3):  <d\n>\n",
        t2);
    check("several changes", apply_changes(t2, matlab_fixes(two, "")), "a = [1];\nif b\n  d\n\n");
    const std::vector<MlFinding> clash = matlab_check_read(
        "L 1 (C 1-3): A: ML1: m (CAN FIX)\n----FIX MESSAGE<A> <a>\n----CHANGE MESSAGE L 1 (C 1);  L 1 (C 3):  <q>\n"
        "L 1 (C 2-4): B: ML1: m (CAN FIX)\n----FIX MESSAGE<B> <b>\n----CHANGE MESSAGE L 1 (C 2);  L 1 (C 4):  <r>\n",
        "abcdef\n");
    check("one that overlaps waits", apply_changes("abcdef\n", matlab_fixes(clash, "", &n)), "qdef\n");
    check("and is not counted", std::to_string(n), "1");
    check("a place that is not there: no fix", shown(matlab_check_read("L 9 (C 1): A: ML1: m (CAN FIX)\n----FIX MESSAGE<A> <a>\n----CHANGE MESSAGE L 9 (C 1);  L 9 (C 3):  <q>\n", "ab\n"), "ab\n"), "2 A 2 <> m\n");
    check("a fix with no message", shown(matlab_check_read("----FIX MESSAGE<A> <a>\n----CHANGE MESSAGE L 1 (C 1);  L 1 (C 1):  <q>\n", "ab\n"), "ab\n"), "");

    // Held back.
    auto held = [](const std::string& t, u64 line, bool file) { return apply_changes(t, {matlab_suppress(t, line, "NASGU", file)}); };
    check("on a line", held("x = 1;  \ny\n", 0, false), "x = 1; %#ok<NASGU>\ny\n");
    check("in the file", held("x = 1;\n", 0, true), "x = 1; %#ok<*NASGU>\n");
    check("beside another", held("x = 1 %#ok<NOPTS>\n", 0, false), "x = 1 %#ok<NOPTS,NASGU>\n");
    check("before a comment", held("x = '%'; % why\n", 0, false), "x = '%'; %#ok<NASGU> % why\n");
    check("on a line carried on", held("x = f(1, ...\n 2);\n", 0, false), "x = f(1, ... %#ok<NASGU>\n 2);\n");
    check("with words after the dots", held("x = f(1, ... one\n 2);\n", 0, false), "x = f(1, ... %#ok<NASGU> % one\n 2);\n");
    check("with ends of lines of two", held("x = 1;\r\ny\r\n", 0, false), "x = 1; %#ok<NASGU>\r\ny\r\n");

    check("asked of MATLAB", matlab_check_statement("x = 'a'\ny", "f.m"), "disp(checkcode('-text', [ ...\n'x = ''a''' 10 ...\n'y' 10 ...\n], 'f.m', '-id', '-severity', '-fix', '-string'));");
    check("no MATLAB, no program", std::to_string(matlab_check_programs("").size()), "0");

    for (size_t k = 0; k <= said.size(); ++k) {
        for (const MlFinding& f : matlab_check_read(said.substr(0, k), text)) matlab_suppress(text, f.line, f.id, false);
        matlab_fixes(matlab_check_read(said.substr(k), text.substr(0, k % text.size())), "");
    }
    if (failed == 0) std::puts("mlcheck: ok");
    return failed ? 1 : 0;
}
