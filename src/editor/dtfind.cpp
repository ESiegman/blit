#include "dtfind.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>

#include "fsio.hpp"
#include "process.hpp"
#include "strutil.hpp"
#include "zephyrproj.hpp"

namespace blit {

namespace {

bool overlay_name(std::string_view p) { return p.ends_with(".overlay") || p.ends_with(".dtso") || p.ends_with("-overlay.dts"); }
bool plugin(const std::string& path) {
    std::string text;
    return overlay_name(path) || (fs_read(path, &text, 1u << 16) && text.contains("/plugin/;"));
}
std::string stem(std::string_view path) {
    const std::string_view n = path_base(path);
    return std::string(n.substr(0, n.rfind('.')));
}
std::string under(const std::string& path, const std::string& root) { return !root.empty() && path.starts_with(root + "/") ? path.substr(root.size() + 1) : path; }
void keep(std::vector<std::string>* v, const std::string& s) {
    if (!s.empty() && std::ranges::find(*v, s) == v->end()) v->push_back(s);
}

// ---------------------------------------------------------------- Zephyr's builds

struct Build {
    std::string dir, image;  // image: "" the only one, else its name (mcuboot)
    ZephyrCache cache;
};

void builds_under(const std::string& dir, int depth, std::vector<Build>* out, std::stop_token stop) {
    static constexpr std::string_view kNot[] = {"zephyr", "modules", "bootloader", "tools", "node_modules", "twister-out"};
    if (stop.stop_requested() || out->size() >= 32) return;
    std::string text;
    if (fs_kind(dir + "/CMakeCache.txt") == 1 && fs_read(dir + "/CMakeCache.txt", &text, 8u << 20)) {
        const ZephyrCache cache = zephyr_cache(text);
        if (cache.base.empty()) return;
        std::vector<std::pair<std::string, std::string>> images;
        if (cache.sysbuild && fs_read(dir + "/domains.yaml", &text, 1u << 20)) {
            const ZephyrDomains d = zephyr_domains(text);
            images = d.images;
            std::ranges::stable_partition(images, [&](const auto& i) { return i.first == d.first; });
        }
        if (images.empty()) return out->push_back({dir, "", cache});
        for (const auto& [name, at] : images)
            if (fs_read(at + "/CMakeCache.txt", &text, 8u << 20)) out->push_back({at, images.size() > 1 ? name : "", zephyr_cache(text)});
        return;
    }
    if (depth <= 0) return;
    for (const FsEntry& e : fs_list(dir))
        if (e.dir && !e.name.starts_with('.') && std::ranges::find(kNot, e.name) == std::end(kNot)) builds_under(dir + "/" + e.name, depth - 1, out, stop);
}

void find_zephyr(const DtAsk& ask, std::stop_token stop, std::vector<DtSource>* out) {
    if (ask.root.empty()) return;
    std::vector<Build> builds;
    builds_under(ask.root, 3, &builds, stop);
    for (const Build& b : builds) {
        DtSource s;
        s.kind = "Zephyr build";
        s.name = b.cache.board + (b.image.empty() ? "" : ", " + b.image) + " (" + under(b.dir, ask.root) + ")";
        s.preprocessor = b.cache.preprocessor, s.flags = b.cache.dts_flags, s.system = b.cache.base;
        if (fs_kind(b.dir + "/zephyr/zephyr.dts.pre") == 1) s.made = b.dir + "/zephyr/zephyr.dts.pre";
        std::string text;
        ZephyrTree t;
        if (fs_read(b.dir + "/build_info.yml", &text, 1u << 20)) t = zephyr_tree(text);
        s.files = t.files, s.includes = t.includes;
        if (!b.cache.app.empty()) s.app_overlay = t.own.empty() ? b.cache.app + "/app.overlay" : t.own.back();
        if (s.files.empty() && s.made.empty()) continue;
        if (!s.files.empty() && t.own.empty() && !b.cache.app.empty()) {
            // An overlay written since: the build takes it when it is next configured (Zephyr's rules: the board's, else app.overlay).
            std::string board = b.cache.board;
            std::ranges::replace(board, '/', '_');
            for (const std::string& o : {b.cache.app + "/boards/" + board + ".overlay", b.cache.app + "/" + board + ".overlay", b.cache.app + "/app.overlay"}) {
                if (fs_kind(o) != 1) continue;
                keep(&s.files, o), s.app_overlay = o;
                s.notes.push_back(std::string(path_base(o)) + " is new: the next build takes it in");
                break;
            }
        }
        const bool mine = !b.cache.app.empty() && ask.front.starts_with(b.cache.app + "/");
        if (!s.files.empty() && mine && overlay_name(ask.front) && std::ranges::find(s.files, ask.front) == s.files.end()) {
            s.files.push_back(ask.front);
            s.notes.push_back(std::string(path_base(ask.front)) + " is laid over it here: the build has it not");
        }
        // (The one whose application the file in front is of comes first.)
        if (mine && b.image.empty()) out->insert(out->begin(), std::move(s));
        else out->push_back(std::move(s));
    }
}

// ---------------------------------------------------------------- a tree's sources

// The folders a tree of sources keeps its shared files in, looked for in each folder above a board's.
constexpr std::string_view kIncludes[] = {
    "scripts/dtc/include-prefixes",  // the Linux kernel's, and U-Boot's
    "dts/upstream/include", "dts/upstream/src/arm64", "dts/upstream/src/arm", "dts/upstream/src/riscv",  // U-Boot's
    "dts/common",                    // Zephyr's
};

void find_sources(const DtAsk& ask, std::stop_token, std::vector<DtSource>* out) {
    const std::string& f = ask.front;
    if (f.ends_with(".dts") || f.ends_with(".dtso") || (f.ends_with(".overlay") && out->empty())) {
        DtSource s = dt_source_of(f);
        if (s.overlay && !out->empty()) return;  // (laid over a build's)
        out->insert(out->begin(), std::move(s));
        return;
    }
    // A shared file in front: the boards that include it. Else the folder's own boards.
    const std::string leaf(path_base(f));
    const bool shared = f.ends_with(".dtsi");
    if (!out->empty() && !shared) return;
    const std::string in = shared ? parent_of(f) : ask.root;
    if (in.empty()) return;
    for (const std::string& p : files_under(in, {".dts"}, shared ? 0 : 4, 300)) {
        std::string text;
        if (shared && (!fs_read(p, &text, 1u << 20) || !text.contains(leaf))) continue;
        if (DtSource s = dt_source_of(p); !s.overlay && p.find("/zephyr/zephyr.dts") == std::string::npos) s.name = under(p, ask.root), out->push_back(std::move(s));
    }
}

void find_compiled(const DtAsk& ask, std::stop_token, std::vector<DtSource>* out) {
    if (!ask.front.ends_with(".dtb") && !ask.front.ends_with(".dtbo")) return;
    out->insert(out->begin(), {.name = std::string(path_base(ask.front)), .kind = "compiled tree", .files = {ask.front}, .blob = true});
}

// A file as the preprocessor names it, over the folders it went through
// (a/../b, the kernel's include-prefixes, which are links): its own path,
// in the words the board's is in.
std::string own_path(const std::string& path, const std::string& board) {
    namespace fs = std::filesystem;
    const std::string p = fs::path(path).lexically_normal().string();
    std::string same = parent_of(board);
    while (same.size() > 1 && !p.starts_with(same + "/")) same = parent_of(same);
    std::error_code e;
    const std::string real = fs::canonical(p, e).string();
    if (e || real.empty()) return p;
    if (same.size() < 2) return real;
    const std::string there = fs::canonical(same, e).string();
    return !e && real.starts_with(there + "/") ? same + real.substr(there.size()) : real;
}

struct DtFinder {
    std::string_view name;
    void (*find)(const DtAsk&, std::stop_token, std::vector<DtSource>*);
};
constexpr DtFinder kFinders[] = {
    {"a Zephyr build folder", find_zephyr},
    {"a board's .dts", find_sources},
    {"a compiled .dtb", find_compiled},
};

}  // namespace

DtSource dt_source_of(const std::string& file) {
    DtSource s;
    s.name = std::string(path_base(file)), s.kind = "source";
    s.files = {file};
    s.overlay = plugin(file);
    for (std::string dir = parent_of(file); dir.size() > 1; dir = parent_of(dir)) {
        for (const std::string_view i : kIncludes)
            if (const std::string at = dir + "/" + std::string(i); fs_kind(at) == 2) keep(&s.includes, at);
        if (fs_kind(dir + "/include/dt-bindings") == 2) keep(&s.includes, dir + "/include");
        if (fs_kind(dir + "/dts/common") == 2 && fs_kind(dir + "/include/zephyr") == 2) {  // (a board of Zephyr's, with no build)
            keep(&s.includes, dir + "/include"), keep(&s.includes, dir + "/include/zephyr"), keep(&s.includes, dir + "/dts");
            for (const FsEntry& e : fs_list(dir + "/dts"))
                if (e.dir && e.name != "bindings") keep(&s.includes, dir + "/dts/" + e.name);
        }
        if (dir == parent_of(dir)) break;
    }
    return s;
}

std::vector<DtSource> dt_sources(const DtAsk& ask, std::stop_token stop, std::string* why) {
    std::vector<DtSource> out;
    for (const DtFinder& f : kFinders) f.find(ask, stop, &out);
    if (out.empty()) {
        *why = "No devicetree here: ";
        size_t n = 0;
        for (const DtFinder& f : kFinders) *why += (n++ ? n == std::size(kFinders) ? " and " : ", " : "") + std::string(f.name);
        *why += " are looked for";
        if (ask.front.ends_with(".overlay")) *why = "An overlay needs its board: build the application once, or open the board's .dts";
    }
    return out;
}

std::vector<std::string> dt_boards_for(const std::string& overlay, const std::string& root) {
    std::vector<std::string> out;
    const std::string dir = parent_of(overlay);
    std::vector<std::string> all = files_under(dir, {".dts"}, 0, 2000);
    if (all.empty() && !root.empty()) all = files_under(root, {".dts"}, 5, 2000);
    const std::string name = stem(overlay);
    const auto like = [&](const std::string& p) {
        const std::string s = stem(p);
        size_t n = 0;
        while (n < s.size() && n < name.size() && s[n] == name[n]) ++n;
        return n + (n == s.size() ? 1000 : 0);  // (all of the board's name)
    };
    for (std::string& p : all)
        if (!p.contains("/zephyr/zephyr.dts") && !plugin(p)) out.push_back(std::move(p));
    std::ranges::stable_sort(out, [&](const std::string& a, const std::string& b) { return like(a) > like(b); });
    return out;
}

std::vector<std::string> dt_overlays_near(const DtSource& s, const std::string& root) {
    std::vector<std::string> out;
    if (!s.files.empty())
        for (std::string& p : files_under(parent_of(s.files.front()), {".dtso", ".overlay", ".dts"}, 1, 2000))
            if (plugin(p)) out.push_back(std::move(p));
    if (!root.empty())
        for (const std::string& p : files_under(root, {".dtso", ".overlay"}, 4, 500)) keep(&out, p);
    return out;
}

std::vector<std::string> dt_preprocess(const DtSource& s, const std::string& cc) {
    // As Zephyr and the kernel have it: no headers of the machine's, no names the compiler defines itself.
    std::vector<std::string> a = {cc, "-E", "-x", "assembler-with-cpp", "-nostdinc", "-undef", "-D__DTS__"};
    a.insert(a.end(), s.flags.begin(), s.flags.end());
    for (const std::string& i : s.includes) a.insert(a.end(), {"-isystem", i});
    for (const std::string& f : s.files) a.insert(a.end(), {"-include", f});
    a.push_back("/dev/null");
    return a;
}

std::vector<DtSaid> dt_preprocess_said(std::string_view err) {
    std::vector<DtSaid> out;
    for (const std::string_view l : str_split(err, '\n')) {
        const size_t e = l.find("error: ");
        if (e == std::string_view::npos || out.size() >= 50) continue;
        DtSaid d;
        d.message = std::string(str_trim(l.substr(e + 7)));
        // file:line:column: (fatal) error:
        std::string_view at = l.substr(0, e);
        const size_t first = at.find(':', 1);
        if (first != std::string_view::npos && first + 1 < at.size() && std::isdigit(static_cast<unsigned char>(at[first + 1]))) {
            d.file = std::string(at.substr(0, first));
            for (size_t i = first + 1; i < at.size() && std::isdigit(static_cast<unsigned char>(at[i])); ++i) d.line = d.line * 10 + static_cast<u32>(at[i] - '0');
        }
        out.push_back(std::move(d));
    }
    return out;
}

DtLoaded dt_load(const DtSource& s, std::stop_token stop) {
    DtLoaded out;
    out.notes = s.notes;
    std::string text;
    if (s.files.empty() && s.made.empty()) return out.why = "it has no sources", out;
    if (s.blob) {
        out.ok = fs_read(s.files.front(), &text, 64u << 20) && dt_read_blob(text, &out.tree, &out.why);
        if (!out.ok && out.why.empty()) out.why = "cannot read " + s.files.front();
        return out;
    }
    std::vector<DtSaid> said;
    if (!s.files.empty()) {
        std::vector<std::string> ccs;
        if (s.preprocessor.starts_with('/') && fs_kind(s.preprocessor) == 1) ccs.push_back(s.preprocessor);
        for (const char* const c : {"cc", "gcc", "clang"}) ccs.emplace_back(c);
        int code = kProcessFailed;
        std::string err;
        for (const std::string& cc : ccs) {
            text.clear(), err.clear();
            ProcessSpec p;
            p.argv = dt_preprocess(s, cc), p.cwd = parent_of(s.files.front()), p.err = Stdio::kPipe, p.group = true;
            code = process_run(p, &text, 60'000, stop, {}, &err);
            if (code != kProcessFailed && code != 127) break;
        }
        if (stop.stop_requested()) return out.why = "stopped", out;
        if (code == kProcessFailed || code == 127) {
            out.missing = "cc";
            if (s.made.empty()) return out.why = "a devicetree's #includes are read with a C compiler's preprocessor", out;
            out.notes.push_back("As it was last built: reading its sources anew takes a C compiler, and none is here");
            text.clear();
        } else if (code) {
            said = dt_preprocess_said(err);
            if (said.empty()) said.push_back({s.files.front(), std::string(str_trim(std::string_view(err).substr(0, 300))), 1});
            if (text.empty() || (!s.made.empty() && said.front().message.contains("No such file"))) {
                if (s.made.empty()) out.why = said.front().message;
                else out.notes.push_back("As it was last built: " + said.front().message);
                text.clear();
            }
        }
    }
    if (text.empty() && !s.made.empty()) {
        if (!fs_read(s.made, &text, 64u << 20)) return out.why = "cannot read " + s.made, out;
        if (s.files.empty()) out.notes.push_back("As it was last built (the build says no sources: Zephyr 4.0 and later do)");
    }
    if (!text.empty() || out.why.empty()) {
        DtRead how{s.files.empty() ? s.made : s.files.front(), [](const std::string& path, std::string* t) { return fs_read(path, t, 16u << 20); }};
        out.tree = dt_read(text, how);
        how.board_only = true;
        if (out.tree.layers.size() > 1) out.board = dt_read(text, how);
        for (DtTree* const t : {&out.tree, &out.board})
            for (std::vector<std::string>* const names : {&t->files, &t->layers})
                for (std::string& f : *names) f = own_path(f, s.files.empty() ? s.made : s.files.front());
        out.ok = true;
    }
    std::vector<DtProblem> errors;
    for (DtSaid& d : said) {
        DtPlace at;
        if (!d.file.empty()) {
            if (!s.files.empty()) d.file = own_path(d.file, s.files.front());
            const auto it = std::ranges::find(out.tree.files, d.file);
            at.file = static_cast<int>(it - out.tree.files.begin()), at.line = d.line;
            if (it == out.tree.files.end()) out.tree.files.push_back(d.file);
        }
        errors.push_back({std::move(d.message), at});
    }
    // (What is wrong with the tree then only follows from them.)
    if (!errors.empty()) out.tree.problems = std::move(errors);
    return out;
}

}  // namespace blit
