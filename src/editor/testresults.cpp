// The tests' results kept between runs of blit (testresults.hpp).
#include "testresults.hpp"

#include <functional>
#include <unordered_set>

#include "statedb.hpp"

namespace blit {

namespace {

u64 result_hash(const TestCase& t) {
    u64 h = 14695981039346656037ull;
    const auto mix = [&h](u64 v) { h = (h ^ v) * 1099511628211ull, h ^= h >> 29; };
    const auto text = [&](const std::string& s) { mix(std::hash<std::string>{}(s)); };
    mix(t.result), mix(t.fail_line), mix(t.flaky), mix(static_cast<u64>(t.seconds * 1e6));
    text(t.message), text(t.fail_path), text(t.failure_output), text(t.failure_text), text(t.waves), text(t.stats);
    return h;
}

}  // namespace

std::string test_result_key(const TestCase& t) {
    std::string in = t.dir;
    switch (t.runner) {
        case TestCase::kOutput:
            if (t.group != "Build tab") return {};
            break;
        case TestCase::kFormal:
        case TestCase::kHdl: in += "\n" + t.cwd; break;  // (the .sby file; the runner)
        case TestCase::kFramework: in += "\n" + (!t.ctest.empty() ? t.ctest : t.command.empty() ? std::string() : t.command.front()); break;
        case TestCase::kSuite: in += "\n" + t.framework; break;
        case TestCase::kCTest:
        case TestCase::kPytest:
        case TestCase::kHardware: break;
    }
    return std::to_string(t.runner) + "\n" + in + "\n" + t.id;
}

void test_result_copy(const TestCase& from, TestCase* to) {
    to->result = from.result;
    to->message = from.message;
    to->failure_text = from.failure_text;
    to->seconds = from.seconds;
    to->fail_path = from.fail_path;
    to->fail_line = from.fail_line;
    to->failure_output = from.failure_output;
    to->waves = from.waves;
    to->flaky = from.flaky;
    to->stats = from.stats;
}

void ResultsKept::loaded(const std::string& root, const KeptResults& rows) {
    if (root != root_) as_.clear(), root_ = root;
    for (const auto& [key, t] : rows) as_.try_emplace(key, result_hash(t));
}

ResultChanges ResultsKept::changed(const std::string& root, const std::vector<TestCase>& tests) {
    if (root != root_) as_.clear(), root_ = root;
    ResultChanges c;
    c.root = root;
    std::unordered_set<std::string> seen;
    for (const TestCase& t : tests) {
        if (t.result == TestCase::kNotRun && as_.empty()) continue;
        std::string key = test_result_key(t);
        if (key.empty() || !seen.insert(key).second) continue;
        const auto was = as_.find(key);
        if (t.result == TestCase::kNotRun) {
            if (was == as_.end()) continue;
            as_.erase(was);
            c.gone.push_back(std::move(key));
            continue;
        }
        const u64 h = result_hash(t);
        if (was != as_.end() && was->second == h) continue;
        as_[key] = h;
        TestCase kept;
        test_result_copy(t, &kept);
        c.put.emplace_back(std::move(key), std::move(kept));
    }
    return c;
}

KeptResults test_results_load(StateDb& db, const std::string& root) {
    KeptResults out;
    (void)db.query("SELECT key, result, message, seconds, fail_path, fail_line, failure_output, failure_text, waves, flaky, stats FROM test_results WHERE root = ?", {StateValue(root)},
                   [&](const StateRow& r) {
                       const i64 result = r[1].integer();
                       if (result <= TestCase::kNotRun || result > TestCase::kSkipped) return true;
                       TestCase& t = out[r[0].text()];
                       t.result = static_cast<TestCase::Result>(result);
                       t.message = r[2].text();
                       t.seconds = r[3].r;
                       t.fail_path = r[4].text();
                       t.fail_line = static_cast<u32>(r[5].integer());
                       t.failure_output = r[6].text();
                       t.failure_text = r[7].text();
                       t.waves = r[8].text();
                       t.flaky = r[9].integer() != 0;
                       t.stats = r[10].text();
                       return true;
                   });
    return out;
}

bool test_results_keep(StateDb& db, const ResultChanges& c, i64 now, std::string* why) {
    if (c.put.empty() && c.gone.empty()) return true;
    size_t text = 0;
    std::vector<StateRow> put, gone;
    for (const auto& [key, t] : c.put) {
        const size_t its = t.failure_output.size() + t.failure_text.size();
        const bool room = text + its <= kResultText;
        if (room) text += its;
        const std::string none;
        put.push_back({StateValue(c.root), StateValue(key), StateValue(static_cast<i64>(t.result)), StateValue(t.message), StateValue(t.seconds), StateValue(t.fail_path),
                       StateValue(static_cast<i64>(t.fail_line)), StateValue(room ? t.failure_output : none), StateValue(room ? t.failure_text : none), StateValue(t.waves),
                       StateValue(static_cast<i64>(t.flaky)), StateValue(t.stats), StateValue(static_cast<i64>((room ? its : 0) + key.size() + c.root.size() + t.message.size() + t.stats.size())), StateValue(now)});
    }
    for (const std::string& key : c.gone) gone.push_back({StateValue(c.root), StateValue(key)});
    const bool kept = db.transaction([&] {
        return db.exec_each("INSERT OR REPLACE INTO test_results(root, key, result, message, seconds, fail_path, fail_line, failure_output, failure_text, waves, flaky, stats, bytes, at)"
                            " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                            put, why) &&
               db.exec_each("DELETE FROM test_results WHERE root = ? AND key = ?", gone, why);
    }, why);
    if (kept) (void)db.trim();
    return kept;
}

}  // namespace blit
