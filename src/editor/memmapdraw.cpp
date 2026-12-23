// A memory map drawn (memmap.hpp has the map, diagram.hpp the drawing): the
// address space from its lowest address down the page, a box for each region
// with a row for each thing in it, the free room, the gaps between regions,
// and what overlaps or does not fit in the error colour; beside each region
// a bar of it to scale. A row's height grows with its share of the region,
// but never past reading. The same boxes are a diagram tab's nodes.
#include <algorithm>
#include <cstdio>
#include <map>

#include "diagram.hpp"
#include "diagrampage.hpp"
#include "memmap.hpp"

namespace blit {

namespace {

struct MemBox {
    enum Look : u8 { kRegion, kDevice, kRow, kLoaded, kCopy, kRoom, kFree, kGap, kBad };
    u8 look = kRow;
    std::string id;                // (by what it is, so that a node chosen stays so as lines are added)
    std::string name, more, size;  // (its words: on the left, after them quieter, on the right)
    std::string under;             // (a region's or a device's second line)
    int item = -1;
    size_t region = 0;  // (its region: an index of MemPlan::regions; a region's own)
    MemSpan span;
};

std::string from_to(const MemSpan& s) {
    if (!s.placed) return "address not known";
    return mem_hex(s.lo) + (s.sized && s.hi > s.lo ? " to " + mem_hex(s.hi - 1) : "");
}

// The map's boxes, down the page.
std::vector<MemBox> boxes_of(const MemMap& m, const MemPlan& p) {
    std::vector<MemBox> out;
    auto item = [&](int k) -> const MemItem& { return m.items[static_cast<size_t>(k)]; };
    auto bad = [&](const MemSpan& s, size_t region) {
        MemBox b;
        b.look = MemBox::kBad, b.span = s, b.region = region, b.item = s.other >= 0 ? s.other : s.item;
        b.name = s.kind == MemSpan::kPast ? "does not fit" : "overlap: " + item(s.item).name + " and " + item(s.other).name;
        b.size = mem_words(s.hi - s.lo);
        out.push_back(std::move(b));
    };
    for (const MemSpan& s : p.space) {
        MemBox b;
        b.span = s, b.item = s.item;
        if (s.kind == MemSpan::kFree) {
            b.look = MemBox::kGap, b.name = "nothing here", b.size = mem_words(s.hi - s.lo);
            if (s.lo) out.push_back(std::move(b));  // (what is before the first is no gap)
            continue;
        }
        if (s.kind == MemSpan::kOverlap) {
            bad(s, 0);
            continue;
        }
        const MemItem& it = item(s.item);
        b.name = it.name, b.more = it.attrs;
        b.look = it.kind == MemItem::kDevice ? MemBox::kDevice : MemBox::kRegion;
        b.under = from_to(s) + (it.note.empty() ? "" : "  \xC2\xB7  " + it.note);
        b.size = s.sized ? mem_words(s.hi - s.lo) : it.size.text;
        if (it.kind == MemItem::kDevice) {
            out.push_back(std::move(b));
            continue;
        }
        size_t r = 0;
        while (p.regions[r].item != s.item) ++r;
        const MemPlan::Region& reg = p.regions[r];
        b.region = r;
        if (s.sized && !reg.spans.empty() && reg.used) {
            char pc[40];
            const double share = s.hi > s.lo ? 100.0 * static_cast<double>(reg.used) / static_cast<double>(s.hi - s.lo) : 0;
            std::snprintf(pc, sizeof pc, share < 10 ? " (%.1f%%)" : " (%.0f%%)", share);
            b.size = (reg.sure ? "" : "at least ") + mem_words(reg.used) + " of " + b.size + pc;
        }
        out.push_back(std::move(b));
        for (const MemSpan& t : reg.spans) {
            if (t.kind == MemSpan::kOverlap || t.kind == MemSpan::kPast) {
                bad(t, r);
                continue;
            }
            MemBox c;
            c.span = t, c.item = t.item, c.region = r;
            if (t.kind == MemSpan::kFree) {
                c.look = MemBox::kFree, c.name = "free", c.size = (t.sized ? "" : "at most ") + mem_words(t.hi - t.lo);
            } else {
                const MemItem& x = item(t.item);
                const bool room = !x.has_body && (x.reserve || x.name == ".stack" || x.name == ".heap");
                c.look = t.copy ? MemBox::kCopy : room ? MemBox::kRoom : !x.load.empty() ? MemBox::kLoaded : MemBox::kRow;
                c.name = x.name;
                c.more = t.copy ? "its copy, for " + x.region : !x.load.empty() ? "from " + x.load : x.note;
                c.size = t.sized ? mem_words(t.hi - t.lo) : "size not said";
            }
            out.push_back(std::move(c));
        }
    }
    std::map<std::string, int> seen;
    std::string last;
    for (MemBox& b : out) {
        static constexpr const char* kKinds[] = {"r", "r", "s", "s", "c", "s", "f", "g", "x"};
        b.id = std::string(kKinds[b.look]) + ":" + (b.look == MemBox::kFree || b.look == MemBox::kGap || b.look == MemBox::kBad ? last : b.name);
        if (b.look != MemBox::kFree && b.look != MemBox::kGap && b.look != MemBox::kBad) last = b.name;
        if (const int n = ++seen[b.id]; n > 1) b.id += ":" + std::to_string(n);
    }
    return out;
}

DiagramColour text_on(const DiagramPalette& p) { return p.of(kMdText); }

u8 ink_of(u8 look) {
    switch (look) {
        case MemBox::kDevice: return kMdAnsiYellow;
        case MemBox::kRow: return kMdAnsiBlue;
        case MemBox::kLoaded:
        case MemBox::kCopy: return kMdAnsiGreen;
        case MemBox::kRoom: return kMdAnsiMagenta;
        case MemBox::kBad: return kMdError;
        default: return kMdMuted;
    }
}

}  // namespace

bool memmap_source(std::string_view src) {
    for (size_t at = 0; at < src.size();) {
        const size_t nl = std::min(src.find('\n', at), src.size());
        const std::string_view l = diagram_trim(src.substr(at, nl - at));
        at = nl + 1;
        if (l.empty() || l.front() == '#') continue;
        const std::string_view word = l.substr(0, l.find_first_of(" \t"));
        return word == "memmap" || word == "region" || word == "device" || word == "target" || word == "linker" || word == "section";
    }
    return false;
}

bool memmap_layout(std::string_view src, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo) {
    if (!style.font) return *err = "no font", false;
    const DiagramFont& font = *style.font;
    std::string lit;
    if (const size_t at = src.rfind("\nlit "); at != std::string_view::npos && src.find('\n', at + 1) >= src.size() - 1) {
        lit = std::string(src.substr(at + 5, src.find('\n', at + 1) - at - 5));
        src = src.substr(0, at);
    }
    const MemMap m = memmap_parse(src);
    const MemPlan plan = memmap_plan(m);
    const std::vector<MemBox> boxes = boxes_of(m, plan);
    if (boxes.empty()) {
        *err = m.problems.empty() ? "no regions: region RAM rwx at 0x20000000 size 64K" : "line " + std::to_string(m.problems[0].line) + ": " + m.problems[0].text;
        return false;
    }
    const float size = style.size, small = size * 0.86f, u = style.unit(), line = font.line(size), pad = 8 * u;
    const float bar = 16 * u, inset = 10 * u;

    // How wide: the addresses' column, then the widest words.
    const float left = font.width("0x0000000000", small) + 6 * u;
    float wide = size * 30;
    for (const MemBox& b : boxes) {
        const bool head = b.look <= MemBox::kDevice;
        const float row = font.width(b.name, size, head) + (b.more.empty() ? 0 : font.width(b.more, small) + pad) + font.width(b.size, size) + size * 3 + 2 * pad;
        wide = std::max({wide, row + (head ? 0 : 2 * inset + bar + pad), font.width(b.under, small) + 2 * pad});
    }
    wide = std::min(wide, size * 70);

    float y = 0;
    if (!m.title.empty()) {
        out->text(m.title, left, font.ascent(size * 1.2f), size * 1.2f, style.palette.of(kMdText), font, 0, true);
        y = font.line(size * 1.2f) + pad;
    }
    auto place = [&](size_t k, float bx, float by, float bw, float bh) {
        if (geo) geo->boxes.push_back({"node", boxes[k].id, bx, by, bw, bh});
    };
    // A box's outline and tone; the lit one's in the accent.
    auto box = [&](size_t k, float bx, float by, float bw, float bh, float tone, bool dashed, float round) {
        const u8 ink = ink_of(boxes[k].look);
        const bool on = boxes[k].id == lit;
        RasterPath r;
        r.rect(bx, by, bw, bh, round);
        out->shape(std::move(r), on ? style.palette.tone(kMdAccent, 0.3f) : tone > 0 ? style.palette.tone(ink, tone) : DiagramColour{}, style.palette.of(on ? static_cast<u8>(kMdAccent) : ink, on ? 1 : 0.75f),
                   (on ? 2.5f : 1) * u, dashed && !on ? std::vector<float>{4 * u, 3 * u} : std::vector<float>{});
    };
    // Its words on one line, the size at the right.
    auto words = [&](const MemBox& b, float bx, float mid, float bw, bool head) {
        const float base = mid + (font.ascent(size) - font.descent(size)) / 2;
        const DiagramColour ink = b.look == MemBox::kBad ? style.palette.of(kMdError) : b.look == MemBox::kFree || b.look == MemBox::kGap ? style.palette.of(kMdMuted) : text_on(style.palette);
        out->text(b.name, bx + pad, base, size, ink, font, 0, head);
        const float at = bx + pad + font.width(b.name, size, head) + pad, room = bw - 3 * pad - font.width(b.name, size, head) - font.width(b.size, size) - pad;
        if (!b.more.empty()) {
            const std::vector<std::string> cut = diagram_wrap({b.more}, std::max(room, size), small, font);
            out->text(cut[0] + (cut.size() > 1 ? "\xE2\x80\xA6" : ""), at, base, small, style.palette.of(kMdMuted), font);
        }
        out->text(b.size, bx + bw - pad, base, size, ink, font, 2);
    };
    auto address = [&](const MemBox& b, float mid) {
        if (b.span.placed) out->text(mem_hex(b.span.lo), left - 8 * u, mid + (font.ascent(small) - font.descent(small)) / 2, small, style.palette.of(kMdMuted), font, 2);
    };

    for (size_t k = 0; k < boxes.size();) {
        if (style.stop.stop_requested()) return *err = "stopped", false;
        const MemBox& b = boxes[k];
        const float row = line + 6 * u;
        if (b.look == MemBox::kGap || b.look == MemBox::kBad || b.look == MemBox::kDevice) {
            const float h = b.look == MemBox::kDevice ? row + font.line(small) : row;
            box(k, left, y, wide, h, b.look == MemBox::kGap ? 0 : b.look == MemBox::kBad ? 0.28f : 0.16f, b.look == MemBox::kGap, 4 * u);
            place(k, left, y, wide, h);
            words(b, left, y + row / 2, wide, b.look == MemBox::kDevice);
            address(b, y + row / 2);
            if (b.look == MemBox::kDevice) out->text(b.under, left + pad, y + row - 2 * u + font.ascent(small), small, style.palette.of(kMdMuted), font);
            y += h + pad;
            ++k;
            continue;
        }
        // A region: its heading, its rows, its bar.
        const size_t end = k + 1 + plan.regions[b.region].spans.size();
        const float head = row + font.line(small) + 4 * u;
        std::vector<float> heights;
        float rows = 0;
        const u64 whole = b.span.sized ? b.span.hi - b.span.lo : 0;
        for (size_t j = k + 1; j < end; ++j) {
            const MemSpan& s = boxes[j].span;
            const double share = whole && s.sized ? std::min(1.0, static_cast<double>(s.hi - s.lo) / static_cast<double>(whole)) : 0;
            heights.push_back(row + static_cast<float>(share) * 5 * line);
            rows += heights.back() + 3 * u;
        }
        const float h = head + rows + (end > k + 1 ? inset : 0);
        box(k, left, y, wide, h, 0.07f, false, 6 * u);
        place(k, left, y, wide, head);  // (its heading: a click on a row is the row's)
        words(b, left, y + row / 2 + 2 * u, wide, true);
        address(b, y + row / 2 + 2 * u);
        out->text(b.under, left + pad, y + row + font.ascent(small), small, style.palette.of(kMdMuted), font);
        float at = y + head;
        const float bx = left + inset, bw = wide - 2 * inset - (whole ? bar + pad : 0);
        for (size_t j = k + 1; j < end; ++j) {
            const MemBox& r = boxes[j];
            const float rh = heights[j - k - 1];
            const bool dashed = r.look == MemBox::kFree || r.look == MemBox::kCopy;
            box(j, bx, at, bw, rh, r.look == MemBox::kFree ? 0 : r.look == MemBox::kCopy ? 0.12f : 0.28f, dashed, 3 * u);
            place(j, bx, at, bw, rh);
            words(r, bx, at + rh / 2, bw, false);
            address(r, at + row / 2);
            at += rh + 3 * u;
        }
        if (whole && end > k + 1) {  // (to scale: what is there, over an empty bar)
            const float sx = left + wide - inset - bar, sy = y + head, sh = rows - 3 * u;
            RasterPath frame;
            frame.rect(sx, sy, bar, sh);
            out->shape(std::move(frame), style.palette.tone(kMdMuted, 0.12f));
            for (size_t j = k + 1; j < end; ++j) {
                const MemBox& r = boxes[j];
                if (r.look == MemBox::kFree || !r.span.placed || !r.span.sized || r.span.lo < b.span.lo || r.span.lo >= b.span.hi) continue;
                const double a = static_cast<double>(r.span.lo - b.span.lo) / static_cast<double>(whole), z = static_cast<double>(std::min(r.span.hi, b.span.hi) - b.span.lo) / static_cast<double>(whole);
                const float top = static_cast<float>(a) * sh, tall = std::max(static_cast<float>(z - a) * sh, u);
                RasterPath part;
                part.rect(sx, sy + std::min(top, sh - tall), bar, tall);
                out->shape(std::move(part), style.palette.of(boxes[j].id == lit ? static_cast<u8>(kMdAccent) : ink_of(r.look), r.look == MemBox::kCopy ? 0.5f : 0.85f));
            }
        }
        y += h + pad;
        k = end;
    }
    // What is wrong, said under it.
    for (const MemProblem& p : plan.problems) {
        for (const std::string& l : diagram_wrap({(p.line ? "line " + std::to_string(p.line) + ": " : std::string()) + p.text}, wide, size, font)) {
            out->text(l, left, y + font.ascent(size), size, style.palette.of(p.severity == 1 ? kMdError : kMdMuted), font);
            y += line;
        }
    }
    out->w = left + wide + 2 * u, out->h = y;
    return true;
}

int memmap_node_item(const MemMap& m, const std::string& id) {
    const std::vector<MemBox> boxes = boxes_of(m, memmap_plan(m));
    for (size_t k = 0; k < boxes.size(); ++k)
        if (boxes[k].id == id) return boxes[k].look == MemBox::kGap || boxes[k].look == MemBox::kFree || boxes[k].look == MemBox::kBad ? -1 : boxes[k].item;
    return -1;
}

DiagramPage memmap_page(const MemMap& m, const std::string& source, const std::string& path) {
    DiagramPage p;
    const std::string name = path.substr(path.find_last_of('/') + 1);
    p.title = "Memory map: " + (name.empty() ? std::string("untitled") : name);
    p.heading = name;
    p.diagrams.push_back({"", memmap_source(source) ? source : "memmap\n" + source, "", ""});
    const MemPlan plan = memmap_plan(m);
    const std::vector<MemBox> boxes = boxes_of(m, plan);
    std::string rows, places;
    auto cell = [](std::string s) {
        for (size_t at = s.find('|'); at != std::string::npos; at = s.find('|', at + 2)) s.insert(at, "\\");
        return s;
    };
    for (size_t k = 0; k < boxes.size(); ++k) {
        const MemBox& b = boxes[k];
        DiagramNode n;
        n.id = b.id;
        n.about = b.name + (b.more.empty() ? "" : " (" + b.more + ")") + " \xC2\xB7 " + from_to(b.span) + " \xC2\xB7 " + b.size;
        const MemItem* it = b.item >= 0 ? &m.items[static_cast<size_t>(b.item)] : nullptr;
        if (it && !path.empty()) n.file = path, n.line = it->line;
        const std::string link = it && !path.empty() ? "[" + cell(b.name) + "](" + path + "#L" + std::to_string(it->line) + ")" : cell(b.name);
        if (b.look == MemBox::kRegion || b.look == MemBox::kDevice) rows += "| " + link + " | " + from_to(b.span) + " | " + b.size + " | " + cell(it->attrs) + " | " + cell(it->note) + " |\n";
        else places += "| " + (b.look == MemBox::kGap ? std::string("(no region)") : b.look == MemBox::kBad && b.span.kind == MemSpan::kOverlap && it && it->kind != MemItem::kSection ? std::string("(regions)") : cell(m.items[static_cast<size_t>(plan.regions[b.region].item)].name)) + " | " + link + " | " + from_to(b.span) + " | " + b.size + " | " + cell(b.more) + " |\n";
        p.nodes.push_back(std::move(n));
    }
    p.details = "## Regions\n\n| Name | Addresses | Used | | |\n|---|---|---|---|---|\n" + rows + "\n## What is in them\n\n| Region | Name | Addresses | Size | |\n|---|---|---|---|---|\n" + places;
    if (!plan.problems.empty()) {
        p.details += "\n## Problems\n\n";
        for (const MemProblem& w : plan.problems) p.details += "- line " + std::to_string(w.line) + ": " + w.text + "\n";
    }
    return p;
}

}  // namespace blit
