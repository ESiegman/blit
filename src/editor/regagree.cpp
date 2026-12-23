// What the register maps, the RTL and the firmware agree on, as a page
// (regagree.hpp): regagreertl.cpp and regagreefw.cpp do the comparing.
#include "regagree.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <set>
#include <utility>

namespace blit {

const char* reg_differ_word(RegDiffer::What w) {
    switch (w) {
        case RegDiffer::What::kAddress: return "address";
        case RegDiffer::What::kReset: return "reset";
        case RegDiffer::What::kWidth: return "width";
        case RegDiffer::What::kAccess: return "access";
    }
    return "";
}

HdlPlace reg_map_place(const RegSpace& space, const SvdRegister& r) {
    const RegSpace::Place at = space.place(r);
    return {at.file, at.line, 1};
}

void reg_map_lines(const RegSpace& space, const std::function<std::string(const std::string&)>& text, RegSide* side) {
    std::map<std::string, std::string> texts;
    const auto fill = [&](const std::string& reg, HdlPlace* at) {
        if (at->line || at->file.empty()) return;
        RegSpace::At a = space.named(reg);
        if (!a)
            if (const SvdPeripheral* p = space.peripheral(reg); p && !p->registers.empty()) a = {p, p->registers.data()};
        const auto [t, fresh] = texts.try_emplace(at->file);
        if (fresh) t->second = text(at->file);
        at->line = a ? std::max(1u, reg_line(t->second, a.peripheral->name, a.reg->name)) : 1;
        at->col = 1;
    };
    for (RegDiffer& d : side->differ) fill(d.reg, &d.map);
    for (RegUnread& u : side->unread) fill(u.reg, &u.map);
}

RegCounts reg_counts(const RegSide& s) {
    std::set<std::string> differ;
    for (const RegDiffer& d : s.differ) {
        differ.insert(d.reg);
        differ.insert(d.also.begin(), d.also.end());
    }
    RegCounts c{differ.size(), s.agree.size(), 0};
    for (const RegUnread& u : s.unread) c.unread += u.registers;
    return c;
}

std::string reg_agreement_page(const RegSpace& space, const RegSide* rtl, const RegSide* firmware, const std::function<std::string(const std::string&)>& shown,
                               const std::function<std::string(const HdlPlace&)>& link) {
    const auto text = [](std::string_view s) {  // (nothing in it is Markdown)
        std::string o;
        for (const char c : s) {
            if (std::string_view("\\`*_[]<>|#").contains(c)) o += '\\';
            o += c;
        }
        return o;
    };
    const auto place = [&](const HdlPlace& at, const char* before) {
        if (at.file.empty()) return std::string();
        return before + ("[" + text(shown(at.file)) + (at.line ? ":" + std::to_string(at.line) : "") + "](" + link(at) + ")");
    };
    struct Side {
        const RegSide* side;
        const char* name;
    };
    const Side sides[] = {{rtl, "RTL"}, {firmware, "Firmware"}};
    size_t all = 0;
    std::set<std::string> maps;
    for (const SvdPeripheral& p : space.svd()->peripherals)
        for (const SvdRegister& r : p.registers) ++all, maps.insert(space.place(r).file);

    std::string md = "# Registers: map, RTL and firmware\n\n" + std::to_string(all) + (all == 1 ? " register" : " registers") + " in ";
    size_t n = 0;
    for (const std::string& m : maps) md += (n++ ? ", " : "") + ("[" + text(shown(m)) + "](" + link({m, 1, 1}) + ")");
    md += ".\n\n";
    for (const Side& s : sides) {
        md += "- " + std::string(s.name) + ": ";
        if (!s.side) {
            md += "none in this project\n";
            continue;
        }
        const RegCounts c = reg_counts(*s.side);
        md += std::to_string(c.differ) + (c.differ == 1 ? " differs, " : " differ, ") + std::to_string(c.agree) + (c.agree == 1 ? " agrees, " : " agree, ") + std::to_string(c.unread) + " not checked\n";
    }

    md += "\n## What differs\n\n";
    size_t many = 0;
    for (const Side& s : sides) {
        if (!s.side || s.side->differ.empty()) continue;
        many += s.side->differ.size();
        md += "### " + std::string(s.name) + "\n\n";
        for (const RegDiffer& d : s.side->differ)
            md += "- **" + text(d.reg) + "**, " + reg_differ_word(d.what) + ": " + text(d.message) + place(d.at, " ") + place(d.map, ", map ") + "\n";
        md += "\n";
    }
    if (!many) md += "Nothing that was checked.\n\n";

    md += "## Not checked\n\n";
    many = 0;
    for (const Side& s : sides) {
        if (!s.side || s.side->unread.empty()) continue;
        many += s.side->unread.size();
        md += "### " + std::string(s.name) + "\n\n";
        for (const RegUnread& u : s.side->unread) md += "- **" + text(u.reg) + "**: " + text(u.why) + place(u.at.file.empty() ? u.map : u.at, " ") + "\n";
        md += "\n";
    }
    if (!many) md += "Every register was.\n\n";

    md += "## What agrees\n\n";
    many = 0;
    for (const SvdPeripheral& p : space.svd()->peripherals)
        for (const SvdRegister& r : p.registers) {
            const std::string name = reg_full({&p, &r});
            std::string where;
            for (const Side& s : sides)
                if (s.side)
                    if (const auto at = s.side->agree.find(name); at != s.side->agree.end()) where += (where.empty() ? "" : ", ") + std::string(s.name) + place(at->second, " ");
            if (!where.empty()) md += "- " + text(name) + ": " + where + "\n", ++many;
        }
    if (!many) md += "No register was seen to.\n";
    return md;
}

}  // namespace blit
