// blit's checks of MATLAB code (matlabcheck.hpp), each with a good and a
// bad example: tests/matlab/checks/bad.m says at each line what is found
// there (%! ID), and nothing is found in good.m; then the rules' edges,
// the reader's (matlabcode.hpp), Octave's ways of writing, and text that
// is cut off or runs very deep.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "matlabcheck.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string read(const std::string& path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// Each as line:col ID.
static std::string found(const std::string& text) {
    std::string out;
    for (const MatlabCheck& c : matlab_checks(text)) out += (out.empty() ? "" : " | ") + std::to_string(c.line) + ":" + std::to_string(c.col) + " " + c.id;
    return out;
}
// The same of a function's body, its lines from 1.
static std::string in(const std::string& body) { return found("function r = f(n, a, v), " + body + "\nend\n"); }
static std::string message(const std::string& body) {
    const std::vector<MatlabCheck> v = matlab_checks("function r = f(n, a, v), " + body + "\nend\n");
    return v.empty() ? std::string() : v[0].message;
}

static void examples(const std::string& dir) {
    const std::string bad = read(dir + "/bad.m"), good = read(dir + "/good.m");
    check("the examples are there", bad.empty() || good.empty() ? "no" : "yes", "yes");
    std::string want, got;
    u32 line = 0;
    for (const std::string_view l : str_split(bad, '\n')) {
        ++line;
        if (const size_t k = l.find("%! "); k != std::string_view::npos && line > 1) want += std::to_string(line) + " " + std::string(str_trim(l.substr(k + 3))) + "\n";
    }
    for (const MatlabCheck& c : matlab_checks(bad)) got += std::to_string(c.line) + " " + c.id + "\n";
    check("bad.m: each at its line, and no other", got, want);
    check("good.m: none", found(good), "");
}

static void growth() {
    check("a loop of a few rounds is no cost", in("\nr = [];\nfor k = 1:4, r(end+1) = k; end"), "");
    check("emptied each round: it does not grow", in("\nfor k = 1:n\nr = [];\nr(end+1) = k;\ndisp(r)\nend"), "");
    check("emptied each round of the outer loop: it does, in the inner", in("\nfor k = 1:n\nr = [];\nfor j = 1:n\nr(end+1) = k;\nend\nend"), "5:1 AGROW");
    check("one element, then the loop is left", in("\nr = [];\nfor k = 1:n\nif v(k), r(end+1) = k; break, end\nend"), "");
    check("a queue is taken from as well", in("\nr = [];\nq = a;\nwhile ~isempty(q)\nx = q(1); q(1) = [];\nq(end+1) = x - 1;\nend"), "");
    check("downwards: the first round makes it all", in("\nfor k = n:-1:1\nr(k) = k;\nend"), "");
    check("a parameter's size is not known", in("\nfor k = 1:n\na(k) = k;\nend\nr = a;"), "");
    check("made by a function not known", in("\nr = make(n);\nfor k = 1:n\nr(k) = k;\nend"), "");
    check("rows, and the size they want", message("\nfor k = 1:n\nr(k, :) = v;\nend"), "r grows each time round the loop, and MATLAB may copy all of it to make room: give it its full size before the loop, such as zeros(n, \xE2\x80\xA6)");
    check("a property", in("\nfor k = 1:n\na.list{end+1} = k;\nend"), "3:1 AGROW");
    check("another array each round", in("\nfor k = 1:n\na(k).list{end+1} = k;\nend"), "");
    check("a script's variable that load may have set", found("load data\nfor k = 1:n\nx(k) = 1;\nend\n"), "");
    check("a script's own", found("for k = 1:n\nx(k) = 1;\nend\n"), "2:1 AGROW");
}

static void copies() {
    check("find's numbers used as numbers", in("\nr = a(find(v));\nr = a(find(v > 1, 1));"), "");
    check("a slice of what the loop changes", in("\nfor k = 1:n\na(k, 1) = sum(a(:, 1));\nend\nr = a;"), "");
    check("a slice by the loop's variable", in("\nfor k = 1:n\nr = max(a(:, k));\nend"), "");
    check("a slice taken only in some rounds", in("\nfor k = 1:n\nif k == 1, r = a(:, 1); end\nend"), "");
    check("a fresh copy to change in each", in("\nfor k = 1:n\nw = a(:, 1);\nw(k) = 0;\nr = sum(w);\nend"), "");
    check("a copy whose first is read again", in("\nb = a * 2;\nr = b;\nr(1) = 0;\nr = r + b;"), "");
    check("a parameter's copy, no caller seen to throw its own away", in("\nr = a;\nr(1) = 0;"), "");
}

static void expanding() {
    check("the same way", in("\nx = 1:n;\ny = zeros(1, n);\nr = x + y;"), "");
    check("a row and a column of the same length", message("\nx = linspace(0, 1, n);\ny = ones(numel(x), 1);\nr = x .* y;"),
          "x is a row (1\xC3\x97n) and y a column (n\xC3\x97" "1), so .* takes every pair of them, n\xC3\x97n: turn one with .' to take them element by element");
    check("turned where they meet: meant", in("\nx = 1:n;\ny = 1:n;\nr = x + y.';\nr = x(:) - y;"), "");
    check("two lengths: a grid", in("\nm = numel(v);\nx = 1:n;\ny = zeros(m, 1);\nr = x + zeros(3, 1);"), "");
    check("a mean taken off each column", in("\nr = a - mean(a);\nr = a ./ sum(a, 2);"), "");
    check("a matrix product is not one", in("\nx = 1:n;\ny = ones(n, 1);\nr = x * y;"), "");
    check("turned on one path only: not known", in("\nx = zeros(n, 1);\nif v, x = x'; end\nr = x + (1:n);"), "");
    check("an array filled by its elements is a row", in("\nx = [];\nfor k = 1:5, x(k) = k; end\ny = zeros(5, 1);\nr = y - x;"), "5:5 expand");
    check("sizes from an arguments block", found("function r = f(x, y)\narguments\n  x (1,:) double\n  y (:,1) double\nend\nr = x + y;\nend\n"), "6:5 expand");
    check("a comparison, and max", in("\nx = 1:n;\ny = ones(n, 1);\nif any(x == y), r = max(x, y); end"), "4:8 expand | 4:21 expand");
}

static void parallel() {
    const auto body = [](const std::string& s) { return in("\nr = 0; y = zeros(1, n);\nparfor i = 1:n\n" + s + "\nend\ndisp(r), disp(y)"); };
    check("a temporary, a sliced one, reductions", body("t = v(i); y(i) = t; r = r + t;"), "");
    check("subtracted, and a function's", body("r = r - v(i);") + body("r = max(r, v(i));") + body("r = [r; v(i)];"), "");
    check("taken from: not one", body("r = v(i) - r;"), "4:12 parfor");
    check("two operators", body("r = r + v(i);\nr = r * 2;"), "5:1 parfor");
    check("read part of the way", body("r = r + v(i);\ny(i) = r;"), "5:8 parfor");
    check("the best so far, by an if", body("if v(i) > r, r = v(i); end"), "4:11 parfor");
    check("i + k and k - i by a fixed k", body("k = 3;") + body("y(i + n) = 1;") + body("y(n - i) = 1;"), "");
    check("an index worked out", body("y(2 * i) = 1;"), "4:1 parfor");
    check("a counter's", body("c = 1; y(c) = 1;"), "4:8 parfor");
    check("two indexes", body("y(i) = 1; r = r + y(i + 1);"), "4:19 parfor");
    check("a struct's field", body("a.x(i) = 1;"), "4:1 parfor");
    check("an inner loop's index", body("for j = 1:3, a(i, j) = j; end"), "");
    check("and one more than it", body("for j = 1:3, a(i, j + 1) = j; end"), "4:14 parfor");
    check("break of a loop inside", body("for j = 1:3, if v(j), break, end, end"), "");
    check("return, global, save, clear", body("return\nglobal g\nsave out\nclear t"), "4:1 parfor | 5:1 parfor | 6:1 parfor | 7:1 parfor");
    check("load by name, and into a variable", body("load data") + " " + body("s = load('data');"), "4:1 parfor ");
    check("a parfor inside", body("parfor j = 1:3, disp(j), end"), "4:1 parfor");
    check("its own variable set", body("i = i + 1;"), "4:1 parfor");
    check("downwards", in("\nparfor (i = n:-1:1, 4)\ndisp(i)\nend"), "2:13 parfor");
    check("a for loop is let be", in("\nfor i = 1:2:n\nr = v(i) - n;\nif r, break, end\nend"), "");
}

static void gpus() {
    check("whole arrays", in("\ng = gpuArray(a);\nfor k = 1:n\ng = g * 2;\nend\nr = gather(g);"), "");
    check("made there", in("\ng = zeros(1, n, 'gpuArray');\nfor k = 1:n\ng(k) = k;\nend\nr = g;"), "4:1 gpu");
    check("gpuArray's own makers", in("\ng = gpuArray.rand(1, n);\nr = 0;\nfor k = 1:n\nr = r + g(k);\nend"), "5:9 gpu");
    check("gathered first", in("\ng = gather(gpuArray(a));\nr = 0;\nfor k = 1:n\nr = r + g(k);\nend"), "");
    check("Octave's OpenCL arrays", in("\ng = oclArray(a);\nr = 0;\nfor k = 1:n\nr = r + ocl_to_octave(g(k));\nend"), "5:23 gpu");
    check("arrayfun's function, on the GPU", in("\ng = gpuArray(a);\nr = arrayfun(@(x) sum([x 1]), g);"), "3:23 gpu");
    check("and here", in("\nr = arrayfun(@(x) sum([x 1]), a);"), "");
}

static void accepted() {
    const auto one = [](const std::string& ok) { return found("for k = 1:n\nx(k) = 1; " + ok + "\nend\n"); };
    check("%#ok: all of a line's", one("%#ok"), "");
    check("by its name", one("%#ok<AGROW>") + one("%#ok<NASGU,AGROW>"), "");
    check("another's", one("%#ok<NASGU>"), "2:1 AGROW");
    std::string left;
    for (const MatlabCheck& c : matlab_unsaid(matlab_checks("for k = 1:n\nx(k) = 1;\ny(k) = x(find(x > k));\nend\n"), {{2, "AGROW"}, {3, "FNDSB"}, {4, "AGROW"}})) left += std::to_string(c.line) + " " + c.id + ";";
    check("what MATLAB's checker says, left to it", left, "3 AGROW;");
    check("the whole file's", found("%#ok<*AGROW>\nfor k = 1:n\nx(k) = 1;\nend\n"), "");
}

// What the reader makes of a line: each statement's kind and its expression, bracketed.
static std::string shape(const MatExpr& e) {
    std::string s;
    switch (e.kind) {
        case MatExpr::kUnknown: return "?";
        case MatExpr::kColon: return ":";
        case MatExpr::kEnd: return "end";
        case MatExpr::kText: return "'" + e.text + "'";
        case MatExpr::kNumber: case MatExpr::kName: return e.text;
        case MatExpr::kHandle: return "@" + e.text;
        case MatExpr::kField: s = "."; break;
        case MatExpr::kCall: s = "()"; break;
        case MatExpr::kCell: s = "{}"; break;
        case MatExpr::kMatrix: s = "[]"; break;
        case MatExpr::kCellArray: s = "cell"; break;
        case MatExpr::kRow: s = "row"; break;
        case MatExpr::kAnon: s = "@"; break;
        case MatExpr::kRange: s = ":"; break;
        default: break;
    }
    std::string out = "(" + s + e.text;
    for (const MatExpr& k : e.kids) out += " " + shape(k);
    return out + ")";
}
static std::string parsed(const std::string& text) {
    const MatSource f = matlab_read(text);
    std::string out;
    for (const MatFunction& fn : f.functions)
        for (const MatStmt& s : fn.body) {
            if (!out.empty()) out += " ; ";
            if (s.kind == MatStmt::kCommand) out += "!" + s.op + " " + s.words;
            for (const MatExpr& e : s.to) out += shape(e) + " " + s.op + "= ";
            if (s.kind != MatStmt::kCommand) out += shape(s.value);
        }
    return out;
}

static void reading() {
    check("a transpose and a text", parsed("a = b' + 'it''s';"), "a = (+ (' b) 'it's')");
    check("in brackets, blanks divide", parsed("a = [b' c -1 d - 1 (e) 'x'];"), "a = ([] (row (' b) c (- 1) (- d 1) e 'x'))");
    check("rows by lines, and a line that goes on", parsed("a = [1 2 ... (two)\n 3\n 4 5 6];"), "a = ([] (row 1 2 3) (row 4 5 6))");
    check("numbers and dots", parsed("a = 1./b.^2 + 1.5e-3.*c;"), "a = (+ (./ 1 (.^ b 2)) (.* 1.5e-3 c))");
    check("what binds first", parsed("a = -b^2 : c + 1 == d & e | f;"), "a = (| (& (== (: (- (^ b 2)) (+ c 1)) d) e) f)");
    check("end in an index", parsed("b = a{end-1}(2:end).c;"), "b = (.c (() ({} a (- end 1)) (: 2 end)))");
    check("several outputs", parsed("[a, ~, b.c(2)] = f(x{:});"), "a = ? = (() (.c b) 2) = (() f ({} x :))");
    check("a function without a name", parsed("f = {@(x, y) x + y, @sin};"), "f = (cell (row (@ (+ x y) x y) @sin))");
    check("commands", parsed("hold on\nclear x y; format long\nx = 1;"), "!hold on ; !clear x y ; !format long ; x = 1");
    check("comments", parsed("%{\n a = 1;\n%}\nb = 2; % c = 3\n"), "b = 2");
    check("Octave's", parsed("# one\nx += 1; y++;\nif x != 1 y = 2; endif"), "x += 1 ; y += 1 ; ?");
    const auto names = [](const std::string& text) {
        std::string out;
        for (const MatFunction& f : matlab_read(text).functions) out += (f.name.empty() ? "script" : f.name) + "/" + std::to_string(f.in.size()) + "/" + std::to_string(f.body.size()) + (f.shares ? "*" : "") + " ";
        return out;
    };
    check("functions with no end", names("function a(x)\nif x, y = 1; end\nfunction b\nz = 1;\n"), "a/1/1 b/0/1 ");
    check("with one, and one inside another", names("function a(x)\ny = 1;\n function b\n z = 1;\n end\nend\nfunction c\nend\n"), "a/1/1* b/0/1* c/0/0 ");
    check("a script's, and its functions", names("x = 1;\nf(x)\nfunction f(a, ~)\ndisp(a)\nend\n"), "script/0/2 f/2/1 ");
    check("a class", names("classdef C < handle\n properties (Access = private)\n  x = 1\n end\n methods\n  function o = C(x)\n   o.x = x;\n  end\n  function go(o), disp(o.x); end\n end\nend\n"), "C/1/1 go/1/1 ");
    check("Octave's default for a parameter", names("function a(x, o = struct ())\ny = 1;\nendfunction\n"), "a/2/1 ");
}

static void cut_off(const std::string& dir) {
    const std::string bad = read(dir + "/bad.m");
    for (size_t n = 0; n < bad.size(); n += 7) (void)matlab_checks(std::string_view(bad).substr(0, n));
    const auto many = [](const std::string& s, int n) {
        std::string out;
        while (n--) out += s;
        return out;
    };
    for (const std::string& s : {"x = " + many("a + ", 50000) + "1;", "x = " + many("(", 50000), "x = " + many("[{", 50000), many("if a\n", 20000), "x = a" + many("(1)", 50000), "x = " + many("-", 50000) + "1",
                                 many("for i = 1:n\n", 60) + "x(i) = 1;\n" + many("end\n", 60)})
        (void)matlab_checks(s);
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/matlab/checks";
    examples(dir);
    growth();
    copies();
    expanding();
    parallel();
    gpus();
    accepted();
    reading();
    cut_off(dir);
    if (!failed) std::puts("matlabcheck: all passed");
    return failed != 0;
}
