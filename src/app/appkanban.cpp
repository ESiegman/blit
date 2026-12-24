// The project board (appkanban.hpp): what it shows read off the main thread
// (the comments and the Markdown files with tasks as git grep finds them,
// the decision records, the notes their index says have tasks), the columns
// painted over a few lines of text that say what is on show and what is
// chosen, and a card's move made as an edit to its file.
#include "appkanban.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <utility>

#include "appnotes.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "finder.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "mainqueue.hpp"
#include "notefiles.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

constexpr u32 kPainted = 5;  // the line the columns start at
constexpr u8 kAccentStyle = 3, kMutedStyle = 4;
constexpr const char* kDot = " \xC2\xB7 ";
constexpr const char* kBetween = ":files:\n";  // (between what the two commands say: a line of its own, which no file's name starts)
constexpr u64 kMostText = 16u << 20;
constexpr size_t kMostHeard = 1000;  // (folders: the system has a limit of them)
constexpr u64 kLate = 20'000'000'000ull;  // (an answer this late is not waited for: asked again)

std::string counted(size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

}  // namespace

// What is read of a project, on its way through the workers.
struct KanbanFeature::Read {
    std::string root, project, today;
    std::vector<std::string> skip;            // (search.vendor's: code that is not the project's own)
    std::map<std::string, std::string> open;  // the files with changes not saved: their text
    std::vector<KanbanCard> comments;
    std::vector<KanbanText> texts;
    std::vector<KanbanDecision> decisions;
    std::vector<KanbanCard> tasks;
    u32 others = 0;

    bool text_of(const std::string& path, std::string* out, std::stop_token stop) const {
        if (const auto it = open.find(path); it != open.end()) return *out = it->second, true;
        std::string why;
        return fs_read_whole(path, out, &why, kMostText, stop);
    }
    bool skipped(const std::string& rel) const {
        return std::ranges::any_of(skip, [&](const std::string& g) { return FindScope::matches(g, rel); });
    }
    void read_project(const std::string& said, std::stop_token stop);
    void read_decisions(std::stop_token stop);
};

void KanbanFeature::Read::read_project(const std::string& said, std::stop_token stop) {
    size_t cut = said.starts_with(kBetween) ? 0 : said.find(std::string("\n") + kBetween);
    cut = cut == std::string::npos ? said.size() : cut ? cut + 1 : 0;
    const auto comment = [&](TodoItem& t) {
        if ((!note_file(t.path) || t.page) && !skipped(t.path)) comments.push_back(kanban_comment(root, std::move(t)));
    };
    for (TodoItem& t : todo_read(std::string_view(said).substr(0, cut)))
        if (!open.contains(root + "/" + t.path)) comment(t);
    std::set<std::string> files;
    if (cut < said.size())
        for (const std::string_view f : str_split(std::string_view(said).substr(cut + std::string_view(kBetween).size()), '\n'))
            if (!f.empty()) files.emplace(f);
    for (const auto& [path, text] : open) {
        if (!path.starts_with(root + "/")) continue;
        const std::string rel = path.substr(root.size() + 1);
        for (TodoItem& t : todo_in(rel, text)) comment(t);
        if (note_file(rel) && !rel.starts_with(".github/")) files.insert(rel);
    }
    for (const std::string& f : files) {
        KanbanText t{root + "/" + f, f, {}, {}, {}};
        if (!stop.stop_requested() && !skipped(f) && text_of(t.path, &t.text, stop)) texts.push_back(std::move(t));
    }
    read_decisions(stop);
}

void KanbanFeature::Read::read_decisions(std::stop_token stop) {
    std::set<int> have;
    for (const char* folder : kDecisionFolders)
        for (const FsEntry& e : fs_list(root + "/" + folder)) {
            const int n = e.dir ? -1 : decision_number(e.name);
            KanbanDecision d;
            d.path = root + "/" + folder + "/" + e.name;
            std::string text;
            if (n < 0 || stop.stop_requested() || have.contains(n) || !text_of(d.path, &text, stop)) continue;
            have.insert(n);
            d.is = decision_read(text, n);
            decisions.push_back(std::move(d));
        }
}

// ---------------------------------------------------------------- read

void KanbanFeature::open() {
    const std::string* folder = workspace_.open_folder();
    const std::string root = notes_.own_window() ? notes_.folder() : folder ? *folder : std::string();
    if (root.empty()) return status_.notify("Open a folder first: the board is of the project in it", 1);
    if (root != root_) {
        root_ = root;
        board_ = {}, read_once_ = false, col_ = at_ = left_ = 0, others_ = 0;
        chosen_.clear(), filter_.clear(), top_.clear();
    }
    if (Doc* const d = panels_.view_open(&doc_, "Project board")) d->no_numbers = d->no_minimap = true;
    read();
    lay();
}

// The tabs with changes not saved, and what the notes' index has heard: another number once either is another.
u64 KanbanFeature::stamp() const {
    u64 n = notes_.changes();
    for (const Doc* d : docs_.open_docs())
        if (d->title.empty() && d->ed.modified()) n = (n ^ d->id) * 0x100000001B3ull + d->ed.buf.generation() + 1;
    return n;
}

void KanbanFeature::read() {
    if (asked_ != told_ && now_ns() - asked_ns_ < kLate) return void(again_ = true);
    stale_ = again_ = false;
    stamp_ = stamp();
    asked_ns_ = now_ns();
    const u64 asked = ++asked_;
    const auto r = std::make_shared<Read>();
    r->root = root_, r->project = std::string(path_base(root_)), r->today = note_today();
    r->skip = workspace_.config().vendor_globs;
    for (Doc* d : docs_.open_docs())
        if (d->title.empty() && !d->ed.path.empty() && d->ed.modified() && d->has_own_text() && d->ed.buf.size() < kMostText) r->open[is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path)] = d->ed.buf.text(0, d->ed.buf.size());
    // (On a worker, or where another machine's files are read.)
    const auto run = [this, asked, r](std::function<void(std::stop_token)> work) {
        auto job = [this, asked, r, work = std::move(work)](std::stop_token stop) -> std::function<void()> {
            work(stop);
            return [this, asked, r] { read_notes(asked, r); };
        };
        if (!is_remote(r->root)) tasks_.job(std::move(job));
        else if (!tasks_.remote_errand(std::move(job))) told_ = asked_;
    };
    if (notes_.own_window()) return run([r](std::stop_token stop) { r->read_decisions(stop); });
    std::string host, there;
    const std::string dir = split_remote(root_, &host, &there) ? there : root_;
    const bool git = !workspace_.git_root().empty();
    tasks_.host_run(host, {"sh", "-c", todo_command(git) + "; echo :files:; " + kanban_files_command(git)}, dir, [asked, this, run, r](int, const std::string& out, const std::string&) {
        if (asked != asked_) return;
        run([r, out](std::stop_token stop) { r->read_project(out, stop); });
    }, true);
}

// The notes with tasks, if any are to be shown: this is all the board asks
// of their index. Then the cards made of every task.
void KanbanFeature::read_notes(u64 asked, std::shared_ptr<Read> r) {
    if (asked != asked_) return;
    const std::string folder = notes_.folder();
    const bool own = notes_.own_window(), all = own || from_ == From::kAll;
    auto cards = [r] { r->tasks = kanban_tasks(r->texts, r->today, &r->others); };
    NotesIndex* const index = from_ == From::kNone || folder.empty() || is_remote(folder) || fs_kind(folder) != 2 ? nullptr : notes_.index();
    if (!index || !read_once_) {
        // (The project's own at once, the first time: a large notes folder takes a while to read.)
        auto now = std::make_shared<Read>(*r);
        tasks_.job([this, asked, now, last = !index](std::stop_token) -> std::function<void()> {
            now->tasks = kanban_tasks(now->texts, now->today, &now->others);
            return [this, asked, now, last] { take(asked, *now, last); };
        });
        if (!index) return;
    }
    auto ask = [this, asked, r, folder, all, cards, main = tasks_.main_queue().handle()](NotesDb* db) {
        std::set<std::string> paths, had;
        for (const KanbanText& t : r->texts) had.insert(t.path);
        if (db)
            for (NoteTaskIn& t : db->tasks(false)) paths.insert(std::move(t.path));
        for (const std::string& p : paths) {
            KanbanText t{folder + "/" + p, p, {}, all ? std::string() : r->project, all ? std::string() : r->root};
            if (!note_is_template(p) && !had.contains(t.path) && r->text_of(t.path, &t.text, {})) r->texts.push_back(std::move(t));
        }
        cards();
        main.post([this, asked, r] { take(asked, *r, true); });
    };
    index->read([this, asked, ask = std::move(ask), index, main = tasks_.main_queue().handle()] {
        main.post([this, asked, ask, index] {
            if (asked == asked_ && notes_.index() == index) index->look_up(ask);
        });
    });
}

void KanbanFeature::take(u64 asked, Read& r, bool last) {
    if (asked != asked_ || r.root != root_) return;
    board_.cards = std::move(r.comments);
    board_.cards.insert(board_.cards.end(), std::make_move_iterator(r.tasks.begin()), std::make_move_iterator(r.tasks.end()));
    board_.decisions = std::move(r.decisions);
    others_ = r.others;
    read_once_ = true;
    if (last) told_ = asked;
    // (Where another program may add one: beside those there are.)
    std::set<std::string> folders;
    for (const KanbanCard& c : board_.cards)
        if (folders.size() < kMostHeard && c.path.starts_with(root_ + "/")) folders.insert(parent_of(c.path));
    for (const KanbanDecision& d : board_.decisions) folders.insert(parent_of(d.path));
    workspace_.hear_folders({folders.begin(), folders.end()});
    lay();
    if (last && again_) read();
}

std::string KanbanFeature::key_of(size_t col, size_t at) const {
    if (at >= rows(col)) return {};
    if (decisions_at(col)) return board_.decisions[at].path;
    const KanbanCard& c = board_.cards[board_.columns[col].cards[at]];
    return c.path + "\n" + c.comment.kind + "\n" + c.text;
}

// The columns made again; the card chosen is the same one, wherever it is now.
void KanbanFeature::lay() {
    const std::string was = chosen_;
    const size_t line = card() ? card()->line : 0;
    kanban_lay(&board_, filter_);
    col_ = std::min(col_, count() - 1);
    if (!was.empty()) {
        size_t best = ~size_t{0};
        for (size_t c = 0; c < count(); ++c)
            for (size_t i = 0; i < rows(c); ++i) {
                if (key_of(c, i) != was) continue;
                // (Two may say the same: the one nearest to where it was.)
                const size_t at = decisions_at(c) ? 0 : board_.cards[board_.columns[c].cards[i]].line, away = at > line ? at - line : line - at;
                if (away < best) best = away, col_ = c, at_ = i;
            }
        // (No more there, or filtered out, and nothing else in its column: the first there is.)
        for (size_t c = 0; best == ~size_t{0} && !rows(col_) && c < board_.columns.size(); ++c)
            if (rows(c)) col_ = c, at_ = 0;
    }
    choose(col_, at_);
}

void KanbanFeature::choose(size_t col, size_t at) {
    const std::string was = std::exchange(chosen_, {});
    const size_t from = col_;
    col_ = std::min(col, count() - 1);
    at_ = rows(col_) ? std::min(at, rows(col_) - 1) : 0;
    chosen_ = key_of(col_, at_);
    follow_ = follow_ || chosen_ != was || col_ != from;  // (read again with the same one chosen, it stays scrolled as it is)
    fill();
}

const KanbanCard* KanbanFeature::card() const {
    return col_ < board_.columns.size() && at_ < rows(col_) && board_.columns[col_].cards[at_] < board_.cards.size() ? &board_.cards[board_.columns[col_].cards[at_]] : nullptr;
}

const KanbanDecision* KanbanFeature::decision() const { return decisions_at(col_) && at_ < rows(col_) ? &board_.decisions[at_] : nullptr; }

// ---------------------------------------------------------------- the lines at its top

void KanbanFeature::fill() {
    if (!panels_.tab_open(doc_)) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    const auto line = [&](const std::string& s, u8 as) {
        if (!off.empty()) text += '\n';
        off.push_back(static_cast<u32>(text.size())), style.push_back(as);
        text += s;
    };
    size_t shown = 0, done = 0;
    for (const KanbanColumn& c : board_.columns) (c.state == kKanbanDone ? done : shown) += c.cards.size();
    line(std::string(path_base(root_)) + kDot + (read_once_ ? std::to_string(shown) + " to do" + kDot + std::to_string(done) + " done" : "Reading\xE2\x80\xA6"), kAccentStyle);
    line(std::string("hjkl choose") + kDot + "HL move" + kDot + "m move to\xE2\x80\xA6" + kDot + "Enter open" + kDot + "/ filter" + (notes_.own_window() ? "" : std::string(kDot) + "n notes") + kDot + "u undo" + kDot + "r read", kMutedStyle);
    std::string what = filter_.empty() ? std::string() : "Only: " + filter_ + " (Esc: all)";
    if (!notes_.own_window()) {
        what += what.empty() ? "" : kDot;
        if (from_ == From::kNone) what += "Without the notes' tasks";
        else if (from_ == From::kAll) what += "With every task in the notes";
        else what += "With the notes' tasks about " + std::string(path_base(root_)) + (others_ ? " (" + counted(others_, "other is", "others are") + " left out)" : "");
    }
    line(what, kMutedStyle);
    // The one chosen in full, as its card may not have the room.
    std::string said;
    if (const KanbanCard* const c = card()) {
        said = (c->text.empty() ? c->comment.kind : c->text) + kDot + c->shown + ":" + std::to_string(c->line + 1);
        if (!c->todo.why.empty()) said += kDot + c->todo.why;
    } else if (const KanbanDecision* const d = decision()) {
        said = "ADR-" + std::to_string(d->is.number) + " " + d->is.title + kDot + (d->is.status.empty() ? "it does not say its status" : d->is.status) + kDot + (d->open ? counted(d->open, "open card is", "open cards are") + " about it" : "no open card is about it");
    } else if (read_once_ && board_.cards.empty()) {
        said = "Nothing yet: a comment \"TODO: what to do\" in the code is a card, and so is a task \"- [ ] what to do\" in a Markdown file or a note about the project";
    }
    line(said, 0);
    while (std::ranges::count(text, '\n') < static_cast<i64>(kPainted)) text += '\n';
    panels_.view_fill(doc_, std::move(text), std::move(off), std::move(style), 0, 0);
    status_.redraw();
}

// ---------------------------------------------------------------- moved, opened

void KanbanFeature::move(std::string state) {
    const KanbanCard* const c = card();
    if (!c || state.empty() || state == c->state) return;
    const KanbanCard was = *c;
    std::string text, why;
    const Doc* open = nullptr;
    for (const Doc* d : docs_.open_docs())
        if (d->title.empty() && !d->ed.path.empty() && (is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path)) == was.path) open = d;
    if (open) text = open->ed.buf.text(0, open->ed.buf.size());
    else if (!fs_read_whole(was.path, &text, &why, kMostText, {})) return status_.notify(was.shown + " could not be read: " + why, 2);
    const std::string today = note_today();
    const std::optional<KanbanMove> m = kanban_move(text, was, state, today);
    if (!m) {
        status_.notify("That card has changed in " + was.shown + ": the board is read again", 1);
        return read();
    }
    LspWorkspaceEdit e;
    e.utf16 = false;
    e.files.push_back({was.path, {{m->line, m->from, m->line, m->to, m->put}}});
    EditHow how;
    how.what = "the card's move";
    how.save = how.keep = true;
    if (!code_.lsp_apply(e, &why, how)) return status_.notify("Not moved: " + why, 2);
    if (note_file(was.path)) notes_.saved(was.path);
    if (!m->again.empty()) status_.notify("Done: again on " + note_day_text(m->again, today) + (m->streak > 0 ? ", " + std::to_string(m->streak) + " in a row" : ""));
    // (Shown there at once; what it says is then read as it was written.)
    for (KanbanCard& x : board_.cards)
        if (m->again.empty() && x.path == was.path && x.line == was.line && x.task == was.task) x.state = state;
    follow_ = true;
    lay();
    read();
}

void KanbanFeature::move_ask() {
    if (!card()) return;
    std::vector<std::string> states, names;
    for (const KanbanColumn& c : board_.columns)
        if (c.state != card()->state) states.push_back(c.state), names.push_back(kanban_name(c.state));
    // (The one chosen now, wherever it is by the time it is answered.)
    const auto to = [this, was = chosen_](const std::string& state) {
        if (chosen_ == was) move(state);
    };
    status_.choose("Move the card to", names, [to, states](int i) {
        if (i >= 0 && static_cast<size_t>(i) < states.size()) to(states[static_cast<size_t>(i)]);
    });
    status_.choose_typed([to](const std::string& typed) { to(kanban_state(typed)); });
    status_.find_ask_footer("A name none has: a new column");
}

void KanbanFeature::go() {
    if (const KanbanDecision* const d = decision()) return docs_.open_at(std::string(d->path), d->is.line, 0);
    if (const KanbanCard* const c = card()) docs_.open_at(std::string(c->path), c->line, c->task ? 0 : c->comment.col);
}

void KanbanFeature::filter_ask() {
    status_.ask("Only the cards with", filter_, [this](const std::string& typed) {
        filter_ = std::string(str_trim(typed));
        lay();
    }, AskKeep::kNever);
    status_.find_ask_footer("Words of its text, its file or a name; adr-7: about that decision");
}

bool KanbanFeature::key(const SDL_KeyboardEvent& k) {
    if (!panels_.tab_in_front(doc_) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) || !panels_.view_keys()) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const auto step = [&](bool right) {
        if (!shift) return choose(right ? col_ + 1 : col_ ? col_ - 1 : 0, right || col_ ? 0 : at_);
        const size_t to = right ? col_ + 1 : col_ - 1;
        if (card() && to < board_.columns.size()) move(board_.columns[to].state);  // (left of the first: past the last)
    };
    switch (k.key) {
        case SDLK_LEFT: case SDLK_H: step(false); break;
        case SDLK_RIGHT: case SDLK_L: step(true); break;
        case SDLK_UP: case SDLK_K: choose(col_, at_ ? at_ - 1 : 0); break;
        case SDLK_DOWN: case SDLK_J: choose(col_, at_ + 1); break;
        case SDLK_HOME: choose(col_, 0); break;
        case SDLK_END: choose(col_, rows(col_)); break;
        case SDLK_PAGEUP: choose(col_, at_ > 5 ? at_ - 5 : 0); break;
        case SDLK_PAGEDOWN: choose(col_, at_ + 5); break;
        case SDLK_G: choose(col_, shift ? rows(col_) : 0); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: go(); break;
        case SDLK_M: move_ask(); break;
        case SDLK_R: read(); break;
        case SDLK_U:
            (void)input_.command_by_title("Undo the last change to files");
            read();
            break;
        case SDLK_N:
            if (notes_.own_window()) return false;
            from_ = from_ == From::kProject ? From::kAll : from_ == From::kAll ? From::kNone : From::kProject;
            told_ = asked_;  // (what is being read is for the choice before)
            read();
            fill();
            break;
        case SDLK_SLASH:
            if (shift) return false;
            filter_ask();
            break;
        case SDLK_ESCAPE:
            if (filter_.empty()) return false;
            filter_.clear();
            lay();
            break;
        default: return false;
    }
    panels_.key_taken();
    return true;
}

bool KanbanFeature::wheel(const SDL_MouseWheelEvent& w) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    if (!panels_.on_show(doc_)) return false;
    for (const Spot& s : spots_)
        if (s.whole && mx >= static_cast<float>(s.x) && mx < static_cast<float>(s.x + s.w) && my >= static_cast<float>(s.y) && my < static_cast<float>(s.y + s.h)) {
            size_t& top = top_[name(s.col)];
            if (w.y > 0 && top) --top;
            else if (w.y < 0 && top + 1 < rows(s.col)) ++top;
            follow_ = false;
            status_.redraw();
            return true;
        }
    return false;
}

bool KanbanFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (b.button != SDL_BUTTON_LEFT || !panels_.on_show(doc_)) return false;
    const float x = b.x * frame_.density(), y = b.y * frame_.density();
    for (const Spot& s : spots_) {
        if (x < static_cast<float>(s.x) || x >= static_cast<float>(s.x + s.w) || y < static_cast<float>(s.y) || y >= static_cast<float>(s.y + s.h)) continue;
        docs_.show_doc(doc_);
        if (!s.whole) choose(s.col, s.at), follow_ = false;
        if (!s.whole && b.clicks >= 2) go();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- painting

// A text in lines no wider than `width` pixels, at most three of them, the
// last cut short by the painter.
const std::vector<std::string>& KanbanFeature::wrapped(UiPaint& ui, const std::string& text, int width, float pt) {
    if (wrap_w_ != width || std::abs(wrap_pt_ - pt) > 0.01f || wraps_.size() > 4096) wraps_.clear(), wrap_w_ = width, wrap_pt_ = pt;
    const auto [it, fresh] = wraps_.try_emplace(text);
    if (!fresh) return it->second;
    std::vector<std::string>& out = it->second;
    const int space = ui.text_w(" ", pt);
    int used = 0;
    for (const std::string_view word : str_split(text, ' ')) {
        const int w = word.empty() ? 0 : ui.text_w(word, pt);
        if (out.empty() || (used + space + w > width && out.size() < 3)) out.emplace_back(word), used = w;
        else out.back().append(" ").append(word), used += space + w;
    }
    return out;
}

void KanbanFeature::marks(FrameDesc& fd, UiPaint& ui, const Theme&, const Font& font, float scale) {
    if (!doc_) return;
    spots_.clear();
    const TextView* view = nullptr;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi)
        if (fd.views[vi].grid.doc == doc_) view = &fd.views[vi];
    if (!view) return;
    if (stale_ || (panels_.tab_in_front(doc_) && stamp_ != stamp() && asked_ == told_)) read();
    const TextView& v = *view;
    const Font& f = v.font ? *v.font : font;
    const UiChrome c = frame_.chrome();
    const int cw = f.cell_w(), ch = f.cell_h(), px = std::max(1, static_cast<int>(std::lround(scale)));
    const float pt = std::clamp(f.px() / std::max(scale, 0.5f) * 0.9f, 10.0f, 16.0f), small = pt * 0.86f;
    const int row = static_cast<int>(std::lround(pt * scale * 1.42f)), pad = 8 * px, gap = 8 * px;
    const i64 first = v.grid.row_of(kPainted);
    const int x0 = v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead) * cw, x1 = v.x + v.w - cw;
    const int y0 = first >= 0 ? v.y - static_cast<int>(v.origin[1]) + static_cast<int>(first) * ch : v.y, y1 = v.y + v.h - pad;
    const size_t n = count();
    if (!read_once_ || x1 - x0 < 60 * px || y1 - y0 < 5 * row) return;
    // As many columns as have the room to be read, the one chosen among them.
    const int least = static_cast<int>(pt * scale * 14);
    const size_t fit = std::clamp<size_t>(static_cast<size_t>((x1 - x0 + gap) / (least + gap)), 1, n);
    left_ = std::min(left_, n - fit);
    if (follow_) left_ = std::clamp(left_, col_ + 1 > fit ? col_ + 1 - fit : 0, col_);
    const int w = (x1 - x0 + gap) / static_cast<int>(fit) - gap, inner = w - 2 * pad;
    ui.after(fd.popup_count);
    ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);
    const KanbanDecision* const about = decision();
    const KanbanCard* const chosen = card();
    const bool front = panels_.tab_in_front(doc_);
    const std::string today = note_today();
    const auto tint = [&](Decision::State s) { return s == Decision::kHolds ? c.green : s == Decision::kOpen ? c.amber : s == Decision::kGone ? c.red : c.muted; };
    const auto status = [](const Decision& d) { return d.status.empty() ? std::string("no status") : d.status; };

    // How tall each is: its text, where it is from, when it is due, its decisions.
    const auto due_line = [&](const KanbanCard& k) {
        std::string s = k.todo.task.due.empty() || k.state == kKanbanDone ? std::string() : "Due " + note_day_text(k.todo.task.due, today);
        if (k.todo.task.effort) s += (s.empty() ? "" : kDot) + note_effort_text(k.todo.task.effort);
        if (k.todo.wait != NoteTodo::kReady) s += std::string(s.empty() ? "" : kDot) + (k.todo.wait == NoteTodo::kLoop ? "In a loop" : "Waits");
        return s;
    };
    const auto named = [](const KanbanCard& k) { return std::min<size_t>(k.named.size(), 3); };
    const auto label = [](const KanbanCard& k) { return k.text.empty() ? std::string(k.task ? "(no text)" : "(nothing said)") : k.text; };
    const auto title = [](const KanbanDecision& d) { return "ADR-" + std::to_string(d.is.number) + (d.is.title.empty() ? "" : " " + d.is.title); };
    const auto tall = [&](size_t col, size_t at) {
        size_t lines = 0;
        if (decisions_at(col)) {
            lines = wrapped(ui, title(board_.decisions[at]), inner, pt).size() + 1 + (board_.decisions[at].open > 0);
        } else {
            const KanbanCard& k = board_.cards[board_.columns[col].cards[at]];
            lines = wrapped(ui, label(k), inner, pt).size() + 1 + !due_line(k).empty() + named(k);
        }
        return static_cast<int>(lines) * row + 2 * pad - 2 * px;
    };

    for (size_t col = left_; col < left_ + fit; ++col) {
        const int x = x0 + static_cast<int>(col - left_) * (w + gap);
        const size_t have = rows(col);
        const bool here = col == col_;
        ui.rect(x, y0, w, y1 - y0, c.chrome, 6 * scale);
        const int hw = ui.text(x + pad, y0 + px * 3, row, name(col), pt, here && front ? c.accent : c.text, true, inner);
        ui.text(x + pad + hw + 6 * px, y0 + px * 3, row, std::to_string(have), pt, c.muted, false, std::max(inner - hw - 6 * px, px));
        const int top_y = y0 + row + 8 * px, room = y1 - 4 * px - top_y;
        size_t& top = top_[name(col)];
        top = std::min(top, have ? have - 1 : 0);
        if (here && follow_ && have) {
            top = std::min(top, at_);
            // (Back from the one chosen, as many as fit above it.)
            int used = tall(col, at_);
            size_t least_top = at_;
            while (least_top && used + 6 * px + tall(col, least_top - 1) <= room - (at_ + 1 < have ? row : 0)) used += 6 * px + tall(col, --least_top);
            top = std::max(top, least_top);
        }
        int y = top_y;
        size_t at = top;
        for (; at < have; ++at) {
            const int h = tall(col, at);
            if (y + h > y1 - 4 * px - (at + 1 < have ? row : 0) && at > top) break;
            const bool sel = here && at == at_;
            const KanbanCard* const k = decisions_at(col) ? nullptr : &board_.cards[board_.columns[col].cards[at]];
            const KanbanDecision* const d = k ? nullptr : &board_.decisions[at];
            // (What goes with the one chosen: a decision's cards, a card's decisions.)
            const bool goes = k ? about && std::ranges::find(k->named, about->is.number) != k->named.end() : chosen && std::ranges::find(chosen->named, d->is.number) != chosen->named.end();
            const int cx = x + 4 * px, cards_w = w - 8 * px, tx = x + pad;
            if (sel || goes) ui.frame(cx, y, cards_w, h, sel ? (front ? c.accent : c.muted) : c.amber, c.bg, 5 * scale, sel ? 2 * px : px);
            else ui.frame(cx, y, cards_w, h, c.line, c.bg, 5 * scale, px);
            spots_.push_back({cx, y, cards_w, h, col, at, false});
            int ty = y + pad - px;
            const bool done = k && k->state == kKanbanDone;
            const auto wrap = [&](const std::string& s) {
                for (const std::string& l : wrapped(ui, s, inner, pt)) ui.text(tx, ty, row, l, pt, done ? c.muted : c.text, false, inner), ty += row;
            };
            if (k) {
                wrap(label(*k));
                const bool broken = k->comment.kind == "FIXME" || k->comment.kind == "BUG";
                int mx = tx;
                if (k->task) ui.icon(done ? UiIcon::kCheck : UiIcon::kList, mx, ty + (row - 12 * px) / 2, 12 * px, done ? c.green : c.muted), mx += 16 * px;
                else mx += ui.text(mx, ty, row, k->comment.kind, small, broken ? c.red : c.blue, true, inner) + 6 * px;
                if (!k->comment.who.empty() && tx + inner - mx > 40 * px) mx += ui.text(mx, ty, row, k->comment.who, small, c.purple, false, tx + inner - mx) + 6 * px;
                // (The end of a long path says more than its start.)
                std::string from = k->shown + ":" + std::to_string(k->line + 1);
                while (ui.text_w(from, small) > tx + inner - mx && from.find('/') != std::string::npos) from.erase(0, from.find('/') + 1);
                if (tx + inner - mx > 12 * px) ui.text(mx, ty, row, from, small, c.muted, false, tx + inner - mx);
                ty += row;
                if (const std::string due = due_line(*k); !due.empty()) ui.text(tx, ty, row, due, small, !k->todo.task.due.empty() && k->todo.task.due < today ? c.red : c.muted, false, inner), ty += row;
                for (size_t i = 0; i < named(*k); ++i, ty += row) {
                    const KanbanDecision* const rec = board_.decision(k->named[i]);
                    const float* const ink = rec ? tint(rec->is.state) : c.muted;
                    ui.rect(tx + px, ty + (row - 7 * px) / 2, 7 * px, 7 * px, ink, 3.5f * scale);
                    ui.text(tx + 13 * px, ty, row, "ADR-" + std::to_string(k->named[i]) + kDot + (rec ? status(rec->is) : "no such record"), small, ink, false, inner - 13 * px);
                }
            } else {
                wrap(title(*d));
                ui.rect(tx + px, ty + (row - 7 * px) / 2, 7 * px, 7 * px, tint(d->is.state), 3.5f * scale);
                ui.text(tx + 13 * px, ty, row, status(d->is), small, tint(d->is.state), false, inner - 13 * px), ty += row;
                if (d->open) ui.text(tx, ty, row, counted(d->open, "open card", "open cards"), small, c.muted, false, inner);
            }
            y += h + 6 * px;
        }
        if (at < have) ui.text(x + pad, y1 - row - 2 * px, row, std::to_string(have - at) + " more", small, c.muted, false, inner);
        spots_.push_back({x, y0, w, y1 - y0, col, 0, true});
    }
    if (left_ || left_ + fit < n) {
        // (Columns out of view, said at the end of the line above.)
        const std::string more = (left_ ? "\xE2\x86\x90 " + std::to_string(left_) + " more" : "") + (left_ && left_ + fit < n ? "   " : "") + (left_ + fit < n ? std::to_string(n - left_ - fit) + " more \xE2\x86\x92" : "");
        ui.text_end(x1, y0 - row, row, more, small, c.muted);
    }
    follow_ = false;
    ui.unclip();
}

// (The tests: each column's cards, the one chosen marked; "text": the lines
// at its top; "at:COLUMN,CARD": the middle of a card, as the script's click takes it;
// "drawn": how many columns and cards were painted.)
std::string KanbanFeature::dump(const std::string& arg) {
    if (!panels_.tab_open(doc_)) return "no board";
    std::string out;
    if (arg == "text") {
        for (const char ch : std::string(str_trim_right(panels_.tab_text(doc_)))) out += ch == '\n' ? '|' : ch;
        return out;
    }
    if (arg == "drawn") {
        const auto whole = std::ranges::count_if(spots_, &Spot::whole);
        return std::to_string(whole) + " columns, " + std::to_string(static_cast<i64>(spots_.size()) - whole) + " cards";
    }
    if (arg.starts_with("at:")) {
        const size_t comma = std::min(arg.find(','), arg.size() - 1), col = static_cast<size_t>(std::atoi(arg.c_str() + 3)), at = static_cast<size_t>(std::atoi(arg.c_str() + comma + 1));
        for (const Spot& s : spots_)
            if (!s.whole && s.col == col && s.at == at) return std::to_string(std::lround(static_cast<float>(s.x + s.w / 2) / frame_.density())) + "," + std::to_string(std::lround(static_cast<float>(s.y + s.h / 2) / frame_.density()));
        return "not on show";
    }
    for (size_t c = 0; c < count(); ++c) {
        out += (c ? " | " : "") + name(c) + ":";
        for (size_t i = 0; i < rows(c); ++i) {
            out += std::string(i ? "; " : " ") + (c == col_ && i == at_ ? ">" : "");
            if (decisions_at(c)) {
                const KanbanDecision& d = board_.decisions[i];
                out += "ADR-" + std::to_string(d.is.number) + " " + d.is.title + " [" + d.is.status + "] " + std::to_string(d.open);
                continue;
            }
            const KanbanCard& k = board_.cards[board_.columns[c].cards[i]];
            out += (k.task ? "" : k.comment.kind + " ") + k.text + " @" + k.shown + ":" + std::to_string(k.line + 1);
            for (const int n : k.named) out += " ADR-" + std::to_string(n);
        }
    }
    return out;
}

}  // namespace blit
