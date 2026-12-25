// Runbooks (src/editor/runbook.hpp): a checklist's steps and what is under
// each, a run begun, records put under its steps in place, where it goes on
// from; and a key of the front matter written (frontput.hpp).
#include <cstdio>
#include <string>

#include "frontput.hpp"
#include "runbook.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, size_t got, size_t want) { check(what, std::to_string(got), std::to_string(want)); }

// The steps in a line each: number, box, lines, where a record goes, cells, records.
static std::string steps(const std::string& text) {
    std::string out;
    for (const RunbookStep& s : runbook_read(text).steps) {
        out += (out.empty() ? "" : " | ") + (s.group ? "G" : std::to_string(s.number)) + (s.ticked ? "x" : "") + " " + s.text + " " + std::to_string(s.line) + "-" + std::to_string(s.own) + "-" + std::to_string(s.end);
        for (const auto& [a, b] : s.cells) out += " c" + std::to_string(a) + "-" + std::to_string(b);
        for (const RunbookRecord& r : s.records) out += " " + std::string(1, "BDFS"[r.kind]) + "[" + r.when + "," + r.took + "," + r.who + "," + r.said + "]";
    }
    return out;
}

static RunbookRecord rec(RunbookRecord::Kind kind, const std::string& said = {}, const std::string& took = {}) { return {kind, "2026-12-24 18:32", took, "Eren", said, 0}; }

static const std::string kDeploy =
    "# Deploy\n\nBefore anything.\n\n"
    "- [ ] Stop it\n"
    "  ```sh\n  stop\n  ```\n"
    "- [ ] Look at the board\n"
    "\n"
    "  It should be green.\n"
    "- [ ] Restart\n"
    "  - [ ] the first\n"
    "  - [ ] the second\n"
    "\n"
    "## After\n\n"
    "1. [ ] Tell them\n"
    "\n"
    "```python\nprint(1)\n```\n";

static void read() {
    check("steps", steps(kDeploy), "1 Stop it 4-8-8 c5-8 | 2 Look at the board 8-11-11 | G Restart 11-12-12 | 3 the first 12-13-13 | 4 the second 13-14-15 | 5 Tell them 17-18-23 c19-22");
    const Runbook b = runbook_read(kDeploy);
    check("none done, no run", std::to_string(b.count) + " " + std::to_string(b.done) + " " + (b.run() ? "run" : "no run") + " " + std::to_string(b.next()), "5 0 no run 0");
    check("no steps", runbook_read("# A\n\n- one\n").next(), Runbook::kNone);
    check("records", steps("- [x] A\n  - failed 2026-12-24 18:30 by Eren: no: really\n  - done 2026-12-24 18:32 (3 s) by Eren\n  - done well\n- [ ] B\n  - begun 2026-12-24 18:33\n"),
          "1x A 0-4-4 F[2026-12-24 18:30,,Eren,no: really] D[2026-12-24 18:32,3 s,Eren,] | 2 B 4-6-7 B[2026-12-24 18:33,,,]");
    check("in a quote", steps("> - [ ] A\n>   more\n"), "1 A 0-2-3");
    check("a step with code and steps under it", steps("- [ ] A\n  ```sh\n  a\n  ```\n  - [ ] B\n"), "1 A 0-4-4 c1-4 | 2 B 4-5-6");
    check("a file the step writes is not its code", steps("- [ ] A\n  ```sh file=a.sh\n  a\n  ```\n- [ ] B\n  ```sh name=b\n  b\n  ```\n  ```sh\n  <<b>>\n  ```\n"), "1 A 0-4-4 | 2 B 4-11-12 c8-11");
}

static void begun() {
    const std::string old = "---\naliases: [ship]\ntags: ops\n---\n- [x] A\n  ```sh\n  a\n  ```\n  ```output run:00000000\n  x\n  ```\n  - done 2026-12-01 10:00 by Ada\n- [x] B\n";
    const std::string run = runbook_begin(old, "Deploy.md", "2026-12-24 18:30", "Eren");
    check("a run", run, "---\ntags: ops\nrunbook: Deploy.md\nstarted: 2026-12-24 18:30\nby: Eren\n---\n- [ ] A\n  ```sh\n  a\n  ```\n- [ ] B\n");
    const Runbook b = runbook_read(run);
    check("of what", b.of + ", " + b.started + ", " + (b.run() ? "run" : "no run"), "Deploy.md, 2026-12-24 18:30, run");
    check("with no front matter", runbook_begin("- [ ] A\n", "a: b.md", "2026-12-24 18:30", ""), "---\nrunbook: \"a: b.md\"\nstarted: 2026-12-24 18:30\n---\n\n- [ ] A\n");
    check("its name again", runbook_read(runbook_begin("- [ ] A\n", "a: b.md", "2026-12-24 18:30", "")).of, "a: b.md");
    check("its file", runbook_file("/x/Deploy.md", "2026-12-24 18:30"), "Deploy run 2026-12-24 18.30.md");
    check("a run's file", std::string() + (runbook_file_of("Deploy run 2026-12-24 18.30.md", "Deploy.md") ? "y" : "n") + (runbook_file_of("Deploy run 2026-12-24 18.30 2.md", "Deploy.md") ? "y" : "n") +
          (runbook_file_of("Deploy runs.md", "Deploy.md") ? "y" : "n") + (runbook_file_of("Deploy run 2026-13-24 18.30.md", "Deploy.md") ? "y" : "n"), "yynn");
}

static void put() {
    std::string t = runbook_begin("- [ ] A\n  ```sh\n  a\n  ```\n\n- [ ] B\n  - [ ] one\n  - [ ] two\n- [ ] C", "D.md", "2026-12-24 18:30", "Eren");
    const std::string front = t.substr(0, t.find("- [ ]"));
    const auto body = [&] { return t.substr(t.find("- [")); };
    t = runbook_put(t, 0, rec(RunbookRecord::kBegun));
    check("begun", body(), "- [ ] A\n  ```sh\n  a\n  ```\n  - begun 2026-12-24 18:32 by Eren\n\n- [ ] B\n  - [ ] one\n  - [ ] two\n- [ ] C");
    check("goes on there", runbook_read(t).next(), 0);
    t = runbook_put(t, 0, rec(RunbookRecord::kFailed, "`exit 1`", "3 s"));
    t = runbook_put(t, 0, rec(RunbookRecord::kBegun));
    t = runbook_put(t, 0, rec(RunbookRecord::kDone, "", "2 s"));
    check("in place of begun, after what failed", body(), "- [x] A\n  ```sh\n  a\n  ```\n  - failed 2026-12-24 18:32 (3 s) by Eren: `exit 1`\n  - done 2026-12-24 18:32 (2 s) by Eren\n\n- [ ] B\n  - [ ] one\n  - [ ] two\n- [ ] C");
    check("the next is in the group", runbook_read(t).next(), 2);
    t = runbook_put(t, 2, rec(RunbookRecord::kDone));
    check("the group is open", runbook_read(t).steps[1].ticked ? "x" : " ", " ");
    t = runbook_put(t, 3, rec(RunbookRecord::kSkipped, "not\nneeded"));
    check("the group is done", runbook_read(t).steps[1].ticked ? "x" : " ", "x");
    check("not finished", runbook_read(t).finished, "");
    t = runbook_put(t, 4, rec(RunbookRecord::kDone, "ok"));
    check("the text ends in it", body(), "- [x] A\n  ```sh\n  a\n  ```\n  - failed 2026-12-24 18:32 (3 s) by Eren: `exit 1`\n  - done 2026-12-24 18:32 (2 s) by Eren\n\n- [x] B\n  - [x] one\n    - done 2026-12-24 18:32 by Eren\n"
          "  - [x] two\n    - skipped 2026-12-24 18:32 by Eren: not needed\n- [x] C\n  - done 2026-12-24 18:32 by Eren: ok");
    const Runbook b = runbook_read(t);
    check("finished", b.finished + " " + std::to_string(b.done) + "/" + std::to_string(b.count) + " " + std::to_string(b.skipped), "2026-12-24 18:32 4/4 1");
    t = runbook_put(t, 0, rec(RunbookRecord::kFailed));
    check("and not any more", runbook_read(t).finished + "|" + t.substr(0, front.size()), "|" + front);
    check("in a quote", runbook_put("> - [ ] A\n>\n> x\n", 0, rec(RunbookRecord::kDone)), "> - [x] A\n>   - done 2026-12-24 18:32 by Eren\n>\n> x\n");
    check("numbered", runbook_put("1. [ ] A\n2. [ ] B\n", 0, rec(RunbookRecord::kDone)), "1. [x] A\n   - done 2026-12-24 18:32 by Eren\n2. [ ] B\n");
}

static void said() {
    check("the last line", runbook_said("a\nTimeout: `x`\n\n"), "`Timeout: 'x'`");
    check("a shell's status is not all of it", runbook_said("no space left\nexit status 1\n") + runbook_said("exit status 2\n"), "`no space left` (exit status 1)`exit status 2`");
    check("nothing", runbook_said("\n \n"), "");
    const std::string s = runbook_said(std::string(299, 'a') + "\xC3\xA9\xC3\xA9");
    check("a long one", s, "`" + std::string(299, 'a') + "\xE2\x80\xA6`");
}

static void front() {
    const std::string t = "---\ntitle: A\nexport:\n  a:\n    format: pdf\n# why\ntags: [x]\n---\nText\n";
    check("changed", front_put(t, "export", "export:\n  b: {}\n"), "---\ntitle: A\nexport:\n  b: {}\n# why\ntags: [x]\n---\nText\n");
    check("taken out", front_put(t, "Export", ""), "---\ntitle: A\n# why\ntags: [x]\n---\nText\n");
    check("added", front_put("---\na: 1\n---\nT", "b", "b: 2\n"), "---\na: 1\nb: 2\n---\nT");
    check("the last", front_put("---\na: 1\n---\n\nT\n", "a", ""), "T\n");
    check("made", front_put("T\n", "a", "a: 1\n"), "---\na: 1\n---\n\nT\n");
    check("a rule is none", front_put("---\nsome text\n---\n", "a", "a: 1\n"), "---\na: 1\n---\n\n---\nsome text\n---\n");
    check("not closed", front_put("---\na: 1\n", "b", "b: 2\n"), "---\nb: 2\n---\n\n---\na: 1\n");
    check("values", front_value("Eren S") + "|" + front_value("# Draft") + "|" + front_value("a\"b") + "|" + front_value("") + "|" + front_value("C:\\x"), "Eren S|\"# Draft\"|\"a\\\"b\"|\"\"|\"C:\\\\x\"");
}

int main() {
    read();
    begun();
    put();
    said();
    front();
    if (failed) return std::printf("runbook: %d failed\n", failed), 1;
    std::printf("runbook: ok\n");
    return 0;
}
