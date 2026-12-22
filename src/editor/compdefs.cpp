#include "compdefs.hpp"

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdlib>
#include <poll.h>
#include <unistd.h>

#include "fsio.hpp"
#include "process.hpp"
#include "pty.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostFiles = 4000;       // an index's files (LLVM's largest target and what it includes are some 200)
constexpr u64 kMostText = 64u << 20;      // one definition file's
constexpr size_t kMostNames = 2000;       // the names looked for in generated code
constexpr size_t kMostGenerated = 20000;  // a build's files looked through

bool word_char(char c) { return std::isalnum(static_cast<u8>(c)) || c == '_'; }

// NAME against a file name pattern with one * in it.
bool file_fits(std::string_view name, std::string_view pattern) {
    const size_t star = pattern.find('*');
    if (star == std::string_view::npos) return name == pattern;
    return name.size() + 1 >= pattern.size() && name.starts_with(pattern.substr(0, star)) && name.ends_with(pattern.substr(star + 1));
}

bool format_file(const DefFormat& f, std::string_view path) {
    return std::ranges::any_of(f.generated, [&](std::string_view g) { return file_fits(path_base(path), g); });
}

// How many of two folders' last parts are the same.
size_t shared_tail(std::string_view a, std::string_view b) {
    size_t n = 0;
    while (!a.empty() && !b.empty() && path_base(a) == path_base(b) && a != "/" && b != "/") {
        ++n;
        a = path_dir(a), b = path_dir(b);
    }
    return n;
}

}  // namespace

std::span<const DefFormat* const> def_formats() {
    static const DefFormat* const kAll[] = {&kTableGenFormat, &kGccMdFormat};
    return kAll;
}

const DefFormat* def_format_of(std::string_view language) {
    for (const DefFormat* f : def_formats())
        if (f->language == language) return f;
    return nullptr;
}

std::string def_real(const std::string& path) {
    const std::string whole = full_path(path);
    if (char* r = ::realpath(whole.c_str(), nullptr)) {
        std::string out = r;
        std::free(r);
        return out;
    }
    std::vector<std::string_view> parts;
    for (const std::string_view p : str_split(whole, '/')) {
        if (p == ".." && !parts.empty()) parts.pop_back();
        else if (!p.empty() && p != "." && p != "..") parts.push_back(p);
    }
    std::string out;
    for (const std::string_view p : parts) out += "/" + std::string(p);
    return out.empty() ? "/" : out;
}

bool def_fits(std::string_view pattern, std::string_view name) {
    size_t n = 0, p = 0, star = std::string_view::npos, from = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == kHole) star = p++, from = n;
        else if (p < pattern.size() && pattern[p] == name[n]) ++n, ++p;
        else if (star != std::string_view::npos) p = star + 1, n = ++from;
        else return false;
    }
    while (p < pattern.size() && pattern[p] == kHole) ++p;
    return p == pattern.size();
}

// ---------------------------------------------------------------- the index

void DefIndex::done() {
    by_name.clear(), by_group.clear(), by_base.clear();
    for (u32 i = 0; i < files.size(); ++i) {
        DefFile& f = files[i];
        u32 line = 0;
        u64 at = 0;
        auto line_of = [&](u64 to) {  // (definitions come in order, or nearly)
            if (to < at) line = 0, at = 0;
            for (; at < to && at < f.text.size(); ++at) line += f.text[at] == '\n';
            return line;
        };
        for (u32 k = 0; k < f.defs.size(); ++k) {
            CompilerDef& d = f.defs[k];
            d.line = line_of(d.start);
            d.last = d.line + static_cast<u32>(std::count(f.text.begin() + static_cast<std::ptrdiff_t>(d.start), f.text.begin() + static_cast<std::ptrdiff_t>(std::max(d.end, d.start)), '\n'));
            const Ref r{i, k};
            if (!d.name.empty()) by_name[d.name].push_back(r);
            if (!d.part && !d.inside.empty()) by_group[d.inside].push_back(r);
            for (const std::string& b : d.bases) by_base[b].push_back(r);
        }
    }
}

const CompilerDef* DefIndex::around(std::string_view path, u32 line) const {
    const CompilerDef* best = nullptr;
    for (const DefFile& f : files) {
        if (f.path != path) continue;
        for (const CompilerDef& d : f.defs)
            if (!d.part && d.line <= line && d.last >= line && (!best || d.start >= best->start)) best = &d;
    }
    return best;
}

DefIndex def_index(const DefFormat& f, const std::string& path, const std::map<std::string, std::string>& open, const std::vector<std::string>& include_dirs, std::stop_token stop) {
    DefIndex x;
    std::set<std::string> seen;
    std::vector<std::string> todo;
    auto want = [&](const std::string& p) {
        if (seen.size() < kMostFiles && seen.insert(p).second) todo.push_back(p);
    };
    const std::string here = parent_of(path);
    want(path);
    for (const FsEntry& e : fs_list(here))
        if (!e.dir && e.name.ends_with(f.ending) && e.name[0] != '.') want(here + "/" + e.name);
    for (const std::string_view a : f.always)
        if (const std::string p = def_real(here + "/" + std::string(a)); fs_kind(p) == 1) want(p);

    // Where an include may be: beside the file, where one was found before,
    // where asked, then in the folders above the file and theirs.
    auto found = [&](const std::string& from, const std::string& name) -> std::string {
        if (name.starts_with('/')) return fs_kind(name) == 1 ? name : std::string();
        if (const std::string p = parent_of(from) + "/" + name; fs_kind(p) == 1) return p;
        for (const std::vector<std::string>* dirs : {&std::as_const(x.include_dirs), &include_dirs})
            for (const std::string& d : *dirs)
                if (const std::string p = d + "/" + name; fs_kind(p) == 1) {
                    if (dirs == &include_dirs) x.include_dirs.push_back(d);
                    return p;
                }
        for (std::string top = parent_of(parent_of(from)); top.size() > 1; top = parent_of(top))
            for (const std::string_view in : f.include_in) {
                const std::string d = in.empty() ? top : top + "/" + std::string(in);
                if (const std::string p = d + "/" + name; fs_kind(p) == 1) return x.include_dirs.push_back(d), p;
            }
        return {};
    };
    for (size_t i = 0; i < todo.size() && !stop.stop_requested(); ++i) {
        DefFile file;
        file.path = todo[i];
        if (const auto it = open.find(file.path); it != open.end()) file.text = it->second;
        else if (!fs_read(file.path, &file.text, kMostText)) continue;
        f.read(&file);
        for (const std::string& inc : file.includes)
            if (const std::string p = found(file.path, inc); !p.empty()) want(def_real(p) == def_real(path) ? path : p);
        x.files.push_back(std::move(file));
    }
    x.done();
    return x;
}

std::vector<DefIndex::Ref> def_find(const DefFormat& f, const DefIndex& x, std::string_view name, bool sure) {
    if (name.empty()) return {};
    std::vector<DefIndex::Ref> out, parts;
    if (const auto it = x.by_name.find(name); it != x.by_name.end())
        for (const DefIndex::Ref r : it->second) (x.at(r).part && x.at(r).kind != "constant" ? parts : out).push_back(r);
    if (!out.empty()) return out;
    if (!parts.empty()) return parts;
    // Not written anywhere: what comes to it. (Of entries that make others,
    // those at the top: a defm, not what is in its multiclass too.)
    std::vector<DefIndex::Ref> may;
    size_t may_known = 0;
    for (u32 i = 0; i < x.files.size(); ++i)
        for (u32 k = 0; k < x.files[i].defs.size(); ++k) {
            const CompilerDef& d = x.files[i].defs[k];
            if (d.part || !d.inside.empty() || d.group || !f.made) continue;
            for (const std::string& n : f.made(x, {i, k}, kMostNames)) {
                if (n == name) {
                    out.push_back({i, k});
                    break;
                }
                if (sure || n.find(kHole) == std::string::npos || !def_fits(n, name)) continue;
                // (the one that says the most of the name)
                const size_t known = n.size() - static_cast<size_t>(std::ranges::count(n, kHole));
                if (known > may_known) may.clear(), may_known = known;
                if (known == may_known && known > 1 && (may.empty() || may.back() != DefIndex::Ref{i, k})) may.push_back({i, k});
            }
        }
    return out.empty() ? may : out;
}

std::string def_word(std::string_view line, size_t col) {
    col = std::min(col, line.size());
    size_t a = col, b = col;
    while (a > 0 && word_char(line[a - 1])) --a;
    while (b < line.size() && word_char(line[b])) ++b;
    return std::string(line.substr(a, b - a));
}

std::string def_title(const CompilerDef& d) { return d.name.empty() ? d.kind + " (line " + std::to_string(d.line + 1) + ")" : d.kind + " " + d.name; }

std::string def_root(const DefIndex& x, const std::string& path) {
    // Who includes whom, by the paths' ends (as def_index found them).
    auto includes = [&](const DefFile& f, const std::string& p) {
        return std::ranges::any_of(f.includes, [&](const std::string& i) { return p.size() > i.size() && p.ends_with(i) && p[p.size() - i.size() - 1] == '/'; });
    };
    std::vector<std::string> above = {path};
    std::string top = path;
    for (size_t i = 0; i < above.size(); ++i) {
        bool any = false;
        for (const DefFile& f : x.files)
            if (includes(f, above[i])) {
                any = true;
                if (std::ranges::find(above, f.path) == above.end()) above.push_back(f.path);
            }
        if (!any && (top == path)) top = above[i];
    }
    for (const std::string& p : above) {
        const std::string_view base = path_base(p);
        if (base.substr(0, base.rfind('.')) == path_base(path_dir(p))) return p;
    }
    return top;
}

// ---------------------------------------------------------------- the generator

std::string def_tool_find(const DefTool& t, const std::vector<std::string>& builds) {
    const char* path = std::getenv("PATH");
    for (const std::string& name : t.names) {
        for (const std::string& b : builds)
            for (const char* in : {"/bin/", "/NATIVE/bin/"})
                if (const std::string p = b + in + name; ::access(p.c_str(), X_OK) == 0) return p;
        if (const std::string p = find_program(name, path); !p.empty()) return p;
        for (int v = 30; v >= 14; --v)
            if (const std::string p = find_program(name + "-" + std::to_string(v), path); !p.empty()) return p;
        for (const char* d : {"/opt/homebrew/opt/llvm/bin/", "/usr/local/opt/llvm/bin/", "/usr/lib/llvm/bin/"})
            if (const std::string p = d + name; ::access(p.c_str(), X_OK) == 0) return p;
    }
    return {};
}

bool def_tool_run(const std::vector<std::string>& argv, const std::string& cwd, DefRecords* into, std::string* why, std::stop_token stop) {
    ProcessSpec spec;
    spec.argv = argv;
    spec.cwd = cwd;
    spec.err = Stdio::kPipe;
    spec.group = true;
    Process p;
    if (!process_start(spec, &p, why)) return false;
    std::string line, said;
    pollfd fds[2] = {{p.out, POLLIN, 0}, {p.err, POLLIN, 0}};
    std::vector<char> buf(1u << 18);
    while ((fds[0].fd >= 0 || fds[1].fd >= 0) && !stop.stop_requested()) {
        if (::poll(fds, 2, 200) <= 0) continue;
        for (int k = 0; k < 2; ++k) {
            if (fds[k].fd < 0 || !fds[k].revents) continue;
            const ssize_t n = ::read(fds[k].fd, buf.data(), buf.size());
            if (n <= 0) {
                fds[k].fd = -1;  // (poll leaves it out)
                continue;
            }
            std::string_view got(buf.data(), static_cast<size_t>(n));
            if (k == 1) {
                if (said.size() < 64u << 10) said += got;
                continue;
            }
            for (size_t nl; (nl = got.find('\n')) != std::string_view::npos; got.remove_prefix(nl + 1)) {
                if (line.empty()) {
                    into->line(got.substr(0, nl));
                } else {
                    line += got.substr(0, nl);
                    into->line(line);
                    line.clear();
                }
            }
            line += got;
        }
    }
    if (stop.stop_requested()) process_kill(p, SIGKILL);
    ::close(p.out);
    ::close(p.err);
    const int code = process_wait(p.pid);
    if (!line.empty()) into->line(line);
    if (code == 0) return true;
    // (Its first error, not the lines of source under it.)
    const size_t error = said.find("error:");
    const size_t from = error == std::string::npos ? 0 : said.rfind('\n', error) == std::string::npos ? 0 : said.rfind('\n', error) + 1;
    *why = std::string(str_trim(std::string_view(said).substr(from, said.find('\n', from) - from)));
    if (why->empty()) *why = "it ended with status " + std::to_string(code);
    return false;
}

// ---------------------------------------------------------------- generated code

std::vector<std::string> def_builds(const DefFormat& f, const std::string& path, const std::vector<std::string>& given) {
    std::vector<std::string> out;
    auto add = [&](const std::string& at) {
        const std::string dir = def_real(at);
        if (std::ranges::none_of(out, [&](const std::string& o) { return dir == o || dir.starts_with(o + "/"); }) && f.build_of(dir, path)) out.push_back(dir);
    };
    for (const std::string& g : given) add(g);
    // Each folder above it, and those in each. In the home folder and above
    // only folders called a build (it is not to be gone through).
    const char* home_var = std::getenv("HOME");
    const std::string home = home_var ? home_var : "";
    const std::string real = def_real(path);
    std::vector<std::string> tops;
    for (const std::string& p : {real, path})  // (a link to it may be beside a build too)
        for (std::string top = parent_of(p); top.size() > 1 && (p == real || path.find("/.") == std::string::npos); top = parent_of(top))
            if (std::ranges::find(tops, top) == tops.end()) tops.push_back(top);
    for (const std::string& top : tops) {
        const bool wide = top == home || (home + "/").starts_with(top + "/");
        if (!wide) add(top);
        for (const FsEntry& e : fs_list(top)) {
            const std::string low = str_lower(e.name);
            if (!e.dir || (wide && low.find("build") == std::string::npos && low.find("obj") == std::string::npos)) continue;
            add(top + "/" + e.name);
            // (build/debug, build/riscv)
            if (low.find("build") != std::string::npos || low.find("obj") != std::string::npos || low == "out")
                for (const FsEntry& in : fs_list(top + "/" + e.name))
                    if (in.dir && in.name[0] != '.' && in.name != "CMakeFiles") add(top + "/" + e.name + "/" + in.name);
        }
    }
    return out;
}

std::vector<std::string> def_generated(const DefFormat& f, const std::string& build, const std::string& path, size_t* own) {
    std::vector<std::string> found, dirs = {build};
    for (size_t i = 0; i < dirs.size() && found.size() < kMostGenerated && i < 100000; ++i)
        for (const FsEntry& e : fs_list(dirs[i])) {
            if (e.name[0] == '.') continue;
            const std::string p = dirs[i] + "/" + e.name;
            if (e.dir) {
                if (e.name != "CMakeFiles" && e.name != "_deps") dirs.push_back(p);
            } else if (format_file(f, e.name)) {
                std::string head;
                if (FILE* in = std::fopen(p.c_str(), "rb")) {
                    char buf[512];
                    head.assign(buf, std::fread(buf, 1, sizeof buf, in));
                    std::fclose(in);
                }
                if (head.find(f.mark) != std::string::npos) found.push_back(p);
            }
        }
    const std::string dir = parent_of(path);
    std::ranges::stable_sort(found, [&](const std::string& a, const std::string& b) { return shared_tail(parent_of(a), dir) > shared_tail(parent_of(b), dir); });
    *own = static_cast<size_t>(std::ranges::count_if(found, [&](const std::string& p) { return shared_tail(parent_of(p), dir) > 0; }));
    return found;
}

const DefFormat* def_generated_by(std::string_view path, std::string_view text) {
    for (const DefFormat* f : def_formats())
        if (format_file(*f, path) && text.substr(0, 512).find(f->mark) != std::string_view::npos) return f;
    return nullptr;
}

GeneratedAsk generated_ask(const DefFormat& f, const DefIndex& x, DefIndex::Ref r) {
    GeneratedAsk ask;
    const CompilerDef& d = x.at(r);
    ask.path = x.files[r.file].path;
    ask.line = d.line, ask.last = d.last;
    if (!f.made) return ask;
    for (std::string& n : f.made(x, r, kMostNames)) {
        // (Only what can stand as one word: "*addsi3_ext" is found by the rest of it.)
        const size_t from = n.find_first_not_of('*');
        if (from == std::string::npos) continue;
        n.erase(0, from);
        if (n.find(kHole) == std::string::npos) ask.names.insert(std::move(n));
        else ask.patterns.push_back(std::move(n));
    }
    return ask;
}

std::string_view generated_name(const DefFormat& f, std::string_view word) {
    std::string_view best = word;
    for (const std::string_view p : f.prefixes)
        if (word.size() > p.size() && word.starts_with(p) && word.size() - p.size() < best.size()) best = word.substr(p.size());
    return best;
}

std::vector<DefPlace> generated_places(const DefFormat& f, std::string_view text) {
    std::vector<DefPlace> out;
    const std::string key = std::string(f.ending) + ":";
    for (size_t at = text.find(key); at != std::string_view::npos; at = text.find(key, at + key.size())) {
        size_t from = at, i = at + key.size();
        while (from > 0 && !std::isspace(static_cast<u8>(text[from - 1])) && !std::string_view("\"'|<>(),;*").contains(text[from - 1])) --from;
        u32 n = 0;
        const size_t digits = i;
        while (i < text.size() && std::isdigit(static_cast<u8>(text[i])) && i < digits + 9) n = n * 10 + static_cast<u32>(text[i++] - '0');
        if (n > 0 && from < at) out.push_back({std::string(text.substr(from, at + f.ending.size() - from)), n - 1, from});
    }
    return out;
}

bool def_same_file(std::string_view written, const std::string& from, const std::string& path) {
    if (path_base(written) != path_base(path)) return false;
    if (written.find('/') == std::string_view::npos) return true;  // (its name is all that is said)
    if (written.starts_with('/')) return written == path || def_real(std::string(written)) == def_real(path);
    while (written.starts_with("../") || written.starts_with("./")) written.remove_prefix(written.find('/') + 1);
    // (From the generated file's folder; or, that being another tree, as far as its folders say: riscv/riscv.md.)
    if (path.ends_with("/" + std::string(written))) return true;
    return !from.empty() ? path_base(path_dir(written)) == path_base(path_dir(path)) : false;
}

void generated_scan(const DefFormat& f, const GeneratedAsk& ask, const std::string& path, std::string_view text, size_t most, std::vector<GeneratedHit>* out) {
    // The lines the generator says are the definition's.
    std::vector<size_t> placed;
    for (const DefPlace& p : generated_places(f, text))
        if (p.line >= ask.line && p.line <= ask.last && def_same_file(p.path, path, ask.path)) placed.push_back(p.at);
    size_t next = 0, hits = 0;
    // (Quick to say no: the lengths and first letters the names have.)
    size_t shortest = ~size_t{0}, longest = 0;
    for (const std::string& n : ask.names) shortest = std::min(shortest, n.size()), longest = std::max(longest, n.size());
    size_t prefix = 0;
    for (const std::string_view p : f.prefixes) prefix = std::max(prefix, p.size());
    auto named = [&](std::string_view w) {
        for (const std::string_view p : f.prefixes) {
            if (w.size() <= p.size() || !w.starts_with(p)) continue;
            const std::string_view n = w.substr(p.size());
            if (n.size() >= shortest && n.size() <= longest && ask.names.contains(n)) return true;
            for (const std::string& pat : ask.patterns)
                if (def_fits(pat, n)) return true;
        }
        return false;
    };
    // (A place written above what it is of, "/* riscv.md:698 */": shown is what is under it.)
    u32 line = 0, under = 0;
    size_t above = std::string::npos;
    for (size_t at = 0; at < text.size() && hits < most; ++line) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        const bool here = next < placed.size() && placed[next] < nl;
        size_t col = here ? placed[next] - at : std::string_view::npos, len = 0;
        while (next < placed.size() && placed[next] < nl) ++next;
        for (size_t i = 0; i < l.size();) {
            if (!word_char(l[i])) {
                ++i;
                continue;
            }
            size_t e = i;
            while (e < l.size() && word_char(l[e])) ++e;
            const std::string_view w = l.substr(i, e - i);
            if (((w.size() >= shortest && w.size() <= longest + prefix) || !ask.patterns.empty()) && named(w) &&
                std::ranges::none_of(f.not_after, [&](std::string_view n) { return l.substr(0, i).ends_with(n); })) {
                col = i, len = w.size();
                break;
            }
            i = e;
        }
        if (col != std::string_view::npos) {
            std::string_view shown = str_trim(l);
            GeneratedHit h{path, line, static_cast<u32>(col), static_cast<u32>(len), std::string(shown.substr(0, 200)), here};
            if (above != std::string::npos && line <= under && len) h.placed = true, (*out)[above] = std::move(h), above = std::string::npos;
            else out->push_back(std::move(h)), ++hits, above = std::string::npos;
            if (f.place_above && here && !len) above = out->size() - 1, under = line + 4;
        } else if (above != std::string::npos && line <= under && (*out)[above].len == 0 && l.find_first_of("(\"") != std::string_view::npos) {
            (*out)[above].text += "  " + std::string(str_trim(l).substr(0, 120));  // (it has no name of the definition's: its first words)
            above = std::string::npos;
        }
        at = nl + 1;
    }
}

}  // namespace blit
