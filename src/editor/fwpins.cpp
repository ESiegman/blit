#include "fwpins.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <optional>
#include <set>

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool digit(char c) { return c >= '0' && c <= '9'; }

struct Word {
    std::string_view text;
    size_t at = 0;
};
std::vector<Word> words_of(std::string_view s) {
    std::vector<Word> out;
    for (size_t i = 0; i < s.size();) {
        if (!word_char(s[i])) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < s.size() && word_char(s[e])) ++e;
        out.push_back({s.substr(i, e - i), i});
        i = e;
    }
    return out;
}

std::optional<u32> number(std::string_view s) {
    if (s.empty() || s.size() > 3 || !std::ranges::all_of(s, digit)) return std::nullopt;
    return static_cast<u32>(std::atoi(std::string(s).c_str()));
}
// The number a word ends with, after one of these prefixes.
std::optional<u32> after(std::string_view w, std::initializer_list<std::string_view> prefixes) {
    for (const std::string_view p : prefixes)
        if (w.starts_with(p))
            if (const auto n = number(w.substr(p.size()))) return n;
    return std::nullopt;
}

// A port's letter ("GPIOA", "GPIOPORTA"), 0 for none.
char port_letter(std::string_view w) {
    for (const std::string_view p : {"GPIOPORT", "GPIO", "PORT"})
        if (w.starts_with(p) && w.size() == p.size() + 1 && w.back() >= 'A' && w.back() <= 'Z') return w.back();
    return 0;
}
std::optional<u32> port_pin(std::string_view w) { return after(w, {"GPIO_PIN_", "GPIO_Pin_", "LL_GPIO_PIN_", "PIN"}); }

// A pin written whole in one word: "PA5", "PA_5", "P0_13", "GPIO_NUM_5". (Empty: it is none.)
std::vector<std::string> whole_pin(std::string_view w) {
    if (const auto n = after(w, {"GPIO_NUM_", "GPIO", "PIN_GP", "GP", "IO"})) {
        const std::string s = std::to_string(*n);
        return {"GPIO" + s, "IO" + s, "GP" + s};
    }
    if (w.size() < 3 || w.size() > 6 || w[0] != 'P') return {};
    std::string_view rest = w.substr(2);
    const bool under = rest[0] == '_';
    if (under) rest.remove_prefix(1);
    const auto n = number(rest);
    if (!n || *n > 31) return {};
    if (w[1] >= 'A' && w[1] <= 'K') return {std::string("P") + w[1] + std::to_string(*n)};
    if (digit(w[1]) && under) {
        const std::string two = (*n < 10 ? "0" : "") + std::to_string(*n);
        return {std::string("P") + w[1] + "." + two, std::string("P") + w[1] + "." + std::to_string(*n), std::string("P") + w[1] + "_" + std::to_string(*n)};
    }
    return {};
}

// The ways a value says a pin in more than one word: "NRF_GPIO_PIN_MAP(0, 13)", "GPIOA, GPIO_PIN_5".
struct Found {
    std::vector<std::string> pins;
    size_t at = 0;
};
std::vector<Found> pins_in(std::string_view text) {
    std::vector<Found> out;
    const std::vector<Word> w = words_of(text);
    for (size_t i = 0; i < w.size(); ++i) {
        if (w[i].text.ends_with("PIN_MAP") && i + 2 < w.size()) {
            const auto port = number(w[i + 1].text), pin = number(w[i + 2].text);
            if (port && pin && *port < 10) {
                out.push_back({whole_pin("P" + std::to_string(*port) + "_" + std::to_string(*pin)), w[i].at});
                i += 2;
                continue;
            }
        }
        if (const char port = port_letter(w[i].text); port && i + 1 < w.size())
            if (const auto pin = port_pin(w[i + 1].text)) {
                out.push_back({{std::string("P") + port + std::to_string(*pin)}, w[i].at});
                ++i;
                continue;
            }
        if (std::vector<std::string> p = whole_pin(w[i].text); !p.empty()) out.push_back({std::move(p), w[i].at});
    }
    return out;
}

// Whether a name says that its number is a pin's ("LED_PIN", "PIN_LED", "STATUS_LED", "LED_BUILTIN", "kButtonPin").
bool names_a_pin(const std::string& name) {
    std::string w;
    std::set<std::string> parts;
    auto end = [&] {
        while (!w.empty() && digit(w.back())) w.pop_back();
        if (!w.empty()) parts.insert(w);
        w.clear();
    };
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == '_') {
            end();
            continue;
        }
        if (std::isupper(static_cast<unsigned char>(c)) && i > 0 && std::islower(static_cast<unsigned char>(name[i - 1]))) end();
        w += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    end();
    if (parts.contains("PIN") || parts.contains("GPIO")) return !parts.contains("COUNT") && !parts.contains("NUM") && !parts.contains("MAX") && !parts.contains("MASK");
    return name.ends_with("LED") || name.ends_with("BUTTON") || name == "LED_BUILTIN";
}

struct Def {
    std::string value, file;
    u32 line = 0;
    size_t order = 0;
};

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (std::isspace(static_cast<unsigned char>(s.front())) || s.front() == '(')) s.remove_prefix(1);
    while (!s.empty() && (std::isspace(static_cast<unsigned char>(s.back())) || s.back() == ')')) s.remove_suffix(1);
    return s;
}

// A line's definition: "#define NAME value", "constexpr int NAME = value;" (or {value};), "const NAME: u8 = value;".
bool definition(std::string_view line, std::string* name, std::string* value) {
    if (const size_t c = line.find("//"); c != std::string_view::npos) line = line.substr(0, c);
    if (const size_t c = line.find("/*"); c != std::string_view::npos) line = line.substr(0, c);
    const std::vector<Word> w = words_of(line);
    const size_t first = line.find_first_not_of(" \t");
    if (first == std::string_view::npos || w.size() < 2) return false;
    if (line[first] == '#') {
        if (w[0].text != "define") return false;
        const size_t end = w[1].at + w[1].text.size();
        if (end < line.size() && line[end] == '(') return false;  // (a macro with arguments)
        *name = w[1].text, *value = line.substr(end);
        return true;
    }
    const size_t eq = line.find_first_of("={"), semi = line.find_first_of(eq != std::string_view::npos && line[eq] == '{' ? "}" : ";");
    if (eq == std::string_view::npos || semi == std::string_view::npos || semi < eq || line[eq + 1] == '=') return false;
    if (std::ranges::none_of(w, [&](const Word& x) { return x.at < eq && (x.text == "const" || x.text == "constexpr" || x.text == "static"); })) return false;
    // The name: the last word before the =, or before the : of a type after it.
    std::string_view head = line.substr(0, eq);
    if (const size_t colon = head.find(':'); colon != std::string_view::npos && head.find("::") == std::string_view::npos) head = head.substr(0, colon);
    const std::vector<Word> h = words_of(head);
    if (h.size() < 2) return false;
    *name = h.back().text, *value = line.substr(eq + 1, semi - eq - 1);
    return true;
}

// The two names of one pin in STM32's sources: its number's, and its port's.
constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kPairs{{
    {"_Pin", "_GPIO_Port"}, {"_PIN", "_GPIO_PORT"}, {"_PIN", "_PORT"}, {"_GPIO_PIN", "_GPIO_PORT"}, {"_Pin", "_Port"}}};

}  // namespace

std::vector<FwPin> fw_pins(const std::vector<std::pair<std::string, std::string>>& files) {
    std::map<std::string, Def, std::less<>> defs;
    for (const auto& [path, text] : files) {
        u32 line = 0;
        for (size_t at = 0; at < text.size();) {
            size_t nl = text.find('\n', at);
            if (nl == std::string::npos) nl = text.size();
            ++line;
            Def d;
            std::string name;
            if (definition(std::string_view(text).substr(at, nl - at), &name, &d.value)) {
                d.value = trimmed(d.value), d.file = path, d.line = line, d.order = defs.size();
                defs.try_emplace(std::move(name), std::move(d));
            }
            at = nl + 1;
        }
    }
    // A value that is another name's, followed to what that one is.
    auto value = [&](std::string_view v) {
        std::string s(v);
        for (int hop = 0; hop < 4; ++hop) {
            const auto it = defs.find(s);
            if (it == defs.end() || port_letter(s) || port_pin(s) || !whole_pin(s).empty()) break;
            s = it->second.value;
        }
        return s;
    };
    std::vector<std::pair<size_t, FwPin>> out;
    for (const auto& [name, d] : defs) {
        if (!port_pin(name) && !whole_pin(name).empty()) continue;  // (a library's own name for the pin)
        FwPin p;
        p.name = name, p.words = {name}, p.file = d.file, p.line = d.line;
        const std::string v = value(d.value);
        const auto all = words_of(v);
        if (const auto n = all.size() == 1 ? port_pin(v) : std::nullopt; n && !number(v)) {
            // (Its port is said by the other name of the pair.)
            for (const auto& [pin, port] : kPairs) {
                if (!name.ends_with(pin)) continue;
                const std::string stem = name.substr(0, name.size() - pin.size()), other = stem + std::string(port);
                const auto it = defs.find(other);
                if (it == defs.end()) continue;
                const char letter = port_letter(value(it->second.value));
                if (!letter) continue;
                p.name = stem, p.words.push_back(other);
                p.pins = {std::string("P") + letter + std::to_string(*n)};
                break;
            }
        } else if (const std::vector<Found> f = pins_in(v); f.size() == 1) {
            p.pins = f[0].pins;
        } else if (const auto plain = number(v); plain && *plain < 64 && names_a_pin(name)) {
            p.pins = whole_pin("GPIO" + v);
        }
        if (!p.pins.empty()) out.emplace_back(d.order, std::move(p));
    }
    std::ranges::sort(out, {}, &std::pair<size_t, FwPin>::first);
    std::vector<FwPin> pins;
    for (auto& [order, p] : out) pins.push_back(std::move(p));
    return pins;
}

FwPin fw_pin_on_line(std::string_view line, size_t col) {
    FwPin best;
    size_t near = 0;
    for (const Found& f : pins_in(line)) {
        const size_t away = f.at > col ? f.at - col : col - f.at;
        if (!best.name.empty() && away >= near) continue;
        near = away;
        best.name = f.pins.front(), best.pins = f.pins;
    }
    return best;
}

bool fw_pin_is(std::string_view symbol_pin, std::string_view pin) {
    size_t at = 0;
    for (size_t i = 0; i <= symbol_pin.size(); ++i) {
        if (i < symbol_pin.size() && (word_char(symbol_pin[i]) || symbol_pin[i] == '.') && symbol_pin[i] != '_') continue;
        // (An underscore ends a name too, "PA4_ADC", unless the pin's own has one.)
        if (symbol_pin.substr(at, i - at) == pin) return true;
        if (i < symbol_pin.size() && symbol_pin[i] == '_' && pin.starts_with(symbol_pin.substr(at, i - at + 1))) continue;
        at = i + 1;
    }
    return false;
}

bool fw_source_name(std::string_view path) {
    for (const std::string_view e : {".c", ".h", ".cpp", ".hpp", ".cc", ".cxx", ".hh", ".ino", ".rs"})
        if (path.ends_with(e)) return true;
    return false;
}

}  // namespace blit
