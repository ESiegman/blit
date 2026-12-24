// Built files fetched from another machine (artifactsync.hpp): the rules
// read, the machine asked for its files and their sums, the plan, the copies.
#include "artifactsync.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <set>

#include <unistd.h>

#include "finder.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "sign.hpp"
#include "strutil.hpp"
#include "toml.hpp"

namespace blit {

namespace {

// What blit keeps in the folder of what it fetched there.
constexpr const char* kHad = ".blit-fetched.json";
// A file as it comes, before it has been read back.
constexpr const char* kComing = ".blit-coming";
constexpr size_t kMostFiles = 2000;
constexpr const char* kBegin = "blit-sync: begin";
constexpr const char* kEnd = "blit-sync: end";

// The programs that write SHA-256 sums as lines of "HEX  FILE", the first
// one there is used: coreutils' and BusyBox's; macOS's and Perl's;
// OpenSSL's (-r: coreutils' form), which the BSDs have.
struct SumTool {
    const char *program, *command;
};
constexpr SumTool kSumTools[] = {
    {"sha256sum", "sha256sum"},
    {"shasum", "shasum -a 256"},
    {"openssl", "openssl dgst -sha256 -r"},
};

// Lines for sh, whatever shell the account there logs in with (fish, csh),
// between two words that say where what they printed begins and ends (a
// login file may print too).
std::string for_sh(const std::string& lines) {
    return "sh -c " + sh_quote(std::string("echo '") + kBegin + "'; " + lines + "; echo '" + kEnd + "'");
}
bool between(std::string_view out, std::vector<std::string_view>* lines) {
    bool in = false;
    for (const std::string_view l : str_split(out, '\n')) {
        if (l == kBegin) in = true, lines->clear();
        else if (l == kEnd && in) return true;
        else if (in && !l.empty()) lines->push_back(l);
    }
    return false;
}

// A string, or a list of them.
bool words(const json::Value& v, std::vector<std::string>* out) {
    if (v.is_string()) return out->emplace_back(v.str()), true;
    if (!v.is_array()) return false;
    for (const json::Value e : v) {
        if (!e.is_string()) return false;
        out->emplace_back(e.str());
    }
    return true;
}

// The folder a glob's files are all in: its parts before the first with a
// wildcard in it ("build/*.elf": "build"; "*.bit", which is of any folder: "").
std::string glob_start(std::string_view glob) {
    while (glob.starts_with('/')) glob.remove_prefix(1);
    if (glob.find('/') == std::string_view::npos) return {};
    std::string out;
    for (const std::string_view part : str_split(glob, '/')) {
        if (part.find_first_of("*?[{\\") != std::string_view::npos) break;
        if (!part.empty()) out += (out.empty() ? "" : "/") + std::string(part);
    }
    return out;
}

std::string sum_of(const std::string& path) {
    Sha256 h;
    std::string part, why;
    constexpr u64 kPart = 4u << 20;
    for (u64 at = 0;; at += part.size()) {
        if (!fs_read_range(path, at, kPart, kPart, &part, &why, {})) return {};
        h.add(part.data(), part.size());
        if (part.size() < kPart) break;
    }
    u8 bytes[32];
    h.done(bytes);
    std::string out;
    for (const u8 b : bytes) out += "0123456789abcdef"[b >> 4], out += "0123456789abcdef"[b & 15];
    return out;
}

std::string host_of(const std::string& root) {
    std::string host, there;
    split_remote(root, &host, &there);
    return host;
}

// The sums of files there, some at a time (a command line has a longest).
bool sums_there(const std::string& root, const std::vector<std::string>& files, std::map<std::string, std::string>* sums, std::string* why, std::stop_token stop) {
    constexpr size_t kAtOnce = 200;
    for (size_t i = 0; i < files.size(); i += kAtOnce) {
        std::string out;
        bool none = false;
        const std::span<const std::string> some = std::span(files).subspan(i, std::min(kAtOnce, files.size() - i));
        if (!fs_run(root, sync_sums_command(some), &out, 300'000, stop) || !sync_sums_read(out, sums, &none)) {
            const std::string lost = remote_error(root);
            return *why = "the files on " + host_of(root) + " could not be read" + (lost.empty() ? std::string() : ": " + lost), false;
        }
        if (none) return *why = host_of(root) + " has none of sha256sum, shasum and openssl, which tell whether a file changed", false;
    }
    return true;
}

// One file copied, and read back: only one whose sum is that of the file
// there takes its place here. (Written again meanwhile, by a build still
// going: its new sum asked for, and copied again, a few times.)
bool copy_one(const std::string& root, const std::string& folder, const std::string& file, std::string* sum, std::string* why, std::stop_token stop) {
    const std::string to = folder + "/" + file, coming = to + kComing;
    if (!fs_mkdirs(parent_of(to), why)) return false;
    for (int tries = 0; tries < 3; ++tries) {
        if (tries) {
            std::map<std::string, std::string> again;
            if (!sums_there(root, {file}, &again, why, stop)) return false;
            if (again[file].empty()) return *why = "it is no longer there", false;
            *sum = again[file];
        }
        if (!fs_copy(root + "/" + file, coming, why, stop)) return ::unlink(coming.c_str()), false;
        if (sum_of(coming) != *sum) continue;
        if (::rename(coming.c_str(), to.c_str()) == 0) return true;
        *why = errno_text(errno);
        return ::unlink(coming.c_str()), false;
    }
    ::unlink(coming.c_str());
    *why = "it is still being written there";
    return false;
}

}  // namespace

SyncRules sync_rules(std::string_view text) {
    SyncRules r;
    r.set = true;
    auto wrong = [&](const std::string& what) {
        if (r.problem.empty()) r.problem = std::string(kSyncRules) + ": " + what;
    };
    std::string js;
    size_t line = 0;
    json::Doc doc;
    if (!toml_to_json(text, &js, &line) || !doc.parse(js)) return wrong("line " + std::to_string(line) + " is not TOML"), r;
    for (const json::Value v : doc.root()) {
        const std::string key(v.key());
        if (key == "to") {
            r.to = v.str();
            while (r.to.size() > 1 && r.to.back() == '/') r.to.pop_back();
            if (!(r.to.starts_with("~/") && r.to.size() > 2) && !(r.to.starts_with('/') && r.to.size() > 1)) wrong("to is a folder on this machine, a whole path or one from ~/");
        } else if (key == "flash") {
            r.here = v.str() == "here";
            if (!r.here && v.str() != "there") wrong("flash is \"here\" (the board is plugged into this machine) or \"there\"");
        } else if (key == "after") {
            r.every_task = false;
            if (!words(v, &r.after)) wrong("after is a task's name, or a list of them");
        } else if (key == "files") {
            if (!v.is_array()) wrong("files is a list of tables, each [[files]]");
            for (const json::Value f : v) {
                SyncRule rule;
                for (const json::Value k : f) {
                    if (k.key() != "path" && k.key() != "except") wrong("a [[files]] has no \"" + std::string(k.key()) + "\" (path, except)");
                    else if (!words(k, k.key() == "path" ? &rule.paths : &rule.except)) wrong(std::string(k.key()) + " is a path, or a list of them");
                }
                if (rule.paths.empty()) wrong("a [[files]] needs a path");
                for (const std::string& p : rule.paths)
                    for (const std::string_view part : str_split(p, '/'))
                        if (part == "..") wrong(p + " is outside the project");
                r.files.push_back(std::move(rule));
            }
        } else {
            wrong("there is no \"" + key + "\" (to, flash, after, [[files]])");
        }
    }
    return r;
}

bool sync_wants(const SyncRules& rules, std::string_view rel) {
    const auto any = [&](const std::vector<std::string>& globs) { return std::ranges::any_of(globs, [&](const std::string& g) { return FindScope::matches(g, rel); }); };
    return std::ranges::any_of(rules.files, [&](const SyncRule& r) { return any(r.paths) && !any(r.except); });
}

bool sync_after(const SyncRules& rules, std::string_view task, std::string_view kind) {
    if (!rules.set || !rules.problem.empty() || rules.files.empty() || kind == "flash" || kind == "program") return false;
    return rules.every_task || std::ranges::find(rules.after, task) != rules.after.end();
}

std::string sync_template() {
    return "# Which files a build on this machine sends back to the one blit runs on.\n"
           "# Only those whose contents changed are copied.\n"
           "\n"
           "# The folder they go into there (blit's own for the project, if not said).\n"
           "# to = \"~/boards/blinky\"\n"
           "\n"
           "# \"here\": the board is plugged into the machine blit runs on, and is\n"
           "# flashed there with the files fetched. \"there\": into the project's machine.\n"
           "flash = \"there\"\n"
           "\n"
           "# The tasks they are fetched after (every one that goes well, if not said;\n"
           "# []: only when you ask).\n"
           "# after = [\"Build\"]\n"
           "\n"
           "# Paths from the project's folder, written as in a .gitignore.\n"
           "[[files]]\n"
           "path = [\"build/*.elf\", \"*.bit\"]\n"
           "# except = \"build/test_*\"\n";
}

std::string sync_path(std::string_view rel) {
    if (rel.empty() || rel.front() == '/' || rel.find('\n') != std::string_view::npos) return {};
    std::string out;
    for (const std::string_view part : str_split(rel, '/')) {
        if (part.empty() || part == ".") continue;
        if (part == "..") return {};
        out += (out.empty() ? "" : "/") + std::string(part);
    }
    return out == kHad ? std::string() : out;
}

std::string sync_folder(const std::string& root, const SyncRules& rules) {
    if (rules.to.empty()) return project_state_here(root, "fetched");
    if (!rules.to.starts_with("~/")) return rules.to;
    const char* home = std::getenv("HOME");
    return home && *home ? home + rules.to.substr(1) : std::string();
}

std::string sync_list_command(const SyncRules& rules) {
    std::set<std::string> starts;
    for (const SyncRule& r : rules.files)
        for (const std::string& p : r.paths) starts.insert(glob_start(p));
    std::string lines = ":";
    std::string last;
    bool any = false;
    for (const std::string& s : starts) {  // (sorted: a folder before those in it, which are walked with it)
        if (any && (last.empty() || s.starts_with(last + "/"))) continue;
        any = true;
        last = s;
        // (A link to a file is one: -H follows one named, sha256sum the rest.
        // Git's and blit's own folders, and node_modules, hold nothing a build made.)
        lines += "; find -H " + sh_quote(s.empty() ? std::string(".") : "./" + s) +
                 " \\( -name .git -o -name .blit -o -name node_modules \\) -prune -o \\( -type f -o -type l \\) -print 2>/dev/null";
    }
    return for_sh(lines);
}

bool sync_list_read(std::string_view out, std::vector<std::string>* files) {
    std::vector<std::string_view> lines;
    if (!between(out, &lines)) return false;
    std::set<std::string> each;
    for (const std::string_view l : lines)
        if (std::string f = l.starts_with("./") ? sync_path(l) : std::string(); !f.empty()) each.insert(std::move(f));
    files->assign(each.begin(), each.end());
    return true;
}

std::string sync_sums_command(std::span<const std::string> files) {
    std::string names, lines;
    for (const std::string& f : files) names += " " + sh_quote("./" + f);
    for (const SumTool& t : kSumTools) lines += std::string(lines.empty() ? "if" : "elif") + " command -v " + t.program + " >/dev/null 2>&1; then " + t.command + names + " 2>/dev/null; ";
    return for_sh(lines + "else echo none; fi");
}

bool sync_sums_read(std::string_view out, std::map<std::string, std::string>* sums, bool* none) {
    std::vector<std::string_view> lines;
    if (!between(out, &lines)) return false;
    *none = lines.size() == 1 && lines[0] == "none";
    for (const std::string_view l : lines) {
        // ("HEX  ./FILE", or "HEX *./FILE" of one read as binary.)
        if (l.size() < 67 || l.substr(0, 64).find_first_not_of("0123456789abcdef") != std::string_view::npos || l[64] != ' ') continue;
        if (const std::string f = sync_path(l.substr(66)); !f.empty()) (*sums)[f] = l.substr(0, 64);
    }
    return true;
}

bool sync_had_read(std::string_view text, SyncHad* out) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_object()) return false;
    out->from = doc.root()["from"].str();
    for (const json::Value f : doc.root()["files"])
        if (const std::string name = sync_path(f.key()); !name.empty()) out->files[name] = {std::string(f["sha256"].str()), f["asked"].boolean()};
    return true;
}

std::string sync_had_text(const SyncHad& had) {
    json::Writer w;
    w.begin_object().key("from").value(had.from).key("files").begin_object();
    for (const auto& [name, f] : had.files) {
        w.key(name).begin_object().key("sha256").value(f.sum);
        if (f.asked) w.key("asked").value(true);
        w.end_object();
    }
    w.end_object().end_object();
    return w.out + "\n";
}

SyncPlan sync_plan(const std::map<std::string, std::string>& there, const SyncHad& had, const std::map<std::string, std::string>& here) {
    SyncPlan p;
    const auto is_here = [&](const std::string& name) {
        const auto it = here.find(name);
        return it == here.end() ? std::string() : it->second;
    };
    for (const auto& [name, sum] : there) {
        const std::string mine = is_here(name);
        if (mine == sum) p.same.push_back(name);
        else if (mine.empty() || had.files.contains(name)) p.copy.push_back(name);
        else if (p.why.empty()) p.why = name + " is there already, and is not one blit fetched";
    }
    for (const auto& [name, f] : had.files)  // (one changed here since it was fetched is the user's now: left)
        if (!there.contains(name) && !f.sum.empty() && is_here(name) == f.sum) p.remove.push_back(name);
    return p;
}

SyncDone sync_fetch(const std::string& root, const SyncRules& rules, const std::vector<std::string>& also, std::stop_token stop) {
    static std::mutex one;  // (after a build and before a flash: the second finds what the first fetched)
    const std::lock_guard lock(one);
    SyncDone d;
    const std::string host = host_of(root);
    d.folder = sync_folder(root, rules);
    if (host.empty()) return d.why = "the project is on this machine: there is nothing to fetch", d;
    if (d.folder.empty()) return d.why = "there is no home folder to put the files in", d;
    // What blit fetched into the folder before.
    SyncHad had;
    const std::string note = d.folder + "/" + kHad;
    if (std::string text; fs_read(note, &text, 64u << 20) && !sync_had_read(text, &had)) return d.why = note + " cannot be read: delete it, and the files are fetched again", d;
    if (!had.from.empty() && had.from != root) return d.why = d.folder + " holds what was fetched from " + had.from + ": give this project another folder (to, in " + kSyncRules + ")", d;
    // The files there, and their sums.
    std::vector<std::string> wanted;
    if (!rules.files.empty()) {
        std::string out;
        std::vector<std::string> all;
        if (!fs_run(root, sync_list_command(rules), &out, 60'000, stop) || !sync_list_read(out, &all)) {
            const std::string lost = remote_error(root);
            return d.why = "the files on " + host + " could not be listed" + (lost.empty() ? std::string() : ": " + lost), d;
        }
        for (std::string& f : all)
            if (sync_wants(rules, f)) wanted.push_back(std::move(f));
        if (wanted.size() > kMostFiles) return d.why = std::string(kSyncRules) + " names " + std::to_string(wanted.size()) + " files there, more than the " + std::to_string(kMostFiles) + " blit fetches", d;
    }
    std::set<std::string> asked;
    for (const std::string& f : also) {
        const std::string plain = sync_path(f);
        if (plain.empty()) return d.why = f + " is outside the project", d;
        asked.insert(plain);
    }
    std::set<std::string> each(wanted.begin(), wanted.end());
    each.insert(asked.begin(), asked.end());
    for (const auto& [name, f] : had.files)
        if (f.asked) each.insert(name);
    std::map<std::string, std::string> there, here;
    if (!each.empty() && !sums_there(root, {each.begin(), each.end()}, &there, &d.why, stop)) return d;
    for (const std::string& f : asked)
        if (!there.contains(f)) return d.why = "there is no " + f + " on " + host, d;
    // Those here, and what is to be done.
    for (const auto& [name, f] : had.files) each.insert(name);
    for (const std::string& f : each)
        if (fs_kind(d.folder + "/" + f) == 1) here[f] = sum_of(d.folder + "/" + f);
    const SyncPlan plan = sync_plan(there, had, here);
    if (!plan.why.empty()) return d.why = d.folder + "/" + plan.why, d;
    // (Noted before they are copied, so that a copy cut short leaves no
    // file that blit would then take for someone else's.)
    SyncHad now;
    now.from = root;
    for (const auto& [name, sum] : there) {
        const auto was = had.files.find(name);
        now.files[name] = {sum, asked.contains(name) || (was != had.files.end() && was->second.asked)};
    }
    std::string why;
    const auto keep = [&] {
        if (!fs_mkdirs(d.folder, &why) || !fs_write(note, sync_had_text(now), &why)) d.why = "cannot write " + note + ": " + why;
        return d.why.empty();
    };
    if (now.files.empty() && had.files.empty()) return d;  // (nothing there yet: no folder made for it)
    for (const std::string& f : plan.remove) {
        std::error_code ec;
        std::filesystem::remove(d.folder + "/" + f, ec);
        if (ec) return d.why = "cannot take away " + d.folder + "/" + f + ": " + ec.message(), d;
        d.removed.push_back(f);
    }
    if (!keep()) return d;
    for (const std::string& f : plan.copy) {
        if (!copy_one(root, d.folder, f, &now.files[f].sum, &why, stop)) {
            // (What is here of it is an earlier build's: taken away, never to be flashed.)
            if (here.contains(f)) ::unlink((d.folder + "/" + f).c_str());
            return d.why = "cannot fetch " + f + " from " + host + ": " + why, d;
        }
        d.copied.push_back(f);
    }
    d.same = static_cast<u32>(plan.same.size());
    if (!d.copied.empty()) keep();  // (a file written again there meanwhile has another sum)
    return d;
}

std::string sync_said(const SyncDone& d, std::string_view host) {
    if (!d.why.empty()) return "Not fetched: " + d.why;
    const auto count = [](size_t n) { return std::to_string(n) + (n == 1 ? " file" : " files"); };
    const auto names = [](const std::vector<std::string>& v) {
        std::string out;
        for (size_t i = 0; i < v.size() && i < 3; ++i) out += (i == 0 ? "" : i + 1 == v.size() ? " and " : ", ") + v[i];
        return v.size() > 3 ? out + " and " + std::to_string(v.size() - 3) + " more" : out;
    };
    const std::string from = " from " + std::string(host);
    std::string out;
    if (!d.copied.empty()) out = "Fetched " + count(d.copied.size()) + from + ": " + names(d.copied) + (d.same ? " (" + std::to_string(d.same) + " unchanged)" : "");
    else if (d.same) out = "Nothing to fetch" + from + ": " + count(d.same) + " unchanged";
    else out = "No file on " + std::string(host) + " is one that " + kSyncRules + " names";
    if (!d.removed.empty()) out += "; no longer made there, taken away here: " + names(d.removed);
    return out;
}

}  // namespace blit
