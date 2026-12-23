// Hardware tests (src/editor/hwtests.cpp): those in a file listed without
// running it, what the Lua that runs them says read, and a figure with its
// unit and limits as text.
#include <cstdio>
#include <string>

#include "hwtests.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected \"%s\"\n    got      \"%s\"\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string listed(std::string_view lua) {
    std::string s;
    for (const HwTest& t : hw_tests_in(lua)) s += (s.empty() ? "" : ", ") + t.name + "@" + std::to_string(t.line);
    return s;
}

int main() {
    check("by any name of the table", listed("local hw = blit.hardware\nhw.test('says hello', function(t) end)\n\nblit.hardware.test(\"sleeps\", { timeout = 5000 }, function(t) end)\n"), "says hello@2, sleeps@4");
    check("a comment's and a string's: not tests", listed("-- hw.test('no', function() end)\n--[[\nhw.test('nor this', function() end)\n]]\nlocal s = \"hw.test('x', function() end)\"\nhw.test('yes', function(t) end)\n"), "yes@6");
    check("one named as the file runs: left out", listed("for i = 1, 3 do hw.test('pin ' .. i, function(t) end) end\n"), "");
    check("a long string's name, an escaped quote", listed("hw.test([[a b]], f)\nhw.test('it\\'s', f)\n"), "a b@1, it's@2");
    check("another's test()", listed("t:test('x', f)\n test('y', f)\n"), "");
    check("an unfinished file", listed("hw.test('a', function(t)\nhw.test('b"), "a@1");

    HwTestNews n;
    check("a figure said", hw_test_news(R"({"kind":"measured","run":2,"test":"sleeps","name":"asleep","value":5.4,"unit":"uA","max":5,"ok":false})", &n)
                               ? std::to_string(n.run) + " " + n.test + ": " + n.measure.name + " " + hw_measure_text(n.measure) + (n.measure.ok ? "" : " out")
                               : "none",
          "1 sleeps: asleep 5.4 \xC2\xB5" "A (at most 5 \xC2\xB5" "A) out");
    check("a failure", hw_test_news(R"({"kind":"failed","run":1,"test":"a","line":12,"text":"Expected: 1\nReceived: 2","ms":31.5})", &n) && n.kind == HwTestNews::kFailed && n.line == 12 && n.run == 0 ? n.text : "none", "Expected: 1\nReceived: 2");
    check("another kind", hw_test_news(R"({"kind":"what"})", &n) ? "taken" : "none", "none");
    check("no JSON", hw_test_news("oops", &n) ? "taken" : "none", "none");

    check("microamps", hw_figure(4950, "uA"), "4.95 mA");
    check("a small one", hw_figure(0.00042, "A"), "420 \xC2\xB5" "A");
    check("nothing", hw_figure(0, "mA"), "0 mA");
    check("a rounding that carries", hw_figure(999.99, "uA"), "1 mA");
    check("a unit it does not know", hw_figure(12.5, "degC"), "12.5 degC");
    check("none", hw_figure(3, ""), "3");
    check("below zero", hw_figure(-1500, "mV"), "-1.5 V");
    HwMeasure m;
    m.unit = "V", m.value = 3.31, m.least = 3.2, m.most = 3.4;
    check("between limits", hw_measure_text(m), "3.31 V (3.2 V to 3.4 V)");
    m.most.reset();
    check("at least", hw_measure_text(m), "3.31 V (at least 3.2 V)");
    if (!failed) std::printf("all passed\n");
    return failed != 0;
}
