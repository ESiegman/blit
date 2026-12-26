// "Search the documentation…" (appdocsearch.hpp): the box, its sources
// asked at once on threads of their own and listed as each answers, and what
// is chosen opened as its source opens it.
#include "appdocsearch.hpp"

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <cstdio>

#include "appdevdocs.hpp"
#include "appdocs.hpp"
#include "appdocsets.hpp"
#include "applibrary.hpp"
#include "appnotes.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "docsources.hpp"
#include "findbox.hpp"
#include "keymods.hpp"
#include "mainqueue.hpp"
#include "notesall.hpp"
#include "notesindex.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr size_t kMostOfEach = 200, kMostRows = 500;
constexpr const char* kPrompt = "Documentation";

// A note's lines found, as answers.
std::vector<DocHit> note_hits(const std::vector<NoteHit>& hits, const NoteFolders& folders, const DocWords& words) {
    std::vector<DocHit> out;
    for (const NoteHit& n : hits) {
        DocHit h;
        h.from = DocSource::kNotes;
        const bool heading = n.text.starts_with('#');
        h.score = words.empty() ? 0 : n.text.empty() ? kDocNamed : heading ? kDocHeading : kDocText;
        h.title = folders.size() > 1 ? folders.shown(n.path) : n.path.ends_with(".md") ? n.path.substr(0, n.path.size() - 3) : n.path;
        if (!n.text.empty()) h.title += ":" + std::to_string(n.line + 1);
        h.about = heading ? n.text.substr(std::min(n.text.find_first_not_of("# "), n.text.size())) : n.text;
        h.where = "note";
        h.path = folders.whole(n.path);
        h.line = n.line;
        h.col = n.col;
        out.push_back(std::move(h));
    }
    doc_best(&out, kMostOfEach);
    return out;
}

}  // namespace

DocSearchFeature::DocSearchFeature(DocsFeature& pages, DevDocsFeature& devdocs, DocsetsFeature& docsets, LibraryFeature& library, NotesFeature& notes, BufferAccess& docs,
                                   Status& status, Workspace& workspace, TaskRunner& tasks, InputAccess& input)
    : pages_(pages), devdocs_(devdocs), docsets_(docsets), library_(library), notes_(notes), docs_(docs), status_(status), workspace_(workspace), tasks_(tasks), input_(input) {}

DocSearchFeature::~DocSearchFeature() = default;

void DocSearchFeature::search() {
    // (What is left out is kept while blit runs, until the setting says another.)
    if (const std::vector<std::string>& set = workspace_.config().docs_search_without; !taken_ || set != set_without_) {
        taken_ = true;
        set_without_ = set;
        without_ = {};
        for (const std::string& name : set)
            if (DocSource s; doc_source_of(name, &s)) without_[at(s)] = true;
    }
    const auto box = std::make_shared<Box>();
    if (const Doc* d = docs_.front_doc()) box->lang = docs_.doc_language(*d);
    said_.clear();
    sources();
    status_.find_live_rows(
        kPrompt,
        [this, box](const std::string& typed) {
            box->typed = typed;
            ask(box);
        },
        [this, box](int i) {
            if (i < 0 || static_cast<size_t>(i) >= box->rows.size()) return;
            const DocHit h = box->rows[static_cast<size_t>(i)];
            open(*box, h);
        });
    box_ = box;
    input_.find_wait("Reading the documentation\xE2\x80\xA6");
    input_.find_on_alt([this, weak = std::weak_ptr<Box>(box)](u32 key) {
        const std::shared_ptr<Box> b = weak.lock();
        if (!b || key < SDLK_1 || key >= SDLK_1 + kDocSources) return false;
        const DocSource s = static_cast<DocSource>(key - SDLK_1);
        without_[at(s)] = !without_[at(s)];
        if (without(s)) {
            b->hits[at(s)].clear();
            b->told[at(s)] = true;
            list(*b);
        } else {
            b->told[at(s)] = false;
            look(b, s);
            ask_one(b, s);
            footer(*b);
        }
        return true;
    });
    footer(*box);
    for (size_t i = 0; i < kDocSources; ++i)
        if (!without_[i]) look(box, static_cast<DocSource>(i));
}

void DocSearchFeature::sources() {
    const auto give = [&](DocSource s, std::shared_ptr<DocFinder> f) {
        Source& x = sources_[at(s)];
        x.finder = std::move(f);
        const std::string name = doc_source_name(s);
        x.reads = JobLane(name + " read");
        x.asks = JobLane(name + " asked");
    };
    if (!sources_[at(DocSource::kSets)].finder)
        give(DocSource::kSets, std::make_shared<DocSetFinder>([] { return DevDocsFeature::names_stamp() + DocsetsFeature::names_stamp(); },
                                                             [](DocNames* names, std::string* wrong) {
                                                                 DevDocsFeature::names(names);
                                                                 DocsetsFeature::names(names, wrong);
                                                             }));
    // (The man pages of the machine the file in front is on, as "Open a man page…" reads them.)
    const std::string* const root = workspace_.open_folder();
    const Doc* const front = docs_.front_doc();
    std::string where = front && !front->docs ? front->ed.path : std::string(), host, there;
    if (where.empty() && root) where = *root;
    if (!split_remote(where, &host, &there)) host.clear();
    if (!man_ || man_->host() != host) give(DocSource::kMan, man_ = std::make_shared<DocManFinder>(host));
    if (const std::string db = library_.database(); !sources_[at(DocSource::kPdfs)].finder || db != library_db_) {
        library_db_ = db;
        give(DocSource::kPdfs, std::make_shared<DocPdfFinder>(db));
    }
    if (!project_) give(DocSource::kProject, project_ = std::make_shared<DocProjectFinder>());
    NotesIndex* const notes = without(DocSource::kNotes) ? nullptr : notes_.index_there();
    const Config& c = workspace_.config();
    DocProjectFinder::Where at;
    at.root = root ? *root : std::string();
    at.files.ignore = c.search_ignore;
    at.files.gitignore = c.search_gitignore;
    at.files.hidden = false;
    if (!is_remote(at.root)) at.files.also = workspace_.extra_folders();
    at.vendor = c.vendor_globs;
    if (notes)
        for (const NoteFolder& f : notes->folders().all()) at.without.push_back(f.path);
    if (std::ranges::find(at.without, at.root) != at.without.end()) at.root.clear();  // (the Notes window's folder: its files are the notes)
    project_->set(std::move(at));
}

// A source read, or looked at again for what is new in it; asked again
// once it has been.
void DocSearchFeature::look(const std::shared_ptr<Box>& box, DocSource s) {
    if (s == DocSource::kNotes) {
        NotesIndex* const ix = notes_.index_there();
        if (!ix) return;
        if (ix->busy())  // (still being read: asked again once it has been)
            ix->read([this, weak = std::weak_ptr<Box>(box), main = tasks_.main_queue().handle()] {
                main.post([this, weak] {
                    if (const std::shared_ptr<Box> b = weak.lock(); b && !without(DocSource::kNotes)) ask_one(b, DocSource::kNotes);
                });
            });
        return;
    }
    Source& x = sources_[at(s)];
    x.reads.post(
        [this, s, finder = x.finder, weak = std::weak_ptr<Box>(box), main = tasks_.main_queue().handle()](const CancelToken& token) {
            if (weak.expired()) return;  // (shut before its turn came)
            const auto again = [&] {
                main.post([this, s, weak] {
                    if (const std::shared_ptr<Box> b = weak.lock(); b && !without(s)) ask_one(b, s);
                });
            };
            finder->look(token.stop(), again);
            if (!token.stop().stop_requested()) again();
        },
        {.supersede = false});
}

void DocSearchFeature::ask(const std::shared_ptr<Box>& box) {
    box->asked = ++asked_;
    box->asked_ns = now_ns();
    box->found_ns = box->shown_ns = 0;
    for (size_t i = 0; i < kDocSources; ++i) {
        box->told[i] = without_[i];
        box->hits[i].clear();
    }
    for (size_t i = 0; i < kDocSources; ++i)
        if (!without_[i]) ask_one(box, static_cast<DocSource>(i));
}

void DocSearchFeature::ask_one(const std::shared_ptr<Box>& box, DocSource s) {
    DocAsk question{doc_words(box->typed), box->typed, box->lang, kMostOfEach};
    if (question.words.empty() && (s == DocSource::kNotes || s == DocSource::kProject)) question.most = 40;  // (nothing typed: the first few of each)
    const auto answer = [this, s, asked = box->asked, weak = std::weak_ptr<Box>(box), main = tasks_.main_queue().handle()](bool read, std::vector<DocHit> hits) {
        main.post([this, s, asked, weak, read, at = now_ns(), hits = std::move(hits)]() mutable { told(weak, asked, s, read, at, std::move(hits)); });
    };
    if (s == DocSource::kNotes) {
        NotesIndex* const ix = notes_.index_there();
        if (!ix) return answer(true, {});
        ix->ask([answer, question, folders = ix->folders()](NotesAll* db) {
            std::vector<NoteHit> hits;
            if (db) db->find(notes_query(question.typed), question.most, &hits);
            answer(true, note_hits(hits, folders, question.words));
        });
        return;
    }
    sources_[at(s)].asks.post([answer, question, finder = sources_[at(s)].finder](const CancelToken& token) {
        std::vector<DocHit> hits;
        const bool read = finder->find(question, &hits);
        if (token.current()) answer(read, std::move(hits));
    });
}

// (The main thread) a source's answer: listed with those the others have given.
void DocSearchFeature::told(const std::weak_ptr<Box>& box, u64 asked, DocSource s, bool read, u64 found_ns, std::vector<DocHit> hits) {
    const std::shared_ptr<Box> b = box.lock();  // (the box may be shut by now)
    if (!b || b->asked != asked || without(s)) return;
    if (s != DocSource::kNotes)
        if (const std::string wrong = sources_[at(s)].finder->wrong(); !wrong.empty() && said_.find(wrong) == std::string::npos) said_ += wrong + "\n", status_.notify(wrong, 1);
    if (!read) return;  // (nothing read there yet: asked again once there is)
    const bool first = !b->found_ns && !hits.empty();
    if (first) b->found_ns = found_ns;
    b->told[at(s)] = true;
    b->hits[at(s)] = std::move(hits);
    list(*b);
    if (first) b->shown_ns = now_ns();
}

void DocSearchFeature::list(Box& box) {
    if (!status_.find_open()) return;
    std::vector<DocHit> rows = doc_merged(box.hits, kMostRows);
    footer(box);
    if (rows.empty() && !std::ranges::all_of(box.told, [](bool t) { return t; })) return;  // (more may come: not "nothing found" yet)
    FindBox& f = input_.find_state();
    // (The row gone to with the arrows stays the one chosen, wherever later answers put it.)
    const bool moved = f.sel > 0 && f.sel < box.rows.size();
    const DocHit chosen = moved ? box.rows[f.sel] : DocHit{};
    if (rows == box.rows && !f.items.empty()) return;
    box.rows = std::move(rows);
    std::vector<std::string> items, notes;
    for (const DocHit& h : box.rows) items.push_back(doc_row(h)), notes.push_back(h.where);
    status_.find_set_items(std::move(items));
    status_.find_notes(std::move(notes));
    if (moved)
        if (const auto it = std::ranges::find(box.rows, chosen); it != box.rows.end()) f.sel = static_cast<u32>(it - box.rows.begin()), f.touch();
}

// "Option+1 docsets 12, 2 man 3, 3 PDFs …, 4 project off, 5 notes 1": how
// many each has, and the keys that leave one out (short: all five fit the box).
void DocSearchFeature::footer(const Box& box) {
    std::string said = kPrimaryMod == SDL_KMOD_GUI ? "Option+" : "Alt+";
    for (size_t i = 0; i < kDocSources; ++i) {
        const size_t n = box.hits[i].size();
        const DocSource s = static_cast<DocSource>(i);
        said += (i ? ", " : "") + std::to_string(i + 1) + " " + (s == DocSource::kMan ? "man" : doc_source_name(s)) + " " +
                (without_[i] ? "off" : !box.told[i] ? "\xE2\x80\xA6" : std::to_string(n) + (n >= kMostOfEach ? "+" : ""));
    }
    status_.find_ask_footer(said);
}

void DocSearchFeature::open(const Box& box, const DocHit& h) {
    switch (h.from) {
    case DocSource::kSets:
        if (h.path.starts_with("devdocs:")) (void)devdocs_.open(h.path.substr(8), h.page, h.title);
        else (void)docsets_.open_in(h.path, h.page, h.title);
        break;
    case DocSource::kMan: pages_.man_open(h.title); break;
    case DocSource::kPdfs: library_.open(h.path, static_cast<int>(h.line), h.score == kDocText ? doc_words(box.typed).longest() : std::string()); break;
    case DocSource::kProject:
    case DocSource::kNotes: docs_.open_at(h.path, h.line, h.col); break;
    }
}

bool DocSearchFeature::busy() const {
    const NotesIndex* const notes = box_.expired() ? nullptr : notes_.index_there();
    return (notes && (notes->busy() || notes->asking())) || std::ranges::any_of(sources_, [](const Source& s) { return s.reads.busy() || s.asks.busy(); });
}

std::string DocSearchFeature::dump() const {
    const std::shared_ptr<Box> b = box_.lock();
    if (!b) return "shut";
    const auto ms = [&](u64 ns) { return ns ? std::to_string((ns - b->asked_ns) / 1'000'000) + " ms" : std::string("none"); };
    return "found in " + ms(b->found_ns) + ", listed in " + ms(b->shown_ns);
}

}  // namespace blit
