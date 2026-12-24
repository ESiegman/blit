#include "memchart.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "diagram.hpp"
#include "json.hpp"
#include "markdown.hpp"

namespace blit {

namespace {

// A category's ink (the README's: read, write, atomic, neutral on arrows and
// metrics; util, hit, stall, bw on metrics).
u8 ink_of(std::string_view category) {
    if (category == "read") return kMdAnsiBlue;
    if (category == "write") return kMdAnsiYellow;
    if (category == "atomic") return kMdAnsiMagenta;
    if (category == "hit") return kMdAnsiGreen;
    if (category == "util") return kMdAnsiBlue;
    if (category == "stall") return kMdError;
    if (category == "bw") return kMdAnsiCyan;
    return kMdMuted;
}

MemMetric metric_of(json::Value v) {
    return {std::string(v["metric_id"].str()), std::string(v["title"].str()), std::string(v["category"].str()), v["bar"].boolean()};
}

// One laying out of the chart at text size s: measured (out null), or drawn.
struct Lay {
    const MemLayout& l;
    const std::unordered_map<std::string, MemValue>& vals;
    const DiagramFont& font;
    const DiagramPalette& pal;
    i32 chosen = -1;
    float s = 13, small = 11, L = 18, pad = 8, gap = 10;
    std::vector<MemBox> box;      // (each block's)
    std::vector<float> minh;      // (each block's least height: its own, and room for its arrows)
    std::map<std::string, u32> by_id;

    explicit Lay(const MemLayout& lay, const std::unordered_map<std::string, MemValue>& v, const DiagramFont& f, const DiagramPalette& p, float size)
        : l(lay), vals(v), font(f), pal(p), s(size) {
        small = s * 0.9f, L = s * 1.5f, pad = s * 0.6f, gap = s * 0.8f;
        for (u32 i = 0; i < l.blocks.size(); ++i) by_id[l.blocks[i].id] = i;
        box.assign(l.blocks.size(), {});
        minh.assign(l.blocks.size(), 0);
    }

    MemValue value(const std::string& id) const {
        const auto it = vals.find(id);
        return it == vals.end() || it->second.text.empty() ? MemValue{"\xE2\x80\x94", -1} : it->second;
    }
    float metric_w(const MemMetric& m) const { return font.width(m.title, small) + s * 0.8f + font.width(value(m.metric_id).text, small); }
    float metric_h(const MemMetric& m) const { return L + (m.bar ? L * 0.45f : 0); }
    float arrow_label_w(const MemArrow& a) const {
        const std::string v = value(a.m.metric_id).text;
        return a.stacked ? std::max(font.width(a.m.title, small), font.width(v, small)) : font.width(a.m.title + ": ", small) + font.width(v, small);
    }
    float arrow_h(const MemArrow& a) const { return a.stacked ? L * 2.3f : L * 1.3f; }
    i32 col_of(const std::string& id) const {
        const auto it = by_id.find(id);
        return it == by_id.end() ? -1 : l.blocks[it->second].column;
    }
    bool in_grid(u32 b) const { return l.blocks[b].row == 0; }

    // A block's own size (its title, metrics and the blocks inside it).
    MemBox natural(u32 b) const {
        const MemBlock& k = l.blocks[b];
        float w = font.width(k.title, small, true), h = L + pad * 0.5f;
        for (const MemMetric& m : k.content) w = std::max(w, metric_w(m)), h += metric_h(m);
        if (!k.children.empty()) {
            h += gap * 0.5f;
            for (const u32 c : k.children) {
                const MemBox n = natural(c);
                w = std::max(w, n.w), h += std::max(n.h, minh[c]) + gap * 0.5f;
            }
        }
        return {0, 0, w + 2 * pad, h + pad * 0.5f};
    }

    // The arrows between two blocks in the grid, top to bottom, with their groups' headings.
    float run_h(const std::vector<u32>& run) const {
        float h = 0;
        std::string group;
        for (const u32 a : run) {
            if (!l.arrows[a].group.empty() && l.arrows[a].group != group) h += L * 0.9f;
            group = l.arrows[a].group;
            h += arrow_h(l.arrows[a]);
        }
        return h;
    }

    float lay(Drawing* out, std::vector<MemBox>* hits) {
        const int ncol = [&] {
            int n = 0;
            for (const MemBlock& k : l.blocks) n = std::max(n, k.column + 1);
            return n;
        }();
        // The runs of arrows between pairs of blocks in the grid, and up and down.
        std::map<std::pair<u32, u32>, std::vector<u32>> runs;
        std::vector<u32> verticals;
        for (u32 a = 0; a < l.arrows.size(); ++a) {
            const auto f = by_id.find(l.arrows[a].from), t = by_id.find(l.arrows[a].to);
            if (f == by_id.end() || t == by_id.end()) continue;
            if (!in_grid(f->second) || !in_grid(t->second)) {
                verticals.push_back(a);
                continue;
            }
            runs[{std::min(f->second, t->second), std::max(f->second, t->second)}].push_back(a);
        }
        // A block as tall as its arrows need (each run below its title).
        for (const auto& [pair, run] : runs) {
            const float need = L + run_h(run) + pad;
            minh[pair.first] = std::max(minh[pair.first], need);
            minh[pair.second] = std::max(minh[pair.second], need);
        }
        // The columns: as wide as their widest block; the gutters as their arrows' words.
        std::vector<float> colw(static_cast<size_t>(ncol), s * 6), gut(static_cast<size_t>(std::max(ncol - 1, 0)), s * 4);
        for (u32 b = 0; b < l.blocks.size(); ++b)
            if (l.blocks[b].parent.empty()) colw[static_cast<size_t>(l.blocks[b].column)] = std::max(colw[static_cast<size_t>(l.blocks[b].column)], natural(b).w);
        for (const auto& [pair, run] : runs) {
            const int c = std::min(l.blocks[pair.first].column, l.blocks[pair.second].column);
            if (c < 0 || c >= ncol - 1) continue;
            for (const u32 a : run) gut[static_cast<size_t>(c)] = std::max(gut[static_cast<size_t>(c)], arrow_label_w(l.arrows[a]) + 2 * pad + s);
        }
        std::vector<float> colx(static_cast<size_t>(ncol));
        float x = pad;
        for (int c = 0; c < ncol; ++c) {
            colx[static_cast<size_t>(c)] = x;
            x += colw[static_cast<size_t>(c)] + (c + 1 < ncol ? gut[static_cast<size_t>(c)] : 0);
        }
        const float width = x + pad;
        // Each column's stack, as tall as the tallest.
        std::vector<std::vector<u32>> stack(static_cast<size_t>(ncol));
        i32 above = -1, below = -1;
        for (u32 b = 0; b < l.blocks.size(); ++b) {
            const MemBlock& k = l.blocks[b];
            if (!k.parent.empty()) continue;
            if (k.row < 0) above = static_cast<i32>(b);
            else if (k.row > 0) below = static_cast<i32>(b);
            else stack[static_cast<size_t>(k.column)].push_back(b);
        }
        float grid_h = 0;
        for (auto& st : stack) {
            std::ranges::sort(st, [&](u32 a, u32 b) { return l.blocks[a].order < l.blocks[b].order; });
            float h = 0;
            for (const u32 b : st) h += std::max(natural(b).h, minh[b]);
            h += gap * static_cast<float>(st.empty() ? 0 : st.size() - 1);
            grid_h = std::max(grid_h, h);
        }
        const float vgap = L * 2.4f;  // (room for an arrow up or down and its words)
        float y = pad;
        const float above_h = L + pad;
        if (above >= 0) y += above_h + vgap;
        const float scope_y = y;
        y += L + gap * 0.5f;
        const float grid_y = y;
        for (int c = 0; c < ncol; ++c) {
            const auto& st = stack[static_cast<size_t>(c)];
            float used = 0;
            for (const u32 b : st) used += std::max(natural(b).h, minh[b]);
            const float g = st.size() > 1 ? (grid_h - used) / static_cast<float>(st.size() - 1) : 0;
            float yy = grid_y;
            for (const u32 b : st) {
                const float h = st.size() == 1 ? grid_h : std::max(natural(b).h, minh[b]);
                box[b] = {colx[static_cast<size_t>(c)], yy, colw[static_cast<size_t>(c)], h};
                yy += h + g;
            }
        }
        y = grid_y + grid_h;
        if (above >= 0) box[static_cast<size_t>(above)] = {colx[static_cast<size_t>(l.blocks[static_cast<size_t>(above)].column)], pad, colw[static_cast<size_t>(l.blocks[static_cast<size_t>(above)].column)], above_h};
        if (below >= 0) {
            box[static_cast<size_t>(below)] = {colx[static_cast<size_t>(l.blocks[static_cast<size_t>(below)].column)], y + vgap, colw[static_cast<size_t>(l.blocks[static_cast<size_t>(below)].column)], above_h};
            y += vgap + above_h;
        }
        const float height = y + pad;
        // The blocks inside blocks, under their parents' titles.
        std::vector<u32> todo;
        for (u32 b = 0; b < l.blocks.size(); ++b)
            if (l.blocks[b].parent.empty()) todo.push_back(b);
        while (!todo.empty()) {
            const u32 b = todo.back();
            todo.pop_back();
            const MemBlock& k = l.blocks[b];
            float yy = box[b].y + L + pad * 0.5f;
            for (const MemMetric& m : k.content) yy += metric_h(m);
            if (!k.children.empty()) yy += gap * 0.5f;
            for (const u32 c : k.children) {
                const float h = std::max(natural(c).h, minh[c]);
                box[c] = {box[b].x + pad, yy, box[b].w - 2 * pad, h};
                yy += h + gap * 0.5f;
                todo.push_back(c);
            }
        }
        if (!out) return width;

        // Drawn.
        out->w = width, out->h = height;
        hits->assign(l.items.size(), {});
        const DiagramColour text = pal.of(kMdText), muted = pal.of(kMdMuted), border = pal.of(kMdBorder);
        const DiagramColour lit = pal.tone(kMdAccent, 0.3f);
        std::map<std::pair<u32, i32>, u32> item_of;  // ((block or arrow, metric) to its item)
        for (u32 i = 0; i < l.items.size(); ++i) item_of[{l.items[i].at, l.items[i].metric}] = i;
        auto lit_box = [&](u32 item, MemBox b) {
            (*hits)[item] = b;
            if (static_cast<i32>(item) != chosen) return;
            RasterPath p;
            p.rect(b.x, b.y, b.w, b.h, s * 0.25f);
            out->shape(std::move(p), lit);
        };
        // Where the arrows up and down are (the scope bar's words kept clear of them).
        std::vector<float> uprights;
        for (const u32 ai : verticals) {
            const MemBox& F = box[by_id.at(l.arrows[ai].from)];
            uprights.push_back(F.x + F.w * 0.18f);
        }
        // The scope bar: "GPU" over the columns before the split, the other after.
        {
            i32 split = ncol;
            if (const auto it = by_id.find(l.split); it != by_id.end()) split = l.blocks[it->second].column;
            auto seg = [&](float x0, float x1, const std::string& name) {
                if (x1 <= x0) return;
                const float my = scope_y + L * 0.5f;
                RasterPath p;
                p.move_to(x0, my), p.line_to(x1, my);
                p.move_to(x0, my - L * 0.25f), p.line_to(x0, my + L * 0.25f);
                p.move_to(x1, my - L * 0.25f), p.line_to(x1, my + L * 0.25f);
                out->shape(std::move(p), {}, muted, 1);
                const float tw = font.width(name, small);
                float cx = (x0 + x1) / 2;
                for (const float ux : uprights)  // (an arrow through the word: the word beside it, inside the segment)
                    if (std::fabs(ux - cx) < tw / 2 + s * 0.6f) cx = ux + tw / 2 + s * 0.8f + tw / 2 <= x1 ? ux + s * 0.8f + tw / 2 : ux - s * 0.8f - tw / 2;
                RasterPath bg;
                bg.rect(cx - tw / 2 - s * 0.4f, my - L * 0.4f, tw + s * 0.8f, L * 0.8f);
                out->shape(std::move(bg), DiagramColour{pal.bg[0], pal.bg[1], pal.bg[2], 1});
                out->text(name, cx, my + small * 0.35f, small, muted, font, 1);
            };
            const float mid = split > 0 && split < ncol ? colx[static_cast<size_t>(split)] - gut[static_cast<size_t>(split - 1)] / 2 : width - pad;
            seg(pad, mid - s * 0.3f, l.scope_a);
            if (split < ncol) seg(mid + s * 0.3f, width - pad, l.scope_b);
        }
        // The blocks: a panel boxed, a list on a tone; title, metrics, bars.
        for (u32 b = 0; b < l.blocks.size(); ++b) {
            const MemBlock& k = l.blocks[b];
            const MemBox& r = box[b];
            if (r.w <= 0) continue;
            RasterPath p;
            p.rect(r.x, r.y, r.w, r.h, s * 0.4f);
            if (k.style == "list") out->shape(std::move(p), pal.tone(kMdBorder, 0.1f));
            else out->shape(std::move(p), pal.tone(kMdBorder, 0.05f), border, 1);
            out->text(k.title, r.x + pad, r.y + L * 0.75f, small, text, font, 0, true);
            float yy = r.y + L + pad * 0.5f;
            for (size_t m = 0; m < k.content.size(); ++m) {
                const MemMetric& mt = k.content[m];
                const MemValue v = value(mt.metric_id);
                const auto it = item_of.find({b, static_cast<i32>(m)});
                if (it != item_of.end()) lit_box(it->second, {r.x + pad * 0.4f, yy, r.w - pad * 0.8f, metric_h(mt)});
                out->text(mt.title, r.x + pad, yy + L * 0.7f, small, muted, font, 0);
                out->text(v.text, r.x + r.w - pad, yy + L * 0.7f, small, v.frac < 0 && v.text == "\xE2\x80\x94" ? muted : pal.of(ink_of(mt.category)), font, 2);
                if (mt.bar) {
                    const float by = yy + L * 0.95f, bh = L * 0.25f, bw = r.w - 2 * pad;
                    RasterPath track;
                    track.rect(r.x + pad, by, bw, bh, bh / 2);
                    out->shape(std::move(track), pal.tone(kMdBorder, 0.25f));
                    if (v.frac > 0) {
                        RasterPath fill;
                        fill.rect(r.x + pad, by, std::max(bh, bw * static_cast<float>(std::min(v.frac, 1.0))), bh, bh / 2);
                        out->shape(std::move(fill), pal.of(ink_of(mt.category)));
                    }
                }
                yy += metric_h(mt);
            }
        }
        // The arrows between blocks in the grid, run by run, below the blocks' titles.
        auto arrow_line = [&](float x0, float y0, float x1, float y1, const std::string& direction, DiagramColour c) {
            const float len = std::hypot(x1 - x0, y1 - y0);
            if (len <= 0) return;
            const DiagramVec d{(x1 - x0) / len, (y1 - y0) / len};
            float a = 0, b = 0;
            const float hs = s * 0.55f;
            if (direction == "forward" || direction == "both") b = diagram_head(*out, kHeadArrow, {x1, y1}, d, hs, c, 1.4f);
            if (direction == "backward" || direction == "both") a = diagram_head(*out, kHeadArrow, {x0, y0}, {-d.x, -d.y}, hs, c, 1.4f);
            RasterPath p;
            p.move_to(x0 + d.x * a, y0 + d.y * a), p.line_to(x1 - d.x * b, y1 - d.y * b);
            out->shape(std::move(p), {}, c, 1.4f);
        };
        for (const auto& [pair, run] : runs) {
            const MemBox &A = box[pair.first], &B = box[pair.second];
            const bool a_left = A.x < B.x;
            const MemBox &left = a_left ? A : B, &right = a_left ? B : A;
            const float x0 = left.x + left.w + s * 0.2f, x1 = right.x - s * 0.2f;
            float yy = std::max(A.y, B.y) + L;
            std::string group;
            for (const u32 ai : run) {
                const MemArrow& a = l.arrows[ai];
                if (!a.group.empty() && a.group != group) {
                    out->text(a.group, x0 + pad * 0.5f, yy + L * 0.65f, small * 0.9f, muted, font, 0, true);
                    yy += L * 0.9f;
                }
                group = a.group;
                const MemValue v = value(a.m.metric_id);
                const DiagramColour c = pal.of(ink_of(a.m.category));
                const float h = arrow_h(a);
                if (const auto it = item_of.find({ai, -1}); it != item_of.end()) lit_box(it->second, {x0, yy, x1 - x0, h});
                const float tx = x0 + pad * 0.5f;
                if (a.stacked) {
                    out->text(a.m.title, tx, yy + L * 0.7f, small, muted, font, 0);
                    out->text(v.text, tx, yy + L * 1.6f, small, c, font, 0);
                } else {
                    const std::string t = a.m.title + ": ";
                    out->text(t, tx, yy + L * 0.7f, small, muted, font, 0);
                    out->text(v.text, tx + font.width(t, small), yy + L * 0.7f, small, c, font, 0);
                }
                const float ly = yy + h - L * 0.3f;
                // (from `from` to `to`, whichever side each is on)
                const bool from_left = (a_left ? pair.first : pair.second) == by_id.at(a.from);
                if (from_left) arrow_line(x0, ly, x1, ly, a.direction, c);
                else arrow_line(x1, ly, x0, ly, a.direction, c);
                yy += h;
            }
        }
        // Up to the block above, down to the block below: at the middle of
        // the column, the words beside the line.
        for (const u32 ai : verticals) {
            const MemArrow& a = l.arrows[ai];
            const u32 f = by_id.at(a.from), t = by_id.at(a.to);
            const MemBox &F = box[f], &T = box[t];
            const bool up = T.y < F.y;
            const float cx = F.x + F.w * 0.18f;  // (as `uprights` has it)
            const float y0 = up ? F.y : F.y + F.h, y1 = up ? T.y + T.h : T.y;
            const DiagramColour c = pal.of(ink_of(a.m.category));
            const MemValue v = value(a.m.metric_id);
            const float my = (y0 + y1) / 2;
            const std::string tt = a.m.title + ": ";
            const float tw = font.width(tt, small) + font.width(v.text, small);
            const float lx = cx + s * 0.7f + tw > width - pad ? cx - s * 0.7f - tw : cx + s * 0.7f;  // (right of the line, or left where there is no room)
            if (const auto it = item_of.find({ai, -1}); it != item_of.end())
                lit_box(it->second, {std::min(lx, cx) - s * 0.3f, std::min(y0, y1), tw + s * 1.3f, std::fabs(y1 - y0)});
            arrow_line(cx, y0, cx, y1, a.direction, c);
            RasterPath bg;  // (over the scope bar it crosses)
            bg.rect(lx - s * 0.2f, my - L * 0.45f, tw + s * 0.4f, L * 0.9f);
            out->shape(std::move(bg), DiagramColour{pal.bg[0], pal.bg[1], pal.bg[2], 1});
            out->text(tt, lx, my + small * 0.35f, small, muted, font, 0);
            out->text(v.text, lx + font.width(tt, small), my + small * 0.35f, small, c, font, 0);
        }
        return width;
    }
};

}  // namespace

std::string MemLayout::item_name(const Item& i) const {
    if (!i.arrow()) return blocks[i.at].title + " " + blocks[i.at].content[static_cast<size_t>(i.metric)].title;
    const MemArrow& a = arrows[i.at];
    auto title = [&](const std::string& id) {
        for (const MemBlock& b : blocks)
            if (b.id == id) return b.title;
        return id;
    };
    return title(a.from) + " to " + title(a.to) + (a.group.empty() ? "" : " " + a.group) + " " + a.m.title;
}

bool memchart_parse(std::string text, MemLayout* out, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::move(text))) return *why = "its layout is not JSON", false;
    const json::Value root = doc.root();
    MemLayout& l = *out;
    l = MemLayout{};
    l.description = root["description"].str();
    l.scope_a = root["scope"]["labels"].at(0).str(), l.scope_b = root["scope"]["labels"].at(1).str();
    l.split = root["scope"]["split"].str();
    std::map<std::string, u32> ids;
    for (const json::Value b : root["blocks"]) {
        MemBlock k;
        k.id = b["id"].str(), k.title = b["title"].str(), k.style = b["style"].str(), k.parent = b["parent"].str();
        k.column = static_cast<int>(b["column"].integer()), k.row = static_cast<int>(b["row"].integer()), k.order = static_cast<int>(b["order"].integer());
        for (const json::Value m : b["content"]) k.content.push_back(metric_of(m));
        if (k.id.empty() || ids.contains(k.id) || k.column < 0 || k.column > 64) return *why = "a block in its layout is not one this reader knows", false;
        ids[k.id] = static_cast<u32>(l.blocks.size());
        l.blocks.push_back(std::move(k));
    }
    if (l.blocks.empty()) return *why = "its layout has no blocks", false;
    constexpr int kMostNested = 64;  // (rocprof's hold two or three: more is a ring of them, or no chart anyone can read)
    for (u32 b = 0; b < l.blocks.size(); ++b) {
        MemBlock& k = l.blocks[b];
        if (k.parent.empty()) continue;
        const auto it = ids.find(k.parent);
        if (it == ids.end() || it->second == b) return *why = "a block's parent is not in its layout", false;
        // (a parent's parent's ... never itself)
        int up = 0;
        for (auto p = it; !l.blocks[p->second].parent.empty(); ++up) {
            p = ids.find(l.blocks[p->second].parent);
            if (p == ids.end()) return *why = "a block's parent is not in its layout", false;
            if (p->second == b || up > kMostNested) return *why = "its layout's blocks hold each other", false;
        }
        k.row = 0, k.column = l.blocks[it->second].column;
        l.blocks[it->second].children.push_back(b);
    }
    for (MemBlock& k : l.blocks) std::ranges::sort(k.children, [&](u32 a, u32 b) { return l.blocks[a].order < l.blocks[b].order; });
    for (const json::Value a : root["arrows"]) {
        MemArrow r;
        r.from = a["from"].str(), r.to = a["to"].str(), r.direction = a["direction"].str(), r.group = a["group"].str();
        r.m = metric_of(a);
        r.stacked = a["style"].str() == "stacked";
        if (!ids.contains(r.from) || !ids.contains(r.to)) return *why = "an arrow in its layout names a block that is not there", false;
        l.arrows.push_back(std::move(r));
    }
    // What may be chosen: column by column, the blocks' metrics top to bottom, then the arrows from that column.
    int ncol = 0;
    for (const MemBlock& k : l.blocks) ncol = std::max(ncol, k.column + 1);
    for (int c = 0; c < ncol; ++c) {
        std::vector<u32> tops;
        for (u32 b = 0; b < l.blocks.size(); ++b)
            if (l.blocks[b].column == c && l.blocks[b].parent.empty()) tops.push_back(b);
        std::ranges::sort(tops, [&](u32 a, u32 b) { return std::pair(l.blocks[a].row, l.blocks[a].order) < std::pair(l.blocks[b].row, l.blocks[b].order); });
        std::vector<u32> walk(tops.rbegin(), tops.rend());
        while (!walk.empty()) {
            const u32 b = walk.back();
            walk.pop_back();
            for (size_t m = 0; m < l.blocks[b].content.size(); ++m) l.items.push_back({b, static_cast<i32>(m)});
            for (auto it = l.blocks[b].children.rbegin(); it != l.blocks[b].children.rend(); ++it) walk.push_back(*it);
        }
        for (u32 a = 0; a < l.arrows.size(); ++a) {
            const int fc = l.blocks[ids[l.arrows[a].from]].column, tc = l.blocks[ids[l.arrows[a].to]].column;
            if (std::min(fc, tc) == c) l.items.push_back({a, -1});
        }
    }
    return true;
}

bool memchart_draw(const MemLayout& l, const std::unordered_map<std::string, MemValue>& values, i32 chosen, const DiagramStyle& style, float room, Drawing* out,
                   std::vector<MemBox>* hits, std::string* why) {
    if (!style.font) return *why = "no font", false;
    Lay measure(l, values, *style.font, style.palette, style.size);
    const float w = measure.lay(nullptr, nullptr);
    const float k = w > room && room > 0 ? room / w : 1;
    Lay draw(l, values, *style.font, style.palette, style.size * k);
    draw.chosen = chosen;
    draw.lay(out, hits);
    return true;
}

}  // namespace blit
