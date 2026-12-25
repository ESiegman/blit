#include "diagramtab.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "chart.hpp"
#include "diagramlang.hpp"
#include "mdparse.hpp"
#include "strutil.hpp"
#include "sysblocks.hpp"

namespace blit {

namespace {

// Every shape and line of text moved by (dx, dy).
void shift(Drawing* d, float dx, float dy) {
    for (DiagramItem& it : d->items) {
        if (it.kind == DiagramItem::kText) {
            it.x += dx, it.y += dy;
            continue;
        }
        for (size_t i = 0; i + 1 < it.path.pts.size(); i += 2) it.path.pts[i] += dx, it.path.pts[i + 1] += dy;
    }
}

// The kinds a node can be lit in: those with style lines, and the canvas's.
bool styled(std::string_view source) {
    if (sys_is_source(source)) return true;
    for (const std::string& s : diagram_statements(source, true)) {
        const std::string first = str_lower(diagram_trim(s));
        return first.starts_with("graph") || first.starts_with("flowchart") || first.starts_with("statediagram") || first.starts_with("classdiagram");
    }
    return false;
}

// A part's plots, one under the other, each a chart in the size of its words.
bool plots_draw(const std::vector<DiagramPlot>& plots, const DiagramStyle& st, Drawing* out, std::string* err) {
    const float w = st.size * 64, h = st.size * 24, gap = st.size * 1.5f;
    for (const DiagramPlot& p : plots) {
        Chart c;
        c.title = p.title, c.x.title = p.x, c.y.title = p.y;
        for (const DiagramPlot::Line& l : p.lines) c.series.push_back({l.name, l.step ? ChartSeries::kStep : ChartSeries::kLine, l.x, l.y});
        double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
        bool any = false;
        for (const DiagramPlot::Line& l : p.lines)
            for (size_t i = 0; i < std::min(l.x.size(), l.y.size()); ++i) {
                if (!std::isfinite(l.x[i]) || !std::isfinite(l.y[i])) continue;
                x0 = any ? std::min(x0, l.x[i]) : l.x[i], x1 = any ? std::max(x1, l.x[i]) : l.x[i];
                y0 = any ? std::min(y0, l.y[i]) : l.y[i], y1 = any ? std::max(y1, l.y[i]) : l.y[i];
                any = true;
            }
        for (const DiagramPlot::Rule& r : p.rules)
            if (!r.upright) y0 = std::min(y0, r.at), y1 = std::max(y1, r.at);
        if (y1 <= y0) y0 -= 1, y1 += 1;
        if (x1 > x0) c.x.lo = x0, c.x.hi = x1;
        const double room = (y1 - y0) * 0.06;
        c.y.lo = y0 - room, c.y.hi = y1 + room;
        for (const DiagramPlot::Rule& r : p.rules)
            if (!r.name.empty() && (r.upright || r.at >= y1)) c.y.hi = y1 + 3 * room;  // (its name is written over it, or at its top)
        for (const DiagramPlot::Rule& r : p.rules)
            c.rules.push_back(r.upright ? ChartRule{r.at, c.y.lo, r.at, c.y.hi, r.name, kMdError, true, 0.9f} : ChartRule{x0, r.at, x1, r.at, r.name, kMdMuted, true, 1});
        Drawing one;
        ChartFrame frame;
        std::string why;
        if (!chart_layout(c, st, w, h, &one, &frame, &why)) {
            *err = p.title + ": " + why;
            continue;
        }
        const float y = out->h > 0 ? out->h + gap : 0;
        shift(&one, 0, y);
        for (DiagramItem& it : one.items) out->items.push_back(std::move(it));
        out->w = std::max(out->w, w), out->h = y + h;
    }
    return out->h > 0;
}

}  // namespace

void diagram_opaque(RasterImage& img, const DiagramPalette& pal) {
    std::vector<u8>& px = img.pixels();
    const float bg[3] = {pal.bg[0] * 255, pal.bg[1] * 255, pal.bg[2] * 255};
    for (size_t k = 0; k + 3 < px.size(); k += 4) {
        const float a = px[k + 3] / 255.f;
        for (int c = 0; c < 3; ++c) px[k + static_cast<size_t>(c)] = static_cast<u8>(std::min(255.f, px[k + static_cast<size_t>(c)] + bg[c] * (1 - a)));
        px[k + 3] = 255;
    }
}

std::string diagram_hex(DiagramColour c) {
    auto byte = [](float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    char b[16];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", byte(c.r), byte(c.g), byte(c.b));
    return b;
}

std::string diagram_lit(std::string_view source, const std::string& id, const std::string& fill, const std::string& stroke) {
    std::string s(source);
    if (!id.empty() && (memmap_source(source) || hls_schedule_source(source))) return s + "\nlit " + id + "\n";  // (in the accent, as these colours are)
    if (id.empty() || !styled(source)) return s;
    if (!s.empty() && s.back() != '\n') s += '\n';
    if (sys_is_source(source)) return s + "%%chosen " + id + "\n";
    return s + "    style " + id + " fill:" + fill + ",stroke:" + stroke + ",stroke-width:3px\n";
}

bool diagram_tab_draw(const DiagramPage& page, size_t part, int chosen, const DiagramStyle& st, Drawing* out, std::vector<DiagramPlaced>* placed, std::string* err,
                      DiagramGeometry* geo_out) {
    *out = {};
    if (placed) placed->clear();
    const DiagramFont& font = *st.font;
    const float size = st.size, margin = size * 1.5f;
    const DiagramPart* p = part < page.diagrams.size() ? &page.diagrams[part] : nullptr;

    // The diagram first (its width says how wide the words above it may be).
    Drawing chart;
    DiagramGeometry geo;
    std::string why;
    bool drawn = false;
    if (!p) {
        why = "No diagram";
    } else if (p->plots) {
        drawn = plots_draw(*p->plots, st, &chart, &why);
        if (!drawn && why.empty()) why = "Nothing to draw";
    } else if (p->source.empty()) {
        why = p->why.empty() ? std::string("Nothing to draw") : p->why;
    } else {
        std::string source = p->source;
        if (chosen >= 0 && static_cast<size_t>(chosen) < page.nodes.size() && page.nodes[static_cast<size_t>(chosen)].diagram == part)
            source = diagram_lit(source, page.nodes[static_cast<size_t>(chosen)].id, diagram_hex(st.palette.tone(kMdAccent, 0.3f)), diagram_hex(st.palette.of(kMdAccent)));
        std::string e;
        // (a Gantt chart fills the room it is given: a tab's has no end)
        DiagramStyle fit = st;
        if (str_lower(diagram_trim(source.substr(0, source.find('\n')))).starts_with("gantt") || source.find("\ngantt") != std::string::npos) fit.room = std::min(st.room, size * 80);
        const u8 made = diagram_make(source, fit, &chart, &e, &geo);
        if (geo_out) *geo_out = geo;
        if (made == kDiagramDrawn) drawn = true;
        else why = made == kDiagramError ? "The diagram has a mistake: " + diagram_mistake(p->source, p->lines, e) : e.empty() ? std::string("Not a kind of diagram blit draws") : e;
    }

    // Above it: the heading, the line on what it shows, the part's name.
    const float room = std::clamp(drawn ? chart.w : 0.0f, size * 40, size * 64);  // (the words as wide as the chart, but a line one reads at a glance)
    float y = margin;
    float wide = 0;
    auto line = [&](const std::string& text, float at, u8 ink, bool bold) {
        out->text(text, margin, y + font.ascent(at), at, st.palette.of(ink), font, 0, bold);
        wide = std::max(wide, font.width(text, at, bold));
        y += font.line(at);
    };
    auto para = [&](const std::string& text, float at, u8 ink, bool bold) {
        if (text.empty()) return;
        std::vector<std::string> lines;
        for (size_t from = 0; from <= text.size();) {
            const size_t nl = std::min(text.find('\n', from), text.size());
            lines.push_back(text.substr(from, nl - from));
            from = nl + 1;
        }
        for (const std::string& l : diagram_wrap(lines, room, at, font)) line(l, at, ink, bold);
        y += at * 0.5f;
    };
    para(page.heading, size * 1.6f, kMdText, true);
    if (!page.heading.empty()) y += size * 0.3f;
    if (p && page.diagrams.size() > 1)
        para(p->name + "  (" + std::to_string(part + 1) + " of " + std::to_string(page.diagrams.size()) + ")", size * 1.15f, kMdText, true);
    if (p) para(p->about, size, kMdMuted, false);
    if (y > margin) y += size * 1.2f;

    if (!drawn) {
        para(why, size, p && p->source.empty() ? kMdMuted : kMdError, false);
        out->w = std::max(wide, size * 10) + 2 * margin, out->h = y + margin;
        if (err) *err = why;
        return false;
    }
    if (geo_out) geo_out->off_x = margin, geo_out->off_y = y;
    shift(&chart, margin, y);
    for (DiagramItem& it : chart.items) out->items.push_back(std::move(it));
    out->w = std::max(wide, chart.w) + 2 * margin, out->h = y + chart.h + margin;

    // A stepped diagram's numbers, each on its arrow near where it leaves.
    for (const DiagramPage::Badge& b : page.badges) {
        if (b.diagram != part) continue;
        size_t nth = b.nth;
        for (const DiagramGeometry::Line& l : geo.lines) {
            if (l.from != b.from || l.to != b.to || l.pts.empty() || nth--) continue;
            const float r = size * 0.72f, far = r * 1.5f;
            RasterPoint at = l.pts.front();
            float gone = 0;
            for (size_t k = 1; k < l.pts.size() && gone < far; ++k) {
                const RasterPoint a = l.pts[k - 1], c = l.pts[k];
                const float len = std::sqrt((c.x - a.x) * (c.x - a.x) + (c.y - a.y) * (c.y - a.y));
                const float t = len > 0 ? std::min(1.0f, (far - gone) / len) : 1.0f;
                at = {a.x + (c.x - a.x) * t, a.y + (c.y - a.y) * t};
                gone += len;
            }
            RasterPath disc;
            disc.ellipse(at.x + margin, at.y + y, r, r);
            const DiagramColour fill = st.palette.of(kMdAccent);
            out->shape(std::move(disc), fill, {st.palette.bg[0], st.palette.bg[1], st.palette.bg[2], 1}, size * 0.12f);
            out->text(b.text, at.x + margin, at.y + y + font.ascent(size * 0.95f) * 0.36f, size * 0.95f, diagram_ink_on(fill), font, 1, true);
            break;
        }
    }

    // A chosen part of a kind with no style lines (a timing diagram's row, a sequence diagram's arrow): outlined.
    if (chosen >= 0 && static_cast<size_t>(chosen) < page.nodes.size() && !styled(p->source))
        for (const DiagramGeometry::Box& b : geo.boxes)
            if (page.nodes[static_cast<size_t>(chosen)].diagram == part && (b.kind == "node" || b.kind == "call") && b.name == page.nodes[static_cast<size_t>(chosen)].id) {
                RasterPath box;
                box.rect(b.x + margin, b.y + y, b.w, b.h, size * 0.25f);
                out->shape(std::move(box), {}, st.palette.of(kMdAccent), size * 0.12f);
                break;
            }

    if (placed) {
        for (size_t k = 0; k < page.nodes.size(); ++k) {
            const DiagramNode& n = page.nodes[k];
            if (n.diagram != part) continue;
            for (const DiagramGeometry::Box& b : geo.boxes)
                if ((b.kind == "node" || b.kind == "port" || b.kind == "wire" || b.kind == "call") && b.name == n.id) {
                    placed->push_back({static_cast<int>(k), b.x + margin, b.y + y, b.w, b.h});
                    break;
                }
        }
        std::ranges::stable_sort(*placed, [](const DiagramPlaced& a, const DiagramPlaced& b) {
            const float ay = std::round(a.y), by = std::round(b.y);
            return ay != by ? ay < by : a.x < b.x;
        });
    }
    return true;
}

int diagram_tab_step(const std::vector<DiagramPlaced>& placed, int chosen, int by) {
    if (placed.empty()) return -1;
    const int n = static_cast<int>(placed.size());
    int at = -1;
    for (int k = 0; k < n; ++k)
        if (placed[static_cast<size_t>(k)].node == chosen) at = k;
    if (at < 0) return placed[by >= 0 ? 0 : static_cast<size_t>(n - 1)].node;
    return placed[static_cast<size_t>(((at + by) % n + n) % n)].node;
}

int diagram_tab_at(const std::vector<DiagramPlaced>& placed, float x, float y) {
    int best = -1;  // (the smallest there: a port in its block)
    float least = 0;
    for (const DiagramPlaced& p : placed)
        if (x >= p.x && x <= p.x + p.w && y >= p.y && y <= p.y + p.h && (best < 0 || p.w * p.h < least)) best = p.node, least = p.w * p.h;
    return best;
}


namespace {

// A line of Markdown as it reads: links' text, no backticks or **, escapes
// taken out (`link`, if given: the first link's address).
std::string md_plain(std::string_view l, std::string* link = nullptr) {
    std::string out;
    for (size_t i = 0; i < l.size(); ++i) {
        const char c = l[i];
        if (c == '\\' && i + 1 < l.size()) {
            out += l[++i];
        } else if (c == '`') {
        } else if (c == '*' && i + 1 < l.size() && l[i + 1] == '*') {
            ++i;
        } else if (c == '[') {  // [text](url): its text
            const size_t close = l.find("](", i);
            size_t end = close == std::string_view::npos ? close : close + 2;
            for (int open = 1; end < l.size(); ++end)  // (a path may have brackets of its own)
                if (l[end] == '(') ++open;
                else if (l[end] == ')' && --open == 0) break;
            if (end >= l.size()) end = std::string_view::npos;
            if (end == std::string_view::npos) {
                out += c;
                continue;
            }
            out += md_plain(l.substr(i + 1, close - i - 1));
            if (link && link->empty()) *link = std::string(md_address(l.substr(close + 2, end - close - 2)));
            i = end;
        } else if (c == '<' && (l.substr(i, 4) == "<br>" || l.substr(i, 5) == "<br/>")) {
            out += ' ';
            i += l[i + 3] == '>' ? 3 : 4;
        } else {
            out += c;
        }
    }
    return out;
}

// A table's row, its cells (split at | not escaped), each as it reads.
std::vector<std::string> md_cells(std::string_view row, std::string* link) {
    std::vector<std::string> cells;
    size_t from = row.starts_with('|') ? 1 : 0;
    for (size_t i = from; i <= row.size(); ++i) {
        if (i < row.size() && row[i] == '\\') {
            ++i;
            continue;
        }
        if (i == row.size() || row[i] == '|') {
            std::string_view c = row.substr(from, i - from);
            while (!c.empty() && c.front() == ' ') c.remove_prefix(1);
            while (!c.empty() && c.back() == ' ') c.remove_suffix(1);
            if (i < row.size() || !c.empty()) cells.push_back(md_plain(c, link));
            from = i + 1;
        }
    }
    return cells;
}

size_t cells_of(const std::string& t) { return static_cast<size_t>(std::count_if(t.begin(), t.end(), [](char b) { return (b & 0xC0) != 0x80; })); }

bool md_rule_row(std::string_view l) { return l.find("---") != std::string_view::npos && l.find_first_not_of("|-: ") == std::string_view::npos; }

}  // namespace

DiagramText diagram_tables(std::string_view md) {
    DiagramText out;
    auto put = [&](const std::string& t, u8 style, std::string link = {}) {
        if (out.style.empty() || out.style.back() != style) out.off.push_back(static_cast<u32>(out.text.size())), out.style.push_back(style);
        out.text += t;
        out.links.push_back(std::move(link));  // (a line each)
    };
    std::vector<std::string_view> lines;
    for (size_t at = 0; at <= md.size();) {
        const size_t nl = md.find('\n', at);
        lines.push_back(md.substr(at, nl == std::string_view::npos ? md.size() - at : nl - at));
        if (nl == std::string_view::npos) break;
        at = nl + 1;
    }
    while (!lines.empty() && lines.back().empty()) lines.pop_back();
    for (size_t i = 0; i < lines.size();) {
        const std::string_view l = lines[i];
        if (l.starts_with('|')) {  // a table: its rows, padded to line up
            std::vector<std::vector<std::string>> rows;
            std::vector<std::string> row_links;
            bool header = false;
            for (; i < lines.size() && lines[i].starts_with('|'); ++i) {
                if (md_rule_row(lines[i])) {
                    header = rows.size() == 1;
                    continue;
                }
                std::string link;
                rows.push_back(md_cells(lines[i], &link));
                row_links.push_back(std::move(link));
            }
            std::vector<size_t> width;
            for (const auto& r : rows)
                for (size_t c = 0; c < r.size(); ++c) {
                    if (width.size() <= c) width.push_back(0);
                    width[c] = std::max(width[c], cells_of(r[c]));
                }
            for (size_t r = 0; r < rows.size(); ++r) {
                std::string t;
                for (size_t c = 0; c < rows[r].size(); ++c) {
                    t += rows[r][c];
                    if (c + 1 < rows[r].size()) t += std::string(width[c] - cells_of(rows[r][c]) + 3, ' ');
                }
                put(t + "\n", header && r == 0 ? 3 : 0, row_links[r]);
                if (header && r == 0) {
                    std::string rule;
                    for (size_t c = 0; c < width.size(); ++c) {
                        for (size_t k = 0; k < width[c]; ++k) rule += "\xE2\x94\x80";  // ─
                        if (c + 1 < width.size()) rule += "   ";
                    }
                    put(rule + "\n", 4);
                }
            }
            continue;
        }
        size_t hashes = 0;
        while (hashes < l.size() && l[hashes] == '#') ++hashes;
        std::string link;
        if (hashes > 0 && hashes < l.size() && l[hashes] == ' ') put(md_plain(l.substr(hashes + 1)) + "\n", 3);
        else {
            const std::string plain = md_plain(l, &link);  // (before link is passed on: an argument's order is the compiler's)
            put(plain + "\n", 0, link);
        }
        ++i;
    }
    return out;
}

}  // namespace blit
