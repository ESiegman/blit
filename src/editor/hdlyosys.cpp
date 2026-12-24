#include "hdlyosys.hpp"

#include "hdlindex.hpp"
#include "missing.hpp"

namespace blit {

std::optional<std::string> yosys_word(const std::string& s) {
    if (s.empty() || s.find_first_of("\"\r\n") != std::string::npos || s.find('\0') != std::string::npos) return std::nullopt;
    // (one starting so is a comment, a shell command, an option or a here document)
    return s.find_first_of(" \t;") == std::string::npos && !std::string_view("#!:-<").contains(s[0]) ? s : "\"" + s + "\"";
}

bool hdl_has_vhdl(const std::vector<std::string>& files) {
    for (const std::string& f : files)
        if (vhdl_source_name(f)) return true;
    return false;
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

int yosys_ghdl(const YosysRun& run, const std::string& host, std::string* why) {
    std::string out, err;
    EngineExit ex = run({"yosys", "-m", "ghdl", "-p", "help ghdl"}, &out, &err);
    if (!ex.started || ex.code == 127) {
        *why = not_installed("yosys", host);
        return -1;
    }
    if (ex.code == 0 && (out + err).find("No such command") == std::string::npos) return 2;
    out.clear(), err.clear();
    ex = run({"yosys", "-p", "help ghdl"}, &out, &err);  // (a yosys with GHDL built in, as some distributions build it)
    if (ex.started && ex.code == 0 && (out + err).find("No such command") == std::string::npos) return 1;
    *why = yosys_no_ghdl(host);
    return 0;
}

std::string yosys_no_ghdl(const std::string& host) {
    return std::string("The design has VHDL sources, and the yosys ") + (host.empty() ? "here" : "on " + host) +
           " cannot read VHDL: that takes GHDL's yosys plugin (ghdl-yosys-plugin, loaded as yosys -m ghdl), which the OSS CAD Suite includes. "
           "Install it, or list only Verilog sources in the file list to see that part";
}

}  // namespace blit
