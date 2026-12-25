// A note shown finished as it is edited, in the window (appnotelive.hpp).
#include "appnotelive.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_keycode.h>

#include "appmarkdown.hpp"
#include "appnoteprops.hpp"
#include "appnotes.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "notelists.hpp"
#include "notelive.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "tableedit.hpp"
#include "textbox.hpp"
#include "uipaint.hpp"
#include "wrap.hpp"

namespace blit {

// What a line's rows are, ready to show.
struct NoteLiveFeature::Drawn {
    struct Tone {
        u32 c0 = 0, c1 = 0;
        u8 tone = 0;
    };
    struct Row {
        std::vector<u32> cells, cols;
        std::vector<Tone> tones;
        std::vector<MdPic> pics;
        u32 line = 0;  // (a block's: which of its lines it is of)
        std::string text;
    };
    std::vector<Row> rows;
    const LiveBlock* block = nullptr;
};

struct NoteLiveFeature::View final : public LineLook {
    View(NoteLiveFeature& f, u64 s) : app(f), split(s) {}
    NoteLiveFeature& app;
    const u64 split;
    u64 doc = 0, opened = ~0ull, rev = ~0ull;
    const Editor* ed = nullptr;
    const Folds* folds = nullptr;
    LiveNote note;
    u64 seen = 0, pieces = 0, gen = 1;  // (the note's gen and the pieces' that the map was measured at; and how often its rows have changed)
    u64 looked = 0;                     // (what the pieces are drawn with, then)
    std::vector<u64> reveal;            // the lines shown as they are written: the cursor's, the carets'
    std::set<u64> waiting;              // those with pieces still to come
    u32 width = 80, tab = 4;
    // The rows of the lines on show, kept until something they are made of changes.
    mutable std::map<u64, Drawn> kept;
    mutable u64 kept_key = 0;
    // What a cell printed, drawn here (not by the preview's worker, so that
    // it is there at once while the cell runs): the last of them.
    struct SaidRows {
        u64 gen = ~0ull;
        u32 first = 0, width = 0;
        std::vector<MdRow> rows;
    };
    mutable SaidRows said_rows;
    std::vector<GridShown> shown;

    bool revealed(u64 line) const {
        const LiveBlock* const b = note.block(line);
        if (!b) return std::ranges::binary_search(reveal, line);
        const auto it = std::ranges::lower_bound(reveal, u64{b->first});
        return it != reveal.end() && *it < b->end;
    }
    bool fresh() const { return ed && ed->revision() == rev; }
    // A line's rows as they are drawn; a block's, of its first line. False: as it is written (yet).
    bool rows_of(u64 line, std::vector<LiveRow>* rows, const std::vector<MdRow>** block, bool* later) const {
        if (!fresh() || line >= note.lines() || revealed(line)) return false;
        if (const LiveBlock* const b = note.block(line)) {
            if (folds)
                for (u64 l = b->first; l < b->end; ++l)
                    if (folds->hidden(l)) return false;  // (folded: its lines are what is folded)
            if (b->said) {
                if (said_rows.gen != note.gen() || said_rows.first != b->first || said_rows.width != width)
                    said_rows = {note.gen(), b->first, width, md_render(b->text, width > b->indent ? width - b->indent : 1)};
                *block = &said_rows.rows;
                return !said_rows.rows.empty();
            }
            *block = app.preview_.piece(split, b->text, b->indent, later);
            return *block && !(*block)->empty();
        }
        const MdMathFn math = [&](std::string_view tex, bool, u32, u8 ink, MdPic* out) { return app.preview_.formula(split, tex, ink, out, later); };
        return note.show(line, {width, tab, app.preview_.pieces_glyphs(split), &math}, rows);
    }
    bool line_look(u64 line, u32 w, u32* rows, std::vector<u32>* starts, u32* fit) override {
        width = w;
        static thread_local std::vector<LiveRow> said;
        const std::vector<MdRow>* block = nullptr;
        bool later = false;
        const bool drawn = rows_of(line, &said, &block, &later);
        if (later) waiting.insert(line);
        if (!drawn) return false;
        if (block) {
            const bool first = note.block(line)->first == line;
            *rows = first ? static_cast<u32>(block->size()) : 0;
            starts->assign(first ? block->size() - 1 : 0, kNoText);
            return true;
        }
        *rows = static_cast<u32>(said.size());
        for (size_t k = 1; k < said.size(); ++k) starts->push_back(said[k].start);
        if (said.size() == 1) *fit = said[0].width();
        return true;
    }
};

NoteLiveFeature::NoteLiveFeature(MarkdownFeature& preview, NotesFeature& notes, NotePropsFeature& props, BufferAccess& docs, FrameAccess& frame, Status& status, Workspace& workspace)
    : preview_(preview), notes_(notes), props_(props), docs_(docs), frame_(frame), status_(status), workspace_(workspace) {}
NoteLiveFeature::~NoteLiveFeature() = default;

bool NoteLiveFeature::on(const Doc& d) const {
    if (d.wrap_choice == 0 || d.live_choice == 0 || !d.has_own_text()) return false;  // (its lines not wrapped, by its own choice: as they are written)
    if (d.live_choice == 1) return true;
    return workspace_.config().notes_live && note_file(d.ed.path) && !is_remote(d.ed.path) && !notes_.inside(full_path(d.ed.path)).empty();
}

void NoteLiveFeature::toggle() {
    Doc* const d = docs_.front_doc();
    if (!d) return;
    if (!d->has_own_text() || (!note_file(d->ed.path) && docs_.front_language() != "markdown")) return status_.notify("Only a Markdown file is shown finished as it is edited", 1);
    if (on(*d)) {
        d->live_choice = 0;
    } else {
        d->live_choice = 1;
        if (d->wrap_choice == 0) d->wrap_choice = -1;
    }
    status_.notify(d->live_choice ? "Live note editing: Markdown is drawn, but for the cursor's line" : "Live note editing is off for this file: its Markdown as it is written");
    status_.redraw();
}

LineLook* NoteLiveFeature::look(u64 split, Doc& d) {
    std::unique_ptr<View>& v = views_[split];
    if (!v || v->doc != d.id || v->opened != d.ed.openings()) {
        v = std::make_unique<View>(*this, split);
        v->doc = d.id, v->opened = d.ed.openings();
    }
    v->ed = &d.ed;
    v->folds = d.folds.empty() ? nullptr : &d.folds;
    v->tab = d.ed.tab_width;
    if (v->rev != d.ed.revision()) {
        v->note.set(d.ed.buf.text(0, d.ed.buf.size()), !is_remote(d.ed.path) && !notes_.inside(full_path(d.ed.path)).empty());
        v->rev = d.ed.revision();
    }
    return v.get();
}

void NoteLiveFeature::drop(u64 split) {
    if (views_.erase(split)) preview_.pieces_drop(split);
}

void NoteLiveFeature::only(const std::function<bool(u64 split)>& there) {
    std::vector<u64> gone;
    for (const auto& [split, v] : views_)
        if (!there(split)) gone.push_back(split);
    for (const u64 split : gone) drop(split);
}

u64 NoteLiveFeature::gen(u64 split) const {
    const auto it = views_.find(split);
    return it == views_.end() ? 0 : it->second->gen;
}

// Whether a line may have a formula: $...$, \(...\).
static bool pieces_in(std::string_view line) { return line.find_first_of("$\\") != std::string_view::npos; }

bool NoteLiveFeature::sync(u64 split, Doc& d, Wrap& w, u32 tall, bool cursor) {
    const auto it = views_.find(split);
    if (it == views_.end() || w.look() != it->second.get()) return false;
    View& v = *it->second;
    look(split, d);
    const LiveNote& note = v.note;
    std::vector<u64> lines;
    const auto with_block = [&](u64 l) {
        const LiveBlock* const b = note.block(l);
        for (u64 k = b ? b->first : l, end = b ? b->end : l + 1; k < end; ++k) lines.push_back(k);
    };
    if (u64 a = 0, b = 0; w.touched(&a, &b))
        for (u64 l = a; l <= b; ++l) with_block(l);
    if (v.seen != note.gen()) {
        for (u64 l = 0; l < note.lines(); ++l)
            if (note.changed(l) > v.seen) lines.push_back(l);
        if (!v.waiting.empty()) {  // (a line that waits for a piece may be another line now: any that may have one)
            v.waiting.clear();
            for (u64 l = 0; l < note.lines(); ++l)
                if (note.block(l) ? note.block(l)->first == l : pieces_in(note.text_of(l))) v.waiting.insert(l);
        }
        v.seen = note.gen();
    }
    preview_.pieces_look(split, d, w.width(), tall);
    if (const u64 key = preview_.pieces_key(split); key != v.looked) {  // (other colours, another width: each is drawn again)
        for (u64 l = 0; l < note.lines(); ++l)
            if (note.block(l) || pieces_in(note.text_of(l))) lines.push_back(l);
        v.looked = key;
    }
    // The lines shown as they are written. (Not while the mouse is held
    // down: what is under it would move away.)
    if (cursor && !frame_.dragging()) {
        std::vector<u64> now{d.ed.buf.line_of(d.ed.cursor())};
        for (const Editor::Caret& c : d.ed.carets()) now.push_back(d.ed.buf.line_of(c.cursor));
        std::ranges::sort(now);
        now.erase(std::unique(now.begin(), now.end()), now.end());
        if (now != v.reveal) {
            std::vector<u64> other;
            std::ranges::set_symmetric_difference(now, v.reveal, std::back_inserter(other));
            v.reveal = std::move(now);
            for (const u64 l : other)
                if (l < note.lines()) with_block(l);
        }
    }
    if (const u64 now = preview_.pieces_gen(split); now != v.pieces) {
        for (const u64 l : v.waiting) with_block(l);
        v.waiting.clear();
        v.pieces = now;
    }
    if (lines.empty()) {
        preview_.pieces_ask(split);
        return false;
    }
    std::ranges::sort(lines);
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    const bool changed = w.again(lines);
    preview_.pieces_ask(split);
    ++v.gen;
    return changed;
}

const NoteLiveFeature::Drawn& NoteLiveFeature::drawn(View& v, u64 line, Font& font, const u32* inks) const {
    u64 key = 1469598103934665603ull;
    for (const u64 k : {v.note.gen(), v.gen, u64{v.width}, u64{v.tab}, u64{font.generation()}, reinterpret_cast<u64>(&font), preview_.pieces_gen(v.split)}) key = (key ^ k) * 1099511628211ull;
    for (u32 i = 0; i < kMdInkCount; ++i) key = (key ^ inks[i]) * 1099511628211ull;
    if (key != v.kept_key) v.kept.clear(), v.kept_key = key;
    const auto [it, fresh] = v.kept.try_emplace(line);
    Drawn& out = it->second;
    if (!fresh) return out;
    std::vector<LiveRow> said;
    const std::vector<MdRow>* block = nullptr;
    bool later = false;
    if (!v.rows_of(line, &said, &block, &later)) return out;
    TextBox box;
    const auto row_of = [&](const auto& runs, const auto& tell, u32 indent) {
        Drawn::Row row;
        u32 cols = indent;
        for (const auto& r : runs) cols += width_of(r.text);
        box.resize(cols + 1, 1);
        row.cols.assign(indent, ~0u);
        row.text.assign(indent, ' ');
        u32 c = indent;
        for (const auto& r : runs) {
            u32 style = (r.style & kMdBold ? Font::kBold : 0) | (r.style & kMdItalic ? Font::kItalic : 0) | (r.style & kMdStrike ? Font::kStrike : 0) |
                        (r.link.empty() && !(r.style & kMdUnderline) ? 0 : Font::kUnderline);
            if (!font.ensure_style(style)) style &= Font::kFaces - 1;
            const u32 end = box.put(font, 0, c, r.text, inks[r.ink], style);
            if (r.tone && end > c) row.tones.push_back({c, end, r.tone});
            tell(r, &row);
            row.cols.resize(end, row.cols.empty() ? ~0u : row.cols.back());
            row.text += r.text;
            c = end;
        }
        row.cells.assign(box.cells.begin(), box.cells.begin() + c);
        return row;
    };
    if (block) {
        out.block = v.note.block(line);
        for (const MdRow& r : *block) {
            Drawn::Row row = row_of(r.runs, [](const MdRun&, Drawn::Row*) {}, out.block->indent);
            if (r.fill) row.tones.push_back({out.block->indent + r.fill_from, out.block->indent + r.fill_to, r.fill});
            row.pics = r.pics;
            for (MdPic& p : row.pics) p.col += out.block->indent;
            row.line = r.line;
            out.rows.push_back(std::move(row));
        }
        return out;
    }
    for (const LiveRow& r : said) {
        Drawn::Row row = row_of(
            r.runs,
            [](const LiveRun& run, Drawn::Row* to) {  // (each cell of a character: that character's place)
                Joiner j;
                const u8* p = reinterpret_cast<const u8*>(run.text.data());
                for (size_t i = 0; i < run.text.size();) {
                    const Decoded d = decode_utf8(p + i, run.text.size() - i);
                    to->cols.insert(to->cols.end(), j.width(d.cp), run.cols[i]);
                    i += d.len;
                }
            },
            0);
        row.pics = r.pics;
        out.rows.push_back(std::move(row));
    }
    return out;
}

void NoteLiveFeature::layout(FrameDesc& fd, u64 split, const Wrap& w, TextView& tv, u64 top_row, const At& at, const u32* inks) {
    const auto it = views_.find(split);
    if (it == views_.end() || w.look() != it->second.get() || !it->second->fresh()) return;
    View& v = *it->second;
    GridSpec& g = tv.grid;
    Font& font = tv.font ? *tv.font : frame_.font();
    v.shown.clear();
    const Theme& theme = frame_.frame_theme();
    UiPaint* const ui = frame_.painter();
    const bool paint = ui && ui->ok();
    if (paint) ui->after(fd.popup_count), ui->clip(at.x0, at.y0, at.x1, at.y1);
    const int hair = std::max(1, static_cast<int>(std::lround(frame_.text_scale())));
    const int clip[4] = {at.x0, at.y0, at.x1, at.y1};
    const auto tone = [&](u8 t, int x, int y, int width) {
        if (!paint || width <= 0) return;
        const float* const c = t == kMdMarkTone ? theme.palette[kInkDiagnostic + 1] : t == kMdErrorTone ? theme.palette[kInkDiagnostic] : theme.fg;
        ui->rect(x, y, width, at.ch, c, 0, t == kMdHeaderTone ? 0.12f : t == kMdNodeTone ? 0.05f : t == kMdMarkTone ? 0.25f : t == kMdErrorTone ? 0.12f : 0.07f);
    };
    const u64 total = w.rows();
    const int all = static_cast<int>(w.width()) * at.cw;
    for (u32 r = 0; r < g.rows && top_row + r < total; ++r) {
        const u64 line = g.line_at(r);
        if (line >= v.note.lines()) break;
        const NoteLine& is = v.note.line(line);
        const int y = at.top + static_cast<int>(r) * at.ch;
        const LiveBlock* const b = v.note.block(line);
        // (Code on its ground, whether or not the line is as it is written.)
        const bool code = is.kind == NoteLine::kFence || is.kind == NoteLine::kCode || is.kind == NoteLine::kFenceEnd || is.kind == NoteLine::kIndented;
        const Drawn& lines = drawn(v, line, font, inks);
        if (code && (!b || lines.rows.empty())) tone(kMdCodeTone, at.left, y, all);
        if (lines.rows.empty()) continue;
        const u64 k = top_row + r - w.row_of(line);
        if (k >= lines.rows.size()) continue;
        const Drawn::Row& row = lines.rows[k];
        GridShown s;
        s.row = r, s.cells = row.cells.data(), s.cols = row.cols.data(), s.count = static_cast<u32>(std::min(row.cells.size(), row.cols.size()));
        s.last = k + 1 == lines.rows.size();
        s.block = b != nullptr;
        s.line = b ? b->first : line, s.line_end = b ? b->end : line + 1;
        v.shown.push_back(s);
        for (const Drawn::Tone& t : row.tones) tone(t.tone, at.left + static_cast<int>(t.c0) * at.cw, y, static_cast<int>(t.c1 - t.c0) * at.cw);
        for (const MdPic& p : row.pics)
            if (p.part == 0 || r == 0) preview_.piece_picture(fd, split, p, at.left + static_cast<int>(p.col) * at.cw, y - static_cast<int>(p.part) * at.ch, clip);
        if (!paint || b || !s.last) continue;
        // The lines: a rule, and those under the first two headings.
        const int from = static_cast<int>(s.count) * at.cw;
        if (is.kind == NoteLine::kRule || is.kind == NoteLine::kUnderline) {
            const bool heavy = is.kind == NoteLine::kUnderline && v.note.text_of(line).find('=') != std::string_view::npos;
            ui->rect(at.left + from, y + at.ch / 2, all - from, heavy ? 2 * hair : hair, theme.palette[heavy ? inks[kMdHeading1] : kInkMuted]);
        } else if (is.kind == NoteLine::kHeading && is.level <= 2 && is.text < v.note.text_of(line).size() && v.note.text_of(line)[is.text] == '#') {
            const int thick = is.level == 1 ? 2 * hair : hair;
            ui->rect(at.left, y + at.ch - thick, all, thick, theme.palette[is.level == 1 ? inks[kMdHeading1] : kInkMuted]);
        }
    }
    if (paint) ui->unclip();
    g.shown = v.shown;
}

std::span<const u32> NoteLiveFeature::head(u64 split, u64 line, Font& font, const u32* inks) const {
    const auto it = views_.find(split);
    if (it == views_.end() || !it->second->fresh() || line >= it->second->note.lines()) return {};
    const Drawn& d = drawn(*it->second, line, font, inks);
    if (d.rows.empty() || d.block || !d.rows[0].pics.empty()) return {};  // (a formula's picture is not put there: its text is better)
    return d.rows[0].cells;
}

bool NoteLiveFeature::place(u64 split, u64 line, u32 col, u32* row, u32* x) const {
    const auto it = views_.find(split);
    if (it == views_.end()) return false;
    std::vector<LiveRow> rows;
    const std::vector<MdRow>* block = nullptr;
    bool later = false;
    if (!it->second->rows_of(line, &rows, &block, &later)) return false;
    *row = 0, *x = 0;
    if (block) return true;
    // The last character at or before it.
    bool any = false;
    for (u32 k = 0; k < rows.size(); ++k) {
        u32 at = 0;
        for (const LiveRun& r : rows[k].runs) {
            Joiner j;
            const u8* p = reinterpret_cast<const u8*>(r.text.data());
            for (size_t i = 0; i < r.text.size();) {
                const Decoded d = decode_utf8(p + i, r.text.size() - i);
                const u32 w = j.width(d.cp);
                if (r.cols[i] != ~0u && (r.cols[i] <= col || !any)) {
                    *row = k, *x = at + (r.cols[i] < col ? w : 0), any = true;
                }
                at += w;
                i += d.len;
            }
        }
    }
    return true;
}

bool NoteLiveFeature::point(u64 split, const Wrap& w, u64 row, double x, bool between, u64* line, u32* col) const {
    const auto it = views_.find(split);
    if (it == views_.end() || w.look() != it->second.get() || row >= w.rows()) return false;
    View& v = *it->second;
    const u64 at = w.line_at(row);
    std::vector<LiveRow> rows;
    const std::vector<MdRow>* block = nullptr;
    bool later = false;
    if (!v.rows_of(at, &rows, &block, &later)) return false;
    const u64 k = row - w.row_of(at);
    if (block) {
        // Its line; in a table, the start of the cell there.
        const LiveBlock& b = *v.note.block(at);
        const MdRow& r = (*block)[std::min<size_t>(k, block->size() - 1)];
        *line = b.first + std::min(r.line, b.end - b.first - 1), *col = 0;
        const std::string_view text = v.note.text_of(*line);
        size_t to = std::min<size_t>(v.note.line(*line).text, text.size());
        if (b.table && *line != b.first + 1) {
            u32 c = b.indent, bars = 0;
            for (const MdRun& run : r.runs) {
                Joiner j;
                const u8* p = reinterpret_cast<const u8*>(run.text.data());
                for (size_t i = 0; i < run.text.size() && c <= x; ) {
                    const Decoded d = decode_utf8(p + i, run.text.size() - i);
                    bars += d.cp == 0x2502 ? 1 : 0;  // (the lines between its cells)
                    c += j.width(d.cp);
                    i += d.len;
                }
            }
            if (text.substr(to).starts_with('|')) ++to;
            const bool edged = !r.runs.empty() && str_trim_left(r.runs[0].text).starts_with("\xE2\x94\x82");
            for (u32 n = edged && bars ? bars - 1 : bars; n > 0; --n) {
                size_t next = to;
                while (next < text.size() && text[next] != '|') next += text[next] == '\\' ? 2 : 1;
                if (next + 1 >= text.size()) break;
                to = next + 1;
            }
            while (to < text.size() && text[to] == ' ') ++to;
        }
        *col = live_columns(text, v.tab)[std::min(to, text.size())];
        return true;
    }
    *line = at, *col = 0;
    if (k >= rows.size()) return true;
    const LiveRow& r = rows[k];
    const u32 cell = x <= 0 ? 0 : static_cast<u32>(between ? x + 0.5 : x);
    u32 c = 0;
    for (const LiveRun& run : r.runs) {
        Joiner j;
        const u8* p = reinterpret_cast<const u8*>(run.text.data());
        for (size_t i = 0; i < run.text.size();) {
            const Decoded d = decode_utf8(p + i, run.text.size() - i);
            const u32 wide = j.width(d.cp);
            if (run.cols[i] != ~0u) {
                *col = run.cols[i];
                if (c + wide > cell) return true;
            }
            c += wide;
            i += d.len;
        }
    }
    // (Past its end: the line's end, or the last character of a row that goes on.)
    bool last = true;
    for (size_t n = k + 1; n < rows.size(); ++n) last &= rows[n].start == LiveRow::kNoText;
    if (last) *col = live_columns(v.note.text_of(at), v.tab).back();
    return true;
}

bool NoteLiveFeature::click(u64 split, const Wrap& w, u64 row, double x) {
    const auto it = views_.find(split);
    if (it == views_.end() || x < 0 || row >= w.rows()) return false;
    const View& v = *it->second;
    const u64 at = w.line_at(row);
    if (at >= v.note.lines()) return false;
    std::vector<LiveRow> rows;
    const std::vector<MdRow>* block = nullptr;
    bool later = false;
    if (const LiveBlock* const b = v.note.block(at)) {  // (a live result's Freeze)
        const u64 k = row - w.row_of(b->first);
        if (!v.rows_of(at, &rows, &block, &later) || !block || k >= block->size()) return false;
        u32 c = b->indent;
        for (const MdRun& r : (*block)[k].runs) {
            const u32 wide = width_of(r.text);
            if (x >= c && x < c + wide && (r.link.starts_with("cell:") || r.link.starts_with("trace:"))) return on_place ? on_place(v.doc, std::string(r.link), b->first), true : false;
            if (x >= c && x < c + wide && !r.link.empty()) return preview_.piece_follow(split, r.link, b->first);
            c += wide;
        }
        return false;
    }
    if (v.note.line(at).kind == NoteLine::kFront) {  // (a property's name, or its box)
        if (!v.rows_of(at, &rows, &block, &later) || rows.empty()) return false;
        u32 c = 0;
        for (const LiveRun& r : rows[0].runs) {
            const u32 wide = width_of(r.text);
            if (x >= c && x < c + wide && !r.link.empty()) return r.link == "prop-turn:" ? props_.turn(static_cast<u32>(at)) : props_.field(static_cast<u32>(at)), true;
            c += wide;
        }
        return false;
    }
    if (v.note.line(at).box == ~0u || row != w.row_of(at)) return false;
    if (!v.rows_of(at, &rows, &block, &later) || block || rows.empty()) return false;
    const u32 box = live_columns(v.note.text_of(at), v.tab)[v.note.line(at).box];
    u32 c = 0;
    for (const LiveRun& r : rows[0].runs) {
        const u32 wide = width_of(r.text);
        if (x >= c && x < c + wide && !r.cols.empty() && r.cols[0] == box) return notes_.tick(static_cast<u32>(at)), true;
        c += wide;
    }
    return false;
}

// ---------------------------------------------------------------- keys

bool NoteLiveFeature::list_do(int what, bool say) {
    Doc* const d = docs_.front_doc();
    if (!d) return false;
    const NoteListResult r = note_list_key(docs_.front_text(), d->ed.cursor(), static_cast<NoteListKey>(what), d->indent_tabs);
    if (!r.found) return false;
    if (!r.why.empty()) {
        if (say) status_.notify(r.why, 1);
        return true;
    }
    if (!r.changes.empty()) docs_.front_changes(r.changes, {r.cursor});
    return true;
}

bool NoteLiveFeature::table_do(int what, bool say) {
    Doc* const d = docs_.front_doc();
    if (!d) return false;
    const TableResult r = markdown_table_go(docs_.front_text(), d->ed.cursor(), static_cast<TableGo>(what));
    if (!r.found) return false;
    if (!r.why.empty() && say) status_.notify(r.why, 1);
    if (r.why.empty()) docs_.front_changes(r.changes, {r.cursor});
    return true;
}

// Whether what is typed goes to a note in front with nothing selected and one cursor.
static bool typing_there(BufferAccess& docs, const Doc* d) { return d && !d->read_only && docs.inserting() && !d->ed.has_selection() && d->ed.carets().empty(); }

bool NoteLiveFeature::key(const SDL_KeyboardEvent& k) {
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    plain_enter_ = shift && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER);
    if ((k.key != SDLK_TAB && k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    const Doc* const d = docs_.front_doc();
    if (!typing_there(docs_, d) || !on(*d)) return false;
    if (k.key != SDLK_TAB) return !shift && table_do(static_cast<int>(TableGo::kUnder), false);  // (in a list: enter(), as in any Markdown file)
    return table_do(static_cast<int>(shift ? TableGo::kBefore : TableGo::kNext), false) || list_do(static_cast<int>(shift ? NoteListKey::kOut : NoteListKey::kIn), true);
}

bool NoteLiveFeature::enter(Editor& ed, u64* from) {
    const Doc* const d = docs_.front_doc();
    if (std::exchange(plain_enter_, false) || !d || &d->ed != &ed || d->read_only || ed.has_selection() || ed.multi()) return false;
    if (docs_.front_language() != "markdown" && !on(*d)) return false;
    // (Most lines are neither: only one that starts as a list's or a quote's has the text read.)
    constexpr u64 kLongest = 8 << 20;
    const u64 start = ed.buf.line_start(ed.buf.line_of(ed.cursor()));
    char c = 0;
    u64 at = start;
    while (at < ed.cursor() && ed.buf.read(at, &c, 1) == 1 && (c == ' ' || c == '\t')) ++at;
    if (at == ed.cursor() || !std::string_view("-*+>0123456789").contains(c) || ed.buf.size() > kLongest) return false;
    const NoteListResult r = note_list_key(docs_.front_text(), ed.cursor(), NoteListKey::kEnter, d->indent_tabs);
    if (!r.found || !r.why.empty() || r.changes.empty()) return false;
    *from = r.changes.front().at;
    ed.begin_group();
    for (size_t i = r.changes.size(); i-- > 0;) ed.replace(r.changes[i].at, r.changes[i].to, r.changes[i].with);
    ed.move_to(r.cursor, false);
    ed.end_group();
    return true;
}

bool NoteLiveFeature::move_key(const SDL_KeyboardEvent& k) {
    if ((k.key != SDLK_UP && k.key != SDLK_DOWN) || !(k.mod & SDL_KMOD_ALT) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    const Doc* const d = docs_.front_doc();
    if (!typing_there(docs_, d) || !on(*d)) return false;
    return list_do(static_cast<int>(k.key == SDLK_UP ? NoteListKey::kUp : NoteListKey::kDown), true);
}

void NoteLiveFeature::run(Do what) {
    if (!note_file(docs_.front_path()) && docs_.front_language() != "markdown") return status_.notify("This is for a Markdown file's lists and tables", 1);
    switch (what) {
        case kItemIn:
        case kItemOut:
        case kItemUp:
        case kItemDown:
            if (!list_do(what - kItemIn + static_cast<int>(NoteListKey::kIn), true)) status_.notify("The cursor is in no list", 1);
            break;
        case kCellNext:
        case kCellBefore:
            if (!table_do(what - kCellNext + static_cast<int>(TableGo::kNext), true)) status_.notify("The cursor is in no table", 1);
            break;
    }
}

std::string NoteLiveFeature::dump(u64 split, const Wrap& w) const {
    const auto it = views_.find(split);
    if (it == views_.end() || w.look() != it->second.get()) return "off\n";
    const View& v = *it->second;
    std::string out;
    for (u64 l = 0; l < v.note.lines(); ++l) {
        std::vector<LiveRow> rows;
        const std::vector<MdRow>* block = nullptr;
        bool later = false;
        out += std::to_string(l + 1) + "+" + std::to_string(w.rows_of(l)) + ": ";
        if (!v.rows_of(l, &rows, &block, &later)) {
            out += "= " + std::string(v.note.text_of(l)) + "\n";
            continue;
        }
        if (block && v.note.block(l)->first == l) {
            for (size_t k = 0; k < block->size(); ++k) out += (k ? "\n  | " : "| ") + md_row_text((*block)[k]) + ((*block)[k].pics.empty() ? "" : " {" + (*block)[k].pics[0].src.substr(0, (*block)[k].pics[0].src.find(':')) + "}");
        } else if (!block) {
            for (size_t k = 0; k < rows.size(); ++k) {
                if (k) out += " / ";
                for (const LiveRun& r : rows[k].runs) out += r.text;
                if (!rows[k].pics.empty()) out += "{math}";
            }
        }
        out += "\n";
    }
    return out;
}

}  // namespace blit
