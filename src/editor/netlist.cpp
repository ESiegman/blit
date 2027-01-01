#include "netlist.hpp"

#include <cstdio>
#include <cstdlib>
#include <utility>

#include "json.hpp"

namespace blit {

namespace {

NlDir dir_of(std::string_view d) { return d == "output" ? NlDir::kOut : d == "inout" ? NlDir::kInOut : NlDir::kIn; }

std::vector<i64> bits_of(const json::Value& v) {
    std::vector<i64> out;
    out.reserve(v.size());
    for (const json::Value b : v) {
        if (b.is_number()) {
            out.push_back(b.integer());
            continue;
        }
        const std::string_view s = b.str();
        out.push_back(s == "0" ? kBit0 : s == "1" ? kBit1 : s == "z" ? kBitZ : kBitX);
    }
    return out;
}

std::string text_of(const json::Value& v) {
    if (v.is_number()) {
        const double d = v.number();
        const i64 i = v.integer();
        return static_cast<double>(i) == d ? std::to_string(i) : std::to_string(d);
    }
    return std::string(v.str());
}

// "$paramod\counter\W=s32'00000000000000000000000000001000\D=..." as
// "counter #(W=8, D=...)": its hdlname, or the name after $paramod\.
std::string shown_of(std::string_view name, std::string_view hdlname) {
    if (!name.starts_with("$paramod")) {
        if (!hdlname.empty()) return std::string(hdlname);
        if (name.starts_with('\\')) name.remove_prefix(1);
        // (yosys-slang names each elaborated module after an instance of it,
        // `counter$top.u_cnt`: the module's own name is the part before.)
        if (const size_t d = name.find('$'); d != std::string_view::npos && d > 0) name = name.substr(0, d);
        return std::string(name);
    }
    std::vector<std::string_view> parts;
    size_t at = 0;
    while (at <= name.size()) {
        size_t bs = name.find('\\', at);
        if (bs == std::string_view::npos) bs = name.size();
        parts.push_back(name.substr(at, bs - at));
        at = bs + 1;
    }
    std::string base = parts.size() > 1 ? std::string(parts[1]) : std::string(name);
    if (!hdlname.empty()) base = hdlname;
    std::string params;
    for (size_t i = 2; i < parts.size(); ++i) {
        const std::string_view p = parts[i];
        const size_t eq = p.find('=');
        if (eq == std::string_view::npos) continue;
        std::string_view v = p.substr(eq + 1);
        // ("s32'0...1000": a sized constant, its bits after the quote)
        if (const size_t q = v.find('\''); q != std::string_view::npos) v = v.substr(q + 1);
        params += (params.empty() ? "" : ", ") + std::string(p.substr(0, eq)) + "=" + netlist_param_text(v);
    }
    return params.empty() ? base : base + " #(" + params + ")";
}

}  // namespace

std::string netlist_param_text(std::string_view value) {
    if (value.empty() || value.size() > 64) return std::string(value);
    for (const char c : value)
        if (c != '0' && c != '1') return std::string(value);  // (a string parameter, or one with x and z)
    u64 n = 0;
    for (const char c : value) n = n * 2 + static_cast<u64>(c - '0');
    return std::to_string(n);
}

const NlNet* NlModule::net_of(i64 bit) const {
    const NlNet* hidden = nullptr;
    for (const NlNet& n : nets)
        for (const i64 b : n.bits)
            if (b == bit) {
                if (!n.hidden) return &n;
                if (!hidden) hidden = &n;
                break;
            }
    return hidden;
}

NlNets::NlNets(const NlModule& m) {
    for (const NlNet& n : m.nets)
        for (const i64 b : n.bits)
            if (const auto [it, fresh] = by_bit_.try_emplace(b, &n); !fresh && it->second->hidden && !n.hidden) it->second = &n;
}

const NlModule* Netlist::find(std::string_view name) const {
    for (const NlModule& m : modules)
        if (m.name == name) return &m;
    for (const NlModule& m : modules)
        if (m.shown == name) return &m;
    return nullptr;
}

bool netlist_parse(std::string json_text, Netlist* out, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::move(json_text))) return *why = "not JSON", false;
    const json::Value root = doc.root();
    const json::Value mods = root["modules"];
    if (!mods.is_object()) return *why = "not a yosys netlist (no modules)", false;
    Netlist& nl = *out;
    nl.creator = root["creator"].str();
    for (const json::Value mv : mods) {
        NlModule m;
        m.name = mv.key();
        const json::Value attrs = mv["attributes"];
        m.src = attrs["src"].str();
        m.top = attrs["top"].integer() != 0 || attrs["top"].str() == "00000000000000000000000000000001";
        m.blackbox = attrs["blackbox"].exists() && (attrs["blackbox"].integer() != 0 || attrs["blackbox"].str().find('1') != std::string_view::npos);
        m.shown = shown_of(m.name, attrs["hdlname"].str());
        for (const json::Value pv : mv["ports"]) {
            NlPort p;
            p.name = pv.key();
            p.dir = dir_of(pv["direction"].str());
            p.bits = bits_of(pv["bits"]);
            p.upto = pv["upto"].integer() != 0;
            p.is_signed = pv["signed"].integer() != 0;
            p.offset = pv["offset"].integer();
            m.ports.push_back(std::move(p));
        }
        for (const json::Value cv : mv["cells"]) {
            NlCell c;
            c.name = cv.key();
            c.type = cv["type"].str();
            c.hidden = cv["hide_name"].integer() != 0 || c.name.starts_with('$');
            c.src = netlist_statement(cv["attributes"]["src"].str());
            for (const json::Value a : cv["attributes"])
                if (a.key() != "src") c.attrs[std::string(a.key())] = text_of(a);
            for (const json::Value pv : cv["parameters"]) c.params.emplace_back(std::string(pv.key()), text_of(pv));
            const json::Value dirs = cv["port_directions"];
            for (const json::Value conn : cv["connections"]) {
                NlConn k;
                k.port = conn.key();
                k.dir = dir_of(dirs[k.port].str());
                k.bits = bits_of(conn);
                c.conns.push_back(std::move(k));
            }
            m.cells.push_back(std::move(c));
        }
        for (const json::Value nv : mv["netnames"]) {
            NlNet n;
            n.name = nv.key();
            n.hidden = nv["hide_name"].integer() != 0 || n.name.starts_with('$');
            n.bits = bits_of(nv["bits"]);
            for (const json::Value a : nv["attributes"]) {
                if (a.key() == "src") n.src = a.str();
                else n.attrs[std::string(a.key())] = text_of(a);
            }
            m.nets.push_back(std::move(n));
        }
        nl.modules.push_back(std::move(m));
    }
    for (NlModule& m : nl.modules)
        for (NlCell& c : m.cells) c.submodule = nl.find(c.type) != nullptr;
    return true;
}

std::string_view netlist_statement(std::string_view src) {
    std::string_view best;
    std::pair<long, long> most{-1, -1};  // lines, then columns
    for (std::string_view rest = src; !rest.empty();) {
        const size_t bar = rest.find('|');
        const std::string_view one = rest.substr(0, bar);
        rest = bar == std::string_view::npos ? std::string_view() : rest.substr(bar + 1);
        const std::string at(one.substr(one.rfind(':') + 1));
        long line = 0, col = 0, line_end = 0, col_end = 0;
        const int n = std::sscanf(at.c_str(), "%ld.%ld-%ld.%ld", &line, &col, &line_end, &col_end);
        const std::pair<long, long> covers = n == 4 ? std::pair{line_end - line, line_end == line ? col_end - col : 0} : std::pair{0L, 0L};
        if (covers > most) most = covers, best = one;
    }
    return best;
}

bool netlist_src(std::string_view src, std::string* file, u32* line, u32* col) {
    if (const size_t bar = src.find('|'); bar != std::string_view::npos) src = src.substr(0, bar);
    // (file:LINE.COL-LINE.COL; the file may have colons of its own)
    const size_t dash = src.rfind('-');
    std::string_view head = dash != std::string_view::npos && dash > src.rfind(':') ? src.substr(0, dash) : src;
    const size_t colon = head.rfind(':');
    if (colon == std::string_view::npos || colon == 0) return false;
    const std::string_view lc = head.substr(colon + 1);
    char* end = nullptr;
    const std::string lcs(lc);
    const long l = std::strtol(lcs.c_str(), &end, 10);
    if (end == lcs.c_str() || l <= 0) return false;
    long c = 0;
    if (*end == '.') c = std::strtol(end + 1, nullptr, 10);
    if (file) *file = std::string(head.substr(0, colon));
    if (line) *line = static_cast<u32>(l);
    if (col) *col = static_cast<u32>(c > 0 ? c : 0);
    return true;
}

}  // namespace blit
