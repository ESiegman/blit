#include "simcheckpoint.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <set>

#include "compat.hpp"
#include "hdlindex.hpp"
#include "hdltokens.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// blit's sources for the simulator (src/editor/checkpoint/), written into
// each run's folder.
#if BLIT_HAS_EMBED
constexpr char kCut[] = {
#embed "checkpoint/blit_checkpoint.sv" suffix(, )
    0};
constexpr char kShared[] = {
#embed "checkpoint/blit_checkpoint.h" suffix(, )
    0};
constexpr char kVpi[] = {
#embed "checkpoint/blit_checkpoint_vpi.c" suffix(, )
    0};
constexpr char kMain[] = {
#embed "checkpoint/blit_checkpoint_main.cpp" suffix(, )
    0};
#else
constexpr char kCut[] = {
#include "embed/blit_checkpoint.sv.inc"
    0};
constexpr char kShared[] = {
#include "embed/blit_checkpoint.h.inc"
    0};
constexpr char kVpi[] = {
#include "embed/blit_checkpoint_vpi.c.inc"
    0};
constexpr char kMain[] = {
#include "embed/blit_checkpoint_main.cpp.inc"
    0};
#endif

std::string word(std::string_view w) { return sh_word(w, "+=,@%"); }

// ---------------------------------------------------------------- the simulators

struct Build {
    SimConfig c;
    FileList list;
    std::string dir, before, compile;  // (before: what the build does first)
};
struct Tool {
    std::string_view id;
    std::string_view macro;  // (what a source sees that it is this one by)
    // Its options without those a run with checkpoints has its own of; its part of the files and of the build.
    void (*build)(const CheckpointDesign& d, Build* b, CheckpointRun* out);
};

void without(std::vector<std::string>* options, std::initializer_list<std::string_view> alone, std::initializer_list<std::string_view> with_value) {
    std::vector<std::string> left;
    for (size_t i = 0; i < options->size(); ++i) {
        const std::string& o = (*options)[i];
        if (std::ranges::find(alone, o) != alone.end()) continue;
        if (std::ranges::find(with_value, o) != with_value.end()) {
            ++i;
            continue;
        }
        left.push_back(o);
    }
    *options = std::move(left);
}

// Verilator: the model shows the registers by name (public_flat_rw), under a main program of blit's.
void verilator_build(const CheckpointDesign& d, Build* b, CheckpointRun* out) {
    std::string show = "`verilator_config\n";
    auto one = [&](const std::string& module, std::string_view var) { show += "public_flat_rw -module \"" + module + "\" -var \"" + std::string(var) + "\"\n"; };
    for (const char* v : {"asleep", "held", "now", "sum", "loose", "late", "flush"}) one("blit_checkpoint_cut", v);
    for (const auto& [name, m] : d.modules) {
        if (!m.asleep || d.cuts.empty()) continue;
        if (m.opaque) one(name, "*");
        else
            for (const auto& [n, v] : m.vars)
                if (v.kind != CheckpointVar::kDerived) one(name, n);
    }
    const std::string top = b->c.top;
    u32 threads = 1;
    for (size_t i = 0; i + 1 < b->c.options.size(); ++i)
        if (b->c.options[i] == "--threads") threads = std::max(1u, static_cast<u32>(std::strtoul(b->c.options[i + 1].c_str(), nullptr, 10)));
    out->files.push_back({"blit.vlt", d.cuts.empty() ? "`verilator_config\n" : show});
    out->files.push_back({"blit_model.h", "// (The model a run with checkpoints is of: blit writes this file.)\n#include \"V" + top + ".h\"\n#include \"V" + top + "__Syms.h\"\nusing blit_model = V" + top +
                                              ";\nstatic const unsigned blit_threads = " + std::to_string(threads) + ";\n"});
    out->files.push_back({"blit_checkpoint_main.cpp", kMain});
    without(&b->c.options, {"--binary", "--main", "--exe", "--cc", "--build", "--trace", "--trace-vcd", "--trace-fst", "--trace-saif", "--timing"}, {"-o", "--prefix", "--Mdir", "-Mdir", "--top-module", "--top"});
    b->c.options.insert(b->c.options.end(), {"--trace", b->dir + "/blit.vlt", b->dir + "/blit_checkpoint_main.cpp"});
    b->compile = sim_compile_line(b->c, b->list, b->dir + "/files.f", b->dir);
    constexpr std::string_view kWhole = "verilator --binary";
    if (b->compile.starts_with(kWhole)) b->compile.replace(0, kWhole.size(), "verilator --cc --exe --build --timing");
}

// Icarus Verilog: a VPI module.
void icarus_build(const CheckpointDesign&, Build* b, CheckpointRun* out) {
    out->files.push_back({"blit_checkpoint_vpi.c", kVpi});
    const std::string module = b->dir + "/blit_checkpoint.vpi";
    b->before = "U=; [ \"$(uname)\" != Darwin ] || U='-undefined dynamic_lookup'\n"
                "cc -shared -fPIC -O2 $U $(iverilog-vpi --cflags | tr ' ' '\\n' | grep '^-I') " + word(b->dir + "/blit_checkpoint_vpi.c") + " -o " + word(module) + "\n";
    without(&b->c.options, {}, {"-o", "-s"});
    std::erase_if(b->c.run_options, [](const std::string& o) { return o.starts_with("-fst") || o.starts_with("-lx") || o.starts_with("-lz") || o == "-none" || o == "-vcd"; });
    b->c.c_files = {module};
    b->compile = sim_compile_line(b->c, b->list, b->dir + "/files.f", b->dir);
}

constexpr std::array<Tool, 2> kTools{{{"verilator", "VERILATOR", verilator_build}, {"icarus", "__ICARUS__", icarus_build}}};

const Tool* tool_of(std::string_view id) {
    const auto it = std::ranges::find(kTools, id, &Tool::id);
    return it == kTools.end() ? nullptr : &*it;
}

// ---------------------------------------------------------------- times

struct Unit {
    std::string_view name;
    u64 fs;
};
constexpr std::array<Unit, 6> kUnits{{{"s", 1'000'000'000'000'000}, {"ms", 1'000'000'000'000}, {"us", 1'000'000'000}, {"ns", 1'000'000}, {"ps", 1000}, {"fs", 1}}};

bool time_read(std::string_view w, u64* fs) {
    size_t i = 0;
    u64 whole = 0, part = 0, scale = 1;
    bool any = false;
    for (; i < w.size() && std::isdigit(static_cast<unsigned char>(w[i])); ++i, any = true)
        if (whole > (u64{1} << 58) / 10) return false;
        else whole = whole * 10 + static_cast<u64>(w[i] - '0');
    if (i < w.size() && w[i] == '.')
        for (++i; i < w.size() && std::isdigit(static_cast<unsigned char>(w[i])); ++i, any = true)
            if (scale < 1'000'000'000) part = part * 10 + static_cast<u64>(w[i] - '0'), scale *= 10;
    if (!any) return false;
    std::string unit = str_lower(w.substr(i));
    if (unit == "\xC2\xB5s" || unit == "\xCE\xBCs") unit = "us";
    if (unit.empty()) unit = "ns";
    for (const Unit& u : kUnits) {
        if (u.name != unit) continue;
        if (whole > ~u64{0} / 2 / u.fs) return false;
        *fs = whole * u.fs + static_cast<u64>(static_cast<double>(part) * (static_cast<double>(u.fs) / static_cast<double>(scale)) + 0.5);
        return *fs > 0;
    }
    return false;
}

std::string count(size_t n, const std::string& one, const std::string& many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string padded(std::string text, std::string_view was) {
    const auto lines = [](std::string_view s) { return std::ranges::count(s, '\n'); };
    for (auto n = lines(was) - lines(text); n > 0; --n) text += '\n';
    return text;
}

// An instance with the cut beside it, on as many lines as it was.
std::string cut_text(const CheckpointCut& c, std::string_view src) {
    const std::string& s = c.name;
    std::string nets, ports, joins, ins, outs, holds, plays;
    u32 ni = 0, no = 0, i = 0;
    auto list = [](std::string* to, const std::string& what) { *to += (to->empty() ? "" : ", ") + what; };
    const std::string z = "blit_z_" + s;
    for (const CheckpointPort& p : c.ports) {
        if (!p.cut) {
            ports += (ports.empty() ? "." : ", .") + p.name + "(" + p.expr + ")";
            continue;
        }
        const std::string n = std::to_string(i++) + "_" + s, range = "[" + std::to_string(p.width - 1) + ":0] ";
        if (p.input) {
            nets += "wire " + range + "blit_c" + n + " = " + p.expr + "; wire " + range + "blit_h" + n + "; wire " + range + "blit_i" + n + " = " + z + " ? blit_h" + n + " : blit_c" + n + "; ";
            list(&ins, "blit_c" + n), list(&holds, "blit_h" + n);
            ni += p.width;
            ports += (ports.empty() ? "." : ", .") + p.name + "(blit_i" + n + ")";
        } else {
            // (Verilator 5.048 gives $display a signed part of a wider number with the bits above it: not of one it keeps by name.)
            nets += "wire " + range + "blit_o" + n + "; wire " + range + "blit_p" + n + (p.is_signed ? " /*verilator public_flat_rd*/; " : "; ");
            const std::string from = std::string(p.is_signed ? "$signed(" : "(") + z + " ? blit_p" + n + " : blit_o" + n + ")";
            joins += "assign " + p.expr + " = " + (p.cast.empty() ? from : p.cast + "'" + from) + "; ";
            list(&outs, "blit_o" + n), list(&plays, "blit_p" + n);
            no += p.width;
            ports += (ports.empty() ? "." : ", .") + p.name + "(blit_o" + n + ")";
        }
    }
    if (!no) nets += "wire blit_p_" + s + "; ", outs = "1'b0", plays = "blit_p_" + s, no = 1;
    std::string out = std::string(c.alone ? "begin " : "") + "wire " + z + "; " + nets + std::string(src.substr(c.start, c.open - c.start)) + "(" + ports + ");";
    out = padded(std::move(out), src.substr(c.start, c.end - c.start));
    return out + " blit_checkpoint_cut #(.NI(" + std::to_string(ni) + "), .NO(" + std::to_string(no) + ")) blit_checkpoint_cut_" + s + " (.ins({" + ins + "}), .outs({" + outs + "}), .sleeps(" + z + "), .holds({" + holds +
           "}), .plays({" + plays + "})); " + joins + (c.alone ? "end " : "");
}

}  // namespace

bool checkpoint_times_read(std::string_view text, CheckpointTimes* out, std::string* why) {
    *out = {};
    std::string t(text);
    std::ranges::replace(t, ',', ' ');
    std::vector<std::string> words;
    for (size_t i = 0; i < t.size();) {
        const size_t e = std::min(t.find(' ', i), t.size());
        if (e > i) words.push_back(t.substr(i, e - i));
        i = e + 1;
    }
    bool every = false;
    for (size_t i = 0; i < words.size(); ++i) {
        if (str_lower(words[i]) == "every") {
            every = true;
            continue;
        }
        if (str_lower(words[i]) == "at" || str_lower(words[i]) == "and") continue;
        std::string w = words[i];
        if (i + 1 < words.size() && std::isdigit(static_cast<unsigned char>(w.back()))) {  // ("10 us")
            u64 is = 0;
            if (!std::isdigit(static_cast<unsigned char>(words[i + 1][0])) && time_read("1" + words[i + 1], &is)) w += words[++i];
        }
        u64 fs = 0;
        if (!time_read(w, &fs)) return *why = "\"" + w + "\" is not a time: 10us, 2.5 ms, 400 (ns), or \"every\" and a time", false;
        if (every && out->every) return *why = "one \"every\" at most", false;
        if (every) out->every = fs;
        else out->at.push_back(fs);
        every = false;
    }
    if (every) return *why = "every how long? \"every 10us\"", false;
    if (out->empty()) return *why = "no time: \"every 10us\", or \"1us 2.5us\"", false;
    std::ranges::sort(out->at);
    out->at.erase(std::ranges::unique(out->at).begin(), out->at.end());
    return true;
}

std::string checkpoint_time_text(u64 fs) {
    for (const Unit& u : kUnits) {
        if (fs < u.fs && u.fs > 1) continue;
        std::string s = std::to_string(fs / u.fs);
        if (const u64 rest = fs % u.fs) {
            std::string f = std::to_string(rest);
            f.insert(0, std::to_string(u.fs).size() - 1 - f.size(), '0');
            while (f.ends_with('0')) f.pop_back();
            s += "." + f;
        }
        return s + " " + std::string(u.name);
    }
    return "0 fs";
}

std::string checkpoint_simulators() {
    std::string out;
    for (size_t i = 0; i < kTools.size(); ++i) out += (i == 0 ? "" : i + 1 == kTools.size() ? " or " : ", ") + std::string(sim_tool_name(kTools[i].id));
    return out;
}

bool checkpoint_simulator(std::string_view tool) { return tool_of(tool); }

std::map<std::string, std::string, std::less<>> checkpoint_defines(const SimConfig& c, const FileList& list) {
    std::map<std::string, std::string, std::less<>> out;
    auto one = [&](std::string_view d) {
        const size_t eq = d.find('=');
        out[std::string(d.substr(0, eq))] = eq == std::string_view::npos ? "1" : std::string(d.substr(eq + 1));
    };
    if (const Tool* t = tool_of(c.tool)) one(t->macro);
    for (const std::string& d : list.defines) one(d);
    for (const std::string& o : c.options) {
        if (o.starts_with("-D") && o.size() > 2) one(std::string_view(o).substr(2));
        if (o.starts_with("+define+")) one(std::string_view(o).substr(8));
    }
    return out;
}

std::string checkpoint_source(const CheckpointDesign& d, const CheckpointSource& s, const std::string& vcd) {
    struct Edit {
        size_t from, to;
        std::string text;
    };
    std::vector<Edit> edits;
    for (const CheckpointCut& c : d.cuts)
        if (c.file == s.path) edits.push_back({c.start, c.end, cut_text(c, s.text)});
    // Its waves. (Every source is asked: a testbench that says $dumpvars alone writes a file of the simulator's own name.)
    auto active = [&](const CheckpointSource& x) {
        auto defines = d.defines;
        return verilog_active(x.text, &defines);
    };
    bool files = false, dumps = false;
    for (const CheckpointSource& x : d.sources) {
        if (x.kind == CheckpointSource::kData || (x.text.find("$dumpfile") == std::string::npos && x.text.find("$dumpvars") == std::string::npos)) continue;
        for (const HdlTok& t : verilog_tokens(active(x))) files |= t.text == "$dumpfile", dumps |= t.text == "$dumpvars";
    }
    const std::string file = "$dumpfile(\"" + vcd + "\")";
    const auto top = d.modules.find(d.top);
    if (files || dumps || (top != d.modules.end() && top->second.file == s.path)) {
        const std::string text = active(s);
        const std::vector<HdlTok> t = verilog_tokens(text);
        bool in_top = false;
        for (size_t i = 0; i < t.size(); ++i) {
            if (files && t[i].text == "$dumpfile" && i + 1 < t.size() && t[i + 1].text == "(") {
                const size_t e = hdl_skip_group(t, i + 1);
                edits.push_back({t[i].off, t[e].end, padded(file, std::string_view(s.text).substr(t[i].off, t[e].end - t[i].off))});
            } else if (!files && t[i].text == "$dumpvars") {
                size_t e = i;
                while (e < t.size() && t[e].text != ";") ++e;
                if (e < t.size()) edits.push_back({t[i].off, t[e].end, "begin " + file + "; " + s.text.substr(t[i].off, t[e].end - t[i].off) + " end"});
            } else if (!files && !dumps && t[i].text == d.top && i && (t[i - 1].text == "module" || t[i - 1].text == "automatic")) {
                in_top = true;
            } else if (in_top && t[i].text == "endmodule") {
                in_top = false;
                edits.push_back({t[i].off, t[i].off, "initial begin " + file + "; $dumpvars(0, " + d.top + "); end "});
            }
        }
    }
    if (edits.empty()) return {};
    std::ranges::sort(edits, [](const Edit& a, const Edit& b) { return a.from > b.from; });
    std::string out = s.text;
    for (const Edit& e : edits) out.replace(e.from, e.to - e.from, e.text);
    return "`line 1 \"" + s.path + "\" 0\n" + out;
}

bool checkpoint_run(const SimConfig& given, const FileList& list, const CheckpointDesign& d, const std::string& root, const std::string& dir, const CheckpointTimes& times, const std::string& from,
                    CheckpointRun* out, std::string* why) {
    *out = {};
    const Tool* tool = tool_of(given.tool);
    if (!tool) return *why = "a simulation with checkpoints runs in " + checkpoint_simulators() + ", and " + given.name + " is " + std::string(sim_tool_name(given.tool)) + "'s", false;
    if (!given.command.empty()) return *why = given.name + " runs a command of its own: checkpoints need blit's build of the simulation", false;
    if (dir.find_first_of(" \"\\") != std::string::npos) return *why = "a simulator's file list cannot name a folder with a space in it: " + dir, false;
    if (std::ranges::any_of(list.files, [](const std::string& f) { return vhdl_source_name(f); })) return *why = "it has VHDL in it, and blit tells a design's state from Verilog alone", false;
    if (d.top.empty() || !d.modules.contains(d.top)) return *why = d.why, false;
    Build b{.c = given, .list = list, .dir = dir, .before = {}, .compile = {}};
    const std::string bin = given.bin.empty() ? std::string() : "PATH=" + word(given.bin) + ":\"$PATH\"; export PATH\n", inside = dir + "/run";
    b.c.bin.clear(), b.c.top = d.top, b.c.c_files.clear();
    // The sources, those that change in copies.
    std::set<std::string> names;
    for (const CheckpointSource& s : d.sources) {
        if (s.kind == CheckpointSource::kData) continue;
        const std::string text = checkpoint_source(d, s, inside + "/raw.vcd");
        if (text.empty()) continue;
        std::string name(s.as.empty() || s.as.starts_with('/') || s.as.starts_with("..") ? path_base(s.path) : std::string_view(s.as));
        if (s.kind == CheckpointSource::kFile)
            for (u32 n = 2; !names.insert(name).second;) name = std::to_string(n++) + "-" + std::string(path_base(s.path));
        out->files.push_back({"src/" + name, text});
        const std::string copy = dir + "/src/" + name;
        if (s.kind == CheckpointSource::kIncluded) {  // (found before the one it is of)
            if (std::ranges::find(b.list.incdirs, dir + "/src") == b.list.incdirs.end()) b.list.incdirs.insert(b.list.incdirs.begin(), dir + "/src");
            continue;
        }
        bool listed = false;
        for (std::vector<std::string>* l : {&b.list.files, &b.list.libfiles})
            for (std::string& f : *l)
                if (f == s.path) f = copy, listed = true;
        if (!listed) b.list.files.push_back(copy);
        const std::string was(path_dir(s.path));
        if (std::ranges::find(b.list.incdirs, was) == b.list.incdirs.end()) b.list.incdirs.push_back(was);
    }
    if (!d.cuts.empty()) {
        out->files.push_back({"blit_checkpoint.sv", kCut});
        b.list.files.push_back(dir + "/blit_checkpoint.sv");
    }
    out->files.push_back({"blit_checkpoint.h", kShared});
    b.c.plusargs.push_back("+blit_checkpoints=" + inside);
    b.c.plusargs.push_back(from.empty() ? "+blit_records" : "+blit_asleep");
    b.compile.clear();
    tool->build(d, &b, out);
    out->files.push_back({"files.f", sim_flat_list(b.list)});
    // What the run is told.
    std::string kinds, starts, plan, instances;
    for (const auto& [name, module] : d.instances)
        if (!module.empty()) instances += name + " " + module + "\n";
    for (const auto& [name, m] : d.modules) {
        if (!m.asleep || d.cuts.empty()) continue;
        for (const auto& [n, v] : m.vars) {
            if (v.kind != CheckpointVar::kPlain) kinds += name + "." + n + (v.kind == CheckpointVar::kState ? " state\n" : " derived\n");
            if (!v.start.empty()) starts += name + "." + n + " " + v.start + "\n";
        }
    }
    if (!d.cuts.empty()) {
        if (!from.empty()) plan = "from " + from + "\n";
        else {
            for (const u64 t : times.at) plan += "at " + std::to_string(t) + "\n";
            if (times.every) plan += "every " + std::to_string(times.every) + "\n";
        }
    }
    out->files.push_back({"run/instances.txt", instances});
    out->files.push_back({"run/kinds.txt", kinds});
    out->files.push_back({"run/starts.txt", starts});
    out->files.push_back({"run/plan.txt", plan});
    const std::string head = "cd " + word(root) + " || exit 1\nD=" + word(dir) + "\n" + bin;
    out->build = dir + "/build.sh", out->run = dir + "/run.sh";
    out->files.push_back({"build.sh", "#!/bin/sh\n# The simulation \"" + given.name + "\" built to save checkpoints (blit writes this file: it is\n# made again at each run).\n" + head + "set -e\n" + b.before + b.compile + "\n"});
    out->files.push_back({"run.sh", "#!/bin/sh\n# The simulation \"" + given.name + "\" run " + (from.empty() ? "from the start, saving checkpoints" : "from a checkpoint") + " (blit writes this\n# file: it is made again at each run).\n" + head +
                                        "R=$D/run\nrm -f \"$R/raw.vcd\" \"$R/restored.txt\" \"$R/unusable.txt\"" + (from.empty() ? " \"$D/design.txt\" \"$R\"/state-*.txt \"$R\"/*.blit_checkpoint_cut_*.txt" : "") +
                                        "\nBLIT_CHECKPOINTS=$R; export BLIT_CHECKPOINTS\n" + sim_run_line(b.c, dir + "/files.f", dir, {}) + "\n"});
    // What else its outcome is made of.
    std::string& c = out->config;
    auto line = [&](std::string_view what, const std::vector<std::string>& all) {
        for (const std::string& x : all) c += std::string(what) + " " + x + "\n";
    };
    c = "simulator " + given.tool + "\ntop " + d.top + "\n";
    line("bin", {given.bin}), line("option", given.options), line("run option", given.run_options), line("plusarg", given.plusargs), line("define", list.defines), line("folder", list.incdirs);
    u64 sum = 0xcbf29ce484222325ull;
    for (const std::string_view s : {std::string_view(kCut), std::string_view(kShared), std::string_view(kVpi), std::string_view(kMain)})
        for (const char ch : s) sum = (sum ^ static_cast<unsigned char>(ch)) * 0x100000001b3ull;
    c += "blit " + hex_u64(sum, 16) + "\n";
    return true;
}

// ---------------------------------------------------------------- what a run left

bool checkpoint_saved_read(std::string_view text, u64* fs) {
    if (!text.starts_with("time ")) return false;
    char* end = nullptr;
    const std::string line(text.substr(5, std::min(text.find('\n'), text.size()) - 5));
    u64 t = std::strtoull(line.c_str(), &end, 10);
    long precision = std::strtol(end, nullptr, 10);
    if (end == line.c_str()) return false;
    for (; precision > -15; --precision) t *= 10;
    *fs = t;
    return true;
}

const CheckpointSaved* checkpoint_before(const std::vector<CheckpointSaved>& all, u64 fs) {
    const CheckpointSaved* out = nullptr;
    for (const CheckpointSaved& s : all)
        if (s.fs < fs && (!out || s.fs > out->fs)) out = &s;
    return out;
}

bool checkpoint_restored_read(std::string_view text, CheckpointRestored* out) {
    *out = {};
    if (!checkpoint_saved_read(text, &out->fs)) return false;
    while (!text.empty()) {
        const size_t e = std::min(text.find('\n'), text.size());
        const std::string_view line = text.substr(0, e);
        text.remove_prefix(std::min(e + 1, text.size()));
        std::vector<std::string> w;
        for (size_t i = 0; i < line.size();) {
            const size_t s = std::min(line.find(' ', i), line.size());
            w.emplace_back(line.substr(i, s - i));
            i = s + 1;
        }
        if (w.size() == 2 && w[0] == "gone") out->gone.push_back(w[1]);
        else if (w.size() == 2 && w[0] == "back") out->back = static_cast<u32>(std::strtoul(w[1].c_str(), nullptr, 10));
        else if (w.size() == 6 && w[0] == "new")
            out->added.push_back({w[1], w[5], static_cast<u32>(std::strtoul(w[2].c_str(), nullptr, 10)), static_cast<u32>(std::strtoul(w[3].c_str(), nullptr, 10)), w[4] == "starts"});
    }
    return true;
}

std::string checkpoint_markdown(const CheckpointPage& p) {
    std::string out = "# Checkpoints: " + p.name + "\n\n";
    auto code = [](const std::string& s) { return "`" + s + "`"; };
    auto list = [&](const std::string& title, const std::vector<std::string>& all, bool as_code) {
        if (all.empty()) return;
        out += "## " + title + "\n\n";
        for (const std::string& s : all) out += "- " + (as_code ? code(s) : s) + "\n";
        out += "\n";
    };
    if (p.restored) {
        const CheckpointRestored& r = *p.restored;
        out += "Run in " + p.simulator + " again from the checkpoint at **" + checkpoint_time_text(r.fs) + "**: " + count(r.back, "register", "registers") + " put back" +
               (r.added.empty() ? std::string(", none new") : ", " + std::to_string(r.added.size()) + " new") + (r.gone.empty() ? "" : ", " + std::to_string(r.gone.size()) + " gone") +
               ". Waves before it are the kept run's, from the design as it was.\n\n";
    } else {
        out += "Run in " + p.simulator + " from the start" + (p.whole.empty() ? std::string() : ": " + p.whole) + ".\n\n";
    }
    if (!p.check.empty()) out += "**Checked against a full run:** " + p.check + "\n\n";
    list("What has changed since the checkpoints' run", p.change.changed, false);
    if (p.restored && !p.restored->added.empty()) {
        out += "## New state\n\nThe checkpoint has no value for these, so each has what its reset or declaration gives it, or what it had when the simulation started.\n\n"
               "| Register | Bits | Goes on from | Which is |\n|---|---:|---|---|\n";
        for (const CheckpointRestored::New& n : p.restored->added)
            out += "| " + code(n.path) + " | " + std::to_string(n.bits) + (n.words > 1 ? " x " + std::to_string(n.words) : std::string()) + " | " +
                   (n.value.find('/') == std::string::npos ? "0x" + n.value : std::string("not known (x)")) + " | " + (n.starts ? "its reset or declared value" : "as the simulation started") + " |\n";
        out += "\n";
    }
    if (p.restored) list("State that is gone", p.restored->gone, true);
    list("To know", p.cautions, false);
    list("What sleeps until the checkpoint", p.cuts, true);
    if (!p.saved.empty()) {
        out += "## Checkpoints\n\n| | Time |\n|---|---|\n";
        for (size_t i = 0; i < p.saved.size(); ++i) out += "| " + std::to_string(i + 1) + " | " + checkpoint_time_text(p.saved[i].fs) + (p.restored && p.saved[i].fs == p.restored->fs ? " (this run's)" : "") + " |\n";
        out += "\n";
    }
    return out;
}

}  // namespace blit
