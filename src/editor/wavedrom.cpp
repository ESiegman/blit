// WaveDrom timing diagrams (a ```wavedrom fence, or a diagram source that
// is WaveJSON: an object with a "signal" list), drawn as the other
// diagrams are. Its JSON may be written as WaveDrom's own examples are
// (keys unquoted, strings in single quotes, comments, commas left after
// the last element). Each signal a row: its name at the left, its wave a
// cell a character: 0 1 (l h, and L H with an arrow at the edge; d u as
// 0 1) its levels, p n (P N) a clock's period, x not known (hatched), z
// floating (the middle line), = and 2 to 9 a value in a box (its text
// from "data", in turn), . the one before held, | a gap. period stretches
// a character over several cells; phase moves the wave left by part of
// one; config's hscale widens the cells. A list in "signal" is a group:
// its first element its name, over its rows, which are set in. head's and
// foot's text above and under it all. A gridline at each cell.
// Its named points and the arrows between them ("node", "edge") are drawn
// over the waves; its constraints (timingcheck.hpp, which reads it all) as
// rows under them, one that is broken marked on its signal too.
#include <algorithm>
#include <cmath>

#include "diagram.hpp"
#include "timingcheck.hpp"

namespace blit {

bool wavedrom_source(std::string_view src) {
    const size_t a = src.find_first_not_of(" \t\r\n");
    if (a == std::string_view::npos || src[a] != '{') return false;
    for (size_t k = src.find("signal"); k != std::string_view::npos; k = src.find("signal", k + 1)) {  // (its key: signal: "signal": 'signal' :)
        const size_t e = src.find_first_not_of("'\" \t\r\n", k + 6);
        if (e != std::string_view::npos && src[e] == ':') return true;
    }
    return false;
}

namespace {

constexpr float kCheckRow = 26;  // a constraint's row's height (in units)
constexpr size_t kMostSaid = 6;  // broken ones said under the diagram

std::string check_name(const TimingCheck& c) { return c.name + (c.limit.empty() ? "" : " " + c.limit); }

// The points and arrows over the waves, and the constraints under them:
// each a row, what it measured as lengths between two ticks; one that is
// broken in the error's colour, there and on its signal's own wave.
struct Constraints {
    const WaveDiagram& d;
    const DiagramStyle& style;
    float x0, cw, top, rh, u;

    float x(double at) const { return x0 + static_cast<float>(at) * cw; }
    float mid(int row) const { return top + rh * (static_cast<float>(row) + 0.5f); }

    void broken(Drawing* out) const {
        for (size_t k = 0; k < d.checks.size(); ++k) {
            const TimingCheck& c = d.checks[k];
            if (c.row < 0) continue;
            for (const TimingMeasure& m : c.at) {
                if (m.state != TimingMeasure::kBroken) continue;
                const float a = x(std::min(m.from, m.to)), w = std::max(std::abs(x(m.to) - x(m.from)), 4 * u), y = mid(c.row);
                RasterPath tint;
                tint.rect(a, y - rh * 0.46f, w, rh * 0.92f, 2 * u);
                out->shape(std::move(tint), style.palette.of(kMdError, 0.22f));
                for (const double t : {m.from, m.to}) {  // (down to its row)
                    RasterPath down;
                    down.move_to(x(t), y + rh * 0.46f);
                    down.line_to(x(t), top + rh * static_cast<float>(d.rows.size()) + kCheckRow * u * (static_cast<float>(k) + 0.6f));
                    out->shape(std::move(down), {}, style.palette.of(kMdError, 0.5f), 0.8f * u, {2 * u, 2 * u});
                }
            }
        }
    }

    // A word on a piece of the background, its middle at (cx, cy).
    void word(Drawing* out, const std::string& s, float cx, float cy, float size, DiagramColour c) const {
        const DiagramFont& font = *style.font;
        const float w = font.width(s, size) + 4 * u, h = font.line(size);
        RasterPath back;
        back.rect(cx - w / 2, cy - h / 2, w, h, 3 * u);
        out->shape(std::move(back), {style.palette.bg[0], style.palette.bg[1], style.palette.bg[2], 0.88f});
        out->text(s, cx, cy + font.ascent(size) * 0.36f, size, c, font, 1);
    }

    // WaveDrom's edges: ~ a curve, | at right angles (- before or after it: which way first), else straight; < and > their heads.
    void arrows(Drawing* out, DiagramGeometry* geo) const {
        const DiagramColour c = style.palette.of(kMdAccent);
        for (const WaveArrow& w : d.arrows) {
            const DiagramVec a{x(w.from), mid(w.from_row)}, b{x(w.to), mid(w.to_row)};
            RasterPath p;
            p.move_to(a.x, a.y);
            DiagramVec leave{b.x - a.x, b.y - a.y}, reach = leave;
            const float across = b.x - a.x;
            if (w.shape.find('~') != std::string::npos) {
                p.cubic_to(a.x + across * 0.6f, a.y, b.x - across * 0.6f, b.y, b.x, b.y);
                leave = reach = {across, 0};
            } else if (const size_t bar = w.shape.find('|'); bar != std::string::npos && a.y != b.y) {
                const size_t first = w.shape.find('-'), last = w.shape.rfind('-');
                const float at = first == std::string::npos || first > bar ? a.x : last > bar ? (a.x + b.x) / 2 : b.x;
                p.line_to(at, a.y), p.line_to(at, b.y), p.line_to(b.x, b.y);
                leave = at == a.x ? DiagramVec{0, b.y - a.y} : DiagramVec{across, 0};
                reach = at == b.x ? DiagramVec{0, b.y - a.y} : DiagramVec{across, 0};
            } else {
                p.line_to(b.x, b.y);
            }
            out->shape(std::move(p), {}, c, 1.1f * u);
            auto unit = [](DiagramVec v) {
                const float len = std::sqrt(v.x * v.x + v.y * v.y);
                return len > 0 ? DiagramVec{v.x / len, v.y / len} : DiagramVec{1, 0};
            };
            if (w.shape.ends_with('>')) (void)diagram_head(*out, kHeadArrow, b, unit(reach), 7 * u, c, 1.1f * u);
            if (w.shape.starts_with('<')) (void)diagram_head(*out, kHeadArrow, a, unit({-leave.x, -leave.y}), 7 * u, c, 1.1f * u);
            if (!w.text.empty()) word(out, w.text, (a.x + b.x) / 2, (a.y + b.y) / 2, style.size * 0.8f, style.palette.of(kMdText));
            if (geo) geo->lines.push_back({"", w.text, {{a.x, a.y}, {b.x, b.y}}});
        }
        for (const WaveNode& n : d.nodes)
            if (n.name >= 'a' && n.name <= 'z') word(out, std::string(1, n.name), x(n.at), mid(n.row), style.size * 0.75f, c);
    }

    // The rows; how far right they reach.
    float rows(Drawing* out, float left, float y, float wave_w, DiagramGeometry* geo) const {
        const DiagramFont& font = *style.font;
        const float size = style.size, small = size * 0.8f, h = kCheckRow * u;
        const DiagramColour error = style.palette.of(kMdError), quiet = style.palette.of(kMdMuted), sure = style.palette.of(kMdAnsiGreen);
        float wide = 0;
        for (const TimingCheck& c : d.checks) {
            const float line = y + h * 0.68f;
            out->text(check_name(c), left, y + h * 0.5f + font.ascent(size) * 0.35f, size, c.broken() ? error : quiet, font);
            if (geo) geo->boxes.push_back({"node", "constraint " + c.name, x0, y, wave_w, h});
            if (!c.error.empty() || c.at.empty()) {
                const std::string s = c.error.empty() ? "nothing to measure" : c.error;
                out->text(s, x0, y + h * 0.5f + font.ascent(small) * 0.35f, small, c.error.empty() ? quiet : error, font);
                wide = std::max(wide, x0 + font.width(s, small));
            }
            for (size_t k = 0; k < c.at.size(); ++k) {
                const TimingMeasure& m = c.at[k];
                const float a = std::min(x(m.from), x(m.to)), b = std::max(x(m.from), x(m.to));
                const DiagramColour ink = m.state == TimingMeasure::kBroken ? error : m.state == TimingMeasure::kUnsure ? quiet : sure;
                const float w = m.state == TimingMeasure::kBroken ? 1.8f * u : 1.1f * u;
                RasterPath p;
                for (const float t : {a, b}) p.move_to(t, line - 4 * u), p.line_to(t, line + 4 * u);
                p.move_to(a, line), p.line_to(b, line);
                out->shape(std::move(p), {}, ink, w, m.state == TimingMeasure::kUnsure ? std::vector<float>{2 * u, 2 * u} : std::vector<float>{});
                // (its length over it; beside it where it is too short, if there is room before the next)
                const std::string s = timing_text(m.took(), d.cell);
                const float tw = font.width(s, small), next = k + 1 < c.at.size() ? std::min(x(c.at[k + 1].from), x(c.at[k + 1].to)) : std::max(x0 + wave_w, b + tw + 6 * u);
                if (geo) geo->boxes.push_back({m.state == TimingMeasure::kBroken ? "broken" : m.state == TimingMeasure::kUnsure ? "unsure" : "met", c.name + " " + s, a, y, b - a, h});
                // (what an earlier one covers of it is that one's)
                float free = a;
                for (size_t j = 0; j < k; ++j)
                    if (const float end = std::max(x(c.at[j].from), x(c.at[j].to)); end < b) free = std::max(free, end);
                if (tw < b - free) {
                    out->text(s, (free + b) / 2, line - 3 * u, small, ink, font, 1);
                } else if (b + tw + 5 * u <= next) {
                    out->text(s, b + 3 * u, line + font.ascent(small) * 0.3f, small, ink, font);
                    wide = std::max(wide, b + 3 * u + tw);
                }
            }
            y += h;
        }
        return wide;
    }

    // Under them, those that are broken, in words. Where that ends.
    float said(Drawing* out, float left, float y, float* wide) const {
        const DiagramFont& font = *style.font;
        std::vector<std::string> lines = timing_broken(d);
        if (lines.empty()) return y;
        if (lines.size() > kMostSaid) {
            const size_t more = lines.size() - (kMostSaid - 1);
            lines.resize(kMostSaid - 1);
            lines.push_back("and " + std::to_string(more) + " more");
        }
        y += 6 * u;
        for (const std::string& l : lines) {
            out->text(l, left, y + font.ascent(style.size), style.size, style.palette.of(kMdError), font);
            *wide = std::max(*wide, left + font.width(l, style.size));
            y += font.line(style.size);
        }
        return y;
    }
};

}  // namespace

bool wavedrom_layout(std::string_view src, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo) {
    if (!style.font) {
        *err = "no font";
        return false;
    }
    WaveDiagram dia;
    if (!wavedrom_read(src, &dia, err)) return false;
    const std::vector<TimingRow>& rows = dia.rows;
    const DiagramFont& font = *style.font;
    const float u = style.unit(), size = style.size;
    const float cw = static_cast<float>(20 * dia.hscale) * u * 1.6f, rh = 30 * u, amp = 9 * u, slope = 3 * u;
    const float edge = 8 * u, indent = 10 * u;
    // (the names' column, and the cells across: the longest wave, each character its period's cells)
    float names = 0;
    double cells = 0;
    for (const TimingRow& r : rows) {
        names = std::max(names, font.width(r.name, size, r.heading) + indent * static_cast<float>(r.depth));
        cells = std::max(cells, static_cast<double>(r.wave.size()) * r.period - r.phase);
    }
    for (const TimingCheck& c : dia.checks) names = std::max(names, font.width(check_name(c), size));
    names += names > 0 ? 14 * u : 0;
    const float x0 = edge + names, wave_w = static_cast<float>(cells) * cw;
    const std::string &head = dia.head, &foot = dia.foot;
    const float title_h = font.line(size * 1.1f) + 6 * u;
    float y = edge + (head.empty() ? 0 : title_h);
    const DiagramColour ink = style.palette.of(kMdText), quiet = style.palette.of(kMdMuted), grid = style.palette.of(kMdMuted, 0.18f);
    const DiagramColour hatch = style.palette.tone(kMdMuted, 0.35f);
    static const u8 kFills[] = {kMdSlice0, kMdSlice1, kMdSlice2, kMdSlice3, kMdHeading1, kMdHeading2, kMdHeading3, kMdAccent};
    const float top = y;
    // (the gridlines first, under it all)
    const float rows_h = rh * static_cast<float>(rows.size());
    for (int k = 0; k <= static_cast<int>(std::ceil(cells)); ++k) {
        RasterPath g;
        const float gx = x0 + cw * static_cast<float>(k);
        g.move_to(gx, top);
        g.line_to(gx, top + rows_h);
        out->shape(std::move(g), {}, grid, 0.6f * u, {2 * u, 2 * u});
    }
    const Constraints under{dia, style, x0, cw, top, rh, u};
    under.broken(out);
    for (const TimingRow& r : rows) {
        const float yh = y + (rh - 2 * amp) / 2, yl = yh + 2 * amp, ym = (yh + yl) / 2;
        const float tx = edge + indent * static_cast<float>(r.depth);
        out->text(r.name, tx, ym + font.ascent(size) * 0.35f, size, r.heading ? quiet : ink, font, 0, r.heading);
        if (geo) geo->boxes.push_back({r.heading ? "cluster" : "node", r.name.empty() ? "(gap)" : r.name, x0, y, wave_w, rh});
        if (r.heading || r.wave.empty()) {
            y += rh;
            continue;
        }
        // Each character: where it starts and ends across, and what it is (a '.' its last's, held).
        struct Seg {
            char c;
            float a, b;
            bool gap = false;
            std::string label;
        };
        std::vector<Seg> segs;
        size_t next_data = 0;
        const float per = static_cast<float>(r.period) * cw, shift = static_cast<float>(r.phase) * cw;
        for (size_t i = 0; i < r.wave.size(); ++i) {
            const char c = r.wave[i];
            const float a = x0 + per * static_cast<float>(i) - shift, b = a + per;
            if ((c == '.' || c == '|') && !segs.empty()) {
                Seg& last = segs.back();
                const bool clock = last.c == 'p' || last.c == 'n' || last.c == 'P' || last.c == 'N';
                if (clock) segs.push_back({last.c, a, b, c == '|', {}});  // (a clock goes on ticking)
                else last.b = b, last.gap = last.gap || c == '|';
                if (c == '|') segs.back().gap = true;
                continue;
            }
            Seg s{c, a, b, false, {}};
            if (c == '=' || (c >= '2' && c <= '9')) s.label = next_data < r.data.size() ? r.data[next_data++] : std::string();
            segs.push_back(std::move(s));
        }
        // Drawn: the levels as one line where they join, boxes for values and x.
        RasterPath line;
        bool drawing = false;
        float at_y = 0;
        auto to = [&](float x, float yy) {
            if (!drawing) {
                line.move_to(x, yy);
                drawing = true;
            } else if (yy != at_y) {
                line.line_to(x, at_y);
                line.line_to(x + (yy == ym || at_y == ym ? slope : 0.0f), yy);
            } else {
                line.line_to(x, yy);
            }
            at_y = yy;
        };
        auto stop = [&] {
            if (!drawing) return;
            out->shape(std::move(line), {}, ink, 1.3f * u, {}, RasterStroke::kRound);
            line = RasterPath{};
            drawing = false;
        };
        auto arrow = [&](float x, bool up) {
            RasterPath h;
            const float yy = up ? yh + 2 * u : yl - 2 * u, d = up ? 4 * u : -4 * u;
            h.move_to(x, yy - d * 0.2f);
            h.line_to(x - 3 * u, yy + d);
            h.line_to(x + 3 * u, yy + d);
            h.close();
            out->shape(std::move(h), ink);
        };
        for (const Seg& s : segs) {
            const float a = std::max(s.a, x0 - shift), b = s.b;
            switch (s.c) {
                case '0': case 'l': case 'L': case 'd':
                    to(a, yl), to(b, yl);
                    if (s.c == 'L') arrow(a, false);
                    break;
                case '1': case 'h': case 'H': case 'u':
                    to(a, yh), to(b, yh);
                    if (s.c == 'H') arrow(a, true);
                    break;
                case 'p': case 'P':
                    to(a, yh), to((a + b) / 2, yh), to((a + b) / 2, yl), to(b, yl);
                    if (s.c == 'P') arrow(a, true);
                    break;
                case 'n': case 'N':
                    to(a, yl), to((a + b) / 2, yl), to((a + b) / 2, yh), to(b, yh);
                    if (s.c == 'N') arrow(a, false);
                    break;
                case 'z':
                    to(a, ym), to(b, ym);
                    break;
                default: {  // a value's box (x: hatched), its sides slanted
                    stop();
                    const bool x = s.c == 'x' || s.c == 'X';
                    const u8 fill = s.c == '=' ? static_cast<u8>(kMdSlice0) : s.c >= '2' && s.c <= '9' ? kFills[static_cast<size_t>(s.c - '2') % std::size(kFills)] : static_cast<u8>(kMdMuted);
                    const float sl = std::min(slope, (b - a) * 0.12f);
                    RasterPath box;
                    box.move_to(a, ym);
                    box.line_to(a + sl, yh);
                    box.line_to(b - sl, yh);
                    box.line_to(b, ym);
                    box.line_to(b - sl, yl);
                    box.line_to(a + sl, yl);
                    box.close();
                    out->shape(std::move(box), x ? hatch : style.palette.tone(fill, 0.3f), ink, 1.1f * u);
                    if (x)  // (its hatching)
                        for (float hx = a + sl + 2 * u; hx + 2 * amp * 0.5f < b - sl; hx += 5 * u) {
                            RasterPath h;
                            h.move_to(hx, yl - u);
                            h.line_to(hx + amp, yh + u);
                            out->shape(std::move(h), {}, quiet, 0.6f * u);
                        }
                    if (!s.label.empty()) {  // (smaller where it is narrow; left out where even that does not fit)
                        for (float ts = size * 0.9f; ts > size * 0.6f; ts -= size * 0.1f)
                            if (font.width(s.label, ts) < b - a - sl) {
                                out->text(s.label, (a + b) / 2, ym + font.ascent(ts) * 0.35f, ts, ink, font, 1);
                                break;
                            }
                        if (geo) geo->boxes.push_back({"label", s.label, a, yh, b - a, yl - yh});
                    }
                    break;
                }
            }
            if (s.gap) {  // (two slanted strokes across it, at its end)
                stop();
                for (const float gx : {s.b - 2 * u, s.b + 1 * u}) {
                    RasterPath g;
                    g.move_to(gx - 2 * u, yl + 3 * u);
                    g.line_to(gx + 2 * u, yh - 3 * u);
                    out->shape(std::move(g), {}, ink, 1.1f * u);
                }
            }
        }
        stop();
        y += rh;
    }
    under.arrows(out, geo);
    float wide_said = 0;
    const float wide = under.rows(out, edge, y, wave_w, geo);
    y = under.said(out, edge, y + kCheckRow * u * static_cast<float>(dia.checks.size()), &wide_said);
    float h = y;
    if (!head.empty()) out->text(head, x0 + wave_w / 2, edge + font.ascent(size * 1.1f), size * 1.1f, ink, font, 1, true);
    if (!foot.empty()) {
        out->text(foot, x0 + wave_w / 2, h + 4 * u + font.ascent(size), size, quiet, font, 1);
        h += title_h;
    }
    out->w = std::max({x0 + wave_w, wide, wide_said}) + edge + slope;
    out->h = h + edge;
    if (rows.empty()) {
        *err = "no signals";
        return false;
    }
    return true;
}

}  // namespace blit
