#include "apptestprops.hpp"

#include <unistd.h>

#include <algorithm>

#include "bufferaccess.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "panelhost.hpp"
#include "remote.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

namespace {

std::string on_host(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

// A pytest test as find_test_defs names its definition: "TestCart::test_sum".
std::string def_name(std::string_view id) {
    id = id.substr(0, id.find('['));
    const size_t last = id.rfind("::");
    if (last == std::string_view::npos || id.find("::") == last) return std::string(last == std::string_view::npos ? id : id.substr(last + 2));
    return std::string(id.substr(id.rfind("::", last - 1) + 2));
}

}  // namespace

void TestProps::took(const std::string& root, const std::vector<TestCase>& tests, const std::string& run_lines) {
    if (root != root_) root_ = root, cases_.clear();
    for (const TestCase& t : tests) {
        if (t.result == TestCase::kPassed) cases_.erase(t.id);
        if (t.result != TestCase::kFailed || t.failure_output.empty()) continue;
        std::vector<PropCase> found = prop_cases(t.failure_output);
        if (!run_lines.empty() && std::ranges::any_of(found, [](const PropCase& c) { return c.token.empty() && c.seed.empty(); })) found = prop_cases(t.failure_output + "\n\n" + run_lines);
        if (found.empty()) continue;
        // (A replay's output names its case with no words to replay it by: those of before are kept.)
        std::vector<PropCase>& kept = cases_[t.id];
        for (PropCase& c : found)
            if (const auto was = std::ranges::find(kept, c.shown, &PropCase::shown); c.token.empty() && was != kept.end()) c = *was;
        kept = std::move(found);
    }
}

const std::vector<PropCase>* TestProps::cases(const TestCase& t) const {
    const auto at = cases_.find(t.id);
    return at == cases_.end() || at->second.empty() ? nullptr : &at->second;
}

void TestProps::choose(const TestCase& t, std::function<void(PropCase)> with) {
    const std::vector<PropCase>* const all = cases(t);
    if (!all)
        return status_.notify(t.result == TestCase::kFailed ? t.name + " names no failing case: Hypothesis's and RapidCheck's tests do, run from the Tests tab" : t.name + " has no failing case of a property-based test");
    if (all->size() == 1) return with(all->front());
    std::vector<std::string> items;
    for (const PropCase& c : *all) items.push_back(c.shown + (c.said.empty() ? "" : "  \xC2\xB7  " + c.said));
    status_.choose("Which failing case of " + t.name, std::move(items), [cases = *all, with = std::move(with)](int i) {
        if (i >= 0 && static_cast<size_t>(i) < cases.size()) with(cases[static_cast<size_t>(i)]);
    });
}

void TestProps::replayed(const PropReplaying& r, TestCase& t, const TestCase& was, bool told) {
    const std::string what = r.of.token.empty() ? t.name + " with seed " + r.of.seed : t.name + " on " + r.of.shown;
    auto before = [&] {  // (as if it had not run: a case says nothing of the others)
        t.result = was.result, t.message = was.message, t.failure_output = was.failure_output, t.failure_text = was.failure_text;
        t.seconds = was.seconds, t.flaky = was.flaky, t.fail_path = was.fail_path, t.fail_line = was.fail_line;
    };
    if (!told) return before(), status_.notify("The replay of " + t.name + " ended before the test did");
    if (t.result == TestCase::kFailed) {
        const bool same = !r.message.empty() && prop_same_failure(r.message, t.message);
        return status_.notify((r.message.empty() ? "Fails again: " : same ? "Fails the same way again: " : "Fails, in another way than before: ") + what + (t.message.empty() ? "" : ": " + t.message.substr(0, t.message.find('\n'))), 1);
    }
    const std::string why = t.message;
    const bool passed = t.result == TestCase::kPassed;
    before();
    if (!passed) return status_.notify(why.empty() ? what + " was not run" : why, 1);
    t.result = TestCase::kNotRun, t.message.clear();
    status_.notify("Passes now: " + what + ". Run the whole test to try its other cases");
}

// ---------------------------------------------------------------- a case kept in the test's file

void TestProps::save(const std::string& root, const TestCase& t, const PropCase& c) {
    if (!c.library || !c.library->write) return status_.notify(std::string(c.library ? c.library->name : "This library") + " has no way to keep a case beside its test: it can be replayed");
    const std::string path = t.group.starts_with('/') || is_remote(t.group) ? t.group : root + "/" + t.group;
    if (!docs_.open_file(path, true)) return;
    const Doc* const d = docs_.front_doc();
    if (!d->loading) return write(t, c);
    loading_ = d->id;
    waiting_ = [this, t, c] { write(t, c); };
}

void TestProps::sync() {
    if (!waiting_) return;
    const Doc* const d = docs_.find_doc(loading_);
    if (d && d->loading) return;
    const auto then = std::exchange(waiting_, nullptr);
    if (d && docs_.front_id() == loading_) then();  // (closed, or left, meanwhile: not done)
}

void TestProps::write(const TestCase& t, const PropCase& c) {
    Doc& d = *docs_.front_doc();
    const std::string text = d.ed.buf.text(0, d.ed.buf.size()), name = def_name(t.id);
    const auto defs = find_test_defs(text, true);
    const auto def = std::ranges::find(defs, name, &std::pair<u32, std::string>::second);
    if (def == defs.end()) return status_.notify(name + " is not in " + t.group + " any more", 1);
    std::vector<TextChange> changes;
    u32 line = 0;
    std::string why;
    if (!c.library->write(text, def->first, c, &changes, &line, &why)) return status_.notify(why, 1);
    const std::string now = apply_changes(text, changes);
    u64 at = 0;
    for (u32 l = 0; l < line; ++l) at = now.find('\n', at) + 1;
    while (at < now.size() && (now[at] == ' ' || now[at] == '\t')) ++at;
    if (!docs_.front_changes(changes, {at})) return;
    docs_.cursor_shown();
    status_.notify("Written above " + t.name + " as an @example: every run tries it first. Save the file to keep it");
}

// ---------------------------------------------------------------- fixtures

std::vector<FixtureGraph> TestProps::graphs(const std::vector<TestCase>& tests) const {
    std::vector<FixtureGraph> out;
    if (!pytest_.fixtures.empty()) out.push_back(pytest_);
    if (FixtureGraph c = ctest_fixtures(tests); !c.fixtures.empty()) out.push_back(std::move(c));
    return out;
}

void TestProps::draw(const std::vector<TestCase>& tests, bool asked) {
    std::string host, there;
    const bool remote = split_remote(fixtures_root_, &host, &there);
    DiagramPage page = fixture_page(graphs(tests), remote ? remote_path(host, "") : std::string());
    if (asked) tab_ = panels_.open_diagram(std::move(page));  // (the same tab, brought to the front)
    else panels_.diagram_again(tab_, std::move(page));
}

void TestProps::fixtures_took(const std::string& root, const std::string& json, const std::vector<TestCase>& tests) {
    if (root != fixtures_root_) fixtures_root_ = root, pytest_ = {};
    if (FixtureGraph g; !json.empty() && pytest_fixtures_read(json, on_host(root), &g) && g.ran) pytest_ = std::move(g);
    if (tab_ && panels_.tab_open(tab_) && !graphs(tests).empty()) draw(tests, false);
}

void TestProps::fixtures_show(const std::string& root, const std::vector<TestCase>& tests, const std::string& collect, const std::string& dir) {
    if (root != fixtures_root_) fixtures_root_ = root, pytest_ = {};
    const auto shown = [this](const std::vector<TestCase>& of) {
        if (graphs(of).empty()) return status_.notify("These tests use no fixtures (pytest's, or CTest's FIXTURES_REQUIRED)");
        draw(of, true);
    };
    if (!pytest_.fixtures.empty() || collect.empty()) return shown(tests);
    if (collecting_) return;
    collecting_ = true;
    status_.notify("Looking for the tests' fixtures\xE2\x80\xA6");
    auto work = [this, root, tests, collect, dir, shown](std::stop_token) -> std::function<void()> {
        std::string err, out, json;
        const std::string file = dir + "/fixtures.json";
        if (fs_mkdirs(dir, &err) && fs_write(dir + "/blit_fixtures.py", kFixturePytest, &err)) {
            fs_run(root, collect, &out, 60'000);
            fs_read(file, &json, 64u << 20);
        }
        return [this, root, tests, json, shown] {
            collecting_ = false;
            if (root != fixtures_root_) return;
            if (FixtureGraph g; pytest_.fixtures.empty() && pytest_fixtures_read(json, on_host(root), &g)) pytest_ = std::move(g);
            shown(tests);
        };
    };
    if (!is_remote(root) || !tasks_.remote_errand(work)) tasks_.job(std::move(work));
}

}  // namespace blit
