#include "simbuild.hpp"

#include <algorithm>
#include <set>

#include "compat.hpp"  // (BLIT_HAS_EMBED)
#include "shell.hpp"
#include "svpre.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr char kSource[] = {
#embed "simdbg/blit_simdbg.c" suffix(, )
    0};
#else
constexpr char kSource[] = {
#include "embed/blit_simdbg.c.inc"
    0};
#endif

std::string word(std::string_view w) { return sh_word(w, "+=,@%"); }
std::string words(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& w : v) out += " " + word(w);
    return out;
}

std::vector<std::string> listed(std::string_view s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const size_t e = std::min(s.find(' ', i), s.size());
        if (e > i) out.emplace_back(s.substr(i, e - i));
        i = e + 1;
    }
    return out;
}

std::string_view leaf(std::string_view path) { return path.substr(path.rfind('/') + 1); }

bool ends(const std::string& path, std::initializer_list<std::string_view> with) {
    return std::ranges::any_of(with, [&](std::string_view e) {
        return path.size() > e.size() && std::ranges::equal(std::string_view(path).substr(path.size() - e.size()), e, [](char a, char b) { return (a >= 'A' && a <= 'Z' ? a + 32 : a) == b; });
    });
}
bool is_vhdl(const std::string& path) { return ends(path, {".vhd", ".vhdl"}); }

// The dump a source names itself: $dumpfile("NAME").
bool dumps(std::string_view text, std::string* name) {
    const size_t at = text.find("$dumpfile");
    if (at == std::string_view::npos) return false;
    const size_t a = text.find_first_not_of(" \t(", at + 9);
    if (a != std::string_view::npos && text[a] == '"') *name = text.substr(a + 1, text.find('"', a + 1) - a - 1);
    return true;
}

// The one module nothing instances, the design's top when nothing names it.
std::string top_of(const ProbeDesign& d) {
    std::set<std::string> used;
    for (const ProbeModule& m : d.modules)
        for (const ProbeModule::Instance& i : m.instances) used.insert(i.type);
    std::string top;
    for (const ProbeModule& m : d.modules)
        if (!used.contains(m.name)) top = m.name;  // (the last: a testbench comes after what it tests)
    return top;
}

}  // namespace

std::string_view sim_debug_source() { return {kSource, sizeof kSource - 1}; }

bool sim_debug_build(const SimDebugAsk& ask, const FileListIo& io, SimDebugBuild* out, std::string* why) {
    *out = {};
    SimConfig c = ask.config;
    const SimStopper* s = sim_stopper(c, why);
    if (!s) return false;
    out->way = s->way;
    FileList fl = sim_config_list(c, ask.root, io);
    if (fl.files.empty()) return *why = c.name + " has no sources", false;
    const FileList own = fl;
    const std::string& dir = ask.dir;
    const std::string flat = dir + "/files.f";
    out->top = c.top.empty() ? fl.top : c.top;
    const bool waves = c.waves;
    auto in_bin = [&](std::string line) { return c.bin.empty() ? line : "PATH=" + word(c.bin) + ":\"$PATH\"; export PATH; " + line; };

    if (s->way == SimWay::kGhdl) {
        std::vector<ProbeText> texts;
        for (const std::string& f : fl.files)
            if (std::string t; is_vhdl(f) && io.read(f, &t)) texts.push_back({f, std::move(t)});
        if (texts.empty()) return *why = c.name + " has no VHDL source, all that GHDL reads", false;
        vhdl_probe(texts, &out->design);
        if (out->top.empty()) out->top = top_of(out->design);
        for (char& ch : out->top) ch = static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch);
        c.top = out->top;
        out->files.emplace_back(flat, sim_flat_list(fl));
        out->compile = in_bin(sim_compile_line(c, fl, flat, dir));
        const std::string as = "ghdl -r --std=08 --workdir=" + word(dir) + words(c.options);
        out->run = in_bin("exec " + as + " --interp -g -i " + word(c.top) + words(c.run_options));
        if (waves) out->waves = dir + "/waves.vcd", out->rerun = in_bin("exec " + as + " " + word(c.top) + words(c.run_options) + " --vcd={file} --stop-time={time}");
        return true;
    }

    // Verilog's and SystemVerilog's.
    std::vector<ProbeSource> sources;
    std::vector<size_t> of(fl.files.size(), ~size_t{0});
    SvMacros macros;
    for (const std::string& m : listed(s->macros)) sv_define(m, &macros);
    for (const std::string& m : fl.defines) sv_define(m, &macros);
    SvPreIo pre;
    pre.read = io.read, pre.incdirs = fl.incdirs;
    std::string dump;
    bool dumped = false;
    for (size_t i = 0; i < fl.files.size(); ++i) {
        if (is_vhdl(fl.files[i])) continue;
        ProbeSource p;
        p.path = fl.files[i];
        std::string text;
        if (!io.read(p.path, &text)) return *why = "cannot read " + p.path, false;
        dumped = dumps(text, &dump) || dumped;
        const auto less = ask.less.find(p.path);
        p.assigns = less == ask.less.end();
        if (!sv_preprocess(p.path, text, pre, &macros, &p.read, &p.why)) p.left = true;
        else if (!p.assigns && less->second > 1) p.left = true, p.why = "its simulator would not compile it with blit's stops in it";
        of[i] = sources.size();
        sources.push_back(std::move(p));
    }
    if (sources.empty()) return *why = c.name + " has no Verilog source", false;
    const ProbeCall call = s->way == SimWay::kVpi ? ProbeCall::kVpi : ProbeCall::kDpi;
    const std::vector<ProbeSource> read = sources;
    sv_probe(&sources, call, &out->design);
    if (out->top.empty()) out->top = top_of(out->design);
    c.top = out->top;
    const bool in_sources = s->way != SimWay::kVivado;
    if (waves && dumped && in_sources) {
        if (!dump.empty()) out->waves = dump.starts_with('/') ? dump : ask.root + "/" + dump;
    } else if (waves) {
        out->waves = dir + "/waves.vcd";
        if (in_sources) sources = read, sv_probe(&sources, call, &out->design, {out->top, out->waves});
    }
    for (const ProbeSource& p : sources)
        if (p.left) out->left.emplace_back(p.path, p.why);

    if (!in_sources) {
        c.waves = true;  // (its lines and signals kept: -debug typical)
        out->files.emplace_back(flat, sim_flat_list(fl, true));
        out->compile = in_bin(sim_compile_line(c, fl, flat, dir));
        std::string plus;
        for (const std::string& p : c.plusargs) plus += " -testplusarg " + word(p.starts_with('+') ? p.substr(1) : p);
        if (!ask.run.test.empty()) plus += " -testplusarg " + word("UVM_TESTNAME=" + ask.run.test);
        out->run = in_bin("cd " + word(dir) + " && exec xsim blit_snapshot" + words(sim_seed_args(c.tool, ask.run.seed)) + plus + words(c.run_options));
        return true;
    }

    // (The design as it is, for its own errors: compiled elsewhere, only to see.)
    out->files.emplace_back(dir + "/plain/files.f", sim_flat_list(own));
    out->plain = in_bin(sim_compile_line(c, own, dir + "/plain/files.f", dir + "/plain"));

    std::vector<std::string> files;
    std::set<std::string> folders;
    if (call == ProbeCall::kDpi) {
        files.push_back(dir + "/src/blit_sim.sv");
        out->files.emplace_back(files.back(), probe_package());
    }
    for (size_t i = 0; i < fl.files.size(); ++i) {
        if (of[i] == ~size_t{0} || sources[of[i]].left) {
            files.push_back(fl.files[i]);
            continue;
        }
        files.push_back(dir + "/src/" + std::to_string(i) + "_" + std::string(leaf(fl.files[i])));
        out->files.emplace_back(files.back(), std::move(sources[of[i]].text));
    }
    fl.files = std::move(files);
    out->files.emplace_back(flat, sim_flat_list(fl));
    const std::string source = dir + "/blit_simdbg.c";
    out->files.emplace_back(source, sim_debug_source());
    std::string first;
    if (call == ProbeCall::kVpi) {
        // (Icarus loads C as a module of its VPI; its headers are where iverilog-vpi says.)
        c.c_files.push_back(dir + "/blit_simdbg.vpi");
        first = "case $(uname) in Darwin) U='-undefined dynamic_lookup';; *) U=;; esac; "
                "cc -shared -fPIC -O2 $U -DBLIT_SIM_VPI $(iverilog-vpi --cflags | tr ' ' '\\n' | grep '^-I') " +
                word(source) + " -o " + word(c.c_files.back()) + " && ";
    } else {
        c.c_files.push_back(source);
    }
    for (std::string& o : listed(s->options)) {
        const bool traces = o == "--trace" && std::ranges::any_of(c.options, [](const std::string& x) { return x.starts_with("--trace"); });
        if (!traces) c.options.push_back(std::move(o));
    }
    out->compile = in_bin(first + sim_compile_line(c, fl, flat, dir));
    c.waves = false;  // (blit's own $dumpvars, or the design's)
    out->run = in_bin("BLIT_SIM_DIR=" + word(dir) + "; export BLIT_SIM_DIR; exec " + sim_run_line(c, flat, dir, ask.run));
    return true;
}

bool sim_build_chatter(std::string_view l) {
    return l.contains("$blit_at") || l.contains("blit_sim") || l.contains(" -c -o ") || l.starts_with("make") || l.starts_with("rm ") || l.starts_with("echo ") || l.starts_with("- Verilator:") ||
           l.starts_with("- V e r i l a t i o n");
}

std::vector<std::string> sim_blamed(std::string_view log, const std::vector<std::string>& sources) {
    std::vector<std::string> out;
    for (const std::string& s : sources)
        for (size_t at = 0; (at = log.find(s + ":", at)) != std::string_view::npos; ++at) {
            const size_t bol = at ? log.rfind('\n', at - 1) + 1 : 0;
            const std::string_view line = log.substr(bol, log.find('\n', at) - bol);
            if (line.contains("arning")) continue;
            out.push_back(s);
            break;
        }
    return out;
}

}  // namespace blit
