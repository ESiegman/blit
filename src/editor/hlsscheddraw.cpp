// An HLS schedule drawn (hlsschedule.hpp has the schedule, diagram.hpp the
// drawing): the clock cycles across, a row an operation, its bar from where
// in its first cycle it starts to where in its last it ends, why it starts
// no sooner beside it; a loop as a box round its rows, with a line where
// each next pass starts and what keeps the passes that far apart. The page
// hls_schedule_page makes has a diagram a function, in a text of this file's
// own (tabs between fields; a loop's rows are a level deeper):
//     hlsschedule
//     cycles FIRST COUNT
//     loop ID LEVEL FIRST LAST II MISSED | name | place | words
//     limit LEVEL MISSED | text                  what keeps its passes apart
//     op ID LEVEL FIRST LAST START END KIND HELD | name | place | why | ID,ID~    what it needs (~: of the pass before)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "diagram.hpp"
#include "diagrampage.hpp"
#include "hlsschedule.hpp"
#include "mdtext.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kRows = 64;   // of one diagram, before its loops are drawn apart
constexpr size_t kSheet = 80;  // and before it is cut into sheets

std::string clean(std::string s) {
    for (char& c : s)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

std::string cell(std::string s) { return md_escape(clean(std::move(s))); }
std::string place_of(const std::string& file, u32 line, bool about) {
    if (!line) return {};
    return (about ? "~" : "") + std::string(path_base(file)) + ":" + std::to_string(line);
}

std::string fixed(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", v);
    return b;
}

std::string cycles_said(u32 first, u32 last) {
    return first == last ? "cycle " + std::to_string(first + 1) : "cycles " + std::to_string(first + 1) + " to " + std::to_string(last + 1);
}

std::string loop_words(const HlsLoop& l) {
    std::string s;
    const auto also = [&](const std::string& w) { s += (s.empty() ? "" : " \xC2\xB7 ") + w; };
    if (l.pipelined && l.ii) also("II " + std::to_string(l.ii) + (l.target && l.target != l.ii ? " (" + std::to_string(l.target) + " wanted)" : ""));
    else if (!l.pipelined) also("not pipelined");
    also(std::to_string(l.last - l.first + 1) + (l.last == l.first ? " cycle a pass" : " cycles a pass"));
    if (!l.trip.empty()) also(l.trip + " passes");
    if (!l.latency.empty()) also(l.latency + " cycles in all");
    return s;
}

bool missed(const HlsLoop& l) { return l.pipelined && l.target && l.ii > l.target; }

struct Maker {
    const HlsSchedule& s;
    DiagramPage page;
    std::map<const HlsFunction*, int> part;  // each function's first diagram

    u32 rows_in(const HlsFunction& f, u32 loop) const {
        u32 n = 0;
        for (const HlsOp& o : f.ops) n += o.loop == loop;
        for (u32 k = 0; k < f.loops.size(); ++k)
            if (f.loops[k].parent == loop) n += 2 + rows_in(f, k);
        return n;
    }

    const HlsFunction* called(const HlsOp& o) const {
        if (!o.kind.starts_with("call")) return nullptr;
        const auto word = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
        for (const HlsFunction& f : s.functions)
            for (size_t at = o.text.find(f.name); at != std::string::npos; at = o.text.find(f.name, at + 1))
                if ((at == 0 || !word(o.text[at - 1])) && (at + f.name.size() == o.text.size() || !word(o.text[at + f.name.size()]))) return &f;
        return nullptr;
    }

    struct Later {  // a loop to draw in a diagram of its own
        u32 loop = 0;
        size_t node = 0;
    };

    // The rows of what is directly in a loop (or in the function), in the order they start.
    void rows(const HlsFunction& f, u32 loop, int level, bool apart, std::vector<std::string>* out, std::vector<DiagramNode>* nodes, std::vector<Later>* later) {
        struct Item {
            u32 first = 0, last = 0, k = 0;
            bool loop = false;
        };
        std::vector<Item> items;
        for (u32 k = 0; k < f.ops.size(); ++k)
            if (f.ops[k].loop == loop) items.push_back({f.ops[k].first, f.ops[k].last, k, false});
        for (u32 k = 0; k < f.loops.size(); ++k)
            if (f.loops[k].parent == loop) items.push_back({f.loops[k].first, f.loops[k].last, k, true});
        std::ranges::stable_sort(items, [&](const Item& a, const Item& b) {
            if (a.first != b.first) return a.first < b.first;
            if (a.loop != b.loop) return b.loop;
            return !a.loop && f.ops[a.k].start < f.ops[b.k].start;
        });
        for (const Item& it : items) {
            DiagramNode n;
            if (it.loop) {
                const HlsLoop& l = f.loops[it.k];
                const bool alone = apart && rows_in(f, it.k) > 8;
                n.id = "l" + std::to_string(it.k);
                n.about = "Loop " + l.name + " \xC2\xB7 " + loop_words(l);
                for (const HlsLimit& w : l.limits) n.about += " \xC2\xB7 " + clean(w.text);
                n.file = l.file, n.line = l.line;
                out->push_back("loop\t" + n.id + "\t" + std::to_string(level) + "\t" + std::to_string(l.first) + "\t" + std::to_string(l.last) + "\t" + std::to_string(l.pipelined ? l.ii : 0) + "\t" + (missed(l) ? "1" : "0") + "\t" +
                               clean(l.name) + "\t" + place_of(l.file, l.line, l.about) + "\t" + loop_words(l) + (alone ? " \xC2\xB7 Enter opens it" : ""));
                if (alone) later->push_back({it.k, nodes->size()});
                nodes->push_back(std::move(n));
                for (const HlsLimit& w : l.limits) out->push_back("limit\t" + std::to_string(level) + "\t" + (missed(l) ? "1" : "0") + "\t" + clean(w.text));
                if (!alone) rows(f, it.k, level + 1, apart, out, nodes, later);
                continue;
            }
            const HlsOp& o = f.ops[it.k];
            n.id = "o" + std::to_string(it.k);
            n.about = o.name + " (" + o.kind + ") \xC2\xB7 " + cycles_said(o.first, o.last) + " \xC2\xB7 " + o.why + (o.unit.empty() ? "" : " \xC2\xB7 on " + o.unit) + (o.text.empty() ? "" : " \xC2\xB7 " + clean(o.text));
            n.file = o.file, n.line = o.line;
            std::string needs;
            for (const HlsNeed& w : o.needs) needs += (needs.empty() ? "o" : ",o") + std::to_string(w.op) + (w.carried ? "~" : "");
            const bool held = o.hold == HlsOp::kPorts || o.hold == HlsOp::kUnit || o.hold == HlsOp::kClock;
            const double clock = std::max(f.clock, 0.001);
            // (one of several cycles with no time in its last, a call: all of that cycle)
            const double end = o.last > o.first && o.end <= 0 ? 1.0 : std::clamp(o.end / clock, 0.0, 1.0);
            const char* kind = o.kind == "load" || o.kind == "read" ? "r" : o.kind == "store" || o.kind == "write" ? "w" : o.kind.starts_with("call") ? "c" : "o";
            out->push_back("op\t" + n.id + "\t" + std::to_string(level) + "\t" + std::to_string(o.first) + "\t" + std::to_string(o.last) + "\t" + fixed(std::clamp(o.start / clock, 0.0, 1.0)) + "\t" + fixed(end) + "\t" + kind + "\t" +
                           (held ? "1" : "0") + "\t" + clean(o.name) + "\t" + place_of(o.file, o.line, o.about) + "\t" + clean(o.why) + "\t" + needs);
            nodes->push_back(std::move(n));
        }
    }

    // A function, or one of its loops: a diagram (several, where it has too many rows for one).
    int draw(const HlsFunction& f, u32 loop, int up) {
        const bool whole = loop == kHlsNone;
        std::vector<std::string> lines;
        std::vector<DiagramNode> nodes;
        std::vector<Later> later;
        rows(f, loop, 0, rows_in(f, loop) > kRows, &lines, &nodes, &later);
        std::string about;
        if (whole) {
            // (what runs for many cycles, a loop's passes or a call, is drawn once)
            about = std::to_string(f.cycles) + (f.cycles == 1 ? " cycle" : " cycles") + (f.latency.empty() || f.latency == std::to_string(f.cycles) ? "" : " drawn, " + f.latency + " from start to end");
            if (f.clock > 0) about += " \xC2\xB7 clock " + fixed(f.clock) + " ns" + (f.usable > 0 && f.usable < f.clock ? ", " + fixed(f.usable) + " ns of it for operations" : "");
            if (f.folded) about += " \xC2\xB7 " + std::to_string(f.folded) + " operations that take no time are left out";
        } else {
            about = loop_words(f.loops[loop]);
            for (const HlsLimit& w : f.loops[loop].limits) about += "\n" + clean(w.text);
        }
        const std::string name = f.name + (whole ? "" : ", loop " + f.loops[loop].name);
        const u32 first = whole ? 0 : f.loops[loop].first, count = whole ? f.cycles : f.loops[loop].last - first + 1;
        const size_t here = page.diagrams.size(), sheets = std::max<size_t>(1, (lines.size() + kSheet - 1) / kSheet);
        for (size_t k = 0; k < sheets; ++k) {
            DiagramPart p;
            p.name = name + (sheets > 1 ? ", sheet " + std::to_string(k + 1) : "");
            p.about = about, p.up = up;
            p.source = "hlsschedule\ncycles\t" + std::to_string(first) + "\t" + std::to_string(std::max(count, 1u)) + "\n";
            if (!whole && f.loops[loop].pipelined) p.source += "every\t" + std::to_string(f.loops[loop].ii) + "\n";
            for (size_t j = k * kSheet; j < std::min(lines.size(), (k + 1) * kSheet); ++j) p.source += lines[j] + "\n";
            if (lines.empty()) p.source.clear(), p.why = "Every operation here takes no time of its own.";
            page.diagrams.push_back(std::move(p));
        }
        const size_t base = page.nodes.size();
        for (DiagramNode& n : nodes) {
            n.diagram = here;
            for (size_t k = 0; k < sheets; ++k)
                if (page.diagrams[here + k].source.find("\t" + n.id + "\t") != std::string::npos) n.diagram = here + k;
            page.nodes.push_back(std::move(n));
        }
        for (const Later& l : later) {
            const int in = draw(f, l.loop, static_cast<int>(here));
            page.nodes[base + l.node].into = in;
        }
        return static_cast<int>(here);
    }
};

}  // namespace

DiagramPage hls_schedule_page(const HlsSchedule& s, const std::string& file, u32 line) {
    Maker m{s, {}, {}};
    DiagramPage& p = m.page;
    // The functions no other calls first.
    std::vector<const HlsFunction*> order;
    std::map<const HlsFunction*, const HlsFunction*> caller;
    for (const HlsFunction& f : s.functions)
        for (const HlsOp& o : f.ops)
            if (const HlsFunction* const g = m.called(o); g && g != &f) caller.emplace(g, &f);
    for (const HlsFunction& f : s.functions)
        if (!caller.contains(&f)) order.push_back(&f);
    for (const HlsFunction& f : s.functions)
        if (caller.contains(&f)) order.push_back(&f);
    p.title = "HLS schedule" + (order.empty() ? "" : ": " + order.front()->name);
    p.heading = (order.empty() ? std::string() : order.front()->name + "  \xC2\xB7  ") + s.tool;
    for (const HlsFunction* f : order) m.part[f] = m.draw(*f, kHlsNone, -1);
    for (const auto& [g, by] : caller) p.diagrams[static_cast<size_t>(m.part[g])].up = m.part[by];
    for (const HlsFunction* f : order) {  // (a call goes into what it calls)
        for (u32 k = 0; k < f->ops.size(); ++k) {
            const HlsFunction* const g = m.called(f->ops[k]);
            if (!g || g == f) continue;
            const std::string id = "o" + std::to_string(k);
            for (DiagramNode& n : p.nodes)
                if (n.id == id && p.diagrams[n.diagram].name.starts_with(f->name) && (p.diagrams[n.diagram].name.size() == f->name.size() || p.diagrams[n.diagram].name[f->name.size()] == ',')) n.into = m.part[g];
        }
    }
    // Opened from a line of the source: its first operation chosen, or its loop.
    for (const bool loops : {false, true})
        for (size_t k = 0; k < p.nodes.size() && p.chosen < 0 && line; ++k)
            if (p.nodes[k].line == line && p.nodes[k].file == file && p.nodes[k].id.starts_with('l') == loops) p.chosen = static_cast<int>(k);

    const auto link = [](const std::string& name, const std::string& at, u32 l) { return l ? md_line_link(cell(name), at, l) : cell(name); };
    for (const HlsFunction* f : order) {
        p.details += "## " + f->name + "\n\n";
        if (!f->loops.empty()) {
            p.details += "| Loop | Cycles of a pass | II | Wanted | Passes | What keeps them apart |\n|---|---|---|---|---|---|\n";
            for (const HlsLoop& l : f->loops) {
                std::string why;
                for (const HlsLimit& w : l.limits) why += (why.empty() ? "" : "; ") + cell(w.text);
                p.details += "| " + link(l.name, l.file, l.line) + " | " + std::to_string(l.last - l.first + 1) + " | " + (l.pipelined && l.ii ? std::to_string(l.ii) : "") + " | " + (l.target ? std::to_string(l.target) : "") + " | " + cell(l.trip) + " | " + why + " |\n";
            }
            p.details += "\n";
        }
        p.details += "| Operation | Kind | Cycles | Line | Why no sooner |\n|---|---|---|---|---|\n";
        for (const HlsOp& o : f->ops)
            p.details += "| " + link(o.name, o.file, o.line) + " | " + cell(o.kind) + " | " + std::to_string(o.first + 1) + (o.last > o.first ? " to " + std::to_string(o.last + 1) : "") + " | " + cell(place_of(o.file, o.line, o.about)) + " | " + cell(o.why) + " |\n";
        p.details += "\n";
    }
    for (const std::string& n : s.notes) {
        p.details += n + "\n\n";
        if (!p.diagrams.empty()) p.diagrams.front().about += "\n" + n;
    }
    return std::move(m.page);
}

bool hls_schedule_source(std::string_view src) { return src.starts_with("hlsschedule\n"); }

bool hls_schedule_layout(std::string_view src, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo) {
    if (!style.font) return *err = "no font", false;
    const DiagramFont& font = *style.font;
    const DiagramPalette& pal = style.palette;
    struct Need {
        std::string id;
        bool carried = false;
    };
    struct Row {
        enum What : u8 { kLoop, kLimit, kOp } what = kOp;
        std::string id, name, place, words;
        int level = 0;
        u32 first = 0, last = 0, ii = 0;
        float a = 0, b = 1;
        char kind = 'o';
        bool strong = false;
        std::vector<Need> needs;
        std::vector<std::string> wrapped;
        float y = 0, h = 0;
    };
    std::vector<Row> rows;
    std::string lit;
    u32 from = 0, count = 1, every = 0;
    const auto num = [](const std::string& s) { return static_cast<u32>(std::strtoul(s.c_str(), nullptr, 10)); };
    for (size_t at = 0; at < src.size();) {
        const size_t nl = std::min(src.find('\n', at), src.size());
        const std::string_view l = src.substr(at, nl - at);
        at = nl + 1;
        if (l.starts_with("lit ")) {
            lit = std::string(l.substr(4));
            continue;
        }
        std::vector<std::string> c;
        for (size_t k = 0; k <= l.size();) {
            const size_t tab = std::min(l.find('\t', k), l.size());
            c.emplace_back(l.substr(k, tab - k));
            k = tab + 1;
        }
        Row r;
        if (c[0] == "cycles" && c.size() >= 3) {
            from = num(c[1]), count = std::clamp(num(c[2]), 1u, 100'000u);
            continue;
        } else if (c[0] == "every" && c.size() >= 2) {
            every = num(c[1]);
            continue;
        } else if (c[0] == "loop" && c.size() >= 10) {
            r.what = Row::kLoop, r.id = c[1], r.level = std::atoi(c[2].c_str()), r.first = num(c[3]), r.last = num(c[4]), r.ii = num(c[5]), r.strong = c[6] == "1", r.name = c[7], r.place = c[8], r.words = c[9];
        } else if (c[0] == "limit" && c.size() >= 4) {
            r.what = Row::kLimit, r.level = std::atoi(c[1].c_str()), r.strong = c[2] == "1", r.words = c[3];
        } else if (c[0] == "op" && c.size() >= 13) {
            r.id = c[1], r.level = std::atoi(c[2].c_str()), r.first = num(c[3]), r.last = num(c[4]), r.a = std::strtof(c[5].c_str(), nullptr), r.b = std::strtof(c[6].c_str(), nullptr), r.kind = c[7].empty() ? 'o' : c[7][0], r.strong = c[8] == "1";
            r.name = c[9], r.place = c[10], r.words = c[11];
            for (size_t k = 0; k < c[12].size();) {
                const size_t comma = std::min(c[12].find(',', k), c[12].size());
                std::string id = c[12].substr(k, comma - k);
                const bool carried = id.ends_with('~');
                if (carried) id.pop_back();
                r.needs.push_back({std::move(id), carried});
                k = comma + 1;
            }
        } else {
            continue;
        }
        rows.push_back(std::move(r));
    }
    if (rows.empty()) return *err = "no operations", false;

    const float size = style.size, small = size * 0.88f, u = style.unit(), pad = 8 * u, step = 14 * u;
    const float line = font.line(size) + 5 * u, up = (font.ascent(size) - font.descent(size)) / 2;
    const auto cut = [&](const std::string& s, float room, float at, bool bold = false) {
        if (font.width(s, at, bold) <= room) return s;
        std::string t = s;
        while (!t.empty() && font.width(t + "\xE2\x80\xA6", at, bold) > room) {
            do t.pop_back();
            while (!t.empty() && (static_cast<u8>(t.back()) & 0xC0) == 0x80);
            if (!t.empty() && static_cast<u8>(t.back()) >= 0xC0) t.pop_back();
        }
        return t + "\xE2\x80\xA6";
    };

    // The columns: names, places, the cycles, the words.
    float names = size * 6, places = 0;
    for (const Row& r : rows) {
        if (r.what == Row::kLimit) continue;
        names = std::max(names, static_cast<float>(r.level) * step + font.width(r.name, size, r.what == Row::kLoop) + pad);
        places = std::max(places, font.width(r.place, small));
    }
    names = std::min(names, size * 20), places = std::min(places, size * 16);
    const float left = names + pad + places + pad * 1.5f;
    const float col = std::clamp(size * 46 / static_cast<float>(count), size * 0.7f, size * 3.6f), wide = col * static_cast<float>(count);
    const float right = left + wide + pad * 1.5f, room = size * 36;
    const auto x_of = [&](u32 cycle, float part) { return left + (static_cast<float>(cycle >= from ? cycle - from : 0) + part) * col; };

    // Each row's place down the page; words that do not fit on one line, on more.
    const float head = font.line(small) + 6 * u;
    float y = head;
    for (Row& r : rows) {
        r.y = y;
        r.wrapped = diagram_wrap({r.words}, room, small, font);
        r.h = std::max(line, font.line(small) * static_cast<float>(r.wrapped.size()) + 5 * u);
        y += r.h;
    }
    const float bottom = y;

    // Every other cycle shaded, and their numbers.
    const u32 each = std::max(1u, static_cast<u32>(std::ceil((font.width(std::to_string(from + count), small) + 4 * u) / col)));
    for (u32 k = 0; k < count; ++k) {
        if (style.stop.stop_requested()) return *err = "stopped", false;
        if (k % 2 == 0) {
            RasterPath band;
            band.rect(x_of(from + k, 0), head - 2 * u, col, bottom - head + 2 * u);
            out->shape(std::move(band), pal.tone(kMdMuted, 0.07f));
        }
        if (k % each == 0) out->text(std::to_string(from + k + 1), x_of(from + k, 0) + (each == 1 ? col / 2 : 2 * u), font.ascent(small), small, pal.of(kMdMuted), font, each == 1 ? 1 : 0);
    }
    out->text("cycle", left - pad, font.ascent(small), small, pal.of(kMdMuted), font, 2);

    // Where a loop's next passes start.
    const auto passes = [&](u32 first, u32 last, u32 ii, float y0, float y1) {
        for (u32 c = first + ii; ii && c <= last; c += ii) {
            RasterPath p;
            p.move_to(x_of(c, 0), y0), p.line_to(x_of(c, 0), y1);
            out->shape(std::move(p), {}, pal.of(kMdAccent, 0.55f), 1.2f * u, {4 * u, 4 * u});
        }
    };
    if (every) passes(from, from + count - 1, every, head, bottom);

    // The loops' boxes, under their rows.
    for (size_t k = 0; k < rows.size(); ++k) {
        const Row& r = rows[k];
        if (r.what != Row::kLoop) continue;
        size_t end = k + 1;
        while (end < rows.size() && (rows[end].level > r.level || (rows[end].what == Row::kLimit && rows[end].level == r.level))) ++end;
        const float y0 = r.y + u, y1 = rows[end - 1].y + rows[end - 1].h - 2 * u, x0 = x_of(r.first, 0), x1 = x_of(r.last, 1);
        RasterPath box;
        box.rect(x0, y0, x1 - x0, y1 - y0, 4 * u);
        out->shape(std::move(box), pal.of(r.strong ? kMdError : kMdAccent, 0.09f), pal.of(r.strong ? kMdError : kMdAccent, 0.7f), 1.2f * u);
        passes(r.first, r.last, r.ii, y0, y1);
    }

    std::map<std::string, const Row*, std::less<>> by_id;
    for (const Row& r : rows)
        if (!r.id.empty()) by_id.emplace(r.id, &r);
    const Row* chosen = nullptr;
    if (const auto it = by_id.find(lit); it != by_id.end()) chosen = it->second;
    const auto bar = [&](const Row& r, float* x0, float* x1) {
        *x0 = x_of(r.first, r.a), *x1 = x_of(r.last, r.b);
        if (*x1 < *x0 + 4 * u) *x1 = *x0 + 4 * u;
    };
    const auto ink_of = [](char kind) { return static_cast<u8>(kind == 'r' ? kMdAnsiBlue : kind == 'w' ? kMdAnsiMagenta : kind == 'c' ? kMdAnsiYellow : kMdAnsiGreen); };
    for (const Row& r : rows) {
        if (style.stop.stop_requested()) return *err = "stopped", false;
        const float mid = r.y + line / 2 - u;
        const bool on = &r == chosen;
        if (r.what != Row::kLimit) {
            const float x = static_cast<float>(r.level) * step;
            const bool loop = r.what == Row::kLoop;
            out->text(cut(r.name, names - x, size, loop), x, mid + up, size, pal.of(on ? kMdAccent : kMdText), font, 0, loop);
            out->text(cut(r.place, places, small), left - 1.5f * pad, mid + up, small, pal.of(kMdMuted), font, 2);
            if (geo) geo->boxes.push_back({"node", r.id, 0, r.y, left + wide, line - 2 * u});
        }
        if (r.what == Row::kOp) {
            float x0 = 0, x1 = 0;
            bar(r, &x0, &x1);
            RasterPath p;
            p.rect(x0, mid - line * 0.3f, x1 - x0, line * 0.6f, 3 * u);
            out->shape(std::move(p), pal.of(on ? static_cast<u8>(kMdAccent) : ink_of(r.kind), on ? 1 : 0.85f));
        }
        const u8 ink = r.what == Row::kLoop ? kMdText : r.strong ? (r.what == Row::kLimit ? kMdError : kMdAnsiYellow) : kMdMuted;
        float ty = r.y + (line - font.line(small)) / 2 - u + font.ascent(small);
        for (const std::string& w : r.wrapped) {
            out->text(w, right, ty, small, pal.of(ink), font);
            ty += font.line(small);
        }
    }

    // What the chosen one needs, each by a line from its end; of the pass before, dashed.
    if (chosen && chosen->what == Row::kOp) {
        float to0 = 0, to1 = 0;
        bar(*chosen, &to0, &to1);
        for (const Need& n : chosen->needs) {
            const auto it = by_id.find(n.id);
            if (it == by_id.end() || it->second == chosen) continue;
            const Row& a = *it->second;
            float x0 = 0, x1 = 0;
            bar(a, &x0, &x1);
            const bool below = a.y < chosen->y;
            const float y0 = a.y + line / 2 - u + (below ? 1.0f : -1.0f) * line * 0.3f, y1 = chosen->y + line / 2 - u - (below ? 1.0f : -1.0f) * line * 0.3f, x = to0 + 2 * u;
            RasterPath p;
            p.move_to(x1 - 2 * u, y0), p.line_to(x1 - 2 * u, below ? y1 - 4 * u : y1 + 4 * u), p.line_to(x, below ? y1 - 4 * u : y1 + 4 * u), p.line_to(x, y1);
            out->shape(std::move(p), {}, pal.of(kMdAccent), 1.6f * u, n.carried ? std::vector<float>{4 * u, 3 * u} : std::vector<float>{});
        }
    }
    float most = right;
    for (const Row& r : rows)
        for (const std::string& w : r.wrapped) most = std::max(most, right + font.width(w, small));
    out->w = most + 2 * u, out->h = bottom;
    return true;
}

}  // namespace blit
