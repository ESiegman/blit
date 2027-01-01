// An STM32CubeMX project and its MCU's pins: see ioc.hpp.
#include "ioc.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <tuple>

#include "entities.hpp"
#include "paths.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

// A properties file's text, its escapes undone (\: \= \\ \t \n \uXXXX).
std::string unescape(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            out += s[i];
            continue;
        }
        const char c = s[++i];
        if (c == 't') out += '\t';
        else if (c == 'n') out += '\n';
        else if (c == 'r') out += '\r';
        else if (c == 'u' && i + 4 < s.size()) {
            const u32 cp = static_cast<u32>(std::strtoul(std::string(s.substr(i + 1, 4)).c_str(), nullptr, 16));
            i += 4;
            append_utf8(&out, cp);
        } else {
            out += c;
        }
    }
    return out;
}

std::string escape(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c == '\\' || c == ':' || c == '=' || c == '#' || c == '!') out += '\\';
        out += c;
    }
    return out;
}

bool ends_with_nocase(std::string_view s, std::string_view end) {
    if (s.size() < end.size()) return false;
    for (size_t i = 0; i < end.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[s.size() - end.size() + i])) != std::tolower(static_cast<unsigned char>(end[i]))) return false;
    return true;
}

}  // namespace

bool Ioc::read(std::string_view text, std::string* why) {
    lines_.clear(), kv_.clear();
    size_t at = 0;
    u32 nth = 0;  // (the line, as the file has them)
    while (at < text.size()) {
        const u32 first = ++nth;
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string line(text.substr(at, nl - at));
        at = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        // (A line ending in an odd number of backslashes goes on to the next.)
        auto continued = [](const std::string& l) {
            size_t n = 0;
            while (n < l.size() && l[l.size() - 1 - n] == '\\') ++n;
            return n % 2 == 1;
        };
        while (continued(line) && at < text.size()) {
            nl = text.find('\n', at);
            if (nl == std::string_view::npos) nl = text.size();
            std::string_view next = text.substr(at, nl - at);
            at = nl + 1, ++nth;
            while (!next.empty() && (next.front() == ' ' || next.front() == '\t')) next.remove_prefix(1);
            if (!next.empty() && next.back() == '\r') next.remove_suffix(1);
            line.pop_back();
            line += next;
        }
        size_t s = 0;
        while (s < line.size() && (line[s] == ' ' || line[s] == '\t')) ++s;
        if (s == line.size() || line[s] == '#' || line[s] == '!') {
            lines_.push_back({{}, line, first});
            continue;
        }
        size_t eq = s;
        while (eq < line.size() && line[eq] != '=' && line[eq] != ':') eq += line[eq] == '\\' ? 2 : 1;
        const std::string key = unescape(std::string_view(line).substr(s, std::min(eq, line.size()) - s));
        const std::string val = eq < line.size() ? unescape(std::string_view(line).substr(eq + 1)) : std::string();
        if (!kv_.contains(key)) lines_.push_back({key, line, first});
        kv_[key] = val;
    }
    if (!kv_.contains("Mcu.Name") && !kv_.contains("Mcu.Family")) return *why = "not an STM32CubeMX project (no Mcu.Name)", false;
    return true;
}

std::string Ioc::write() const {
    std::string out;
    std::set<std::string, std::less<>> written;
    // (Each line as it was if its value is; changed, written anew; gone, left out.)
    std::vector<std::string> added;
    for (const auto& [k, v] : kv_) {
        bool had = false;
        for (const Line& l : lines_)
            if (l.key == k) {
                had = true;
                break;
            }
        if (!had) added.push_back(k);
    }
    size_t next = 0;
    auto put = [&](const std::string& k) { out += escape(k) + "=" + escape(kv_.find(k)->second) + "\n"; };
    for (const Line& l : lines_) {
        if (!l.key.empty())
            while (next < added.size() && added[next] < l.key) put(added[next++]);
        if (l.key.empty()) {
            out += l.raw + "\n";
            continue;
        }
        const auto it = kv_.find(l.key);
        if (it == kv_.end()) continue;
        const size_t eq = [&] {
            size_t e = 0;
            while (e < l.raw.size() && l.raw[e] != '=' && l.raw[e] != ':') e += l.raw[e] == '\\' ? 2 : 1;
            return e;
        }();
        if (eq < l.raw.size() && unescape(std::string_view(l.raw).substr(eq + 1)) == it->second) out += l.raw + "\n";
        else put(l.key);
    }
    while (next < added.size()) put(added[next++]);
    return out;
}

const std::string* Ioc::get(std::string_view key) const {
    const auto it = kv_.find(key);
    return it == kv_.end() ? nullptr : &it->second;
}

u32 Ioc::line_of(std::string_view key) const {
    const auto it = std::ranges::find(lines_, key, &Line::key);
    return it == lines_.end() || key.empty() ? 0 : it->at;
}

void Ioc::set(const std::string& key, const std::string& value) { kv_[key] = value; }

void Ioc::erase(const std::string& key) {
    if (const auto it = kv_.find(key); it != kv_.end()) kv_.erase(it);
}

std::string Ioc::part() const {
    const std::string u = value("Mcu.UserName");
    return u.empty() ? mcu() : u;
}

std::vector<std::string> Ioc::pin_list() const {
    std::vector<std::string> out;
    for (int i = 0;; ++i) {
        const std::string* p = get("Mcu.Pin" + std::to_string(i));
        if (!p) break;
        out.push_back(*p);
    }
    return out;
}

void Ioc::set_pin_list(const std::vector<std::string>& pins) {
    for (int i = 0; get("Mcu.Pin" + std::to_string(i)); ++i) erase("Mcu.Pin" + std::to_string(i));
    for (size_t i = 0; i < pins.size(); ++i) set("Mcu.Pin" + std::to_string(i), pins[i]);
    set("Mcu.PinsNb", std::to_string(pins.size()));
}

std::vector<IocPin> Ioc::pins() const {
    std::vector<IocPin> out;
    for (const std::string& name : pin_list()) {
        IocPin p;
        p.name = name;
        p.signal = value(name + ".Signal");
        p.label = value(name + ".GPIO_Label");
        p.mode = value(name + ".Mode");
        p.virt = name.starts_with("VP_");
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<std::string> Ioc::peripherals() const {
    std::vector<std::string> out;
    for (int i = 0;; ++i) {
        const std::string* p = get("Mcu.IP" + std::to_string(i));
        if (!p) break;
        out.push_back(*p);
    }
    return out;
}

std::vector<IocClock> Ioc::clocks() const {
    std::vector<IocClock> out;
    for (auto it = kv_.lower_bound(std::string_view("RCC.")); it != kv_.end() && it->first.starts_with("RCC."); ++it) {
        std::string_view k = std::string_view(it->first).substr(4);
        if (ends_with_nocase(k, "Freq_Value")) k.remove_suffix(10);
        else if (ends_with_nocase(k, "FreqValue")) k.remove_suffix(9);
        else if (ends_with_nocase(k, "_VALUE")) k.remove_suffix(6);
        else continue;
        char* end = nullptr;
        const double hz = std::strtod(it->second.c_str(), &end);
        if (end == it->second.c_str()) continue;
        out.push_back({std::string(k), hz});
    }
    std::ranges::stable_sort(out, [](const IocClock& a, const IocClock& b) { return a.hz != b.hz ? a.hz > b.hz : a.name < b.name; });
    return out;
}

std::vector<std::pair<std::string, std::string>> Ioc::clock_settings() const {
    std::vector<std::pair<std::string, std::string>> out;
    for (auto it = kv_.lower_bound(std::string_view("RCC.")); it != kv_.end() && it->first.starts_with("RCC."); ++it) {
        const std::string_view k = std::string_view(it->first).substr(4);
        if (ends_with_nocase(k, "Freq_Value") || ends_with_nocase(k, "FreqValue") || ends_with_nocase(k, "_VALUE") || k == "IPParameters" || k == "FamilyName") continue;
        out.emplace_back(std::string(k), it->second);
    }
    return out;
}

std::string Ioc::assign(const std::string& pin, const std::string& signal) {
    std::vector<std::string> list = pin_list();
    if (signal.empty()) {
        // (A shared signal's own keys, SH.S_TIM2_CH1.0 and its ConfNb, go
        // with the pin that had it.)
        if (const std::string* was = get(pin + ".Signal"); was && !was->empty()) {
            const std::string sh = "SH." + *was + ".";
            for (auto it = kv_.lower_bound(std::string_view(sh)); it != kv_.end() && it->first.starts_with(sh);) it = kv_.erase(it);
        }
        const std::string prefix = pin + ".";
        for (auto it = kv_.lower_bound(std::string_view(prefix)); it != kv_.end() && it->first.starts_with(prefix);) it = kv_.erase(it);
        std::erase(list, pin);
        set_pin_list(list);
        return {};
    }
    set(pin + ".Signal", signal);
    set(pin + ".Locked", "true");
    if (std::ranges::find(list, pin) == list.end()) {
        list.push_back(pin);
        set_pin_list(list);
    }
    // (Its peripheral: the signal's name up to the part after the last
    // that is an IP the project has ("USB_OTG_FS" for USB_OTG_FS_DP), else
    // to its first '_'; a shared one's S_ taken off. GPIO's are no
    // peripheral's.)
    std::string_view s = signal;
    if (s.starts_with("S_")) s.remove_prefix(2);
    if (s.starts_with("GPIO") || s.starts_with("SYS_") || s.starts_with("RCC_")) return {};
    const size_t us = s.find('_');
    if (us == std::string_view::npos) return {};
    for (const std::string& ip : peripherals())
        if (s.size() > ip.size() && s.starts_with(ip) && s[ip.size()] == '_') return {};
    return std::string(s.substr(0, us));
}

void Ioc::label(const std::string& pin, const std::string& text) {
    std::vector<std::string> params;
    if (const std::string* p = get(pin + ".GPIOParameters"))
        for (size_t at = 0; at <= p->size();) {
            const size_t c = std::min(p->find(',', at), p->size());
            if (c > at) params.push_back(p->substr(at, c - at));
            at = c + 1;
        }
    std::erase(params, std::string("GPIO_Label"));
    if (text.empty()) {
        erase(pin + ".GPIO_Label");
    } else {
        set(pin + ".GPIO_Label", text);
        params.push_back("GPIO_Label");
        std::ranges::sort(params);
    }
    if (params.empty()) {
        erase(pin + ".GPIOParameters");
    } else {
        std::string joined;
        for (const std::string& s : params) joined += (joined.empty() ? "" : ",") + s;
        set(pin + ".GPIOParameters", joined);
    }
}

std::string ioc_port_pin(std::string_view n) {
    if (n.size() < 3 || n[0] != 'P' || n[1] < 'A' || n[1] > 'K') return {};
    size_t i = 2;
    while (i < n.size() && i < 4 && n[i] >= '0' && n[i] <= '9') ++i;
    if (i == 2 || (i < n.size() && std::isalnum(static_cast<unsigned char>(n[i])))) return {};
    return std::string(n.substr(0, i));
}

IocCount ioc_count(const Ioc& ioc, const McuPins* mcu) {
    IocCount n;
    std::set<std::string, std::less<>> assigned;
    for (const IocPin& p : ioc.pins())
        if (!p.virt && !p.signal.empty()) assigned.insert(p.name);
    if (!mcu) return n.assigned = assigned.size(), n;
    for (const McuPin& m : mcu->pins)
        if (m.io()) ++n.of, n.assigned += assigned.contains(m.name);
    return n;
}

std::string ioc_count_words(const IocCount& n) { return std::to_string(n.assigned) + (n.of ? " of " + std::to_string(n.of) + " I/O pins" : std::string(n.assigned == 1 ? " pin" : " pins")) + " assigned"; }

std::string hz_words(double hz) {
    const char* unit = "Hz";
    double v = hz;
    if (hz >= 1e6) v = hz / 1e6, unit = "MHz";
    else if (hz >= 1e3) v = hz / 1e3, unit = "kHz";
    char b[48];
    std::snprintf(b, sizeof b, "%.3f", v);
    std::string s = b;
    while (s.find('.') != std::string::npos && (s.back() == '0' || s.back() == '.')) {
        const bool dot = s.back() == '.';
        s.pop_back();
        if (dot) break;
    }
    return s + " " + unit;
}

// ---------------------------------------------------------------- ST's pin data

namespace {

// An attribute of the tag that starts at `tag` (up to its >).
std::string attr(std::string_view xml, size_t tag, std::string_view name) {
    const size_t end = xml.find('>', tag);
    const std::string_view t = xml.substr(tag, end == std::string_view::npos ? std::string_view::npos : end - tag);
    for (size_t at = 0; (at = t.find(name, at)) != std::string_view::npos; at += name.size()) {
        if (at == 0 || !std::isspace(static_cast<unsigned char>(t[at - 1]))) continue;
        size_t e = at + name.size();
        while (e < t.size() && std::isspace(static_cast<unsigned char>(t[e]))) ++e;
        if (e >= t.size() || t[e] != '=') continue;
        ++e;
        while (e < t.size() && std::isspace(static_cast<unsigned char>(t[e]))) ++e;
        if (e >= t.size() || (t[e] != '"' && t[e] != '\'')) continue;
        const char q = t[e];
        const size_t close = t.find(q, e + 1);
        if (close == std::string_view::npos) return {};
        return entities_read(t.substr(e + 1, close - e - 1));
    }
    return {};
}

// The next tag named `name` (not one whose name only starts with it) from `at`.
size_t next_tag(std::string_view xml, std::string_view name, size_t at) {
    const std::string open = "<" + std::string(name);
    while ((at = xml.find(open, at)) != std::string_view::npos) {
        const size_t after = at + open.size();
        if (after < xml.size() && (std::isspace(static_cast<unsigned char>(xml[after])) || xml[after] == '>' || xml[after] == '/')) return at;
        at = after;
    }
    return std::string_view::npos;
}

}  // namespace

bool McuPins::read(std::string_view xml, std::string* why) {
    pins.clear();
    const size_t mcu = next_tag(xml, "Mcu", 0);
    if (mcu == std::string_view::npos) return *why = "not ST's pin data (no <Mcu>)", false;
    ref = attr(xml, mcu, "RefName");
    package = attr(xml, mcu, "Package");
    family = attr(xml, mcu, "Family");
    for (size_t at = next_tag(xml, "Pin", mcu); at != std::string_view::npos; at = next_tag(xml, "Pin", at + 1)) {
        McuPin p;
        p.name = attr(xml, at, "Name");
        p.position = attr(xml, at, "Position");
        p.type = attr(xml, at, "Type");
        const size_t gt = xml.find('>', at);
        if (gt == std::string_view::npos) break;
        if (xml[gt - 1] != '/') {
            const size_t close = xml.find("</Pin>", gt);
            for (size_t s = next_tag(xml, "Signal", gt); s != std::string_view::npos && s < close; s = next_tag(xml, "Signal", s + 1)) p.signals.push_back(attr(xml, s, "Name"));
        }
        pins.push_back(std::move(p));
    }
    if (pins.empty()) return *why = "no pins in ST's pin data for " + ref, false;
    return true;
}

const McuPin* McuPins::find(std::string_view name) const {
    for (const McuPin& p : pins)
        if (p.name == name) return &p;
    return nullptr;
}

bool pin_before(std::string_view a, std::string_view b) {
    auto key = [](std::string_view pos) {
        size_t n = 0;
        while (n < pos.size() && std::isalpha(static_cast<unsigned char>(pos[n]))) ++n;
        return std::tuple(n, pos.substr(0, n), std::atoi(std::string(pos.substr(n)).c_str()));
    };
    return key(a) < key(b);
}

PackageLayout package_layout(const McuPins& m) {
    PackageLayout L;
    if (m.pins.empty()) return L;
    // (A ball's position is a row's letters and a column's number: A1, AA12.)
    const bool grid = std::ranges::any_of(m.pins, [](const McuPin& p) { return !p.position.empty() && std::isalpha(static_cast<unsigned char>(p.position[0])); });
    if (grid) {
        static constexpr std::string_view kRows = "ABCDEFGHJKLMNPRTUVWY";  // (JEDEC's: no I, O, Q, S, X, Z)
        auto row_of = [](std::string_view letters) {
            int r = -1;
            for (const char c : letters) {
                const size_t i = kRows.find(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
                if (i == std::string_view::npos || r >= 1000) return -1;  // (no package has rows past ZZ, nor 1000)
                r = (r + 1) * static_cast<int>(kRows.size()) + static_cast<int>(i);
            }
            return r;
        };
        int rows = 0, cols = 0;
        struct Ball {
            u32 pin;
            int r, c;
        };
        std::vector<Ball> balls;
        for (u32 i = 0; i < m.pins.size(); ++i) {
            const std::string& pos = m.pins[i].position;
            size_t d = 0;
            while (d < pos.size() && std::isalpha(static_cast<unsigned char>(pos[d]))) ++d;
            const int r = row_of(std::string_view(pos).substr(0, d)), c = std::atoi(pos.c_str() + d) - 1;
            if (r < 0 || c < 0 || c >= 1000) continue;
            balls.push_back({i, r, c});
            rows = std::max(rows, r + 1), cols = std::max(cols, c + 1);
        }
        L.kind = PackageLayout::kGrid;
        L.w = static_cast<float>(cols), L.h = static_cast<float>(rows);
        for (const Ball& b : balls) L.places.push_back({b.pin, b.c + 0.1f, b.r + 0.1f, 0.8f, 0.8f, 4});
        return L;
    }
    // (Its pin count from its name, LQFP48's 48: a QFN's pad, numbered after them, in its middle.)
    int n = 0;
    {
        size_t d = m.package.size();
        while (d > 0 && std::isdigit(static_cast<unsigned char>(m.package[d - 1]))) --d;
        n = std::atoi(m.package.c_str() + d);
        if (n <= 0)
            for (const McuPin& p : m.pins) n = std::max(n, std::atoi(p.position.c_str()));
    }
    if (n <= 0) return L;
    std::string up;
    for (const char c : m.package) up += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    const bool dual = (up.find("SO") != std::string::npos && up.find("QFP") == std::string::npos) || up.find("DIP") != std::string::npos;
    if (dual) {
        const int side = (n + 1) / 2;
        L.kind = PackageLayout::kDual;
        L.w = std::max(6.0f, side * 0.6f), L.h = static_cast<float>(side) + 1;
        for (u32 i = 0; i < m.pins.size(); ++i) {
            const int pos = std::atoi(m.pins[i].position.c_str());
            if (pos <= 0) continue;
            if (pos > n) {
                L.places.push_back({i, L.w / 2 - 1, L.h / 2 - 1, 2, 2, 4});
                continue;
            }
            const int k = (pos - 1) % side;
            if (pos <= side) L.places.push_back({i, -1.5f, 0.6f + static_cast<float>(k), 1.5f, 0.8f, 0});
            else L.places.push_back({i, L.w, L.h - 1.4f - static_cast<float>(k), 1.5f, 0.8f, 2});
        }
        return L;
    }
    const int side = (n + 3) / 4;
    L.kind = PackageLayout::kQuad;
    L.w = L.h = static_cast<float>(side) + 2;
    for (u32 i = 0; i < m.pins.size(); ++i) {
        const int pos = std::atoi(m.pins[i].position.c_str());
        if (pos <= 0) continue;
        if (pos > n) {
            L.places.push_back({i, L.w / 2 - 2, L.h / 2 - 2, 4, 4, 4});
            continue;
        }
        const int s = (pos - 1) / side, k = (pos - 1) % side;
        const float a = 1.1f + static_cast<float>(k);  // (along its side, from its start)
        switch (s) {
            case 0: L.places.push_back({i, -1.5f, a, 1.5f, 0.8f, 0}); break;                          // left, down
            case 1: L.places.push_back({i, a, L.h, 0.8f, 1.5f, 1}); break;                            // bottom, rightwards
            case 2: L.places.push_back({i, L.w, L.h - a - 0.8f, 1.5f, 0.8f, 2}); break;              // right, up
            default: L.places.push_back({i, L.w - a - 0.8f, -1.5f, 0.8f, 1.5f, 3}); break;           // top, leftwards
        }
    }
    return L;
}

std::map<std::string, std::string, std::less<>> ioc_rcc_read(std::string_view text) {
    std::map<std::string, std::string, std::less<>> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        if (l.starts_with("RCC.")) {
            const size_t eq = l.find('=');
            if (eq != std::string_view::npos) out[std::string(l.substr(4, eq - 4))] = std::string(l.substr(eq + 1));
        }
        at = nl + 1;
    }
    return out;
}

std::string cubemx_program() {
    if (const char* e = std::getenv("BLIT_CUBEMX"); e && *e) return e;
    if (std::string p = program_on_path("STM32CubeMX"); !p.empty()) return p;
    for (const std::string& p : {home_dir() + "/STM32CubeMX/STM32CubeMX", std::string("/Applications/STMicroelectronics/STM32CubeMX.app/Contents/MacOs/STM32CubeMX"),
                                 std::string("/opt/st/stm32cubemx/STM32CubeMX"), std::string("/usr/local/STMicroelectronics/STM32Cube/STM32CubeMX/STM32CubeMX")})
        if (is_program(p)) return p;
    return {};
}

}  // namespace blit
