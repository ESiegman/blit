// "Try a regular expression in each engine…" (regexengines.hpp): a pattern
// tried on the selection, else the file in front, by Python, PCRE2,
// ECMAScript, RE2 and Rust at once, each the real engine as this machine
// has it. The page opens at once and fills in as each answers; one that is
// not here, or that never ends, is said in its row, and holds up no other.
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <vector>

#include "appregexengines.hpp"
#include "fsio.hpp"
#include "process.hpp"
#include "regexengines.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr int kBuildMs = 300'000;  // (cargo fetches the crate and builds it, the first time)
constexpr int kRunMs = 10'000;     // (a pattern that backtracks without end is stopped)

// One of an engine's scripts run in its folder, given the pattern's and the
// text's files: its exit status, what it printed.
int script_run(const char* script, const std::string& dir, const std::vector<std::string>& given, int ms, std::stop_token stop, std::string* out, std::string* err) {
    ProcessSpec p;
    p.argv = {"/bin/sh", "-c", "PY=$1 BLIT=$2; export PY BLIT; shift 2\n" + std::string(script), "sh"};
    p.argv.insert(p.argv.end(), given.begin(), given.end());
    p.cwd = dir, p.err = Stdio::kPipe, p.group = true;
    return process_run(std::move(p), out, ms, std::move(stop), {}, err);
}

std::string last_line(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    const size_t nl = s.rfind('\n');
    return nl == std::string::npos ? s : s.substr(nl + 1);
}

// One engine's trial, on a worker thread.
RegexOutcome engine_try(const RegexEngine& e, const std::string& dir, const std::vector<std::string>& given, std::stop_token stop) {
    RegexOutcome o;
    o.state = RegexOutcome::kStopped;
    if (!fs_mkdirs(dir, &o.why)) return o;
    for (const auto& [name, text] : e.files) {
        const std::string path = dir + "/" + name;
        std::string was;
        if (fs_read(path, &was) && was == text) continue;  // (left as it is, or what was built of it would be built again)
        if (!fs_mkdirs(path.substr(0, path.rfind('/')), &o.why) || !fs_write(path, text, &o.why)) return o;
    }
    std::string out, err;
    if (e.build) {
        const int code = script_run(e.build, dir, given, kBuildMs, stop, &out, &err);
        if (code == kProcessKilled) return o.why = "building it took more than 5 minutes", o;
        if (code != 0) return o.why = "building it failed: " + last_line(err), o;
        if (RegexOutcome b = regex_outcome(out); b.state != RegexOutcome::kRan) return b;
        out.clear(), err.clear();
    }
    const int code = script_run(e.run, dir, given, kRunMs, stop, &out, &err);
    if (code == 0) return regex_outcome(out);
    o.version = regex_outcome(out).version;
    o.why = code == kProcessKilled ? "still at it after 10 seconds" : last_line(err);
    if (o.why.empty()) o.why = "it ended with status " + std::to_string(code);
    return o;
}

}  // namespace

// A pattern being tried: what is tried, and what has come.
struct RegexEnginesFeature::Trial {
    std::string pattern, text, path, title, dir;
    u32 first = 1;
    std::vector<RegexOutcome> outcomes;
    ~Trial() {
        std::error_code ec;
        if (!dir.empty()) std::filesystem::remove_all(dir, ec);
    }
    std::string page() const { return regex_engines_markdown(outcomes, pattern, text, path, first); }
};

void RegexEnginesFeature::ask() {
    if (!docs_.front_id()) return status_.notify("A regular expression: a file in front to try it on", 1);
    status_.ask("Regular expression (tried in each engine)", last_, [this](const std::string& pattern) {
        if (!pattern.empty() && docs_.front_id()) start(pattern);
    });
}

void RegexEnginesFeature::start(const std::string& pattern) {
    last_ = pattern;
    auto t = std::make_shared<Trial>();
    bool sel = false;
    u64 from_line = 0;
    t->pattern = pattern;
    t->text = docs_.front_chosen(8u << 20, &from_line, &sel);
    t->first = static_cast<u32>(from_line) + 1;
    if (const std::string front = docs_.front_path(); !is_remote(front)) t->path = front;
    size_t cut = std::min<size_t>(pattern.size(), 40);
    while (cut < pattern.size() && (static_cast<u8>(pattern[cut]) & 0xC0) == 0x80) --cut;  // (not in a character)
    t->title = "Regex: " + pattern.substr(0, cut) + (cut < pattern.size() ? "\xE2\x80\xA6" : "") + " (" + std::to_string(++trials_) + ")";
    const std::string root = cache_dir() + "/regex/engines", dir = cache_dir() + "/regex/trial-" + std::to_string(::getpid()) + "-" + std::to_string(trials_);
    std::string err;
    if (!fs_mkdirs(dir, &err)) return status_.notify("Could not make " + dir + ": " + err, 1);
    t->dir = dir;
    if (!fs_write(dir + "/pattern", pattern, &err) || !fs_write(dir + "/text", t->text, &err)) return status_.notify("Could not write in " + dir + ": " + err, 1);
    std::string py = python_.python_for(workspace_.open_folder() && !is_remote(*workspace_.open_folder()) ? *workspace_.open_folder() : dir);
    if (py.empty()) py = "python3";
    const std::vector<std::string> given = {py, program_path(), dir + "/pattern", dir + "/text"};
    const std::span<const RegexEngine> engines = regex_engines();
    t->outcomes.resize(engines.size());
    panels_.open_page(t->title, t->page());
    for (size_t i = 0; i < engines.size(); ++i)
        tasks_.job([this, t, i, given, dir = root + "/" + engines[i].id](std::stop_token stop) -> std::function<void()> {
            RegexOutcome o = engine_try(regex_engines()[i], dir, given, stop);
            return [this, t, i, o = std::move(o)] {
                t->outcomes[i] = o;
                pages_.docs_replace(t->title, t->page());
                if (std::ranges::contains(t->outcomes, RegexOutcome::kRunning, &RegexOutcome::state)) return;
                std::string s = regex_engines_summary(t->outcomes);
                s[0] = static_cast<char>(s[0] - 'a' + 'A');
                status_.notify(s);
            };
        });
}

}  // namespace blit
