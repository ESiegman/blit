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
#include <algorithm>
#include <cctype>
#include <cmath>

#include "diagram.hpp"
#include "json.hpp"

namespace blit {

namespace {

// WaveDrom's JSON as JSON: keys quoted, single-quoted strings double, comments and trailing commas gone.
std::string strict_json(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 64);
    auto ident = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; };
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            const size_t e = s.find("*/", i + 2);
            i = e == std::string_view::npos ? s.size() : e + 2;
            continue;
        }
        if (c == '"' || c == '\'') {
            out += '"';
            for (++i; i < s.size() && s[i] != c; ++i) {
                if (s[i] == '\\' && i + 1 < s.size()) {
                    if (s[i + 1] == '\'') out += '\'';
                    else out += s.substr(i, 2);
                    ++i;
                    continue;
                }
                if (s[i] == '"') out += "\\\"";
                else if (s[i] == '\n') out += "\\n";
                else out += s[i];
            }
            out += '"';
            ++i;
            continue;
        }
        if (c == ',') {  // (a comma before a closing bracket: gone)
            size_t j = i + 1;
            for (;;) {  // (past spaces and comments)
                while (j < s.size() && std::isspace(static_cast<unsigned char>(s[j]))) ++j;
                if (s.substr(j).starts_with("//")) j = std::min(s.find('\n', j), s.size());
                else if (s.substr(j).starts_with("/*")) j = s.find("*/", j) == std::string_view::npos ? s.size() : s.find("*/", j) + 2;
                else break;
            }
            if (j < s.size() && (s[j] == '}' || s[j] == ']')) {
                ++i;
                continue;
            }
        }
        if (ident(c) && !(std::isdigit(static_cast<unsigned char>(c)) || c == '-')) {  // a bare word: a key (quoted), or true, false, null
            size_t e = i;
            while (e < s.size() && ident(s[e])) ++e;
            const std::string_view w = s.substr(i, e - i);
            size_t j = e;
            while (j < s.size() && (s[j] == ' ' || s[j] == '\t')) ++j;
            if (j < s.size() && s[j] == ':') out += "\"" + std::string(w) + "\"";
            else out += w;
            i = e;
            continue;
        }
        out += c;
        ++i;
    }
    return out;
}

struct Row {
    std::string name;
    std::string wave;
    std::vector<std::string> data;
    double period = 1, phase = 0;
    u32 depth = 0;
    bool heading = false;  // (a group's name)
};

// The rows of signal's list: an object a signal (or a gap, {}); a list a group, its name first.
void rows_of(const json::Value& e, u32 depth, std::vector<Row>* out) {
    if (e.is_array()) {
        size_t k = 0;
        u32 in = depth;
        if (e.size() && e.at(0).is_string()) {
            k = 1;
            if (!e.at(0).str().empty()) {
                Row h;
                h.heading = true, h.depth = depth, h.name = std::string(e.at(0).str());
                out->push_back(std::move(h));
            }
            in = depth + 1;
        }
        for (; k < e.size(); ++k) rows_of(e.at(k), in, out);
        return;
    }
    if (!e.is_object()) return;
    Row r;
    r.depth = depth;
    r.name = std::string(e["name"].str());
    r.wave = std::string(e["wave"].str());
    if (const json::Value d = e["data"]; d.is_array()) {
        for (const json::Value& v : d) r.data.push_back(v.is_number() ? std::to_string(static_cast<long long>(v.number())) : std::string(v.str()));
    } else if (d.is_string()) {
        const std::string_view t = d.str();
        for (size_t a = 0; a < t.size();) {
            while (a < t.size() && t[a] == ' ') ++a;
            size_t b = a;
            while (b < t.size() && t[b] != ' ') ++b;
            if (b > a) r.data.emplace_back(t.substr(a, b - a));
            a = b;
        }
    }
    r.period = std::max(0.1, e["period"].number(1));
    r.phase = e["phase"].number(0);
    out->push_back(std::move(r));
}

std::string text_of(const json::Value& v) {
    if (v.is_string()) return std::string(v.str());
    if (v.is_object()) return std::string(v["text"].str());
    if (v.is_array()) {  // (WaveDrom's tspan lists: their strings, run together)
        std::string s;
        for (const json::Value& x : v)
            if (x.is_string()) s += x.str();
            else if (x.is_array() || x.is_object()) s += text_of(x);
        return s;
    }
    return {};
}

}  // namespace

bool wavedrom_source(std::string_view src) {
    const size_t a = src.find_first_not_of(" \t\r\n");
    if (a == std::string_view::npos || src[a] != '{') return false;
    const size_t sig = src.find("signal");
    return sig != std::string_view::npos && sig < a + 64;
}

bool wavedrom_layout(std::string_view src, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo) {
    if (!style.font) {
        *err = "no font";
        return false;
    }
    json::Doc doc;
    if (!doc.parse(strict_json(src)) || !doc.root().is_object()) {
        *err = "not WaveJSON: its JSON does not read";
        return false;
    }
    const json::Value root = doc.root();
    if (!root["signal"].is_array()) {
        *err = "no signal list";
        return false;
    }
    std::vector<Row> rows;
    for (const json::Value& e : root["signal"]) rows_of(e, 0, &rows);
    const DiagramFont& font = *style.font;
    const float u = style.unit(), size = style.size;
    const double hscale = std::clamp(root["config"]["hscale"].number(1), 0.2, 10.0);
    const float cw = static_cast<float>(20 * hscale) * u * 1.6f, rh = 30 * u, amp = 9 * u, slope = 3 * u;
    const float edge = 8 * u, indent = 10 * u;
    // (the names' column, and the cells across: the longest wave, each character its period's cells)
    float names = 0;
    double cells = 0;
    for (const Row& r : rows) {
        names = std::max(names, font.width(r.name, size, r.heading) + indent * static_cast<float>(r.depth));
        cells = std::max(cells, static_cast<double>(r.wave.size()) * r.period - r.phase);
    }
    names += names > 0 ? 14 * u : 0;
    const float x0 = edge + names, wave_w = static_cast<float>(cells) * cw;
    const std::string head = text_of(root["head"]["text"]), foot = text_of(root["foot"]["text"]);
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
    for (const Row& r : rows) {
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
    float h = y;
    if (!head.empty()) out->text(head, x0 + wave_w / 2, edge + font.ascent(size * 1.1f), size * 1.1f, ink, font, 1, true);
    if (!foot.empty()) {
        out->text(foot, x0 + wave_w / 2, h + 4 * u + font.ascent(size), size, quiet, font, 1);
        h += title_h;
    }
    out->w = x0 + wave_w + edge + slope;
    out->h = h + edge;
    if (rows.empty()) {
        *err = "no signals";
        return false;
    }
    return true;
}

}  // namespace blit
