#include "svconfig.hpp"

#include <algorithm>
#include <cctype>

#include "shell.hpp"
#include "simtools.hpp"
#include "json.hpp"
#include "strutil.hpp"
#include "xsimrun.hpp"

namespace blit {

namespace {

// A word for sh: as it is when it is plain (+ = , @ % too), else quoted (shell.hpp).
std::string sim_word(std::string_view w) { return sh_word(w, "+=,@%"); }

void add_once(std::vector<std::string>& v, const std::string& s) {
    if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
}

std::string whole(const std::string& p, const std::string& root) {
    if (p.empty() || p[0] == '/') return p;
    std::string r = p;
    while (r.starts_with("./")) r.erase(0, 2);
    return root + "/" + r;
}

// The words, each as sh reads it back, a space before each.
std::string words(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& w : v) out += " " + sim_word(w);
    return out;
}

// Whether one of the options has `text` in it (-debug, +acc: said already, not added).
bool mentions(const std::vector<std::string>& v, std::string_view text) {
    return std::ranges::any_of(v, [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

// The plusargs a run is given: the configuration's, then the run's, then its test's name.
std::string replaced(std::string s, std::string_view what, const std::string& with) {
    for (size_t at = 0; (at = s.find(what, at)) != std::string::npos; at += with.size()) s.replace(at, what.size(), with);
    return s;
}

// The run's own put in a configuration's words: {test}, {seed}, {job}.
std::vector<std::string> filled(std::vector<std::string> v, const SimRun& run) {
    for (std::string& w : v) w = replaced(replaced(replaced(w, "{test}", run.test), "{seed}", run.seed), "{job}", run.job);
    return v;
}

std::vector<std::string> run_plusargs(const SimConfig& c, const SimRun& run) {
    std::vector<std::string> out = filled(c.plusargs, run);
    out.insert(out.end(), run.plusargs.begin(), run.plusargs.end());
    if (!run.test.empty()) out.push_back("+UVM_TESTNAME=" + run.test);
    return out;
}

}  // namespace

std::string sim_tool_canon(std::string_view name) {
    const std::string n = str_lower(name);
    for (const SimProgram& p : kSimPrograms)
        if (p.name == n) return std::string(p.tool);
    return {};
}

std::string_view sim_tool_name(std::string_view tool) {
    for (const SimProgram& p : kSimPrograms)
        if (p.tool == tool) return p.shown;
    return "a command";
}

std::string_view sim_tool_program(std::string_view tool) {
    if (tool == "icarus") return "iverilog";
    if (tool == "questa") return "vlog";
    if (tool == "xcelium") return "xrun";
    if (tool == "xsim") return "xvlog";
    return tool;  // (verilator, vcs, ghdl, nvc)
}

bool sim_configs_read(std::string_view text, SimConfigs* out, std::string* why) {
    *out = {};
    json::Doc doc;
    if (!doc.parse(std::string(text))) {
        *why = "not JSON (at " + doc.error_where() + ")";
        return false;
    }
    const json::Value r = doc.root();
    out->active = std::string(r["active"].str());
    out->submit = std::string(r["submit"].str());
    auto list = [](json::Value v) {
        std::vector<std::string> o;
        if (v.is_string()) o.emplace_back(v.str());
        for (const json::Value x : v)
            if (x.is_string()) o.emplace_back(x.str());
        return o;
    };
    for (const json::Value j : r["configs"]) {
        SimConfig c;
        c.name = std::string(j["name"].str());
        c.command = std::string(j["command"].str());
        const std::string said(j["simulator"].str());
        c.tool = sim_tool_canon(said);
        if (c.name.empty()) {
            *why = "a configuration without its \"name\"";
            return false;
        }
        if (c.name.find('/') != std::string::npos || c.name == "." || c.name == "..") {  // (it names the folder its build goes in)
            *why = "\"" + c.name + "\" cannot be a configuration's name: it names a folder in .blit/sim, so no / and not . or ..";
            return false;
        }
        if (c.tool.empty() && c.command.empty()) {
            *why = c.name + ": \"simulator\" is one of verilator, icarus, questa, xcelium, vcs, xsim, ghdl, nvc (or give a \"command\")";
            return false;
        }
        c.filelists = list(j["filelists"]);
        for (const std::string& f : list(j["filelist"])) add_once(c.filelists, f);
        c.files = list(j["files"]);
        c.defines = list(j["defines"]);
        c.incdirs = list(j["incdirs"]);
        c.plusargs = list(j["plusargs"]);
        c.options = list(j["options"]);
        c.run_options = list(j["run_options"]);
        c.top = std::string(j["top"].str());
        c.bin = std::string(j["bin"].str());
        c.prepare = std::string(j["prepare"].str());
        for (const json::Value i : j["images"]) {
            SimConfig::Image m;
            m.elf = std::string(i["elf"].str()), m.to = std::string(i["to"].str());
            const auto number = [&](const char* key, u64 otherwise) { return i[key].is_number() ? static_cast<u64>(std::max<i64>(0, i[key].integer())) : otherwise; };
            m.bits = static_cast<u32>(std::min<u64>(number("width", 32), 1u << 20));
            m.words = number("words", 0);
            m.base = i["base"].is_number() ? std::to_string(number("base", 0)) : std::string(i["base"].str());
            if (m.elf.empty() || m.to.empty()) {
                *why = c.name + ": each of its \"images\" is { \"elf\": the program, \"to\": the file the design reads }";
                return false;
            }
            c.images.push_back(std::move(m));
        }
        c.waves = j["waves"].boolean(true);
        c.triggers = j["triggers"].boolean(true);
        out->configs.push_back(std::move(c));
    }
    if (!r["configs"].is_array()) {
        *why = "no \"configs\" list";
        return false;
    }
    return true;
}

std::string sim_configs_text(const SimConfigs& c) {
    std::string out = "{\n";
    auto q = [](const std::string& s) {
        std::string o;
        json::quote(o, s);
        return o;
    };
    if (!c.active.empty()) out += "  \"active\": " + q(c.active) + ",\n";
    if (!c.submit.empty()) out += "  \"submit\": " + q(c.submit) + ",\n";
    out += "  \"configs\": [";
    for (size_t i = 0; i < c.configs.size(); ++i) {
        const SimConfig& s = c.configs[i];
        out += i ? ",\n    {" : "\n    {";
        std::string body = " \"name\": " + q(s.name);
        if (!s.tool.empty()) body += ", \"simulator\": " + q(s.tool);
        if (!s.top.empty()) body += ", \"top\": " + q(s.top);
        if (!s.command.empty()) body += ", \"command\": " + q(s.command);
        if (!s.bin.empty()) body += ", \"bin\": " + q(s.bin);
        if (!s.waves) body += ", \"waves\": false";
        if (!s.triggers) body += ", \"triggers\": false";
        auto put = [&](const char* key, const std::vector<std::string>& v) {
            if (v.empty()) return;
            body += ",\n      " + q(key) + ": [";
            for (size_t k = 0; k < v.size(); ++k) body += (k ? ", " : "") + q(v[k]);
            body += "]";
        };
        put("filelists", s.filelists);
        put("files", s.files);
        put("defines", s.defines);
        put("incdirs", s.incdirs);
        put("plusargs", s.plusargs);
        put("options", s.options);
        put("run_options", s.run_options);
        if (!s.prepare.empty()) body += ",\n      \"prepare\": " + q(s.prepare);
        for (size_t k = 0; k < s.images.size(); ++k) {
            const SimConfig::Image& m = s.images[k];
            body += (k ? ", { \"elf\": " : ",\n      \"images\": [{ \"elf\": ") + q(m.elf) + ", \"to\": " + q(m.to);
            if (m.bits != 32) body += ", \"width\": " + std::to_string(m.bits);
            if (!m.base.empty()) body += ", \"base\": " + q(m.base);
            if (m.words) body += ", \"words\": " + std::to_string(m.words);
            body += k + 1 == s.images.size() ? " }]" : " }";
        }
        out += body + " }";
    }
    out += c.configs.empty() ? "]\n}\n" : "\n  ]\n}\n";
    return out;
}

const SimConfig* sim_config_find(const SimConfigs& c, std::string_view name) {
    const std::string_view want = name.empty() ? std::string_view(c.active) : name;
    for (const SimConfig& s : c.configs)
        if (s.name == want) return &s;
    if (!name.empty()) return nullptr;
    return c.configs.empty() ? nullptr : &c.configs.front();
}

FileList sim_config_list(const SimConfig& c, const std::string& root, const FileListIo& io) {
    FileList all;
    for (const std::string& l : c.filelists) {
        std::string path = l;
        if (path.starts_with("~/") && io.env) path = io.env("HOME") + path.substr(1);
        FileList fl = filelist_read(whole(path, root), io, root);  // (its paths from the project's folder, where the simulator runs)
        for (const std::string& f : fl.files) add_once(all.files, f);
        for (const std::string& f : fl.incdirs) add_once(all.incdirs, f);
        for (const std::string& f : fl.defines) add_once(all.defines, f);
        for (const std::string& f : fl.libdirs) add_once(all.libdirs, f);
        for (const std::string& f : fl.libfiles) add_once(all.libfiles, f);
        for (const std::string& f : fl.libexts) add_once(all.libexts, f);
        for (const std::string& f : fl.lists) add_once(all.lists, f);
        all.other.insert(all.other.end(), fl.other.begin(), fl.other.end());
        all.problems.insert(all.problems.end(), fl.problems.begin(), fl.problems.end());
        all.reads.insert(all.reads.end(), fl.reads.begin(), fl.reads.end());
        if (all.top.empty()) all.top = fl.top;
    }
    auto read = [&](FileListRead::Kind kind, const std::string& what) {
        const bool path = kind != FileListRead::kDefine;
        all.reads.push_back({kind, what, {}, 0, 0, !path || !io.exists || io.exists(what, kind == FileListRead::kIncDir)});
    };
    for (const std::string& d : c.incdirs) add_once(all.incdirs, whole(d, root)), read(FileListRead::kIncDir, whole(d, root));
    for (const std::string& d : c.defines) add_once(all.defines, d), read(FileListRead::kDefine, d);
    for (const std::string& f : c.files) add_once(all.files, whole(f, root)), read(FileListRead::kFile, whole(f, root));
    if (!c.top.empty()) all.top = c.top;
    return all;
}

std::string sim_flat_list(const FileList& fl, bool files_only) {
    std::string out;
    if (files_only) {
        for (const std::string& f : fl.files) out += f + "\n";
        return out;
    }
    for (const std::string& d : fl.incdirs) out += "+incdir+" + d + "\n";
    for (const std::string& d : fl.defines) out += "+define+" + d + "\n";
    for (const std::string& d : fl.libdirs) out += "-y " + d + "\n";
    for (const std::string& d : fl.libfiles) out += "-v " + d + "\n";
    if (!fl.libexts.empty()) {
        out += "+libext";
        for (const std::string& e : fl.libexts) out += "+" + e;
        out += "\n";
    }
    for (const std::string& f : fl.files) out += f + "\n";
    return out;
}

std::vector<std::string> sim_seed_args(std::string_view tool, std::string_view seed) {
    if (seed.empty()) return {};
    const std::string s(seed);
    if (tool == "questa" || tool == "xsim") return {"-sv_seed", s};
    if (tool == "xcelium") return {"-svseed", s};
    if (tool == "vcs") return {"+ntb_random_seed=" + s};
    if (tool == "verilator") return {"+verilator+seed+" + s};
    return {"+ntb_random_seed=" + s};  // (Icarus has none of its own: the testbench may read it)
}

// Its programs' folder put ahead of the PATH, for a command.
// (in a subshell of its own, so that what follows it is given the PATH as it was, and an && after it is its)
static std::string with_bin(const SimConfig& c, std::string cmd) {
    if (c.bin.empty() || cmd.empty()) return cmd;
    return "(PATH=" + sim_word(c.bin) + ":\"$PATH\"; export PATH; " + cmd + ")";
}

std::string sim_compile_command(const SimConfig& c, const FileList& fl, const std::string& flat, const std::string& dir) {
    return with_bin(c, sim_compile_line(c, fl, flat, dir));
}

std::string sim_compile_line(const SimConfig& c, const FileList& fl, const std::string& flat, const std::string& dir) {
    if (!c.command.empty()) return {};
    const std::string f = " -f " + sim_word(flat) + (c.tool == "icarus" || c.tool == "xsim" ? std::string() : words(c.c_files));
    std::string opts = words(c.options);
    const std::string& t = c.tool;
    const std::string top = c.top;
    if (t == "icarus")
        for (const std::string& m : c.c_files) opts += " -m " + sim_word(m);
    if (t == "verilator")
        return "verilator --binary -Wno-fatal" + (top.empty() ? std::string() : " --top-module " + sim_word(top)) + (top.empty() ? " --prefix Vtop" : "") + " --Mdir " + sim_word(dir + "/obj_dir") + opts + f;
    if (t == "icarus") return "iverilog -g2012" + (top.empty() ? std::string() : " -s " + sim_word(top)) + " -o " + sim_word(dir + "/sim.vvp") + opts + f;
    if (t == "questa") return "vlib " + sim_word(dir + "/work") + " && vlog -sv -work " + sim_word(dir + "/work") + opts + f;
    if (t == "xcelium") return "xrun -sv -elaborate -xmlibdirpath " + sim_word(dir) + (top.empty() ? std::string() : " -top " + sim_word(top)) + opts + f;
    if (t == "vcs") return "vcs -full64 -sverilog" + (top.empty() ? std::string() : " -top " + sim_word(top)) + " -o " + sim_word(dir + "/simv") + opts + f;
    // VHDL's: the list's .vhd and .vhdl files (in its order, which is
    // analysis order) as VHDL-2008, analysed into a work library of blit's
    // and the top elaborated. (A path with a space in it is not read.)
    const std::string vhdl = "$(grep -iE '\\.(vhd|vhdl)$' " + sim_word(flat) + ")";
    if (t == "ghdl")
        return "ghdl -i --std=08 --workdir=" + sim_word(dir) + opts + " " + vhdl + " && ghdl -m --std=08 --workdir=" + sim_word(dir) + opts + " " +
               sim_word(top.empty() ? std::string("tb") : top);
    if (t == "nvc")
        return "nvc --std=2008 --work=" + sim_word("work:" + dir + "/work") + " -a" + opts + " " + vhdl + " -e " + sim_word(top.empty() ? std::string("tb") : top);
    if (t == "xsim") {  // (xvlog takes no +incdir+ in its -f: they are given as -i, the macros as -d)
        std::string inc;
        for (const std::string& d : fl.incdirs) inc += " -i " + sim_word(d);
        for (const std::string& d : fl.defines) inc += " -d " + sim_word(d);
        // (-debug typical keeps the signals open_vcd logs; options that say a -debug of their own are left as they are)
        const std::string debug = c.waves && !mentions(c.options, "-debug") ? " -debug typical" : "";
        const std::string dpi = c.c_files.empty() ? std::string() : " && xsc" + words(c.c_files);
        // (the libraries xvlog reads from, -L uvm, are linked from too)
        std::string libs;
        for (size_t i = 0; i + 1 < c.options.size(); ++i)
            if (c.options[i] == "-L") libs += " -L " + sim_word(c.options[i + 1]);
        // (AMD's primitives too, but where the project gives glbl itself)
        const bool amd = !mentions(c.options, "glbl") && std::ranges::none_of(fl.files, [](const std::string& v) { return v.ends_with("glbl.v"); });
        return "cd " + sim_word(dir) + " && xvlog -sv" + opts + inc + f + dpi + (amd ? " && " + xsim_amd() : std::string()) + " && xelab " + (dpi.empty() ? "" : "-sv_lib dpi ") + (top.empty() ? std::string("tb") : sim_word(top)) + libs + (amd ? " $amd" : "") + debug + " -s blit_snapshot";
    }
    return {};
}

std::vector<std::string> sim_count_options(std::string_view tool) {
    if (tool == "verilator") return {"--coverage-user"};
    if (tool == "vcs") return {"-assert", "enable_diag"};
    return {};
}

std::string sim_preprocess_command(const SimConfig& c, const std::string& flat, const std::string& out) {
    if (c.tool != "verilator") return {};
    return with_bin(c, "verilator -E -Wno-fatal" + words(c.options) + " -f " + sim_word(flat) + " > " + sim_word(out));
}

std::string sim_counted_list(const FileList& fl, const std::string& counted) {
    // (its settings, C sources and library files are the compiler's still; the macros are put in already)
    FileList rest = fl;
    std::erase_if(rest.files, [](const std::string& f) { return f.ends_with(".sv") || f.ends_with(".v") || f.ends_with(".svh") || f.ends_with(".vh"); });
    rest.files.push_back(counted);
    return sim_flat_list(rest);
}

std::string sim_prepare_command(const SimConfig& c, const std::string& blit) {
    // (The command in a shell of its own: a cd, a ; or a # in it are its alone.)
    std::string out = c.prepare.empty() ? std::string() : "sh -c " + sh_quote(c.prepare);
    for (const SimConfig::Image& m : c.images) {
        out += (out.empty() ? "" : " && ") + sim_word(blit) + " --memory-image " + sim_word(m.elf) + " " + sim_word(m.to) + " --width " + std::to_string(m.bits);
        if (!m.base.empty()) out += " --base " + sim_word(m.base);
        if (m.words) out += " --words " + std::to_string(m.words);
    }
    return out;
}

std::string sim_config_runs(const SimConfig& c, std::string_view submit) {
    std::string out;
    const auto line = [&](const std::string& s) { out += (out.empty() ? "" : "\n") + s; };
    if (!c.prepare.empty()) line(c.prepare);
    for (const SimConfig::Image& m : c.images) line(m.elf + ", made into " + m.to);
    if (!c.command.empty()) {
        line(c.command);
    } else {
        const std::string program(sim_tool_program(c.tool));
        line((c.bin.empty() ? program : sim_word(c.bin + "/" + program)) + words(c.options) + ", on " + (c.top.empty() ? std::string("the design") : c.top));
        if (const std::string given = words(c.run_options) + words(c.plusargs); !given.empty()) line("its run given" + given);
    }
    if (!submit.empty()) line("each job handed to: " + std::string(submit));
    return out;
}

std::string sim_prepared(const std::string& prepare, const std::string& then) {
    if (prepare.empty() || then.empty()) return prepare + then;
    return prepare + " && { " + then + "; }";
}

std::string sim_run_command(const SimConfig& c, const std::string& flat, const std::string& dir, const SimRun& run) {
    return with_bin(c, sim_run_line(c, flat, dir, run));
}

std::string sim_run_log(const std::string& dir) { return dir + "/last.log"; }

std::string sim_logged_run(const SimConfig& c, const std::string& compile, const std::string& flat, const std::string& dir, const SimRun& run) {
    const std::string status = sim_word(dir + "/last.status"), job = sim_word(run.job);
    const std::string folder = run.job.empty() ? "mkdir -p " + sim_word(dir) : "rm -rf " + job + "; mkdir -p " + job;
    const std::string body = (compile.empty() ? std::string() : "{ " + compile + "; } && ") + sim_run_command(c, flat, dir, run);
    return folder + " && { " + body + "; echo $? > " + status + "; } 2>&1 | tee " + sim_word(sim_run_log(dir)) + "; exit $(cat " + status + ")";
}

std::string sim_run_line(const SimConfig& c, const std::string& flat, const std::string& dir, const SimRun& run) {
    const std::vector<std::string> plus = run_plusargs(c, run);
    if (!c.command.empty()) {
        std::string cmd = c.command;
        cmd = replaced(cmd, "{test}", sim_word(run.test));
        cmd = replaced(cmd, "{seed}", sim_word(run.seed));
        cmd = replaced(cmd, "{job}", sim_word(run.job));
        cmd = replaced(cmd, "{plusargs}", words(plus).empty() ? std::string() : words(plus).substr(1));
        cmd = replaced(cmd, "{top}", sim_word(c.top));
        cmd = replaced(cmd, "{dir}", sim_word(dir));
        cmd = replaced(cmd, "{filelist}", sim_word(flat));
        return cmd;
    }
    const std::string& t = c.tool;
    const std::string seed = words(sim_seed_args(t, run.seed));
    std::string ropts = words(filled(c.run_options, run));
    const bool counts = run.count && !run.job.empty();
    if (t == "verilator") {
        // (It stops at the first $error otherwise, as the others do not: a
        // job's other assertions would say nothing.)
        if (!run.job.empty() && !mentions(plus, "+verilator+error+limit") && !mentions(c.run_options, "+verilator+error+limit")) ropts += " +verilator+error+limit+1000";
        // (Each job's coverage in its own folder: Verilator's own place for it is one file for all of them.)
        const bool covers = !run.job.empty() && std::ranges::any_of(c.options, [](const std::string& o) { return o.starts_with("--coverage") || o.starts_with("-coverage"); });
        if (counts || (covers && !mentions(c.run_options, "+verilator+coverage+file"))) ropts += " " + sim_word("+verilator+coverage+file+" + run.job + "/coverage.dat");
        return sim_word(dir + "/obj_dir/V" + (c.top.empty() ? std::string("top") : c.top)) + seed + words(plus) + ropts;
    }
    if (t == "icarus") return "vvp -n " + sim_word(dir + "/sim.vvp") + seed + words(plus) + ropts;
    if (t == "questa") {
        // (The waves as a VCD the wave tab follows while it is written: every
        // signal (vcd add -r /*), the design's kept by +acc unless the run's
        // options say how to optimize it. Tcl's braces quote the path.)
        const std::string vcd = sim_waves_file(c, dir);
        const std::string acc = vcd.empty() || mentions(c.run_options, "+acc") || mentions(c.run_options, "-voptargs") ? "" : " -voptargs=+acc";
        // (Counted: its assertion report written once the run has ended, which
        // $finish must not end vsim before.)
        // (And its coverage kept in the job's folder, where it is run with it.)
        const bool covers = !run.job.empty() && std::ranges::contains(c.run_options, std::string("-coverage"));
        const std::string report = std::string(counts ? "catch {coverage report -assert -directive -details -output {" + run.job + "/assertions.txt}}; " : "") +
                                   (covers ? "catch {coverage save {" + run.job + "/cov.ucdb}}; " : "");
        const std::string script = vcd.empty() ? "run -all; " + report + "quit -f" : "vcd file {" + vcd + "}; vcd add -r /*; run -all; vcd flush; " + report + "quit -f";
        if (counts) ropts += " -assertcover";
        if ((counts || covers) && !mentions(c.run_options, "-onfinish")) ropts += " -onfinish stop";
        return "vsim -c -lib " + sim_word(dir + "/work") + " " + sim_word(c.top.empty() ? std::string("tb") : c.top) + acc + " -do " + sim_word(script) + seed + words(plus) + ropts;
    }
    if (t == "xcelium") {
        if (counts && !mentions(c.run_options, "-input")) ropts += " -input @run -input " + sim_word("@assertion -summary") + " -input @exit";
        return "xrun -R -xmlibdirpath " + sim_word(dir) + seed + words(plus) + ropts;
    }
    // (VHDL's: no plusargs nor seed of their own; the waves an FST, every signal.)
    if (t == "ghdl") {
        const std::string w = sim_waves_file(c, dir);
        // (Its run elaborates the design again: the libraries the compile was
        // told of (-P), and what it was told to accept (-f...), are its too.)
        std::string again;
        for (const std::string& o : c.options)
            if (o.starts_with("-P") || o.starts_with("-f") || o.starts_with("--ieee")) again += " " + sim_word(o);
        return "ghdl -r --std=08 --workdir=" + sim_word(dir) + again + " " + sim_word(c.top.empty() ? std::string("tb") : c.top) + (w.empty() ? std::string() : " --fst=" + sim_word(w)) +
               (counts ? " " + sim_word("--psl-report=" + run.job + "/psl.json") : std::string()) + ropts;
    }
    if (t == "nvc") {
        const std::string w = sim_waves_file(c, dir);
        return "nvc --std=2008 --work=" + sim_word("work:" + dir + "/work") + " -r " + sim_word(c.top.empty() ? std::string("tb") : c.top) +
               (w.empty() ? std::string() : " --format=fst --wave=" + sim_word(w)) + ropts;
    }
    // (filter: a success is one whose left side matched)
    if (t == "vcs") return sim_word(dir + "/simv") + seed + words(plus) + (counts && !mentions(c.run_options, "-assert") ? " -assert summary+filter" : "") + ropts;
    if (t == "xsim") {
        std::string tp;
        for (const std::string& p : plus) tp += " -testplusarg " + sim_word(p.starts_with('+') ? p.substr(1) : p);
        // (With waves: a Tcl script of blit's, beside the snapshot, that logs
        // every signal to a VCD (log_vcd /*: all levels), runs it all and
        // quits, as -R would.)
        if (sim_waves_file(c, dir).empty()) return "cd " + sim_word(dir) + " && xsim blit_snapshot -R" + seed + tp + ropts;
        return "cd " + sim_word(dir) + " && " + xsim_waves_script("waves.vcd", "blit_waves.tcl", c.top.empty() ? std::string("tb") : c.top) + " && xsim blit_snapshot -tclbatch blit_waves.tcl" + seed + tp + ropts;
    }
    return {};
}

std::string sim_waves_file(const SimConfig& c, const std::string& dir) {
    if (!c.waves || !c.command.empty()) return {};
    if (c.tool == "ghdl" || c.tool == "nvc") return dir + "/waves.fst";
    if (c.tool != "questa" && c.tool != "xsim") return {};
    return dir + "/waves.vcd";
}

std::string sim_submit(std::string_view submit, const std::string& cmd, const std::string& name, const std::string& log) {
    if (submit.empty()) return cmd;
    std::string s(submit);
    if (s.find("{cmd}") == std::string::npos) s += " {cmd}";
    s = replaced(s, "{name}", sim_word(name));
    s = replaced(s, "{log}", sim_word(log));
    return replaced(s, "{cmd}", "sh -c " + sim_word(cmd));
}

}  // namespace blit
