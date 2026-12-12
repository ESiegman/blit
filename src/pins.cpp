#include "pins.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <set>

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

std::string ext_of(std::string_view path) {
    const size_t dot = path.rfind('.'), slash = path.rfind('/');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) return {};
    return lower(path.substr(dot + 1));
}

// ---------------------------------------------------------------- Tcl, as constraint files write it

struct TclCmd {
    std::vector<std::string> words;  // (a braced word without its braces; a quoted one without its quotes; a bracketed one with its brackets)
    u32 line = 0;
};

// The commands of a Tcl text (comments, continuations and ; taken as Tcl takes them).
std::vector<TclCmd> tcl_commands(std::string_view s) {
    std::vector<TclCmd> out;
    TclCmd cmd;
    u32 line = 1;
    size_t i = 0;
    auto end_cmd = [&] {
        if (!cmd.words.empty()) out.push_back(std::move(cmd));
        cmd = TclCmd{};
    };
    while (i < s.size()) {
        const char c = s[i];
        if (c == '\n' || c == ';') {
            if (c == '\n') ++line;
            ++i;
            end_cmd();
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            ++i;
            continue;
        }
        if (c == '\\' && i + 1 < s.size() && (s[i + 1] == '\n' || (s[i + 1] == '\r' && i + 2 < s.size() && s[i + 2] == '\n'))) {  // (a line continued)
            i += s[i + 1] == '\n' ? 2 : 3;
            ++line;
            continue;
        }
        if (c == '#' && cmd.words.empty()) {
            while (i < s.size() && s[i] != '\n') ++i;
            continue;
        }
        if (cmd.words.empty()) cmd.line = line;
        std::string w;
        if (c == '{') {
            int depth = 0;
            size_t j = i;
            for (; j < s.size(); ++j) {
                if (s[j] == '\n') ++line;
                if (s[j] == '\\') {
                    ++j;
                    continue;
                }
                if (s[j] == '{') ++depth;
                else if (s[j] == '}' && --depth == 0) break;
            }
            w = std::string(s.substr(i + 1, std::min(j, s.size()) - i - 1));
            i = std::min(j + 1, s.size());
        } else if (c == '"') {
            size_t j = i + 1;
            for (; j < s.size() && s[j] != '"'; ++j) {
                if (s[j] == '\n') ++line;
                if (s[j] == '\\') ++j;
            }
            w = std::string(s.substr(i + 1, std::min(j, s.size()) - i - 1));
            i = std::min(j + 1, s.size());
        } else {
            int depth = 0;  // (brackets, kept whole)
            size_t j = i;
            for (; j < s.size(); ++j) {
                const char d = s[j];
                if (d == '\\' && j + 1 < s.size()) {
                    ++j;
                    continue;
                }
                if (d == '[') ++depth;
                else if (d == ']' && depth > 0) --depth;
                else if (depth == 0 && (d == ' ' || d == '\t' || d == '\n' || d == ';' || d == '\r')) break;
                else if (d == '\n') ++line;
            }
            w = std::string(s.substr(i, j - i));
            i = j;
        }
        cmd.words.push_back(std::move(w));
    }
    end_cmd();
    return out;
}

// A Tcl list's elements (braces taken off).
std::vector<std::string> tcl_words(std::string_view s) {
    std::vector<std::string> out;
    for (TclCmd& c : tcl_commands(s))
        for (std::string& w : c.words) out.push_back(std::move(w));
    return out;
}

// The port names [get_ports ...] (or a bare name) gives; none for -of, -filter, all_inputs and the like.
std::vector<std::string> port_names(std::string_view obj) {
    std::string_view s = obj;
    if (!s.starts_with('[') || !s.ends_with(']')) return {std::string(s)};
    s = s.substr(1, s.size() - 2);
    const std::vector<std::string> w = tcl_words(s);
    if (w.empty() || (w[0] != "get_ports" && w[0] != "get_port")) return {};
    std::vector<std::string> out;
    for (size_t k = 1; k < w.size(); ++k) {
        if (w[k] == "-quiet" || w[k] == "-nocase") continue;
        if (w[k].starts_with('-')) return {};  // (-of_objects, -filter, -regexp: not names)
        for (std::string& n : tcl_words(w[k])) out.push_back(std::move(n));
    }
    return out;
}

std::string prop_of(std::string_view key) {
    const std::string k = lower(key);
    if (k == "package_pin" || k == "loc") return "pin";
    if (k == "iostandard" || k == "io_type" || k == "io_standard") return "iostd";
    if (k == "drive" || k == "current_strength_new") return "drive";
    if (k == "slew" || k == "slewrate" || k == "slew_rate") return "slew";
    return {};
}

void tcl_settings(std::string_view path, std::string_view text, std::vector<PinSetting>* out) {
    const std::string file(path);
    for (const TclCmd& c : tcl_commands(text)) {
        const std::vector<std::string>& w = c.words;
        auto put = [&](const std::vector<std::string>& names, const std::string& prop, const std::string& value) {
            if (prop.empty()) return;
            for (const std::string& n : names) out->push_back({n, prop, value, file, c.line});
        };
        if (w[0] == "set_property" && w.size() >= 4) {
            if (w[1] == "-dict") {
                const std::vector<std::string> kv = tcl_words(w[2]), names = port_names(w[3]);
                for (size_t k = 0; k + 1 < kv.size(); k += 2) put(names, prop_of(kv[k]), kv[k + 1]);
            } else {
                put(port_names(w[3]), prop_of(w[1]), w[2]);
            }
        } else if (w[0] == "create_clock" && w.size() >= 2) {  // (-period 10 [get_ports clk]: the port a clock, its period)
            std::string period;
            for (size_t k = 1; k + 1 < w.size(); ++k)
                if (w[k] == "-period") period = w[k + 1];
            const std::string& last = w.back();
            const bool named = last.starts_with('[') || (!last.starts_with('-') && w.size() >= 3 && w[w.size() - 2] != "-period" && w[w.size() - 2] != "-name" && w[w.size() - 2] != "-waveform");
            if (named) put(port_names(last), "clock", period.empty() ? "?" : period);
        } else if (w[0] == "ldc_set_location" && w.size() >= 4) {  // (Radiant: -site {A1} [get_ports x])
            for (size_t k = 1; k + 1 < w.size(); ++k)
                if (w[k] == "-site") put(port_names(w.back()), "pin", w[k + 1]);
        } else if (w[0] == "ldc_set_port" && w.size() >= 4) {  // (-iobuf {IO_TYPE=LVCMOS33 DRIVE=8} [get_ports x])
            for (size_t k = 1; k + 1 < w.size(); ++k)
                if (w[k] == "-iobuf")
                    for (const std::string& a : tcl_words(w[k + 1]))
                        if (const size_t eq = a.find('='); eq != std::string::npos) put(port_names(w.back()), prop_of(a.substr(0, eq)), a.substr(eq + 1));
        } else if (w[0] == "set_location_assignment" && w.size() >= 4) {  // (Quartus: PIN_A1 -to name)
            std::string pin = w[1];
            if (pin.starts_with("PIN_")) pin.erase(0, 4);
            for (size_t k = 2; k + 1 < w.size(); ++k)
                if (w[k] == "-to") put({w[k + 1]}, "pin", pin);
        } else if (w[0] == "set_instance_assignment") {  // (-name IO_STANDARD "3.3-V LVTTL" -to name)
            std::string name, value, to;
            for (size_t k = 1; k + 1 < w.size(); ++k) {
                if (w[k] == "-name") name = w[k + 1], value = k + 2 < w.size() ? w[k + 2] : std::string();
                if (w[k] == "-to") to = w[k + 1];
            }
            if (!to.empty()) put({to}, prop_of(name), value);
        }
    }
}

// Lines of words (PCF), or ;-ended statements (LPF, CST): each with its line.
std::vector<TclCmd> statements(std::string_view text, bool semicolons) {
    std::vector<TclCmd> out;
    u32 line = 1;
    TclCmd cur;
    std::string word;
    bool quoted = false;
    auto end_word = [&] {
        if (!word.empty()) {
            if (cur.words.empty()) cur.line = line;
            cur.words.push_back(std::move(word));
        }
        word.clear();
    };
    auto end_cmd = [&] {
        end_word();
        if (!cur.words.empty()) out.push_back(std::move(cur));
        cur = TclCmd{};
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '"') {
            quoted = !quoted;
            continue;
        }
        if (!quoted && (c == '#' || (c == '/' && i + 1 < text.size() && text[i + 1] == '/'))) {
            while (i + 1 < text.size() && text[i + 1] != '\n') ++i;
            continue;
        }
        if (c == '\n') {
            ++line;
            if (!semicolons) end_cmd();
            else end_word();
            continue;
        }
        if (!quoted && semicolons && c == ';') {
            end_cmd();
            continue;
        }
        if (!quoted && (c == ' ' || c == '\t' || c == '\r')) {
            end_word();
            continue;
        }
        word += c;
    }
    end_cmd();
    return out;
}

}  // namespace

bool pins_constraint_file(std::string_view path) {
    const std::string e = ext_of(path);
    return e == "xdc" || e == "sdc" || e == "pcf" || e == "lpf" || e == "pdc" || e == "cst" || e == "qsf";
}

std::vector<PinSetting> pins_read(std::string_view path, std::string_view text) {
    std::vector<PinSetting> out;
    const std::string e = ext_of(path), file(path);
    if (e == "xdc" || e == "sdc" || e == "pdc" || e == "qsf") {
        tcl_settings(path, text, &out);
    } else if (e == "pcf") {  // set_io [-nowarn] [-pullup yes] NAME PIN
        for (const TclCmd& c : statements(text, false)) {
            if (c.words[0] != "set_io") continue;
            std::vector<std::string> plain;
            for (size_t k = 1; k < c.words.size(); ++k) {
                if (c.words[k] == "-pullup" || c.words[k] == "-pullup_resistor") {
                    ++k;
                    continue;
                }
                if (!c.words[k].starts_with('-')) plain.push_back(c.words[k]);
            }
            if (plain.size() >= 2) out.push_back({plain[plain.size() - 2], "pin", plain.back(), file, c.line});
        }
    } else if (e == "lpf" || e == "cst") {
        for (const TclCmd& c : statements(text, true)) {
            const std::vector<std::string>& w = c.words;
            const std::string head = lower(w[0]);
            if (head == "locate" && w.size() >= 5 && lower(w[1]) == "comp" && lower(w[3]) == "site") {  // LOCATE COMP "x" SITE "A1"
                out.push_back({w[2], "pin", w[4], file, c.line});
            } else if (head == "io_loc" && w.size() >= 3) {  // IO_LOC "x" 10
                out.push_back({w[1], "pin", w[2].substr(0, w[2].find(',')), file, c.line});
            } else if ((head == "iobuf" && w.size() >= 3 && lower(w[1]) == "port") || (head == "io_port" && w.size() >= 2)) {  // IOBUF PORT "x" K=V ...; IO_PORT "x" K=V ...
                const size_t name = head == "iobuf" ? 2 : 1;
                for (size_t k = name + 1; k < w.size(); ++k)
                    if (const size_t eq = w[k].find('='); eq != std::string::npos)
                        if (const std::string p = prop_of(w[k].substr(0, eq)); !p.empty()) out.push_back({w[name], p, w[k].substr(eq + 1), file, c.line});
            }
        }
    }
    return out;
}

std::vector<PinPort> pins_bits(const std::string& name, const std::string& dir, bool ranged, i32 msb, i32 lsb) {
    if (!ranged) return {{name, dir}};
    std::vector<PinPort> out;
    const i32 step = msb >= lsb ? -1 : 1;
    for (i32 b = msb;; b += step) {
        out.push_back({name + "[" + std::to_string(b) + "]", dir});
        if (b == lsb || out.size() > 4096) break;
    }
    return out;
}

bool pins_match(std::string_view p, std::string_view n) {
    if (p.find_first_of("*?") == std::string_view::npos) return p == n;
    // (iterative glob: * any run, ? one; [ and ] as themselves, as port names have them)
    size_t pi = 0, ni = 0, star = std::string_view::npos, mark = 0;
    while (ni < n.size()) {
        if (pi < p.size() && (p[pi] == '?' || p[pi] == n[ni])) {
            ++pi, ++ni;
        } else if (pi < p.size() && p[pi] == '*') {
            star = pi++, mark = ni;
        } else if (star != std::string_view::npos) {
            pi = star + 1, ni = ++mark;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == '*') ++pi;
    return pi == p.size();
}

bool PackagePin::user() const { return function.starts_with("IO"); }

std::vector<std::string> pins_prjxray_paths(std::string_view part) {
    static constexpr std::pair<std::string_view, std::string_view> kFamilies[] = {{"xc7a", "artix7"}, {"xc7k", "kintex7"}, {"xc7z", "zynq7"}, {"xc7s", "spartan7"}};
    std::string_view family;
    for (const auto& [prefix, name] : kFamilies)
        if (part.starts_with(prefix)) family = name;
    if (family.empty() || part.size() > 64) return {};
    for (const char c : part)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-') return {};
    const std::string_view base = part.substr(0, part.find('-'));
    std::vector<std::string> out;
    auto add = [&](std::string_view p) {
        std::string path = std::string(family) + "/" + std::string(p) + "/package_pins.csv";
        if (std::ranges::find(out, path) == out.end()) out.push_back(std::move(path));
    };
    add(part);
    for (const char* grade : {"-1", "-2", "-3"}) add(std::string(base) + grade);
    return out;
}

std::vector<PackagePin> pins_package_csv(std::string_view text) {
    std::vector<PackagePin> out;
    size_t col_pin = 0, col_bank = 1, col_fn = 4;
    bool header = true;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        if (l.empty()) continue;
        std::vector<std::string> f;
        for (size_t a = 0; a <= l.size();) {
            const size_t c = std::min(l.find(',', a), l.size());
            f.emplace_back(l.substr(a, c - a));
            a = c + 1;
        }
        if (header) {
            header = false;
            for (size_t k = 0; k < f.size(); ++k) {
                if (f[k] == "pin") col_pin = k;
                if (f[k] == "bank") col_bank = k;
                if (f[k] == "pin_function") col_fn = k;
            }
            if (std::ranges::find(f, std::string_view("pin")) != f.end()) continue;
        }
        if (f.size() <= std::max({col_pin, col_bank, col_fn})) continue;
        out.push_back({f[col_pin], f[col_bank], f[col_fn]});
    }
    return out;
}

namespace {
constexpr std::string_view kRowLetters = "ABCDEFGHJKLMNPRTUVWY";  // (I O Q S X Z left out)
}

std::string pins_row_name(u32 row) {
    const u32 n = static_cast<u32>(kRowLetters.size());
    if (row < n) return std::string(1, kRowLetters[row]);
    row -= n;
    return std::string(1, kRowLetters[(row / n) % n]) + kRowLetters[row % n];
}

bool pins_ball(std::string_view pin, u32* row, u32* col) {
    size_t k = 0;
    while (k < pin.size() && std::isalpha(static_cast<unsigned char>(pin[k]))) ++k;
    if (k == 0 || k > 2 || k == pin.size()) return false;
    for (size_t d = k; d < pin.size(); ++d)
        if (!std::isdigit(static_cast<unsigned char>(pin[d]))) return false;
    u32 r = 0;
    for (size_t i = 0; i < k; ++i) {
        const size_t at = kRowLetters.find(static_cast<char>(std::toupper(static_cast<unsigned char>(pin[i]))));
        if (at == std::string_view::npos) return false;
        r = i == 0 && k == 2 ? static_cast<u32>(at + 1) * static_cast<u32>(kRowLetters.size()) : r + static_cast<u32>(at);
    }
    const int c = std::atoi(std::string(pin.substr(k)).c_str());
    if (c < 1) return false;
    *row = r, *col = static_cast<u32>(c - 1);
    return true;
}

double pins_voltage(std::string_view iostd) {
    const std::string s = lower(iostd);
    if (s.find("lvttl") != std::string::npos || s.find("3.3") != std::string::npos) return 3.3;
    if (s.find("2.5") != std::string::npos) return 2.5;
    if (s.find("1.8") != std::string::npos) return 1.8;
    // (the digits at the end, or before an _: LVCMOS33, SSTL135, HSTL_I_18, LVDS_25)
    size_t e = s.size();
    while (e > 0 && !std::isdigit(static_cast<unsigned char>(s[e - 1]))) --e;
    size_t b = e;
    while (b > 0 && std::isdigit(static_cast<unsigned char>(s[b - 1]))) --b;
    if (b == e || !(s.starts_with("lvcmos") || s.starts_with("sstl") || s.starts_with("hstl") || s.starts_with("lvds") || s.starts_with("tmds") || s.starts_with("diff_")))
        return 0;
    const std::string d = s.substr(b, e - b);
    if (d == "33") return 3.3;
    if (d == "25") return 2.5;
    if (d == "18") return 1.8;
    if (d == "15") return 1.5;
    if (d == "135") return 1.35;
    if (d == "12") return 1.2;
    if (d == "10") return 1.0;
    return 0;
}

std::vector<PinRow> pins_rows(const std::vector<PinPort>& ports, const std::vector<PinSetting>& settings, const std::vector<PackagePin>& package) {
    std::map<std::string, const PackagePin*> by_pin;
    for (const PackagePin& p : package) by_pin[p.pin] = &p;
    std::vector<PinRow> rows;
    for (const PinPort& port : ports) {
        PinRow r;
        r.port = port;
        const std::string whole = port.name.substr(0, port.name.find('['));
        for (const PinSetting& s : settings) {
            if (!pins_match(s.name, port.name) && !(s.name == whole && s.prop != "pin")) continue;
            if (s.prop == "pin") r.pin = s.value, r.file = s.file, r.line = s.line;
            if (s.prop == "iostd") {
                r.iostd = s.value;
                if (r.file.empty()) r.file = s.file, r.line = s.line;
            }
            if (s.prop == "drive") r.drive = s.value;
            if (s.prop == "slew") r.slew = s.value;
        }
        if (const auto it = by_pin.find(r.pin); it != by_pin.end()) r.bank = it->second->bank, r.function = it->second->function;
        rows.push_back(std::move(r));
    }
    return rows;
}

std::vector<PinProblem> pins_check(const std::string& top, const std::vector<PinRow>& rows, const std::vector<PinSetting>& settings, const std::vector<PackagePin>& package) {
    std::vector<PinProblem> out;
    // (a name the constraints use that no port has)
    std::set<std::pair<std::string, u32>> said;
    for (const PinSetting& s : settings) {
        const std::string whole = s.name.substr(0, s.name.find('['));
        const bool any = std::ranges::any_of(rows, [&](const PinRow& r) { return pins_match(s.name, r.port.name) || r.port.name.substr(0, r.port.name.find('[')) == s.name; });
        if (!any && said.insert({s.file + "\n" + s.name, s.line}).second) out.push_back({s.file, s.line, false, s.name + " is not a port of " + top});
    }
    std::map<std::string, const PackagePin*> by_pin;
    for (const PackagePin& p : package) by_pin[p.pin] = &p;
    std::map<std::string, const PinRow*> on;
    std::map<std::string, std::vector<const PinRow*>> banks;
    for (const PinRow& r : rows) {
        if (r.pin.empty()) {
            out.push_back({r.file, r.line, true, r.port.name + " has no pin"});
            continue;
        }
        if (r.iostd.empty() && r.file.ends_with(".xdc")) out.push_back({r.file, r.line, true, r.port.name + " has no I/O standard (IOSTANDARD): write_bitstream stops"});
        if (const auto [it, fresh] = on.try_emplace(r.pin, &r); !fresh) out.push_back({r.file, r.line, false, it->second->port.name + " and " + r.port.name + " are both on " + r.pin});
        if (!package.empty()) {
            const auto p = by_pin.find(r.pin);
            if (p == by_pin.end()) out.push_back({r.file, r.line, false, r.pin + " is not a pin of the package"});
            else if (!p->second->user()) out.push_back({r.file, r.line, false, r.pin + " is " + p->second->function + ", not a user I/O"});
        }
        if (!r.bank.empty() && pins_voltage(r.iostd) > 0) banks[r.bank].push_back(&r);
        // (A clock's input, by its name, on a clock-capable pin where the
        // package says, with no create_clock in an XDC or SDC: Vivado then
        // checks no timing on it, Timing 38-313, which a build only says at its end.)
        const std::string low = [&] {
            std::string l = r.port.name;
            for (char& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return l;
        }();
        const bool clockish = r.port.dir == "input" && (low.find("clk") != std::string::npos || low.find("clock") != std::string::npos);
        const bool capable = r.function.empty() || r.function.find("CC_") != std::string::npos || r.function.find("GCLK") != std::string::npos;
        if (clockish && capable && (r.file.ends_with(".xdc") || r.file.ends_with(".sdc")) &&
            std::ranges::none_of(settings, [&](const PinSetting& s) { return s.prop == "clock" && (pins_match(s.name, r.port.name) || s.name == r.port.name.substr(0, r.port.name.find('['))); }))
            out.push_back({r.file, r.line, true, r.port.name + " looks like a clock but has no create_clock: Vivado checks no timing on it (Timing 38-313)"});
    }
    for (const auto& [bank, list] : banks) {
        const double first = pins_voltage(list.front()->iostd);
        for (const PinRow* r : list)
            if (std::fabs(pins_voltage(r->iostd) - first) > 0.01)
                out.push_back({r->file, r->line, false,
                               "Bank " + bank + " has " + list.front()->iostd + " (" + list.front()->port.name + ") and " + r->iostd + " (" + r->port.name + "): two voltages"});
    }
    return out;
}

PinEdit pins_assign(std::string_view path, std::string_view file_text, const std::string& port, const std::string& pin) {
    const std::string e = ext_of(path);
    const bool brace = port.find_first_of("[] ") != std::string::npos;
    const std::string tcl_name = brace ? "{" + port + "}" : port;
    std::string add;
    if (e == "pcf") add = "set_io " + port + " " + pin;
    else if (e == "lpf") add = "LOCATE COMP \"" + port + "\" SITE \"" + pin + "\";";
    else if (e == "cst") add = "IO_LOC \"" + port + "\" " + pin + ";";
    else if (e == "pdc") add = "ldc_set_location -site {" + pin + "} [get_ports " + tcl_name + "]";
    else if (e == "qsf") add = "set_location_assignment PIN_" + pin + " -to \"" + port + "\"";
    else add = "set_property PACKAGE_PIN " + pin + " [get_ports " + tcl_name + "]";
    // (the line that sets this port's pin alone: its value changed in place)
    const std::vector<PinSetting> all = pins_read(path, file_text);
    u32 line = 0;
    for (const PinSetting& s : all)
        if (s.prop == "pin" && s.name == port) line = s.line;
    if (!line) return {0, add};
    for (const PinSetting& s : all)  // (a line that names other ports too: left as it is, and a line added after)
        if (s.line == line && s.name != port) return {0, add};
    std::string_view l;
    u32 n = 1;
    for (size_t at = 0; at <= file_text.size(); ++n) {
        const size_t nl = std::min(file_text.find('\n', at), file_text.size());
        if (n == line) {
            l = file_text.substr(at, nl - at);
            break;
        }
        at = nl + 1;
    }
    std::string text(l);
    auto replace_after = [&](std::string_view key, bool skip_open) {
        const std::string low = lower(text);
        size_t k = low.find(lower(key));
        if (k == std::string::npos) return false;
        k += key.size();
        while (k < text.size() && (text[k] == ' ' || text[k] == '\t' || (skip_open && (text[k] == '{' || text[k] == '"')))) ++k;
        size_t end = k;
        while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end])) && text[end] != '}' && text[end] != '"' && text[end] != ';' && text[end] != ']') ++end;
        if (end == k) return false;
        text.replace(k, end - k, pin);
        return true;
    };
    bool done = false;
    if (e == "pcf") {
        size_t end = text.find_last_not_of(" \t\r");
        const size_t hash = text.find('#');
        if (hash != std::string::npos) end = text.find_last_not_of(" \t\r", hash == 0 ? 0 : hash - 1);
        if (end != std::string::npos) {
            const size_t b = text.find_last_of(" \t", end);
            if (b != std::string::npos) text.replace(b + 1, end - b, pin), done = true;
        }
    } else if (e == "lpf") {
        done = replace_after("SITE", true);
    } else if (e == "cst") {
        const size_t q = text.find('"', text.find('"') + 1);
        if (q != std::string::npos) {
            size_t k = q + 1;
            while (k < text.size() && (text[k] == ' ' || text[k] == '\t')) ++k;
            size_t end = k;
            while (end < text.size() && text[end] != ';' && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
            if (end > k) text.replace(k, end - k, pin), done = true;
        }
    } else if (e == "pdc") {
        done = replace_after("-site", true);
    } else if (e == "qsf") {
        done = replace_after("PIN_", false);
    } else {
        done = replace_after("PACKAGE_PIN", true) || replace_after("LOC", true);
    }
    if (!done) return {0, add};
    return {line, text};
}

}  // namespace blit
