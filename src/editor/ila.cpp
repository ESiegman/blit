#include "ila.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace blit {

namespace {

std::string tcl_braced(std::string_view s) {
    std::string out = "{";
    for (const char c : s) {
        if (c == '{' || c == '}' || c == '\\') out += '\\';
        out += c;
    }
    return out + "}";
}

constexpr std::pair<IlaOp, std::string_view> kOps[] = {
    {IlaOp::kNeq, "neq"}, {IlaOp::kLtEq, "lteq"}, {IlaOp::kGtEq, "gteq"}, {IlaOp::kEq, "eq"}, {IlaOp::kLt, "lt"}, {IlaOp::kGt, "gt"},
};

bool all_x(std::string_view v) {
    return !v.empty() && std::ranges::all_of(v, [](char c) { return c == 'x' || c == 'X'; });
}

u32 width_in_name(std::string_view name) {
    const size_t open = name.rfind('['), colon = name.rfind(':');
    if (open == std::string_view::npos || colon == std::string_view::npos || colon < open) return 1;
    const long hi = std::strtol(std::string(name.substr(open + 1)).c_str(), nullptr, 10), lo = std::strtol(std::string(name.substr(colon + 1)).c_str(), nullptr, 10);
    return static_cast<u32>(std::labs(hi - lo) + 1);
}

std::string any_value(u32 width, char* radix) {
    if (width % 4 == 0) {
        *radix = 'h';
        return std::string(width / 4, 'X');
    }
    *radix = 'b';
    return std::string(width, 'X');
}

}  // namespace

std::string ila_state_tcl(std::string_view ltx, bool connect) {
    std::string t;
    if (connect) {
        // (Vivado's current_hw_server says "" rather than an error when none is connected.)
        t += "if {[catch {current_hw_server} ::blit_h] || $::blit_h eq \"\"} {set ::blit_ours [catch {close [socket localhost 3121]}]; catch {open_hw_manager}; connect_hw_server -allow_non_jtag}; "
             "if {[catch {current_hw_target} ::blit_t] || $::blit_t eq \"\"} {set ::blit_t [lindex [get_hw_targets -quiet] 0]}; "
             "if {$::blit_t eq \"\"} {error {no hardware target: hw_server sees no cable}}; "
             "catch {open_hw_target $::blit_t}; "
             "set ::blit_v [lindex [get_hw_devices -quiet -filter {PART =~ xc*}] 0]; "
             "if {$::blit_v eq \"\"} {error {no FPGA on the hardware target}}; "
             "current_hw_device $::blit_v; ";
        if (!ltx.empty()) t += "set_property PROBES.FILE " + tcl_braced(ltx) + " $::blit_v; set_property FULL_PROBES.FILE " + tcl_braced(ltx) + " $::blit_v; ";
        t += "refresh_hw_device -quiet $::blit_v; ";
    } else {
        t += "set ::blit_v [current_hw_device]; ";
    }
    // (blit_ours: no hw_server listened before, so connecting started one.)
    t += "set ::blit_i [lindex [get_hw_ilas -quiet -of_objects $::blit_v] 0]; "
         "set ::blit_o \"part [get_property PART $::blit_v]\\ndevice $::blit_v\\nltx [get_property PROBES.FILE $::blit_v]\\n\"; "
         "if {![catch {current_hw_target} ::blit_t]} {append ::blit_o \"target $::blit_t\\n\"}; "
         "if {$::blit_i ne \"\"} {"
         "append ::blit_o \"ila $::blit_i\\ndepth [get_property CONTROL.DATA_DEPTH $::blit_i]\\nwindows [get_property CONTROL.WINDOW_COUNT $::blit_i]\\nposition [get_property CONTROL.TRIGGER_POSITION $::blit_i]\\n\"; "
         "if {![catch {get_property STATUS.CORE_STATUS $::blit_i} ::blit_s]} {append ::blit_o \"status $::blit_s\\n\"}; "
         "foreach ::blit_p [get_hw_probes -quiet -of_objects $::blit_i] {"
         "if {[catch {get_property TRIGGER_COMPARE_VALUE $::blit_p} ::blit_c]} {set ::blit_c {}}; "
         "if {[catch {get_property DISPLAY_RADIX $::blit_p} ::blit_r]} {set ::blit_r {}}; "
         "if {[catch {get_property WIDTH $::blit_p} ::blit_w]} {set ::blit_w {}}; "
         "append ::blit_o \"probe [get_property NAME $::blit_p]\\t$::blit_c\\t$::blit_r\\t$::blit_w\\n\"}}; "
         // (Each VIO's probes: its inputs read from the FPGA first.)
         "if {[catch {get_hw_vios -quiet -of_objects $::blit_v} ::blit_xs]} {set ::blit_xs {}}; "
         "foreach ::blit_x $::blit_xs {"
         "catch {refresh_hw_vio $::blit_x}; "
         "foreach ::blit_p [get_hw_probes -quiet -of_objects $::blit_x] {"
         "if {[catch {get_property WIDTH $::blit_p} ::blit_w]} {set ::blit_w {}}; "
         "set ::blit_r {}; "
         "if {![catch {get_property INPUT_VALUE $::blit_p} ::blit_c]} {set ::blit_k in; catch {set ::blit_r [get_property INPUT_VALUE_RADIX $::blit_p]}"
         "} elseif {![catch {get_property OUTPUT_VALUE $::blit_p} ::blit_c]} {set ::blit_k out; catch {set ::blit_r [get_property OUTPUT_VALUE_RADIX $::blit_p]}"
         "} else {continue}; "
         "append ::blit_o \"vio $::blit_x\\t$::blit_k\\t[get_property NAME $::blit_p]\\t$::blit_c\\t$::blit_w\\t$::blit_r\\n\"}}; "
         "set ::blit_o";
    return t;
}

// (As the flash script does: kVivadoScript, flash.cpp.)
std::string ila_release_tcl() {
    return "catch {close_hw_target}; catch {disconnect_hw_server}; "
           "if {[info exists ::blit_ours] && $::blit_ours} {catch {exec pkill -u $::env(USER) -x hw_server}; catch {exec pkill -u $::env(USER) -x cs_server}}; "
           "set ::blit_ours 0";
}

std::string ila_target_serial(std::string_view target) {
    const size_t slash = target.rfind('/');
    if (slash == std::string_view::npos) return {};
    const bool digilent = target.substr(0, slash).ends_with("/Digilent");
    std::string_view s = target.substr(slash + 1);
    if (digilent && s.size() == 13 && s.back() >= 'A' && s.back() <= 'D') s.remove_suffix(1);
    return std::string(s);
}

bool ila_read_state(std::string_view text, IlaState* out, std::string* why) {
    IlaState s;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const size_t sp = line.find(' ');
        if (sp == std::string_view::npos) continue;
        const std::string_view key = line.substr(0, sp), val = line.substr(sp + 1);
        const auto num = [&] { return static_cast<u32>(std::strtoul(std::string(val).c_str(), nullptr, 10)); };
        if (key == "part") s.part = std::string(val);
        else if (key == "device") s.device = std::string(val);
        else if (key == "ltx") s.ltx = std::string(val);
        else if (key == "target") s.target = std::string(val);
        else if (key == "ila") s.ila = std::string(val);
        else if (key == "status") s.status = std::string(val);
        else if (key == "depth") s.depth = num();
        else if (key == "windows") s.windows = std::max(1u, num());
        else if (key == "position") s.position = num();
        else if (key == "probe") {
            IlaProbe p;
            u32 width = 0;  // (its WIDTH, where Vivado says it)
            const size_t t1 = val.find('\t');
            p.name = std::string(val.substr(0, t1));
            if (t1 != std::string_view::npos) {
                const size_t t2 = val.find('\t', t1 + 1);
                p.compare = std::string(val.substr(t1 + 1, t2 == std::string_view::npos ? std::string_view::npos : t2 - t1 - 1));
                if (t2 != std::string_view::npos) {
                    const size_t t3 = val.find('\t', t2 + 1);
                    p.radix = std::string(val.substr(t2 + 1, t3 == std::string_view::npos ? std::string_view::npos : t3 - t2 - 1));
                    if (t3 != std::string_view::npos) width = static_cast<u32>(std::strtoul(std::string(val.substr(t3 + 1)).c_str(), nullptr, 10));
                }
            }
            // (Its width: as its compare value has it, "eq8'hXX"; else from its name's range.)
            p.width = width_in_name(p.name);
            if (const size_t q = p.compare.find('\''); q != std::string::npos) {
                size_t d = q;
                while (d > 0 && std::isdigit(static_cast<unsigned char>(p.compare[d - 1]))) --d;
                if (d < q) p.width = static_cast<u32>(std::strtoul(p.compare.substr(d, q - d).c_str(), nullptr, 10));
            }
            if (width) p.width = width;
            s.probes.push_back(std::move(p));
        } else if (key == "vio") {
            // "hw_vio_1\tin\tNAME\tVALUE\tWIDTH\tRADIX"
            std::vector<std::string_view> f;
            for (size_t a = 0; a <= val.size();) {
                const size_t tab = std::min(val.find('\t', a), val.size());
                f.push_back(val.substr(a, tab - a));
                a = tab + 1;
            }
            if (f.size() < 4) continue;
            VioProbe p;
            p.vio = std::string(f[0]);
            p.output = f[1] == "out";
            p.name = std::string(f[2]);
            p.value = std::string(f[3]);
            p.width = f.size() > 4 ? static_cast<u32>(std::strtoul(std::string(f[4]).c_str(), nullptr, 10)) : 0;
            if (!p.width) p.width = width_in_name(p.name);
            if (f.size() > 5) p.radix = std::string(f[5]);
            s.vio.push_back(std::move(p));
        }
    }
    if (s.device.empty()) {
        if (why) *why = "Vivado named no device";
        return false;
    }
    *out = std::move(s);
    return true;
}

IlaCompare ila_compare_parse(std::string_view v, u32 width) {
    IlaCompare c;
    c.width = std::max(1u, width);
    std::string_view rest = v;
    bool op_found = false;
    for (const auto& [op, name] : kOps)
        if (rest.starts_with(name)) {
            c.op = op;
            rest.remove_prefix(name.size());
            op_found = true;
            break;
        }
    const size_t q = rest.find('\'');
    if (!op_found || q == std::string_view::npos || q + 1 >= rest.size()) {
        c.op = IlaOp::kAny;
        c.value = any_value(c.width, &c.radix);
        return c;
    }
    if (q > 0) c.width = std::max(1u, static_cast<u32>(std::strtoul(std::string(rest.substr(0, q)).c_str(), nullptr, 10)));
    c.radix = static_cast<char>(std::tolower(static_cast<unsigned char>(rest[q + 1])));
    c.value = std::string(rest.substr(q + 2));
    if (c.radix == 'b' && c.value.size() == 1 && c.op == IlaOp::kEq) {
        const char e = static_cast<char>(std::toupper(static_cast<unsigned char>(c.value[0])));
        if (e == 'R') c.op = IlaOp::kRising;
        else if (e == 'F') c.op = IlaOp::kFalling;
        else if (e == 'B') c.op = IlaOp::kEither;
    }
    if (c.op == IlaOp::kEq && all_x(c.value)) c.op = IlaOp::kAny;
    return c;
}

std::string ila_compare_text(const IlaCompare& c) {
    const std::string w = std::to_string(c.width);
    switch (c.op) {
        case IlaOp::kRising: return "eq" + w + "'bR";
        case IlaOp::kFalling: return "eq" + w + "'bF";
        case IlaOp::kEither: return "eq" + w + "'bB";
        case IlaOp::kAny: {
            char r = 'h';
            const std::string v = any_value(c.width, &r);
            return "eq" + w + "'" + r + v;
        }
        default: break;
    }
    std::string_view name = "eq";
    for (const auto& [op, n] : kOps)
        if (op == c.op) name = n;
    std::string v = c.value;
    // (Vivado's: as many digits as the width needs, zeros before.)
    if (c.radix == 'h' && v.size() < (c.width + 3) / 4) v.insert(0, (c.width + 3) / 4 - v.size(), '0');
    if (c.radix == 'b' && v.size() < c.width) v.insert(0, c.width - v.size(), '0');
    return std::string(name) + w + "'" + c.radix + v;
}

std::string ila_compare_shown(const IlaCompare& c) {
    switch (c.op) {
        case IlaOp::kRising: return "rising";
        case IlaOp::kFalling: return "falling";
        case IlaOp::kEither: return "either edge";
        case IlaOp::kAny: return "any";
        default: break;
    }
    static constexpr std::string_view kSym[] = {"==", "!=", "<", "<=", ">", ">="};
    const std::string_view sym = kSym[static_cast<int>(c.op)];
    const std::string v = c.radix == 'h' ? "0x" + c.value : c.radix == 'b' ? "0b" + c.value : c.value;
    return std::string(sym) + " " + v;
}

IlaOp ila_op_step(IlaOp op, u32 width, int by) {
    constexpr int kCount = 10;
    int i = static_cast<int>(op);
    for (int step = 0; step < kCount; ++step) {
        i = ((i + by) % kCount + kCount) % kCount;
        const IlaOp o = static_cast<IlaOp>(i);
        if (width == 1 || !(o == IlaOp::kRising || o == IlaOp::kFalling || o == IlaOp::kEither)) return o;
    }
    return op;
}

std::string vio_shown(const VioProbe& p) {
    if (p.value.empty()) return "-";
    if (p.radix == "HEX") return "0x" + p.value;
    if (p.radix == "BINARY" || (p.radix.empty() && p.width == 1)) return "0b" + p.value;
    if (p.radix == "OCTAL") return "0o" + p.value;
    return p.value;
}

std::string vio_set_tcl(const VioProbe& p, std::string_view typed, std::string* why) {
    IlaCompare c;
    c.op = IlaOp::kEq;
    c.width = std::max(1u, p.width);
    if (!ila_value_typed(typed, &c, why)) return {};
    if (c.value.find('X') != std::string::npos) {
        *why = "An output has no don't-care bits: " + std::string(typed);
        return {};
    }
    const char* radix = c.radix == 'b' ? "BINARY" : c.radix == 'h' ? "HEX" : "UNSIGNED";
    const std::string probe = "[get_hw_probes " + tcl_braced(p.name) + " -of_objects [get_hw_vios " + tcl_braced(p.vio) + "]]";
    return "set ::blit_q " + probe + "; set_property OUTPUT_VALUE_RADIX " + radix + " $::blit_q; set_property OUTPUT_VALUE " + c.value + " $::blit_q; commit_hw_vio $::blit_q";
}

bool ila_value_typed(std::string_view typed, IlaCompare* c, std::string* why) {
    std::string t;
    for (const char ch : typed)
        if (!std::isspace(static_cast<unsigned char>(ch)) && ch != '_') t += ch;
    char radix = 0;
    if (const size_t q = t.find('\''); q != std::string::npos && q + 1 < t.size()) {  // (Verilog's: 8'h40)
        radix = static_cast<char>(std::tolower(static_cast<unsigned char>(t[q + 1])));
        t = t.substr(q + 2);
        if (radix == 'd') radix = 'u';
    } else if (t.starts_with("0x") || t.starts_with("0X")) {
        radix = 'h', t = t.substr(2);
    } else if (t.starts_with("0b") || t.starts_with("0B")) {
        radix = 'b', t = t.substr(2);
    } else {
        radix = std::ranges::all_of(t, [](char ch) { return std::isdigit(static_cast<unsigned char>(ch)); }) ? 'u' : 'h';
    }
    if (t.empty()) {
        *why = "No value";
        return false;
    }
    const auto digit_ok = [&](char ch) {
        const char l = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (radix == 'b') return l == '0' || l == '1' || l == 'x';
        if (radix == 'h') return std::isxdigit(static_cast<unsigned char>(l)) || l == 'x';
        return static_cast<bool>(std::isdigit(static_cast<unsigned char>(l)));
    };
    if (!(radix == 'b' || radix == 'h' || radix == 'u') || !std::ranges::all_of(t, digit_ok)) {
        *why = "Not a value: " + std::string(typed);
        return false;
    }
    // (Fits the probe: its bits, as many as the width.)
    while (t.size() > 1 && t[0] == '0') t.erase(0, 1);
    const u32 w = c->width;
    bool fits = true;
    if (radix == 'b') fits = t.size() <= w;
    else if (radix == 'h') fits = t.size() < (w + 3) / 4 || (t.size() == (w + 3) / 4 && (w % 4 == 0 || std::tolower(static_cast<unsigned char>(t[0])) == 'x' || std::strtoul(t.substr(0, 1).c_str(), nullptr, 16) < (1ul << (w % 4))));
    else fits = w >= 64 || (t.size() <= 20 && std::strtoull(t.c_str(), nullptr, 10) < (1ull << w));
    if (!fits) {
        *why = std::string(typed) + " does not fit in " + std::to_string(w) + (w == 1 ? " bit" : " bits");
        return false;
    }
    for (char& ch : t) ch = static_cast<char>(radix == 'u' ? ch : ch == 'x' ? 'X' : std::toupper(static_cast<unsigned char>(ch)));
    c->radix = radix;
    c->value = t;
    if (c->op == IlaOp::kAny || c->op == IlaOp::kRising || c->op == IlaOp::kFalling || c->op == IlaOp::kEither) c->op = IlaOp::kEq;
    return true;
}

}  // namespace blit
