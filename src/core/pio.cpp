#include "pio.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

u32 word_at(std::string_view b, size_t off) {
    u32 v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | static_cast<u8>(b[off + static_cast<size_t>(i)]);
    return v;
}

std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }

// Runs of spaces as one (pioasm pads its columns).
std::string squeeze(std::string_view s) {
    std::string out;
    for (char c : trim(s)) {
        if (c == ' ' && !out.empty() && out.back() == ' ') continue;
        out += c;
    }
    return out;
}

bool ident_char(char c) { return std::isalnum(static_cast<u8>(c)) || c == '_'; }

template <class Fn>
void each_line(std::string_view text, Fn fn) {
    i64 n = 0;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        fn(text.substr(0, nl), n++);
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

}  // namespace

// pioasm's own disassembler (pico-sdk tools/pioasm/pio_disassembler.cpp),
// its columns not padded.
std::string pio_disasm(u16 inst, u32 sideset_count, bool side_en, bool pindirs) {
    (void)pindirs;  // (pioasm writes `side` for pins and pindirs alike)
    const u32 major = (inst >> 13u) & 7u, arg1 = (inst >> 5u) & 7u, arg2 = inst & 0x1Fu;
    std::string op, guts;
    bool invalid = false;
    auto n = [](u32 v) { return std::to_string(v); };
    switch (major) {
        case 0: {
            static const char* const cond[] = {"", "!x, ", "x--, ", "!y, ", "y--, ", "x != y, ", "pin, ", "!osre, "};
            op = "jmp", guts = cond[arg1] + n(arg2);
            break;
        }
        case 1: {
            switch (arg1 & 3u) {
                case 0: guts = "gpio, " + n(arg2); break;
                case 1: guts = "pin, " + n(arg2); break;
                case 2:
                    guts = "irq";
                    if (arg2 & 8u) guts += arg2 & 0x10u ? " next" : " prev";
                    guts += ", " + n(arg2 & 7u);
                    if ((arg2 & 0x18u) == 0x10u) guts += " rel";
                    break;
                default:
                    if (arg2 & 0x1Cu) invalid = true;
                    else guts = arg2 ? "jmppin + " + n(arg2 & 3u) : "jmppin";
            }
            op = "wait", guts = std::string(arg1 & 4u ? "1 " : "0 ") + guts;
            break;
        }
        case 2: {
            static const char* const src[] = {"pins", "x", "y", "null", "", "status", "isr", "osr"};
            if (!*src[arg1]) invalid = true;
            op = "in", guts = std::string(src[arg1]) + ", " + n(arg2 ? arg2 : 32);
            break;
        }
        case 3: {
            static const char* const dst[] = {"pins", "x", "y", "null", "pindirs", "pc", "isr", "exec"};
            op = "out", guts = std::string(dst[arg1]) + ", " + n(arg2 ? arg2 : 32);
            break;
        }
        case 4:
            if (arg2) {  // (the RP2350's mov to and from the RX FIFO)
                if ((arg1 & 3u) || !(arg2 & 0x10u)) {
                    invalid = true;
                } else {
                    const std::string index = arg2 & 8u ? n(arg2 & 3u) : "y";
                    op = "mov", guts = arg1 & 4u ? "osr, rxfifo[" + index + "]" : "rxfifo[" + index + "], isr";
                }
            } else {
                op = arg1 & 4u ? "pull" : "push";
                if (arg1 & 2u) guts = arg1 & 4u ? "ifempty " : "iffull ";
                guts += arg1 & 1u ? "block" : "noblock";
            }
            break;
        case 5: {
            static const char* const dst[] = {"pins", "x", "y", "pindirs", "exec", "pc", "isr", "osr"};
            static const char* const src[] = {"pins", "x", "y", "null", "", "status", "isr", "osr"};
            const std::string d = dst[arg1], s = src[arg2 & 7u];
            const u32 operation = arg2 >> 3u;
            if (s.empty() || operation == 3) invalid = true;
            if (d == s && !operation && (arg1 == 1 || arg2 == 2)) op = "nop";
            else op = "mov", guts = d + ", " + (operation == 1 ? "~" : operation == 2 ? "::" : "") + s;
            break;
        }
        case 6:
            if (arg1 & 4u) {
                invalid = true;
            } else {
                op = "irq";
                guts = std::string(arg1 & 2u ? "clear " : arg1 & 1u ? "wait " : "nowait ") + n(arg2 & 7u);
                switch (arg2 & 0x18u) {
                    case 0x10: guts += " rel"; break;
                    case 0x08: guts = "prev " + guts; break;
                    case 0x18: guts = "next " + guts; break;
                    default: break;
                }
            }
            break;
        default: {
            static const char* const dst[] = {"pins", "x", "y", "", "pindirs", "", "", ""};
            if (!*dst[arg1]) invalid = true;
            op = "set", guts = std::string(dst[arg1]) + ", " + n(arg2);
        }
    }
    if (invalid) return "reserved";
    std::string out = op;
    if (!guts.empty()) out += " " + guts;
    u32 delay = (inst >> 8u) & 0x1Fu;
    if (sideset_count > 5) sideset_count = 5;
    if (sideset_count && (!side_en || (delay & 0x10u))) out += " side " + n((delay & (side_en ? 0xFu : 0x1Fu)) >> (5u - sideset_count));
    delay &= (1u << (5 - sideset_count)) - 1u;
    if (delay) out += " [" + n(delay) + "]";
    return out;
}

std::string PioSm::instruction() const { return pio_disasm(static_cast<u16>(instr), pinctrl >> 29, execctrl >> 30 & 1, execctrl >> 29 & 1); }

bool pio_block_take(std::string_view head, std::string_view irq, std::string_view pads, std::string_view sms, PioBlock* out) {
    if (head.size() < 16 || irq.size() < 4 || sms.size() < 0x60) return false;
    out->ctrl = word_at(head, 0), out->fstat = word_at(head, 4), out->fdebug = word_at(head, 8), out->flevel = word_at(head, 12);
    out->irq = word_at(irq, 0);
    if (pads.size() >= 8) out->padout = word_at(pads, 0), out->padoe = word_at(pads, 4);
    for (u32 i = 0; i < 4; ++i) {
        PioSm& s = out->sm[i];
        const size_t at = i * 0x18;
        s.clkdiv = word_at(sms, at), s.execctrl = word_at(sms, at + 4), s.shiftctrl = word_at(sms, at + 8);
        s.addr = word_at(sms, at + 12) & 31, s.instr = word_at(sms, at + 16) & 0xFFFF, s.pinctrl = word_at(sms, at + 20);
        s.enabled = out->ctrl >> i & 1;
        s.tx_level = out->flevel >> (8 * i) & 15, s.rx_level = out->flevel >> (8 * i + 4) & 15;
        s.rx_full = out->fstat >> i & 1, s.rx_empty = out->fstat >> (8 + i) & 1, s.tx_full = out->fstat >> (16 + i) & 1, s.tx_empty = out->fstat >> (24 + i) & 1;
        s.rx_stall = out->fdebug >> i & 1, s.rx_under = out->fdebug >> (8 + i) & 1, s.tx_over = out->fdebug >> (16 + i) & 1, s.tx_stall = out->fdebug >> (24 + i) & 1;
    }
    out->read = true;
    return true;
}

std::vector<u64> pio_bases(std::string_view chip) {
    std::string c;
    for (char ch : chip) c += static_cast<char>(std::tolower(static_cast<u8>(ch)));
    if (c.starts_with("rp2040")) return {0x50200000, 0x50300000};
    if (c.starts_with("rp2350") || c.starts_with("rp235")) return {0x50200000, 0x50300000, 0x50400000};
    return {};
}

// pioasm's C header (c_sdk_output.cpp): `#define NAME_wrap_target N`,
// `#define NAME_wrap N`, then `static const uint16_t NAME_program_instructions[] = {`
// with a line a word (`    0x6221, //  0: out    x, 1    side 0 [2]`),
// then the pio_program with its `.origin = N,`.
std::vector<PioProgram> pio_header_programs(std::string_view text, const std::string& path) {
    std::vector<PioProgram> out;
    PioProgram* in = nullptr;  // (the array being read)
    PioProgram* origin_of = nullptr;
    std::vector<std::pair<std::string, i32>> defines;
    each_line(text, [&](std::string_view raw, i64) {
        const std::string_view l = trim(raw);
        if (l.starts_with("#define ")) {
            std::string_view rest = trim(l.substr(8));
            const size_t sp = rest.find_first_of(" \t");
            if (sp == std::string_view::npos) return;
            const std::string_view value = trim(rest.substr(sp));
            if (value.empty() || !(std::isdigit(static_cast<u8>(value[0])) || value[0] == '-')) return;
            defines.emplace_back(std::string(rest.substr(0, sp)), std::atoi(std::string(value).c_str()));
            return;
        }
        if (in) {
            if (l.starts_with("};")) {
                in = nullptr;
                return;
            }
            if (!l.starts_with("0x")) return;
            const u16 w = static_cast<u16>(std::strtoul(std::string(l.substr(0, 6)).c_str(), nullptr, 16));
            std::string t;
            const size_t c = l.find("//");
            if (c != std::string_view::npos) {
                std::string_view rest = l.substr(c + 2);
                const size_t colon = rest.find(':');
                if (colon != std::string_view::npos) rest = rest.substr(colon + 1);
                t = squeeze(rest);
            }
            in->words.push_back(w);
            in->text.push_back(std::move(t));
            return;
        }
        constexpr std::string_view kArr = "_program_instructions[]";
        if (const size_t a = l.find(kArr); a != std::string_view::npos && l.find("uint16_t") != std::string_view::npos) {
            size_t s = a;
            while (s > 0 && ident_char(l[s - 1])) --s;
            PioProgram p;
            p.name = std::string(l.substr(s, a - s));
            p.header = path;
            out.push_back(std::move(p));
            in = &out.back();
            return;
        }
        if (l.find("struct pio_program ") != std::string_view::npos) {
            origin_of = nullptr;
            for (PioProgram& p : out)
                if (l.find(" " + p.name + "_program ") != std::string_view::npos || l.find(" " + p.name + "_program=") != std::string_view::npos) origin_of = &p;
            return;
        }
        if (origin_of && l.starts_with(".origin")) {
            const size_t eq = l.find('=');
            if (eq != std::string_view::npos) origin_of->origin = std::atoi(std::string(trim(l.substr(eq + 1))).c_str());
            origin_of = nullptr;
        }
    });
    for (PioProgram& p : out) {
        for (const auto& [name, value] : defines) {
            if (name == p.name + "_wrap_target") p.wrap_target = value;
            else if (name == p.name + "_wrap") p.wrap = value;
        }
        if (p.wrap < 0) p.wrap = static_cast<i32>(p.words.size()) - 1;
        p.lines.assign(p.words.size(), -1);
    }
    return out;
}

// A .pio file (pioasm's parser.yy, as far as lines go): `.program NAME`
// starts a program; in it, a line holds an instruction unless it is blank,
// a comment (`;` or `//` to its end, `/* */` over any lines), a directive (`.`), or
// a label alone (`name:`, `public name:`); `% target {` to `%}` is code.
std::vector<std::pair<std::string, std::vector<i64>>> pio_source_lines(std::string_view text) {
    std::vector<std::pair<std::string, std::vector<i64>>> out;
    bool code = false, comment = false;
    each_line(text, [&](std::string_view raw, i64 n) {
        std::string_view l = trim(raw);
        if (code) {
            if (l.starts_with("%}")) code = false;
            return;
        }
        std::string kept;  // (the line, a space for each comment)
        for (size_t i = 0; i < l.size();) {
            if (comment) {
                const size_t end = l.find("*/", i);
                if (end == std::string_view::npos) break;
                comment = false, i = end + 2;
                kept += ' ';
            } else if (l[i] == ';' || l.substr(i, 2) == "//") {
                break;
            } else if (l.substr(i, 2) == "/*") {
                comment = true, i += 2;
            } else {
                kept += l[i++];
            }
        }
        l = trim(kept);
        if (l.starts_with("%")) {
            code = true;
            return;
        }
        if (l.empty()) return;
        if (l.starts_with(".program")) {
            const std::string_view name = trim(l.substr(8));
            size_t e = 0;
            while (e < name.size() && (ident_char(name[e]) || name[e] == '.')) ++e;
            out.emplace_back(std::string(name.substr(0, e)), std::vector<i64>{});
            return;
        }
        if (l.starts_with('.') || out.empty()) return;
        // A label (and `public` before it), then perhaps the instruction.
        if (l.starts_with("public ")) l = trim(l.substr(7));
        size_t e = 0;
        while (e < l.size() && ident_char(l[e])) ++e;
        if (e > 0 && e < l.size() && l[e] == ':') l = trim(l.substr(e + 1));
        if (l.empty()) return;
        out.back().second.push_back(n);
    });
    return out;
}

PioWhere pio_where(const PioSm& sm, std::span<const PioProgram> programs) {
    PioWhere w;
    const u32 bottom = sm.wrap_bottom(), top = sm.wrap_top();
    // The program loaded where its wrap puts it, holding the machine's
    // instruction where the machine is (a jmp's target moved with it, as
    // pio_add_program moves it); else, if just one fits the wrap, that.
    i64 by_wrap = -1;
    int fits = 0;
    for (size_t i = 0; i < programs.size(); ++i) {
        const PioProgram& p = programs[i];
        if (p.words.empty() || static_cast<i64>(bottom) < p.wrap_target) continue;
        const u32 off = bottom - static_cast<u32>(p.wrap_target);
        if (off + static_cast<u32>(p.wrap) != top || off + p.words.size() > 32) continue;
        if (p.origin >= 0 && static_cast<u32>(p.origin) != off) continue;
        if (sm.addr < off || sm.addr >= off + p.words.size()) continue;
        ++fits;
        by_wrap = static_cast<i64>(i);
        u16 want = p.words[sm.addr - off];
        if ((want >> 13) == 0) want = static_cast<u16>((want & ~0x1Fu) | ((want + off) & 0x1Fu));
        if (want == sm.instr) return {static_cast<i64>(i), static_cast<i64>(sm.addr - off), off};
    }
    if (fits == 1) {
        const PioProgram& p = programs[static_cast<size_t>(by_wrap)];
        const u32 off = bottom - static_cast<u32>(p.wrap_target);
        w = {by_wrap, static_cast<i64>(sm.addr - off), off};
    }
    return w;
}

std::vector<PioLine> pio_lines(const PioBlock& b, std::span<const PioProgram> programs, bool rp2350) {
    std::vector<PioLine> out;
    char buf[160];
    auto line = [&](std::string t, u8 st = 0, i64 prog = -1, i64 idx = -1) { out.push_back({std::move(t), st, prog, idx}); };
    std::snprintf(buf, sizeof buf, "PIO%d  0x%08llx", b.index, static_cast<unsigned long long>(b.base));
    std::string head = buf;
    if (!b.read) {
        line(head, 3);
        line("  could not be read", 4);
        return out;
    }
    std::snprintf(buf, sizeof buf, "  IRQ flags 0x%02x", b.irq & 0xFF);
    head += buf;
    line(head, 3);
    for (u32 i = 0; i < 4; ++i) {
        const PioSm& s = b.sm[i];
        const PioWhere w = pio_where(s, programs);
        std::string l = "  SM" + std::to_string(i) + (s.enabled ? s.stalled() ? "  stalled" : "  running" : "  off    ");
        std::snprintf(buf, sizeof buf, "  pc %2u  ", s.addr);
        l += buf;
        l += s.instruction();
        if (w.program >= 0) {
            const PioProgram& p = programs[static_cast<size_t>(w.program)];
            l += "  \xC2\xB7 " + p.name + " +" + std::to_string(w.index);
            const i64 src = static_cast<size_t>(w.index) < p.lines.size() ? p.lines[static_cast<size_t>(w.index)] : -1;
            if (!p.source.empty() && src >= 0) {
                const size_t slash = p.source.find_last_of('/');
                l += " (" + (slash == std::string::npos ? p.source : p.source.substr(slash + 1)) + ":" + std::to_string(src + 1) + ")";
            }
        }
        // (A machine never started, all its registers as reset leaves them: one quiet line.)
        const bool untouched = !s.enabled && s.addr == 0 && s.instr == 0 && s.clkdiv == 0x10000 && s.pinctrl == 0x14000000;
        line(l, s.enabled ? 0 : 4, w.program, w.index);
        if (untouched) continue;
        std::string f = "        TX " + std::to_string(s.tx_level) + "/" + std::to_string(s.tx_depth()) + "  RX " + std::to_string(s.rx_level) + "/" + std::to_string(s.rx_depth());
        std::snprintf(buf, sizeof buf, "  clock \xC3\xB7 %g  wrap %u..%u", s.divider(), s.wrap_bottom(), s.wrap_top());
        f += buf;
        const u32 thresh_in = (s.shiftctrl >> 20) & 31, thresh_out = (s.shiftctrl >> 25) & 31;
        if (s.shiftctrl >> 16 & 1) f += "  autopush " + std::to_string(thresh_in ? thresh_in : 32);
        if (s.shiftctrl >> 17 & 1) f += "  autopull " + std::to_string(thresh_out ? thresh_out : 32);
        line(f, s.enabled ? 0 : 4);
        std::string why;
        if (s.tx_stall) why += "  pulled from an empty TX FIFO";
        if (s.tx_over) why += "  TX written while full (lost)";
        if (s.rx_under) why += "  RX read while empty";
        if (s.rx_stall) why += "  pushed to a full RX FIFO";
        if (!why.empty()) line("        since last cleared (FDEBUG):" + why, 4);
    }
    (void)rp2350;
    return out;
}

}  // namespace blit
