// HTCondor's calls (condor.hpp): condor_submit -terse, condor_q -json for
// the user's own jobs, condor_rm, and condor_history for how one ended that
// the queue has let go.
#include "condor.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string_view>
#include <utility>

#include "json.hpp"
#include "shell.hpp"

namespace blit {

namespace {

// What is asked of each job.
constexpr const char* kAsked = " -json -attributes ClusterId,ProcId,JobStatus,JobBatchName,Cmd,Out,Err,Iwd,RemoteHost,ExitCode,ExitBySignal";

// JobStatus's numbers, in words, and the letter condor_q has for each.
struct State {
    i64 number;
    const char *word, *letter;
    bool live;
};
constexpr State kStates[] = {
    {1, "IDLE", "I", true},       {2, "RUNNING", "R", true},          {3, "REMOVED", "X", false},
    {4, "COMPLETED", "C", false}, {5, "HELD", "H", true},             {6, "TRANSFERRING_OUTPUT", ">", true},
    {7, "SUSPENDED", "S", true},  {-1, "FAILED", "F", false},  // (one of blit's own: completed, but not with 0)
};

const State* state_of(const std::string& word) {
    const auto* s = std::ranges::find(kStates, word, [](const State& k) { return std::string(k.word); });
    return s == std::end(kStates) ? nullptr : s;
}

// The line that says what went wrong, of what a program printed.
std::string wrong(const std::string& said, const char* otherwise) {
    size_t at = said.find("ERROR");
    at = at == std::string::npos || said.rfind('\n', at) == std::string::npos ? 0 : said.rfind('\n', at) + 1;
    return said.empty() ? otherwise : said.substr(at, said.find('\n', at) - at);
}

class Condor final : public Scheduler {
public:
    const char* scheme() const override { return "condor"; }
    const char* name() const override { return "HTCondor"; }
    const char* submits() const override { return "condor_submit"; }
    bool submit(const std::string& dir, const std::string& path, std::string* id, std::string* why) override {
        std::string out;
        const bool ok = sched_run(dir, "condor_submit -terse " + sh_word(sched_path(path)), &out);
        *id = ok ? condor_parse_submit(out) : std::string();
        if (id->empty()) *why = wrong(out, "condor_submit could not be run");
        return !id->empty();
    }
    Listed list(const std::string& dir, std::vector<SchedJob>* jobs, std::string* why, const std::stop_token& stop) override {
        std::string out;
        // (By name: some pools have condor_q list everyone's.)
        const Listed l = sched_list(dir, "condor_q", std::string("condor_q \"$(id -un)\"") + kAsked, &out, why, stop);
        if (l != Listed::kYes || condor_parse_json(out, jobs)) return l;
        *why = out.substr(0, out.find('\n'));
        return Listed::kFailed;
    }
    bool cancel(const std::string& dir, const std::string& id, std::string* why) override {
        std::string out;
        if (sched_run(dir, "condor_rm " + sh_word(id), &out)) return true;
        *why = wrong(out, "condor_rm could not be run");
        return false;
    }
    bool show(const std::string& dir, const std::string& id, SchedJob* job, const std::stop_token& stop) override {
        std::string out;
        std::vector<SchedJob> jobs;
        if (!sched_run(dir, "condor_q " + sh_word(id) + kAsked, &out, false, stop) || !condor_parse_json(out, &jobs)) return false;
        if (jobs.empty()) {
            // (Let go: its history has it, unless it is long past. Not all of
            // that is read, which can be years of a pool's.)
            const bool ok = sched_run(dir, "condor_history " + sh_word(id) + " -scanlimit 20000" + kAsked, &out, false, stop);
            if (stop.stop_requested()) return false;
            if (!ok || !condor_parse_json(out, &jobs)) jobs.clear();
        }
        *job = condor_one(jobs);
        if (jobs.empty()) job->id = id, job->state = kJobEndUnknown;
        return true;
    }
    std::string short_state(const std::string& state) const override { return condor_short_state(state); }
    bool live(const std::string& state) const override { return condor_live(state); }
    bool folds(size_t n) const override { return n > 1; }
    std::string folded_id(const std::string& id) const override { return id + ".*"; }
};

}  // namespace

std::unique_ptr<Scheduler> condor_scheduler() { return std::make_unique<Condor>(); }

bool condor_parse_json(const std::string& text, std::vector<SchedJob>* out) {
    out->clear();
    // The list: from a line that starts with a bracket to the last one.
    json::Doc doc;
    bool read = false;
    const size_t last = text.rfind(']');
    for (size_t at = text.find('['); !read && at != std::string::npos && last != std::string::npos && at < last; at = text.find('[', at + 1)) {
        if (at > 0 && text[at - 1] != '\n') continue;
        read = doc.parse(text.substr(at, last + 1 - at)) && doc.root().is_array();
    }
    if (!read) return text.find_first_not_of(" \r\n") == std::string::npos;
    for (const json::Value& j : doc.root()) {
        if (!j["ClusterId"].is_number()) continue;
        SchedJob s;
        s.array = std::to_string(j["ClusterId"].integer());
        s.task = std::to_string(j["ProcId"].integer());
        s.id = s.array + "." + s.task;
        const std::string_view cmd = j["Cmd"].str(), batch = j["JobBatchName"].str();
        s.name = batch.empty() ? cmd.substr(cmd.rfind('/') + 1) : batch;
        i64 n = j["JobStatus"].integer();
        if (n == 4 && (j["ExitBySignal"].boolean() || j["ExitCode"].integer() != 0)) n = -1;
        const auto* state = std::ranges::find(kStates, n, &State::number);
        s.state = state == std::end(kStates) ? "?" : state->word;
        s.dir = j["Iwd"].str();
        const auto path = [&](std::string_view p) { return p.empty() || p.starts_with('/') || s.dir.empty() ? std::string(p) : s.dir + "/" + std::string(p); };
        s.out = path(j["Out"].str());
        s.err = path(j["Err"].str());
        if (n == 2 || n == 6) s.nodes = j["RemoteHost"].str();
        out->push_back(std::move(s));
    }
    return true;
}

std::string condor_parse_submit(const std::string& text) {
    for (size_t end = text.size(); end > 0;) {  // (warnings may be around it: from the last line on)
        const size_t nl = text.rfind('\n', end - 1);
        const size_t from = nl == std::string::npos ? 0 : nl + 1;
        const std::string line = text.substr(from, end - from);
        end = nl == std::string::npos ? 0 : nl;
        const size_t dot = line.find('.');
        if (dot == std::string::npos || dot == 0 || line.find(" - ") == std::string::npos) continue;
        if (line.find_first_not_of("0123456789. -\r") == std::string::npos && line.find_first_not_of("0123456789") == dot) return line.substr(0, dot);
    }
    return {};
}

std::string condor_short_state(const std::string& state) {
    const State* s = state_of(state);
    return s ? s->letter : state;
}

bool condor_live(const std::string& state) {
    const State* s = state_of(state);
    return s && s->live;
}

SchedJob condor_one(const std::vector<SchedJob>& jobs) {
    if (jobs.empty()) return {};
    const auto find = [&](auto is) { return std::ranges::find_if(jobs, is); };
    auto it = find([](const SchedJob& j) { return j.state == "RUNNING"; });
    if (it == jobs.end()) it = find([](const SchedJob& j) { return condor_live(j.state); });
    if (it == jobs.end()) it = find([](const SchedJob& j) { return j.state != "COMPLETED"; });
    SchedJob one = it == jobs.end() ? jobs.front() : *it;
    if (jobs.size() > 1) one.id = one.array;
    return one;
}

}  // namespace blit
