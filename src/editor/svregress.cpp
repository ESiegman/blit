#include "svregress.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "strutil.hpp"
#include "json.hpp"
#include "yaml.hpp"

namespace blit {

namespace {

std::string str_of(json::Value v) {
    if (v.is_string()) return std::string(v.str());
    if (v.is_number()) {
        const double d = v.number();
        if (d == static_cast<double>(static_cast<i64>(d))) return std::to_string(static_cast<i64>(d));
        return std::to_string(d);
    }
    return {};
}

std::vector<std::string> list_of(json::Value v) {
    std::vector<std::string> out;
    if (v.is_string() || v.is_number()) out.push_back(str_of(v));
    else
        for (const json::Value x : v) out.push_back(str_of(x));
    return out;
}

bool starts_ci(std::string_view s, std::string_view with) {
    if (s.size() < with.size()) return false;
    for (size_t i = 0; i < with.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(with[i]))) return false;
    return true;
}

bool contains_ci(std::string_view s, std::string_view what) {
    for (size_t i = 0; i + what.size() <= s.size(); ++i)
        if (starts_ci(s.substr(i), what)) return true;
    return false;
}

// A line as a simulator's transcript has it, its "# " (Questa's) left off.
std::string_view bare(std::string_view l) {
    while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
    if (l.starts_with("# ")) l.remove_prefix(2);
    else if (l == "#") l = {};
    while (!l.empty() && l[0] == ' ') l.remove_prefix(1);
    return l;
}

// UVM's summary's count: "UVM_ERROR :    2".
bool summary_count(std::string_view l, std::string_view sev, u32* n) {
    if (!l.starts_with(sev)) return false;
    std::string_view r = l.substr(sev.size());
    while (!r.empty() && r[0] == ' ') r.remove_prefix(1);
    if (!r.starts_with(':')) return false;
    r.remove_prefix(1);
    while (!r.empty() && r[0] == ' ') r.remove_prefix(1);
    if (r.empty() || !std::isdigit(static_cast<unsigned char>(r[0]))) return false;
    *n = static_cast<u32>(std::strtoul(std::string(r).c_str(), nullptr, 10));
    return true;
}

bool error_line(std::string_view l, bool* fatal) {
    *fatal = false;
    if (l.starts_with("UVM_FATAL") && !l.starts_with("UVM_FATAL :")) return *fatal = true;
    if (l.starts_with("UVM_ERROR") && !l.starts_with("UVM_ERROR :")) return true;
    if (l.starts_with("** Fatal") || l.starts_with("%Fatal") || l.find(": *F,") != std::string_view::npos || l.starts_with("Fatal:") || l.starts_with("FATAL:")) return *fatal = true;
    if (l.starts_with("** Error") || l.starts_with("%Error") || l.find(": *E,") != std::string_view::npos || l.starts_with("Error-[") || l.starts_with("ERROR: ") || l.starts_with("Error: "))
        return true;
    if (contains_ci(l, "TEST FAILED") || l.find("*** FAILED") != std::string_view::npos || l.find("Assertion failed") != std::string_view::npos) return true;
    return false;
}

// What VHDL's simulators and libraries say of a failure: GHDL's "tb.vhd:12:5:
// @50ns:(assertion error): ...", and the alerts of OSVVM and UVVM, which a
// test may expect (its end then says that it passed: `alert`).
bool vhdl_error(std::string_view l, std::string_view next2, bool* alert, std::string* said) {
    *alert = false;
    if (const size_t at = l.find(":@"); at != std::string_view::npos && l.find("assertion error):", at) != std::string_view::npos) return *said = std::string(l), true;
    if (const size_t at = l.find(":@"); at != std::string_view::npos && (l.find("(report error):", at) != std::string_view::npos || l.find("(report failure):", at) != std::string_view::npos || l.find("assertion failure):", at) != std::string_view::npos))
        return *said = std::string(l), true;
    if (l.starts_with("%%")) {
        const size_t a = l.find(" Alert ");
        if (a == std::string_view::npos || a > 40) return false;
        std::string_view rest = l.substr(a + 7);
        while (!rest.empty() && rest[0] == ' ') rest.remove_prefix(1);
        if (!rest.starts_with("ERROR") && !rest.starts_with("FAILURE")) return false;
        *alert = true;
        for (const char c : rest)
            if (c != ' ' || said->empty() || said->back() != ' ') *said += c;
        return true;
    }
    if (l.starts_with("***  ") && l.ends_with("***") && l.find(" #") != std::string_view::npos && (l.find("ERROR #") != std::string_view::npos || l.find("FAILURE #") != std::string_view::npos)) {
        *alert = true;
        const std::string_view sev = l.substr(5, l.find(" #") - 5);
        *said = std::string(sev) + ": " + std::string(next2);
        return true;
    }
    return false;
}

bool unit_word(std::string_view w) { return w == "fs" || w == "ps" || w == "ns" || w == "us" || w == "ms" || w == "s" || w == "FS" || w == "PS" || w == "NS" || w == "US" || w == "MS"; }

}  // namespace

bool regress_read(std::string_view text, bool yaml, RegressSpec* out, std::string* why) {
    *out = {};
    std::string js(text);
    if (yaml && !yaml_json(text, &js, why)) return false;
    json::Doc doc;
    if (!doc.parse(js)) {
        *why = "not JSON (at " + doc.error_where() + ")";
        return false;
    }
    const json::Value r = doc.root();
    if (!r.is_object()) {
        *why = "not a map of name, tests, seeds, ...";
        return false;
    }
    out->name = str_of(r["name"]);
    out->configs = list_of(r["configs"]);
    for (const std::string& c : list_of(r["config"])) out->configs.push_back(c);
    out->seeds = list_of(r["seeds"]);
    out->count = static_cast<u32>(std::max<i64>(0, r["count"].integer()));
    out->workers = static_cast<u32>(std::max<i64>(0, r["workers"].integer()));
    out->timeout = static_cast<u32>(std::max<i64>(0, r["timeout"].integer()));
    out->submit = str_of(r["submit"]);
    for (const json::Value t : r["tests"]) {
        RegressTest rt;
        if (t.is_string()) {
            rt.name = std::string(t.str());
        } else {
            rt.name = str_of(t["name"]);
            rt.seeds = list_of(t["seeds"]);
            rt.plusargs = list_of(t["plusargs"]);
            rt.configs = list_of(t["configs"]);
            rt.count = static_cast<u32>(std::max<i64>(0, t["count"].integer()));
        }
        if (rt.name.empty()) {
            *why = "a test without its name";
            return false;
        }
        out->tests.push_back(std::move(rt));
    }
    if (out->tests.empty()) {
        *why = "no tests (\"tests:\", a list of names)";
        return false;
    }
    return true;
}

std::vector<RegressJob> regress_jobs(const RegressSpec& s, const std::string& active, u64 base) {
    std::vector<RegressJob> out;
    u64 x = base * 0x9E3779B97F4A7C15ull + 1;
    auto made_up = [&] {
        x = x * 6364136223846793005ull + 1442695040888963407ull;
        return std::to_string(1 + (x >> 33) % 2147483646ull);
    };
    for (const RegressTest& t : s.tests) {
        std::vector<std::string> seeds = !t.seeds.empty() ? t.seeds : s.seeds;
        const u32 count = t.count ? t.count : t.seeds.empty() ? s.count : 0;
        for (u32 k = 0; k < count; ++k) seeds.push_back(made_up());
        if (seeds.empty()) seeds.emplace_back();
        std::vector<std::string> configs = !t.configs.empty() ? t.configs : s.configs;
        if (configs.empty()) configs.push_back(active);
        for (const std::string& c : configs)
            for (const std::string& seed : seeds) {
                RegressJob j;
                j.test = t.name, j.seed = seed, j.config = c, j.plusargs = t.plusargs;
                j.id = t.name + (seed.empty() ? std::string() : "." + seed) + (c.empty() ? std::string() : "." + c);
                for (char& ch : j.id)
                    if (ch == '/' || ch == ' ') ch = '_';
                out.push_back(std::move(j));
            }
    }
    regress_own_ids(&out);
    return out;
}

void regress_own_ids(std::vector<RegressJob>* jobs) {
    // (Without regard to case, as a Mac's files are named.)
    auto key = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    std::set<std::string> all, given;
    for (const RegressJob& j : *jobs) all.insert(key(j.id));
    for (RegressJob& j : *jobs) {
        if (given.insert(key(j.id)).second) continue;
        std::string id;
        for (int n = 2; id.empty() || all.contains(key(id)); ++n) id = j.id + "." + std::to_string(n);
        j.id = std::move(id);
        all.insert(key(j.id)), given.insert(key(j.id));
    }
}

void LogJudge::add(std::string_view bytes) {
    rest_ += bytes;
    // (A line is judged once the two after it have come whole: an alert of
    // UVVM's says what it is of in the second.)
    size_t at = 0;
    size_t end = rest_.find('\n'), next = end == std::string::npos ? end : rest_.find('\n', end + 1);
    while (next != std::string::npos) {
        const size_t last = rest_.find('\n', next + 1);
        if (last == std::string::npos) break;
        const std::string_view all = rest_;
        line(all.substr(at, end - at), all.substr(next + 1, last - next - 1));
        at = end + 1, end = next, next = last;
    }
    rest_.erase(0, at);
}

void LogJudge::line(std::string_view raw, std::string_view next2) {
    ++n_;
    auto own = [&](std::string_view said) {
        if (!own_line_) own_said_ = std::string(said), own_line_ = n_;
    };
    auto plain = [](std::string_view l) {
        l = bare(l);
        return l.starts_with("UVVM:") ? bare(l.substr(5)) : l;
    };
    const std::string_view l = plain(raw);
    if (l.starts_with(">> Simulation SUCCESS") || (l.starts_with("%%") && l.find(" DONE ") != std::string_view::npos && l.find(" PASSED ") != std::string_view::npos)) passed_said_ = true;
    else if (l.starts_with(">> Simulation FAILED") || (l.starts_with("%%") && l.find(" DONE ") != std::string_view::npos && l.find(" FAILED ") != std::string_view::npos)) failed_said_ = true, passed_said_ = false;
    u32 c = 0;
    if (summary_count(l, "UVM_ERROR", &c)) {
        summary_ = true, sum_err_ = c;
        return;
    }
    if (summary_count(l, "UVM_FATAL", &c)) {
        summary_ = true, sum_fatal_ = c;
        return;
    }
    if (summary_count(l, "UVM_WARNING", &c)) {
        sum_warn_ = c;
        return;
    }
    if (l.starts_with("UVM_WARNING")) ++line_warn_;
    bool fatal = false, alert = false;
    if (std::string said; vhdl_error(l, plain(next2), &alert, &said)) {
        if (alert) {
            if (!alerts_++) alert_said_ = std::move(said), alert_line_ = n_;
        } else {
            ++line_err_, ++own_err_;
            own(said);
            if (v_.error.empty()) v_.error = std::move(said), v_.line = n_;
        }
        return;
    }
    if (!error_line(l, &fatal)) return;
    if (fatal) ++line_fatal_;
    else ++line_err_;
    if (!l.starts_with("UVM_")) {
        ++(fatal ? own_fatal_ : own_err_);
        own(l);
    }
    if (v_.error.empty()) v_.error = std::string(l), v_.line = n_;
}

LogVerdict LogJudge::end(int status) {
    for (std::string_view left = rest_; !left.empty();) {
        const auto after = [](std::string_view s) {
            const size_t nl = s.find('\n');
            return nl == std::string_view::npos ? std::string_view() : s.substr(nl + 1);
        };
        const std::string_view next = after(left), next2 = after(next);
        line(left.substr(0, left.find('\n')), next2.substr(0, next2.find('\n')));
        left = next;
    }
    rest_.clear();
    LogVerdict v = v_;
    u32 line_err = line_err_, own_err = own_err_;
    if ((alerts_ && !passed_said_) || failed_said_) {
        line_err += std::max(alerts_, 1u), own_err += std::max(alerts_, 1u);
        if (alerts_ && (v.error.empty() || alert_line_ < v.line)) v.error = alert_said_, v.line = alert_line_;
        if (v.error.empty()) v.error = "the test's report says that it failed";
    }
    // (UVM's summary has its own errors, less those it demoted; the rest are the lines'.)
    v.errors = summary_ ? sum_err_ + own_err : line_err;
    v.fatals = summary_ ? std::max(sum_fatal_, line_fatal_ - own_fatal_) + own_fatal_ : line_fatal_;
    v.warnings = std::max(sum_warn_, line_warn_);
    v.passed = status == 0 && v.errors == 0 && v.fatals == 0;
    if (summary_ && !sum_err_ && !sum_fatal_ && line_fatal_ == own_fatal_) {  // (UVM says none of its own: lines of its taken as errors were demoted)
        if (own_line_) v.error = own_said_, v.line = own_line_;
        else if (!failed_said_ && v.passed) v.error.clear(), v.line = 0;
    }
    if (!v.passed && v.error.empty()) v.error = status > 128 ? "ended by signal " + std::to_string(status - 128) : "exited with status " + std::to_string(status);
    return v;
}

LogVerdict regress_judge(std::string_view log, int status) {
    LogJudge j;
    for (size_t at = 0; at < log.size(); at += 1u << 20) j.add(log.substr(at, 1u << 20));
    return j.end(status);
}

LogVerdict regress_judge_file(const std::string& path, int status, const std::function<bool()>& stopped) {
    LogJudge j;
    if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
        std::string part(1u << 20, '\0');
        for (size_t k; !(stopped && stopped()) && (k = std::fread(part.data(), 1, part.size(), f)) > 0;) j.add(std::string_view(part).substr(0, k));
        std::fclose(f);
    }
    return j.end(status);
}

std::string regress_cause(std::string_view error) {
    std::string_view e = bare(error);
    std::string s;
    // UVM: "UVM_ERROR file(line) @ time: component [ID] message" as "UVM_ERROR [ID] message".
    if (e.starts_with("UVM_")) {
        const size_t sp = e.find(' ');
        const size_t open = e.find(" [");
        const size_t close = open == std::string_view::npos ? open : e.find(']', open);
        if (sp != std::string_view::npos && close != std::string_view::npos) s = std::string(e.substr(0, sp)) + std::string(e.substr(open, close - open + 1)) + std::string(e.substr(close + 1));
        else s = std::string(e);
    } else {
        s = std::string(e);
    }
    // Then word by word: paths, hex, times, numbers.
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        const bool start = i == 0 || !(std::isalnum(static_cast<unsigned char>(s[i - 1])) || s[i - 1] == '_');
        // (a path: a run of name characters with a / in it, or a source's name)
        if (start && (std::isalnum(static_cast<unsigned char>(c)) || c == '/' || c == '.' || c == '~')) {
            size_t e2 = i;
            while (e2 < s.size() && (std::isalnum(static_cast<unsigned char>(s[e2])) || s[e2] == '/' || s[e2] == '.' || s[e2] == '_' || s[e2] == '-' || s[e2] == '~')) ++e2;
            std::string_view w(s.data() + i, e2 - i);
            while (!w.empty() && w.back() == '.') w.remove_suffix(1);
            const bool path = w.find('/') != std::string_view::npos && w.size() > 1;
            const bool source = w.ends_with(".sv") || w.ends_with(".v") || w.ends_with(".svh") || w.ends_with(".vh") || w.ends_with(".vhd") || w.ends_with(".vhdl") || w.ends_with(".log");
            if (path || source) {
                out += "<path>";
                i += w.size();
                continue;
            }
        }
        if (start && c == '0' && i + 1 < s.size() && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
            size_t e2 = i + 2;
            while (e2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[e2]))) ++e2;
            out += "<h>";
            i = e2;
            continue;
        }
        if (c == '\'' && i + 1 < s.size() && std::strchr("hHbBdDoOsS", s[i + 1])) {  // (8'hff, 'h1f)
            while (!out.empty() && std::isdigit(static_cast<unsigned char>(out.back()))) out.pop_back();
            if (out.ends_with("<n>")) out.resize(out.size() - 3);
            size_t e2 = i + 2;
            if (e2 < s.size() && std::strchr("hHbBdDoO", s[e2]) && (s[i + 1] == 's' || s[i + 1] == 'S')) ++e2;
            while (e2 < s.size() && (std::isxdigit(static_cast<unsigned char>(s[e2])) || s[e2] == '_' || s[e2] == 'x' || s[e2] == 'z' || s[e2] == 'X' || s[e2] == 'Z')) ++e2;
            out += "<h>";
            i = e2;
            continue;
        }
        if (start && std::isdigit(static_cast<unsigned char>(c))) {
            size_t e2 = i;
            while (e2 < s.size() && (std::isdigit(static_cast<unsigned char>(s[e2])) || s[e2] == '.')) ++e2;
            // (a hex word with letters in it: deadbeef12 is <h>)
            size_t h = e2;
            while (h < s.size() && std::isxdigit(static_cast<unsigned char>(s[h]))) ++h;
            if (h > e2 && (h == s.size() || !std::isalnum(static_cast<unsigned char>(s[h])))) {
                out += "<h>";
                i = h;
                continue;
            }
            size_t u = e2;
            while (u < s.size() && s[u] == ' ') ++u;
            size_t ue = u;
            while (ue < s.size() && std::isalpha(static_cast<unsigned char>(s[ue]))) ++ue;
            if (ue > u && unit_word(std::string_view(s).substr(u, ue - u))) {
                out += "<t>";
                i = ue;
                continue;
            }
            out += "<n>";
            i = e2;
            continue;
        }
        out += c;
        ++i;
    }
    // (spaces run together)
    std::string tidy;
    for (const char c : out)
        if (!(c == ' ' && (tidy.empty() || tidy.back() == ' '))) tidy += c;
    while (!tidy.empty() && tidy.back() == ' ') tidy.pop_back();
    return tidy;
}

std::vector<std::pair<std::string, std::vector<size_t>>> regress_clusters(const std::vector<RegressJob>& jobs) {
    std::vector<std::pair<std::string, std::vector<size_t>>> out;
    std::map<std::string, size_t> at;
    for (size_t i = 0; i < jobs.size(); ++i) {
        if (jobs[i].state != JobState::kFailed) continue;
        const std::string cause = jobs[i].cause.empty() ? regress_cause(jobs[i].error) : jobs[i].cause;
        const auto [it, fresh] = at.try_emplace(cause, out.size());
        if (fresh) out.push_back({cause, {}});
        out[it->second].second.push_back(i);
    }
    std::ranges::stable_sort(out, [](const auto& a, const auto& b) { return a.second.size() > b.second.size(); });
    return out;
}

std::string_view job_state_name(JobState s) {
    switch (s) {
        case JobState::kWaiting: return "waiting";
        case JobState::kRunning: return "running";
        case JobState::kPassed: return "passed";
        case JobState::kFailed: return "failed";
        case JobState::kStopped: return "stopped";
    }
    return "waiting";
}

std::string regress_run_json(const RegressRun& r) {
    json::Writer w;
    w.begin_object();
    w.key("name").value(r.name).key("file").value(r.file).key("started").value(r.started).key("seconds").value(r.seconds);
    w.key("jobs").begin_array();
    for (const RegressJob& j : r.jobs) {
        w.begin_object();
        w.key("id").value(j.id).key("test").value(j.test).key("seed").value(j.seed).key("config").value(j.config);
        w.key("plusargs").begin_array();
        for (const std::string& p : j.plusargs) w.value(p);
        w.end_array();
        w.key("state").value(job_state_name(j.state)).key("status").value(j.status).key("seconds").value(j.seconds);
        w.key("error").value(j.error).key("error_line").value(j.error_line).key("cause").value(j.cause).key("log").value(j.log);
        w.end_object();
    }
    w.end_array();
    w.end_object();
    return w.out + "\n";
}

bool regress_run_read(std::string_view text, RegressRun* out) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) return false;
    const json::Value r = doc.root();
    if (!r["jobs"].is_array()) return false;
    *out = {};
    out->name = std::string(r["name"].str());
    out->file = std::string(r["file"].str());
    out->started = std::string(r["started"].str());
    out->seconds = r["seconds"].number();
    for (const json::Value j : r["jobs"]) {
        RegressJob x;
        x.id = std::string(j["id"].str());
        x.test = std::string(j["test"].str());
        x.seed = std::string(j["seed"].str());
        x.config = std::string(j["config"].str());
        x.plusargs = list_of(j["plusargs"]);
        const std::string_view st = j["state"].str();
        x.state = st == "passed" ? JobState::kPassed : st == "failed" ? JobState::kFailed : st == "running" || st == "stopped" ? JobState::kStopped : JobState::kWaiting;
        x.status = static_cast<int>(j["status"].integer());
        x.seconds = j["seconds"].number();
        x.error = std::string(j["error"].str());
        x.error_line = static_cast<u32>(j["error_line"].integer());
        x.cause = std::string(j["cause"].str());
        x.log = std::string(j["log"].str());
        out->jobs.push_back(std::move(x));
    }
    return true;
}

RegressDiff regress_compare(const RegressRun& was, const RegressRun& now) {
    RegressDiff d;
    std::map<std::string, JobState> before;
    for (const RegressJob& j : was.jobs) before[j.id] = j.state;
    std::map<std::string, bool> seen;
    for (const RegressJob& j : now.jobs) {
        seen[j.id] = true;
        const auto it = before.find(j.id);
        if (it == before.end()) {
            d.added.push_back(j.id);
            continue;
        }
        const bool f0 = it->second == JobState::kFailed, f1 = j.state == JobState::kFailed;
        const bool p0 = it->second == JobState::kPassed, p1 = j.state == JobState::kPassed;
        if (f1 && p0) d.broke.push_back(j.id);
        else if (p1 && f0) d.fixed.push_back(j.id);
        else if (f1 && f0) d.still.push_back(j.id);
        else if (f1) d.first.push_back(j.id);
    }
    for (const RegressJob& j : was.jobs)
        if (!seen.contains(j.id)) d.gone.push_back(j.id);
    return d;
}

}  // namespace blit
