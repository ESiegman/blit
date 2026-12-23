// What the logpoints said (logpoints.hpp): each line known by its mark, its
// numbers found by its message, as rows and as columns to plot.
#include <cmath>
#include <cstdio>
#include <string>

#include "logpoints.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string taken(std::string out) {
    std::string s;
    for (const LogSaid& x : log_take(&out)) s += std::to_string(x.id) + ":" + x.text + "|";
    return s + " " + out;
}
static std::string values(const char* message, const char* said) {
    std::vector<std::string> v;
    if (!log_values(log_message(message), said, &v)) return "not its";
    std::string s;
    for (const std::string& x : v) s += "[" + x + "]";
    return s;
}
static std::string number(const char* v) {
    double d = 0;
    if (!log_number(v, &d)) return "none";
    char b[40];
    std::snprintf(b, sizeof b, "%g", d);
    return b;
}

int main() {
    // The marks (gdb's output, then lldb's, as they came from each): out of
    // what is shown, and each line its log point's.
    check("one", taken("[blit#1]a 0 of {1, 2, 3, 4}\n"), "1:a 0 of {1, 2, 3, 4}| a 0 of {1, 2, 3, 4}\n");
    check("two at once", taken("[blit#1]a 0\n[blit#12]b (1, 2)\n"), "1:a 0|12:b (1, 2)| a 0\nb (1, 2)\n");
    check("over two lines", taken("[blit#3]p {\n  x = 1\n}\n"), "3:p {\n  x = 1\n}| p {\n  x = 1\n}\n");
    check("none", taken("plain [blit] words\n"), " plain [blit] words\n");
    check("no number in it", taken("[blit#x]a\n"), " [blit#x]a\n");
    check("marked", log_mark(7, "i is {i}"), "[blit#7]i is {i}");

    check("a message's values", values("i {i} of {n}", "i 3 of 14"), "[3][14]");
    check("at its ends", values("{i}, {n}", "3, 14"), "[3][14]");
    check("one that has a brace in it", values("v={v} end", "v={1, 2} end"), "[{1, 2}]");
    check("another's", values("i {i} of {n}", "j 3 of 14"), "not its");
    check("no expression", values("here", "here"), "");

    check("a number", number("14"), "14");
    check("less than none", number(" -1.5"), "-1.5");
    check("hex", number("0x1f"), "31");
    check("a character's", number("65 'A'"), "65");
    check("a yes", number("true"), "1");
    check("its type before it", number("(int) 3"), "3");
    check("words", number("abc"), "none");
    check("a structure", number("{1, 2}"), "none");
    check("nothing", number(""), "none");

    LogBook book;
    const u32 a = book.point("/p/src/a.c", 7, "total {total}"), b = book.point("/p/src/a.c", 9, "i={i} name={name}");
    check("the same again", std::to_string(book.point("/p/src/a.c", 7, "total {total}") == a) + std::to_string(a != b), "11");
    check("another message there", std::to_string(book.point("/p/src/a.c", 7, "t {total}") != a), "1");
    book.add({a, "total 10"}, 1'000'000'000);
    book.add({b, "i=1 name=\"x\""}, 1'500'000'000);
    book.add({b, "i=3 name=\"y\""}, 1'600'000'000);
    book.add({a, "total 40"}, 2'000'000'000);
    book.add({99, "whose?"}, 2'000'000'000);
    check("kept", std::to_string(book.hits().size()) + " " + std::to_string(book.count()), "4 4");
    // The numbers alone, a column each; between a log point's own hits, the line between them.
    std::string s;
    for (const LogBook::Column& c : book.columns()) {
        s += c.name + ":";
        for (const double v : c.values) {
            char t[40];
            if (std::isnan(v)) std::snprintf(t, sizeof t, " -");
            else std::snprintf(t, sizeof t, " %g", v);
            s += t;
        }
        s += ";";
    }
    check("columns", s, "hit: 1 2 3 4;total: 10 20 30 40;i: - 1 3 -;");

    ViewText t;
    std::vector<i64> hit;
    log_text(&t, &hit, book, "/p", 0, 100);
    check("the tab", t.text.substr(t.text.find("\n\n") + 2),
          "    0.000  src/a.c:7  total 10\n    0.500  src/a.c:9  i=1 name=\"x\"\n    0.600  src/a.c:9  i=3 name=\"y\"\n    1.000  src/a.c:7  total 40\n");
    s.clear();
    for (const i64 h : hit) s += std::to_string(h) + " ";
    check("its lines' hits", s, "-1 -1 -1 0 1 2 3 ");
    t = {};
    log_text(&t, &hit, book, "/p", b, 1);
    check("one log point's, the last", t.text.substr(t.text.find("\n\n") + 2), "(the last 1)\n    0.600  src/a.c:9  i=3 name=\"y\"\n");
    book.clear();
    check("cleared", std::to_string(book.hits().size()) + " " + std::to_string(book.count() >= 4), "0 1");
    book.add({a, "total 5"}, 9'000'000'000);
    check("then again", std::to_string(book.hits().size()) + (book.hits().front().at == 0 ? " from 0" : " late"), "1 from 0");
    // The oldest let go of.
    for (size_t i = 0; i < LogBook::kMost + 10; ++i) book.add({a, "total 5"}, 9'000'000'000);
    check("no more than are kept", std::to_string(book.hits().size() == LogBook::kMost), "1");

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("ok\n");
    return 0;
}
