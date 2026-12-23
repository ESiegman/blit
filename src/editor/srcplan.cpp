// What a build reads, as the file that says so has it: a file list, or a
// tool's build script (srcgraph.hpp).
#include <algorithm>
#include <cctype>

#include "filelist.hpp"
#include "srcgraph.hpp"
#include "tclread.hpp"

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

// A command that reads files, or says how they are read: a row each. `name`
// may be two words ("prj_src add"). What its words after the options are:
struct Command {
    std::string_view name;
    enum Does : u8 { kSources, kConstraints, kByName, kDirs, kDefines, kTop, kScript, kSkip } does;  // kByName: each file's name says which it is
    std::string_view when = {};  // and a word it must have ("SYSTEMVERILOG_FILE")
    bool by_name = false;        // the tool finds an include by its name among the files read
};
constexpr Command kCommands[] = {
    // Vivado
    {"read_verilog", Command::kSources, {}, true},
    {"read_vhdl", Command::kSources, {}, true},
    {"read_xdc", Command::kConstraints},
    {"add_files", Command::kByName, {}, true},
    {"import_files", Command::kByName, {}, true},
    {"set_property include_dirs", Command::kDirs},
    {"set_property verilog_define", Command::kDefines},
    {"set_property top", Command::kTop},
    {"synth_design", Command::kSkip},  // (its options: -top, -include_dirs, -verilog_define)
    // Quartus: set_global_assignment -name KIND VALUE
    {"set_global_assignment", Command::kSources, "VERILOG_FILE"},
    {"set_global_assignment", Command::kSources, "SYSTEMVERILOG_FILE"},
    {"set_global_assignment", Command::kSources, "VHDL_FILE"},
    {"set_global_assignment", Command::kConstraints, "SDC_FILE"},
    {"set_global_assignment", Command::kDirs, "SEARCH_PATH"},
    {"set_global_assignment", Command::kDefines, "VERILOG_MACRO"},
    {"set_global_assignment", Command::kTop, "TOP_LEVEL_ENTITY"},
    // Lattice's Radiant and Diamond
    {"prj_add_source", Command::kByName},
    {"prj_src add", Command::kByName},
    {"prj_set_impl_opt", Command::kTop, "top"},
    // yosys
    {"read", Command::kSources},
    {"read_systemverilog", Command::kSources},
    {"ghdl", Command::kSources},
    {"synth", Command::kSkip},
    {"synth_*", Command::kSkip},
    {"prep", Command::kSkip},
    {"hierarchy", Command::kSkip},
    // Design Compiler and those like it
    {"analyze", Command::kSources},
    {"read_sdc", Command::kConstraints},
    // Any
    {"source", Command::kScript},
};
// Options that take the next word.
constexpr std::string_view kTakesValue[] = {"-library", "-lib", "-work", "-fileset", "-format", "-f", "-vh_library", "-exp", "-impl", "-simulate_type", "-e", "-part", "-mode", "-flatten_hierarchy",
                                            "-section_id", "-ref", "-cell", "-cells", "-of_objects", "-scan_for_includes", "-std", "-fsm_extraction", "-directive", "-generic", "-param", "-chparam"};

bool constraint_name(std::string_view p) {
    const std::string l = lower(p.substr(p.rfind('/') + 1));
    return std::ranges::any_of(std::initializer_list<std::string_view>{".xdc", ".sdc", ".lpf", ".pdc", ".fdc", ".ldc", ".pcf", ".cst"}, [&](std::string_view e) { return l.ends_with(e); });
}
bool source_name(std::string_view p) {
    const std::string l = lower(p.substr(p.rfind('/') + 1));
    return std::ranges::any_of(std::initializer_list<std::string_view>{".v", ".sv", ".vh", ".svh", ".vhd", ".vhdl", ".verilog"}, [&](std::string_view e) { return l.ends_with(e); });
}

// "a/./b/../c" as "a/c", from `base` where it is not absolute.
std::string whole(std::string_view p, const std::string& base) {
    const std::string at = p.starts_with('/') || p.find("://") != std::string_view::npos ? std::string(p) : base + "/" + std::string(p);
    std::string head;
    size_t from = 0;
    if (const size_t scheme = at.find("://"); scheme != std::string::npos) from = std::min(at.find('/', scheme + 3), at.size()), head = at.substr(0, from);
    std::vector<std::string_view> parts;
    for (size_t i = from; i <= at.size();) {
        const size_t slash = std::min(at.find('/', i), at.size());
        const std::string_view part = std::string_view(at).substr(i, slash - i);
        i = slash + 1;
        if (part.empty() || part == ".") continue;
        if (part == ".." && !parts.empty()) parts.pop_back();
        else if (part != "..") parts.push_back(part);
    }
    for (const std::string_view x : parts) head += "/" + std::string(x);
    return head.empty() ? "/" : head;
}

std::string folder(const std::string& p) {
    const size_t slash = p.rfind('/');
    return slash == std::string::npos ? "." : slash == 0 ? "/" : p.substr(0, slash);
}

bool matches(std::string_view p, std::string_view n) {  // * and ?
    size_t i = 0, k = 0, star = std::string_view::npos, mark = 0;
    while (k < n.size()) {
        if (i < p.size() && (p[i] == '?' || p[i] == n[k])) ++i, ++k;
        else if (i < p.size() && p[i] == '*') star = i++, mark = k;
        else if (star != std::string_view::npos) i = star + 1, k = ++mark;
        else return false;
    }
    while (i < p.size() && p[i] == '*') ++i;
    return i == p.size();
}

void add_define(SrcPlan* plan, const std::string& d, const std::string& from, u32 line) {
    const size_t eq = d.find('=');
    SrcDefine x{d.substr(0, eq), eq == std::string::npos ? std::string() : d.substr(eq + 1), from, line};
    x.name = x.name.substr(0, x.name.find('('));
    if (!x.name.empty()) plan->defines.push_back(std::move(x));
}

struct Script {
    const SrcIo& io;
    SrcPlan plan{};
    std::vector<std::string> open{};  // the scripts being read, one from another

    void file(const std::string& name, SrcRead::Kind kind, const std::string& from, const TclRan& c) {
        SrcRead r{kind, whole(name, plan.run_dir), from, c.line, 0, true, c.maybe};
        const int is = io.kind ? io.kind(r.path) : 1;
        if (is == 2) {  // (add_files on a folder: what is in it)
            std::vector<std::string> in = io.names ? io.names(r.path) : std::vector<std::string>();
            std::ranges::sort(in);
            for (const std::string& n : in)
                if (source_name(n) || constraint_name(n)) {
                    SrcRead f = r;
                    f.path = whole(n, r.path), f.kind = constraint_name(n) ? SrcRead::kConstraint : SrcRead::kSource;
                    plan.reads.push_back(std::move(f));
                }
            return;
        }
        r.there = is == 1;
        plan.reads.push_back(std::move(r));
    }

    void run(const std::string& path, std::string_view text) {
        if (open.size() > 12 || std::ranges::find(open, path) != open.end()) return;
        open.push_back(path);
        TclIo t;
        t.script = path;
        t.env = io.env;
        t.glob = [&](const std::string& pattern) {
            // (* and ? in the last part alone; {a,b} and [ab] are not worked out)
            const std::string p = whole(pattern, plan.run_dir);
            const std::string dir = folder(p), last = p.substr(p.rfind('/') + 1);
            std::vector<std::string> out;
            if (io.names)
                for (const std::string& n : io.names(dir))
                    if (matches(last, n)) out.push_back(whole(n, dir));
            std::ranges::sort(out);
            return out;
        };
        for (const TclRan& c : tcl_run(text, t)) command(path, c);
        open.pop_back();
    }

    void command(const std::string& path, const TclRan& c) {
        const std::vector<std::string>& w = c.words;
        const Command* is = nullptr;
        size_t from = 1;
        for (const Command& k : kCommands) {
            const size_t space = k.name.find(' ');
            if (k.name.ends_with('*') ? !w[0].starts_with(k.name.substr(0, k.name.size() - 1)) : w[0] != k.name.substr(0, space)) continue;
            if (space != std::string_view::npos && (w.size() < 2 || lower(w[1]) != k.name.substr(space + 1))) continue;
            if (!k.when.empty() && std::ranges::find(w, k.when) == w.end()) continue;
            is = &k, from = space == std::string_view::npos ? 1 : 2;
            break;
        }
        if (!is) return;
        plan.by_name |= is->by_name && !path.ends_with(".ys");  // (yosys has a read_verilog too)
        // Its options that say how the files are read, whichever command they are on; the words left.
        std::vector<std::string> plain;
        for (size_t k = from; k < w.size(); ++k) {
            const std::string& o = w[k];
            if (!is->when.empty()) {  // (-name KIND VALUE)
                if (o == is->when) {
                    if (k + 1 < w.size()) plain.push_back(w[k + 1]);
                    break;
                }
                continue;
            }
            if (!o.starts_with('-') || o.size() < 2) {
                plain.push_back(o);
                continue;
            }
            const bool more = k + 1 < w.size();
            if ((o == "-top" || o == "-e") && more) plan.top = w[++k];
            else if ((o == "-include_dirs" || o == "-I") && more) dirs(w[++k]);
            else if (o.starts_with("-I")) dirs(o.substr(2));
            else if ((o == "-verilog_define" || o == "-define" || o == "-D") && more)
                for (const std::string& d : tcl_words(w[++k])) add_define(&plan, d, path, c.line);
            else if (o.starts_with("-D")) add_define(&plan, o.substr(2), path, c.line);
            else if (std::ranges::find(kTakesValue, o) != std::end(kTakesValue) && more) ++k;
        }
        if (is->does == Command::kSkip) return;
        // (Words blit could not work out: said, not guessed.)
        auto told = [&](const std::string& s) { return s.find_first_of("$[") == std::string::npos; };
        std::string all;
        for (const std::string& p : plain) all += (all.empty() ? "" : " ") + p;
        if (!c.known && !told(all)) {
            plan.not_told.push_back({c.line, w[0] + " " + all});
            if (is->does != Command::kSources && is->does != Command::kConstraints && is->does != Command::kByName) return;
        }
        auto each = [&](const std::function<void(const std::string&)>& f) {
            for (const std::string& p : plain)
                for (const std::string& x : tcl_words(p))
                    if (told(x)) f(tcl_unescaped(x));
        };
        switch (is->does) {
            case Command::kSources: each([&](const std::string& f) {
                if (source_name(f)) file(f, SrcRead::kSource, path, c);
            }); break;
            case Command::kConstraints: each([&](const std::string& f) { file(f, SrcRead::kConstraint, path, c); }); break;
            case Command::kByName: each([&](const std::string& f) {
                const std::string p = whole(f, plan.run_dir);
                if (constraint_name(f)) file(f, SrcRead::kConstraint, path, c);
                else if (source_name(f) || (io.kind && io.kind(p) == 2)) file(f, SrcRead::kSource, path, c);
            }); break;
            case Command::kDirs: if (!plain.empty()) dirs(plain[0]); break;
            case Command::kDefines:
                if (!plain.empty())
                    for (const std::string& d : tcl_words(plain[0])) add_define(&plan, d, path, c.line);
                break;
            case Command::kTop: if (!plain.empty()) plan.top = plain[0]; break;
            case Command::kScript: each([&](const std::string& f) {
                std::string text;
                const std::string p = whole(f, plan.run_dir);
                if (io.read && io.read(p, &text)) run(p, text);
            }); break;
            case Command::kSkip: break;
        }
    }

    void dirs(const std::string& list) {
        for (const std::string& d : tcl_words(list))
            if (d.find_first_of("$[") == std::string::npos)
                if (const std::string p = whole(d, plan.run_dir); std::ranges::find(plan.incdirs, p) == plan.incdirs.end()) plan.incdirs.push_back(p);
    }
};

}  // namespace

bool src_script_name(std::string_view path) { return path.ends_with(".tcl") || path.ends_with(".ys") || path.ends_with(".qsf"); }

SrcPlan src_plan_script(const std::string& path, std::string_view text, const SrcIo& io) {
    // The paths in it are from where it is run: its own folder, one above it
    // where that is where its files are (scripts/build.tcl, run as
    // `vivado -source scripts/build.tcl`), or a build folder a Makefile made
    // in its own (../rtl/top.v), there or not.
    SrcPlan best;
    size_t most = 0;
    const std::string own = folder(path);
    std::vector<std::string> dirs = {own};
    for (std::string up = own; dirs.size() < 3 && up.size() > 1;) dirs.push_back(up = folder(up));
    dirs.push_back(own + "/build");
    for (const std::string& dir : dirs) {
        if (dir.empty()) continue;
        Script s{io};
        s.plan.name = path.substr(path.rfind('/') + 1), s.plan.script = path, s.plan.run_dir = dir;
        s.plan.reads.push_back({SrcRead::kList, path, {}, 0, 0, true, false});
        s.run(path, text);
        size_t there = 1, files = 0;
        for (const SrcRead& r : s.plan.reads) there += r.kind != SrcRead::kList && r.there, files += r.kind == SrcRead::kSource;
        const bool all = there == s.plan.reads.size();
        if (!files) s.plan.reads.clear();
        if (!most || there > most) best = std::move(s.plan), most = there;
        if (all || !files) break;
    }
    return best;
}

SrcPlan src_plan_list(const FileList& fl, const std::string& list, const std::string& run_dir) {
    SrcPlan p;
    p.name = list.substr(list.rfind('/') + 1), p.script = list, p.run_dir = run_dir, p.top = fl.top;
    p.incdirs = fl.incdirs, p.libdirs = fl.libdirs;
    for (const FileListRead& r : fl.reads) switch (r.kind) {
            case FileListRead::kList: p.reads.push_back({SrcRead::kList, r.what, r.list, r.line, r.col, r.there, false}); break;
            case FileListRead::kFile:
            case FileListRead::kLibFile: p.reads.push_back({constraint_name(r.what) ? SrcRead::kConstraint : SrcRead::kSource, r.what, r.list, r.line, r.col, r.there, false}); break;
            case FileListRead::kDefine: add_define(&p, r.what, r.list, r.line); break;
            case FileListRead::kLibDir:
            case FileListRead::kIncDir: break;
        }
    return p;
}

SrcPlan src_plan_files(const std::vector<std::string>& files) {
    SrcPlan p;
    for (const std::string& f : files) p.reads.push_back({SrcRead::kSource, f, {}, 0, 0, true, false});
    if (!files.empty()) p.run_dir = folder(files[0]);
    return p;
}

}  // namespace blit
