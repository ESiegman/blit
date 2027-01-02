// Slurm's four calls (slurm.hpp): sbatch --parsable, squeue --me --json,
// scancel, and scontrol show job for a job's state and output paths (sacct
// for how one ended that scontrol has forgotten).
#include "slurm.hpp"

#include <algorithm>

#include "build.hpp"
#include "condor.hpp"
#include "fsio.hpp"
#include "hops.hpp"
#include "json.hpp"
#include "remote.hpp"

namespace blit {

namespace {

// A number as squeue's JSON gives it: a plain one (Slurm 21, 22), or
// {"set": true, "number": N} (23 on); -1 when it is not set.
i64 slurm_number(const json::Value& v) {
    if (v.is_object()) return v["set"].boolean(true) ? v["number"].integer(-1) : -1;
    return v.is_number() ? v.integer(-1) : -1;
}

// A state: a string (Slurm 21, 22), or a list of them (23 on: the first
// is the state, the rest are flags).
std::string slurm_state(const json::Value& v) {
    if (v.is_array()) return v.size() ? std::string(v.at(0).str()) : std::string();
    return std::string(v.str());
}

}  // namespace

std::string sched_path(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

bool sched_run(const std::string& dir, const std::string& command, std::string* out, bool errors, const std::stop_token& stop) {
    const bool ok = fs_run(dir, command + (errors ? " 2>&1" : ""), out, 30'000, stop);
    while (!out->empty() && (out->back() == '\n' || out->back() == ' ')) out->pop_back();
    return ok;
}

Scheduler::Listed sched_list(const std::string& dir, const std::string& program, const std::string& command, std::string* out, std::string* why, const std::stop_token& stop) {
    const std::string none(kHopNone);
    if (sched_run(dir, "command -v " + program + " >/dev/null 2>&1 || { echo " + none + "; exit 0; }; " + command, out, false, stop)) {
        if (!out->ends_with(none)) return Scheduler::Listed::kYes;
        *why = program + " is not there";
        return Scheduler::Listed::kMissing;
    }
    if (stop.stop_requested()) return Scheduler::Listed::kFailed;
    // (Its errors are kept out of what it lists: asked again for them alone.)
    std::string said;
    sched_run(dir, "{ " + command + "; } 2>&1 >/dev/null", &said, false, stop);
    if (said.empty()) said = *out;
    *why = said.empty() ? program + " could not be run" : said.substr(0, said.find('\n'));
    return Scheduler::Listed::kFailed;
}

namespace {

class Slurm final : public Scheduler {
public:
    const char* scheme() const override { return "slurm"; }
    const char* name() const override { return "Slurm"; }
    const char* submits() const override { return "sbatch"; }
    bool submit(const std::string& dir, const std::string& path, std::string* id, std::string* why) override {
        std::string out;
        const bool ok = sched_run(dir, "sbatch --parsable " + sh_word(sched_path(path)), &out);
        *id = ok ? slurm_parse_sbatch(out) : std::string();
        if (id->empty()) *why = out.empty() ? "sbatch could not be run" : out.substr(0, out.find('\n'));
        return !id->empty();
    }
    Listed list(const std::string& dir, std::vector<SchedJob>* jobs, std::string* why, const std::stop_token& stop) override {
        std::string out;
        const Listed l = sched_list(dir, "squeue", "squeue --me --json", &out, why, stop);
        if (l != Listed::kYes || slurm_parse_squeue_json(out, jobs)) return l;
        *why = out.empty() ? "squeue said nothing" : out.substr(0, out.find('\n'));
        return Listed::kFailed;
    }
    bool cancel(const std::string& dir, const std::string& id, std::string* why) override {
        std::string out;
        if (sched_run(dir, "scancel " + sh_word(id), &out)) return true;
        *why = out.empty() ? "scancel could not be run" : out.substr(0, out.find('\n'));
        return false;
    }
    bool signals() const override { return true; }
    bool signal(const std::string& dir, const std::string& id, const std::string& sig, std::string* why) override {
        std::string out;
        if (sched_run(dir, "scancel --signal=" + sh_word(sig) + " " + sh_word(id), &out)) return true;
        *why = out.empty() ? "scancel could not be run" : out.substr(0, out.find('\n'));
        return false;
    }
    bool show(const std::string& dir, const std::string& id, SchedJob* job, const std::stop_token& stop) override {
        std::string out;
        if (sched_run(dir, "scontrol show job " + sh_word(id), &out, true, stop)) return slurm_parse_scontrol(out, job);
        // (Forgotten: Slurm keeps a job that is over a few minutes only,
        // MinJobAge. Its accounts, where the cluster keeps them, still say.
        // Anything else, the machine away or the controller not answering,
        // is asked again.)
        if (out.find("Invalid job id") == std::string::npos) return false;
        sched_run(dir, "sacct -n -P -X -o JobID,State -j " + sh_word(id), &out, false, stop);
        if (stop.stop_requested()) return false;
        const std::string state = slurm_parse_sacct(out, id);
        job->id = id;
        job->state = state.empty() ? kJobEndUnknown : state;
        return true;
    }
    std::string short_state(const std::string& state) const override { return slurm_short_state(state); }
    bool live(const std::string& state) const override { return slurm_live(state); }
    bool folds(size_t) const override { return true; }
    std::string folded_id(const std::string& id) const override { return id + "_%a"; }
};

}  // namespace

std::unique_ptr<Scheduler> slurm_scheduler() { return std::make_unique<Slurm>(); }

std::vector<std::shared_ptr<Scheduler>> schedulers() { return {slurm_scheduler(), condor_scheduler()}; }

bool slurm_parse_squeue_json(const std::string& text, std::vector<SchedJob>* out) {
    out->clear();
    // The JSON: from a line that starts with a brace to the last brace.
    json::Doc doc;
    bool read = false;
    const size_t last = text.rfind('}');
    for (size_t at = text.find('{'); !read && at != std::string::npos && last != std::string::npos && at < last; at = text.find('{', at + 1)) {
        if (at > 0 && text[at - 1] != '\n') continue;
        read = doc.parse(text.substr(at, last + 1 - at)) && doc.root()["jobs"].is_array();
    }
    if (!read) return false;
    const json::Value jobs = doc.root()["jobs"];
    for (const json::Value& j : jobs) {
        SchedJob s;
        const i64 id = slurm_number(j["job_id"]), array = slurm_number(j["array_job_id"]), task = slurm_number(j["array_task_id"]);
        s.name = j["name"].str();
        s.state = slurm_state(j["job_state"]);
        // (A path as the script wrote it, "slurm-%j.out", is no path yet: scontrol has it whole, as later Slurms do here.)
        const auto path = [&](const char* whole, const char* written) {
            const std::string_view w = j[whole].str();
            const std::string_view p = w.empty() ? j[written].str() : w;
            return p.find('%') == std::string_view::npos ? std::string(p) : std::string();
        };
        s.out = path("stdout_expanded", "standard_output");
        s.err = path("stderr_expanded", "standard_error");
        s.nodes = j["nodes"].str();
        s.dir = j["current_working_directory"].str();
        if (array > 0) {
            s.array = std::to_string(array);
            if (task >= 0) s.task = std::to_string(task);
            else if (const std::string_view left = j["array_task_string"].str(); !left.empty()) s.task = "[" + std::string(left) + "]";
            s.id = s.array + "_" + s.task;
        } else {
            s.id = std::to_string(id);
        }
        out->push_back(std::move(s));
    }
    return true;
}

bool slurm_parse_scontrol(const std::string& text, SchedJob* out) {
    // KEY=value words, the first record's (an array's tasks each have one).
    // (from its first: a login shell's files may print something before it)
    size_t begin = text.find("JobId=");
    while (begin != std::string::npos && begin > 0 && text[begin - 1] != '\n') begin = text.find("JobId=", begin + 1);
    if (begin == std::string::npos) return false;
    std::string_view rec = std::string_view(text).substr(begin);
    rec = rec.substr(0, rec.find("\n\n"));
    auto field = [&](std::string_view key) -> std::string {
        for (size_t at = 0; (at = rec.find(key, at)) != std::string_view::npos; at += key.size()) {
            if (at > 0 && rec[at - 1] != ' ' && rec[at - 1] != '\n') continue;
            if (at + key.size() >= rec.size() || rec[at + key.size()] != '=') continue;
            const size_t from = at + key.size() + 1;
            // (A path may have spaces: StdOut=, StdErr= are alone on their lines.)
            const bool alone = key == "StdOut" || key == "StdErr" || key == "WorkDir" || key == "JobName";
            const size_t to = rec.find(alone ? '\n' : ' ', from);
            std::string v(rec.substr(from, to == std::string_view::npos ? std::string_view::npos : to - from));
            while (!v.empty() && (v.back() == '\n' || v.back() == ' ')) v.pop_back();
            if (key == "JobName") v = v.substr(0, v.find(" UserId="));  // (JobName= shares its line)
            return v;
        }
        return {};
    };
    const std::string id = field("JobId");
    if (id.empty()) return false;
    const std::string array = field("ArrayJobId"), task = field("ArrayTaskId");
    out->array = array;
    out->task = task;
    out->id = array.empty() ? id : array + "_" + task;
    out->name = field("JobName");
    out->state = field("JobState");
    out->out = field("StdOut");
    out->err = field("StdErr");
    out->nodes = field("NodeList");
    if (out->nodes == "(null)") out->nodes.clear();
    out->dir = field("WorkDir");
    return true;
}

std::string slurm_parse_sbatch(const std::string& text) {
    // "48211", or "48211;cluster" (and perhaps warnings before it).
    std::string last = text.substr(text.rfind('\n') == std::string::npos ? 0 : text.rfind('\n') + 1);
    last = last.substr(0, last.find(';'));
    return !last.empty() && std::ranges::all_of(last, [](char c) { return c >= '0' && c <= '9'; }) ? last : std::string();
}

std::string slurm_parse_sacct(const std::string& text, const std::string& id) {
    std::string state;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view line = std::string_view(text).substr(at, nl - at);
        at = nl + 1;
        const size_t bar = line.find('|');
        if (bar == std::string_view::npos) continue;
        const std::string_view job = line.substr(0, bar);
        if (job != id && !job.starts_with(id + "_")) continue;
        std::string_view s = line.substr(bar + 1);
        s = s.substr(0, s.find_first_of(" |+"));  // ("CANCELLED by 1000")
        if (s.empty()) continue;
        if (state.empty() || (state == "COMPLETED" && s != "COMPLETED")) state = s;
    }
    return state;
}

std::string slurm_short_state(const std::string& state) {
    static const std::pair<const char*, const char*> kShort[] = {
        {"PENDING", "PD"},       {"RUNNING", "R"},       {"COMPLETING", "CG"},   {"COMPLETED", "CD"}, {"FAILED", "F"},
        {"CANCELLED", "CA"},     {"TIMEOUT", "TO"},      {"OUT_OF_MEMORY", "OOM"}, {"NODE_FAIL", "NF"}, {"PREEMPTED", "PR"},
        {"SUSPENDED", "S"},      {"BOOT_FAIL", "BF"},    {"DEADLINE", "DL"},     {"REQUEUED", "RQ"},  {"CONFIGURING", "CF"},
        {"STOPPED", "ST"},       {"RESIZING", "RS"},     {"SPECIAL_EXIT", "SE"}, {"REVOKED", "RV"},
    };
    for (const auto& [l, s] : kShort)
        if (state == l) return s;
    return state;
}

bool slurm_live(const std::string& state) {
    return state == "PENDING" || state == "RUNNING" || state == "COMPLETING" || state == "CONFIGURING" || state == "SUSPENDED" || state == "REQUEUED" ||
           state == "RESIZING" || state == "STOPPED";
}

std::vector<u32> slurm_late_directives(const std::string& script) {
    std::vector<u32> late;
    bool command = false;
    u32 n = 0;
    for (size_t at = 0; at <= script.size();) {
        size_t nl = script.find('\n', at);
        if (nl == std::string::npos) nl = script.size();
        std::string_view line = std::string_view(script).substr(at, nl - at);
        at = nl + 1;
        ++n;
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        if (line.starts_with("#SBATCH")) {
            if (command) late.push_back(n);
        } else if (!line.empty() && line.front() != '#' && line != "\r") {
            command = true;
        }
        if (nl == script.size()) break;
    }
    return late;
}

}  // namespace blit
