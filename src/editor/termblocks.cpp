#include "termblocks.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace blit {

namespace {

// A row's cells, by its index from the oldest kept, and how many it has.
const TermCell* row_cells(const Term& t, u64 index, u32* n) {
    const u64 hist = t.history();
    if (index < hist) {
        *n = static_cast<u32>(t.history_line(index).size());
        return t.history_line(index).data();
    }
    *n = t.cols();
    return &t.at(static_cast<u32>(std::min<u64>(index - hist, t.rows() - 1)), 0);
}

bool row_wrapped(const Term& t, u64 index) {
    u32 n = 0;
    const TermCell* c = row_cells(t, index, &n);
    return n > 0 && (c[n - 1].attr & TermCell::kWrapped);
}

// A row's cells from column `from` put after `out`, as they are written.
void row_put(const Term& t, u64 index, u32 from, std::string* out, u32 to = ~0u) {
    u32 n = 0;
    const TermCell* c = row_cells(t, index, &n);
    for (u32 k = from; k < n && k < to; ++k) {
        if ((c[k].attr & TermCell::kWideTail) || (k == n - 1 && (c[k].attr & TermCell::kPad))) continue;
        if ((c[k].attr & TermCell::kHidden) || (c[k].cp & kTermCpMask) < 0x20) *out += ' ';
        else term_append_utf8(out, c[k].cp);
    }
}

void blanks_off(std::string* s, size_t from) {
    while (s->size() > from && s->back() == ' ') s->pop_back();
}

u64 kept_rows(const Term& t) { return t.history() + t.rows(); }

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

std::string term_took_text(u64 ns) {
    const u64 ms = ns / 1'000'000, s = (ms + 500) / 1000;
    if (ms == 0) return "<1 ms";
    if (ms < 1000) return std::to_string(ms) + " ms";
    if (ms < 59'950) {
        const u64 tenths = (ms + 50) / 100;
        return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " s";
    }
    if (s < 3600) return std::to_string(s / 60) + " min" + (s % 60 ? " " + std::to_string(s % 60) + " s" : "");
    return std::to_string(s / 3600) + " h" + (s / 60 % 60 ? " " + std::to_string(s / 60 % 60) + " min" : "");
}

size_t text_chars(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

std::string text_cut(std::string_view s, size_t most) {
    size_t n = 0;
    for (size_t at = 0; at < s.size(); ++at)
        if ((static_cast<unsigned char>(s[at]) & 0xC0) != 0x80 && n++ == most) return std::string(s.substr(0, at)) + "\xE2\x80\xA6";
    return std::string(s);
}

std::string term_count_text(u64 n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3;) s.insert(at -= 3, ",");
    return s;
}

std::string term_part_text(const Term& t, u64 line0, u32 col0, u64 line1, u32 col1) {
    std::string out;
    size_t line = 0;
    for (u64 i = line0; i <= line1 && i < kept_rows(t); ++i) {
        row_put(t, i, i == line0 ? col0 : 0, &out, i == line1 ? col1 : ~0u);
        if (i < line1 && row_wrapped(t, i)) continue;
        blanks_off(&out, line);
        if (i < line1) out += '\n';
        line = out.size();
    }
    return out;
}

std::string term_lines_text(const Term& t, u64 from, u64 to) {
    std::string out;
    to = std::min(to, kept_rows(t));
    size_t line = 0;
    for (u64 i = from; i < to; ++i) {
        row_put(t, i, 0, &out);
        if (i + 1 < to && row_wrapped(t, i)) continue;
        blanks_off(&out, line);
        out += '\n';
        line = out.size();
    }
    return out;
}

std::string term_command_line(const Term& t, const TermCommand& c) {
    if (!c.line.empty()) return c.line;
    const u64 gone = t.lines_gone(), rows = kept_rows(t);
    if (c.input == ~0ull || c.input < gone) return {};
    std::string out;
    const u64 last = c.output != ~0ull ? std::max(c.output, c.input + 1) : c.input + 1;
    size_t line = 0;
    for (u64 l = c.input; l < last && l - gone < rows; ++l) {
        row_put(t, l - gone, l == c.input ? c.input_col : 0, &out);
        if (row_wrapped(t, l - gone)) continue;
        blanks_off(&out, line);
        out += '\n';
        line = out.size();
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    return out;
}

bool term_output_rows(const Term& t, size_t command, u64* from, u64* to, bool* cut) {
    if (cut) *cut = false;
    const std::deque<TermCommand>& cmds = t.commands();
    if (t.alt_screen() || command >= cmds.size()) return false;
    const TermCommand& c = cmds[command];
    if (c.output == ~0ull) return false;
    const u64 gone = t.lines_gone(), cursor = gone + t.history() + t.cursor_row();
    u64 end = c.end;
    if (end == ~0ull) {
        u32 n = 0;
        const TermCell* cells = row_cells(t, cursor - gone, &n);
        end = cursor + (std::all_of(cells, cells + n, [](const TermCell& x) { return x.cp == ' ' || x.cp == 0; }) ? 0 : 1);
    }
    // (A screen cleared since: the prompt after it is above where it ended.)
    if (command + 1 < cmds.size()) end = std::min(end, cmds[command + 1].prompt);
    if (end <= std::max(c.output, gone)) return false;
    if (cut) *cut = c.output < gone;
    *from = std::max(c.output, gone) - gone;
    *to = std::min(end - gone, kept_rows(t));
    return *from < *to;
}

bool term_head_rows(const Term& t, size_t command, u64* from, u64* to) {
    const TermCommand& c = t.commands()[command];
    const u64 gone = t.lines_gone();
    u64 end = c.output != ~0ull ? c.output : c.input != ~0ull ? c.input + 1 : c.prompt + 1;
    end = std::max(end, c.prompt + 1);
    if (end <= gone) end = gone + 1;  // (all of it gone: the first row kept)
    *from = std::max(c.prompt, gone) - gone;
    *to = std::min(end - gone, kept_rows(t));
    return !t.alt_screen() && *from < *to;
}

// ---------------------------------------------------------------- a filter

std::shared_ptr<const TermFilter> TermFilter::make(const std::string& typed, std::string* why) {
    auto f = std::make_shared<TermFilter>();
    f->typed_ = typed;
    if (typed.size() > 2 && typed.front() == '/' && typed.back() == '/') {
        VimRegex::Options o;
        o.ignore_case = o.smart_case = true;
        f->re_ = VimRegex::compile(std::string_view(typed).substr(1, typed.size() - 2), o, why);
        if (!f->re_) return nullptr;
        return f;
    }
    for (const char c : typed) f->exact_ |= std::isupper(static_cast<unsigned char>(c)) != 0;
    f->text_ = f->exact_ ? typed : lowered(typed);
    return f;
}

bool TermFilter::matches(std::string_view line) const {
    if (re_) {
        RegexMatch m;
        return re_->search(line, 0, line.size() + 1, &m);
    }
    return (exact_ ? line.find(text_) : lowered(line).find(text_)) != std::string_view::npos;
}

// ---------------------------------------------------------------- the rows shown

void TermBlocks::fold(u64 id, std::shared_ptr<const TermFilter> filter) {
    std::erase_if(folds_, [&](const Fold& f) { return f.id == id; });
    Fold f;
    f.id = id;
    f.filter = std::move(filter);
    folds_.push_back(std::move(f));
    ++gen_;
}

void TermBlocks::open(u64 id) {
    if (std::erase_if(folds_, [&](const Fold& f) { return f.id == id; })) ++gen_;
}

void TermBlocks::open_all() {
    if (folds_.empty()) return;
    folds_.clear();
    ++gen_;
}

const TermBlocks::Fold* TermBlocks::find(u64 id) const {
    for (const Fold& f : folds_)
        if (f.id == id) return &f;
    return nullptr;
}

// The lines of an output looked at, those not looked at before: what is in
// the history no longer changes, and is looked at once; what is on the
// screen, each time.
void TermBlocks::look(const Term& t, Fold& f, u64 from, u64 to) {
    const u64 gone = t.lines_gone(), still = t.history();
    if (!f.started) f.started = true, f.looked = gone + from;
    f.shown.resize(f.done_shown);
    f.lines = f.done_lines, f.kept = f.done_kept;
    std::string text;
    for (u64 i = std::max(f.looked, gone + from) - gone; i < to;) {
        u64 e = i;
        while (e + 1 < to && row_wrapped(t, e)) ++e;
        ++e;
        bool match = false;
        if (f.filter) {
            text.clear();
            for (u64 r = i; r < e; ++r) row_put(t, r, 0, &text);
            blanks_off(&text, 0);
            match = f.filter->matches(text);
        }
        ++f.lines;
        if (match) {
            ++f.kept;
            if (f.shown.size() > f.done_shown && f.shown.back().second == gone + i) f.shown.back().second = gone + e;
            else f.shown.emplace_back(gone + i, gone + e);
        }
        if (e < still || (e == still && !row_wrapped(t, e - 1))) {  // (wholly in the history)
            f.looked = gone + e;
            f.done_lines = f.lines, f.done_kept = f.kept, f.done_shown = f.shown.size();
        }
        i = e;
    }
}

void TermBlocks::update(const Term& t) {
    const Seen now{t.generation(), t.commands_generation(), gen_, kept_rows(t), t.alt_screen()};
    if (now == seen_) return;
    seen_ = now;
    rows_ = now.rows;
    gaps_.clear();
    if (folds_.empty() || t.alt_screen()) return;
    const std::deque<TermCommand>& cmds = t.commands();
    auto of = [&](u64 id) {  // (their ids go up)
        const auto it = std::ranges::lower_bound(cmds, id, {}, &TermCommand::id);
        return it != cmds.end() && it->id == id ? static_cast<size_t>(it - cmds.begin()) : cmds.size();
    };
    std::erase_if(folds_, [&](const Fold& f) { return of(f.id) == cmds.size(); });
    if (t.rewraps() != rewraps_) {
        rewraps_ = t.rewraps();
        for (Fold& f : folds_) {
            f.started = false, f.shown.clear();
            f.looked = f.done_lines = f.done_kept = 0, f.done_shown = 0;
        }
    }
    std::ranges::sort(folds_, {}, &Fold::id);
    const u64 gone = t.lines_gone(), cursor = t.history() + t.cursor_row();
    for (Fold& f : folds_) {
        const size_t k = of(f.id);
        u64 from = 0, to = 0;
        f.active = f.filter != nullptr;
        if (!term_output_rows(t, k, &from, &to)) {
            f.lines = f.kept = 0;
            continue;
        }
        look(t, f, from, to);
        // (Its head gone from the history: its first row stays, to say it is folded on.)
        if (cmds[k].output <= gone) ++from;
        if (cursor >= from && cursor < to) to = cursor;
        u64 at = from;
        auto gap = [&](u64 a, u64 b) {
            if (a >= b) return;
            if (!gaps_.empty() && a < gaps_.back().to) a = gaps_.back().to;
            if (a >= b) return;
            const u64 before = gaps_.empty() ? 0 : gaps_.back().before + gaps_.back().to - gaps_.back().from;
            gaps_.push_back({a, b, before, f.id});
        };
        for (const auto& [a, b] : f.shown) {
            if (b <= gone) continue;
            gap(at, std::min(std::max(a, gone) - gone, to));
            at = std::max(at, b - gone);
        }
        gap(at, to);
        f.active |= at < to;
    }
}

u64 TermBlocks::places(u64 index) const {
    const auto it = std::ranges::upper_bound(gaps_, index, {}, &Gap::from);
    if (it == gaps_.begin()) return index;
    const Gap& g = *(it - 1);
    return index - g.before - (std::min(index, g.to) - g.from);
}

u64 TermBlocks::index(u64 place) const {
    // (The last gap that starts at or before the row the place would be.)
    auto it = std::ranges::upper_bound(gaps_, place, {}, [](const Gap& g) { return g.from - g.before; });
    if (it == gaps_.begin()) return place;
    const Gap& g = *(it - 1);
    return place + g.before + (g.to - g.from);
}

u64 TermBlocks::hider(u64 index) const {
    const auto it = std::ranges::upper_bound(gaps_, index, {}, &Gap::from);
    return it != gaps_.begin() && index < (it - 1)->to ? (it - 1)->id : 0;
}

bool TermBlocks::hidden(u64 index) const { return hider(index) != 0; }

}  // namespace blit
