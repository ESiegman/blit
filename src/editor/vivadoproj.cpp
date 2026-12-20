#include "vivadoproj.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

#include "xmltree.hpp"

namespace blit {

namespace {

// An attribute's value in a tag's text (Name="x"), "" if it has none.
std::string xml_attr(std::string_view tag, std::string_view name) {
    for (size_t at = tag.find(name); at != std::string_view::npos; at = tag.find(name, at + 1)) {
        if (at > 0 && tag[at - 1] != ' ' && tag[at - 1] != '\t' && tag[at - 1] != '\n') continue;
        size_t q = at + name.size();
        if (q + 1 >= tag.size() || tag[q] != '=' || (tag[q + 1] != '"' && tag[q + 1] != '\'')) continue;
        const char quote = tag[q + 1];
        const size_t e = tag.find(quote, q + 2);
        if (e == std::string_view::npos) return {};
        return xml_unescape(tag.substr(q + 2, e - q - 2));
    }
    return {};
}

}  // namespace

Xpr xpr_read(std::string_view text, const std::string& dir, const std::string& name) {
    Xpr x;
    std::string set_type;  // (the FileSet the tags are in: DesignSrcs, Constrs, SimulationSrcs, BlockSrcs)
    auto path_of = [&](std::string p) {
        for (const auto& [var, with] : {std::pair<std::string, std::string>{"$PPRDIR", dir}, {"$PSRCDIR", dir + "/" + name + ".srcs"}})
            if (p.starts_with(var)) p = with + p.substr(var.size());
        if (!p.starts_with("/")) p = dir + "/" + p;
        // (a/b/../c made a/c)
        std::vector<std::string> parts;
        for (size_t at = 0; at <= p.size();) {
            const size_t sl = std::min(p.find('/', at), p.size());
            const std::string part = p.substr(at, sl - at);
            if (part == "..") {
                if (!parts.empty()) parts.pop_back();
            } else if (part != "." && !(part.empty() && !parts.empty())) {
                parts.push_back(part);
            }
            at = sl + 1;
        }
        std::string out;
        for (size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + parts[i];
        return out.empty() ? std::string("/") : out;
    };
    for (size_t at = text.find('<'); at != std::string_view::npos; at = text.find('<', at + 1)) {
        const size_t end = text.find('>', at);
        if (end == std::string_view::npos) break;
        const std::string_view tag = text.substr(at + 1, end - at - 1);
        if (tag.starts_with("FileSet ")) {
            set_type = xml_attr(tag, "Type");
        } else if (tag.starts_with("/FileSet")) {
            set_type.clear();
        } else if (tag.starts_with("File ")) {
            const std::string p = path_of(xml_attr(tag, "Path"));
            const std::string e = p.substr(p.rfind('.') == std::string::npos ? p.size() : p.rfind('.'));
            if (e == ".xci") x.ips.push_back(p);
            else if (e == ".bd") x.bds.push_back(p);
            else if (set_type == "Constrs" && (e == ".xdc" || e == ".sdc")) x.constraints.push_back(p);
            else if (set_type == "DesignSrcs" && (e == ".v" || e == ".sv" || e == ".vhd" || e == ".vhdl" || e == ".vh" || e == ".svh")) x.sources.push_back(p);
            else if (set_type == "SimulationSrcs" && (e == ".v" || e == ".sv" || e == ".vhd" || e == ".vhdl")) x.sim.push_back(p);
            else if (!set_type.empty()) x.other.push_back(p);
        } else if (tag.starts_with("Option ")) {
            const std::string n = xml_attr(tag, "Name"), v = xml_attr(tag, "Val");
            if (n == "Part" && x.part.empty()) x.part = v;
            else if (n == "TopModule" && set_type == "DesignSrcs" && x.top.empty()) x.top = v;
            else if (n == "TopModule" && set_type == "SimulationSrcs" && x.sim_top.empty()) x.sim_top = v;
            else if ((n == "VerilogDir" || n == "IncludeDirs") && set_type == "DesignSrcs") {
                // (each folder: $PPRDIR/../inc, or [file normalize "$PPRDIR/../inc"]; several, space between)
                std::string w = v;
                for (const char* drop : {"[file normalize", "]", "\"", "{", "}"})
                    for (size_t k; (k = w.find(drop)) != std::string::npos;) w.erase(k, std::strlen(drop));
                for (size_t k = 0; k < w.size();) {
                    const size_t sp = std::min(w.find(' ', k), w.size());
                    if (sp > k) x.incdirs.push_back(path_of(w.substr(k, sp - k)));
                    k = sp + 1;
                }
            } else if (n == "VerilogDefine" && set_type == "DesignSrcs") {
                for (size_t k = 0; k < v.size();) {
                    const size_t sp = std::min(v.find(' ', k), v.size());
                    if (sp > k) x.defines.push_back(v.substr(k, sp - k));
                    k = sp + 1;
                }
            }
        }
    }
    return x;
}

}  // namespace blit
