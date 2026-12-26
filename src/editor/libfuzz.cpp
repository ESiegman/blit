#include "libfuzz.hpp"
#include "mdtext.hpp"
#include "shell.hpp"
#include "strutil.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace blit {

namespace {

u64 num_after(std::string_view l, std::string_view key) {
    const size_t at = l.find(key);
    if (at == std::string_view::npos) return 0;
    return std::strtoull(std::string(l.substr(at + key.size(), 24)).c_str(), nullptr, 10);
}

std::string rel(const std::string& p, const std::string& root) { return !root.empty() && p.starts_with(root + "/") ? p.substr(root.size() + 1) : p; }

}  // namespace

FuzzKind fuzz_kind(std::string_view b) {
    const bool entry = b.find("LLVMFuzzerTestOneInput") != std::string_view::npos;
    if (b.find("__AFL_SHM_ID") != std::string_view::npos && (entry || b.find("__afl_area_ptr") != std::string_view::npos)) return FuzzKind::kAfl;
    if (entry && (b.find("INFO: Seed: ") != std::string_view::npos || b.find("-runs=") != std::string_view::npos || b.find("artifact_prefix") != std::string_view::npos)) return FuzzKind::kLibFuzzer;
    return FuzzKind::kNone;
}

bool fuzz_seconds(std::string_view typed, double* seconds) {
    size_t i = 0, digits = 0;
    double v = 0, place = 1;
    bool dot = false;
    const std::string t = str_lower(str_trim(typed));
    for (; i < t.size(); ++i) {
        if (t[i] == '.' && !dot) {
            dot = true;
        } else if (t[i] >= '0' && t[i] <= '9') {
            ++digits;
            if (dot) v += (t[i] - '0') * (place /= 10);
            else v = v * 10 + (t[i] - '0');
        } else {
            break;
        }
    }
    if (!digits) return false;
    const std::string_view unit = str_trim(std::string_view(t).substr(i));
    static constexpr std::pair<std::string_view, double> kUnits[] = {{"", 1},    {"s", 1},     {"sec", 1},   {"secs", 1},   {"second", 1},  {"seconds", 1}, {"m", 60},     {"min", 60},
                                                                     {"mins", 60}, {"minute", 60}, {"minutes", 60}, {"h", 3600}, {"hour", 3600}, {"hours", 3600}, {"d", 86400}, {"day", 86400}, {"days", 86400}};
    for (const auto& [name, each] : kUnits)
        if (unit == name) return *seconds = v * each, *seconds <= 1e9;  // (what an int holds)
    return false;
}

std::string fuzz_command(const FuzzRun& r) {
    std::string c;
    if (r.kind == FuzzKind::kAfl) {
        // (afl-fuzz needs a file to start from: one byte, when the corpus has none.)
        c += "if ! command -v afl-fuzz >/dev/null 2>&1; then echo 'AFL++ is not installed (afl-fuzz)'; (exit 127); else ";
        c += "[ -n \"$(ls -A " + sh_quote(r.corpus) + ")\" ] || printf 0 > " + sh_quote(r.corpus + "/seed") + "; ";
        c += "AFL_SKIP_CPUFREQ=1 AFL_I_DONT_CARE_ABOUT_MISSING_CRASHES=1 AFL_NO_UI=1 afl-fuzz -i " + sh_quote(r.corpus) + " -o " + sh_quote(r.artifacts);
        if (r.seconds > 0) c += " -V " + std::to_string(r.seconds);
        c += " -- " + sh_quote(r.binary) + "; fi";
    } else {
        c += sh_quote(r.binary) + " -artifact_prefix=" + sh_quote(r.artifacts + "/") + " -print_final_stats=1";
        if (r.seconds > 0) c += " -max_total_time=" + std::to_string(r.seconds);
        if (r.jobs > 1) c += " -fork=" + std::to_string(r.jobs) + " -ignore_crashes=1";
        c += " " + sh_quote(r.corpus);
        if (!r.seeds.empty()) c += " " + sh_quote(r.seeds);
    }
    // (Its status kept past tee, which sh's pipes would give instead.)
    return "mkdir -p " + sh_quote(r.artifacts) + " " + sh_quote(r.corpus) + " && { " + c + "; echo $? > " + sh_quote(r.log + ".status") + "; } 2>&1 | tee " + sh_quote(r.log) + "; exit \"$(cat " + sh_quote(r.log + ".status") + ")\"";
}

std::vector<FuzzSample> fuzz_samples(std::string_view log) {
    std::vector<FuzzSample> out;
    size_t at = 0;
    while (at < log.size()) {
        size_t nl = log.find_first_of("\n\r", at);
        if (nl == std::string_view::npos) nl = log.size();
        const std::string_view l = log.substr(at, nl - at);
        at = nl + 1;
        if (l.size() < 2 || l[0] != '#' || !std::isdigit(static_cast<unsigned char>(l[1]))) continue;
        FuzzSample s;
        s.execs = std::strtoull(std::string(l.substr(1, 24)).c_str(), nullptr, 10);
        size_t e = 1;
        while (e < l.size() && std::isdigit(static_cast<unsigned char>(l[e]))) ++e;
        while (e < l.size() && (l[e] == '\t' || l[e] == ' ')) ++e;
        size_t w = e;
        while (w < l.size() && l[w] != ' ' && l[w] != '\t') ++w;
        s.event = std::string(l.substr(e, w - e));
        s.cov = num_after(l, "cov: ");
        s.features = num_after(l, "ft: ");
        s.corpus = num_after(l, "corp: ");
        s.exec_s = num_after(l, "exec/s: ");
        s.rss_mb = num_after(l, "rss: ");
        out.push_back(std::move(s));
    }
    return out;
}

FuzzSample fuzz_afl_stats(std::string_view stats) {
    FuzzSample s;
    s.event = "AFL";
    auto get = [&](std::string_view key) -> u64 {
        size_t at = 0;
        while ((at = stats.find(key, at)) != std::string_view::npos) {
            if (at == 0 || stats[at - 1] == '\n') {
                const size_t colon = stats.find(':', at);
                if (colon != std::string_view::npos) return std::strtoull(std::string(stats.substr(colon + 1, 24)).c_str(), nullptr, 10);
            }
            at += key.size();
        }
        return 0;
    };
    s.execs = get("execs_done");
    s.corpus = get("corpus_count");
    s.cov = get("edges_found");
    s.exec_s = get("execs_per_sec");
    s.features = get("saved_crashes");  // (AFL has no features: its crashes, shown as such)
    return s;
}

FuzzCrash fuzz_crash_of(const std::string& path, u64 bytes) {
    FuzzCrash c;
    c.path = path, c.bytes = bytes;
    const std::string name = path.substr(path.rfind('/') + 1);
    for (const char* k : {"crash", "leak", "timeout", "oom", "slow-unit"})
        if (name.starts_with(std::string(k) + "-")) c.kind = k;
    if (c.kind.empty() && name.starts_with("id:")) c.kind = path.find("/hangs/") != std::string::npos ? "timeout" : "crash";
    return c;
}

std::string fuzz_markdown(const std::string& name, const FuzzRun& r, const std::vector<FuzzSample>& samples, const std::vector<FuzzCrash>& crashes, const std::string& root) {
    std::string md = "# Fuzzing " + name + "\n\n" + std::string(r.kind == FuzzKind::kAfl ? "AFL++ (afl-fuzz)" : "libFuzzer") + ", the corpus in " + md_file_link(rel(r.corpus, root), r.corpus, 0) +
                     " (kept: the next run starts from it), what crashed it in " + md_file_link(rel(r.artifacts, root), r.artifacts, 0) + ".\n\n";
    if (!samples.empty()) {
        const FuzzSample& last = samples.back();
        md += "**" + std::to_string(last.execs) + " runs**, coverage " + std::to_string(last.cov) + (r.kind == FuzzKind::kAfl ? " edges" : " (" + std::to_string(last.features) + " features)") +
              ", " + std::to_string(last.corpus) + " inputs in the corpus" + (last.exec_s ? ", " + std::to_string(last.exec_s) + " runs a second" : std::string()) + ".\n\n";
        // (Coverage as it grew: at most a dozen rows, the last always.)
        std::vector<const FuzzSample*> rows;
        const size_t step = samples.size() > 12 ? samples.size() / 12 : 1;
        for (size_t i = 0; i < samples.size(); i += step) rows.push_back(&samples[i]);
        if (rows.back() != &last) rows.push_back(&last);
        if (rows.size() > 1) {
            md += "| Runs | Coverage | Corpus | |\n|---:|---:|---:|---|\n";
            for (const FuzzSample* s : rows) md += "| " + std::to_string(s->execs) + " | " + std::to_string(s->cov) + " | " + std::to_string(s->corpus) + " | " + s->event + " |\n";
            md += "\n";
        }
    }
    md += "## Crashes (" + std::to_string(crashes.size()) + ")\n\n";
    if (crashes.empty()) return md + "None.\n";
    md += "Each the input that did it: \"Debug a fuzzing crash…\" runs the target on one in the debugger, stopping where it goes wrong (the sanitizer's report, in Problems too).\n\n";
    for (const FuzzCrash& c : crashes) md += "- **" + c.kind + "** " + md_file_link(rel(c.path, root), c.path, 0) + " (" + std::to_string(c.bytes) + " bytes)\n";
    return md;
}

}  // namespace blit
