// The marks scripts put in a text: drawn, and those of a provider
// (blit.marks.add) asked for.
//
// - A provider is asked only about the lines on show, as they were last
//   drawn (folded lines are not), and only about those it has not answered
//   for yet or that have changed since: what it said is kept by line
//   (linecache.hpp) and moves with the edits. Scrolling a file of any length
//   asks about the few lines that come into view.
// - It never runs while a frame is laid out. It is asked from the scripts'
//   turn of the loop (tick), as a task that yields when its slice of the
//   frame is used up (ScriptUi::Slice), so that the lines are drawn without
//   their marks until these come, however long that takes. Lines that go out
//   of view before it has answered are no longer waited for.
// - A line's marks stay as they were until the new ones are there, so that
//   typing does not make them come and go.
#include "appscriptmarks.hpp"

#include <algorithm>

#include "doc.hpp"
#include "look.hpp"
#include "luamarks.hpp"
#include "render.hpp"
#include "textbox.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {
constexpr u64 kMostLines = 500;          // asked about in one go
constexpr size_t kKeep = 4000;           // lines kept for each provider in each document
constexpr u64 kMostText = 64u << 10;     // of one line given to a provider
constexpr u32 kPutMost = 80, kNoteMost = 200;  // columns
}  // namespace

struct ScriptMarksFeature::Set {
    u64 serial = 0;  // the provider's
    LineCache<ScriptUi::Mark> lines;
    u64 run = 0;  // its answer waited for (App::script_ask's number)
    u64 rev = 0;  // (the text it was last asked about: for a provider of the whole text)
};

struct ScriptMarksFeature::Of final : EditListener {
    ScriptMarksFeature* in = nullptr;
    Editor* on = nullptr;  // (listened to)
    u64 openings = 0, edited_ns = 0;
    std::string lang;
    std::vector<Set> sets;  // in the order of the providers

    void on_edit(const TextEdit& e) override {
        edited_ns = now_ns();
        for (Set& s : sets) s.lines.edited({e.start_row, e.start_col, e.old_end_row, e.old_end_col, e.new_end_row, e.new_end_col});
        if (!sets.empty() && (e.old_end_row != e.start_row || e.new_end_row != e.start_row)) ++in->gen_;
    }
};

struct ScriptMarksFeature::View {
    u64 doc = 0;
    std::vector<LineSpan> lines;
};

struct ScriptMarksFeature::Said {
    u64 doc = 0, serial = 0, run = 0;
    ScriptAnswer::How how = ScriptAnswer::kCancelled;
    std::vector<std::pair<u64, ScriptUi::Mark>> marks;
    std::string why, trace;
};

ScriptMarksFeature::ScriptMarksFeature(BufferAccess& docs, FrameAccess& frame, LayoutAccess& layout, ScriptAccess& scripts, Status& status)
    : docs_(docs), frame_(frame), layout_(layout), scripts_(scripts), status_(status) {}
ScriptMarksFeature::~ScriptMarksFeature() = default;

ScriptUi* ScriptMarksFeature::ui() {
    ScriptUi* s = scripts_.script_ui();
    return s && s->L ? s : nullptr;
}

// ---------------------------------------------------------------- what is kept, for which documents

// A document's marks as its providers are now: the sets of those that went
// are dropped, those that came begun. Null: no provider is for it.
ScriptMarksFeature::Of* ScriptMarksFeature::of(Doc& d) {
    ScriptUi* s = ui();
    const auto it = of_.find(d.id);
    if (it == of_.end() && (!s || s->mark_sources.empty() || !d.has_own_text())) return nullptr;
    if (it == of_.end()) {
        auto made = std::make_unique<Of>();
        made->in = this;
        of_[d.id] = std::move(made);
    }
    Of& o = *of_[d.id];
    follow(o, d);
    const std::string lang = docs_.doc_language(d);
    std::vector<Set> now;
    if (s && d.has_own_text())
        for (const ScriptUi::MarkSource& m : s->mark_sources) {
            if (!m.filetypes.empty() && std::ranges::find(m.filetypes, lang) == m.filetypes.end()) continue;
            const auto have = std::ranges::find(o.sets, m.serial, &Set::serial);
            if (have != o.sets.end()) {
                now.push_back(std::move(*have));
                o.sets.erase(have);
            } else {
                now.emplace_back().serial = m.serial;
            }
        }
    for (const Set& gone : o.sets) {
        if (gone.run) stops_.push_back(gone.run);
        ++gen_, ++puts_gen_;
    }
    o.sets = std::move(now);
    o.lang = lang;
    return &o;
}

// The edits of the text it has now heard of (another text opened in its
// place: nothing kept holds).
void ScriptMarksFeature::follow(Of& o, Doc& d) {
    if (o.on == &d.ed && o.openings == d.ed.openings()) return;
    if (o.on != &d.ed) d.ed.listen(&o);
    o.on = &d.ed;
    o.openings = d.ed.openings();
    for (Set& s : o.sets) {
        if (s.run) stops_.push_back(std::exchange(s.run, 0));
        s.lines.clear();
    }
    ++gen_, ++puts_gen_;
}

void ScriptMarksFeature::closed(Doc& d) {
    const auto it = of_.find(d.id);
    if (it == of_.end()) return;
    for (const Set& s : it->second->sets)
        if (s.run) stops_.push_back(s.run);
    d.ed.unlisten(it->second.get());
    of_.erase(it);
}

// The lines of a document on show, in every split that shows it, as they
// were last drawn: in order, apart.
std::vector<LineSpan> ScriptMarksFeature::shown(u64 doc) {
    std::vector<LineSpan> all, out;
    for (const auto& [split, v] : views_)
        if (v.doc == doc) all.insert(all.end(), v.lines.begin(), v.lines.end());
    std::ranges::sort(all, {}, &LineSpan::first);
    for (const LineSpan& s : all) {
        if (!out.empty() && s.first <= out.back().last) out.back().last = std::max(out.back().last, s.last);
        else out.push_back(s);
    }
    return out;
}

void ScriptMarksFeature::refresh(const std::string& id, u64 doc) {
    ScriptUi* s = ui();
    if (!s) return;
    for (auto& [of, o] : of_) {
        if (doc && of != doc) continue;
        for (Set& set : o->sets)
            for (const ScriptUi::MarkSource& m : s->mark_sources)
                if (m.serial == set.serial && (id.empty() || m.id == id)) set.lines.stale();
    }
    status_.redraw();
}

// ---------------------------------------------------------------- asking

// Whether a provider is to be asked now, and about what (false: not yet, at
// `when`; or it knows them all, when stays 0).
bool ScriptMarksFeature::due(Of& o, const Set& s, const ScriptUi::MarkSource& m, const std::vector<LineSpan>& lines, u64 now, u64* when, LineSpan* run) {
    *when = 0;
    if (s.run || !s.lines.want(lines, kMostLines, run)) return false;
    if (m.settle_ms > 0 && o.edited_ns) {
        const u64 at = o.edited_ns + static_cast<u64>(m.settle_ms) * 1'000'000;
        if (now < at) return *when = at, false;
    }
    return true;
}

int ScriptMarksFeature::wait_ms() {
    ScriptUi* s = ui();
    if (!s) return -1;
    if (!said_.empty() || !stops_.empty()) return 0;
    if (s->mark_sources.empty()) return -1;
    u64 next = ~0ull;
    const u64 now = now_ns();
    for (const auto& [doc, o] : of_) {
        const std::vector<LineSpan> lines = shown(doc);
        if (lines.empty()) continue;
        for (const Set& set : o->sets) {
            const auto m = std::ranges::find(s->mark_sources, set.serial, &ScriptUi::MarkSource::serial);
            if (m == s->mark_sources.end()) continue;
            u64 when = 0;
            LineSpan run;
            if (due(*o, set, *m, lines, now, &when, &run)) return 0;
            if (when) next = std::min(next, when);
        }
    }
    return next == ~0ull ? -1 : static_cast<int>((next - now + 999'999) / 1'000'000);
}

void ScriptMarksFeature::tick() {
    take();
    ScriptUi* s = ui();
    if (!s || !scripts_.script_idle()) return;
    for (const u64 run : std::exchange(stops_, {})) scripts_.script_ask_stop(run);
    if (of_.empty()) return;
    std::map<Pane*, View> views;  // (a split that went, or that shows another tab now, shows nothing of these)
    for (const auto& [split, front] : layout_.front_splits())
        if (const auto v = views_.find(split); v != views_.end() && v->second.doc == front->id) views[split] = std::move(v->second);
    views_ = std::move(views);
    std::vector<u64> ids;
    for (const auto& [doc, o] : of_) ids.push_back(doc);
    const u64 now = now_ns();
    for (const u64 id : ids) {
        Doc* d = docs_.find_doc(id);
        if (!d) {
            of_.erase(id);
            continue;
        }
        Of& o = *of_[id];
        follow(o, *d);
        const std::vector<LineSpan> lines = shown(id);
        for (size_t i = 0; i < o.sets.size(); ++i) {
            Set& set = o.sets[i];
            const auto m = std::ranges::find(s->mark_sources, set.serial, &ScriptUi::MarkSource::serial);
            if (m == s->mark_sources.end()) continue;  // (dropped as it is next drawn)
            if (set.run && !set.lines.asked_shown(lines)) {
                scripts_.script_ask_stop(std::exchange(set.run, 0));
                set.lines.dropped();
            }
            if (m->whole && !set.run && set.rev != d->ed.revision()) {
                set.lines.stale();
                set.rev = d->ed.revision();
            }
            u64 when = 0;
            LineSpan run;
            if (!due(o, set, *m, lines, now, &when, &run)) continue;
            set.lines.trim({lines.front().first, lines.back().last}, kKeep);
            ask(o, set, *m, *d, run);
            if (ui() != s || of_.find(id) == of_.end()) return;  // (it ran, and may have done anything)
        }
    }
    take();  // (one quick enough has answered already)
}

void ScriptMarksFeature::ask(Of& o, Set& s, const ScriptUi::MarkSource& m, Doc& d, LineSpan run) {
    s.lines.ask(run);
    ++asked_runs_;
    asked_lines_ += run.last - run.first;
    const u64 doc = d.id, serial = m.serial;
    const auto push = [&](lua_State* L) {
        lua_createtable(L, 0, 6);
        lua_pushinteger(L, static_cast<lua_Integer>(doc));
        lua_setfield(L, -2, "buf");
        lua_pushlstring(L, d.address().data(), d.address().size());
        lua_setfield(L, -2, "file");
        lua_pushlstring(L, o.lang.data(), o.lang.size());
        lua_setfield(L, -2, "filetype");
        lua_pushinteger(L, static_cast<lua_Integer>(run.first + 1));
        lua_setfield(L, -2, "first");
        lua_pushinteger(L, static_cast<lua_Integer>(run.last));
        lua_setfield(L, -2, "last");
        lua_createtable(L, static_cast<int>(run.last - run.first), 0);
        for (u64 l = run.first; l < run.last && l < d.ed.buf.line_count(); ++l) {
            const u64 start = d.ed.buf.line_start(l);
            const std::string text = d.ed.buf.text(start, std::min(d.ed.line_end(l) - start, kMostText));
            lua_pushlstring(L, text.data(), text.size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(l - run.first + 1));
        }
        lua_setfield(L, -2, "lines");
    };
    // (Read where Lua has it; what comes of it is done at the next tick, outside Lua.)
    scripts_.script_ask(m.fn, push, &s.run, [this, doc, serial, run](const ScriptAnswer& a) {
        Said x;
        x.doc = doc, x.serial = serial, x.run = a.id, x.how = a.how, x.why = a.why, x.trace = a.trace;
        if (a.how == ScriptAnswer::kDone && a.n > 0 && !marks_given(a.L, a.at, run.first, run.last, &x.marks, &x.why)) x.how = ScriptAnswer::kFailed;
        said_.push_back(std::move(x));
    });
}

// The answers that came, put in place.
void ScriptMarksFeature::take() {
    for (Said& x : std::exchange(said_, {})) {
        const auto it = of_.find(x.doc);
        Set* set = nullptr;
        if (it != of_.end())
            if (const auto have = std::ranges::find(it->second->sets, x.serial, &Set::serial); have != it->second->sets.end()) set = &*have;
        if (!set || set->run != x.run) continue;  // (nobody waits for it)
        set->run = 0;
        if (x.how == ScriptAnswer::kCancelled) {
            set->lines.dropped();
            continue;
        }
        ScriptUi* s = ui();
        const auto source = [&]() -> ScriptUi::MarkSource* {
            if (!s || ui() != s) return nullptr;
            const auto m = std::ranges::find(s->mark_sources, x.serial, &ScriptUi::MarkSource::serial);
            return m == s->mark_sources.end() ? nullptr : &*m;
        };
        if (x.how == ScriptAnswer::kDone) {
            if (set->lines.answer(std::move(x.marks))) {
                ++gen_, ++puts_gen_;
                status_.redraw();
            }
            if (ScriptUi::MarkSource* m = source()) m->fails = 0;
            continue;
        }
        set->lines.failed();
        ScriptUi::MarkSource* m = source();
        if (!m) continue;
        status_.notify("blit.marks \"" + m->id + "\": " + x.why, 2, x.trace);
        u32 fails = m->fails;
        const bool off = scripts_.script_strike(false, fails, m->owner, "the marks \"" + m->id + "\"");
        if (m = source(); !m) continue;  // (its plugin was unloaded)
        m->fails = fails;
        if (!off) continue;
        s->unref(m->fn);
        s->mark_sources.erase(s->mark_sources.begin() + (m - s->mark_sources.data()));
        status_.redraw();
    }
}

// ---------------------------------------------------------------- drawing

void ScriptMarksFeature::draw(FrameDesc& fd) {
    ScriptUi* s = scripts_.script_ui();
    if (!s || (s->marks.empty() && s->mark_sources.empty() && of_.empty())) return;
    Font& font = frame_.font();
    for (const auto& [split, front] : layout_.front_splits()) {
        const u32 view = frame_.split_view(split);
        if (view >= fd.view_count || view >= kMaxViews) continue;
        GridSpec& g = fd.views[view].grid;
        Doc& d = *front;
        if (fd.views[view].buf != &d.ed.buf || g.doc != d.id) continue;
        const Editor& ed = d.ed;
        const u64 lines = ed.buf.line_count();
        Of* const o = of(d);
        if (o && !o->sets.empty()) {
            View& v = views_[split];
            v.doc = d.id;
            v.lines.clear();
            for (u32 r = 0; r < g.rows; ++r) {
                const u64 l = g.line_at(r);
                if (l >= lines) break;
                if (v.lines.empty() || l > v.lines.back().last) v.lines.push_back({l, l + 1});
                else if (l == v.lines.back().last) ++v.lines.back().last;
            }
        }
        const auto it = s->marks.find(d.id);
        const bool fixed = it != s->marks.end() && !it->second.empty();
        if (!fixed && (!o || o->sets.empty())) continue;
        std::vector<GridDeco>& decos = s->view_decos[view];
        std::vector<GridNote>& notes = s->view_notes[view];
        std::vector<GridNote>& puts = s->view_inserts[view];
        decos.assign(g.decos.begin(), g.decos.end());
        notes.assign(g.notes.begin(), g.notes.end());
        puts.assign(g.inserts.begin(), g.inserts.end());
        const size_t had_notes = notes.size(), had_puts = puts.size();
        const u64 cursor_line = frame_.split_cursor_line(split);
        const auto cells_of = [&](const std::string& said, u32 most, u32 ink, std::vector<u32>* cells, u32* made) {
            if (*made == font.generation()) return;
            *made = font.generation();
            // (Upright: an italic face may be a script hand.)
            const std::string text = fit_text(said, most);
            TextBox box;
            box.resize(std::max<u32>(width_of(text), 1), 1);
            box.put(font, 0, 0, text, ink);
            *cells = std::move(box.cells);
        };
        const auto one = [&](ScriptUi::Mark& m, u64 line) {
            const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
            if (m.kind) {
                const u64 a = std::min<u64>(start + m.col0, end), b = std::min<u64>(start + std::max(m.col1, m.col0 + 1), end);
                const u32 c0 = ed.col_between(start, a), c1 = std::max(ed.col_between(start, b), c0 + 1);
                decos.push_back({line, c0, c1, m.kind});
            }
            // (Not on the cursor's line, where the cursor goes by the text's own columns: as an inlay hint.)
            if (!m.put.empty() && line != cursor_line) {
                cells_of(m.put, kPutMost, m.put_ink, &m.put_cells, &m.put_font);
                puts.push_back({line, ed.col_between(start, std::min<u64>(start + m.col0, end)), m.put_cells.data(), static_cast<u32>(m.put_cells.size())});
            }
            if (!m.note.empty()) {
                // One note to a line: the first there, a language server's before a script's.
                for (const GridNote& n : notes)
                    if (n.line == line) return;
                cells_of(m.note, kNoteMost, m.note_ink, &m.cells, &m.font);
                notes.push_back({line, ed.col_between(start, end) + 3, m.cells.data(), static_cast<u32>(m.cells.size())});
            }
        };
        if (fixed) {
            std::vector<ScriptUi::Mark>& all = it->second;
            if (s->marks_unsorted.erase(d.id))
                std::ranges::stable_sort(all, {}, &ScriptUi::Mark::line);
            // Only those on the lines in view are looked at.
            for (auto m = std::ranges::lower_bound(all, g.top_line, {}, &ScriptUi::Mark::line); m != all.end() && m->line < g.bottom() && m->line < lines; ++m) one(*m, m->line);
        }
        if (o)
            for (Set& set : o->sets)
                for (const LineSpan& run : views_[split].lines)
                    for (u64 l = run.first; l < run.last; ++l)
                        if (std::vector<ScriptUi::Mark>* all = set.lines.at(l))
                            for (ScriptUi::Mark& m : *all) one(m, l);
        g.decos = decos;
        if (notes.size() > had_notes) g.notes = notes;
        if (puts.size() > had_puts) {
            std::ranges::stable_sort(puts, [](const GridNote& a, const GridNote& b) { return a.line != b.line ? a.line < b.line : a.col < b.col; });
            g.inserts = puts;
        }
    }
}

// ---------------------------------------------------------------- the gutter, the soft wrap

// (The last fixed one put on the line wins, then the first provider's.)
u32 ScriptMarksFeature::sign(const Doc& d, u64 line) {
    ScriptUi* s = scripts_.script_ui();
    if (!s) return 0;
    const auto cell = [&](const ScriptUi::Mark& m) { return (frame_.font().glyph(m.sign) & (Font::kWide - 1)) | (m.sign_ink << kCellInkShift); };
    if (signs_doc_ != d.id || signs_made_ != s->marks_gen) {
        signs_doc_ = d.id;
        signs_made_ = s->marks_gen;
        signs_.clear();
        if (const auto it = s->marks.find(d.id); it != s->marks.end())
            for (const ScriptUi::Mark& m : it->second)
                if (m.sign) signs_.emplace_back(m.line, cell(m));
        std::ranges::stable_sort(signs_, {}, &std::pair<u64, u32>::first);
    }
    if (const auto it = std::ranges::upper_bound(signs_, line, {}, &std::pair<u64, u32>::first); it != signs_.begin() && (it - 1)->first == line) return (it - 1)->second;
    if (const auto it = of_.find(d.id); it != of_.end())
        for (Set& set : it->second->sets)
            if (const std::vector<ScriptUi::Mark>* all = set.lines.at(line))
                for (const ScriptUi::Mark& m : *all)
                    if (m.sign) return cell(m);
    return 0;
}

u64 ScriptMarksFeature::signs_gen() {
    const ScriptUi* s = scripts_.script_ui();
    return s ? s->marks_gen + gen_ : 0;
}

bool ScriptMarksFeature::sign_of(const Doc& d, u64 line, std::string* name, i64* ns) {
    ScriptUi* s = ui();
    if (!s) return false;
    *ns = 0;
    if (const auto it = s->marks.find(d.id); it != s->marks.end())
        for (const ScriptUi::Mark& m : it->second)
            if (m.sign && m.line == line) *ns = m.ns;  // (the last one's, as drawn)
    if (*ns) {
        const size_t n = static_cast<size_t>(*ns);
        *name = n <= s->namespaces.size() ? s->namespaces[n - 1] : std::string();
        return true;
    }
    if (const auto it = of_.find(d.id); it != of_.end())
        for (Set& set : it->second->sets)
            if (const std::vector<ScriptUi::Mark>* all = set.lines.at(line); all && std::ranges::any_of(*all, [](const ScriptUi::Mark& m) { return m.sign != 0; })) {
                const auto m = std::ranges::find(s->mark_sources, set.serial, &ScriptUi::MarkSource::serial);
                if (m == s->mark_sources.end()) return false;
                *name = m->id;
                return true;
            }
    return false;
}

std::vector<std::pair<u64, u32>> ScriptMarksFeature::puts(const Doc& d) {
    std::vector<std::pair<u64, u32>> out;
    ScriptUi* s = scripts_.script_ui();
    if (!s) return out;
    const auto one = [&](const ScriptUi::Mark& m, u64 line) {
        if (m.put.empty() || line >= d.ed.buf.line_count()) return;
        out.emplace_back(std::min(d.ed.buf.line_start(line) + m.col0, d.ed.line_end(line)), std::max<u32>(1, width_of(fit_text(m.put, kPutMost))));
    };
    if (const auto it = s->marks.find(d.id); it != s->marks.end())
        for (const ScriptUi::Mark& m : it->second) one(m, m.line);
    if (const auto it = of_.find(d.id); it != of_.end())
        for (Set& set : it->second->sets)
            set.lines.each([&](u64 line, const std::vector<ScriptUi::Mark>& all) {
                for (const ScriptUi::Mark& m : all) one(m, line);
            });
    std::ranges::sort(out);
    return out;
}

u64 ScriptMarksFeature::puts_key(const Doc& d) {
    const ScriptUi* s = scripts_.script_ui();
    if (!s || (!s->puts_gen && of_.find(d.id) == of_.end())) return 0;
    return (s->puts_gen << 32) + puts_gen_ + 1;
}

std::string ScriptMarksFeature::dump() {
    std::string out = "marks";
    const Doc* d = docs_.front_doc();
    ScriptUi* s = scripts_.script_ui();
    if (!d || !s) return out;
    const auto one = [&](u64 line, const ScriptUi::Mark& m) {
        out += " " + std::to_string(line + 1) + ":";
        if (m.sign) out += "[sign]";
        if (!m.note.empty()) out += "[note " + m.note + "]";
        if (!m.put.empty()) out += "[" + m.put + " at " + std::to_string(m.col0 + 1) + "]";
        if (m.kind) out += "[kind " + std::to_string(m.kind) + " at " + std::to_string(m.col0 + 1) + "-" + std::to_string(m.col1) + "]";
    };
    if (const auto it = s->marks.find(d->id); it != s->marks.end())
        for (const ScriptUi::Mark& m : it->second) one(m.line, m);
    if (const auto it = of_.find(d->id); it != of_.end())
        for (Set& set : it->second->sets)
            set.lines.each([&](u64 line, const std::vector<ScriptUi::Mark>& all) {
                for (const ScriptUi::Mark& m : all) one(line, m);
            });
    out += " | shown";
    for (const LineSpan& l : shown(d->id)) out += " " + std::to_string(l.first + 1) + "-" + std::to_string(l.last);
    return out + " | asked " + std::to_string(asked_lines_) + " lines in " + std::to_string(asked_runs_) + " runs";
}

}  // namespace blit
