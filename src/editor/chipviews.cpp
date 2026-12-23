#include "chipviews.hpp"

#include <algorithm>
#include <cstdio>

namespace blit {

namespace {

constexpr u8 kPlain = 0, kAccent = 3, kQuiet = 4, kFault = 5;

std::string hex_of(u64 v, int digits = 8) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%0*llx", digits, static_cast<unsigned long long>(v));
    return b;
}

// The cells UTF-8 text takes: a character each (none here is wide).
size_t cells_of(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

std::string joined(const std::vector<std::string>& v, const char* by = ", ") {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : by) + s;
    return out;
}

std::string counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

void line(ChipText* out, std::string_view s, u8 st = kPlain) {
    out->put(s, st);
    out->end();
}

void unread_said(ChipText* out, size_t unread) {
    if (unread) line(out, counted(unread, "value", "values") + " could not be read: what they say is left out", kFault);
}

}  // namespace

void ChipText::put(std::string_view s, u8 st) {
    if (s.empty()) return;
    if (style.empty() || style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
    text += s;
}
void ChipText::end(std::pair<i64, i64> row) {
    while (text.size() > line_ && text.back() == ' ') text.pop_back();
    while (!off.empty() && off.back() > text.size()) off.pop_back(), style.pop_back();
    if (!off.empty() && off.back() == text.size()) off.pop_back(), style.pop_back();
    put("\n", kPlain);
    line_ = text.size();
    rows.push_back(row);
}
size_t ChipText::cells() const { return cells_of(std::string_view(text).substr(line_)); }
void ChipText::to(size_t cell) {
    if (const size_t at = cells(); at < cell) put(std::string(cell - at, ' '), kPlain);
}

void chip_from_said(ChipText* out, std::string_view from, std::pair<i64, i64> row) {
    for (size_t nl; (nl = from.find('\n')) != std::string_view::npos; from.remove_prefix(nl + 1)) out->put(from.substr(0, nl), kQuiet), out->end(row);
    out->put(from, kQuiet), out->end(row);
}

std::string chip_size_words(u64 bytes) {
    static constexpr const char* kUnits[] = {" bytes", " KB", " MB", " GB", " TB", " PB"};
    size_t u = 0;
    while (u + 1 < std::size(kUnits) && bytes >> (10 * (u + 1))) ++u;
    char b[32];
    // (To a hundredth: the addresses beside it are exact.)
    std::snprintf(b, sizeof b, "%.2f", static_cast<double>(bytes) / static_cast<double>(u64{1} << (10 * u)));
    std::string s = b;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s + kUnits[u];
}

// ---------------------------------------------------------------- interrupts

void chip_irqs_text(ChipText* out, const ChipIrqs& irqs, const std::string& from, const std::set<std::pair<i64, i64>>& open, bool all) {
    const ChipRule& rule = *irqs.rule;
    line(out, "Interrupts: " + rule.name);
    chip_from_said(out, from);
    const std::string may = rule.nests.empty() ? "\xE2\x96\xB6" : "\xE2\x96\xB7";  // (▶, or ▷ where it takes something more)
    for (size_t t = 0; t < irqs.targets.size(); ++t) {
        const ChipIrqs::Target& target = irqs.targets[t];
        out->end();
        if (irqs.targets.size() > 1) line(out, target.name + (target.irqs.empty() ? ": none is enabled" : ""));
        if (target.irqs.empty()) {
            if (irqs.targets.size() == 1) line(out, "None is enabled");
            continue;
        }
        for (const std::string& n : target.notes) line(out, n, kQuiet);
        out->end();
        // The levels in use, the most urgent first: a column each.
        std::vector<i64> levels;
        size_t wide = 9;
        bool held = false;
        for (const ChipIrq& i : target.irqs) {
            wide = std::max(wide, std::min<size_t>(cells_of(i.name), 40));
            held |= !i.held.empty() && i.enabled;
            if (i.enabled && !i.never && std::ranges::find(levels, i.level) == levels.end()) levels.push_back(i.level);
        }
        constexpr size_t kCell = 4;
        const size_t name_at = 7, priority_at = name_at + wide + 2, matrix_at = priority_at + 10, main_at = matrix_at + kCell * levels.size() + 1;
        out->to(matrix_at), out->put("level", kQuiet), out->end();
        out->put("number", kQuiet), out->to(name_at), out->put("interrupt", kQuiet), out->to(priority_at), out->put("priority", kQuiet);
        for (size_t c = 0; c < levels.size(); ++c) out->to(matrix_at + kCell * c), out->put(std::to_string(levels[c]), kQuiet);
        out->to(main_at), out->put("main code", kQuiet), out->end();
        for (const ChipIrq& i : target.irqs) {
            const std::pair<i64, i64> key{static_cast<i64>(t), i.number};
            const u8 ink = i.enabled && !i.never ? kPlain : kQuiet;
            const std::string number = std::to_string(i.number);
            out->to(6 - std::min<size_t>(number.size(), 6)), out->put(number, kQuiet);
            out->to(name_at), out->put(i.name, i.active || i.pending ? kAccent : ink);
            out->to(priority_at), out->put(i.own && i.level < 0 ? "fixed" : std::to_string(i.priority), ink);
            if (i.enabled && !i.never) {
                for (size_t c = 0; c < levels.size(); ++c) {
                    ChipIrq at;
                    at.level = levels[c];
                    out->to(matrix_at + kCell * c);
                    if (levels[c] == i.level) out->put("\xE2\x96\xA0", kPlain);  // ■
                    else if (chip_preempts(rule, i, at)) out->put(may, kAccent);
                    else out->put("\xC2\xB7", kQuiet);
                }
                out->to(main_at), out->put(i.held.empty() ? "\xE2\x96\xB6" : "held", i.held.empty() ? kAccent : kQuiet);
            }
            std::vector<std::string> state;
            if (i.active) state.emplace_back("running");
            if (i.pending) state.emplace_back("waiting");
            if (!state.empty()) out->to(main_at + 11), out->put(joined(state, ", "), kAccent);
            std::vector<std::string> why = i.held;
            if (!i.enabled) why.assign(1, "not enabled");
            else if (i.never) why.assign(1, "enabled, but this priority is never taken");
            if (!why.empty()) out->to(i.enabled && !i.never ? main_at + 11 : matrix_at), out->put((state.empty() ? "" : "  ") + joined(why, ", "), kQuiet);
            out->end(key);
            if (!open.contains(key)) continue;
            // Which those are, by name.
            std::vector<std::string> can, by, before, after;
            bool past = false;
            for (const ChipIrq& o : target.irqs) {
                if (&o == &i) past = true;
                if (&o == &i || !o.enabled || o.never || i.never || !i.enabled) continue;
                if (chip_preempts(rule, i, o)) can.push_back(o.name);
                else if (chip_preempts(rule, o, i)) by.push_back(o.name);
                else (past ? after : before).push_back(o.name);
            }
            const auto told = [&](const char* what, const std::vector<std::string>& who) {
                // (Lines of a readable width.)
                std::string s = what + std::string(who.empty() ? "none" : "");
                for (size_t k = 0; k < who.size(); ++k) {
                    if (cells_of(s) + who[k].size() > 96) out->to(name_at + 2), out->put(s, kQuiet), out->end(key), s = "    ";
                    s += who[k] + (k + 1 < who.size() ? ", " : "");
                }
                out->to(name_at + 2), out->put(s, kQuiet), out->end(key);
            };
            told("interrupts ", can);
            told("is interrupted by ", by);
            if (!before.empty()) told("of its level, taken after ", before);
            if (!after.empty()) told("of its level, taken before ", after);
        }
        out->end();
        out->put("\xE2\x96\xA0", kPlain), out->put(" its own level: taken one after another, as listed", kQuiet), out->end();
        out->put(may, kAccent), out->put(std::string(" interrupts a handler of that level") + (rule.nests.empty() ? "" : ", if"), kQuiet), out->end();
        if (!rule.nests.empty()) line(out, "  " + rule.nests, kQuiet);
        out->put("\xC2\xB7", kQuiet), out->put(" waits for the handlers of that level", kQuiet), out->end();
        if (held) line(out, "held: enabled, but not taken now", kQuiet);
    }
    unread_said(out, irqs.unread);
    out->end();
    line(out, "Enter: which interrupts this one interrupts, and which interrupt it", kQuiet);
    line(out, std::string("a: ") + (all ? "only those that are enabled" : "those that are not enabled too"), kQuiet);
}

// ---------------------------------------------------------------- protection

void chip_protection_text(ChipText* out, const ChipProtection& p, const ChipFacts& facts, const std::string& from) {
    const ChipRule& rule = *p.rule;
    line(out, "Memory protection: " + rule.name);
    chip_from_said(out, from);
    out->end();
    if (p.pieces.empty()) return unread_said(out, p.unread);
    if (!p.count) line(out, "This core has no protection regions: the map is what holds without them");
    else if (!p.on) line(out, "It is off: " + (p.regions.empty() ? "no region is set" : counted(p.regions.size(), "region is", "regions are") + " set, but none counts"));
    else {
        const char* const wins = rule.wins == ChipRule::kLast ? "where regions overlap, the highest number decides" : rule.wins == ChipRule::kFirst ? "where regions overlap, the lowest number decides" : "where regions overlap, nothing is let through";
        line(out, "It is on: " + std::to_string(p.regions.size()) + " of its " + std::to_string(p.count) + " regions are in use");
        line(out, wins, kQuiet);
    }
    for (const std::string& n : p.notes) line(out, n, kQuiet);
    out->end();

    int digits = 8;
    if (p.pieces.back().end > u64{1} << 32) digits = 14;
    // The map, from the lowest address: who may do what, then a lane for
    // each region, filled where it decides and hatched where another does.
    const size_t lanes = p.regions.size();
    const size_t size_at = static_cast<size_t>(digits) * 2 + 8;
    std::vector<size_t> mode_col;
    size_t at = size_at + 11;
    for (const auto& [mode, e] : rule.access) mode_col.push_back(at), at += std::max<size_t>(cells_of(mode), 3) + 2;
    const size_t lane_at = at, what_at = lane_at + lanes * 3 + (lanes ? 1 : 0);
    if (lanes) out->to(lane_at), out->put("region", kQuiet), out->end();
    out->put("address", kQuiet), out->to(size_at), out->put("size", kQuiet);
    for (size_t m = 0; m < mode_col.size(); ++m) out->to(mode_col[m]), out->put(rule.access[m].first, kQuiet);
    for (size_t l = 0; l < lanes; ++l) out->to(lane_at + 3 * l), out->put(std::to_string(p.regions[l].n), kQuiet);
    out->to(what_at), out->put("decided by", kQuiet), out->end();
    const auto access = [&](u8 a, size_t mode) {
        // (What the less privileged may do stands out.)
        const u8 ink = mode ? kAccent : kPlain;
        for (const auto& [bit, c] : {std::pair{kMayRead, "r"}, {kMayWrite, "w"}, {kMayRun, "x"}}) out->put(a & bit ? c : "-", a & bit ? ink : kQuiet);
    };
    for (const ChipProtection::Piece& k : p.pieces) {
        out->put(hex_of(k.start, digits)), out->put(" - ", kQuiet), out->put(hex_of(k.end - 1, digits)), out->to(size_at), out->put(chip_size_words(k.end - k.start));
        for (size_t m = 0; m < mode_col.size(); ++m) out->to(mode_col[m]), access(k.access[m], m);
        for (size_t l = 0; l < lanes; ++l) {
            if (!std::ranges::any_of(p.regions[l].covers, [&](const auto& c) { return k.start >= c.first && k.start < c.second; })) continue;
            const bool decides = k.region == static_cast<int>(l);
            out->to(lane_at + 3 * l), out->put(decides ? "\xE2\x96\x88\xE2\x96\x88" : "\xE2\x96\x91\xE2\x96\x91", decides ? kAccent : kQuiet);  // ██ or ░░
        }
        out->to(what_at);
        if (k.clash) out->put("regions that overlap: a fault", kFault);
        else if (k.region >= 0) {
            const ChipProtection::Region& r = p.regions[static_cast<size_t>(k.region)];
            out->put("region " + std::to_string(r.n));
            if (!r.says.empty()) out->put("  " + joined(r.says), kQuiet);
        } else {
            out->put(k.span >= 0 ? rule.spans[static_cast<size_t>(k.span)].name : "nothing: a fault", kQuiet);
        }
        if (const std::string in = facts.peripherals(k.start, k.end); !in.empty()) out->put("  (" + in + ")", kQuiet);
        out->end();
    }
    // The regions as they are set, where the map does not say it all.
    bool head = false;
    for (const ChipProtection::Region& r : p.regions) {
        if (p.on && r.decides) continue;
        if (!head) out->end(), line(out, p.on ? "Set, but deciding nothing:" : "Set, for when it is turned on:");
        head = true;
        out->put("  region " + std::to_string(r.n) + "  "), out->put(hex_of(r.start, digits)), out->put(" - ", kQuiet), out->put(hex_of(r.end > r.start ? r.end - 1 : r.end, digits)), out->put("  " + chip_size_words(r.end - r.start));
        for (size_t m = 0; m < r.access.size(); ++m) out->put("  " + rule.access[m].first + " ", kQuiet), access(r.access[m], m);
        if (!r.says.empty()) out->put("  " + joined(r.says), kQuiet);
        out->end();
    }
    unread_said(out, p.unread);
}

// ---------------------------------------------------------------- rings

void chip_ring_text(ChipText* out, const ChipRing& r, i64 ring, const std::string& name, const std::string& from) {
    const ChipRule& rule = *r.rule;
    const std::pair<i64, i64> own{ring, -1};
    out->put((name.empty() ? "" : name + ": ") + r.name), out->end(own);
    const std::string hw = rule.hardware + "'s", sw = rule.software + "'s";
    const size_t n = r.entries.size(), read = static_cast<size_t>(std::ranges::count_if(r.entries, [](const ChipRing::Entry& e) { return e.read; }));
    chip_from_said(out, from, own);
    out->end(own);
    out->put(counted(n, "descriptor", "descriptors") + " of " + std::to_string(r.size) + " bytes from " + hex_of(r.head) + ": "), out->put(std::to_string(r.hardware) + " " + hw, kAccent), out->put(", " + std::to_string(read - r.hardware) + " " + sw), out->end(own);
    if (read == n && !r.hardware) out->put(rule.transmit ? "Nothing waits to be sent" : "None is " + hw + ": it has nowhere to put what comes in", rule.transmit ? kQuiet : kFault), out->end(own);
    std::string end;
    const std::string last = "descriptor " + std::to_string(n ? n - 1 : 0);
    if (r.end == ChipRing::kUnread) end = last + " could not be read: is this where the ring starts?";
    else if (r.end == ChipRing::kJoins) end = "It does not close: " + last + " leads back to " + std::to_string(r.joins);
    else if (r.end == ChipRing::kCut && n >= kChipRingMost) end = "It goes on: only the first " + std::to_string(n) + " are read";
    else if (r.end == ChipRing::kEnds) end = "It is a list, not a ring: " + last + " is its end";
    if (!end.empty()) out->put(end, r.end == ChipRing::kEnds ? kQuiet : kFault), out->end(own);
    size_t now = n;
    for (size_t i = 0; i < n; ++i)
        if (r.now && r.entries[i].at == *r.now) now = i;
    if (r.now && *r.now && now == n) out->put(rule.hardware + " is at " + hex_of(*r.now) + ", which is not in this ring", kFault), out->end(own);
    for (const std::string& s : r.notes) out->put(s, kQuiet), out->end(own);
    out->end(own);
    // The ring at a glance, 32 a line, then each descriptor.
    constexpr size_t kAcross = 32;
    for (size_t i = 0; i < n; i += kAcross) {
        const std::string first = std::to_string(i);
        out->to(5 - std::min<size_t>(first.size(), 5)), out->put(first, kQuiet), out->to(7);
        for (size_t k = i; k < std::min(n, i + kAcross); ++k) {
            const ChipRing::Entry& e = r.entries[k];
            out->put(!e.read ? "? " : e.hardware ? "\xE2\x96\xA0 " : "\xE2\x96\xA1 ", e.hardware ? kAccent : kPlain);  // ■ □
        }
        out->end(own);
        if (now >= i && now < i + kAcross) out->to(7 + 2 * (now - i)), out->put("\xE2\x86\x91 " + rule.hardware + " is here", kQuiet), out->end(own);  // ↑
    }
    out->end(own);
    const size_t owner_at = 7, at_at = owner_at + std::max({cells_of(rule.hardware), cells_of(rule.software), size_t{5}}) + 2, buffer_at = at_at + 12, length_at = buffer_at + 12, says_at = length_at + 9;
    out->put("     #", kQuiet), out->to(owner_at), out->put("whose", kQuiet), out->to(at_at), out->put("at", kQuiet);
    out->to(buffer_at), out->put("buffer", kQuiet), out->to(length_at), out->put("bytes", kQuiet), out->end(own);
    for (size_t i = 0; i < n; ++i) {
        const ChipRing::Entry& e = r.entries[i];
        const std::string number = std::to_string(i);
        if (i == now) out->put("\xE2\x86\x92", kAccent);  // →
        out->to(6 - std::min<size_t>(number.size(), 6)), out->put(number, kQuiet), out->to(owner_at);
        out->put(!e.read ? "?" : e.hardware ? rule.hardware : rule.software, e.hardware ? kAccent : kPlain);
        out->to(at_at), out->put(hex_of(e.at), kQuiet);
        out->to(buffer_at), out->put(e.buffer ? hex_of(*e.buffer) : "");
        out->to(length_at), out->put(e.length ? std::to_string(*e.length) : "");
        out->to(says_at), out->put(joined(e.says), kQuiet);
        out->end({ring, static_cast<i64>(i)});
    }
}

}  // namespace blit
