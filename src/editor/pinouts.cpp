// Pinout cards (pinouts.hpp).
#include "pinouts.hpp"

#include <algorithm>

#include "compat.hpp"
#include "json.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr char kConnectors[] = {
#embed "pinouts/connectors.json" suffix(, )
    0};
constexpr char kBoards[] = {
#embed "pinouts/boards.json" suffix(, )
    0};
#else
constexpr char kConnectors[] = {
#include "embed/connectors.json.inc"
    0};
constexpr char kBoards[] = {
#include "embed/boards.json.inc"
    0};
#endif

size_t wide(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (c & 0xC0) != 0x80; }));
}

bool read_part(const json::Value& v, PinoutPart* p, std::string* why) {
    p->name = std::string(v["name"].str());
    const std::string_view layout = v["layout"].str();
    if (layout == "pairs") p->layout = PinoutPart::kPairs;
    else if (layout == "dip") p->layout = PinoutPart::kDip;
    else if (layout == "columns") p->layout = PinoutPart::kColumns;
    else if (!layout.empty() && layout != "list") return *why = "layout \"" + std::string(layout) + "\" is none of list, pairs, dip and columns", false;
    for (const json::Value x : v["pins"]) {
        if (x.size() < 2) return *why = "a pin is [number, name, what it does]", false;
        p->pins.push_back({std::string(x.at(0).is_number() ? std::to_string(x.at(0).integer()) : std::string(x.at(0).str())), std::string(x.at(1).str()), std::string(x.at(2).str())});
    }
    if (p->pins.empty()) return *why = "it has no pins", false;
    p->left = std::min(static_cast<size_t>(std::clamp<i64>(v["left"].integer(), 0, 1 << 20)), p->pins.size());
    return true;
}

// A line put together piece by piece, each with its style.
struct Line {
    PinoutLine out;
    size_t at = 0;  // (its columns)
    void put(std::string_view s, u8 style) {
        if (s.empty()) return;
        if (out.styles.empty() || out.styles.back().second != style) out.styles.emplace_back(static_cast<u32>(out.text.size()), style);
        out.text += s, at += wide(s);
    }
    void to(size_t col) {
        if (at < col) put(std::string(col - at, ' '), 4);
    }
};

u8 style_of(const PinoutPin& p) {
    const PinKind k = pin_kind(p.name);
    return k == PinKind::kGround ? 1 : k == PinKind::kSupply ? 2 : 0;
}

}  // namespace

PinKind pin_kind(std::string_view n) {
    const auto begins = [&](std::initializer_list<std::string_view> of) { return std::ranges::any_of(of, [&](std::string_view s) { return n.starts_with(s); }); };
    if (n == "CKS" || begins({"GND", "VSS", "AGND", "SHIELD"}) || n.ends_with("GND")) return PinKind::kGround;
    if (begins({"VCC", "VDD", "VBUS", "VBAT", "VIN", "VSYS", "VPP", "VREF", "VTref", "VTREF", "VJTAG", "VPUMP", "VOUT", "AVDD", "IOREF", "U5V", "E5V", "UIM_PWR", "CAN_V+"}) || n == "USB") return PinKind::kSupply;
    // ("3V3", "+12V", "5V", "3.3V", "+1V5", "-12V", "+3V3AUX": a voltage)
    size_t i = n.starts_with('+') || n.starts_with('-') ? 1 : 0;
    const size_t digits = i;
    while (i < n.size() && ((n[i] >= '0' && n[i] <= '9') || n[i] == '.')) ++i;
    if (i > digits && i < n.size() && n[i] == 'V' && n != "3V3_EN") return PinKind::kSupply;
    return PinKind::kSignal;
}

std::vector<PinoutCard> pinouts_read(std::string_view text, std::vector<std::string>* errors) {
    std::vector<PinoutCard> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) {
        errors->push_back("it is not JSON (" + doc.error_where() + ")");
        return out;
    }
    for (const json::Value v : doc.root()["cards"]) {
        PinoutCard c;
        c.name = std::string(v["name"].str()), c.words = std::string(v["words"].str());
        c.seen = std::string(v["seen"].str()), c.note = std::string(v["note"].str());
        for (const json::Value x : v["chips"]) c.chips.emplace_back(x.str());
        std::string why;
        if (c.name.empty()) why = "it has no name";
        else if (!v["parts"]) {
            PinoutPart p;
            if (read_part(v, &p, &why)) p.name.clear(), c.parts.push_back(std::move(p));
        }
        for (const json::Value x : v["parts"]) {
            PinoutPart p;
            if (!why.empty() || !read_part(x, &p, &why)) break;
            c.parts.push_back(std::move(p));
        }
        if (why.empty() && c.parts.empty()) why = "it has no pins";
        if (why.empty()) out.push_back(std::move(c));
        else errors->push_back((c.name.empty() ? "a card" : c.name) + ": " + why);
    }
    return out;
}

const std::vector<PinoutCard>& pinouts() {
    static const std::vector<PinoutCard> all = [] {
        std::vector<PinoutCard> out;
        std::vector<std::string> errors;
        for (const char* const text : {kConnectors, kBoards})
            for (PinoutCard& c : pinouts_read(text, &errors)) out.push_back(std::move(c));
        return out;
    }();
    return all;
}

std::vector<PinoutRow> pinout_rows(const std::vector<PinoutCard>& cards) {
    std::vector<PinoutRow> out;
    for (size_t i = 0; i < cards.size(); ++i) out.push_back({cards[i].name + (cards[i].words.empty() ? "" : "  \xC2\xB7 " + cards[i].words), i, 0, std::string::npos});
    for (size_t i = 0; i < cards.size(); ++i)
        for (size_t k = 0; k < cards[i].parts.size(); ++k)
            for (size_t n = 0; n < cards[i].parts[k].pins.size(); ++n) {
                const PinoutPart& part = cards[i].parts[k];
                const PinoutPin& p = part.pins[n];
                if (p.name == "NC" && p.what.empty()) continue;
                std::string s = cards[i].name + "  \xC2\xB7 " + (part.name.empty() ? "" : part.name + " ") + (p.number.empty() ? "" : (part.name.empty() ? "pin " : "") + p.number) + "  " + p.name;
                if (!p.what.empty()) s += "  \xC2\xB7 " + p.what;
                out.push_back({std::move(s), i, k, n});
            }
    return out;
}

std::vector<PinoutLine> pinout_page(const PinoutCard& c, size_t part, size_t pin, size_t* line, size_t* col) {
    std::vector<PinoutLine> out;
    const auto say = [&](std::string_view text, u8 style) {
        Line l;
        l.put(text, style);
        out.push_back(std::move(l.out));
    };
    say(c.name, 3);
    say("o another card     y copy the row     / search it", 4);
    if (!c.seen.empty()) say(c.seen, 4);
    if (line) *line = 0;
    if (col) *col = 0;
    for (size_t k = 0; k < c.parts.size(); ++k) {
        const PinoutPart& p = c.parts[k];
        say("", 0);
        if (!p.name.empty()) say(p.name, 3);
        const size_t n = p.pins.size();
        const auto mark = [&](size_t i, const Line& l) {  // (before its number is put)
            if (k != part || i != pin) return;
            if (line) *line = out.size();
            if (col) *col = l.out.text.size();
        };
        size_t num = 1, name = 1, what = 0;
        for (const PinoutPin& x : p.pins) num = std::max(num, wide(x.number)), name = std::max(name, wide(x.name));
        if (p.layout == PinoutPart::kList) {
            for (size_t i = 0; i < n; ++i) {
                const PinoutPin& x = p.pins[i];
                Line l;
                l.put("  ", 4), l.to(2 + num - wide(x.number)), mark(i, l), l.put(x.number, 4), l.to(num + 4);
                l.put(x.name, style_of(x));
                if (!x.what.empty()) l.to(num + name + 7), l.put(x.what, 4);
                out.push_back(std::move(l.out));
            }
            continue;
        }
        // Two sides: which pin is at each row of each (n: none).
        std::vector<std::pair<size_t, size_t>> rows;
        if (p.layout == PinoutPart::kPairs) {
            for (size_t i = 0; i < n; i += 2) rows.emplace_back(i, i + 1);
        } else {
            const size_t left = p.left ? p.left : (n + 1) / 2, right = n - left, most = std::max(left, right);
            for (size_t r = 0; r < most; ++r) {
                size_t a = n, b = n;
                if (p.layout == PinoutPart::kColumns) a = r < left ? r : n, b = r < right ? left + r : n;
                else a = r + left >= most ? r + left - most : n, b = r + right >= most ? n - 1 - (r + right - most) : n;  // (the two meet at the bottom)
                rows.emplace_back(a, b);
            }
        }
        for (const auto& [a, b] : rows)
            if (a < n) what = std::max(what, wide(p.pins[a].what));
        const size_t edge = 2 + what + (what ? 3 : 0) + name + 2;  // (where the numbers of the left side begin)
        Line top;
        top.to(edge - 1), top.put("\xE2\x94\x8C", 4);
        for (size_t i = 0; i < 2 * num + 7; ++i) top.put("\xE2\x94\x80", 4);
        PinoutLine bottom;
        {
            Line l;
            l.to(edge - 1), l.put("\xE2\x94\x94", 4);
            for (size_t i = 0; i < 2 * num + 7; ++i) l.put("\xE2\x94\x80", 4);
            l.put("\xE2\x94\x98", 4);
            bottom = std::move(l.out);
        }
        top.put("\xE2\x94\x90", 4);
        out.push_back(std::move(top.out));
        for (const auto& [a, b] : rows) {
            Line l;
            if (a < n) {
                const PinoutPin& x = p.pins[a];
                l.to(2 + what - wide(x.what)), l.put(x.what, 4);
                l.to(edge - 2 - wide(x.name)), l.put(x.name, style_of(x));
            }
            l.to(edge - 1), l.put("\xE2\x94\x82", 4), l.put(" ", 4);
            if (a < n) l.to(edge + 1 + num - wide(p.pins[a].number)), mark(a, l), l.put(p.pins[a].number, 3);
            l.to(edge + num + 6);
            if (b < n) mark(b, l), l.put(p.pins[b].number, 3);
            l.to(edge + 2 * num + 7), l.put("\xE2\x94\x82", 4);
            if (b < n) {
                const PinoutPin& x = p.pins[b];
                l.put(" ", 4), l.put(x.name, style_of(x));
                if (!x.what.empty()) l.to(edge + 2 * num + 9 + name + 3), l.put(x.what, 4);
            }
            out.push_back(std::move(l.out));
        }
        out.push_back(std::move(bottom));
    }
    if (!c.note.empty()) say("", 0), say(c.note, 4);
    return out;
}

}  // namespace blit
