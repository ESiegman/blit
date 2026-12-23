#include "cosim.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>

#include "compat.hpp"
#include "hdlexpr.hpp"
#include "json.hpp"
#include "rtlwidth.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// blit's sources for the two processes (src/editor/cosim/), written into
// each run's folder.
#if BLIT_HAS_EMBED
constexpr char kHeader[] = {
#embed "cosim/blit_cosim.h" suffix(, )
    0};
constexpr char kFirmware[] = {
#embed "cosim/blit_cosim.c" suffix(, )
    0};
constexpr char kArm64[] = {
#embed "cosim/blit_cosim_arm64.h" suffix(, )
    0};
constexpr char kSimulator[] = {
#embed "cosim/blit_cosim_sim.c" suffix(, )
    0};
constexpr char kMaster[] = {
#embed "cosim/blit_cosim.sv" suffix(, )
    0};
#else
constexpr char kHeader[] = {
#include "embed/blit_cosim.h.inc"
    0};
constexpr char kFirmware[] = {
#include "embed/blit_cosim.c.inc"
    0};
constexpr char kArm64[] = {
#include "embed/blit_cosim_arm64.h.inc"
    0};
constexpr char kSimulator[] = {
#include "embed/blit_cosim_sim.c.inc"
    0};
constexpr char kMaster[] = {
#include "embed/blit_cosim.sv.inc"
    0};
#endif

constexpr int kPeriodNs = 10;
constexpr u32 kQuantum = 100;  // the clocks the firmware may run ahead by (blit_cosim.c)

std::string word(std::string_view w) { return sh_word(w, "+=,@%"); }
std::string words(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& w : v) out += " " + word(w);
    return out;
}

std::string hex(u64 v) {
    char b[32];
    std::snprintf(b, sizeof b, "0x%08llx", static_cast<unsigned long long>(v));
    return b;
}

bool number(std::string_view s, u64* v) {
    std::string t;
    for (const char c : str_trim(s))
        if (c != '_') t += c;
    while (!t.empty() && (t.back() == 'u' || t.back() == 'U' || t.back() == 'l' || t.back() == 'L')) t.pop_back();
    if (t.empty() || !std::isdigit(static_cast<unsigned char>(t[0]))) return false;
    char* end = nullptr;
    *v = std::strtoull(t.c_str(), &end, 0);
    return !*end;
}

bool ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string_view base_name(std::string_view p) { return p.substr(p.rfind('/') + 1); }

bool is_cxx(std::string_view p) {
    return p.ends_with(".cpp") || p.ends_with(".cc") || p.ends_with(".cxx") || p.ends_with(".C");
}

// A C source with its comments and strings blank.
std::string code_of(std::string_view s) {
    std::string out(s);
    for (size_t i = 0; i < out.size();) {
        size_t e = i + 1;
        if (out[i] == '/' && e < out.size() && out[e] == '/') e = std::min(out.find('\n', i), out.size());
        else if (out[i] == '/' && e < out.size() && out[e] == '*') e = std::min(out.find("*/", i + 2), out.size() - 2) + 2;
        else if (out[i] == '"' || out[i] == '\'') {
            while (e < out.size() && out[e] != out[i] && out[e] != '\n') e += out[e] == '\\' ? 2 : 1;
            e = std::min(e + 1, out.size());
        } else {
            ++i;
            continue;
        }
        for (; i < e; ++i)
            if (out[i] != '\n') out[i] = ' ';
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------- .blit/cosim.json

bool cosims_read(std::string_view text, Cosims* out, std::string* why) {
    *out = {};
    json::Doc doc;
    if (!doc.parse(std::string(text))) return *why = "not JSON (at " + doc.error_where() + ")", false;
    const json::Value r = doc.root();
    out->active = std::string(r["active"].str());
    if (!r["configs"].is_array()) return *why = "no \"configs\" list", false;
    auto list = [](json::Value v) {
        std::vector<std::string> o;
        if (v.is_string()) o.emplace_back(v.str());
        for (const json::Value x : v)
            if (x.is_string()) o.emplace_back(x.str());
        return o;
    };
    auto value = [](json::Value v, u64* n) { return v.is_string() ? number(v.str(), n) : (*n = static_cast<u64>(v.integer(0)), v.is_number()); };
    for (const json::Value j : r["configs"]) {
        Cosim c;
        c.name = std::string(j["name"].str());
        if (c.name.empty()) return *why = "a co-simulation without its \"name\"", false;
        if (c.name.find('/') != std::string::npos || c.name.starts_with('.')) return *why = c.name + ": its name is a folder's: no / in it, no . before it", false;
        const json::Value d = j["design"], f = j["firmware"];
        c.design.name = c.name;
        c.design.tool = sim_tool_canon(d["simulator"].str());
        if (c.design.tool.empty()) return *why = c.name + ": the design's \"simulator\" is one of verilator, icarus, questa, xcelium, vcs, xsim", false;
        c.design.filelists = list(d["filelists"]);
        c.design.files = list(d["files"]);
        c.design.defines = list(d["defines"]);
        c.design.incdirs = list(d["incdirs"]);
        c.design.plusargs = list(d["plusargs"]);
        c.design.options = list(d["options"]);
        c.design.run_options = list(d["run_options"]);
        c.design.top = std::string(d["top"].str());
        c.design.bin = std::string(d["bin"].str());
        if (c.design.top.empty()) return *why = c.name + ": the design has no \"top\" (the bench's module)", false;
        c.stop = std::string(d["stop"].str());
        c.sources = list(f["sources"]);
        c.incdirs = list(f["incdirs"]);
        c.defines = list(f["defines"]);
        c.cflags = list(f["cflags"]);
        c.ldflags = list(f["ldflags"]);
        if (!f["compiler"].str().empty()) c.compiler = std::string(f["compiler"].str());
        if (!f["cxx"].str().empty()) c.cxx = std::string(f["cxx"].str());
        c.build = std::string(f["build"].str());
        c.program = std::string(f["program"].str());
        c.args = std::string(f["args"].str());
        if (c.build.empty() == c.sources.empty()) return *why = c.name + ": the firmware is its \"sources\", or a \"build\" command and the \"program\" it makes", false;
        if (!c.build.empty() && c.program.empty()) return *why = c.name + ": which \"program\" the firmware's \"build\" makes is not said", false;
        for (const json::Value w : j["registers"]) {
            CosimWindow n;
            if (!value(w["base"], &n.base) || !value(w["size"], &n.size) || !n.size) return *why = c.name + ": registers are {\"base\": \"0x40000000\", \"size\": \"0x1000\"}", false;
            c.registers.push_back(n);
        }
        for (const json::Value i : j["interrupts"]) {
            CosimIrq q;
            q.line = static_cast<int>(i["line"].integer(0));
            q.handler = std::string(i["handler"].str());
            q.edge = i["edge"].boolean(false);
            if (q.line < 0 || q.line > 31 || q.handler.empty() || !std::ranges::all_of(q.handler, ident))
                return *why = c.name + ": interrupts are {\"line\": 0, \"handler\": \"timer_isr\"}, lines 0 to 31, a C function each", false;
            c.interrupts.push_back(std::move(q));
        }
        out->configs.push_back(std::move(c));
    }
    return true;
}

std::string cosims_text(const Cosims& c) {
    auto q = [](std::string_view s) { return json::quoted(s); };
    // (an object's members, those with something to say, as few lines as they take)
    struct Part {
        std::string text;
        size_t at = 0;
        void put(const std::string& key, const std::string& v) {
            if (!text.empty()) text += ",";
            if (text.size() + key.size() + v.size() - at > 110) text += "\n         ", at = text.size();
            text += " \"" + key + "\": " + v;
        }
    };
    auto list = [&](const std::vector<std::string>& v) {
        std::string o = "[";
        for (size_t i = 0; i < v.size(); ++i) o += (i ? ", " : "") + q(v[i]);
        return o + "]";
    };
    std::string out = "{\n";
    if (!c.active.empty()) out += "  \"active\": " + q(c.active) + ",\n";
    out += "  \"configs\": [";
    for (size_t i = 0; i < c.configs.size(); ++i) {
        const Cosim& s = c.configs[i];
        auto maybe = [&](Part& p, const char* key, const std::vector<std::string>& v) { if (!v.empty()) p.put(key, list(v)); };
        auto text = [&](Part& p, const char* key, const std::string& v, std::string_view usual = {}) { if (!v.empty() && v != usual) p.put(key, q(v)); };
        Part d, f;
        d.put("simulator", q(s.design.tool));
        text(d, "top", s.design.top);
        text(d, "bin", s.design.bin);
        maybe(d, "filelists", s.design.filelists);
        maybe(d, "files", s.design.files);
        maybe(d, "defines", s.design.defines);
        maybe(d, "incdirs", s.design.incdirs);
        maybe(d, "plusargs", s.design.plusargs);
        maybe(d, "options", s.design.options);
        maybe(d, "run_options", s.design.run_options);
        text(d, "stop", s.stop);
        maybe(f, "sources", s.sources);
        maybe(f, "incdirs", s.incdirs);
        maybe(f, "defines", s.defines);
        maybe(f, "cflags", s.cflags);
        maybe(f, "ldflags", s.ldflags);
        text(f, "compiler", s.compiler, "cc");
        text(f, "cxx", s.cxx, "c++");
        text(f, "build", s.build);
        text(f, "program", s.program);
        text(f, "args", s.args);
        out += std::string(i ? "," : "") + "\n    { \"name\": " + q(s.name) + ",\n      \"design\": {" + d.text + " },\n      \"firmware\": {" + f.text + " }";
        if (!s.registers.empty()) {
            out += ",\n      \"registers\": [";
            for (size_t k = 0; k < s.registers.size(); ++k) out += std::string(k ? ", " : "") + "{ \"base\": \"" + hex(s.registers[k].base) + "\", \"size\": \"" + hex(s.registers[k].size) + "\" }";
            out += "]";
        }
        if (!s.interrupts.empty()) {
            out += ",\n      \"interrupts\": [";
            for (size_t k = 0; k < s.interrupts.size(); ++k) {
                const CosimIrq& n = s.interrupts[k];
                out += std::string(k ? ", " : "") + "{ \"line\": " + std::to_string(n.line) + ", \"handler\": " + q(n.handler) + (n.edge ? ", \"edge\": true }" : " }");
            }
            out += "]";
        }
        out += " }";
    }
    return out + (c.configs.empty() ? "]\n}\n" : "\n  ]\n}\n");
}

const Cosim* cosim_find(const Cosims& c, std::string_view name) {
    for (const Cosim& s : c.configs)
        if (s.name == (name.empty() ? std::string_view(c.active) : name)) return &s;
    return name.empty() && !c.configs.empty() ? &c.configs.front() : nullptr;
}

// ---------------------------------------------------------------- a module's ports

namespace {

constexpr bool kOut = true, kMust = true;
constexpr CosimSignal kAxi[] = {
    {"awvalid", "awvalid aw_valid", false, kMust},
    {"awready", "awready aw_ready", kOut, kMust},
    {"awaddr", "awaddr aw_addr aw_payload_addr aw_bits_addr", false, kMust},
    {"awprot", "awprot aw_prot aw_payload_prot aw_bits_prot"},
    {"wvalid", "wvalid w_valid", false, kMust},
    {"wready", "wready w_ready", kOut, kMust},
    {"wdata", "wdata w_data w_payload_data w_bits_data", false, kMust},
    {"wstrb", "wstrb w_strb w_payload_strb w_bits_strb"},
    {"bvalid", "bvalid b_valid", kOut, kMust},
    {"bready", "bready b_ready", false, kMust},
    {"bresp", "bresp b_resp b_payload_resp b_bits_resp", kOut},
    {"arvalid", "arvalid ar_valid", false, kMust},
    {"arready", "arready ar_ready", kOut, kMust},
    {"araddr", "araddr ar_addr ar_payload_addr ar_bits_addr", false, kMust},
    {"arprot", "arprot ar_prot ar_payload_prot ar_bits_prot"},
    {"rvalid", "rvalid r_valid", kOut, kMust},
    {"rready", "rready r_ready", false, kMust},
    {"rdata", "rdata r_data r_payload_data r_bits_data", kOut, kMust},
    {"rresp", "rresp r_resp r_payload_resp r_bits_resp", kOut},
    // (AXI4's)
    {"awid", "awid aw_id aw_payload_id aw_bits_id"},
    {"arid", "arid ar_id ar_payload_id ar_bits_id"},
    {"awlen", "awlen aw_len aw_payload_len aw_bits_len"},
    {"arlen", "arlen ar_len ar_payload_len ar_bits_len"},
    {"awsize", "awsize aw_size aw_payload_size aw_bits_size"},
    {"arsize", "arsize ar_size ar_payload_size ar_bits_size"},
    {"awburst", "awburst aw_burst aw_payload_burst aw_bits_burst"},
    {"arburst", "arburst ar_burst ar_payload_burst ar_bits_burst"},
    {"awlock", "awlock aw_lock aw_payload_lock aw_bits_lock"},
    {"arlock", "arlock ar_lock ar_payload_lock ar_bits_lock"},
    {"awcache", "awcache aw_cache aw_payload_cache aw_bits_cache"},
    {"arcache", "arcache ar_cache ar_payload_cache ar_bits_cache"},
    {"awqos", "awqos aw_qos aw_payload_qos aw_bits_qos"},
    {"arqos", "arqos ar_qos ar_payload_qos ar_bits_qos"},
    {"wlast", "wlast w_last w_payload_last w_bits_last"},
};
constexpr CosimSignal kWishbone[] = {
    {"cyc", "cyc", false, kMust},
    {"stb", "stb", false, kMust},
    {"we", "we", false, kMust},
    {"adr", "adr addr address", false, kMust},
    {"sel", "sel"},
    {"dat_w", "dat_w dat_mosi dat data mosi wdata data_w", false, kMust},
    {"dat_r", "dat_r dat_miso dat data miso rdata data_r", kOut, kMust},
    {"ack", "ack", kOut, kMust},
    {"err", "err", kOut},
    {"stall", "stall", kOut},
};
constexpr CosimSignal kApb[] = {
    {"psel", "psel", false, kMust},
    {"penable", "penable", false, kMust},
    {"pwrite", "pwrite", false, kMust},
    {"paddr", "paddr", false, kMust},
    {"pprot", "pprot"},
    {"pstrb", "pstrb"},
    {"pwdata", "pwdata", false, kMust},
    {"prdata", "prdata", kOut, kMust},
    {"pready", "pready", kOut},
    {"pslverr", "pslverr pslverror", kOut},
};
constexpr CosimBus kBuses[] = {
    {"AXI", "blit_cosim_axi", "awaddr", "wdata", kAxi},
    {"Wishbone", "blit_cosim_wb", "adr", "dat_w", kWishbone},
    {"APB", "blit_cosim_apb", "paddr", "pwdata", kApb},
};

// A port's name without its direction's mark: wb_cyc_i, i_wb_cyc: "wb_cyc".
std::string plain(std::string_view name) {
    std::string s = str_lower(name);
    for (const std::string_view e : {"_i", "_o", "_in", "_out"})
        if (s.size() > e.size() && s.ends_with(e)) {
            s.resize(s.size() - e.size());
            break;
        }
    if (s.starts_with("i_") || s.starts_with("o_")) s.erase(0, 2);
    return s;
}

template <class F>
void each_word(std::string_view s, F f) {
    while (!s.empty()) {
        const size_t e = std::min(s.find(' '), s.size());
        f(s.substr(0, e));
        s.remove_prefix(std::min(e + 1, s.size()));
    }
}

bool has(std::string_view s, std::string_view what) { return s.find(what) != std::string_view::npos; }

bool low_name(std::string_view p) { return p.ends_with("n") || p.ends_with("_ni") || p.ends_with("_b") || p.starts_with("n"); }

u32 port_width(const HdlModule& m, const HdlPort& p, bool* known, i64* lowest) {
    *known = true;
    if (p.ranged) return *lowest = std::min(p.msb, p.lsb), static_cast<u32>(std::abs(p.msb - p.lsb)) + 1;
    if (p.range.empty()) return 1;
    // (written with parameters: each worth its default)
    std::function<bool(const std::string&, u64*)> value;
    int deep = 0;
    value = [&](const std::string& name, u64* v) {
        if (deep > 16) return false;
        for (const HdlParam& q : m.params) {
            if (q.name != name) continue;
            HdlExpr e;
            std::string why;
            ++deep;
            const bool ok = e.parse(q.value, &why) && e.eval(value, v);
            --deep;
            return ok;
        }
        return false;
    };
    std::string_view r = str_trim(p.range);
    if (r.starts_with('[') && r.ends_with(']')) r = r.substr(1, r.size() - 2);
    if (const std::optional<RtlRange> got = rtl_range(r, {}, value)) return *lowest = std::min(got->left, got->right), static_cast<u32>(std::min<u64>(got->count(), 4096));
    *known = false;
    return 1;
}

}  // namespace

std::span<const CosimBus> cosim_buses() { return kBuses; }

const CosimPort* CosimPorts::signal(std::string_view name) const {
    for (const auto& [n, p] : signals)
        if (n == name) return &p;
    return nullptr;
}

bool cosim_ports(const HdlModule& m, CosimPorts* out) {
    *out = {};
    std::vector<std::string> names;
    for (const HdlPort& p : m.ports) names.push_back(plain(p.name));
    std::vector<bool> used(m.ports.size());
    std::map<std::string_view, i64> lowest;
    auto find = [&](const CosimSignal& s, const std::string& prefix) {
        size_t at = m.ports.size();
        each_word(s.spelled, [&](std::string_view w) {
            for (size_t i = 0; i < m.ports.size() && at == m.ports.size(); ++i)
                if (names[i].size() == prefix.size() + w.size() && names[i].starts_with(prefix) && names[i].ends_with(w) && (m.ports[i].dir == "output") == s.out) at = i;
        });
        return at;
    };
    for (const CosimBus& b : kBuses) {
        // Each port that may be the bus's first signal says a prefix.
        std::vector<std::string> prefixes;
        each_word(b.signals[0].spelled, [&](std::string_view w) {
            for (size_t i = 0; i < names.size(); ++i)
                if (names[i].ends_with(w) && m.ports[i].dir == "input" && (names[i].size() == w.size() || names[i][names[i].size() - w.size() - 1] == '_'))
                    prefixes.push_back(names[i].substr(0, names[i].size() - w.size()));
        });
        for (const std::string& prefix : prefixes) {
            if (std::ranges::any_of(b.signals, [&](const CosimSignal& s) { return s.must && find(s, prefix) == m.ports.size(); })) continue;
            out->bus = &b;
            out->prefix = prefix;
            for (const CosimSignal& s : b.signals) {
                const size_t at = find(s, prefix);
                if (at == m.ports.size()) continue;
                used[at] = true;
                CosimPort p{.name = m.ports[at].name};
                i64 low = 0;
                p.width = port_width(m, m.ports[at], &p.known, &low);
                lowest[s.name] = low;
                out->signals.emplace_back(s.name, std::move(p));
            }
            break;
        }
        if (out->bus) break;
    }
    if (!out->bus) return false;
    const CosimPort *a = out->signal(out->bus->address), *d = out->signal(out->bus->data);
    if (a->known) out->address = a->width;
    if (d->known) out->data = d->width;
    // (An address that starts above bit 0, or has as many bits as 32 less those: of words.)
    u32 low = 0;
    while ((8u << low) < out->data) ++low;
    out->words = low && out->bus->title == "Wishbone" && a->known && (lowest[out->bus->address] == low || a->width == 32 - low);
    out->stalls = out->signal("stall") != nullptr;
    for (size_t i = 0; i < m.ports.size(); ++i) {
        if (used[i]) continue;
        const HdlPort& p = m.ports[i];
        const std::string& n = names[i];
        CosimPort c{.name = p.name};
        i64 at = 0;
        c.width = port_width(m, p, &c.known, &at);
        if (p.dir == "input" && (m.clocks.contains(p.name) || (c.width == 1 && (n.ends_with("clk") || n.ends_with("clock") || n.starts_with("clk"))))) out->clocks.push_back(std::move(c));
        else if (const auto r = m.resets.find(p.name); p.dir == "input" && r != m.resets.end()) out->resets.emplace_back(std::move(c), r->second);
        else if (p.dir == "input" && c.width == 1 && (has(n, "rst") || has(n, "reset"))) out->resets.emplace_back(std::move(c), !low_name(n));
        else if (p.dir == "output" && (has(n, "irq") || has(n, "interrupt") || has(n, "intr") || n == "int" || n.ends_with("_int"))) out->irqs.push_back(std::move(c));
        else (p.dir == "output" ? out->outputs : out->inputs).push_back(std::move(c));
    }
    return true;
}

std::string cosim_bench(const HdlModule& m, const CosimPorts& p, const std::string& name) {
    auto range = [](u32 w) { return w == 1 ? std::string() : "[" + std::to_string(w - 1) + ":0] "; };
    // (the master's signals: how wide each is, where the module does not say)
    auto width = [&](std::string_view s) -> u32 {
        const CosimPort* q = p.signal(s);
        if (q && q->known) return q->width;
        if (s == p.bus->address || s == "araddr") return p.address;
        if (s == p.bus->data || s == "rdata" || s == "dat_r" || s == "prdata") return p.data;
        if (s == "wstrb" || s == "sel" || s == "pstrb") return p.data / 8;
        return s.ends_with("resp") ? 2 : 1;
    };
    std::string o = "// The bench of a co-simulation: " + m.name + ", with the firmware in the place of\n"
                    "// the processor (blit's " + std::string(p.bus->master) + ", on its " + std::string(p.bus->title) + " port). Made by blit, and yours\n"
                    "// to change: other modules beside it, other clocks, inputs driven.\n"
                    "`timescale 1ns / 1ps\n"
                    "module " + name + ";\n"
                    "    reg clk;\n"
                    "    initial begin\n        clk = 0;\n        forever #" + std::to_string(kPeriodNs / 2) + " clk = !clk;\n    end\n"
                    "    reg rst = 1;  // (nothing is asked of the bus until it goes low)\n"
                    "    initial begin\n        repeat (4) @(negedge clk);\n        rst = 0;\n    end\n\n"
                    "    // Where blit has the waves written: this module's signals, and all of dut's.\n"
                    "    string waves;\n"
                    "    initial\n        if ($value$plusargs(\"blit_waves=%s\", waves)) begin\n            $dumpfile(waves);\n            $dumpvars(1, " + name + ");\n            $dumpvars(0, " + name + ".dut);\n        end\n\n"
                    "    // The condition that stops the firmware in its debugger\n"
                    "    // (\"Stop the firmware when the design does...\").\n"
                    "    wire stop;\n"
                    "    `include \"blit_cosim_stop.vh\"\n\n";
    for (const auto& [s, port] : p.signals) o += "    wire " + range(width(s)) + std::string(s) + ";\n";
    u32 lines = 0;
    std::string joined;
    for (const CosimPort& i : p.irqs) {
        o += "    wire " + range(i.width) + i.name + ";\n";
        joined = i.name + (joined.empty() ? "" : ", ") + joined;
        lines += i.width;
    }
    const std::string irq = lines == 0 ? "32'b0" : lines >= 32 ? "{" + joined + "}" : "{" + std::to_string(32 - lines) + "'b0, " + joined + "}";
    if (lines > 1) {
        o += "    // (the lines, from 0: ";
        u32 at = 0;
        for (const CosimPort& i : p.irqs) {
            o += (at ? ", " : "") + i.name + " " + std::to_string(at) + (i.width > 1 ? " to " + std::to_string(at + i.width - 1) : std::string());
            at += i.width;
        }
        o += ")\n";
    }
    o += "\n    " + m.name + " dut (\n";
    std::vector<std::string> pins;
    for (const CosimPort& c : p.clocks) pins.push_back("." + c.name + "(clk)");
    for (const auto& [r, high] : p.resets) pins.push_back("." + r.name + (high ? "(rst)" : "(!rst)"));
    for (const auto& [s, port] : p.signals) pins.push_back("." + port.name + "(" + std::string(s) + ")");
    for (const CosimPort& i : p.irqs) pins.push_back("." + i.name + "(" + i.name + ")");
    for (const CosimPort& i : p.inputs) pins.push_back("." + i.name + "('0)");
    for (const CosimPort& i : p.outputs) pins.push_back("." + i.name + "()");
    auto wrapped = [](const std::vector<std::string>& v) {
        std::string t, line = "        ";
        for (size_t i = 0; i < v.size(); ++i) {
            const std::string w = v[i] + (i + 1 < v.size() ? "," : "");
            if (line.size() > 8 && line.size() + w.size() > 100) t += line + "\n", line = "        ";
            line += (line.size() > 8 ? " " : "") + w;
        }
        return t + line + "\n";
    };
    o += wrapped(pins) + "    );\n\n";
    std::vector<std::string> values = {".DATA(" + std::to_string(p.data) + ")", ".ADDR(" + std::to_string(p.address) + ")"};
    if (p.signal("awid")) values.push_back(".ID(" + std::to_string(width("awid")) + ")");
    if (p.words) values.push_back(".WORDS(1)");
    if (p.stalls) values.push_back(".PIPELINED(1)");
    std::string params;
    for (const std::string& v : values) params += (params.empty() ? "" : ", ") + v;
    pins = {".clk(clk)", ".rst(rst)", ".irq(" + irq + ")", ".stop(stop)"};
    for (const CosimSignal& s : p.bus->signals) {
        const std::string n(s.name);
        // (What the module does not say: no error, no wait.)
        pins.push_back("." + n + "(" + (p.signal(s.name) ? n : !s.out ? std::string() : n == "pready" ? "1'b1" : n.ends_with("resp") ? "2'b00" : "1'b0") + ")");
    }
    return o + "    " + std::string(p.bus->master) + " #(" + params + ") firmware (\n" + wrapped(pins) + "    );\nendmodule\n";
}

// ---------------------------------------------------------------- the firmware's sources

namespace {

// Each function defined in `code` with no arguments: its name.
std::vector<std::string> plain_functions(const std::string& code) {
    std::vector<std::string> out;
    for (size_t at = code.find('('); at != std::string::npos; at = code.find('(', at + 1)) {
        size_t s = at;
        while (s > 0 && std::isspace(static_cast<unsigned char>(code[s - 1]))) --s;
        const size_t e = s;
        while (s > 0 && ident(code[s - 1])) --s;
        const size_t close = code.find(')', at);
        if (s == e || close == std::string::npos) continue;
        const std::string_view in = str_trim(std::string_view(code).substr(at + 1, close - at - 1));
        if (!in.empty() && in != "void") continue;
        const size_t next = code.find_first_not_of(" \t\r\n", close + 1);
        if (next != std::string::npos && code[next] == '{') out.push_back(code.substr(s, e - s));
    }
    return out;
}

// A name in its words, lower case: "TIMER0_IRQHandler": timer0; without what every handler has.
std::set<std::string> name_words(std::string_view name) {
    std::set<std::string> out;
    std::string w;
    auto done = [&] {
        for (const char* common : {"irqhandler", "handler", "interrupt", "irq", "isr", "intr", "int"})
            if (const size_t n = std::string_view(common).size(); w.ends_with(common)) {
                w.resize(w.size() - n);
                break;
            }
        if (w.size() > 1) out.insert(w);
        w.clear();
    };
    for (const char c : str_lower(name)) {
        if (c == '_') done();
        else w += c;
    }
    done();
    return out;
}

}  // namespace

std::vector<std::string> cosim_handlers(std::string_view source) {
    std::vector<std::string> out;
    for (std::string& f : plain_functions(code_of(source))) {
        const std::string n = str_lower(f);
        if ((has(n, "isr") || has(n, "irq") || has(n, "handler") || has(n, "interrupt")) && !has(n, "enable") && !has(n, "disable") && std::ranges::find(out, f) == out.end()) out.push_back(std::move(f));
    }
    return out;
}

bool cosim_has_main(std::string_view source) {
    const std::string code = code_of(source);
    for (size_t at = code.find("main"); at != std::string::npos; at = code.find("main", at + 4)) {
        if (at && ident(code[at - 1])) continue;
        const size_t open = code.find_first_not_of(" \t\r\n", at + 4);
        if (open == std::string::npos || code[open] != '(') continue;
        const size_t close = code.find(')', open);
        const size_t next = close == std::string::npos ? close : code.find_first_not_of(" \t\r\n", close + 1);
        if (next != std::string::npos && code[next] == '{') return true;
    }
    return false;
}

std::vector<u64> cosim_bases(std::string_view source) {
    std::vector<u64> bases, others;
    const std::string code = code_of(source);
    for (size_t at = 0; at < code.size();) {
        const size_t nl = std::min(code.find('\n', at), code.size());
        std::string_view l = str_trim(std::string_view(code).substr(at, nl - at));
        at = nl + 1;
        if (!l.starts_with('#')) continue;
        l = str_trim(l.substr(1));
        if (!l.starts_with("define")) continue;
        l = str_trim(l.substr(6));
        size_t e = 0;
        while (e < l.size() && ident(l[e])) ++e;
        const std::string name = str_lower(l.substr(0, e));
        const size_t x = l.find("0x", e);
        if (x == std::string_view::npos || (!has(name, "base") && !has(name, "addr"))) continue;
        size_t n = x + 2;
        while (n < l.size() && ident(l[n])) ++n;
        u64 v = 0;
        if (!number(l.substr(x, n - x), &v) || v < 0x10000) continue;
        std::vector<u64>& into = has(name, "base") ? bases : others;
        if (std::ranges::find(into, v) == into.end()) into.push_back(v);
    }
    for (const u64 v : others)
        if (std::ranges::find(bases, v) == bases.end()) bases.push_back(v);
    return bases;
}

std::vector<int> cosim_match(const std::vector<CosimPort>& irqs, const std::vector<std::string>& handlers) {
    std::vector<int> out(irqs.size(), -1);
    if (irqs.size() == 1 && handlers.size() == 1) return {0};
    std::vector<bool> taken(handlers.size());
    for (size_t i = 0; i < irqs.size(); ++i) {
        const std::set<std::string> want = name_words(plain(irqs[i].name));
        size_t best = 0;
        for (size_t h = 0; h < handlers.size(); ++h) {
            if (taken[h]) continue;
            const std::set<std::string> has_words = name_words(handlers[h]);
            const size_t shared = static_cast<size_t>(std::ranges::count_if(want, [&](const std::string& w) { return has_words.contains(w); }));
            if (shared > best) best = shared, out[i] = static_cast<int>(h);
        }
        if (out[i] >= 0) taken[static_cast<size_t>(out[i])] = true;
    }
    return out;
}

bool cosim_windows_read(std::string_view text, std::vector<CosimWindow>* out) {
    out->clear();
    while (!str_trim(text).empty()) {
        const size_t comma = std::min(text.find(','), text.size());
        const std::string_view one = str_trim(text.substr(0, comma));
        text.remove_prefix(std::min(comma + 1, text.size()));
        const size_t sign = one.find_first_of("+-");
        CosimWindow w{.base = 0, .size = 0x1000};
        if (!number(one.substr(0, sign), &w.base)) return false;
        if (sign != std::string_view::npos) {
            u64 n = 0;
            if (!number(one.substr(sign + 1), &n) || (one[sign] == '-' ? n < w.base : n == 0)) return false;
            w.size = one[sign] == '-' ? n - w.base + 1 : n;
        }
        out->push_back(w);
    }
    return !out->empty();
}

std::vector<CosimWindow> cosim_windows(const RegSpace& space) {
    std::vector<CosimWindow> all;
    for (const SvdPeripheral& p : space.svd()->peripherals) {
        u64 from = ~0ull, to = 0;
        for (const SvdRegister& r : p.registers) from = std::min(from, r.address), to = std::max(to, r.address + std::max<u64>(1, r.size / 8));
        if (to) all.push_back({from & ~0xfffull, ((to + 0xfff) & ~0xfffull) - (from & ~0xfffull)});
    }
    std::ranges::sort(all, {}, &CosimWindow::base);
    std::vector<CosimWindow> out;
    for (const CosimWindow& w : all) {
        if (!out.empty() && w.base <= out.back().base + out.back().size) out.back().size = std::max(out.back().size, w.base + w.size - out.back().base);
        else out.push_back(w);
    }
    return out;
}

// ---------------------------------------------------------------- a run

std::string cosim_flags(std::string_view version) {
    // (ThreadSanitizer's calls before each read and write, volatile ones
    // told apart and none left out, and a call at each branch. Its library
    // is not linked: blit_cosim.c is what they call.)
    const bool clang = has(version, "clang");
    return std::string("-fsanitize=thread ") + (clang ? "-mllvm -tsan-distinguish-volatile=1" : "--param tsan-distinguish-volatile=1") +
           " -fsanitize-coverage=trace-pc -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast";
}

const std::string_view kCosimSync = "(unsigned long long)blit_cosim_sync()";

u64 cosim_time_read(std::string_view answer) {
    size_t e = answer.size();
    while (e > 0 && !std::isdigit(static_cast<unsigned char>(answer[e - 1]))) --e;
    size_t s = e;
    while (s > 0 && std::isdigit(static_cast<unsigned char>(answer[s - 1]))) --s;
    return s == e ? 0 : std::strtoull(std::string(answer.substr(s, e - s)).c_str(), nullptr, 10);
}

std::string cosim_time_text(u64 ps) {
    static constexpr std::pair<u64, const char*> kUnits[] = {{1'000'000'000'000, " s"}, {1'000'000'000, " ms"}, {1'000'000, " us"}, {1000, " ns"}, {1, " ps"}};
    for (const auto& [n, unit] : kUnits) {
        if (ps < n && n > 1) continue;
        std::string s = std::to_string(ps / n);
        if (u64 rest = ps % n) {
            std::string f = std::to_string(rest);
            f.insert(0, std::to_string(n).size() - 1 - f.size(), '0');
            while (f.ends_with('0')) f.pop_back();
            s += "." + f;
        }
        return s + unit;
    }
    return "0 ps";
}

bool cosim_run(const Cosim& c, const std::string& root, const std::string& dir, FileList design, const std::vector<CosimWindow>& windows, CosimRun* out, std::string* why) {
    *out = {};
    SimConfig s = c.design;
    if (s.tool == "ghdl" || s.tool == "nvc") return *why = std::string(sim_tool_name(s.tool)) + " reads VHDL alone, and the bench is SystemVerilog: use a simulator of both", false;
    if (dir.find(' ') != std::string::npos) return *why = "a simulator's file list cannot name a folder with a space in it: " + dir, false;
    if (windows.empty()) return *why = "no registers: say where they are (\"registers\" in .blit/cosim.json), or add the design's register map to the project", false;
    const bool vpi = s.tool == "icarus";
    out->build = dir + "/build.sh", out->run = dir + "/run.sh";
    out->waves = dir + "/waves.vcd";
    auto put = [&](const char* name, std::string text) { out->files.push_back({name, std::move(text)}); };
    put("blit_cosim.h", kHeader);
    put("blit_cosim.c", kFirmware);
    put("blit_cosim_arm64.h", kArm64);
    put("blit_cosim_sim.c", kSimulator);
    put("blit_cosim.sv", kMaster);
    put("blit_cosim_stop.vh", "assign stop = " + (c.stop.empty() ? std::string("1'b0") : "(" + c.stop + ")") + ";\n");

    // The firmware's half of the configuration.
    std::string own = "/* What the co-simulation \"" + c.name + "\" says (.blit/cosim.json), as blit wrote it for this run. */\n#include \"blit_cosim.h\"\n\n";
    std::set<std::string> said;
    for (const CosimIrq& i : c.interrupts)
        if (said.insert(i.handler).second) own += "extern void " + i.handler + "(void);\n";
    own += "const struct blit_cosim_window blit_cosim_windows[] = {";
    for (const CosimWindow& w : windows) own += "{" + hex(w.base) + ", " + hex(w.size) + "}, ";
    own += "{0, 0}};\nconst struct blit_cosim_handler blit_cosim_handlers[] = {";
    for (const CosimIrq& i : c.interrupts) own += "{" + std::to_string(i.line) + ", " + (i.edge ? "1" : "0") + ", " + i.handler + ", \"" + i.handler + "\"}, ";
    own += "{0, 0, 0, 0}};\nconst char blit_cosim_folder[] = " + json::quoted(dir) + ";\nconst uint32_t blit_cosim_quantum = " + std::to_string(kQuantum) + ";\n";
    put("cosim_config.c", own);

    // The design, with blit's master after it (its timescale is its own).
    const std::string flat = dir + "/files.f", simulator = dir + (vpi ? "/blit_cosim.vpi" : "/blit_cosim_sim.c");
    design.incdirs.push_back(dir);
    design.files.push_back(dir + "/blit_cosim.sv");
    if (vpi) design.defines.push_back("BLIT_COSIM_VPI");
    put("files.f", sim_flat_list(design, s.tool == "xsim"));
    const std::string path = s.bin.empty() ? std::string() : "PATH=" + word(s.bin) + ":\"$PATH\"; export PATH\n";
    s.bin.clear();
    s.command.clear();
    s.waves = false;  // (the bench writes them, whatever the simulator)
    s.c_files = {simulator};
    if (s.tool == "verilator" && std::ranges::none_of(s.options, [](const std::string& o) { return o.starts_with("--trace"); })) s.options.push_back("--trace");
    if (s.tool == "verilator") s.options.insert(s.options.end(), {"-CFLAGS", "-DBLIT_COSIM_VERILATOR"});  // (its own macro is newer than Ubuntu 26.04's)
    constexpr std::string_view kWaves = "BLIT_WAVES_HERE";
    s.plusargs.push_back(std::string(s.tool == "xsim" ? "" : "+") + std::string(kWaves));

    const std::string at = "cd " + word(root) + " || exit 1\nD=" + word(dir) + "\n" + path;
    std::string b = "#!/bin/sh\n# Both sides of the co-simulation \"" + c.name + "\" built (blit writes this file: it is made\n# again at each run).\n" + at +
                    "set -e\nrm -f \"$D/ask\" \"$D/told\" \"$D/ended\"\n";
    b += "echo 'Building the design (" + std::string(sim_tool_name(s.tool)) + ")'\n";
    if (vpi)
        b += "U=; [ \"$(uname)\" != Darwin ] || U='-undefined dynamic_lookup'\n"
             "cc -shared -fPIC -O2 $U -DBLIT_COSIM_VPI $(iverilog-vpi --cflags | tr ' ' '\\n' | grep '^-I') \"$D/blit_cosim_sim.c\" -o " + word(simulator) + "\n";
    b += "(" + sim_compile_line(s, design, flat, dir) + ")\n";
    b += "echo 'Building the firmware'\n"
         "CC=" + sh_quote(c.compiler) + "\nCXX=" + sh_quote(c.cxx) + "\n"
         "case \"$($CC --version 2>/dev/null || :)\" in\n"
         "    (*clang*) BLIT_COSIM_CFLAGS='" + cosim_flags("clang") + "' ;;\n"
         "    (*) BLIT_COSIM_CFLAGS='" + cosim_flags("gcc") + "' ;;\nesac\n"
         "BLIT_COSIM_LIBS=\"$D/blit_cosim.o $D/cosim_config.o\"\n"
         "export BLIT_COSIM_CFLAGS BLIT_COSIM_LIBS\n"
         "$CC -O2 -c \"$D/blit_cosim.c\" -o \"$D/blit_cosim.o\"\n"
         "$CC -O2 -c \"$D/cosim_config.c\" -o \"$D/cosim_config.o\"\n";
    if (c.build.empty()) {
        std::string opts = " -g";
        for (const std::string& i : c.incdirs) opts += " -I" + word(i);
        for (const std::string& d : c.defines) opts += " -D" + word(d);
        opts += words(c.cflags);
        std::string objects;
        bool cxx = false;
        for (size_t i = 0; i < c.sources.size(); ++i) {
            const std::string& f = c.sources[i];
            std::string o(base_name(f));
            for (char& ch : o)
                if (!ident(ch) && ch != '.') ch = '_';
            o = "\"$D/" + std::to_string(i) + "-" + o + ".o\"";
            cxx = cxx || is_cxx(f);
            b += std::string(is_cxx(f) ? "$CXX" : "$CC") + " $BLIT_COSIM_CFLAGS" + opts + " -c " + word(f) + " -o " + o + "\n";
            objects += " " + o;
        }
        out->program = dir + "/firmware";
        b += std::string(cxx ? "$CXX" : "$CC") + objects + " \"$D/blit_cosim.o\" \"$D/cosim_config.o\"" + words(c.ldflags) + " -lm -o \"$D/firmware\"\n";
    } else {
        out->program = c.program.starts_with('/') ? c.program : root + "/" + c.program;
        std::string cmd = c.build;
        for (const auto& [what, with] : {std::pair<std::string_view, std::string_view>{"{cflags}", "$BLIT_COSIM_CFLAGS"}, {"{libs}", "$BLIT_COSIM_LIBS"}})
            for (size_t i = 0; (i = cmd.find(what, i)) != std::string::npos; i += with.size()) cmd.replace(i, what.size(), with);
        b += cmd + "\n";
    }
    put("build.sh", b);

    std::string go = sim_run_line(s, flat, dir, {});
    const std::string token = std::string(s.tool == "xsim" ? "" : "+") + std::string(kWaves);
    if (const size_t i = go.find(token); i != std::string::npos) go.replace(i, token.size(), "\"" + std::string(s.tool == "xsim" ? "" : "+") + "blit_waves=$W\"");
    std::string r = "#!/bin/sh\n# The co-simulation \"" + c.name + "\" run (blit writes this file: it is made again at each\n"
                    "# run). run.sh WAVES design: the design alone, the firmware started by a debugger.\n" + at +
                    "W=${1:-\"$D/waves.vcd\"}\n"
                    "rm -f \"$D/ask\" \"$D/told\" \"$D/ended\" \"$W\"\n"
                    "mkfifo \"$D/ask\" \"$D/told\" || exit 1\n"
                    "BLIT_COSIM_DIR=$D; export BLIT_COSIM_DIR\n"
                    "design() {\n    (" + go + ")\n    s=$?\n    : > \"$D/ended\"\n    return $s\n}\n"
                    "if [ \"$2\" = design ]; then\n    design\n    exit $?\nfi\n"
                    "design &\n" + word(out->program) + (c.args.empty() ? std::string() : " " + c.args) + "\n"
                    "r=$?\n"
                    "# (a simulator still waiting for a firmware that never came)\n"
                    "if [ -p \"$D/ask\" ] && [ ! -e \"$D/ended\" ]; then\n    : > \"$D/ask\"\n    : < \"$D/told\"\nfi\n"
                    "wait\n"
                    "exit $r\n";
    put("run.sh", r);
    return true;
}

}  // namespace blit
