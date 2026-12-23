// The modules' tree as a tab's text (moduleuse.hpp).
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <functional>

#include "moduleuse.hpp"

namespace blit {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

size_t width(std::string_view s) {
    size_t n = 0;
    for (const char c : s) n += (static_cast<u8>(c) & 0xC0) != 0x80;
    return n;
}

std::string cut(const std::string& s, size_t most) {
    if (width(s) <= most) return s;
    size_t at = 0, n = 0;
    while (at < s.size() && n + 1 < most) {
        ++at, ++n;
        while (at < s.size() && (static_cast<u8>(s[at]) & 0xC0) == 0x80) ++at;
    }
    return s.substr(0, at) + "\xE2\x80\xA6";
}

struct Row {
    u32 node = 0;
    bool own = false;
    std::string lead, name, type;
    const UseCounts* now = nullptr;
    const UseCounts* before = nullptr;
    std::string note;
};

}  // namespace

UseText module_use_text(const ModuleUse& m, const UseView& v) {
    UseText out;
    u8 last = 0;
    auto add = [&](std::string_view s, u8 style) {
        if (s.empty()) return;
        if (style != last || out.off.empty()) out.off.push_back(static_cast<u32>(out.text.size())), out.style.push_back(style), last = style;
        out.text += s;
    };
    auto end = [&](u32 node = kNoModule) {
        out.text += '\n';
        out.node.push_back(node);
    };
    if (m.empty()) return out;
    const size_t by = static_cast<size_t>(v.kind);
    const ModuleNode& top = m.nodes[0];

    // What the whole uses.
    add(top.name, 3);
    for (size_t k = 0; k < kUseKinds; ++k) {
        if (!m.has[k] && !(m.compared && top.all_before[k] > 0)) continue;
        add("  " + std::string(use_kind_name(static_cast<UseKind>(k))) + " " + use_words(top.all[k]), 0);
        const double change = top.all[k] - top.all_before[k];
        if (m.compared && change != 0) add(" " + use_change(change), change > 0 ? 2 : 1);
    }
    end();
    std::string about = "from " + v.from + " (" + m.tool + (m.stage.empty() ? "" : ", " + m.stage) + ")";
    if (m.by_type) about += " \xC2\xB7 counted by module, not by instance";
    if (!v.against.empty()) about += " \xC2\xB7 set against " + v.against;
    if (!v.filter.empty()) about += " \xC2\xB7 \"" + v.filter + "\"";
    add(about, 4);
    end();
    if (m.compared) {
        const std::string grew = modules_grown_words(modules_grown(m, v.kind), 5);
        add(std::string(use_kind_name(v.kind)) + (grew.empty() ? " grew nowhere" : " grew in: "), 4);
        add(grew, 0);
        end();
    }
    end();

    // (Under a filter: the modules it names, and those they are in, open.)
    std::vector<char> shown(m.nodes.size(), v.filter.empty() ? 1 : 0);
    if (!v.filter.empty()) {
        const std::string f = lower(v.filter);
        for (u32 i = 0; i < m.nodes.size(); ++i)
            if (lower(m.nodes[i].name + " " + m.nodes[i].type).find(f) != std::string::npos)
                for (u32 k = i; !shown[k]; k = m.nodes[k].parent) shown[k] = 1;
    }
    std::vector<Row> rows;
    std::function<void(u32, size_t)> walk = [&](u32 n, size_t depth) {
        const ModuleNode& x = m.nodes[n];
        const bool open = v.filter.empty() ? v.open.contains(n) : std::ranges::any_of(x.kids, [&](u32 k) { return shown[k] != 0; });
        Row r;
        r.node = n;
        r.lead = std::string(depth * 2, ' ') + (x.kids.empty() ? "  " : open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ");
        r.name = cut(x.name, 48);
        if (x.type != x.name) r.type = cut(x.type, 32);
        if (x.count > 1) r.type += (r.type.empty() ? "" : " ") + std::string("\xC3\x97") + std::to_string(x.count);
        r.now = &x.all, r.before = &x.all_before;
        if (m.compared) r.note = !x.was ? "new" : x.all == UseCounts{} && x.all_before != UseCounts{} ? "gone" : "";
        rows.push_back(std::move(r));
        if (!open) return;
        const bool own = v.filter.empty() && (x.own != UseCounts{} || (m.compared && x.own_before != UseCounts{}));
        auto itself = [&] {
            Row o;
            o.node = n, o.own = true;
            o.lead = std::string(depth * 2 + 4, ' ');
            o.name = "(itself)";
            o.now = &x.own, o.before = &x.own_before;
            rows.push_back(std::move(o));
        };
        if (own) itself();
        for (const u32 k : x.kids)
            if (shown[k]) walk(k, depth + 1);
    };
    if (shown[0]) walk(0, 0);

    // Each kind's column: its number, its change, and the chosen one's share.
    struct Cell {
        std::string value, change, share;
        u8 style = 0;
    };
    std::vector<size_t> kinds;
    for (size_t k = 0; k < kUseKinds; ++k)
        if (m.has[k] || k == by || (m.compared && top.all_before[k] > 0)) kinds.push_back(k);
    std::vector<std::vector<Cell>> cells(rows.size());
    std::vector<size_t> vw(kinds.size(), 0), cw(kinds.size(), 0);
    size_t names = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const Row& r = rows[i];
        names = std::max(names, width(r.lead) + width(r.name) + (r.type.empty() ? 0 : 2 + width(r.type)));
        for (size_t c = 0; c < kinds.size(); ++c) {
            const size_t k = kinds[c];
            const double now = (*r.now)[k], was = (*r.before)[k];
            Cell x;
            x.value = now == 0 && !(m.compared && was != 0) ? "\xC2\xB7" : use_words(now);
            if (m.compared && now != was) x.change = use_change(now - was), x.style = now > was ? 2 : 1;
            if (k == by && top.all[k] > 0 && now > 0) {
                char b[16];
                std::snprintf(b, sizeof b, "%5.1f%%", 100 * now / top.all[k]);
                x.share = b;
            }
            vw[c] = std::max(vw[c], width(x.value)), cw[c] = std::max(cw[c], width(x.change));
            cells[i].push_back(std::move(x));
        }
    }
    add("module" + std::string(names > 6 ? names - 6 : 0, ' '), 4);
    names = std::max<size_t>(names, 6);
    for (size_t c = 0; c < kinds.size(); ++c) {
        const std::string n(use_kind_name(static_cast<UseKind>(kinds[c])));
        vw[c] = std::max(vw[c], n.size());
        add("  " + std::string(vw[c] - n.size(), ' '), 4);
        add(n, kinds[c] == by ? 3 : 4);
        add(std::string((cw[c] ? cw[c] + 1 : 0) + (kinds[c] == by ? 7 : 0), ' '), 4);
    }
    end();
    for (size_t i = 0; i < rows.size(); ++i) {
        const Row& r = rows[i];
        add(r.lead, 4);
        add(r.name, r.own ? 4 : 0);
        if (!r.type.empty()) add("  " + r.type, 4);
        add(std::string(names - width(r.lead) - width(r.name) - (r.type.empty() ? 0 : 2 + width(r.type)), ' '), 0);
        for (size_t c = 0; c < kinds.size(); ++c) {
            const Cell& x = cells[i][c];
            add("  " + std::string(vw[c] - width(x.value), ' ') + x.value, x.value == "\xC2\xB7" ? 4 : 0);
            if (cw[c]) add(" " + x.change + std::string(cw[c] - width(x.change), ' '), x.style);
            if (kinds[c] == by) add(" " + (x.share.empty() ? std::string(6, ' ') : x.share), 4);
        }
        if (!r.note.empty()) add("  " + r.note, 4);
        while (out.text.ends_with(' ')) out.text.pop_back();
        while (!out.off.empty() && out.off.back() > out.text.size()) out.off.pop_back(), out.style.pop_back();
        if (!out.style.empty()) last = out.style.back();
        end(r.node);
    }
    return out;
}

}  // namespace blit
