#include "hdllint.hpp"
#include "amdtools.hpp"

#include <algorithm>
#include <set>
#include <string_view>
#include <utility>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

std::vector<BuildProblem> lint_gcc_lines(const std::string& out, const std::string& dir) {
    std::vector<BuildProblem> found;
    size_t at = 0;
    while (at < out.size()) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        std::string_view l(out.data() + at, nl - at);
        at = nl + 1;
        BuildProblem b;
        b.severity = 2;
        // (The file is the line from its start, spaces in its path and all, but for what a tool puts before it.)
        const auto spaces = [&] { l.remove_prefix(std::min(l.find_first_not_of(" \t"), l.size())); };
        spaces();
        for (const std::string_view before : {"Fail: ", "In file included from ", "--> ", "> "})
            if (l.starts_with(before)) {
                l.remove_prefix(before.size());
                spaces();
                break;
            }
        // (a file of an HDL's, then :line:col)
        size_t c1 = std::string_view::npos;
        for (const std::string_view ext : {".sv:", ".svh:", ".v:", ".vh:", ".vhd:", ".vhdl:"})
            if (const size_t e = l.find(ext); e != std::string_view::npos && (c1 == std::string_view::npos || e + ext.size() - 1 < c1)) c1 = e + ext.size() - 1;
        if (c1 == std::string_view::npos) continue;
        // (Words before it all the same, "error: top.sv:3:5": after those.)
        const size_t said = l.substr(0, c1).rfind(": ");
        const size_t start = said == std::string_view::npos ? 0 : said + 2;
        size_t k = c1 + 1;
        u32 line = 0, col = 0;
        while (k < l.size() && l[k] >= '0' && l[k] <= '9') line = line * 10 + static_cast<u32>(l[k++] - '0');
        if (!line) continue;
        if (k < l.size() && l[k] == ':') {
            ++k;
            while (k < l.size() && l[k] >= '0' && l[k] <= '9') col = col * 10 + static_cast<u32>(l[k++] - '0');
        }
        std::string_view m = l.substr(std::min(k, l.size()));
        while (!m.empty() && (m.front() == ':' || m.front() == ' ')) m.remove_prefix(1);
        for (const auto& [word, sev] : {std::pair<std::string_view, u8>{"fatal error:", 1}, {"fatal:", 1}, {"error:", 1}, {"warning:", 2}, {"note:", 3}})
            if (m.starts_with(word)) {
                b.severity = sev;
                m.remove_prefix(word.size());
                break;
            }
        if (b.severity == 3) continue;  // (a note about the line before)
        while (!m.empty() && m.front() == ' ') m.remove_prefix(1);
        if (m.ends_with("]"))  // (slang's [-Wcode])
            if (const size_t open = m.rfind(" [-W"); open != std::string_view::npos) b.code = std::string(m.substr(open + 4, m.size() - open - 5)), m = m.substr(0, open);
        std::string path(l.substr(start, c1 - start));
        b.path = path.starts_with('/') ? path : dir + "/" + path;
        b.line = line, b.col = col;
        b.message = std::string(m);
        if (!b.message.empty()) found.push_back(std::move(b));
    }
    return found;
}

std::vector<BuildProblem> lint_lines(const std::string& out, const std::string& dir, bool verilator) {
    std::vector<BuildProblem> found;
    size_t at = 0;
    while (at < out.size()) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        std::string_view l(out.data() + at, nl - at);
        at = nl + 1;
        BuildProblem b;
        if (verilator) {
            if (!l.starts_with("%Warning") && !l.starts_with("%Error")) continue;
            b.severity = l.starts_with("%Error") ? 1 : 2;
            const size_t colon = l.find(": ");
            if (colon == std::string_view::npos) continue;
            if (const size_t dash = l.find('-'); dash < colon) b.code = std::string(l.substr(dash + 1, colon - dash - 1));
            l.remove_prefix(colon + 2);
        } else {
            b.severity = 2;
        }
        // (file:line:col: message)
        const size_t c1 = l.find(':');
        if (c1 == std::string_view::npos || c1 == 0) continue;
        size_t k = c1 + 1;
        u32 line = 0, col = 0;
        while (k < l.size() && l[k] >= '0' && l[k] <= '9') line = line * 10 + static_cast<u32>(l[k++] - '0');
        if (!line || k >= l.size() || l[k] != ':') continue;
        ++k;
        while (k < l.size() && l[k] >= '0' && l[k] <= '9') col = col * 10 + static_cast<u32>(l[k++] - '0');
        while (k < l.size() && l[k] != ':') ++k;  // (verible's -col)
        if (k + 1 >= l.size()) continue;
        std::string path(l.substr(0, c1));
        b.path = path.starts_with('/') ? path : dir + "/" + path;
        b.line = line, b.col = col;
        std::string_view m = l.substr(k + 1);
        while (!m.empty() && m.front() == ' ') m.remove_prefix(1);
        if (!verilator && m.ends_with("]")) {  // (verible's rule, its code)
            if (const size_t open = m.rfind('['); open != std::string_view::npos) {
                b.code = std::string(m.substr(open + 1, m.size() - open - 2));
                m = m.substr(0, open);
                if (const size_t style = m.rfind(" [Style:"); style != std::string_view::npos) m = m.substr(0, style);
                while (!m.empty() && m.back() == ' ') m.remove_suffix(1);
            }
        }
        b.message = std::string(m);
        found.push_back(std::move(b));
    }
    return found;
}

// ---------------------------------------------------------------- AMD's own modules

std::string lint_vendor_sh(const std::string& root) {
    // (Each line: "blit-lint: core NAME", "blit-lint: library PATH", "blit-lint: amd".)
    return "root=" + sh_word(root) + "; found=$(find \"$root\" -maxdepth 9 \\( -name '*.xci' -o -name '*_stub.v' -o -name '*.xdc' -o -name '*.xpr' \\) ! -path \"$root/.*\" 2>/dev/null | sort); "
           "amd_said=; set --; while IFS= read -r f; do case $f in "
           "*.xci) n=${f##*/}; amd_said=1; echo \"blit-lint: core ${n%.xci}\";; "
           "*_stub.v) n=${f##*/}; n=${n%_stub.v}; case $found in *\"/$n.xci\"*) echo \"blit-lint: library $f\"; set -- \"$@\" -v \"$f\";; esac;; "
           "?*) amd_said=1;; esac; done <<BLIT_FOUND\n$found\nBLIT_FOUND\n"
           "[ -z \"$amd_said\" ] || echo 'blit-lint: amd'; ";
}

std::string lint_verilator_sh(const std::string& root, const std::string& options, const std::string& files) {
    return "command -v verilator >/dev/null 2>&1 || exit 127; " + amd_function() + "lint() { verilator " + options + " \"$@\" " + files + " 2>&1; }; "
           "out=$(lint); case $out in *'Cannot find file containing module'*) " + lint_vendor_sh(root) +
           "if [ -n \"$amd_said\" ]; then v=$(amd vivado); v=${v%/bin/vivado}/data/verilog/src/unisim_comp.v; "
           "[ ! -f \"$v\" ] || { echo \"blit-lint: library $v\"; set -- \"$@\" -v \"$v\"; }; fi; "
           "[ $# = 0 ] || out=$(lint \"$@\");; esac; printf '%s\\n' \"$out\"";
}

bool amd_primitive(std::string_view m) {
    // (UG953's and UG974's lists of them, by how their names start.)
    static constexpr std::string_view kStarts[] = {"BUFG", "BUFH", "BUFIO", "BUFMR", "BUFR", "BUFCE", "IBUF", "OBUF", "IOBUF", "MMCM", "PLLE", "DPLL", "RAMB", "FIFO18E", "FIFO36E", "URAM288", "SRL16", "SRLC", "DSP48E",
                                                   "DSP58", "ISERDES", "OSERDES", "IDELAY", "ODELAY", "IDDR", "ODDR", "GTPE", "GTXE", "GTHE", "GTYE", "GTYP", "CARRY", "CFGLUT", "LUT6CY", "STARTUPE", "ICAPE", "BSCANE",
                                                   "DNA_PORT", "FRAME_ECCE", "USR_ACCESSE", "XADC", "SYSMON", "PCIE_2_1", "PCIE_3_0", "PCIE4", "HARD_SYNC", "PS7", "PS8", "xpm_"};
    static constexpr std::string_view kNames[] = {"FDRE", "FDSE", "FDCE", "FDPE", "LDCE", "LDPE", "LUT1", "LUT2", "LUT3", "LUT4", "LUT5", "LUT6", "LUT6_2", "LUT6_D", "LUT6_L", "MUXF7", "MUXF8", "MUXF9", "VCC", "GND", "PULLUP",
                                                  "PULLDOWN", "KEEPER", "AND2B1L", "OR2L", "INV", "RAM32M", "RAM64M", "RAM32X1S", "RAM32X1D", "RAM64X1S", "RAM64X1D", "RAM128X1S", "RAM128X1D", "RAM256X1S", "RAM256X1D"};
    return std::ranges::any_of(kStarts, [&](std::string_view s) { return m.starts_with(s); }) || std::ranges::find(kNames, m) != std::end(kNames);
}

void lint_vendor(const std::string& out, const std::string& dir, std::vector<BuildProblem>* found) {
    std::set<std::string, std::less<>> cores, files;
    bool amd = false;
    for (std::string_view l : str_split(out, '\n')) {
        constexpr std::string_view kMark = "blit-lint: ", kCore = "core ", kLibrary = "library ";
        if (!l.starts_with(kMark)) continue;
        l.remove_prefix(kMark.size());
        if (l == "amd") amd = true;
        else if (l.starts_with(kCore)) cores.emplace(l.substr(kCore.size()));
        else if (l.starts_with(kLibrary)) files.emplace(l[kLibrary.size()] == '/' ? std::string(l.substr(kLibrary.size())) : dir + "/" + std::string(l.substr(kLibrary.size())));
    }
    std::erase_if(*found, [&](const BuildProblem& b) {
        if (files.contains(b.path)) return true;
        if (b.message.find("Cannot find file containing module") == std::string::npos && b.code != "unknown-module") return false;
        const size_t from = b.message.find('\''), to = b.message.rfind('\'');
        if (from == std::string::npos || to <= from + 1) return false;
        const std::string module = b.message.substr(from + 1, to - from - 1);
        return cores.contains(module) || (amd && amd_primitive(module));
    });
}

}  // namespace blit
