// Links between notes in the app (appnotelinks.hpp): what is asked of the
// index on its worker, and what comes of it opened, listed or written.
#include "appnotelinks.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <tuple>

#include "appnotes.hpp"
#include "codenotes.hpp"
#include "doc.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "imagetabs.hpp"
#include "mainqueue.hpp"
#include "noteembed.hpp"
#include "notefiles.hpp"
#include "notelinks.hpp"
#include "notesall.hpp"
#include "notesdb.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"
#include "pdfpassage.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostOffered = 100;   // names, in the list a [[ opens
constexpr size_t kMostMentions = 200;  // (a note called "Notes" is mentioned everywhere)
constexpr u64 kLargest = 64u << 20;
constexpr const char* kLetsIt = " (Notes folders\xE2\x80\xA6 lets it)";

LspFileEdit file_edit(const std::string& path, std::string_view text, const std::vector<NoteLinkEdit>& edits) {
    LspFileEdit f;
    f.path = path;
    u32 line = 0;
    size_t start = 0;
    const auto place = [&](u32 at, u32* l, u32* c) {
        for (size_t nl = text.find('\n', start); nl != std::string_view::npos && nl < at; nl = text.find('\n', start)) start = nl + 1, ++line;
        *l = line;
        *c = static_cast<u32>(at - start);
    };
    for (const NoteLinkEdit& e : edits) {
        LspTextEdit t;
        place(e.from, &t.l0, &t.c0);
        place(e.to, &t.l1, &t.c1);
        t.text = e.text;
        f.edits.push_back(std::move(t));
    }
    return f;
}

size_t tag_count(const std::vector<NoteTagAt>& uses) {
    std::set<std::string> names;
    for (const NoteTagAt& u : uses) names.insert(str_lower(u.name));
    return names.size();
}

// A mention as it is marked: the note, the line, what that says.
std::tuple<std::string, u32, std::string> mention_key(const NoteHit& h) { return {h.path, h.line, h.text}; }

}  // namespace

// What a link can go to in a note, as it was when last asked.
struct NoteLinksFeature::Parts {
    std::string note;
    u64 doc = 0, seen = 0;  // (the tab it was read from, at which revision; 0: its file, and names_gen_)
    std::vector<NotePart> parts;
};

// One of the two tabs: what it shows, its rows, and where one is in them.
struct NoteLinksFeature::View {
    // (Links)
    std::string note;  // the note it is of, from the notes folder
    u64 doc = 0, revision = ~0ull;
    std::vector<NoteHeading> outline;
    std::vector<NoteHit> backlinks, mentions;
    bool more = false;
    std::shared_ptr<const NoteNames> names;
    std::set<u8> shut;
    std::set<std::tuple<std::string, u32, std::string>> marked;  // (the mentions to link together: mention_key's)
    // (Tags)
    std::vector<NoteTagAt> tags;
    std::set<std::string> open;

    std::vector<NoteRow> rows;
    u32 sel = 0, top = 0, body = 0;
    bool to_sel = false;  // (the row chosen to be in view)
    bool asked = false, again = false, known = false;  // (a question under way; one more after it; answered once)
    u64 gen = 1;
};

NoteLinksFeature::NoteLinksFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks, LspAccess& code, SessionAccess& session,
                                   RefactorAccess& refactors, InputAccess& input, LayoutAccess& layout, PanelHost& panels, FrameAccess& frame)
    : notes_(notes), docs_(docs), status_(status), tasks_(tasks), code_(code), session_(session), refactors_(refactors), input_(input), layout_(layout), panels_(panels), frame_(frame) {
    for (std::unique_ptr<View>& v : views_) v = std::make_unique<View>();
    notes_.on_changed[this] = [this] { index_changed(); };
}
NoteLinksFeature::~NoteLinksFeature() { notes_.on_changed.erase(this); }

std::string NoteLinksFeature::note_of(const std::string& path) const { return note_file(path) ? notes_.inside(path) : std::string(); }

template <class T>
void NoteLinksFeature::look_up(T work) {
    ++under_way_;
    notes_.index()->look_up([this, work = std::move(work), main = tasks_.main_queue().handle()](NotesAll* db) {
        main.post([this, then = work(db)]() mutable {
            if (under_way_) --under_way_;
            then();
        });
    });
}

void NoteLinksFeature::index_changed() {
    if (names_) ask_names();
    for (const Tab t : {kLinks, kTags})
        if (views_[t]->known || views_[t]->asked) refresh(t);  // (asked: what is on its way may be from before the change)
}

// ---------------------------------------------------------------- typed

void NoteLinksFeature::ask_names() {
    if (names_asked_) return void(names_wanted_ = true);
    if (!notes_.index()) return;
    names_asked_ = true;
    look_up([folders = notes_.index()->folders(), this](NotesAll* db) {
        auto names = std::make_shared<const NoteNames>(db ? db->notes() : std::vector<NoteInfo>(), folders);
        return [this, names] {
            const bool first = !names_;
            names_ = names;
            ++names_gen_;
            status_.redraw();  // (a preview of a note: with what they say now)
            names_asked_ = false;
            if (std::exchange(names_wanted_, false)) ask_names();
            if (first) code_.lsp_typed("[");  // (a [[ typed meanwhile: its list now)
        };
    });
}

bool NoteLinksFeature::complete(bool begin, u64* from, u32* tail, std::vector<CompletionItem>* out) {
    out->clear();
    Doc* d = docs_.front_doc();
    if (!d || d->read_only || d->loading || !note_file(d->ed.path)) return false;
    const u64 cur = d->ed.cursor(), line = d->ed.buf.line_of(cur), start = d->ed.buf.line_start(line);
    if (cur - start > 10'000) return false;
    const std::string text = d->ed.buf.text(start, std::min<u64>(d->ed.line_end(line) - start, 20'000));
    NoteTyping at;
    if (!note_typing(text, cur - start, &at)) return false;
    const std::string in = note_of(docs_.front_path());
    if (begin) {
        if (in.empty()) return false;
        // (In a cell of code, two brackets are the language's.)
        const Note note = note_read(d->ed.buf.text(0, d->ed.buf.size()));
        if (std::ranges::any_of(note.cells, [&](const NoteCell& c) { return line >= c.line && line < c.end; }) || line < note.front.lines) return false;
    }
    if (!names_) {
        ask_names();
        return false;
    }
    *from = start + at.from;
    *tail = static_cast<u32>(at.tail);
    if (at.part) return complete_part(at, text, start, in, out);
    const std::vector<NoteNames::Name>& all = names_->names();
    const NoteFolders& folders = names_->folders();
    const std::string typed = text.substr(at.from, cur - start - at.from);
    for (const u32 i : note_complete(*names_, typed, kMostOffered, in)) {
        const NoteNames::Name& n = all[i];
        const std::string name = names_->link_name(n.note, in);
        const bool said = !name.empty() && (!n.alias || n.text.find_first_of("[]|\n") == std::string::npos);
        CompletionItem it;
        it.label = it.filter = n.text;
        const std::string path = folders.from(names_->notes()[n.note].path, in);
        const bool other = names_->notes()[n.note].folder != folders.of(in);  // (another folder's: named after it)
        if (other && typed.contains(':')) it.filter = folders.all()[names_->notes()[n.note].folder].name + ":" + n.text;
        const std::string dir(path_dir(path));
        it.detail = n.alias ? path.substr(0, path.size() - 3) : !dir.empty() || !other ? dir : folders.all()[names_->notes()[n.note].folder].name;
        it.kind = n.alias ? 18 : 17;  // (the protocol's Reference, File)
        // (One no [[link]] can say, "C# basics": Markdown's link, for the [[ too.)
        it.insert = said ? name + (n.alias ? (text.starts_with('|') ? "\\|" : "|") + n.text : std::string()) + "]]" : names_->link_to(n.note, in, n.alias ? n.text : std::string(), text.starts_with('|'));
        it.replace_from = said ? *from : *from - 2;
        it.replace_tail = *tail;
        out->push_back(std::move(it));
    }
    return true;
}

// The headings (after ^, the blocks) of the note a link being typed names.
bool NoteLinksFeature::complete_part(const NoteTyping& at, const std::string& line, u64 start, const std::string& in, std::vector<CompletionItem>* out) {
    NoteLink to;  // (no name: this note)
    to.wiki = true;
    to.target = str_trim(std::string_view(line).substr(at.name, at.name_to - at.name));
    const i32 i = to.target.empty() ? -1 : names_->find(to, in);
    if (i < 0 && !to.target.empty()) return false;
    const std::vector<NotePart>& parts = parts_of(i < 0 ? in : names_->notes()[static_cast<u32>(i)].path);
    std::string typed = line.substr(at.from, docs_.front_doc()->ed.cursor() - start - at.from);
    const bool block = typed.starts_with('^');
    if (block) typed.erase(0, 1);
    for (const u32 k : note_complete_part(parts, typed, block, kMostOffered)) {
        const NotePart& p = parts[k];
        CompletionItem it;
        it.label = it.filter = block ? p.said : p.text;
        it.detail = block ? p.text : std::string(p.level, '#');
        it.kind = 18;  // (the protocol's Reference)
        it.insert = p.said + (at.more ? "" : "]]");
        it.replace_from = start + at.from;
        it.replace_tail = static_cast<u32>(at.tail);
        out->push_back(std::move(it));
    }
    return true;
}

// As the note's tab has it, if it is open, else its file (read once, and
// again when the index has found a note changed).
const std::vector<NotePart>& NoteLinksFeature::parts_of(const std::string& note) {
    if (!parts_) parts_ = std::make_unique<Parts>();
    const std::string path = notes_.whole(note);
    const Doc* d = session_.edit_doc(path);
    if (d && d->loading) d = nullptr;
    const u64 doc = d ? d->id : 0, seen = d ? d->ed.revision() : names_gen_;
    if (parts_->note == note && parts_->doc == doc && parts_->seen == seen) return parts_->parts;
    std::string text, err;
    if (d) text = d->ed.buf.text(0, d->ed.buf.size());
    else (void)fs_read_whole(path, &text, &err, kLargest, {});  // (one that cannot be read has none to offer)
    *parts_ = {note, doc, seen, note_parts(note_read(text))};
    return parts_->parts;
}

// ---------------------------------------------------------------- followed

bool NoteLinksFeature::follow(u64 at) {
    const Doc* d = docs_.front_doc();
    const std::string in = d ? note_of(docs_.front_path()) : std::string();
    if (in.empty()) return false;
    const Note note = note_read(d->ed.buf.text(0, d->ed.buf.size()));
    const NoteLink* l = note_link_at(note, at);
    if (!l) return false;
    go(*l, in, false);
    return true;
}

bool NoteLinksFeature::peek(u64 at) {
    const Doc* d = docs_.front_doc();
    const std::string in = d ? note_of(docs_.front_path()) : std::string();
    if (in.empty()) return false;
    const Note note = note_read(d->ed.buf.text(0, d->ed.buf.size()));
    if (const NoteLink* l = note_link_at(note, at)) go(*l, in, true);
    else status_.notify("There is no link under the cursor");
    return true;
}

void NoteLinksFeature::follow_here() {
    const Doc* d = docs_.front_doc();
    if (!d || !follow(d->ed.cursor())) status_.notify(note_of(docs_.front_path()).empty() ? "Links are followed in a note of the notes folder: open one first" : "There is no link under the cursor");
}

void NoteLinksFeature::peek_here() {
    const Doc* d = docs_.front_doc();
    if (!d || !peek(d->ed.cursor())) status_.notify("A linked note is peeked at from a note of the notes folder: open one first");
}

// Where a link goes, once every note there is has been read; the note made,
// if there is none (peek: said).
void NoteLinksFeature::go(const NoteLink& link, const std::string& in, bool peek) {
    if (CodeNotePlace to; on_code && !link.wiki && code_note_place(link.target, link.heading, &to)) return on_code(to, peek, notes_.whole(in));
    if (link.outside()) return peek ? status_.notify(link.target + " is no note: following the link opens it") : layout_.open_link(link.target, false);
    if (link.target.empty()) return go_file(notes_.whole(in), link, peek);
    // A page of a PDF (from the note's folder, if its path is not whole): the
    // file is found where it is now (apphighlight.cpp).
    if (const std::string pdf = link.target + "#" + link.heading; !link.heading.empty() && pdf_link_read(pdf, nullptr, nullptr))
        return peek ? status_.notify("A passage of a PDF: following the link opens it") : layout_.open_link(pdf_link_from(pdf, parent_of(notes_.whole(in))), false);
    NotesIndex* ix = notes_.index();
    if (!ix) return;
    if (const std::string shut = note_link_shut(link, in, ix->folders()); !shut.empty()) return status_.notify(shut + kLetsIt, 1);
    ++under_way_;
    ix->read([this, link, in, peek, folders = ix->folders(), main = tasks_.main_queue().handle()] {
        main.post([this, link, in, peek, folders] {
            if (under_way_) --under_way_;
            if (!notes_.index()) return;
            look_up([this, link, in, peek, folders](NotesAll* db) -> std::function<void()> {
                const NoteNames names(db ? db->notes() : std::vector<NoteInfo>(), folders);
                if (const i32 i = names.find(link, in); i >= 0) return [this, link, peek, path = folders.whole(names.notes()[static_cast<u32>(i)].path)] { go_file(path, link, peek); };
                // A file that is no note, or one not read yet: beside the
                // note, from the top, in attachments, or (a [[link]]) anywhere by its name.
                std::vector<std::string> at;
                const std::string beside = note_target_path(link.target, in, folders);
                for (const std::string& p : note_file_places(link, in, folders)) at.push_back(folders.whole(p));
                if (link.target[0] == '/') at.push_back(link.target);
                for (const std::string& p : at)
                    if (fs_kind(p) == 1) return [this, link, peek, p] { go_file(p, link, peek); };
                const bool file = note_names_file(link.target) || link.target[0] == '/';
                const NoteFolders::Target to = folders.target(link.target, in);
                if (file && link.wiki)
                    if (const std::string p = notes_file_named(folders.all()[to.folder].path, path_base(to.rest)); !p.empty()) return [this, link, peek, p] { go_file(p, link, peek); };
                return [this, link, in, folders, peek, file, beside] {
                    if (file) return status_.notify("No file " + link.target, 1);
                    std::string why;
                    const std::string name = link.wiki || beside.empty() ? note_new_place(link.wiki ? link.target : beside, in, folders, &why) : note_new_place(folders.inner(beside), beside, folders, &why);
                    if (name.empty()) return status_.notify(why.empty() ? "The link names no note" : why, 1);
                    if (peek) return status_.notify("There is no note \"" + folders.shown(name) + "\" yet: following the link makes it");
                    NoteStart start;
                    const std::string path = notes_.made_note(name, &why, &start);
                    if (path.empty()) return status_.notify(why, 2);
                    input_.remember_place();
                    docs_.open_at(path, start.line, start.col);
                    status_.notify("Made the note " + folders.shown(name));
                };
            });
        });
    });
}

void NoteLinksFeature::go_file(const std::string& path, const NoteLink& link, bool peek) {
    u64 line = 0;
    bool lost = false;
    if (!link.heading.empty()) {
        if (!note_file(path)) {  // ("main.cpp#L12")
            if (link.heading[0] == 'L') line = std::strtoull(link.heading.c_str() + 1, nullptr, 10);
            if (line) --line;
        } else {
            std::string text, err;
            const Doc* d = session_.edit_doc(path);
            if (d && !d->loading) text = d->ed.buf.text(0, d->ed.buf.size());
            else (void)fs_read_whole(path, &text, &err, kLargest, {});
            const i64 at = note_heading_line(note_read(text), link.heading);
            lost = at < 0;
            line = static_cast<u64>(std::max<i64>(at, 0));
        }
    }
    if (peek) {
        LspLocation at;
        at.path = path;
        at.line = static_cast<u32>(line);
        code_.peek_show(at);
    } else {
        input_.remember_place();
        docs_.open_at(path, line, 0);
    }
    if (lost) status_.notify(std::string(note_title(path)) + (link.heading.starts_with('^') ? " has no block \"" : " has no heading \"") + link.heading + "\"", 1);
}

// The block the cursor is in named, if it has no name yet, and the link to
// it put on the clipboard.
void NoteLinksFeature::block_link() {
    const Doc* d = docs_.front_doc();
    const std::string in = d ? note_of(docs_.front_path()) : std::string();
    if (in.empty()) return status_.notify("A link goes to a block of a note: open one of the notes folder first", 1);
    const std::string text = d->ed.buf.text(0, d->ed.buf.size());
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    NoteBlock b;
    if (!note_block_around(text, static_cast<u32>(line), &b)) return status_.notify("There is no block here to link to: go to a line with something on it", 1);
    if (b.id.empty()) {
        if (d->read_only) return status_.notify("This note cannot be changed, and the block has no name to link to it by", 1);
        b.id = note_block_name(note_read(text), b.text);
        std::string put = " ^" + b.id;
        if (b.apart) {  // (a line for it, blank ones round it)
            const size_t next = text.find('\n', b.from);
            put = "\n\n^" + b.id;
            if (next != std::string::npos && next + 1 < text.size() && text[next + 1] != '\n' && text[next + 1] != '\r') put += "\n";
        }
        const u64 cur = d->ed.cursor();
        (void)docs_.front_changes({{b.from, b.from, put}}, {cur + (cur > b.from ? put.size() : 0)});
    }
    with_names([this, in, id = b.id] {
        const i32 i = names_ ? names_->at(in) : -1;
        const std::string name = i >= 0 ? names_->link_name(static_cast<u32>(i)) : notes_.folders().from(in, {});
        std::string link = "[[" + name + "#^" + id + "]]";
        if (name.empty()) {  // (a name no [[ ]] can say)
            link = names_->link_to(static_cast<u32>(i), {}, {});
            link.insert(link.size() - (link.ends_with(">)") ? 2 : 1), "#^" + id);
        }
        input_.clip_set(link);
        status_.notify("Copied " + link);
    });
}

bool NoteLinksFeature::uses(u64 at) {
    const Doc* d = docs_.front_doc();
    const std::string in = d ? note_of(docs_.front_path()) : std::string();
    if (in.empty() || docs_.front_cell()) return false;  // (in a cell: its code's uses, its language's server's to say)
    if (!notes_.index()) return true;
    const Note note = note_read(d->ed.buf.text(0, d->ed.buf.size()));
    const NoteLink* l = note_link_at(note, at);
    NoteLink self;  // (no name: this note)
    look_up([this, in, link = l && !l->outside() ? *l : self, folders = notes_.index()->folders()](NotesAll* db) -> std::function<void()> {
        const NoteNames names(db ? db->notes() : std::vector<NoteInfo>(), folders);
        const i32 i = names.find(link, in);
        if (std::string shut = i < 0 ? note_link_shut(link, in, folders) : std::string(); !shut.empty()) return [this, shut] { status_.notify(shut + kLetsIt, 1); };
        if (i < 0) return [this, link] { status_.notify(link.target.empty() ? std::string("This note is not in the notes' index yet") : "There is no note \"" + link.target + "\" yet", 1); };
        const std::string path = names.notes()[static_cast<u32>(i)].path;
        std::vector<NoteHit> hits = db->links_to(path, names);
        return [this, path, folders, hits = std::move(hits)] {
            if (hits.empty()) return status_.notify("No other note links to " + folders.shown(path));
            std::vector<ResultHit> rows;
            for (const NoteHit& h : hits) {
                ResultHit r;
                r.path = folders.whole(h.path);
                r.line = h.line;
                r.col = h.col;
                r.len = h.marks.empty() ? 0 : h.marks[0].second - h.marks[0].first;
                r.text = h.text;
                rows.push_back(std::move(r));
            }
            panels_.quickfix("Links to " + folders.shown(path) + ": " + std::to_string(rows.size()), std::move(rows));
        };
    });
    return true;
}

// ---------------------------------------------------------------- shown

bool NoteLinksFeature::showing(const std::string& path, const std::vector<std::string>* embeds, bool names, NoteSources* of, std::string* in) {
    *in = note_of(path);
    if (in->empty()) return false;
    if (names && !names_ && !names_asked_) ask_names();
    if (!files_) files_ = std::make_shared<NotesFiles>();
    of->folders = notes_.folders();
    of->names = names_;
    of->sure = names_ && !names_asked_ && !notes_.busy();
    of->named = [files = files_](const std::string& folder, std::string_view name) { return files->named(folder, name); };
    of->picture = [](std::string_view p) { return ImageTabs::is_picture_path(p) || ImageTabs::is_svg_path(p); };
    for (const Doc* d : docs_.open_docs())
        if (d->ed.modified() && !d->loading && d->title.empty() && !d->drawn_over())
            if (const std::string n = note_of(full_path(d->ed.path)); !n.empty() && (!embeds || std::ranges::find(*embeds, n) != embeds->end())) of->open[n] = d->ed.buf.text(0, d->ed.buf.size());
    return true;
}

u64 NoteLinksFeature::showing_gen(const std::string& path, const std::vector<std::string>& embeds) const {
    if (note_of(path).empty()) return 0;
    u64 h = kFnvStart;
    const auto mix = [&](u64 k) { h = fnv1a_step(h, k); };
    mix(names_gen_), mix(names_ && !names_asked_ && !notes_.busy());
    if (!embeds.empty())
        for (const Doc* d : docs_.open_docs())
            if (d->ed.modified() && d->title.empty())
                if (const std::string n = note_of(full_path(d->ed.path)); !n.empty() && std::ranges::find(embeds, n) != embeds.end()) mix(d->id), mix(d->ed.revision());
    return h | 1;
}

bool NoteLinksFeature::showing_busy() const { return under_way_ > 0 || notes_.busy(); }

void NoteLinksFeature::with_names(std::function<void()> then) {
    NotesIndex* ix = notes_.index();
    if (!ix) return then();
    ++under_way_;
    ix->read([this, then = std::move(then), main = tasks_.main_queue().handle()] {
        main.post([this, then] {
            if (under_way_) --under_way_;
            if (!notes_.index()) return then();
            look_up([this, then, folders = notes_.index()->folders()](NotesAll* db) {
                auto names = std::make_shared<const NoteNames>(db ? db->notes() : std::vector<NoteInfo>(), folders);
                return [this, then, names] {
                    names_ = names, ++names_gen_;
                    then();
                };
            });
        });
    });
}

bool NoteLinksFeature::follow_shown(const std::string& url, const std::string& path) {
    if (CodeNotePlace to; on_code && code_note_place(url, {}, &to)) return on_code(to, false, path), true;
    NoteLink l;
    bool place = false;
    if (!note_shown_link(url, &l, &place)) return false;
    const std::string in = note_of(path);
    if (!place) return go(l, in, false), true;
    // (Its note known already. What is shown has been let link there; a
    // "note:" written by hand may name any.)
    const NoteFolders& folders = notes_.folders();
    if (const size_t from = folders.of(in), to = folders.of(l.target); !folders.sees(from, to)) status_.notify(folders.all()[from].name + " may not link to " + folders.all()[to].name + kLetsIt, 1);
    else if (const std::string path_of = notes_.whole(l.target); fs_kind(path_of) == 1) go_file(path_of, l, false);
    else go(l, in, false);
    return true;
}

// ---------------------------------------------------------------- renamed

void NoteLinksFeature::rename() {
    const std::string in = note_of(docs_.front_path());
    if (in.empty()) return status_.notify("Open a note of the notes folder first: the one in front is renamed", 1);
    const NoteFolders folders = notes_.folders();
    const std::string was = folders.whole(in), named(folders.inner(in).substr(0, folders.inner(in).size() - 3));
    if (fs_kind(was) != 1) return status_.notify("Save the note first: it is not on disk yet", 1);
    status_.ask("Rename or move " + folders.shown(in), named, [this, in, was, folders](const std::string& typed) -> std::string {
        std::string why;
        const std::string to = note_new_place(typed, in, folders, &why);
        if (!why.empty()) return why;
        if (to.empty() || to == in) return {};
        const std::string path = folders.whole(to);
        refactors_.files_moving({{was, path}}, [this, was, path] { rename_to(was, path); });  // (the language servers asked of it first)
        return {};
    });
    status_.find_ask_footer(folders.size() > 1 ? "Its name, folder/name, or " + folders.all()[folders.of(in) ? 0 : 1].name + ":name: every link to it follows" : "Its name, or folder/name: every link to it follows");
}

void NoteLinksFeature::rename_to(const std::string& was, const std::string& path) {
    FileTx tx{"the rename of a note", 0, {}};
    std::vector<std::string> made;  // (the folders it needs, the outermost last)
    for (std::string dir(path_dir(path)); fs_kind(dir) == 0; dir = path_dir(dir)) made.push_back(dir);
    for (auto it = made.rbegin(); it != made.rend(); ++it) tx.steps.push_back({FileStep::kMakeDir, *it, {}, {}, {}});
    tx.steps.push_back({FileStep::kMove, was, path, {}, {}});
    std::vector<std::string> failed;
    if (!session_.files_do(tx, &failed)) return status_.notify("Not renamed: " + session_.files_said(failed), 2);
    session_.files_renamed({{was, path}});
    session_.files_undo_keep(FilesUndo{std::move(tx), {}, {}});
    panels_.panel_refresh();
    refactors_.files_moved({{was, path}});
}

void NoteLinksFeature::moved(const std::vector<std::pair<std::string, std::string>>& moves) {
    NoteMoves mine;
    for (const auto& [from, to] : moves) {
        if (is_remote(from) || is_remote(to)) continue;
        const std::string a = notes_.inside(from), b = notes_.inside(to);
        if (!a.empty() && !b.empty() && a != b) mine.emplace_back(a, b);
    }
    if (mine.empty()) return;
    NotesIndex* ix = notes_.index();
    if (!ix) return;
    ix->look();  // (as the files are now, not as the system gets to say so)
    ++under_way_;
    ix->read([this, mine, first = moves.front(), folders = ix->folders(), main = tasks_.main_queue().handle()] {
        main.post([this, mine, first, folders] {
            if (under_way_) --under_way_;
            if (!notes_.index()) return;
            look_up([this, mine, first, folders](NotesAll* db) -> std::function<void()> {
                if (!db) return [this] { status_.notify("The links to what was moved were not changed: the notes' index cannot be read", 2); };
                const auto how = std::make_shared<const NoteMoved>(note_moved(db->notes(), mine, folders));
                std::set<std::string> found;
                std::string was, now;
                db->each_link([&](const std::string& path, const NoteLink& l) {
                    if (path != was) was = path, now = note_moved_to(how->moves, note_moved_back(how->moves, path));
                    if (!found.contains(now) && (folders.of(path) != folders.of(now) || note_link_moved(l, now, *how))) found.insert(now);
                });
                return [this, how, first, notes = std::vector<std::string>(found.begin(), found.end())] { moved_apply(how, notes, first); };
            });
        });
    });
}

// The notes with a link to change (their places), and those open
// with text of their own not saved: each read as it is now, all changed as
// one with the move.
void NoteLinksFeature::moved_apply(const std::shared_ptr<const NoteMoved>& how, std::vector<std::string> notes, std::pair<std::string, std::string> first) {
    const NoteFolders& folders = how->before.folders();
    for (const Doc* d : docs_.open_docs())
        if (d->ed.modified() && d->title.empty())
            if (const std::string n = note_of(full_path(d->ed.path)); !n.empty() && std::ranges::find(notes, n) == notes.end()) notes.push_back(n);
    LspWorkspaceEdit e;
    e.utf16 = false;
    size_t unread = 0, shut = 0;
    if (!files_) files_ = std::make_shared<NotesFiles>();
    const NoteFiles files{[&](const std::string& p) { return fs_kind(p.starts_with('/') ? p : folders.whole(p)) != 0; },
                          [&](std::string_view name, size_t f) { return folders.place(files_->named(folders.all()[f].path, name)); }};
    for (const std::string& n : notes) {
        const std::string path = folders.whole(n);
        std::string text, err;
        const Doc* d = session_.edit_doc(path);
        if (d && !d->loading) text = d->ed.buf.text(0, d->ed.buf.size());
        else if (!fs_read_whole(path, &text, &err, kLargest, {})) {
            ++unread;
            continue;
        }
        size_t waits = 0;
        const std::vector<NoteLinkEdit> edits = note_move_edits(text, note_read(text), n, *how, files, &waits);
        shut += waits;
        if (!edits.empty()) e.files.push_back(file_edit(path, text, edits));
    }
    if (unread) status_.notify(std::to_string(unread) + (unread == 1 ? " note" : " notes") + " could not be read: links in them may name what was moved", 1);
    // (Left as they are, to a note now in a folder that may not be linked to; or written, and going nowhere until it may.)
    const std::string held = shut ? std::to_string(shut) + (shut == 1 ? " link goes" : " links go") + " nowhere until its folder may link to the others (Notes folders\xE2\x80\xA6)" : std::string();
    if (e.empty()) return held.empty() ? void() : status_.notify(held, 1);
    size_t links = 0;
    for (const LspFileEdit& f : e.files) links += f.edits.size();
    EditHow with;
    with.what = "the links to what was moved";
    with.save = with.keep = true;
    with.moved_from = first.first, with.moved_to = first.second;
    std::string said;
    if (!code_.lsp_apply(e, &said, with)) return status_.notify("The links to what was moved: " + said, 2);
    for (const LspFileEdit& f : e.files) notes_.saved(f.path);
    status_.notify(std::to_string(links) + (links == 1 ? " link in " : " links in ") + std::to_string(e.files.size()) + (e.files.size() == 1 ? " note follows" : " notes follow") + " the move" + (held.empty() ? "" : "; " + held), held.empty() ? 0 : 1);
}

// ---------------------------------------------------------------- the side panel's tabs

void NoteLinksFeature::links_show() {
    if (notes_.own_window()) {
        for (u32 t = 0; t < 64; ++t)
            if (layout_.panel_tab_name(t) == "Links") return layout_.panel_show_tab(t), panels_.panel_focus(true);
        return;
    }
    if (!uses(~0ull)) status_.notify("Open a note of the notes folder first: the links to it are listed", 1);
}

void NoteLinksFeature::tags_show() {
    if (notes_.own_window()) {
        for (u32 t = 0; t < 64; ++t)
            if (layout_.panel_tab_name(t) == "Tags") return layout_.panel_show_tab(t), panels_.panel_focus(true);
        return;
    }
    if (!notes_.index()) return;
    look_up([this](NotesAll* db) {
        return [this, tags = db ? db->tags() : std::vector<NoteTagUse>()] {
            if (tags.empty()) return status_.notify("There are no tags in the notes: #name in a note is one");
            std::vector<std::string> rows, many;
            for (const NoteTagUse& t : tags) rows.push_back("#" + t.name), many.push_back(std::to_string(t.notes));
            status_.choose("The notes' tags", std::move(rows), [this, tags](int i) {
                if (i < 0 || static_cast<size_t>(i) >= tags.size()) return;
                // (Once this box has shut: the next opens in its place.)
                tasks_.main_queue().post([this, typed = "tag:" + tags[static_cast<size_t>(i)].name + " "] {
                    notes_.find();
                    if (status_.find_open()) (void)input_.find_typed(typed.c_str());
                });
            });
            status_.find_notes(std::move(many));
        };
    });
}

void NoteLinksFeature::refresh(Tab t) {
    View& v = *views_[t];
    if (v.asked) return void(v.again = true);
    if (fs_kind(notes_.folder()) != 2 || !notes_.index()) return;
    v.asked = true;
    const auto took = [this, t] {
        View& w = *views_[t];
        w.asked = false;
        w.known = true;
        rows_make(t);
        if (std::exchange(w.again, false)) refresh(t);
    };
    if (t == kTags) {
        look_up([this, took](NotesAll* db) {
            return [this, took, tags = db ? db->tags_at() : std::vector<NoteTagAt>()]() mutable {
                views_[kTags]->tags = std::move(tags);
                took();
            };
        });
        return;
    }
    look_up([this, took, note = v.note, folders = notes_.index()->folders()](NotesAll* db) {
        const auto names = std::make_shared<const NoteNames>(db ? db->notes() : std::vector<NoteInfo>(), folders);
        std::vector<NoteHit> links, mentions;
        bool more = false;
        if (db && !note.empty()) links = db->links_to(note, *names), mentions = db->mentions(note, *names, kMostMentions, &more);
        return [this, took, note, names, links = std::move(links), mentions = std::move(mentions), more]() mutable {
            View& w = *views_[kLinks];
            if (w.note == note) w.backlinks = std::move(links), w.mentions = std::move(mentions), w.more = more, w.names = names;
            std::set<std::tuple<std::string, u32, std::string>> still;
            for (const NoteHit& h : w.mentions)
                if (w.marked.contains(mention_key(h))) still.insert(mention_key(h));
            w.marked = std::move(still);
            took();
        };
    });
}

void NoteLinksFeature::rows_make(Tab t) {
    View& v = *views_[t];
    if (t == kTags) v.rows = note_tag_rows(v.tags, v.open, notes_.folders());
    else if (v.note.empty()) v.rows.clear();
    else v.rows = note_link_rows(v.outline, v.backlinks, v.mentions, v.more, v.shut, notes_.folders());
    if (v.sel >= v.rows.size()) v.sel = v.rows.empty() ? 0 : static_cast<u32>(v.rows.size() - 1);
    ++v.gen;
    status_.redraw();
}

// (Asked before each frame the tab is on show: what it is of, seen to be so.)
u64 NoteLinksFeature::gen(Tab t) {
    View& v = *views_[t];
    if (t == kTags) {
        if (!v.known && !v.asked) refresh(t);
        return v.gen;
    }
    const Doc* d = docs_.front_doc();
    if (!d) return v.gen;
    if (d->id != v.doc || (d->ed.revision() != v.revision && !d->loading)) {
        const std::string note = note_of(docs_.front_path());
        // (A tab that is no note, a terminal say: the last note stays.)
        if (!note.empty() || v.note.empty()) {
            v.outline = note.empty() ? std::vector<NoteHeading>() : note_read(d->ed.buf.text(0, d->ed.buf.size())).headings;
            if (note != v.note) {
                v.note = note;
                v.backlinks.clear(), v.mentions.clear(), v.marked.clear();
                v.sel = v.top = 0;
                v.known = false;
                refresh(t);
            }
            rows_make(t);
        }
        v.doc = d->id;
        v.revision = d->ed.revision();
    }
    return v.gen;
}

void NoteLinksFeature::panel_draw(Tab t, TextBox& box, bool focused) {
    View& v = *views_[t];
    Font& font = frame_.font();
    const u32 cols = box.cols, rows = box.rows;
    const std::string title = t == kTags ? std::to_string(tag_count(v.tags)) + " in the notes" : v.note.empty() ? std::string("Links") : (notes_.folders().size() > 1 ? notes_.folders().all()[notes_.folders().of(v.note)].name + ":" : std::string()) + std::string(note_title(notes_.folders().inner(v.note)));
    put(box, font, 1, 0, fit_text(title, cols), ink::kHeading);
    v.body = rows > 3 ? rows - 3 : 0;
    if (v.rows.empty()) {
        const char* why = !v.known && v.asked ? "Reading\xE2\x80\xA6" : t == kTags ? "No tags yet: #name in a note is one, #name/part one in it." : "Open a note: its outline, the notes that link to it and those that only mention it are listed here.";
        u32 y = 2;
        for (const std::string& line : wrap_words(why, cols))
            if (y + 1 < rows) put(box, font, y++, 0, line, ink::kMuted);
        return;
    }
    const u32 n = static_cast<u32>(v.rows.size());
    if (std::exchange(v.to_sel, false) && v.body) v.top = std::clamp(v.top, v.sel + 1 > v.body ? v.sel + 1 - v.body : 0, v.sel);
    v.top = std::min(v.top, n > v.body ? n - v.body : 0);
    for (u32 r = 0; r < v.body && v.top + r < n; ++r) {
        const NoteRow& row = v.rows[v.top + r];
        const u32 y = 2 + r, x = std::min(2 * row.depth, cols / 2);
        const bool folds = row.kind == NoteRow::kSection || row.kind == NoteRow::kTag;
        if (folds) put(box, font, y, x, row.open ? "\xE2\x96\xBE" : "\xE2\x96\xB8", ink::kMuted);
        const u32 at = x + 2, nw = static_cast<u32>(row.note.size());
        const u32 room = cols > at + nw + 1 ? cols - at - (nw ? nw + 1 : 0) : 1;
        const Ink in = row.kind == NoteRow::kSection ? ink::kHeading : ink::kText;
        if (row.kind == NoteRow::kLine) {
            const NoteHit& h = (row.section == kNoteBacklinks ? v.backlinks : v.mentions)[row.index];
            const u32 mark = row.section == kNoteMentions ? 1 : 0;  // (past the mark: its text in line, whichever that is)
            put_found(box, font, y, at + mark, room > mark ? room - mark : 1, h.text, h.marks.empty() ? std::pair<u32, u32>() : h.marks[0]);
            if (mark) {
                const bool marked = v.marked.contains(mention_key(h));
                put(box, font, y, x, marked ? "\xE2\x9C\x93" : "\xE2\x97\x8B", marked ? ink::kAdded : ink::kMuted);
            }
        }
        else put(box, font, y, at, fit_text(row.text, room, row.kind == NoteRow::kNote), in);
        if (nw && cols > at + nw) put(box, font, y, cols - nw, row.note, ink::kMuted);
        if (v.top + r != v.sel) continue;
        if (focused) box.select_row(y);
        else
            for (u32 k = 0; k < cols; ++k) box.cells[static_cast<size_t>(y) * cols + k] |= kCellHover;
    }
    const bool mention = t == kLinks && v.sel < n && v.rows[v.sel].section == kNoteMentions && !v.mentions.empty();
    const std::string linked = v.marked.empty() ? std::string("link") : "link " + std::to_string(v.marked.size());
    std::vector<Hint> keys;
    if (mention) keys.push_back({"Space", "mark"}), keys.push_back({"a", v.marked.size() == v.mentions.size() ? "none" : "all"});
    if (!v.marked.empty() || (mention && v.rows[v.sel].kind == NoteRow::kLine)) keys.push_back({"l", linked});
    keys.push_back({"Enter", "open"});
    const std::vector<Hint> hints = fit_hints(keys, cols, font);
    if (rows > 3) put_hints(box, font, rows - 1, 0, hints);
}

void NoteLinksFeature::fold_row(Tab t, int open) {
    View& v = *views_[t];
    if (v.sel >= v.rows.size()) return;
    const NoteRow row = v.rows[v.sel];
    if ((row.kind != NoteRow::kSection && row.kind != NoteRow::kTag) || (!row.open && open == 0)) {  // (Left: to what it is in)
        if (open != 0) return;
        for (u32 i = v.sel; i-- > 0;)
            if (v.rows[i].kind == NoteRow::kSection || (v.rows[i].kind == NoteRow::kTag && v.rows[i].depth < row.depth)) return void(v.sel = i);
        return;
    }
    const bool on = open < 0 ? !row.open : open > 0;
    if (row.kind == NoteRow::kSection) {
        if (on) v.shut.erase(row.section);
        else v.shut.insert(row.section);
    } else {
        const std::string key = note_tag_key(v.tags, row);
        if (on) v.open.insert(key);
        else v.open.erase(key);
    }
    rows_make(t);
}

void NoteLinksFeature::open_row(Tab t) {
    View& v = *views_[t];
    if (v.sel >= v.rows.size()) return;
    const NoteRow row = v.rows[v.sel];
    if (row.kind == NoteRow::kSection || row.kind == NoteRow::kTag) return fold_row(t, -1);
    std::string path;
    u64 line = 0, col = 0;
    if (row.kind == NoteRow::kHeading) {
        path = notes_.whole(v.note), line = v.outline[row.index].line;
    } else if (t == kTags) {
        const NoteTagAt& at = v.tags[row.index];
        path = notes_.whole(at.path), line = at.line, col = at.col;
    } else {
        const NoteHit& h = (row.section == kNoteBacklinks ? v.backlinks : v.mentions)[row.index];
        path = notes_.whole(h.path), line = h.line, col = h.col;
    }
    panels_.panel_focus(false);
    input_.remember_place();
    docs_.open_at(path, line, col);
}

// The mention chosen made a link, showing the text that is there.
void NoteLinksFeature::link_mention() {
    View& v = *views_[kLinks];
    if (v.sel >= v.rows.size() || v.rows[v.sel].kind != NoteRow::kLine || v.rows[v.sel].section != kNoteMentions || !v.names) return;
    const NoteHit h = v.mentions[v.rows[v.sel].index];
    const i32 me = v.names->at(v.note);
    if (me < 0 || h.marks.empty()) return;
    const std::string written = h.text.substr(h.marks[0].first, h.marks[0].second - h.marks[0].first), path = notes_.whole(h.path), called = notes_.folders().shown(h.path);
    std::string text, err;
    const Doc* d = session_.edit_doc(path);
    if (d && !d->loading) text = d->ed.buf.text(0, d->ed.buf.size());
    else if (!fs_read_whole(path, &text, &err, kLargest, {})) return status_.notify(called + " could not be read: " + err, 2);
    size_t start = 0;
    for (u32 l = 0; l < h.line && start != std::string::npos; ++l) start = text.find('\n', start) == std::string::npos ? std::string::npos : text.find('\n', start) + 1;
    if (start == std::string::npos || text.compare(std::min(start + h.col, text.size()), written.size(), written) != 0) return status_.notify(called + " has changed since: it is not said there now", 1);
    const u32 from = static_cast<u32>(start) + h.col;
    const bool table = str_trim_left(std::string_view(text).substr(start)).starts_with('|');
    LspWorkspaceEdit e;
    e.utf16 = false;
    e.files.push_back(file_edit(path, text, {{from, from + static_cast<u32>(written.size()), v.names->link_to(static_cast<u32>(me), h.path, written, table)}}));
    EditHow how;
    how.what = "the link to a note";
    how.save = how.keep = true;
    std::string said;
    if (!code_.lsp_apply(e, &said, how)) return status_.notify("Not linked: " + said, 2);
    notes_.saved(path);
    status_.notify("Linked in " + called);
}

void NoteLinksFeature::mark_row(u32 row) {
    View& v = *views_[kLinks];
    if (row >= v.rows.size() || v.rows[row].section != kNoteMentions || v.mentions.empty()) return;
    const NoteRow& r = v.rows[row];
    if (r.kind == NoteRow::kSection) return mark_all();
    std::vector<std::tuple<std::string, u32, std::string>> of;
    for (size_t i = r.index; i < v.mentions.size() && v.mentions[i].path == v.mentions[r.index].path && (r.kind == NoteRow::kNote || i == r.index); ++i) of.push_back(mention_key(v.mentions[i]));
    if (std::ranges::all_of(of, [&](const auto& k) { return v.marked.contains(k); }))
        for (const auto& k : of) v.marked.erase(k);
    else v.marked.insert(of.begin(), of.end());
}

void NoteLinksFeature::mark_all() {
    View& v = *views_[kLinks];
    const bool all = v.marked.size() == v.mentions.size();
    v.marked.clear();
    if (all) return;
    for (const NoteHit& h : v.mentions) v.marked.insert(mention_key(h));
    if (v.more && !v.mentions.empty()) status_.notify("The " + std::to_string(v.mentions.size()) + " listed are marked: there are more, listed once these are links");
}

// Every mention marked made a link: looked over first, as one change.
void NoteLinksFeature::link_marked() {
    View& v = *views_[kLinks];
    const i32 me = v.names ? v.names->at(v.note) : -1;
    if (me < 0) return;
    std::map<std::string, std::vector<NoteMentionRow>> by;
    for (const NoteHit& h : v.mentions)
        if (v.marked.contains(mention_key(h)) && !h.marks.empty()) by[h.path].push_back({h.line, h.col, h.text.substr(h.marks[0].first, h.marks[0].second - h.marks[0].first)});
    auto e = std::make_shared<LspWorkspaceEdit>();
    e->utf16 = false;
    size_t gone = 0, unread = 0;
    for (const auto& [note, rows] : by) {
        const std::string path = notes_.whole(note);
        std::string text, err;
        const Doc* d = session_.edit_doc(path);
        if (d && !d->loading) text = d->ed.buf.text(0, d->ed.buf.size());
        else if (!fs_read_whole(path, &text, &err, kLargest, {})) {
            ++unread;
            continue;
        }
        size_t lost = 0;
        const std::vector<NoteLinkEdit> edits = note_mention_edits(text, rows, *v.names, static_cast<u32>(me), note, &lost);
        gone += lost;
        if (!edits.empty()) e->files.push_back(file_edit(path, text, edits));
    }
    std::string left;
    if (gone) left = std::to_string(gone) + (gone == 1 ? " line has" : " lines have") + " changed since";
    if (unread) left += (left.empty() ? "" : ", ") + std::to_string(unread) + (unread == 1 ? " note" : " notes") + " could not be read";
    if (e->empty()) return status_.notify("Not linked: " + left, 1);
    RefactorAsk ask;
    ask.title = "Link the mentions of " + notes_.folders().shown(v.note);
    ask.what = "the links to a note";
    ask.done = "Linked";
    if (!left.empty()) ask.note = " (" + left + ")";
    std::vector<std::string> paths;
    for (const LspFileEdit& f : e->files) paths.push_back(f.path);
    ask.edit = e;
    ask.then = [this, paths](bool made) {
        if (!made) return;
        views_[kLinks]->marked.clear();
        for (const std::string& p : paths) notes_.saved(p);
    };
    panels_.panel_focus(false);
    refactors_.refactor_show(std::move(ask));
    if (!left.empty()) status_.notify("Left out: " + left, 1);
}

bool NoteLinksFeature::panel_key(Tab t, const SDL_KeyboardEvent& k) {
    if (k.mod & (kPrimaryMod | SDL_KMOD_ALT | SDL_KMOD_CTRL)) return false;
    View& v = *views_[t];
    const u32 n = static_cast<u32>(v.rows.size()), page = std::max(1u, v.body);
    switch (k.key) {
        case SDLK_UP: v.sel = n ? (v.sel + n - 1) % n : 0; break;
        case SDLK_DOWN: v.sel = n ? (v.sel + 1) % n : 0; break;
        case SDLK_PAGEUP: v.sel = v.sel > page ? v.sel - page : 0; break;
        case SDLK_PAGEDOWN: v.sel = n ? std::min(n - 1, v.sel + page) : 0; break;
        case SDLK_HOME: v.sel = 0; break;
        case SDLK_END: v.sel = n ? n - 1 : 0; break;
        case SDLK_RIGHT: fold_row(t, 1); break;
        case SDLK_LEFT: fold_row(t, 0); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: open_row(t); break;
        case SDLK_L:
            if (t != kLinks) return false;
            if (v.marked.empty()) link_mention();
            else link_marked();
            break;
        case SDLK_SPACE:
        case SDLK_X:
            if (t != kLinks) return false;
            mark_row(v.sel);
            break;
        case SDLK_A:
            if (t != kLinks) return false;
            mark_all();
            break;
        default: return false;
    }
    v.to_sel = true;
    ++v.gen;
    status_.redraw();
    return true;
}

void NoteLinksFeature::panel_click(Tab t, int row, int col, const SDL_MouseButtonEvent& b) {
    View& v = *views_[t];
    if (b.button != SDL_BUTTON_LEFT || row < 2 || static_cast<u32>(row) - 2 >= v.body) return;
    const u32 i = v.top + static_cast<u32>(row) - 2;
    if (i >= v.rows.size()) return;
    v.sel = i;
    const bool folds = v.rows[i].kind == NoteRow::kSection || v.rows[i].kind == NoteRow::kTag;
    if (t == kLinks && v.rows[i].kind == NoteRow::kLine && v.rows[i].section == kNoteMentions && col >= 2 && col < 4) mark_row(i);  // (its mark)
    else if (folds || b.clicks >= 2) open_row(t);  // (a line, twice: it opens)
    ++v.gen;
    status_.redraw();
}

void NoteLinksFeature::panel_wheel(Tab t, float dy) {
    View& v = *views_[t];
    const i64 most = static_cast<i64>(v.rows.size()) - v.body, by = static_cast<i64>(dy > 0 ? dy + 0.5f : dy - 0.5f);
    v.top = static_cast<u32>(std::clamp<i64>(static_cast<i64>(v.top) - by, 0, std::max<i64>(most, 0)));
    ++v.gen;
    status_.redraw();
}

std::string NoteLinksFeature::dump(Tab t) {
    std::string out;
    const View& v = *views_[t];
    const auto marked = [&](const NoteRow& r) { return t == kLinks && r.kind == NoteRow::kLine && r.section == kNoteMentions && v.marked.contains(mention_key(v.mentions[r.index])); };
    for (const NoteRow& r : v.rows) out += (out.empty() ? "" : " | ") + std::string(2 * r.depth, ' ') + (marked(r) ? "\xE2\x9C\x93 " : "") + r.text + (r.note.empty() ? "" : " " + r.note);
    return out.empty() ? "none" : out;
}

}  // namespace blit
