// The findings a project accepts (accepted.hpp): .blit/accepted.txt and the
// three files before it read, what an entry matches, its end date, the older
// files moved over, the marks each tool reads itself (acceptedmarks.hpp),
// and which entries match nothing any more.
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "accepted.hpp"
#include "acceptedmarks.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// "line KIND what|where|words|reason|until", by entry.
static std::string shown(const std::vector<Accepted>& list) {
    std::string out;
    for (const Accepted& a : list) {
        out += std::to_string(a.line) + " " + accepted_checker(a) + " " + a.what + "|" + a.where + "|" + a.words + "|" + a.reason + "|" + a.until;
        if (a.first) out += "|" + std::to_string(a.first) + "-" + std::to_string(a.last);
        out += a.partly ? " partly\n" : "\n";
    }
    return out;
}
static std::string wrong(const AcceptedText& t) {
    std::string out;
    for (const auto& [line, why] : t.wrong) out += std::to_string(line) + " " + why + "\n";
    return out;
}
static AcceptedStore store_of(std::string_view text, AcceptedForm form, const char* today = "2026-12-31") {
    AcceptedStore s;
    s.list = accepted_read(text, form).list, s.today = today;
    return s;
}
static std::string by(const AcceptedStore& s, const AcceptedFinding& f) {
    const Accepted* a = s.find(f);
    return a ? std::to_string(a->line) + " " + a->reason : "none";
}

static void readers() {
    const AcceptedText t = accepted_read(
        "# blit accepted findings, version 1\n"
        "rule ERR33-C src/my log.c: nowhere: to say it\r\n"
        "rule no-malloc tools/** until 2027-06-30: on the desk\n"
        "crossing cfg.mode -> f.*: written before clk_b runs\n"
        "\n"
        "reset top.rst_n in clk_b until 2027-01-01: the board's: in step\n"
        "message Synth 8-3331 \"port \\\"u_debug\\\": open\": left open on purpose\n"
        "message Synth 8-7080 until 2027-02-03: small designs are not parallel\n",
        AcceptedForm::kAll);
    check("accepted.txt", shown(t.list),
          "2 Rule checks ERR33-C|src/my log.c||nowhere: to say it|\n"
          "3 Rule checks no-malloc|tools/**||on the desk|2027-06-30\n"
          "4 Clock domain cfg.mode|f.*||written before clk_b runs|\n"
          "6 Clock domain top.rst_n|clk_b||the board's: in step|2027-01-01\n"
          "7 Vivado Synth 8-3331||port \"u_debug\": open|left open on purpose|\n"
          "8 Vivado Synth 8-7080|||small designs are not parallel|2027-02-03\n");
    check("none of it wrong", wrong(t), "");
    check("lines that are none", wrong(accepted_read("rule no-atoi src/a.c:\nrule no-atoi src/a.c\nrule x: y\ncrossing a.b: c\nreset a.b: c\nmessage Synth 8-1 \"x: y\nwhat\nrule a b until 2027-02-30: c\n", AcceptedForm::kAll)),
          "1 This waiver has no reason, so it waives nothing: write one after a colon\n"
          "2 This waiver has no reason, so it waives nothing: write one after a colon\n"
          "3 A rule's entry is \"rule RULE PATH: reason\"\n"
          "4 A crossing's waiver is \"crossing FROM -> TO: reason\"\n"
          "5 A reset's waiver is \"reset NAME in CLOCK: reason\"\n"
          "6 A message's entry is \"message ID: reason\", or \"message ID \"WORDS\": reason\"\n"
          "7 Not an entry: it begins with rule, crossing, reset, message, secret or advisory, as the file's first lines show\n"
          "8 There is no such day: an end date is \"until 2027-06-30\", before the colon\n");
    const AcceptedText later = accepted_read("# blit accepted findings, version 2\nrule a b: c\ngroup a b: c\n", AcceptedForm::kAll);
    check("a later blit's: what is known is read, and it is said once", shown(later.list) + std::to_string(later.wrong.size()) + (later.newer ? " newer" : ""), "2 Rule checks a|b||c|\n1 newer");
}

// The files of the blits before, as those read them.
static void older() {
    const AcceptedText rules = accepted_read("# c\n\nERR33-C src/log.c: nowhere: to say it\nno-malloc tools/**: on the desk\nno-atoi src/a.c:\nnonsense\nno-atoi: x\n", AcceptedForm::kRules);
    check("rule-waivers.txt", shown(rules.list), "3 Rule checks ERR33-C|src/log.c||nowhere: to say it|\n4 Rule checks no-malloc|tools/**||on the desk|\n");
    check("rule-waivers.txt: the lines that are none", wrong(rules),
          "5 This waiver has no reason, so it waives nothing: write one after a colon\n6 Not a waiver: \"RULE PATH: reason\"\n7 Not a waiver: \"RULE PATH: reason\"\n");

    const AcceptedText cdc = accepted_read("# accepted\ncrossing cfg.mode -> f.*: written before clk_b runs\r\n\nreset top.rst_n in clk_b: the board's: in step\ncrossing a.b -> c.d\nwhat\ncrossing a.b: c\nreset a.b in c:  \n",
                                           AcceptedForm::kDomains);
    check("cdc-waivers.txt", shown(cdc.list), "2 Clock domain cfg.mode|f.*||written before clk_b runs|\n4 Clock domain top.rst_n|clk_b||the board's: in step|\n");
    check("cdc-waivers.txt: the lines that are none", wrong(cdc),
          "5 This waiver has no reason, so it waives nothing: write one after a colon\n"
          "6 Not a waiver: \"crossing FROM -> TO: reason\" or \"reset NAME in CLOCK: reason\"\n"
          "7 A crossing's waiver is \"crossing FROM -> TO: reason\"\n"
          "8 This waiver has no reason, so it waives nothing: write one after a colon\n");

    const AcceptedText messages = accepted_read("# hidden\nSynth 8-7080\nSynth 8-3331: u_debug  # open on purpose\n[Synth 8-6014] unused\n", AcceptedForm::kMessages);
    check("messages.txt: one with no reason hides, as it did", shown(messages.list) + wrong(messages),
          "2 Vivado Synth 8-7080||||\n3 Vivado Synth 8-3331||u_debug|open on purpose|\n4 Vivado Synth 8-6014||unused||\n");
}

static void matches() {
    const AcceptedStore s = store_of(
        "rule ERR33-C src/log.c: one\nrule no-malloc tools/**: two\ncrossing cfg.mode -> f.*: three\nreset top.rst_n in clk_b: four\nmessage Synth 8-3331 \"u_debug\": five\n"
        "rule old src/a.c until 2026-12-30: six\nrule today src/a.c until 2026-12-31: seven\n",
        AcceptedForm::kAll);
    check("a rule in its file", by(s, {Accepted::kRule, "ERR33-C", "src/log.c", {}, 3}), "1 one");
    check("not another rule", by(s, {Accepted::kRule, "ERR34-C", "src/log.c", {}, 3}), "none");
    check("any folder", by(s, {Accepted::kRule, "no-malloc", "tools/a/b.c", {}, 3}), "2 two");
    check("a crossing, by a pattern", by(s, {Accepted::kCrossing, "cfg.mode", "f.mode_b", {}, 0}), "3 three");
    check("not another", by(s, {Accepted::kCrossing, "cfg.mode2", "f.mode_b", {}, 0}), "none");
    check("a reset", by(s, {Accepted::kReset, "top.rst_n", "clk_b", {}, 0}), "4 four");
    check("a reset's is no crossing's", by(s, {Accepted::kCrossing, "top.rst_n", "clk_b", {}, 0}), "none");
    check("a message with its words", by(s, {Accepted::kMessage, "Synth 8-3331", {}, "design top has port u_debug open", 0}), "5 five");
    check("not without them", by(s, {Accepted::kMessage, "Synth 8-3331", {}, "design top has port tx open", 0}), "none");
    check("one that ended yesterday accepts nothing", by(s, {Accepted::kRule, "old", "src/a.c", {}, 1}), "none");
    check("its last day is in it", by(s, {Accepted::kRule, "today", "src/a.c", {}, 1}), "7 seven");
    Accepted a;
    a.what = "r", a.where = accepted_path("src/a[1]*.c");
    check("a path's own * and [ are only characters", std::string(accepted_matches(a, {Accepted::kRule, "r", "src/a[1]*.c", {}, 1}) ? "itself" : "not itself") +
                                                          (accepted_matches(a, {Accepted::kRule, "r", "src/a1b.c", {}, 1}) ? ", another" : ""), "itself");
}

// A possible secret, by a hash and never its text; an advisory, by any of its names and until a day.
static void secrets_and_advisories() {
    const std::string hash = "0123456789abcdef0123456789abcdef", other = "1123456789abcdef0123456789abcdef";
    const AcceptedText t = accepted_read("secret aws-key tests/my keys.py " + hash + ": made up\nsecret generic tests/** " + hash + " until 2027-06-30: r: s\n"
                                         "advisory GHSA-1 Jinja_2 until 2026-12-31: no template is a user's\nadvisory CVE-3 org.x:y until 2027-06-30: not called\n",
                                         AcceptedForm::kAll);
    check("their entries", shown(t.list) + wrong(t),
          "1 Secrets aws-key|tests/my keys.py|" + hash + "|made up|\n2 Secrets generic|tests/**|" + hash + "|r: s|2027-06-30\n"
          "3 Packages GHSA-1|Jinja_2||no template is a user's|2026-12-31\n4 Packages CVE-3|org.x:y||not called|2027-06-30\n");
    const std::string form = "A secret's entry is \"secret RULE PATH HASH: reason\", its hash as blit writes it, never the secret itself\n";
    check("lines that are none", wrong(accepted_read("secret aws-key tests/k.py: r\nsecret aws-key tests/k.py hunter2: r\nsecret aws-key tests/k.py " + hash + ":\nadvisory GHSA-1 jinja2: r\nadvisory GHSA-1: r\nadvisory GHSA-1 x until 2027-02-30: r\n", AcceptedForm::kAll)),
          "1 " + form + "2 " + form + "3 This waiver has no reason, so it waives nothing: write one after a colon\n"
          "4 An advisory is accepted until a day, so this accepts nothing: write \"until 2027-06-30\" before the colon\n"
          "5 An advisory's entry is \"advisory ID PACKAGE until 2027-06-30: reason\"\n6 There is no such day: an end date is \"until 2027-06-30\", before the colon\n");
    AcceptedStore s;
    s.list = t.list, s.today = "2026-12-31";
    check("a secret, on any line", by(s, {Accepted::kSecret, "aws-key", "tests/my keys.py", hash, 900}), "1 made up");
    check("another secret, rule or file is not it", by(s, {Accepted::kSecret, "aws-key", "tests/my keys.py", other, 1}) + by(s, {Accepted::kSecret, "gcp-key", "tests/my keys.py", hash, 1}) + by(s, {Accepted::kSecret, "aws-key", "src/my keys.py", hash, 1}), "nonenonenone");
    check("one with no hash is none's", by(s, {Accepted::kSecret, "aws-key", "tests/my keys.py", "", 1}), "none");
    check("an advisory on its last day", by(s, {Accepted::kAdvisory, "GHSA-1", "jinja-2", {}, 0}), "3 no template is a user's");
    check("by another of its names", by(s, {Accepted::kAdvisory, "PYSEC-9", "jinja-2", {}, 0, {"CVE-1", "GHSA-1"}}), "3 no template is a user's");
    check("not of another package, nor another advisory", by(s, {Accepted::kAdvisory, "GHSA-1", "lodash", {}, 0}) + by(s, {Accepted::kAdvisory, "GHSA-2", "jinja-2", {}, 0, {"CVE-1"}}), "nonenone");
    s.today = "2027-01-01";
    check("past its date: listed again", by(s, {Accepted::kAdvisory, "GHSA-1", "jinja-2", {}, 0}), "none");

    std::string why, file;
    for (const Accepted& a : t.list) file = accepted_added(file, a, &why);
    check("written and read again", shown(accepted_read(file, AcceptedForm::kAll).list).substr(file.empty() ? 0 : 3), shown([&] {
                                                                                                                         std::vector<Accepted> l = t.list;
                                                                                                                         for (Accepted& a : l) a.line += static_cast<u32>(std::count(file.begin(), file.end(), '\n')) - 4;
                                                                                                                         return l;
                                                                                                                     }()).substr(3));
    Accepted a = t.list.at(2);
    a.until.clear();
    check("none without a day", accepted_added("", a, &why) + why, "an advisory is accepted until a day");
    check("days", std::string(accepted_day("2028-02-29") ? "y" : "n") + (accepted_day("2027-02-29") ? "y" : "n") + (accepted_day("soon") ? "y" : "n") + (accepted_day(accepted_in_days(90)) ? "y" : "n") + (accepted_in_days(90) > accepted_today() ? "y" : "n"), "ynnyy");
}
static void added() {
    std::string why, until;
    Accepted a;
    a.what = "ERR33-C", a.where = "src/my log.c", a.reason = "two\nlines", a.until = "2027-06-30";
    const std::string one = accepted_added("", a, &why);
    check("the first added, under what the file is", one.substr(0, one.find('\n')) + " ... " + one.substr(one.rfind('\n', one.size() - 2) + 1),
          "# blit accepted findings, version 1 ... rule ERR33-C src/my log.c until 2027-06-30: two lines\n");
    check("read again", std::to_string(accepted_read(one, AcceptedForm::kAll).list.size()) + accepted_read(one, AcceptedForm::kAll).list.at(0).reason, "1two lines");
    Accepted m;
    m.kind = Accepted::kMessage, m.what = "Synth 8-1", m.words = "a \"b\": c\\d", m.reason = "r";
    check("words with quotes and colons", accepted_read(accepted_line(m), AcceptedForm::kAll).list.at(0).words, "a \"b\": c\\d");
    check("a file's own lines kept", accepted_added("# mine\nrule a b: c", m, &why), "# mine\nrule a b: c\nmessage Synth 8-1 \"a \\\"b\\\": c\\\\d\": r\n");
    a.reason = " ";
    check("none without a reason", accepted_added("", a, &why) + why, "a waiver needs its reason");
    a.reason = "r", a.where = "src/a:b.c";
    check("none that would be read as another", accepted_added("", a, &why) + why, "its names cannot be written in .blit/accepted.txt");
    a.where = "src/a.c";
    check("nothing into a later blit's file", accepted_added("# blit accepted findings, version 7\n", a, &why).empty() ? "no" : "yes", "no");

    const auto typed = [&](const char* s) {
        until.clear(), why.clear();
        const std::string r = accepted_reason(s, &until, &why);
        return r + "|" + until + "|" + why;
    };
    check("a reason typed", typed("  checked by hand \\"), "checked by hand||");
    check("with an end", typed("waiting on the vendor, until 2027-06-30"), "waiting on the vendor|2027-06-30|");
    check("\"until\" as a word", typed("unused until the next board"), "unused until the next board||");
    check("no such day", typed("r until 2027-02-31"), "||there is no such day: an end date is \"until 2027-06-30\"");
    check("nothing", typed(" \t"), "||a waiver needs its reason");
    check("only an end", typed("until 2027-06-30"), "|2027-06-30|a waiver needs its reason");
    until.clear();
    check("a comment's", accepted_comment_read(accepted_comment("r: s", "2027-06-30"), &until) + "|" + until, "r: s|2027-06-30");
}

static void moved() {
    AcceptedMove m = accepted_move("", "# Findings of the rule checks that this project accepts, a line each, with the reason:\n#   RULE PATH: reason\n\n# the log's\nERR33-C src/log.c: nowhere to say it\nno-atoi src/a.c:\n",
                                   AcceptedForm::kRules);
    check("an older file's lines, with their comments", m.store.substr(m.store.find("colon ends one")), "colon ends one after that day.\n# the log's\nrule ERR33-C src/log.c: nowhere to say it\n");
    check("what has no reason stays", m.left + std::to_string(m.moved) + " " + std::to_string(m.stay), "no-atoi src/a.c:\n1 1");
    m = accepted_move(m.store, "Synth 8-7080\nSynth 8-3331: u_debug  # open on purpose\n", AcceptedForm::kMessages);
    check("messages too, into the same", m.store.substr(m.store.rfind("rule ERR33")), "rule ERR33-C src/log.c: nowhere to say it\nmessage Synth 8-3331 \"u_debug\": open on purpose\n");
    check("a hidden one with no reason stays", m.left, "Synth 8-7080\n");
    m = accepted_move("", "crossing a.b -> c.d: once\n", AcceptedForm::kDomains);
    check("nothing left", m.left + accepted_read(m.store, AcceptedForm::kAll).list.at(0).reason, "once");
}

static void marks() {
    check("a .vlt's", shown(accepted_marks("/p/waive.vlt",
                                           "`verilator_config\n// Waived: y is never above 7\nlint_off -rule WIDTHEXPAND -file \"*rtl/core.sv\" -lines 12\n"
                                           "lint_off -rule UNUSEDSIGNAL -file \"*/ip/*\" -lines 3-9 -match \"*spare*\" // the vendor's\n\n"
                                           "lint_off -rule DECLFILENAME\nlint_on -rule WIDTH\nlint_off -rule X -scope \"top.*\"\n")),
          "3 Verilator WIDTHEXPAND|*rtl/core.sv||y is never above 7||12-12\n"
          "4 Verilator UNUSEDSIGNAL|*/ip/*|*spare*|the vendor's||3-9\n"
          "6 Verilator DECLFILENAME||||\n"
          "8 Verilator X|||| partly\n");
    check("cppcheck's list", shown(accepted_marks("/p/cppcheck-suppressions.txt", "# the HAL's casts\nmisra-c2012-11.4\nmisra-c2012-10.4:src/uart.c:31  // a byte\n\nunreadVariable:src/a.c\n")),
          "2 cppcheck misra-c2012-11.4|||the HAL's casts|\n3 cppcheck misra-c2012-10.4|src/uart.c||a byte||31-31\n5 cppcheck unreadVariable|src/a.c|||\n");
    check("comments in C", shown(accepted_marks("/p/a.c",
                                                "// Waived until 2027-06-30: checked before\n// NOLINTNEXTLINE(cert-err34-c, cert-err33-c)\nx = atoi(s);\n"
                                                "y = 1;  // cppcheck-suppress unreadVariable ; read by the debugger\nconst char* s = \"NOLINT\";\nz = 2;  // NOLINT\n"
                                                "// NOLINTEND(x)\n// nosemgrep: no-atoi\n")),
          "2 clang-tidy cert-err34-c|/p/a.c||checked before|2027-06-30|2-3\n2 clang-tidy cert-err33-c|/p/a.c||checked before|2027-06-30|2-3\n"
          "4 cppcheck unreadVariable|/p/a.c||read by the debugger||4-4\n6 clang-tidy *|/p/a.c||||6-6\n8 semgrep no-atoi|/p/a.c||||8-8\n");
    check("two tools' marks, one reason before both", shown(accepted_marks("/p/a.c", "  // Waived: r\n  // cppcheck-suppress arrayIndexOutOfBounds ; NOLINTNEXTLINE(cert-arr30-c)\n")),
          "2 cppcheck arrayIndexOutOfBounds|/p/a.c||r||2-2\n2 clang-tidy cert-arr30-c|/p/a.c||r||2-2\n");
    check("Verilog's", shown(accepted_marks("/p/a.sv", "assign a = 4'd3; // verilator lint_off WIDTH UNUSED the bus is wider\n// verilator lint_on WIDTH\n")),
          "1 Verilator WIDTH|/p/a.sv||the bus is wider||1-1\n1 Verilator UNUSED|/p/a.sv||the bus is wider||1-1\n");
    check("Python's", shown(accepted_marks("/p/a.py", "# Waived: trusted input\n# nosemgrep: no-eval\neval(s)\nt = '# nosemgrep'\n# ast-grep-ignore: no-x\n\n# why\nf(s)\n")),
          "2 semgrep no-eval|/p/a.py||trusted input||2-3\n5 ast-grep no-x|/p/a.py||||5-8\n");
}

static std::string told(const AcceptedLook& l, const Accepted& a) {
    const AcceptedUse u = l.use(a);
    return std::to_string(u.count) + (u.why.empty() ? "" : " " + u.why);
}

static void cppcheck() {
    const std::vector<CppcheckUnused> u = cppcheck_unused(
        "src/a.c:4:0: information: Unmatched suppression: unreadVariable [unmatchedSuppression]\n"
        "nofile:0:0: information: Unmatched suppression: misra-c2012-11.4 [unmatchedSuppression]\n"
        "src/a.c:9:1: information: Include file not found [missingInclude]\n");
    std::string got;
    for (const CppcheckUnused& x : u) got += x.id + "|" + x.path + "|" + std::to_string(x.line) + "\n";
    check("what cppcheck says matched nothing", got, "unreadVariable|src/a.c|4\nmisra-c2012-11.4||0\n");
    const std::vector<Accepted> here = accepted_marks("/p/src/a.c", "// cppcheck-suppress unreadVariable\n// why\n\nint x;\nint y; // cppcheck-suppress unreadVariable\n");
    const std::vector<Accepted> list = accepted_marks("/p/cppcheck-suppressions.txt", "misra-c2012-11.4\n");
    const AcceptedLook cert = cppcheck_look("/p", u, false), misra = cppcheck_look("/p", u, true);
    check("the comment it is", told(cert, here.at(0)), "0 cppcheck finds no unreadVariable there now");
    check("not the next", told(cert, here.at(1)), "-1");
    check("a misra one is the MISRA run's to say", told(cert, list.at(0)) + ", " + told(misra, list.at(0)), "-1, 0 cppcheck finds no misra-c2012-11.4 there now");
}

static void verilator() {
    VerilatorLook l;
    l.root = "/p", l.dir = "/p";
    l.linted = {"/p/rtl/core.sv"}, l.sources = {"/p/rtl/core.sv", "/p/rtl/other.sv"};
    l.found = {{Accepted::kVerilator, "WIDTHEXPAND", "/p/rtl/core.sv", "Operator ADD expects 8 bits", 12}, {Accepted::kVerilator, "WIDTHTRUNC", "/p/rtl/core.sv", "x", 20}};
    const auto use = [&](const char* line) {
        const std::vector<Accepted> a = accepted_marks("/p/waive.vlt", line);
        const AcceptedUse u = verilator_use(l, a.at(0));
        return std::to_string(u.count) + (u.why.empty() ? "" : " " + u.why);
    };
    check("its warning is there", use("lint_off -rule WIDTHEXPAND -file \"*rtl/core.sv\" -lines 12"), "1");
    check("its line moved away", use("lint_off -rule WIDTHEXPAND -file \"*rtl/core.sv\" -lines 11").substr(0, 1), "0");
    check("the code for several", use("lint_off -rule WIDTH -file \"*rtl/core.sv\""), "2");
    check("a file this lint did not read", use("lint_off -rule WIDTHEXPAND -file \"*rtl/other.sv\" -lines 3"), "-1");
    check("every file: not all of them were read", use("lint_off -rule UNUSEDSIGNAL"), "-1");
    check("what blit does not weigh", use("lint_off -rule UNUSEDSIGNAL -file \"*rtl/core.sv\" -scope \"top\""), "-1");
}

// A project's folder: its files together, and what Problems is given.
static void project() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("blit-accepted-" + std::to_string(::getpid()));
    fs::create_directories(dir / ".blit");
    fs::create_directories(dir / "build");
    const auto write = [&](const char* name, const char* text) { std::ofstream(dir / name) << text; };
    write(".blit/accepted.txt", "rule no-malloc src/pool.c: the pool's own\nrule no-malloc src/gone.c: it was here\nrule no-x src/a.c until 2020-01-01: for a while\nrule no-y src/a.c\n");
    write(".blit/rule-waivers.txt", "no-atoi src/args.c: checked before\n");
    write(".blit/messages.txt", "Synth 8-7080\n");
    write("a.sv", "x; // verilator lint_off WIDTH\n");
    write("build/b.sv", "x; // verilator lint_off WIDTH\n");
    write("waive.vlt", "// Waived until 2020-01-01: for a while\nlint_off -rule UNUSED\n");
    const std::string root = dir.string();
    const AcceptedStore s = accepted_load(root);
    std::string got;
    for (const Accepted& a : s.list) got += a.file.substr(root.size()) + ":" + std::to_string(a.line) + " " + a.what + "\n";
    check("the new file's and the older ones'", got,
          "/.blit/accepted.txt:1 no-malloc\n/.blit/accepted.txt:2 no-malloc\n/.blit/accepted.txt:3 no-x\n/.blit/rule-waivers.txt:1 no-atoi\n/.blit/messages.txt:1 Synth 8-7080\n");
    bool all = false;
    std::vector<Accepted> marks = accepted_marks_under(root, {}, &all);
    got.clear();
    for (const Accepted& a : marks) got += a.file.substr(root.size()) + ":" + std::to_string(a.line) + " " + a.what + "\n";
    check("the tools' marks, a build's left out", got + (all ? "all" : "not all"), "/a.sv:1 WIDTH\n/waive.vlt:2 UNUSED\nall");

    AcceptedLooks looks;
    looks.every_mark(root, std::move(marks));
    int again = 0;
    AcceptedLook rules;
    rules.root = root;
    rules.use = [](const Accepted& a) { return a.kind != Accepted::kRule ? AcceptedUse{} : a.where == "src/pool.c" ? AcceptedUse{2, ""} : AcceptedUse{0, a.what + " finds nothing there now"}; };
    rules.again = [&] { ++again; };
    looks.put("Rules", rules);
    AcceptedLook other;  // (another check that looked for one of them and found it)
    other.root = root;
    other.use = [](const Accepted& a) { return a.what == "no-atoi" ? AcceptedUse{1, ""} : AcceptedUse{}; };
    looks.put("CERT", other);
    got.clear();
    for (const BuildProblem& p : looks.problems(root, s)) got += p.path.substr(root.size()) + ":" + std::to_string(p.line) + " " + p.message + "\n";
    check("what Problems is given", got,
          "/.blit/accepted.txt:2 This waives nothing: no-malloc finds nothing there now\n"
          "/.blit/accepted.txt:3 Ended on 2020-01-01, so it waives nothing now: take it out, or give it another day\n"
          "/.blit/accepted.txt:4 This waiver has no reason, so it waives nothing: write one after a colon\n"
          "/waive.vlt:2 Ended on 2020-01-01, and Verilator still goes by it: take it out, or give it another day\n");
    looks.changed(root), looks.changed("/elsewhere");
    check("the checks told again", std::to_string(again), "1");
    check("its files", std::string(accepted_file(root + "/.blit/accepted.txt") ? "y" : "n") + (accepted_file("/p/.blit/cdc-waivers.txt") ? "y" : "n") + (accepted_file("/p/accepted.txt") ? "y" : "n"), "yyn");
    fs::remove_all(dir);
}

int main() {
    readers();
    older();
    matches();
    added();
    moved();
    marks();
    secrets_and_advisories();
    cppcheck();
    verilator();
    project();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("accepted: all passed\n");
    return 0;
}
