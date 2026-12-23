// "Show the streams' health": the Stream health tab, a board's streams that
// are open in tabs (RTT channels, SWO, semihosting: linktab.hpp), each with
// what has come and how fast, how full its ring is, and what it did not
// deliver (streamloss.hpp): how much, and when. Enter on a loss goes to the
// place in the stream's tab it was noted at; c forgets the losses so far.
#include "appstreamhealth.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

#include "doc.hpp"
#include "linktab.hpp"
#include "vim.hpp"

namespace blit {

struct StreamHealthFeature::Ui {
    u64 doc = 0;
    u64 due = 0;
    struct Rate {
        u64 came = 0, at = 0;
        double a_second = 0;
    };
    std::map<u64, Rate> rates;  // (by the stream's tab)
    std::string filled;
    struct Line {
        u64 tab = 0, ns = 0;  // (a stream's, and a loss of it: when it was noted)
    };
    std::vector<Line> lines;
};

namespace {

// What would be known of a loss in this stream, and from what.
std::string how_known(const LinkSpec& spec, const StreamHealth& h) {
    std::vector<std::string> from;
    if (h.has_ring) from.push_back("its ring (read while the board runs)");
    if (spec.plan.sysview) from.push_back("SystemView's own count");
    if (spec.plan.kind == "swo") from.push_back("the trace's overflow packets");
    if (spec.plan.defmt) from.push_back("defmt frames cut short");
    if (!spec.plan.sysview && !spec.plan.defmt) from.push_back("a logger's own \"messages dropped\" line");
    std::string s = "Losses known from ";
    for (size_t i = 0; i < from.size(); ++i) s += (i ? i + 1 == from.size() ? " and " : ", " : "") + from[i];
    if (spec.plan.kind == "rtt" && !h.has_ring) s += " (its ring can be read through OpenOCD's Tcl port, 0.12 or newer, not here)";
    return s;
}

std::string bar(u64 used, u64 size) {
    const size_t n = size ? static_cast<size_t>(std::min<u64>((used * 10 + size - 1) / size, 10)) : 0;
    std::string s;
    for (size_t i = 0; i < 10; ++i) s += i < n ? "\xE2\x96\x88" : "\xE2\x96\x91";
    return s;
}

std::string bytes_words(u64 n) { return n ? loss_much({.much = n, .unit = StreamLoss::kBytes, .why = {}}) : "0 B"; }

}  // namespace

void StreamHealthFeature::show() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    panels_.view_open(&ui_->doc, "Stream health");
    ui_->filled.clear();
    fill(-1);
}

void StreamHealthFeature::tick() {
    if (!ui_ || !ui_->doc || !panels_.tab_open(ui_->doc) || !panels_.on_show(ui_->doc)) return;
    if (now_ns() < ui_->due) return;
    fill(-1);
}

void StreamHealthFeature::fill(i64 at) {
    Ui& ui = *ui_;
    if (!panels_.tab_open(ui.doc)) return;
    const u64 now = now_ns();
    ui.due = now + 500'000'000;
    // (The cursor stays on its loss, or its stream.)
    Ui::Line on;
    size_t on_from = 0;
    if (at < 0) {
        at = panels_.tab_cursor_line(ui.doc);
        if (at >= 0 && static_cast<size_t>(at) < ui.lines.size()) {
            on = ui.lines[static_cast<size_t>(at)];
            for (size_t l = static_cast<size_t>(at); l-- > 0 && ui.lines[l].tab == on.tab && ui.lines[l].ns == on.ns;) ++on_from;
        }
    }
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    ui.lines.clear();
    size_t same = 0;
    auto line = [&](u64 tab = 0, u64 ns = 0) {
        add("\n", 0);
        ui.lines.push_back({tab, ns});
        if (on.tab && tab == on.tab && ns == on.ns && same++ == on_from) at = static_cast<i64>(ui.lines.size()) - 1;
    };
    const auto streams = terms_.term_links();
    if (streams.empty()) {
        add("No stream of a board's is open: its RTT channels, SWO or semihosting (\"Open the board's RTT\")", 0), line();
    } else {
        add("Enter goes to where a loss was noted in the stream \xC2\xB7 c forgets the losses so far", 4), line();
    }
    std::map<u64, Ui::Rate> rates;
    for (const auto& [doc, t] : streams) {
        const StreamHealth h = t->health();
        const LinkSpec& spec = t->spec();
        Ui::Rate& r = rates[doc->id];
        if (const auto was = ui.rates.find(doc->id); was != ui.rates.end()) r = was->second;
        else r = {h.came, now, 0};
        if (now >= r.at + 900'000'000) {
            r.a_second = h.came >= r.came ? static_cast<double>(h.came - r.came) * 1e9 / static_cast<double>(now - r.at) : 0;
            r.came = h.came, r.at = now;
        }
        line();
        add(spec.plan.name, 3);
        if (!spec.board.empty()) add(" \xC2\xB7 " + spec.board, 4);
        add(h.open ? "" : " \xC2\xB7 not connected", 4);
        line(doc->id);
        std::string came = "  " + (h.came ? bytes_words(h.came) : std::string("nothing")) + " came";
        if (h.open) came += r.a_second >= 1 ? ", " + bytes_words(static_cast<u64>(std::llround(r.a_second))) + " a second" : ", nothing just now";
        add(came, 0), line(doc->id);
        if (h.has_ring) {
            add("  ring " + bar(h.ring.used(), h.ring.size) + " " + std::to_string(h.ring.used()) + " of " + bytes_words(h.ring.size) + ", " + bytes_words(h.most) + " at most", h.most + h.most / 8 >= h.ring.size ? 5 : 0);
            add(h.ring.mode == RttRing::kSkip   ? " \xC2\xB7 when full, what does not fit is skipped"
                : h.ring.mode == RttRing::kTrim ? " \xC2\xB7 when full, what does not fit is cut off"
                : h.ring.mode == RttRing::kWait ? " \xC2\xB7 when full, the firmware waits"
                                                : "",
                4);
            line(doc->id);
            if (h.waited >= 1'000'000) add("  the firmware has waited " + std::to_string(h.waited / 1'000'000) + " ms in all for room in it", 5), line(doc->id);
        }
        if (h.losses) add("  lost " + h.sum + (h.losses > 1 ? ", in " + std::to_string(h.losses) + " places" : ""), 5), line(doc->id);
        else add("  nothing lost that can be known", 0), line(doc->id);
        for (size_t i = h.last.size(); i-- > 0 && h.last.size() - i <= 20;) add("    " + clock_text(h.last[i].ns, false) + "  " + loss_words(h.last[i]), 0), line(doc->id, h.last[i].noted);
        if (h.losses > 20) add("    and " + std::to_string(h.losses - 20) + " before", 4), line(doc->id);
        add("  " + how_known(spec, h), 4), line(doc->id);
    }
    ui.rates = std::move(rates);
    if (!text.empty() && text.back() == '\n') text.pop_back();
    if (text == ui.filled && at == panels_.tab_cursor_line(ui.doc)) return;
    ui.filled = text;
    panels_.view_fill(ui.doc, std::move(text), std::move(off), std::move(style), std::min<i64>(at, static_cast<i64>(ui.lines.size()) - 1), 0);
    debug_.view_faults(ui.doc);  // (the losses, in red)
}

bool StreamHealthFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->doc || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (!panels_.view_keys()) return false;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if (!enter && k.key != SDLK_C) return false;
    panels_.key_taken();
    if (!enter) {
        for (const auto& [doc, t] : terms_.term_links()) t->health_clear();
        fill(-1);
        return true;
    }
    const u64 at = docs_.front_cursor_line();
    if (at >= ui_->lines.size() || !ui_->lines[at].tab) return true;
    const Ui::Line ln = ui_->lines[at];
    for (const auto& [doc, t] : terms_.term_links()) {
        if (doc->id != ln.tab) continue;
        u64 line = 0;
        if (ln.ns && !t->time_line(ln.ns, &line)) status_.notify("What came then is no longer kept in " + t->spec().plan.name);
        else if (ln.ns) terms_.term_view_line(*doc, line);
        terms_.tab_show_docked(doc->id, true);
        return true;
    }
    status_.notify("That stream's tab is closed");
    return true;
}

std::string StreamHealthFeature::dump() {
    if (!ui_ || !ui_->doc || !panels_.tab_open(ui_->doc)) return "no stream health tab";
    fill(-1);
    std::string out = panels_.tab_text(ui_->doc);
    std::ranges::replace(out, '\n', '|');
    return out;
}

}  // namespace blit
