#include "hdlyosys.hpp"

#include <algorithm>

#include "hdlindex.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool any_vhdl(const std::vector<std::string>& files) { return std::ranges::any_of(files, [](const std::string& f) { return vhdl_source_name(f); }); }
bool all_vhdl(const std::vector<std::string>& files) { return !files.empty() && std::ranges::all_of(files, [](const std::string& f) { return vhdl_source_name(f); }); }

EngineSaid run_there(const std::string& host, const std::string& root, std::vector<std::string> argv, const std::stop_token& stop) {
    EngineSpec spec;
    spec.host = host;
    spec.argv = std::move(argv);
    spec.cwd = root;
    spec.timeout_ms = 300'000;
    return engine_say(std::move(spec), stop);
}

// Why a yosys did not run to its end ("": it did).
std::string not_run(const EngineExit& ex, const std::string& host) {
    if (ex.cancelled) return "stopped";
    if (ex.timed_out) return "yosys took longer than five minutes";
    // (No connection to its machine is not a yosys that is missing.)
    if (!ex.started && !ex.error.empty() && ex.error.find("not installed") == std::string::npos && ex.error.find("No such file") == std::string::npos) return ex.error;
    return !ex.started || ex.code == 127 ? not_installed("yosys", host) : std::string();
}

}  // namespace

std::optional<std::string> yosys_word(const std::string& s) {
    if (s.empty() || s.find_first_of("\"\r\n") != std::string::npos || s.find('\0') != std::string::npos) return std::nullopt;
    // (one starting so is a comment, a shell command, an option or a here document)
    return s.find_first_of(" \t;") == std::string::npos && !std::string_view("#!:-<").contains(s[0]) ? s : "\"" + s + "\"";
}

std::optional<std::string> hdl_yosys_read(const std::vector<std::string>& files, const std::vector<std::string>& incdirs, const std::vector<std::string>& defines,
                                          const std::string& top, bool slang, std::string* why) {
    std::vector<std::string> vhdl, verilog;
    for (const std::string& f : files) (vhdl_source_name(f) ? vhdl : verilog).push_back(f);
    std::string no;  // (the first name yosys cannot be told)
    auto yq = [&](const std::string& s) {
        const std::optional<std::string> w = yosys_word(s);
        if (!w && no.empty()) no = s;
        return w.value_or(std::string());
    };
    // (After an option, in its own word: quotes are not looked for there, so it is one word or none.)
    auto joined = [&](const std::string& s) {
        if (s.find_first_of(" \t\r\n;") != std::string::npos && no.empty()) no = s;
        return s;
    };
    const std::string hierarchy = top.empty() ? "hierarchy -check -auto-top; " : "hierarchy -check -top " + yq(top) + "; ";
    auto whole = [&](std::string script) -> std::optional<std::string> {
        if (no.empty()) return script + hierarchy;
        for (char& c : no)
            if (static_cast<unsigned char>(c) < 0x20) c = ' ';
        *why = "yosys's scripts cannot name " + no + " (a quote, a space or a ; in it): rename it";
        return std::nullopt;
    };
    std::string script;
    if (!vhdl.empty()) {
        // (GHDL elaborates the VHDL part: the top named where the design is
        // all VHDL, else the VHDL entity nothing of it instantiates, which
        // the Verilog then instantiates by its name in lower case)
        script = "ghdl --std=08";
        for (const std::string& f : vhdl) script += " " + yq(f);
        script += " -e";
        if (verilog.empty() && !top.empty()) script += " " + yq(top);
        script += "; ";
    }
    if (verilog.empty()) return whole(std::move(script));
    if (slang) {
        script += "read_slang --keep-hierarchy";  // (else slang inlines the submodules: no boxes to go into)
        for (const std::string& i : incdirs) script += " -I " + yq(i);
        for (const std::string& d : defines) script += " -D " + yq(d);
        if (vhdl.empty() && !top.empty()) script += " --top " + yq(top);
        if (!vhdl.empty()) script += " --ignore-unknown-modules";  // (the VHDL entities: GHDL's, already read)
    } else {
        script += "read_verilog -sv";
        for (const std::string& i : incdirs) script += " -I" + joined(i);
        for (const std::string& d : defines) script += " -D" + joined(d);
    }
    for (const std::string& f : verilog) script += " " + yq(f);
    return whole(script + "; ");
}

std::string yosys_failed(std::string_view said) {
    std::string own, crash;
    while (!said.empty()) {
        const size_t end = said.find('\n');
        const std::string line(str_trim(said.substr(0, end)));
        said.remove_prefix(end == std::string_view::npos ? said.size() : end + 1);
        // (GHDL's "a.vhd:4:8:error: ..." and slang's "a.sv:4:8: error: ...",
        // before yosys's own "ERROR: vhdl import failed.")
        const size_t at = line.find("error: ");
        if (at != std::string::npos && at > 0 && own.empty() && (line[at - 1] == ':' || (at > 1 && line[at - 1] == ' ' && line[at - 2] == ':')))
            return std::string(str_trim(line.substr(0, at))) + " " + line.substr(at + 7);
        // (its own: "ERROR: ...", and "a.v:3: ERROR: ..." of a place)
        if (const size_t e = line.find("ERROR: "); e != std::string::npos && own.empty()) own = line.substr(0, e) + line.substr(e + 7);
        if (line.starts_with("raised ") && crash.empty()) crash = "GHDL's plugin crashed in it (" + line.substr(7) + ")";
    }
    return own.empty() ? crash : own;
}

bool yosys_crashed(int code, std::string_view err) { return code >= 128 || err.find("ERROR: Assert `") != std::string_view::npos; }

YosysDesign yosys_design(const std::string& root, std::vector<std::string> files, std::vector<std::string> incdirs, std::vector<std::string> defines, std::string top) {
    YosysDesign d{.host = {}, .root = root, .files = std::move(files), .incdirs = std::move(incdirs), .defines = std::move(defines), .top = std::move(top)};
    if (all_vhdl(d.files)) d.top = str_lower(d.top);
    if (std::string there; split_remote(root, &d.host, &there)) {
        d.root = there;
        for (std::vector<std::string>* list : {&d.files, &d.incdirs})
            for (std::string& f : *list)
                if (std::string h, t; split_remote(f, &h, &t)) f = t;
    }
    return d;
}

Yosys::Yosys(Run run) : run_(run ? std::move(run) : run_there) {}

std::optional<bool> Yosys::has(const YosysDesign& d, const std::string& command, bool plugin, const std::stop_token& stop, std::string* why) {
    // (yosys says "No such command or cell type: read_slang" and still ends
    // well, and -q keeps even that back: asked without it.)
    std::vector<std::string> argv = {"yosys"};
    if (plugin) argv.insert(argv.end(), {"-m", command});
    argv.insert(argv.end(), {"-p", "help " + command});
    const EngineSaid said = run_(d.host, d.root, std::move(argv), stop);
    if (*why = not_run(said.exit, d.host); !why->empty()) return std::nullopt;
    return said.exit.code == 0 && (said.out + said.err).find("No such command") == std::string::npos;
}

std::optional<bool> Yosys::reads_slang(const YosysDesign& d, const std::stop_token& stop, std::string* why) {
    {
        std::lock_guard l(mu_);
        if (const auto it = slang_.find(d.host); it != slang_.end()) return it->second;
    }
    const std::optional<bool> reads = has(d, "read_slang", false, stop, why);
    if (!reads) return std::nullopt;
    std::lock_guard l(mu_);
    slang_[d.host] = *reads;
    return reads;
}

std::optional<Yosys::Ghdl> Yosys::reads_vhdl(const YosysDesign& d, const std::stop_token& stop, std::string* why) {
    {
        std::lock_guard l(mu_);
        if (const auto it = ghdl_.find(d.host); it != ghdl_.end()) return it->second;
    }
    Ghdl reads = Ghdl::kPlugin;
    std::optional<bool> it_does = has(d, "ghdl", true, stop, why);
    if (it_does && !*it_does) reads = Ghdl::kBuiltIn, it_does = has(d, "ghdl", false, stop, why);  // (as some distributions build it)
    if (!it_does) return std::nullopt;
    if (!*it_does) return Ghdl::kNone;
    std::lock_guard l(mu_);
    ghdl_[d.host] = reads;
    return reads;
}

bool Yosys::netlist(const YosysDesign& d, const std::string& passes, const std::stop_token& stop, Netlist* out, std::string* own_reader, std::string* why) {
    const std::optional<bool> slang = reads_slang(d, stop, why);
    if (!slang) return false;
    const std::string there = d.host.empty() ? "here" : "on " + d.host;
    *own_reader = *slang || all_vhdl(d.files) ? std::string() : "read_slang is not in the yosys " + there;
    std::vector<std::string> argv = {"yosys", "-q"};
    if (any_vhdl(d.files)) {
        const std::optional<Ghdl> ghdl = reads_vhdl(d, stop, why);
        if (!ghdl) return false;
        if (*ghdl == Ghdl::kNone) {
            *why = "The design has VHDL sources, and the yosys " + there +
                   " cannot read VHDL: that takes GHDL's yosys plugin (ghdl-yosys-plugin, loaded as yosys -m ghdl), which the OSS CAD Suite includes. "
                   "Install it, or list only Verilog sources in the file list to see that part";
            return false;
        }
        if (*ghdl == Ghdl::kPlugin) argv.insert(argv.end(), {"-m", "ghdl"});
    }
    const std::optional<std::string> read = hdl_yosys_read(d.files, d.incdirs, d.defines, d.top, *slang, why);
    if (!read) return false;
    auto made = [&](const std::string& script) {
        std::vector<std::string> words = argv;
        words.insert(words.end(), {"-p", script + passes + "; write_json -compat-int"});
        return run_(d.host, d.root, std::move(words), stop);
    };
    EngineSaid said = made(*read);
    if (*why = not_run(said.exit, d.host); !why->empty()) return false;
    std::string before;
    if (said.exit.code != 0 && *slang && !all_vhdl(d.files) && yosys_crashed(said.exit.code, said.err)) {
        // (Not the design's fault, but read_slang's: yosys 0.71's stops at an
        // assertion where a name is $1, as Amaranth's Verilog has them. Its
        // own reader may still read it.)
        const std::string crash = yosys_failed(said.err + "\n" + said.out);
        std::string no;
        if (const std::optional<std::string> own = hdl_yosys_read(d.files, d.incdirs, d.defines, d.top, false, &no)) {
            *own_reader = "read_slang crashes on it in the yosys " + there;
            before = "its read_slang crashed" + (crash.empty() ? std::string() : " (" + crash + ")") + ", and its own reader said";
            said = made(*own);
            if (*why = not_run(said.exit, d.host); !why->empty()) return false;
        }
    }
    if (said.exit.code != 0) {
        const std::string reason = yosys_failed(said.err + "\n" + said.out);
        *why = "yosys could not make the netlist" + (before.empty() ? "" : ": " + before) + (reason.empty() ? "" : ": " + reason);
        return false;
    }
    std::string wrong;
    if (!netlist_parse(std::move(said.out), out, &wrong)) return *why = "yosys's netlist could not be read: " + wrong, false;
    return true;
}

}  // namespace blit
