#include "mpiwaitdraw.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "amount.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr float kWide = 860, kHigh = 460;  // points the cells are drawn in, about
constexpr float kSide = 4096;              // pixels a picture may have on a side
constexpr const char* kDot = " \xC2\xB7 ";

std::string percent(double k) { return std::to_string(static_cast<int>(std::lround(k * 100))) + "%"; }

// Text over lines no wider than `room`.
std::vector<std::string> folded(std::string_view s, const DiagramFont& font, float size, float room, bool bold) {
    std::vector<std::string> out(1);
    for (const std::string_view word : str_split(s, ' ')) {
        std::string with = out.back() + (out.back().empty() ? "" : " ") + std::string(word);
        if (!out.back().empty() && font.width(with, size, bold) > room) out.emplace_back(word);
        else out.back() = std::move(with);
    }
    return out;
}

// A round number of steps between two on the axis, so that there are no more than `most`.
size_t axis_step(size_t steps, size_t most) {
    size_t by = 1;
    for (const size_t k : {2, 5, 10})
        if (steps / by > most) by = k;
    while (steps / by > most) by *= 2;
    return by;
}

}  // namespace

RasterPoint mpi_map_middle(const MpiMapAt& at, size_t rank, size_t step) {
    return {at.x + (static_cast<float>(step) + 0.5f) * at.cw, at.y + (static_cast<float>(rank) + 0.5f) * at.ch};
}

std::pair<size_t, size_t> mpi_map_hit(const MpiMapAt& at, float x, float y) {
    if (at.cw <= 0 || x < at.x || y < at.y) return {kNoCell, kNoCell};
    const size_t step = static_cast<size_t>((x - at.x) / at.cw), rank = static_cast<size_t>((y - at.y) / at.ch);
    if (step >= at.steps || rank >= at.ranks) return {kNoCell, kNoCell};
    return {rank, step};
}

RasterImage mpi_map_draw(const MpiWaits& w, const MpiMap& m, const MpiMapShown& shown, const MpiMapStyle& st, MpiMapAt* place) {
    const DiagramPalette& pal = st.palette;
    const DiagramFont& font = *st.font;
    const float size = st.size, line = size * 1.6f, side = size * 1.2f, small = size * 0.92f;
    MpiMapAt at;
    at.ranks = w.ranks.size(), at.steps = m.steps;
    at.cw = std::clamp(kWide / static_cast<float>(std::max<size_t>(1, at.steps)), 3.0f, 44.0f);
    at.ch = std::clamp(kHigh / static_cast<float>(std::max<size_t>(1, at.ranks)), 3.0f, 34.0f);
    const float grid_w = at.cw * static_cast<float>(at.steps), grid_h = at.ch * static_cast<float>(at.ranks);
    const std::string last = "rank " + std::to_string(w.ranks.empty() ? 0 : w.ranks.back().rank);
    const float bars = size * 9, gap = size * 1.6f;
    at.x = side + font.width(last, size, true) + size * 1.6f;
    at.w = std::max(at.x + grid_w + gap + bars + side, size * 48);
    const std::vector<std::string> verdict = folded(mpi_verdict_words(w, m), font, size * 1.2f, at.w - 2 * side, true);
    u64 span = 0;
    for (const MpiRank& r : w.ranks) span = std::max(span, r.span);
    std::string what = shown.name.empty() ? std::string() : shown.name + kDot;
    what += std::to_string(w.size) + (w.size == 1 ? " rank, " : " ranks, ") + time_text(static_cast<double>(span)) + kDot;
    what += m.rule.time ? "in " + m.rule.words : std::to_string(m.all) + (m.all == 1 ? " step, " : " steps, ") + m.rule.words;
    if (m.per > 1) what += " (" + std::to_string(m.per) + " to a column)";
    const std::vector<std::string> about = folded(what, font, small, at.w - 2 * side, false);
    at.y = side + static_cast<float>(verdict.size()) * line * 1.15f + line * (1.7f + static_cast<float>(about.size()));
    at.h = at.y + grid_h + line * 4.4f + side;
    at.scale = std::min({st.density, kSide / at.w, kSide / at.h});
    *place = at;
    RasterImage img(static_cast<int>(std::ceil(at.w * at.scale)), static_cast<int>(std::ceil(at.h * at.scale)));
    Drawing dr;
    dr.w = at.w + 1, dr.h = at.h + 1;  // (its ground to the picture's last row and column whole)
    const auto box = [&](float x, float y, float bw, float bh, DiagramColour c, float r = 0) {
        RasterPath p;
        p.rect(x, y, bw, bh, r);
        dr.shape(std::move(p), c);
    };
    box(0, 0, at.w + 1, at.h + 1, pal.tone(kMdText, 0));
    const auto slow = [&](size_t r) { return std::ranges::find(m.verdict.slow, w.ranks[r].rank) != m.verdict.slow.end(); };
    const DiagramColour mark = pal.of(kMdText);

    float y = side + size;
    for (const std::string& l : verdict) dr.text(l, side, y, size * 1.2f, pal.of(kMdText), font, 0, true), y += line * 1.15f;
    for (const std::string& l : about) dr.text(l, side, y, small, pal.of(kMdMuted), font), y += line;

    // The cells.
    double most = 1;
    for (const MpiCell& c : m.cells) most = std::max(most, static_cast<double>(c.wait));
    const float inset = std::min(at.cw, at.ch) >= 12 ? 1.0f : std::min(at.cw, at.ch) >= 6 ? 0.5f : 0.0f;
    const float over = inset > 0 ? 0.0f : 0.3f;  // (no seams between cells that touch)
    for (size_t r = 0; r < at.ranks; ++r)
        for (size_t s = 0; s < at.steps; ++s) {
            const MpiCell& c = m.at(r, s);
            const double k = shown.time ? static_cast<double>(c.wait) / most : std::min(1.0, c.share());
            box(at.x + static_cast<float>(s) * at.cw + inset, at.y + static_cast<float>(r) * at.ch + inset, at.cw - 2 * inset + over, at.ch - 2 * inset + over, c.ns ? diagram_heat(k, pal.dark()) : pal.tone(kMdText, 0.06f),
                inset >= 1 ? 2 : 0);
        }
    const float dot = std::min({at.cw * 0.32f, at.ch * 0.22f, 4.0f});
    if (dot >= 0.9f)
        for (size_t s = 0; s < at.steps; ++s) {
            if (m.late[s] < 0) continue;
            const RasterPoint c = mpi_map_middle(at, static_cast<size_t>(m.late[s]), s);
            box(c.x - dot, c.y - dot, 2 * dot, 2 * dot, mark, dot);
        }

    // The ranks, and how much each waited in all.
    const size_t every = std::max<size_t>(1, static_cast<size_t>(std::ceil(size * 1.25f / at.ch)));
    const float bx = at.x + grid_w + gap, room = bars - size * 3.4f;
    dr.text("Waited in all", bx, at.y - size * 0.7f, small, pal.of(kMdMuted), font);
    for (size_t r = 0; r < at.ranks; ++r) {
        const bool late = slow(r);
        const float mid = at.y + (static_cast<float>(r) + 0.5f) * at.ch;
        const bool near = !late && std::ranges::any_of(m.verdict.slow, [&](int s) { return std::abs(static_cast<float>(s - w.ranks[r].rank)) * at.ch < size * 1.25f; });
        if (late) box(side * 0.4f, mid - std::max(at.ch, size * 1.3f) / 2, at.x - size * 0.5f - side * 0.4f, std::max(at.ch, size * 1.3f), pal.tone(kMdText, 0.12f), 4);
        const double k = std::min(1.0, m.of_rank[r].share());
        box(bx, mid - at.ch * 0.36f, room, at.ch * 0.72f, pal.tone(kMdText, 0.06f), at.ch >= 12 ? 2 : 0);
        if (k > 0.003) box(bx, mid - at.ch * 0.36f, std::max(1.0f, room * static_cast<float>(k)), at.ch * 0.72f, diagram_heat(k, pal.dark()), at.ch >= 12 ? 2 : 0);
        if (!late && (r % every || near)) continue;
        dr.text("rank " + std::to_string(w.ranks[r].rank), at.x - size * 0.9f, mid + size * 0.34f, size, pal.of(late ? kMdText : kMdMuted), font, 2, late);
        dr.text(percent(k), bx + bars, mid + size * 0.34f, small, pal.of(late ? kMdText : kMdMuted), font, 2, late);
    }

    // The steps.
    const float ay = at.y + grid_h + size * 1.3f;
    const size_t by = axis_step(at.steps, static_cast<size_t>(std::max(1.0f, grid_w / (size * (m.rule.time ? 6.0f : 4.0f)))));
    double from = 0;
    for (size_t s = 0; s < at.steps; ++s) {
        const double start = from;
        from += static_cast<double>(m.at(0, s).ns);
        if (m.rule.time ? s % by : (s + 1) % by && !(by > 1 && s == 0)) continue;
        const float x = at.x + (static_cast<float>(s) + (m.rule.time ? 0.0f : 0.5f)) * at.cw;
        dr.text(m.rule.time ? moment_text(std::llround(start)) : std::to_string(s * m.per + 1), x, ay, small, pal.of(kMdMuted), font, m.rule.time ? 0 : 1);
    }

    // What the colours and marks mean.
    float x = at.x, ly = ay + line * 1.7f;
    const auto word = [&](const std::string& s, float after) { dr.text(s, x, ly, small, pal.of(kMdMuted), font), x += font.width(s, small) + after; };
    word(shown.time ? "Time waited:  0" : "Of the step, waited:  0%", size * 0.6f);
    constexpr int kSteps = 40;
    const float ramp = size * 9;
    for (int i = 0; i < kSteps; ++i) box(x + ramp * static_cast<float>(i) / kSteps, ly - size * 0.85f, ramp / kSteps + 0.4f, size * 1.05f, diagram_heat((i + 0.5) / kSteps, pal.dark()));
    x += ramp + size * 0.6f;
    word(shown.time ? time_text(most) : "100%", size * 2);
    if (std::ranges::any_of(m.late, [](int l) { return l >= 0; })) {
        const float d = 4;
        box(x, ly - size * 0.36f - d, 2 * d, 2 * d, mark, d);
        x += 2 * d + size * 0.5f;
        word("the others waited for this rank", 0);
    }
    if (shown.rank < at.ranks && shown.step < at.steps) {
        RasterPath p;
        p.rect(at.x + static_cast<float>(shown.step) * at.cw - 1, at.y + static_cast<float>(shown.rank) * at.ch - 1, at.cw + 2, at.ch + 2, 2);
        dr.shape(p, {}, pal.tone(kMdText, 0), 5);
        dr.shape(std::move(p), {}, pal.of(kMdText), 2);
    }
    diagram_paint(dr, at.scale, font, &img);
    return img;
}

}  // namespace blit
