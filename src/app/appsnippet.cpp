// Snippets (snippet.hpp reads them): a language server's completions that
// are snippets, and one's own from Lua (blit.snippet), put in with their
// tab stops. Tab goes to the next stop, Shift+Tab to the one before; a stop
// that is in more than one place has a caret in each (what is typed goes in
// at all of them); the stops still to come are marked. The last stop, or Esc,
// or Tab with the cursor gone from the snippet, ends it. A snippet put in at
// a stop of another (a call's arguments filled in with another call) is
// filled in first; at its last stop the outer one goes on from that stop.
// A script's snippet may have its body, and what goes in at a stop, worked
// out by a function as they are needed (ScriptAccess::script_snippet): what
// it gives for a stop is a snippet too, put in at the stop as one accepted
// there is.
#include <ctime>

#include <SDL3/SDL.h>

#include "appsnippet.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <random>

#include "applsp.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "postfix.hpp"
#include "render.hpp"
#include "scripthooks.hpp"
#include "snippet.hpp"
#include "strutil.hpp"
#include "vim.hpp"

namespace blit {

// A snippet being filled in: its stops, each as the editor's spans (which
// move with the text), and which stop the cursor is at.
struct SnippetsFeature::Run {
    u64 doc = 0;
    std::vector<std::vector<size_t>> stops;  // each stop's places: indices into Editor::spans
    std::vector<std::vector<std::string>> choices;
    size_t at = 0;
    size_t spans = 0;  // how many spans there are with its own (fewer: an undo dropped them, and it is over)
    size_t base = 0;   // where its own start in Editor::spans (those before are the outer snippet's)
    std::shared_ptr<Run> outer;  // the snippet it was put in at a stop of, to go back to
    // A script's: its number, what was selected, each stop's number, and
    // what its function gave there last (filled: it has been; whole: with
    // stops of its own, gone through since).
    u64 own = 0;
    std::string selected;
    bool through = false;  // (put in at a stop by its function, with no $0 of its own: past its last stop is the outer one's next)
    std::vector<u32> index;
    struct Given {
        bool filled = false, whole = false;
        std::string body;
    };
    std::vector<Given> given;
};

namespace {

std::string base_of(const std::string& path) { return std::string(path_base(path)); }

u64 random_bits() {
    std::random_device random;
    return static_cast<u64>(random()) << 32 | random();
}

}  // namespace

SnippetsFeature::SnippetsFeature(BufferAccess& docs, Status& status, Workspace& workspace, LspAccess& code, ScriptAccess& scripts, FrameAccess& frame,
                                 LayoutAccess& layout, InputAccess& input)
    : docs_(docs), status_(status), workspace_(workspace), code_(code), scripts_(scripts), frame_(frame), layout_(layout), input_(input) {}
SnippetsFeature::~SnippetsFeature() = default;

Doc& SnippetsFeature::front() { return *docs_.front_doc(); }

bool SnippetsFeature::live() {
    if (!run_) return false;
    if (run_->doc != front().id) return false;
    if (front().ed.spans.size() != run_->spans) {
        end();
        return false;
    }
    return true;
}

void SnippetsFeature::end() {
    if (!run_) return;
    if (Doc* d = docs_.find_doc(run_->doc)) d->ed.spans.clear();
    run_.reset();
    status_.redraw();
}

// The snippet in front done: the one it was put in goes on, at the stop it
// was put in at (its places have moved with the text), or, with none,
// that is the end.
void SnippetsFeature::pop() {
    if (!run_ || !run_->outer) return end();
    Doc* d = docs_.find_doc(run_->doc);
    if (!d || d->ed.spans.size() < run_->base) return end();
    d->ed.spans.resize(run_->base);
    run_ = run_->outer;
    for (Editor::Span& s : d->ed.spans) s.sticky = false;
    for (const size_t i : run_->stops[run_->at]) d->ed.spans[i].sticky = true;  // (what is typed at its edges still its)
    status_.redraw();
}

// A snippet's body to go in place of [from, to): its variables filled in
// (`selected`: what TM_SELECTED_TEXT is), indented as the line is.
Snippet SnippetsFeature::read(std::string_view body, u64 from, u64 to, const std::string& selected) {
    Doc& d = front();
    Editor& ed = d.ed;
    const u64 line = ed.buf.line_of(from), start = ed.buf.line_start(line);
    const std::string line_text = ed.buf.text(start, ed.line_end(line) - start);
    std::string lead;
    for (const char c : line_text) {
        if ((c != ' ' && c != '\t') || start + lead.size() >= from) break;
        lead += c;
    }
    const std::string full = d.ed.path.empty() ? std::string() : full_path(d.ed.path);
    auto vars = [&](std::string_view name, std::string* value) {
        const std::time_t now = std::time(nullptr);
        std::tm t{};
        localtime_r(&now, &t);
        char buf[16];
        auto two = [&](int n) {
            std::snprintf(buf, sizeof buf, "%02d", n);
            return std::string(buf);
        };
        if (name == "TM_SELECTED_TEXT") *value = selected;
        else if (name == "TM_CURRENT_LINE") *value = line_text;
        else if (name == "TM_CURRENT_WORD") *value = ed.buf.text(from, to - from);
        else if (name == "TM_LINE_INDEX") *value = std::to_string(line);
        else if (name == "TM_LINE_NUMBER") *value = std::to_string(line + 1);
        else if (name == "TM_FILENAME") *value = base_of(full);
        else if (name == "TM_FILENAME_BASE") *value = base_of(full).substr(0, base_of(full).rfind('.'));
        else if (name == "TM_DIRECTORY") *value = full.substr(0, full.find_last_of('/'));
        else if (name == "TM_FILEPATH") *value = full;
        else if (name == "CLIPBOARD") {
            *value = input_.clip_get();
        } else if (name == "CURRENT_YEAR") *value = std::to_string(t.tm_year + 1900);
        else if (name == "CURRENT_YEAR_SHORT") *value = two(t.tm_year % 100);
        else if (name == "CURRENT_MONTH") *value = two(t.tm_mon + 1);
        else if (name == "CURRENT_DATE") *value = two(t.tm_mday);
        else if (name == "CURRENT_HOUR") *value = two(t.tm_hour);
        else if (name == "CURRENT_MINUTE") *value = two(t.tm_min);
        else if (name == "CURRENT_SECOND") *value = two(t.tm_sec);
        else if (name == "LINE_COMMENT") *value = input_.comment_left();
        else if (name == "BLOCK_COMMENT_START" || name == "BLOCK_COMMENT_END") {
            std::string open, close;
            if (!input_.comment_block(&open, &close)) return false;
            *value = name == "BLOCK_COMMENT_START" ? open : close;
        } else if (name == "UUID") *value = uuid_text(random_bits(), random_bits());
        else if (name == "RANDOM") *value = std::format("{:06}", random_bits() % 1'000'000);
        else if (name == "RANDOM_HEX") *value = std::format("{:06x}", random_bits() & 0xFFFFFF);
        else if (name == "WORKSPACE_NAME" || name == "WORKSPACE_FOLDER") {
            std::string root = layout_.panel_root_dir();
            if (root.empty()) root = workspace_.build_root();
            if (root.empty()) return false;
            *value = name == "WORKSPACE_NAME" ? base_of(root) : root;
        }
        else return false;
        return true;
    };
    Snippet s = parse_snippet(body, vars);
    indent_snippet(s, lead, input_.indent_unit());
    if (ed.crlf()) crlf_snippet(s);
    return s;
}

// What a script's function is told: where the snippet is.
ScriptSnippetAsk SnippetsFeature::asking(u64 at, const std::string& selected) {
    const Doc& d = front();
    ScriptSnippetAsk ask;
    ask.doc = d.id;
    ask.file = d.ed.path.empty() ? std::string() : full_path(d.ed.path);
    ask.lang = docs_.front_language();
    ask.selection = selected;
    ask.line = d.ed.buf.line_of(at);
    ask.col = at - d.ed.buf.line_start(ask.line);
    return ask;
}

// A snippet in place of [from, to), then the cursor to its first stop.
void SnippetsFeature::expand(std::string_view given, u64 from, u64 to, const std::string& selected, u64 own) {
    if (front().read_only || docs_.vendor_refuse(front())) return;
    std::string body(given);
    const u64 doc = front().id, rev = front().ed.revision();
    if (own) {
        const ScriptUi* s = scripts_.script_ui();
        const auto it = s ? std::ranges::find(s->snippets, own, &ScriptUi::OwnSnippet::id) : decltype(s->snippets.begin()){};
        if (s && it != s->snippets.end() && it->body_fn != kNoRef && !scripts_.script_snippet(own, -1, asking(from, selected), &body)) return;
        if (front().id != doc || front().ed.revision() != rev) return status_.notify("The snippet was not put in: its function changed the file");
    }
    Doc& d = front();
    Editor& ed = d.ed;
    // Inside the stop of a snippet under way (not its last): that one is
    // kept, to go on with once this one is done.
    std::shared_ptr<Run> outer;
    if (live() && run_->at + 1 < run_->stops.size())
        for (const size_t i : run_->stops[run_->at])
            if (from >= ed.spans[i].a && to <= ed.spans[i].b) outer = run_;
    if (!outer) end();
    // At every caret, where there are several, that has the same text by it:
    // a stop is then in each one's copy, the primary's first.
    Snippet s;
    std::vector<u64> starts;  // (of the copies)
    std::vector<Snippet> copies;
    if (ed.multi() && !ed.has_selection() && from <= ed.cursor() && ed.cursor() <= to) {
        const std::string before = ed.buf.text(from, ed.cursor() - from), after = ed.buf.text(ed.cursor(), to - ed.cursor());
        size_t primary = 0;
        ed.each_caret([&] {
            const auto [start, end] = ed.same_around(before, after);
            if (ed.on_primary()) primary = copies.size();
            copies.push_back(read(body, start, end, selected));
            starts.push_back(start);
            ed.replace(start, end, copies.back().text);
        });
        std::swap(copies[0], copies[primary]);
        std::swap(starts[0], starts[primary]);
        ed.clear_carets();
        s = copies[0];
        from = starts[0];
    } else {
        s = read(body, from, to, selected);
        ed.clear_carets();
        ed.replace(from, to, s.text);
        copies = {s};
        starts = {from};
    }
    const bool only_end = s.stops.size() == 1 && s.stops[0].spans.size() == 1;
    if (only_end && !own) {  // (nothing to fill in: the cursor where it ends)
        ed.move_to(from + s.stops[0].spans[0].start, false);
        for (size_t i = 1; i < copies.size(); ++i) {
            const u64 at = starts[i] + copies[i].stops[0].spans[0].start;
            ed.add_caret({at, at, ~0u});
        }
        docs_.cursor_shown();
        return;
    }
    run_ = std::make_shared<Run>();
    Run& r = *run_;
    r.doc = d.id;
    r.outer = outer;
    r.own = own;
    r.selected = selected;
    if (!outer) ed.spans.clear();
    r.base = ed.spans.size();
    for (size_t k = 0; k < s.stops.size(); ++k) {
        const Snippet::Stop& st = s.stops[k];
        std::vector<size_t> places;
        for (size_t i = 0; i < copies.size(); ++i)
            for (const Snippet::Span& sp : copies[i].stops[k].spans) {
                places.push_back(ed.spans.size());
                ed.spans.push_back({starts[i] + sp.start, starts[i] + sp.end, false});
            }
        r.stops.push_back(std::move(places));
        r.choices.push_back(st.choices);
        r.index.push_back(st.index);
    }
    r.given.resize(r.stops.size());
    r.spans = ed.spans.size();
    go(0);
}

// The stop the cursor has come to, given what its function makes of the
// rest of the snippet, where it has one: in each of its places, in place of
// what is there. What gives the same as when it was last here is left as it
// was filled in then. True: the cursor is where it belongs already (in the
// stops of what was put in, or there is no snippet any more).
bool SnippetsFeature::fill_in(size_t k) {
    const std::shared_ptr<Run> r = run_;
    if (!r->own) return false;
    const auto at = [&](size_t stop) { return front().ed.spans[r->stops[stop][0]]; };
    const auto text = [&](size_t stop) { return front().ed.buf.text(at(stop).a, at(stop).b - at(stop).a); };
    ScriptSnippetAsk ask = asking(at(k).a, r->selected);
    for (size_t j = 0; j < r->stops.size(); ++j) ask.stops.emplace_back(r->index[j], text(j));
    ask.text = text(k);
    std::string body;
    const u64 rev = front().ed.revision();
    const bool gave = scripts_.script_snippet(r->own, r->index[k], ask, &body);
    if (run_ != r || !live()) return true;
    if (!gave) return false;
    if (front().ed.revision() != rev) return end(), status_.notify("The snippet ended: its function changed the file"), true;
    Run::Given& was = r->given[k];
    if (was.filled && was.body == body) {
        if (!was.whole) return false;
        front().ed.clear_carets();  // (gone through already: past it, not all of it chosen)
        front().ed.move_to(at(k).b, false);
        docs_.cursor_shown();
        status_.redraw();
        return true;
    }
    was = {true, false, body};
    const Editor::Span first = at(k);
    if (k + 1 == r->stops.size()) {  // (the last: the snippet is over, and what goes there is one of its own)
        pop();
        expand(body, first.a, first.b, r->selected);
        return true;
    }
    const Snippet s = read(body, first.a, first.b, r->selected);
    if (r->stops[k].size() == 1 && s.stops.size() > 1) {
        was.whole = true;
        expand(body, first.a, first.b, r->selected);
        if (run_ && run_->outer == r) run_->through = !s.ends;
        return true;
    }
    for (const size_t i : r->stops[k]) front().ed.replace(front().ed.spans[i].a, front().ed.spans[i].b, s.text);
    return false;
}

bool SnippetsFeature::step(const std::string* typed) {
    if (!live()) return false;
    Editor& ed = front().ed;
    if (typed) ed.each_caret([&] { ed.insert(*typed); });
    if (live()) go(run_->at + 1);
    return live();
}

// The cursor to a stop: its placeholder selected (with Vim, in Insert mode,
// so that what is typed takes its place), a caret in each of its places; a
// choice's stop offers its choices. The last stop ends the snippet.
void SnippetsFeature::go(size_t k) {
    if (!run_) return;
    Run& r = *run_;
    Editor& ed = front().ed;
    k = std::min(k, r.stops.size() - 1);
    const size_t was = r.at;
    r.at = k;
    for (size_t i = r.base; i < ed.spans.size(); ++i) ed.spans[i].sticky = false;  // (an outer snippet's stop keeps growing with what is typed in this one)
    for (const size_t i : r.stops[k]) ed.spans[i].sticky = true;
    if (workspace_.config().modal) {
        docs_.vim_attach();
        if (input_.vim_engine().visual()) input_.vim_engine().keys(ed, "<Esc>");
        if (input_.vim_engine().mode() != Vim::kInsert) input_.vim_engine().keys(ed, "i");
        input_.vim_after(Vim::kHandled);
    }
    const bool back = k < was;
    if (r.through && r.outer && k + 1 == r.stops.size()) {
        pop();
        return go(run_ ? run_->at + 1 : 0);
    }
    if (fill_in(k)) return;
    // (One its function leaves empty is passed over.)
    if (r.given[k].filled && r.given[k].body.empty() && k + 1 < r.stops.size() && !(back && k == 0)) return go(back ? k - 1 : k + 1);
    ed.clear_carets();
    const Editor::Span first = ed.spans[r.stops[k][0]];
    ed.set_caret({first.b, first.a, ~0u});
    for (size_t j = 1; j < r.stops[k].size(); ++j) {
        const Editor::Span& sp = ed.spans[r.stops[k][j]];
        ed.add_caret({sp.b, sp.a, ~0u});
    }
    const bool last = k + 1 == r.stops.size();
    std::vector<std::string> choices = r.choices[k];
    if (last) pop();
    docs_.cursor_shown();
    status_.redraw();
    if (!last && choices.size() > 1)
        status_.choose("Choice", choices, [this, choices](int i) {
            if (i < 0 || static_cast<size_t>(i) >= choices.size()) return;
            Editor& e = front().ed;
            e.each_caret([&] { e.insert(choices[static_cast<size_t>(i)]); });
            status_.redraw();
        });
}

// Tab and Shift+Tab within a snippet; Tab after one of one's own triggers
// (the longest that ends at the cursor, starting a word) puts it in.
bool SnippetsFeature::key(const SDL_KeyboardEvent& k) {
    if (k.key != SDLK_TAB || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    Doc& d = front();
    if (d.read_only || d.vendor_locked() || d.drawn_over() || status_.find_open() || layout_.panel_has_keyboard()) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    Editor& ed = d.ed;
    if (live()) {
        u64 lo = ~0ull, hi = 0;
        for (const Editor::Span& s : ed.spans) lo = std::min(lo, s.a), hi = std::max(hi, s.b);
        if (ed.cursor() >= lo && ed.cursor() <= hi) {
            if (!shift) go(run_->at + 1);
            else if (run_->at > 0) go(run_->at - 1);
            else if (run_->outer) {  // (its first: on back in the one it was put in at a stop of)
                pop();
                if (run_ && run_->at > 0) go(run_->at - 1);
            }
            return true;
        }
        end();  // (the cursor has left it)
    }
    if (shift || ed.has_selection() || ed.multi() || !scripts_.script_ui()) return false;
    if (workspace_.config().modal) {
        docs_.vim_attach();
        if (input_.vim_engine().mode() != Vim::kInsert) return false;
    }
    const std::string lang = docs_.code_language();
    const u64 cur = ed.cursor();
    const std::string before = ed.buf.text(cur > 64 ? cur - 64 : 0, std::min<u64>(cur, 64));
    const ScriptUi::OwnSnippet* best = nullptr;
    for (const ScriptUi::OwnSnippet& s : scripts_.script_ui()->snippets) {
        if (s.trigger.empty() || !before.ends_with(s.trigger) || (best && best->trigger.size() >= s.trigger.size())) continue;
        if (!s.langs.empty() && std::ranges::find(s.langs, lang) == s.langs.end()) continue;
        const size_t at = before.size() - s.trigger.size();
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        if (at > 0 && word(before[at - 1]) && word(s.trigger.front())) continue;  // (inside a longer word)
        best = &s;
    }
    if (!best) return false;
    code_.lsp_pop(LspFeature::kPopAll);
    const std::string body = best->body;  // (a function it calls may change the list)
    expand(body, cur - best->trigger.size(), cur, {}, best->id);
    return true;
}

// One's own snippets for a language, as completions (where no server completes).
void SnippetsFeature::items(const std::string& lang, std::vector<CompletionItem>* out) {
    if (!scripts_.script_ui()) return;
    for (const ScriptUi::OwnSnippet& sn : scripts_.script_ui()->snippets) {
        if (sn.trigger.empty() || (!sn.langs.empty() && std::ranges::find(sn.langs, lang) == sn.langs.end())) continue;
        CompletionItem it;
        it.label = it.filter = sn.trigger;
        it.insert = sn.body;  // ("": a function gives it as it goes in)
        it.own = sn.id;
        it.snippet = true;
        it.kind = 15;  // (Snippet)
        it.detail = sn.desc.empty() ? "snippet" : sn.desc;
        out->push_back(std::move(it));
    }
}

void SnippetsFeature::postfix(u64 at, std::vector<CompletionItem>* out, size_t* members) {
    out->clear();
    *members = 0;
    Doc& d = front();
    if (!workspace_.config().postfix_completion || d.read_only || d.drawn_over() || d.ed.multi()) return;
    char dot = 0;
    if (at == 0 || d.ed.buf.read(at - 1, &dot, 1) != 1 || dot != '.') return;
    // (Read from the file's start, to know a string or a comment; half a megabyte of it at most, from a line's start.)
    constexpr u64 kMost = 512u << 10;
    // (In a note's cell, from the cell's.)
    u64 first = 0, last = 0;
    docs_.code_around(at, &first, &last);
    const u64 from = std::max(first, at > kMost ? d.ed.buf.line_start(d.ed.buf.line_of(at - kMost) + 1) : 0);
    if (from >= at) return;
    std::vector<PostfixTemplate> own;
    if (scripts_.script_ui())
        for (const ScriptUi::OwnPostfix& p : scripts_.script_ui()->postfixes) own.push_back(p.what);
    std::vector<PostfixOffer> offers = postfix_offers(d.ed.buf.text(from, at - from), docs_.code_language(), own);
    std::ranges::stable_partition(offers, [](const PostfixOffer& o) { return !o.member; });
    // (A ; right after the cursor is a statement's own: `a.ret;` is not "return a;;".)
    char after = 0;
    const u64 cur = d.ed.cursor();
    const bool semicolon = d.ed.buf.read(cur, &after, 1) == 1 && after == ';';
    for (PostfixOffer& o : offers) {
        CompletionItem it;
        it.label = it.filter = o.name;
        it.detail = o.desc.empty() ? "postfix" : std::move(o.desc);
        Snippet s = parse_snippet(o.body);  // (beside the list: what it makes)
        indent_snippet(s, {}, "    ");
        it.doc = std::move(s.text);
        it.insert = std::move(o.body);
        it.snippet = true;
        it.kind = 15;  // (Snippet)
        it.replace_from = from + o.from;
        it.replace_tail = o.statement && semicolon ? 1 : 0;
        it.postfix = true;
        it.also = std::move(o.also);
        *members += o.member;
        out->push_back(std::move(it));
    }
}

// One's own snippets for the file in front, to choose from; the one chosen
// goes in place of what is selected (its TM_SELECTED_TEXT).
void SnippetsFeature::pick() {
    if (docs_.vendor_refuse(front())) return;
    if (!scripts_.script_ui() || front().read_only) return;
    const std::string lang = docs_.code_language();
    std::vector<const ScriptUi::OwnSnippet*> mine;
    for (const ScriptUi::OwnSnippet& s : scripts_.script_ui()->snippets)
        if (s.langs.empty() || std::ranges::find(s.langs, lang) != s.langs.end()) mine.push_back(&s);
    if (mine.empty()) return status_.notify("No snippets for this language (blit.snippet makes them)");
    std::vector<std::string> items;
    std::vector<std::pair<u64, std::string>> bodies;  // (copies: the list may change before one is chosen)
    for (const ScriptUi::OwnSnippet* s : mine) {
        items.push_back(s->trigger + (s->desc.empty() ? std::string() : "  " + s->desc));
        bodies.emplace_back(s->id, s->body);
    }
    status_.choose("Snippet", std::move(items), [this, bodies](int i) {
        if (i < 0 || static_cast<size_t>(i) >= bodies.size()) return;
        Editor& ed = front().ed;
        if (workspace_.config().modal) {
            docs_.vim_attach();
            u64 lo = 0, hi = 0;
            if (input_.vim_selected(&lo, &hi)) {  // (Visual mode's selection is what it goes over)
                input_.vim_engine().keys(ed, "<Esc>");
                ed.move_to(lo, false);
                ed.move_to(hi, true);
            }
        }
        expand(bodies[static_cast<size_t>(i)].second, ed.sel_min(), ed.sel_max(), ed.selection_text(), bodies[static_cast<size_t>(i)].first);
    });
}

// The stops still to come (and those passed), each place marked as a
// search match is.
void SnippetsFeature::marks(FrameDesc& fd) {
    if (frame_.focus_view() >= fd.view_count || !live()) return;
    const Editor& ed = front().ed;
    GridSpec& g = fd.views[frame_.focus_view()].grid;
    decos_.assign(g.decos.begin(), g.decos.end());
    const Buffer& b = ed.buf;
    for (size_t k = 0; k + 1 < run_->stops.size(); ++k) {
        if (k == run_->at) continue;
        for (const size_t i : run_->stops[k]) {
            const Editor::Span& s = ed.spans[i];
            if (s.b <= s.a) continue;
            const u64 l0 = b.line_of(s.a), l1 = b.line_of(s.b);
            for (u64 l = std::max(l0, g.top_line); l <= l1 && l < g.bottom(); ++l) {
                const u32 c0 = l == l0 ? ed.col_between(b.line_start(l), s.a) : 0;
                const u32 c1 = l == l1 ? ed.col_between(b.line_start(l), s.b) : ed.col_between(b.line_start(l), ed.line_end(l));
                decos_.push_back({l, c0, c1, kDecoMatch});
            }
        }
    }
    g.decos = decos_;
    fd.views[frame_.focus_view()].match_radius = frame_.look().sel;
}

// The snippet under way, for the tests: each stop's places as line:column
// (from 1) ranges, the one the cursor is at in brackets; or none.
std::string SnippetsFeature::dump() {
    if (!live()) return "no snippet";
    const Editor& ed = front().ed;
    auto place = [&](u64 off) {
        const u64 l = ed.buf.line_of(off);
        return std::to_string(l + 1) + ":" + std::to_string(ed.col_between(ed.buf.line_start(l), off) + 1);
    };
    std::string out;
    for (size_t k = 0; k < run_->stops.size(); ++k) {
        std::string stop;
        for (const size_t i : run_->stops[k]) stop += (stop.empty() ? "" : ",") + place(ed.spans[i].a) + "-" + place(ed.spans[i].b);
        out += (out.empty() ? "" : " ") + (k == run_->at ? "[" + stop + "]" : stop);
    }
    return out;
}

}  // namespace blit
