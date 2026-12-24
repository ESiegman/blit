// The precision checkers read (precision.hpp): Herbgrind and Verrou each
// played back from what they said of tests/precision/root.c, into the one
// report; Verrou's search for lines against a program made up here; numbers
// in a program's output; which checkers a machine has; and the words.
//
//   blit_precision_test                            the tests
//   blit_precision_test record ID VALGRIND PROGRAM FILE
//       runs PROGRAM under that checker, and writes what it said to FILE
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

#include "precision.hpp"
#include "process.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static const PrecisionChecker& checker(const std::string& id) {
    for (const PrecisionChecker& c : precision_checkers())
        if (c.id == id) return c;
    std::abort();
}

// A recording: each run's words for what it was for, then what it said.
constexpr const char* kRun = "\x1d";

static int record(const std::string& id, const std::string& valgrind, const std::string& program, const std::string& file) {
    const std::unique_ptr<PrecisionRun> run = checker(id).start({valgrind, program, ""});
    std::ofstream out(file, std::ios::binary);
    std::string why;
    while (const std::optional<PrecisionStep> step = run->next()) {
        std::string said;
        ProcessSpec spec;
        spec.argv = {"/bin/sh", "-c", step->script};
        spec.in = Stdio::kPipe;
        process_run(spec, &said, 600'000, {}, step->input);
        out << kRun << step->doing << "\n" << said;
        if (!run->take(said, &why)) return std::printf("%s\n", why.c_str()), 1;
    }
    return 0;
}

static std::string slurp(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

static PrecisionReport played(const std::string& id) {
    const std::unique_ptr<PrecisionRun> run = checker(id).start({"/opt/v/bin/valgrind", "/p/root", "--n 3"});
    const std::string all = slurp("tests/precision/" + id + ".txt");
    std::vector<std::string_view> runs = str_split(all, kRun[0]);
    check((id + ": there is a recording").c_str(), runs.size() > 1);
    size_t at = 1;
    std::string why;
    while (const std::optional<PrecisionStep> step = run->next()) {
        if (at >= runs.size()) {
            check((id + ": no more runs than were recorded").c_str(), step->doing, "");
            break;
        }
        const size_t nl = runs[at].find('\n');
        check((id + ": the run asked for is the one recorded").c_str(), step->doing, std::string(runs[at].substr(0, nl)));
        check((id + ": it goes on").c_str(), run->take(runs[at].substr(nl + 1), &why));
        ++at;
    }
    check((id + ": every run was asked for").c_str(), at == runs.size());
    PrecisionReport r = run->report();
    r.checker = checker(id).name, r.program = "/p/root";
    return r;
}

static std::string shown(const PrecisionReport& r) {
    ViewText t;
    std::vector<PrecisionRow> rows;
    precision_text(&t, &rows, r, "/p", [](const PrecisionPlace&) { return std::string(); });
    check("a row for each line of the tab", static_cast<size_t>(std::ranges::count(t.text, '\n')) == rows.size());
    return t.text;
}

// A program that prints three numbers, under a Verrou that is made up: the
// first is spoiled by rounding line 7, the second by 20 and 31 together.
struct MadeUp {
    int runs = 0;
    std::string say(const PrecisionStep& s) {
        ++runs;
        const auto part = [](const char* name, const std::string& text) { return "\n==blit== " + std::string(name) + "\n" + text; };
        std::set<int> lines;
        const bool random = s.script.find("--rounding-mode=random") != std::string::npos;
        if (random && s.script.find("--source=") != std::string::npos) {
            for (const std::string_view l : str_split(s.input, '\n'))
                if (!l.empty()) lines.insert(std::atoi(std::string(str_split(l, '\t')[1]).c_str()));
        } else if (random) {
            for (int i = 1; i <= 40; ++i) lines.insert(i);
        }
        // (Not with every seed: the first two do no harm.)
        const bool bites = s.script.find("--vr-seed=1 ") == std::string::npos && s.script.find("--vr-seed=2 ") == std::string::npos;
        std::string out = "a = " + std::string(lines.contains(7) && bites ? "1.93000" : "1.25000") + "\n";
        out += "b = " + std::string(lines.contains(20) && lines.contains(31) && bites ? "nan" : "2.50000") + "\n";
        out += random ? "c = 3.00001\n" : "c = 3.00000\n";
        std::string src;
        for (int i = 1; i <= 40; ++i) src += "m.c\t" + std::to_string(i) + "\tmain\n";
        return part("status", "0\n") + part("out", out) + part("err", "") + part("log", "") + part("cc", "") + part("src", src);
    }
};

int main(int argc, char** argv) {
    if (argc == 6 && std::string(argv[1]) == "record") return record(argv[2], argv[3], argv[4], argv[5]);

    // ---- a planted cancellation, by both checkers, in one format
    for (const char* id : {"herbgrind", "verrou"}) {
        PrecisionReport r = played(id);
        const auto at = std::ranges::find_if(r.losses, [](const PrecisionLoss& l) { return l.at.line == 8 && l.kind != PrecisionLoss::kRounds; });
        check((std::string(id) + ": the subtraction that cancels is found").c_str(), at != r.losses.end());
        if (at != r.losses.end()) {
            check((std::string(id) + ": in its file and function").c_str(), at->at.file.ends_with("root.c") && at->at.function == "small_root");
            check((std::string(id) + ": and how much is lost").c_str(), at->bits >= 20);
        }
        check((std::string(id) + ": no line of the sum is blamed").c_str(), std::ranges::none_of(r.losses, [](const PrecisionLoss& l) { return l.at.line == 14 || l.at.line == 15; }));
        check((std::string(id) + ": some result is spoiled").c_str(), !r.results.empty());
        for (const PrecisionResult& x : r.results) check((std::string(id) + ": each result leads back to small_root").c_str(), !x.causes.empty() && r.losses[x.causes[0]].at.function == "small_root");
        if (std::getenv("SHOW")) std::printf("%s\n", shown(r).c_str());
        else (void)shown(r);
        precision_places(&r, "/p/other/root.c\n/p/src/root.c\n", "", [](const std::string& p) { return p == "/p/src/root.c" ? slurp("tests/precision/root.c") : std::string("int x;\n"); });
        check((std::string(id) + ": listed at the file with the function").c_str(), std::ranges::any_of(precision_problems(r), [](const BuildProblem& b) { return b.path.ends_with("/src/root.c") || b.path.ends_with("precision/root.c"); }));
    }

    // ---- the search
    {
        const std::unique_ptr<PrecisionRun> run = checker("verrou").start({"valgrind", "/p/m", ""});
        MadeUp m;
        std::string why;
        while (const std::optional<PrecisionStep> step = run->next())
            if (!run->take(m.say(*step), &why)) break;
        const PrecisionReport r = run->report();
        std::string found;
        for (const PrecisionLoss& l : r.losses) found += std::to_string(l.at.line) + " ";
        std::vector<std::string> words;
        for (const PrecisionResult& x : r.results) {
            std::string s = precision_named(x) + ", " + precision_words(x) + ":";
            std::vector<u32> lines;
            for (const size_t c : x.causes) lines.push_back(r.losses[c].at.line);
            std::ranges::sort(lines);
            for (const u32 l : lines) s += " " + std::to_string(l);
            words.push_back(s);
        }
        check("two results are spoiled", words.size() == 2);
        if (words.size() == 2) {
            check("the first by a line", words[0], "number 1 printed, 1.25000, none of its 6 digits hold: 7");
            check("the second by two together", words[1], "number 2 printed, 2.50000, none of its 6 digits hold: 20 31");
        }
        check("and no other line", r.losses.size() == 3);
        check("the two are said to be", std::ranges::any_of(r.notes, [](const std::string& n) { return n == "Only together do these lines spoil a result: m.c:20, m.c:31."; }));
        check("in a number of runs that can be waited for", m.runs < 300 ? "" : std::to_string(m.runs), "");
    }

    // ---- what went wrong
    {
        std::string why;
        const std::unique_ptr<PrecisionRun> run = checker("verrou").start({"valgrind", "/p/m", ""});
        check("a checker that does not start", !run->take("\n==blit== status\n1\n\n==blit== out\n\n==blit== err\nvalgrind: failed to start tool 'verrou' for platform 'amd64-linux': No such file or directory\n", &why));
        check("says why", why, "failed to start tool 'verrou' for platform 'amd64-linux': No such file or directory");
    }

    // ---- which checkers there are
    {
        const PrecisionFound f = precision_found("machine Linux x86_64\ntool verrou /opt/my tools/bin/valgrind\n");
        check("a checker found", f.tools.contains("verrou") && f.tools.at("verrou") == "/opt/my tools/bin/valgrind" && f.tools.size() == 1);
        const std::string mac = precision_missing(precision_found("machine Darwin arm64\n"), "");
        check("a machine that can run neither is told so", mac, "Neither Herbgrind nor Verrou runs on this machine (Darwin arm64): they need Linux. Open the project on a Linux machine to check its precision there");
        const std::string pi = precision_missing(precision_found("machine Linux aarch64\n"), "pi");
        check("one that can run one of them: that one", pi.find("Verrou (https") != std::string::npos && pi.find("Herbgrind (") == std::string::npos && pi.find("on pi") != std::string::npos);
        check("a folder with a space is quoted", precision_probe({"/a b"}).find("'/a b/bin/valgrind'") != std::string::npos);
    }

    // ---- the numbers printed
    {
        const auto text = [](std::string_view s) {
            std::string o;
            for (const PrintedNumber& n : printed_numbers(s)) o += n.text + "/" + std::to_string(n.digits) + " ";
            return o;
        };
        check("numbers", text("x2 = -1.50e-07, 0x1f 3rd 0.0012 (12) nan -inf .5\n"), "-1.50e-07/3 0.0012/2 12/2 nan/1 -inf/1 .5/1 ");
        const auto hold = [](const char* a, const char* b) { return std::to_string(digits_that_hold(printed_numbers(a)[0], printed_numbers(b)[0])); };
        check("the same", hold("1.2345", "1.2345"), "5");
        check("off by one in the last", hold("1.2345", "1.2346"), "5");
        check("two digits hold", hold("1.2345", "1.2445"), "2");
        check("none", hold("1.2345", "-3.1"), "0");
        check("a zero that is no longer one", hold("0.0000", "0.4000"), "0");
        check("a NaN", hold("1.5", "nan"), "0");
    }

    // ---- the parts of a script's output
    {
        const std::map<std::string, std::string> p = precision_parts("noise\n==blit== out\na\nb\n\n==blit== err\n\n==blit== last\nx");
        check("a part as it was written", p.at("out"), "a\nb\n");
        check("an empty one", p.at("err"), "");
        check("the last", p.at("last"), "x");
    }

    // ---- a report's expressions and inputs
    {
        const std::unique_ptr<PrecisionRun> run = checker("herbgrind").start({"valgrind", "/p/m", ""});
        std::string why;
        const std::string said = "\n==blit== status\n0\n\n==blit== out\n\n==blit== err\n\n==blit== report\n"
            "(compare\n  (function \"main\")\n  (filename \"m.c\")\n  (line-num 9)\n  (instr-addr 40)\n  (percent-wrong 50)\n  (num-wrong 2)\n  (num-calls 4)\n  (influences\n    (\n    (\n     (expr\n"
            "       (FPCore (x y)\n      :pre (and (<= 1.000000 x 2.000000))\n         (- x (* (- y) (- x (+ y 0.500000))))))\n     (var-problematic-ranges\n       (x\n         (range-min 1.000000)\n         (range-max 1.000000e16))\n"
            "       (y\n         (range-min inf)\n         (range-max -inf)))\n     (example problematic input (3.000000, 4.000000))\n     (function \"f\")\n     (filename \"m.c\")\n     (line-num 3)\n     (instr-addr 20)\n"
            "     (avg-error 12.400000)\n     (max-error 30.000000)\n     (avg-local-error 1.0)\n     (max-local-error 2.0)\n     (num-calls 4))\n    )\n  )\n)\n\n";
        check("a report is taken", run->take(said, &why));
        PrecisionReport r = run->report();
        check("one loss, one result", r.losses.size() == 1 && r.results.size() == 1);
        if (r.losses.size() == 1 && r.results.size() == 1) {
            check("its expression as C has it", r.losses[0].expression, "x - -y * (x - (y + 0.5))");
            precision_places(&r, "/p/m.c\n", "ssh://box", [](const std::string&) { return std::string(); });
            check("on another machine", r.losses[0].at.file, "ssh://box/p/m.c");
            check("the note after its line", precision_note(r, "ssh://box/p/m.c", 3), "12 bits wrong on average, 30 bits at worst \xC2\xB7 with x from 1 to 1e+16, y = 4");
            check("and after the result's", precision_note(r, "ssh://box/p/m.c", 9), "a comparison: wrong 2 of 4 times \xE2\x86\x90 m.c:3");
            check("the lines with a note", precision_lines(r, "ssh://box/p/m.c") == std::vector<u32>{3, 9});
            const std::vector<BuildProblem> b = precision_problems(r);
            check("as a problem", b.size() == 1 && b[0].line == 3 && b[0].severity == 2 && b[0].notes.size() == 1 && b[0].notes[0].line == 9);
        }
        // No line in the report, and addresses looked up: a program with DWARF 5.
        {
            const std::unique_ptr<PrecisionRun> other = checker("herbgrind").start({"valgrind", "/p/m", ""});
            std::string plain = said;
            for (size_t at; (at = plain.find("\"m.c\"")) != std::string::npos;) plain.replace(at, 5, "\"Unknown\"");
            check("its lines looked up", other->take(plain + "==blit== lines\n20\tf(double)\t/p/m.c:3 (discriminator 2)\t\n40\t??\t??:0\t\n", &why));
            const PrecisionReport o = other->report();
            check("are the operation's", o.losses.size() == 1 && o.losses[0].at.file == "/p/m.c" && o.losses[0].at.line == 3 && o.losses[0].at.function == "f(double)");
            check("and none where there is none", o.results.size() == 1 && !o.results[0].at.line);
        }
        check("a report cut short does no harm", [&] {
            for (size_t n = 40; n < said.size(); n += 7) {
                std::string w;
                (void)checker("herbgrind").start({"valgrind", "/p/m", ""})->take(said.substr(0, n), &w);
            }
            return true;
        }());
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("precision: all passed\n");
    return failed ? 1 : 0;
}
