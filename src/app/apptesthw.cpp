// Hardware tests in the Tests tab: listed once for each board, run with
// hardware armed, and what they measured (apptesthw.hpp).
#include "apptesthw.hpp"

#include <algorithm>
#include <functional>
#include <utility>

#include "boardaccess.hpp"
#include "build.hpp"
#include "buildaccess.hpp"
#include "doc.hpp"
#include "escapes.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "look.hpp"
#include "panelhost.hpp"
#include "scripthooks.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "strutil.hpp"
#include "testaccess.hpp"
#include "testresults.hpp"
#include "trust.hpp"
#include "workspace.hpp"

namespace blit {

namespace {

std::string id_of(const std::string& file, const std::string& test, const std::string& board) { return file + "::" + test + " (" + board + ")"; }

TestCase case_of(const std::string& path, const std::string& shown, const std::string& test, const std::string& board) {
    TestCase t;
    t.runner = TestCase::kHardware;
    t.id = id_of(shown, test, board);
    t.name = test;
    t.group = shown + " (" + board + ")";
    t.target = board;
    t.file = shown;
    t.source = path;
    return t;
}

// A line of it: what it checked against what came ("expected 3, received 4").
std::string one_line(const std::string& text) {
    std::string out;
    for (std::string_view l : str_split(text, '\n')) {
        l = str_trim(l);
        if (!l.empty()) out += (out.empty() ? "" : ", ") + std::string(l);
    }
    return out;
}

std::string took_text(double seconds) { return hw_figure(seconds, "s"); }

size_t cells(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

}  // namespace

TestHardware::TestHardware(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, BoardAccess& board, SessionAccess& session, TestAccess& tests)
    : panels_(panels), status_(status), workspace_(workspace), build_(build), board_(board), session_(session), tests_(tests) {}

std::vector<TestHardware::File> TestHardware::look(const std::string& root, std::stop_token stop) {
    std::vector<File> out;
    std::string found;
    fs_run(root,
           "find . -maxdepth 8 -type d \\( -name '.?*' -o -name node_modules -o -name 'build*' -o -name 'cmake-build*' -o -name target \\) -prune -o -type f -name '*" + std::string(kHwTestEnds) +
               "' -print 2>/dev/null | head -n 1000 | LC_ALL=C sort",
           &found, 60'000, stop);
    for (std::string_view l : str_split(found, '\n')) {
        if (!l.starts_with("./")) continue;
        File f;
        f.shown = l.substr(2);
        f.path = root + "/" + f.shown;
        std::string text;
        if (!fs_read(f.path, &text, 4u << 20)) continue;
        f.tests = hw_tests_in(text);
        f.text = std::hash<std::string>{}(text);
        out.push_back(std::move(f));
    }
    return out;
}

void TestHardware::found(std::vector<File> files) {
    // (Of a file that is another now, those known only since it ran may have gone.)
    std::erase_if(ran_, [&](const auto& r) {
        const auto was = std::ranges::find(files_, r.second.last.source, &File::path), is = std::ranges::find(files, r.second.last.source, &File::path);
        return r.second.loose && (was == files_.end() || is == files.end() || was->text != is->text);
    });
    files_ = std::move(files);
}

bool TestHardware::list(std::vector<TestCase>* tests, bool again) {
    std::vector<std::string> boards;
    if (!files_.empty())
        for (const BuildTask& t : build_.build_tasks())
            if (t.config && t.board.set) boards.push_back(t.name);
    if (!again && (boards == boards_ || running())) return false;
    boards_ = std::move(boards);
    std::erase_if(*tests, [](const TestCase& t) { return t.runner == TestCase::kHardware; });
    for (const File& f : files_)
        for (const std::string& board : boards_) {
            const auto add = [&](const std::string& name) {
                TestCase t = case_of(f.path, f.shown, name, board);
                if (const auto was = ran_.find(t.id); was != ran_.end()) t = was->second.last;
                tests->push_back(std::move(t));
            };
            for (const HwTest& t : f.tests) add(t.name);
            // (Those named only as the file runs, once it has.)
            std::vector<std::string> loose;
            for (const auto& [id, r] : ran_)
                if (r.loose && r.last.source == f.path && r.last.target == board && std::ranges::find(f.tests, r.last.name, &HwTest::name) == f.tests.end()) loose.push_back(r.last.name);
            std::ranges::sort(loose);
            for (const std::string& name : loose) add(name);
        }
    return true;
}

std::string TestHardware::why_none() const {
    if (files_.empty() || !boards_.empty()) return {};
    return files_.front().shown + (files_.size() > 1 ? " and " + std::to_string(files_.size() - 1) + " more have" : " has") + " hardware tests, but no run configuration has a board to run them on (\"board\" in .blit/run.json)";
}

bool TestHardware::may_run(size_t how_many, std::function<void()> again) {
    if (const std::string root = workspace_.build_root(); folder_held_back(root)) {
        if (!status_.confirm("Trust " + root + "?\n\nHardware tests are Lua from this folder that runs inside blit and writes to your boards, and you have not trusted the folder yet.\n\n" + session_.trust_lets(root),
                             "Trust and run", "Cancel", false))
            return false;
        session_.trust_folder(root);
    }
    if (!gate_) gate_ = status_.hardware_gate();
    if (gate_->open()) return true;
    status_.notify_act((how_many == 1 ? std::string("A hardware test writes") : std::to_string(how_many) + " hardware tests write") + " to a board, and hardware is not armed for scripts", kWarn, "Arm and run", [this, again = std::move(again)] {
        tests_.hardware_arm();
        if (gate_->open()) again();
    });
    return false;
}

TestCase* TestHardware::test(const std::string& id) {
    const auto at = std::ranges::find_if(*list_, [&](const TestCase& t) { return t.runner == TestCase::kHardware && t.id == id; });
    return at == list_->end() ? nullptr : &*at;
}

void TestHardware::run(std::vector<TestCase>* tests, Asked asked) {
    list_ = tests;
    asked_ = std::move(asked);
    runs_.clear();
    round_ = passed_ = failed_ = skipped_ = 0;
    stopped_ = false;
    for (const std::string& id : asked_.ids) {  // (a file on a board: a run of its own)
        const TestCase* const t = test(id);
        if (!t) continue;
        auto r = std::ranges::find_if(runs_, [&](const HwTestRun& h) { return h.path == t->source && h.board == t->target; });
        if (r == runs_.end()) r = runs_.insert(runs_.end(), HwTestRun{t->source, t->target, {}});
        r->names.push_back(t->name);
    }
    // (All that is listed of a file asked for: all it has, one named only as it runs too.)
    for (HwTestRun& r : runs_)
        if (std::ranges::count_if(*list_, [&](const TestCase& t) { return t.runner == TestCase::kHardware && t.source == r.path && t.target == r.board; }) == static_cast<std::ptrdiff_t>(r.names.size())) r.names.clear();
    build_.forget_problems(problems_);
    bad_.clear();
    FeedRun feed;
    feed.kind = "test", feed.maker = "hardware tests";
    std::string on;
    for (const HwTestRun& r : runs_) {
        const auto f = std::ranges::find(files_, r.path, &File::path);
        on += (on.empty() ? "" : ", ") + r.board;
        feed.cmd += (feed.cmd.empty() ? "" : "; ") + (f == files_.end() ? r.path : f->shown) + " on " + r.board;
        for (const std::string& n : r.names) feed.cmd += (&n == r.names.data() ? ": " : ", ") + n;
    }
    feed.name = "Hardware tests on " + on;
    feed.ask = "{\"v\":1,\"times\":" + std::to_string(asked_.times) + ",\"tests\":[";
    for (const std::string& id : asked_.ids)
        if (const TestCase* const t = test(id)) feed.ask += (feed.ask.ends_with('[') ? "" : ",") + json::quoted(test_result_key(*t));
    feed.ask += "]}";
    kept_ = finished_runs().begin(workspace_.build_root(), std::move(feed));
    go();
}

void TestHardware::go() {
    ++round_;
    passed_ = skipped_ = 0;
    board_.hw_tests_run(runs_, [this](const HwTestNews& n) { heard(n); });
}

void TestHardware::stop() {
    stopped_ = true;
    board_.hw_tests_stop();
}

// How a test went.
void TestHardware::took(const std::string& id, TestCase::Result result, const HwTestNews& n) {
    TestCase* const t = test(id);
    if (!t) return;
    Ran& r = ran_[id];
    t->result = result;
    t->seconds = n.ms / 1000;
    t->stats.clear();
    t->message.clear(), t->failure_output.clear(), t->fail_path.clear(), t->fail_line = 0;
    if (result == TestCase::kSkipped) t->stats = one_line(n.text);
    else
        for (const HwMeasure& m : r.measures) t->stats += (t->stats.empty() ? "" : " \xC2\xB7 ") + m.name + " " + hw_figure(m.value, m.unit);
    if (result == TestCase::kFailed) {
        ++failed_;
        const std::string why = n.text + (n.measure.name.empty() ? std::string() : ": " + hw_measure_text(n.measure));
        t->message = one_line(why);
        t->failure_output = why + (r.log.empty() ? "" : "\n\n" + without_escapes(r.log));
        t->fail_path = n.file.empty() ? t->source : n.file;
        t->fail_line = n.line;
        BuildProblem b;
        b.path = t->fail_path;
        b.line = std::max(1u, n.line);
        b.message = t->name + " failed on " + t->target + ": " + t->message;
        b.code = "hardware";
        bad_.push_back(std::move(b));
        t->flaky = round_ > 1;  // (it passed the runs before)
        failed_at_[id] = saves_;
    } else if (result == TestCase::kPassed) {
        ++passed_;
        if (const auto f = failed_at_.find(id); f != failed_at_.end() && f->second == saves_) t->flaky = true;
    } else {
        ++skipped_;
    }
    r.last = *t;
}

void TestHardware::heard(const HwTestNews& n) {
    if (!running()) return;
    if (n.kind == HwTestNews::kOver) return over(n.text);
    if (n.run >= runs_.size()) return;
    const HwTestRun& run = runs_[n.run];
    const auto file = std::ranges::find(files_, run.path, &File::path);
    const std::string shown = file == files_.end() ? run.path : file->shown;
    const std::string id = id_of(shown, n.test, run.board);
    if (n.kind == HwTestNews::kFile) {  // (it could not be run: none of its tests were)
        std::vector<std::string> its;
        for (const TestCase& t : *list_)
            if (t.runner == TestCase::kHardware && t.source == run.path && t.target == run.board && (run.names.empty() || std::ranges::find(run.names, t.name) != run.names.end())) its.push_back(t.id);
        const size_t before = bad_.size();
        for (const std::string& i : its) ran_[i].measures.clear(), ran_[i].log.clear(), took(i, TestCase::kFailed, n);
        if (bad_.size() > before) bad_.resize(before + 1), bad_.back().message = shown + " could not be run on " + run.board + ": " + one_line(n.text);  // (said once)
        return asked_.changed();
    }
    if (n.test.empty()) return;
    if (!test(id)) {  // (one named only as its file runs: after the file's others)
        const TestCase t = case_of(run.path, shown, n.test, run.board);
        size_t at = list_->size();
        for (size_t i = 0; i < list_->size(); ++i)
            if ((*list_)[i].runner == TestCase::kHardware && (*list_)[i].group == t.group) at = i + 1;
        list_->insert(list_->begin() + static_cast<std::ptrdiff_t>(at), t);
        ran_[id].last = t, ran_[id].loose = true;
    }
    TestCase* const t = test(id);
    Ran& r = ran_[id];
    switch (n.kind) {
        case HwTestNews::kBegun:
            now_ = id;
            r.measures.clear(), r.log.clear();
            t->result = TestCase::kNotRun;
            t->message.clear();
            t->flaky = false;
            t->seconds = 0;
            t->stats = "running\xE2\x80\xA6";
            break;
        case HwTestNews::kLog:
        case HwTestNews::kMeasured: {
            const std::string said = n.kind == HwTestNews::kLog ? n.text : n.measure.name + ": " + hw_measure_text(n.measure);
            if (n.kind == HwTestNews::kMeasured) r.measures.push_back(n.measure);
            if (r.log.size() < (256u << 10)) r.log += (r.log.empty() ? "" : "\n") + said;
            if (now_ == id) t->stats = one_line(said);  // (as it runs: the last it said)
            break;
        }
        case HwTestNews::kPassed: now_.clear(), took(id, TestCase::kPassed, n); break;
        case HwTestNews::kFailed: now_.clear(), took(id, TestCase::kFailed, n); break;
        case HwTestNews::kSkipped: now_.clear(), took(id, TestCase::kSkipped, n); break;
        default: break;
    }
    if (page_ && !fill()) page_ = 0;
    asked_.changed();
}

void TestHardware::over(const std::string& why) {
    if (TestCase* const t = test(std::exchange(now_, {}))) t->stats = "stopped", ran_[t->id].last = *t;  // (in the middle of one)
    if (why.empty() && !stopped_ && !failed_ && round_ < asked_.times && passed_ && gate_->open()) return go();  // (until one fails)
    if (!bad_.empty()) panels_.problems(&problems_, "Hardware tests", std::exchange(bad_, {}));
    std::string said = !why.empty() ? "Hardware tests: " + why
                       : stopped_   ? "The hardware tests were stopped"
                       : failed_    ? std::to_string(failed_) + " failed, " + std::to_string(passed_) + " passed"
                       : passed_    ? "All " + std::to_string(passed_) + " passed"
                                    : "No hardware test ran";
    if (skipped_ && !stopped_ && why.empty()) said += ", " + std::to_string(skipped_) + " skipped";
    if (asked_.times > 1 && why.empty() && !stopped_)
        said = failed_ ? said + " on run " + std::to_string(round_) + " of " + std::to_string(asked_.times) + (round_ > 1 ? " (flaky: the runs before passed)" : "") : "Passed " + std::to_string(round_) + " runs";
    if (const RunHandle kept = std::exchange(kept_, nullptr)) {
        FeedRun& k = kept->run;
        k.stopped = stopped_, k.status = stopped_ ? -1 : failed_ || !why.empty() || !passed_ ? 1 : 0;
        k.summary = stopped_ ? "stopped" : said;
        for (const std::string& id : asked_.ids) {
            const auto r = ran_.find(id);
            if (r == ran_.end() || r->second.last.result == TestCase::kNotRun) continue;
            const TestCase& t = r->second.last;
            k.log += std::string(t.result == TestCase::kPassed ? "passed" : t.result == TestCase::kFailed ? "failed" : "skipped") + "  " + id + "  " + took_text(t.seconds) + "\n";
            for (const std::string_view l : str_split(t.result == TestCase::kFailed ? t.failure_output : t.result == TestCase::kSkipped ? t.stats : r->second.log, '\n'))
                if (!str_trim(l).empty()) k.log += "    " + without_escapes(l) + "\n";
        }
        finished_runs().end(kept);
    }
    if (page_ && !fill()) page_ = 0;
    const auto done = std::exchange(asked_.over, nullptr);
    asked_.changed();
    done(said);
}

// The page: a table for each file, a row for each test and each figure it
// measured, a column for each board; then what each test said.
bool TestHardware::fill() {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    const auto put = [&](const std::string& s, u8 st) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    const auto pad = [&](size_t n) { put(std::string(n, ' '), 0); };
    std::vector<std::string> files;  // (those that ran, then those no longer listed)
    std::vector<const Ran*> all;
    for (const auto& [id, r] : ran_)
        if (r.last.result != TestCase::kNotRun || id == now_) all.push_back(&r);
    const auto place = [&](const Ran* r) {  // (as the tab lists them)
        const auto f = std::ranges::find(files_, r->last.source, &File::path);
        size_t t = 0;
        if (f != files_.end()) t = static_cast<size_t>(std::ranges::find(f->tests, r->last.name, &HwTest::name) - f->tests.begin());
        return std::tuple(f - files_.begin(), r->last.source, t, r->last.name, std::ranges::find(boards_, r->last.target) - boards_.begin(), r->last.target);
    };
    std::ranges::sort(all, {}, place);
    for (const Ran* r : all)
        if (std::ranges::find(files, r->last.file) == files.end()) files.push_back(r->last.file);
    for (const std::string& file : files) {
        std::vector<std::string> boards, tests;
        for (const Ran* r : all) {
            if (r->last.file != file) continue;
            if (std::ranges::find(boards, r->last.target) == boards.end()) boards.push_back(r->last.target);
            if (std::ranges::find(tests, r->last.name) == tests.end()) tests.push_back(r->last.name);
        }
        std::ranges::sort(boards, {}, [&](const std::string& b) { return std::pair(std::ranges::find(boards_, b) - boards_.begin(), b); });
        struct Cell {
            std::string text;
            u8 style = 0;
        };
        struct Line {
            std::string name;
            u8 style = 0;
            std::vector<Cell> cells;
        };
        std::vector<Line> lines;
        Line head{file, 3, {}};
        for (const std::string& b : boards) head.cells.push_back({b, 3});
        lines.push_back(std::move(head));
        for (const std::string& name : tests) {
            Line how{"  " + name, 0, std::vector<Cell>(boards.size())};
            std::vector<Line> figures;
            for (const Ran* r : all) {
                if (r->last.file != file || r->last.name != name) continue;
                const size_t c = static_cast<size_t>(std::ranges::find(boards, r->last.target) - boards.begin());
                const TestCase& t = r->last;
                how.cells[c] = t.id == now_                          ? Cell{"running\xE2\x80\xA6", 4}
                               : t.result == TestCase::kPassed  ? Cell{"\xE2\x9C\x93 passed in " + took_text(t.seconds), 5}
                               : t.result == TestCase::kFailed  ? Cell{"\xE2\x9C\x97 failed after " + took_text(t.seconds), 6}
                                                                : Cell{"- skipped" + (t.stats.empty() ? std::string() : ": " + t.stats), 4};
                for (const HwMeasure& m : r->measures) {
                    auto l = std::ranges::find_if(figures, [&](const Line& f) { return f.name == "    " + m.name && f.cells[c].text.empty(); });
                    if (l == figures.end()) l = figures.insert(figures.end(), Line{"    " + m.name, 4, std::vector<Cell>(boards.size())});
                    l->cells[c] = {hw_measure_text(m), static_cast<u8>(m.ok ? 0 : 6)};
                }
            }
            lines.push_back(std::move(how));
            std::ranges::move(figures, std::back_inserter(lines));
        }
        std::vector<size_t> wide(boards.size() + 1);
        for (const Line& l : lines) {
            wide[0] = std::max(wide[0], cells(l.name));
            for (size_t c = 0; c < l.cells.size(); ++c) wide[c + 1] = std::max(wide[c + 1], cells(l.cells[c].text));
        }
        if (!text.empty()) put("\n", 0);
        for (const Line& l : lines) {
            put(l.name, l.style);
            size_t owed = wide[0] - cells(l.name) + 3;  // (blanks, written only before something)
            for (size_t c = 0; c < l.cells.size(); ++c) {
                if (!l.cells[c].text.empty()) pad(owed), put(l.cells[c].text, l.cells[c].style), owed = 0;
                owed += wide[c + 1] - cells(l.cells[c].text) + 3;
            }
            put("\n", 0);
        }
    }
    for (const Ran* r : all) {
        const bool bad = r->last.result == TestCase::kFailed;
        if (r->log.empty() && !bad) continue;
        put("\n" + r->last.name + " on " + r->last.target + "\n", 3);
        if (bad) put(r->last.message + (r->last.fail_line ? " (line " + std::to_string(r->last.fail_line) + ")" : "") + "\n", 6);
        if (!r->log.empty()) put(r->log + "\n", 0);
    }
    if (text.empty()) put("No hardware test has run yet\n", 4);
    return panels_.view_fill(page_, std::move(text), std::move(off), std::move(style), -1, 0);
}

void TestHardware::page() {
    if (std::ranges::none_of(ran_, [](const auto& r) { return r.second.last.result != TestCase::kNotRun; }) && now_.empty()) return status_.notify("No hardware test has run (Lua files named *.hw.lua, run from the Tests tab)");
    Doc* const d = panels_.view_open(&page_, "Hardware tests");
    d->style_bits[5] = kInkAdded << kCellInkShift;
    d->style_bits[6] = kInkDiagnostic << kCellInkShift;
    fill();
    status_.redraw();
}

}  // namespace blit
