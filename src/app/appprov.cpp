// Where a file came from (after noWorkflow: Murta et al., IPAW 2014): each
// run of a task or a script from blit, on this machine, kept with the code's
// commit (and whether the tree had changes), its command, the variants its
// scripts had active, the files it read (the scripts, the files its command
// and their text name) with their hashes, and the files it wrote (those in
// the project changed while it ran). On a file, "Where did this file come
// from?" names the run that last wrote it, what it read then against now,
// and what differed from the run before that wrote it.
#include <sys/stat.h>

#include <ctime>
#include <filesystem>
#include <map>
#include <regex>
#include <set>

#include "appvariant.hpp"
#include "doc.hpp"
#include "config.hpp"
#include "git.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"

namespace blit {

namespace {

struct ProvFile {
    std::string path, hash;
    u64 size = 0;
};
struct ProvRun {
    std::string name, cmd, dir, commit, variants;
    bool dirty = false;
    int status = 0;
    i64 started = 0, ended = 0;
    std::vector<ProvFile> inputs, written;
};

// A file's content as 16 hex digits (FNV-1a, 64 bits): "" if it cannot be read.
std::string hash_of(const std::string& path, u64* size) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    u64 h = 1469598103934665603ull, n = 0;
    unsigned char buf[65536];
    for (size_t got; (got = std::fread(buf, 1, sizeof buf, f)) > 0 && n < (1ull << 30);) {
        for (size_t i = 0; i < got; ++i) h = (h ^ buf[i]) * 1099511628211ull;
        n += got;
    }
    std::fclose(f);
    if (size) *size = n;
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(h));
    return out;
}

// The project's files changed from `since` on (seconds), build folders and
// tools' own left out.
std::vector<std::string> changed_since(const std::string& root, i64 since, i64 until) {
    std::vector<std::string> out;
    std::error_code ec;
    size_t seen = 0;
    for (auto it = std::filesystem::recursive_directory_iterator(root, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::recursive_directory_iterator() && seen < 50000; it.increment(ec)) {
        ++seen;
        const std::string name = it->path().filename().string();
        if (it->is_directory(ec)) {
            if (name.starts_with(".") || name == "node_modules" || name == "__pycache__" || name == "venv" || name.starts_with("build") || name.starts_with("cmake-build") ||
                std::filesystem::exists(it->path() / "CMakeCache.txt", ec) || it.depth() > 10)
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        struct stat st{};
        if (::stat(it->path().c_str(), &st) != 0) continue;
        if (st.st_mtime >= since && st.st_mtime <= until) out.push_back(it->path().string());
    }
    std::ranges::sort(out);
    return out;
}

std::string line_of(const ProvRun& r) {
    json::Writer w;
    w.begin_object().member("name", r.name).member("cmd", r.cmd).member("dir", r.dir).member("commit", r.commit).member("dirty", r.dirty).member("variants", r.variants);
    w.member("status", r.status).member("started", r.started).member("ended", r.ended);
    for (const auto* list : {&r.inputs, &r.written}) {
        w.key(list == &r.inputs ? "inputs" : "written").begin_array();
        for (const ProvFile& f : *list) w.begin_array().value(f.path).value(f.hash).value(f.size).end_array();
        w.end_array();
    }
    w.end_object();
    return w.out;
}

std::vector<ProvRun> runs_of(const std::string& text) {
    std::vector<ProvRun> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        json::Doc d;
        if (d.parse(text.substr(at, nl - at))) {
            const json::Value v = d.root();
            ProvRun r;
            r.name = v["name"].str(), r.cmd = v["cmd"].str(), r.dir = v["dir"].str(), r.commit = v["commit"].str(), r.variants = v["variants"].str();
            r.dirty = v["dirty"].boolean(), r.status = static_cast<int>(v["status"].integer()), r.started = v["started"].integer(), r.ended = v["ended"].integer();
            for (const json::Value f : v["inputs"]) r.inputs.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), static_cast<u64>(f.at(2).integer())});
            for (const json::Value f : v["written"]) r.written.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), static_cast<u64>(f.at(2).integer())});
            out.push_back(std::move(r));
        }
        at = nl + 1;
    }
    return out;
}

std::string when(i64 t) {
    char b[32];
    const std::time_t tt = t;
    std::tm tm{};
    ::localtime_r(&tt, &tm);
    std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm);
    return b;
}

// The command's words, quotes taken off.
std::vector<std::string> words_of(const std::string& cmd) {
    std::vector<std::string> words;
    std::string w;
    bool in = false;
    for (size_t i = 0; i < cmd.size(); ++i) {
        const char c = cmd[i];
        if (c == '\'' || c == '"') {
            const size_t end = cmd.find(c, i + 1);
            w += cmd.substr(i + 1, (end == std::string::npos ? cmd.size() : end) - i - 1);
            i = end == std::string::npos ? cmd.size() : end;
            in = true;
        } else if (c == ' ' || c == '\t' || c == ';' || c == '&' || c == '|' || c == '(' || c == ')' || c == '<' || c == '>') {
            if (in) words.push_back(std::exchange(w, {}));
            in = false;
        } else {
            w += c, in = true;
        }
    }
    if (in) words.push_back(w);
    return words;
}

}  // namespace

// A run has ended (Builds' run_ended): kept, on a thread, if it wrote any of the project's files.
void VariantFeature::prov_ended(const std::string& dir, const std::string& cmd, const std::string& name, int status, i64 started) {
    if (!workspace_.config().provenance || dir.empty() || is_remote(dir) || started <= 0) return;
    const std::string* top = workspace_.open_folder();
    const std::string root = top && (dir == *top || dir.starts_with(*top + "/")) ? *top : dir;
    // (The scripts it ran, and the files it names: what it read.)
    std::vector<std::string> named;
    std::string variants;
    for (const std::string& w : words_of(cmd)) {
        if (w.empty() || w[0] == '-') continue;
        const std::string p = w[0] == '/' ? w : dir + "/" + w;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(p, ec)) continue;
        named.push_back(std::filesystem::path(p).lexically_normal().string());
        if (const std::string v = variants_active(named.back()); !v.empty()) variants += (variants.empty() ? "" : "; ") + v;
    }
    const i64 ended = static_cast<i64>(std::time(nullptr));
    tasks_.job([root, dir, cmd, name, status, started, ended, named, variants](std::stop_token) -> std::function<void()> {
        ProvRun r;
        r.name = name, r.cmd = cmd, r.dir = dir, r.status = status, r.started = started, r.ended = ended, r.variants = variants;
        const std::vector<std::string> written = changed_since(root, started, ended + 1);
        const std::set<std::string> wrote(written.begin(), written.end());
        if (written.empty()) return nullptr;
        for (const std::string& w : written) {
            if (std::ranges::find(named, w) != named.end()) continue;  // (a script it ran, changed meanwhile: not its output)
            ProvFile f{w, {}, 0};
            f.hash = hash_of(w, &f.size);
            r.written.push_back(std::move(f));
        }
        if (r.written.empty()) return nullptr;
        std::set<std::string> inputs(named.begin(), named.end());
        static const std::regex kQuoted(R"re(["']([^"'\n]{1,200})["'])re");
        for (const std::string& s : named) {
            if (!(s.ends_with(".py") || s.ends_with(".m") || s.ends_with(".R") || s.ends_with(".jl") || s.ends_with(".sh"))) continue;
            std::string text;
            if (!fs_read(s, &text, 4u << 20)) continue;
            for (std::sregex_iterator m(text.begin(), text.end(), kQuoted), e; m != e; ++m) {
                const std::string q = (*m)[1];
                for (const std::string& base : {s.substr(0, s.rfind('/')), dir}) {
                    const std::string p = q[0] == '/' ? q : base + "/" + q;
                    std::error_code ec;
                    if (q.find_first_of("{}%*\\") == std::string::npos && std::filesystem::is_regular_file(p, ec)) {
                        const std::string n = std::filesystem::path(p).lexically_normal().string();
                        if (!wrote.contains(n)) inputs.insert(n);
                        break;
                    }
                }
            }
        }
        for (const std::string& i : inputs) {
            ProvFile f{i, {}, 0};
            f.hash = hash_of(i, &f.size);
            r.inputs.push_back(std::move(f));
        }
        std::string out;
        if (fs_run(root, git_guard_sh(root) + "git rev-parse --short=10 HEAD", &out, 5000)) {
            while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
            r.commit = out;
            fs_run(root, git_guard_sh(root) + "git status --porcelain --untracked-files=no", &out, 5000);
            r.dirty = out.find_first_not_of(" \n") != std::string::npos;
        }
        const std::string state = project_state(root, "runs");
        std::string err;
        (void)fs_mkdirs(state, &err);  // (what is made in it says if this failed)
        std::string all;
        fs_read(state + "/runs.jsonl", &all, 64u << 20);
        // (The last thousand runs kept.)
        size_t n = static_cast<size_t>(std::ranges::count(all, '\n'));
        while (n >= 1000) all.erase(0, all.find('\n') + 1), --n;
        (void)fs_write(state + "/runs.jsonl", all + line_of(r) + "\n", &err);  // (the provenance log: the run itself is done)
        return nullptr;
    });
}

// "Where did this file come from?": the run that last wrote the file in
// front, what it read then and now, and against the run before that wrote it.
void VariantFeature::prov_where() {
    const Doc& d = *docs_.front_doc();
    if (d.ed.path.empty()) return status_.notify("Where it came from: a file's tab");
    const std::string path = full_path(d.ed.path);
    if (is_remote(path)) return status_.notify("Runs are kept on this machine only");
    const std::string* top = workspace_.open_folder();
    const std::string root = top && path.starts_with(*top + "/") ? *top : path.substr(0, path.rfind('/'));
    std::string text;
    fs_read(project_state(root, "runs") + "/runs.jsonl", &text, 64u << 20);
    std::vector<const ProvRun*> wrote;
    const std::vector<ProvRun> runs = runs_of(text);
    for (const ProvRun& r : runs)
        if (std::ranges::any_of(r.written, [&](const ProvFile& f) { return f.path == path; })) wrote.push_back(&r);
    const std::string leaf = path.substr(path.rfind('/') + 1);
    if (wrote.empty()) return status_.notify("No run kept wrote " + leaf + " (runs of tasks and scripts from blit are kept as they end)");
    const ProvRun& r = *wrote.back();
    auto rel = [&](const std::string& p) { return p.starts_with(root + "/") ? p.substr(root.size() + 1) : p; };
    auto now_of = [](const ProvFile& f) {
        std::error_code ec;
        if (!std::filesystem::exists(f.path, ec)) return std::string("gone");
        return hash_of(f.path, nullptr) == f.hash ? std::string("the same") : std::string("**changed**");
    };
    const ProvFile& mine = *std::ranges::find(r.written, path, &ProvFile::path);
    std::string md = "# Where " + leaf + " came from\n\nWritten by **" + (r.name.empty() ? std::string("a run") : r.name) + "**: `" + r.cmd + "` in `" + rel(r.dir) + "`, " + when(r.started) + ", for " +
                     std::to_string(r.ended - r.started) + " s, " + (r.status == 0 ? std::string("ending well") : "ending with status " + std::to_string(r.status)) + ".\n\n";
    md += "- The code: " + (r.commit.empty() ? std::string("not in git") : "commit `" + r.commit + "`" + (r.dirty ? ", with changes not committed" : "")) + "\n";
    if (!r.variants.empty()) md += "- Variants active: " + r.variants + "\n";
    md += "- The file now: " + now_of(mine) + " as that run wrote it\n";
    if (!r.inputs.empty()) {
        md += "\n## What it read\n\n| File | Then | Now |\n|---|---|---|\n";
        for (const ProvFile& f : r.inputs) md += "| `" + rel(f.path) + "` | " + f.hash.substr(0, 8) + " | " + now_of(f) + " |\n";
    }
    if (r.written.size() > 1) {
        md += "\n## What else it wrote\n\n";
        for (const ProvFile& f : r.written)
            if (f.path != path) md += "- `" + rel(f.path) + "`\n";
    }
    if (wrote.size() > 1) {
        const ProvRun& b = *wrote[wrote.size() - 2];
        md += "\n## Against the run before\n\nThe run before that wrote it: " + when(b.started) + ".\n\n| | Before | This run |\n|---|---|---|\n";
        size_t rows = 0;
        auto row = [&](const std::string& what, const std::string& x, const std::string& y) {
            if (x == y) return;
            md += "| " + what + " | " + x + " | " + y + " |\n";
            ++rows;
        };
        row("Command", "`" + b.cmd + "`", "`" + r.cmd + "`");
        row("Commit", b.commit + (b.dirty ? " (changed)" : ""), r.commit + (r.dirty ? " (changed)" : ""));
        row("Variants", b.variants.empty() ? "-" : b.variants, r.variants.empty() ? "-" : r.variants);
        std::map<std::string, std::pair<std::string, std::string>> in;
        for (const ProvFile& f : b.inputs) in[f.path].first = f.hash;
        for (const ProvFile& f : r.inputs) in[f.path].second = f.hash;
        for (const auto& [p, h] : in) row("`" + rel(p) + "`", h.first.empty() ? "not read" : h.first.substr(0, 8), h.second.empty() ? "not read" : h.second.substr(0, 8));
        const auto bm = std::ranges::find(b.written, path, &ProvFile::path);
        row(leaf, bm->hash.substr(0, 8), mine.hash.substr(0, 8));
        if (rows <= 1 && bm->hash != mine.hash) md += "\nNothing kept differs but the file itself: what it depends on that blit does not see (the time, randomness, a file it did not name) changed.\n";
        else if (!rows) md += "| (nothing differs) | | |\n";
    }
    const std::string dir = project_state(root, "runs");
    std::string err;
    const std::string out = dir + "/where-" + leaf + ".md";
    if (!fs_write(out, md, &err)) return status_.notify("Could not write " + out + ": " + err, 1);
    if (!panels_.open_report(out, nullptr)) return;
}

}  // namespace blit
