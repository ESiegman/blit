#include "bundlemake.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>

#include "../archive/archive.hpp"
#include "../archive/elfunpack.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kProgramMost = 200u << 20, kSourceMost = 2u << 20;
constexpr size_t kFilesLooked = 20000;
constexpr u64 kFileLooked = 256u << 10, kLooked = 64u << 20;

// A number in a value as it is written, and how many bytes it is told in.
struct Number {
    u64 v = 0;
    int width = 0;
};

// The numbers in one: "{0x2b, 0x7e, ...}", "104 'h'", "0x68756e74"; none
// where it has words too.
std::vector<Number> numbers_of(std::string_view v) {
    std::vector<Number> out;
    for (size_t i = 0; i < v.size();) {
        const char c = v[i];
        if (c == '\'' || c == '"') {  // (a character said beside its number)
            size_t e = i + 1;
            while (e < v.size() && v[e] != c) e += v[e] == '\\' ? 2 : 1;
            i = e + 1;
        } else if (std::string_view("{}[](), \t\n-").contains(c)) {
            ++i;
        } else if (c < '0' || c > '9') {
            return {};
        } else {
            const std::string one(v.substr(i, 20));
            char* end = nullptr;
            const u64 n = std::strtoull(one.c_str(), &end, 0);
            const size_t len = static_cast<size_t>(end - one.c_str());
            out.push_back({n, one.starts_with("0x") ? static_cast<int>((len - 1) / 2) : 8});
            i += std::max<size_t>(len, 1);
        }
    }
    return out;
}

// A number's bytes, without the zeros above it.
std::string bytes_of(Number n, bool big) {
    std::string out;
    for (int i = 0; i < n.width && i < 8; ++i) out += static_cast<char>(n.v >> (8 * i));
    out.resize(out.find_last_not_of('\0') + 1);
    if (big) std::ranges::reverse(out);
    return out;
}

// Whether bytes are, or have in them, a secret known; a few of them (a
// register's four) are when they are a part of one.
bool holds_secret(std::string_view bytes, const BundleCleaner& clean) {
    if (bytes.size() < 4) return false;
    if (std::ranges::all_of(bytes, [&](char c) { return c == bytes.front(); })) return false;
    return std::ranges::any_of(clean.values, [&](const std::string& s) { return s.size() >= 6 && (bytes.find(s) != std::string_view::npos || (bytes.size() <= 16 && s.find(bytes) != std::string::npos)); });
}

bool number_secret(std::string_view value, const BundleCleaner& clean) {
    const std::vector<Number> all = numbers_of(value);
    std::string table;
    for (const Number& n : all) {
        if (holds_secret(bytes_of(n, false), clean) || holds_secret(bytes_of(n, true), clean)) return true;
        if (n.v < 256) table += static_cast<char>(n.v);
    }
    return all.size() > 1 && table.size() == all.size() && holds_secret(table, clean);
}

// Whether a variable, or the table its members are, holds one.
bool var_secret(const StopVar& v, const BundleCleaner& clean) {
    if (number_secret(v.value, clean)) return true;
    std::string joined;
    const auto elements = [&joined](const auto& self, const std::vector<StopVar>& in) -> void {
        for (const StopVar& m : in) {
            if (!m.in.empty()) self(self, m.in);
            else if (const std::vector<Number> n = numbers_of(m.value); n.size() == 1) joined += n[0].v < 256 ? std::string(1, static_cast<char>(n[0].v)) : bytes_of(n[0], false);
        }
    };
    elements(elements, v.in);
    if (joined.size() < 6) return false;
    if (std::ranges::any_of(clean.values, [&](const std::string& s) { return s.size() >= 6 && joined.find(s) != std::string::npos; })) return true;
    // (A key or a token by its shape, received into a buffer, is one too.)
    BundleCleaner shapes;
    return shapes.text(joined, CleanAs::kLog) != joined;
}

void clean_var(StopVar* v, BundleCleaner* clean, bool named) {
    // (A string's characters, one by one, say it again.)
    if (v->value.find('"') != std::string::npos) v->in.clear();
    named |= secret_name(v->name);
    if (named || var_secret(*v, *clean)) {
        v->value = clean->gone();
        v->in.clear(), v->more = 0;
        return;
    }
    v->value = clean->value(v->name, v->value);
    v->name = clean->text(v->name, CleanAs::kLog), v->expr = clean->text(v->expr, CleanAs::kLog), v->type = clean->text(v->type, CleanAs::kLog);
    for (StopVar& m : v->in) clean_var(&m, clean, false);
}

bool any_secret(const StopVar& v, const BundleCleaner& clean) {
    return var_secret(v, clean) || std::ranges::any_of(v.in, [&](const StopVar& m) { return any_secret(m, clean); });
}

std::string in_project(const std::string& path, const std::string& root) {
    return !root.empty() && path.size() > root.size() + 1 && path.starts_with(root) && path[root.size()] == '/' ? path.substr(root.size() + 1) : std::string();
}

void var_text(const StopVar& v, int depth, std::string* out) {
    *out += std::string(static_cast<size_t>(4 + 2 * depth), ' ') + v.name + " = " + v.value + (v.type.empty() ? "" : "  (" + v.type + ")") + "\n";
    for (const StopVar& m : v.in) var_text(m, depth + 1, out);
}

// What a bundle about to be packed still seems to have, by file and line, or
// by the manifest's field.
std::vector<BundleLook> looks(const Bundle& b, const std::vector<std::pair<std::string, std::string>>& files, const BundleCleaner& clean) {
    constexpr size_t kMost = 40;
    std::vector<BundleLook> out;
    const auto field = [&](const std::string& name, const std::string& v) {
        std::set<std::string_view> said;
        for (const CleanLeft& l : clean.left(v))
            if (said.insert(l.what).second) out.push_back({kBundleManifest, 0, name + ": " + l.what});
    };
    field("its name", b.name), field("where it stopped", b.stopped);
    for (size_t i = 0; i < b.steps.size(); ++i) field("step " + std::to_string(i + 1), b.steps[i]);
    for (const auto& [what, v] : b.versions) field("the version of the " + what, v);
    for (size_t i = 0; i < b.files.size(); ++i) field("the name of file " + std::to_string(i + 1), b.files[i].path), field("what file " + std::to_string(i + 1) + " is", b.files[i].what);
    for (const std::string& n : b.not_in) field("what is not in it", n);
    bool stop_said = false;
    const auto file = [&](const std::string& path, const std::string& text) {
        const bool binary = text.find('\0') != std::string::npos;
        std::set<std::pair<u32, std::string_view>> said;
        u32 line = 1;
        size_t from = 0;
        for (const CleanLeft& l : clean.left(text)) {
            line += static_cast<u32>(std::count(text.begin() + static_cast<std::ptrdiff_t>(from), text.begin() + static_cast<std::ptrdiff_t>(l.at), '\n'));
            from = l.at;
            if (!said.emplace(binary ? 0 : line, l.what).second) continue;
            out.push_back({path, binary ? 0 : line, l.what + (binary ? ", first at byte " + std::to_string(l.at) : std::string())});
        }
        return !said.empty();
    };
    for (const auto& [path, text] : files)
        if (path != kBundleStop && file(path, text) && (path == "stop.txt" || path == "registers.txt")) stop_said = true;
    // (The stop as JSON is one line: said where the same is not in the text of it.)
    if (!stop_said)
        for (const auto& [path, text] : files)
            if (path == kBundleStop) (void)file(path, text);
    if (out.size() > kMost) {
        const size_t more = out.size() - kMost;
        out.resize(kMost);
        out.push_back({{}, 0, "and " + std::to_string(more) + " more"});
    }
    return out;
}

}  // namespace

bool bundle_secrets(const std::string& root, BundleCleaner* clean) {
    if (root.empty()) return true;
    size_t files = 0;
    u64 bytes = 0;
    bool all = true;
    const auto folder = [&](const auto& self, const std::string& dir, int depth) -> void {
        for (const FsEntry& e : fs_list(dir)) {
            if (files >= kFilesLooked || bytes >= kLooked) {
                all = false;
                return;
            }
            const std::string path = dir + "/" + e.name;
            if (e.dir) {
                if (e.name == ".git" || e.name == ".svn" || e.name == "node_modules" || e.name == "target" || e.name == ".venv" || e.name == "__pycache__" || e.name == ".cache" || e.name.starts_with("build")) continue;
                if (depth < 24) self(self, path, depth + 1);
                continue;
            }
            if (!secret_values_in(path)) continue;
            ++files;
            std::string text;
            if (!fs_read(path, &text, kFileLooked)) continue;
            bytes += text.size();
            secret_values(text, clean_as(path), &clean->values);
        }
    };
    folder(folder, root, 0);
    // (A build's own settings, where a project keeps its Wi-Fi password: ESP-IDF's, Zephyr's.)
    for (const char* f : {"build/config/sdkconfig.h", "build/zephyr/.config", "build/zephyr/include/generated/zephyr/autoconf.h"}) {
        std::string text;
        if (fs_read(root + "/" + f, &text)) secret_values(text, clean_as(f), &clean->values);
    }
    return all;
}

void bundle_clean_stop(StopRecord* r, BundleCleaner* clean) {
    const auto text = [clean](std::string* s) { *s = clean->text(*s, CleanAs::kLog); };
    text(&r->reason), text(&r->exception);
    for (std::string& l : r->details) l = bundle_clean_registers(l, clean);
    for (StopThread& t : r->threads) {
        text(&t.name);
        for (StopFrame& f : t.frames) {
            text(&f.name), text(&f.path);
            for (StopScope& s : f.scopes) {
                const bool registers = s.hint == "registers";
                for (StopVar& v : s.vars) {
                    // (A vector register is its bytes said in six ways: all of it, if one of them is.)
                    if (registers && any_secret(v, *clean)) v.value = clean->gone(), v.in.clear();
                    else clean_var(&v, clean, false);
                }
            }
        }
    }
}

std::string bundle_clean_registers(const std::string& text, BundleCleaner* clean) {
    std::string out;
    bool key = false;  // (the register above is a key's: its fields too)
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string line = text.substr(at, nl - at);
        const size_t eq = line.rfind(" = ");
        const size_t b = line.find_first_not_of(' ');
        if (eq != std::string::npos && b != std::string::npos) {
            const std::string name = line.substr(b, line.find(' ', b) - b);
            const bool field = line.starts_with("        ");
            const bool named = name.find("KEY") != std::string::npos || secret_name(name);
            if (!field) key = named;
            if (key || named || number_secret(line.substr(eq + 3), *clean)) line = line.substr(0, eq + 3) + clean->gone();
        } else {
            key = false;
            // (A fault report's: "r0 0x68756e74  r1 ...".)
            for (size_t p = line.find("0x"); p != std::string::npos; p = line.find("0x", p + 2)) {
                size_t e = p + 2;
                while (e < line.size() && std::isxdigit(static_cast<unsigned char>(line[e]))) ++e;
                if (number_secret(std::string_view(line).substr(p, e - p), *clean)) line.replace(p, e - p, clean->gone());
            }
        }
        out += clean->text(line, CleanAs::kLog);
        if (nl < text.size()) out += '\n';
        at = nl + 1;
    }
    return out;
}

std::string stop_registers(const StopRecord& r) {
    std::string out;
    for (const StopThread& t : r.threads)
        if (t.id == r.thread && !t.frames.empty())
            for (const StopScope& s : t.frames.front().scopes)
                if (s.hint == "registers") {
                    out += s.name + "\n";
                    for (const StopVar& v : s.vars) var_text(v, 0, &out);
                }
    return out;
}

std::string stop_text(const StopRecord& r) {
    std::string out = "Stopped: " + stop_words(r) + "\n";
    for (const std::string& l : r.details) out += "  " + l + "\n";
    for (const StopThread& t : r.threads) {
        out += "\nThread " + std::to_string(t.id) + (t.name.empty() ? "" : "  " + t.name) + (t.id == r.thread ? "  (the one that stopped)" : "") + "\n";
        for (size_t i = 0; i < t.frames.size(); ++i) {
            const StopFrame& f = t.frames[i];
            const std::string& at = f.file.empty() ? f.path : f.file;
            out += "  " + std::to_string(i) + "  " + f.name + (at.empty() ? "" : "  " + at + ":" + std::to_string(f.line)) + "\n";
            for (const StopScope& s : f.scopes) {
                if (s.hint == "registers" || s.vars.empty()) continue;
                out += "    " + s.name + "\n";
                for (const StopVar& v : s.vars) var_text(v, 1, &out);
            }
        }
        if (t.more) out += "  and more\n";
    }
    if (r.cut) out += "\nNot all of it: it was more than a bundle keeps, or took too long to read.\n";
    return out;
}

std::string bundle_make(BundleSource s, std::string* why, std::vector<BundleLook>* look) {
    Bundle& b = s.about;
    BundleCleaner& clean = s.clean;
    clean.root = s.root;
    std::vector<std::pair<std::string, std::string>> files;
    const auto add = [&](const std::string& path, const std::string& what, std::string bytes) {
        b.files.push_back({path, what, bytes.size()});
        files.emplace_back(path, std::move(bytes));
    };
    if (!bundle_secrets(s.root, &clean)) b.not_in.push_back("A check of every file: the project has so many that only the first were looked through for secrets");

    // The commit, and how far from it.
    if (!s.root.empty()) {
        std::string head, changed, name, mail;
        if (fs_run(s.root, s.git_env + "git rev-parse --short=12 HEAD 2>/dev/null", &head) && !head.empty()) {
            (void)fs_run(s.root, s.git_env + "git status --porcelain 2>/dev/null", &changed);
            const auto n = std::ranges::count(changed, '\n');
            b.versions.emplace_back("commit", head.substr(0, head.find('\n')) + (n ? ", and " + std::to_string(n) + (n == 1 ? " file" : " files") + " changed since" : std::string()));
            (void)fs_run(s.root, s.git_env + "git config user.name; " + s.git_env + "git config user.email", &name);
            for (size_t at = 0; at < name.size();) {
                const size_t nl = std::min(name.find('\n', at), name.size());
                if (nl > at) clean.users.push_back(name.substr(at, nl - at));
                at = nl + 1;
            }
        }
    }

    // The sources the stacks name, those of the project, their lines as many.
    std::map<std::string, std::string> taken;  // (a file here: its path in the bundle)
    const auto source = [&](const std::string& path, const std::string& what) -> std::string {
        if (const auto it = taken.find(path); it != taken.end()) return it->second;
        const std::string rel = in_project(path, s.root);
        std::string text;
        if (rel.empty() || !bundle_path_ok(rel) || !fs_read(path, &text, kSourceMost) || text.find('\0') != std::string::npos) return taken[path] = {};
        const std::string to = "sources/" + clean.text(rel, CleanAs::kLog);
        add(to, what, clean.text(text, CleanAs::kSource));
        return taken[path] = to;
    };
    if (s.stop) {
        for (StopThread& t : s.stop->threads)
            for (StopFrame& f : t.frames) {
                if (f.path.empty()) continue;
                const auto here = s.here.find(f.path);
                const std::string path = here == s.here.end() ? f.path : here->second;
                f.file = source(path, "a source on the stack");
                if (const std::string rel = in_project(path, s.root); !rel.empty()) f.path = rel;
            }
    }

    // The program.
    std::string bytes, wrong;
    if (!s.program.empty()) {
        const std::string name = s.program.substr(s.program.find_last_of('/') + 1);
        if (!fs_read_whole(s.program, &bytes, &wrong, kProgramMost, {})) {
            b.not_in.push_back("The program " + name + ": " + clean.text(wrong, CleanAs::kLog));
        } else if (bytes.substr(0, 4096).find('\0') == std::string::npos) {  // (a script)
            const std::string to = source(s.program, "the program");
            if (to.empty()) add("program/" + clean.text(name, CleanAs::kLog), "the program", clean.text(bytes, CleanAs::kSource));
            else b.program = to;
            if (b.program.empty()) b.program = b.files.back().path;
        } else if (!elf_unpack_debug(&bytes)) {
            b.not_in.push_back("The program " + name + ": its debug information is packed in a way blit can't look through for secrets");
        } else {
            for (const std::string& c : elf_compilers(bytes)) b.versions.emplace_back("compiler", clean.text(c, CleanAs::kLog));
            clean.bytes(&bytes);
            b.program = "program/" + clean.text(name, CleanAs::kLog);
            add(b.program, "the program, its secrets written over", std::move(bytes));
        }
    }

    if (s.stop) {
        bundle_clean_stop(&*s.stop, &clean);
        b.stopped = stop_words(*s.stop);
        add(kBundleStop, "the stop, as blit reads it", stop_json(*s.stop));
        add("stop.txt", "the stop: threads, stacks and variables", stop_text(*s.stop));
        if (const std::string regs = stop_registers(*s.stop); !regs.empty()) add("registers.txt", "the processor's registers", regs);
        if (s.stop->cut) b.not_in.push_back("All of the stop: it was more than a bundle keeps, or took too long to read");
    }
    for (const BundleSource::Text& t : s.texts) {
        // (A log is called as its tab was: "ssh casey@bench-7". Two may be one once cleaned.)
        std::string path = clean.text(t.path, CleanAs::kLog);
        const size_t dot = std::min(path.rfind('.'), path.size());
        const std::string stem = path.substr(0, dot), end = path.substr(dot);
        for (int n = 2; std::ranges::contains(b.files, path, &BundleFile::path); ++n) path = stem + "-" + std::to_string(n) + end;
        add(path, clean.text(t.what, CleanAs::kLog), t.path == "peripherals.txt" ? bundle_clean_registers(t.text, &clean) : clean.text(t.text, t.as));
    }
    for (const char* f : {".blit/run.json", "CMakePresets.json", "CMakeUserPresets.json", ".vscode/launch.json"}) {
        std::string text, out;
        if (s.root.empty() || !fs_read(s.root + "/" + f, &text)) continue;
        if (clean.json(json::plain(text), &out)) add(std::string("project/") + (f[0] == '.' ? f + 1 : f), "the project's", out);
        else b.not_in.push_back(std::string(f) + ": it could not be read, so not looked through for secrets");
    }

    b.name = clean.text(b.name, CleanAs::kLog);
    for (std::string& step : b.steps) step = clean.text(step, CleanAs::kLog);
    for (auto& [what, v] : b.versions) v = clean.text(v, CleanAs::kLog);
    for (std::string& n : b.not_in) n = clean.text(n, CleanAs::kLog);
    for (const auto& [what, n] : clean.left_out()) b.left_out.emplace_back(what, n);
    if (look) *look = looks(b, files, clean);
    files.insert(files.begin(), {{kBundleManifest, bundle_json(b)}, {"README.txt", bundle_readme(b)}});
    return archive_pack(files, why);
}

}  // namespace blit
