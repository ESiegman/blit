// Dash and Zeal docsets in the Docs tab (milestone 24): the docsets Dash or
// Zeal has downloaded (Dash's DocSets folder on a Mac, Zeal's docsets
// folder; with $BLIT_DOCSETS set, even empty, its folders alone, apart by
// ":"), each a .docset folder whose index is SQLite (docSet.dsidx: Dash's
// searchIndex table, or the Core Data tables of Apple's older ones) and
// whose pages are HTML files in it. Their entries are among "Search the
// documentation"'s, and "Search the docsets…" lists them alone; K looks a
// name up in them after DevDocs' sets; a page is read as the Docs tab reads
// HTML (htmldoc.hpp), its links to the docset's other pages followed in
// it. Nothing is downloaded: Dash or Zeal does that.
//
// Other markups (also milestone 24): reStructuredText through docutils
// (rst2html, else pandoc), Org, Textile and MediaWiki through pandoc,
// AsciiDoc through asciidoctor: each run as an engine (here, or on the
// file's machine) on the file's text, its HTML read into the Docs tab as
// Markdown is. One that is not installed is said to be, and not installed.
#include <SDL3/SDL.h>

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "appdocsets.hpp"
#include "datafile.hpp"
#include "doc.hpp"
#include "docsearch.hpp"
#include "docsources.hpp"
#include "fsio.hpp"
#include "htmldoc.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "sql.hpp"
#include "wake.hpp"

namespace blit {

struct Docsets {
    struct Entry {
        std::string name, type, path;  // (path: in its Documents folder, with its #anchor)
    };
    struct Set {
        std::string dir, name;  // (dir: the .docset folder)
        std::vector<Entry> entries;
        std::string why;
        std::unique_ptr<SqlDb> index;  // (open, once a name has been looked up in it)
        bool opened = false;
    };
    std::vector<Set> sets;
};

namespace {

std::string home() {
    const char* h = SDL_getenv("HOME");
    return h ? h : "";
}

// (the folders docsets are in: $BLIT_DOCSETS's, Dash's and Zeal's)
std::vector<std::string> docset_folders() {
    std::vector<std::string> out;
    if (const char* e = SDL_getenv("BLIT_DOCSETS")) {  // (set, even empty: those alone; the tests' own)
        std::string_view s = e;
        while (!s.empty()) {
            const size_t c = s.find(':');
            if (c) out.emplace_back(s.substr(0, c));
            s = c == std::string_view::npos ? std::string_view{} : s.substr(c + 1);
        }
        return out;
    }
    const std::string h = home();
    if (h.empty()) return out;
    out.push_back(h + "/Library/Application Support/Dash/DocSets");
    out.push_back(h + "/Library/Application Support/Zeal/Zeal/docsets");
    out.push_back(h + "/.local/share/Zeal/Zeal/docsets");
    if (const char* x = SDL_getenv("XDG_DATA_HOME"); x && *x) out.push_back(std::string(x) + "/Zeal/Zeal/docsets");
    return out;
}

// A docset's name, as its Info.plist says (CFBundleName), else its folder's.
std::string docset_name(const std::string& dir) {
    std::string plist;
    if (fs_read(dir + "/Contents/Info.plist", &plist, 1u << 20)) {
        const size_t k = plist.find("<key>CFBundleName</key>");
        if (k != std::string::npos) {
            const size_t a = plist.find("<string>", k), b = plist.find("</string>", k);
            if (a != std::string::npos && b != std::string::npos && b > a + 8) return plist.substr(a + 8, b - a - 8);
        }
    }
    std::string leaf = dir.substr(dir.find_last_of('/') + 1);
    if (leaf.ends_with(".docset")) leaf.resize(leaf.size() - 7);
    return leaf;
}

constexpr const char* kReadingDocsets = "Reading the docsets\xE2\x80\xA6";

// (a Dash path's <dash_entry_…> parts taken out)
std::string clean_path(std::string p) {
    for (size_t a; (a = p.find("<dash_entry_")) != std::string::npos;) {
        const size_t b = p.find('>', a);
        if (b == std::string::npos) break;
        p.erase(a, b + 1 - a);
    }
    return p;
}

std::unique_ptr<SqlDb> docset_index(const Docsets::Set& s, std::string* why) { return SqlDb::open_file(s.dir + "/Contents/Resources/docSet.dsidx", why); }

// Entries of a docset's index, name, type and path: Dash's table, else the
// Core Data one; those of these names (SQL's list of them), or all ("").
std::unique_ptr<SqlTable> docset_entries(SqlDb& db, const std::string& names, const std::stop_token& stop, std::string* why) {
    bool cut = false;
    auto of = [&](const char* column) { return names.empty() ? std::string() : std::string(" WHERE ") + column + " IN (" + names + ")"; };
    std::unique_ptr<SqlTable> t = db.query("SELECT name, type, path FROM searchIndex" + of("name"), 2'000'000, stop, "docset", &cut, why);
    if (!t) {
        t = db.query("SELECT ZTOKENNAME, ZTYPENAME, ZPATH || CASE WHEN ZANCHOR IS NULL OR ZANCHOR = '' THEN '' ELSE '#' || ZANCHOR END FROM ZTOKEN "
                      "JOIN ZTOKENMETAINFORMATION ON ZTOKEN.ZMETAINFORMATION = ZTOKENMETAINFORMATION.Z_PK "
                      "JOIN ZFILEPATH ON ZTOKENMETAINFORMATION.ZFILE = ZFILEPATH.Z_PK "
                      "JOIN ZTOKENTYPE ON ZTOKEN.ZTOKENTYPE = ZTOKENTYPE.Z_PK" + of("ZTOKENNAME"),
                      2'000'000, stop, "docset", &cut, why);
    }
    return t;
}

// A docset's whole index, read (a worker's: it may have a million entries).
void docset_read(Docsets::Set& s, const std::stop_token& stop) {
    std::string why;
    const std::unique_ptr<SqlDb> db = docset_index(s, &why);
    if (!db) return void(s.why = why.empty() ? "its index cannot be read" : why);
    const std::unique_ptr<SqlTable> t = docset_entries(*db, {}, stop, &why);
    if (!t) return void(s.why = why.empty() ? "its index has no entries this reads" : why);
    s.entries.reserve(t->rows());
    for (u64 r = 0; r < t->rows(); ++r) s.entries.push_back({t->cell(r, 0), t->cell(r, 1), clean_path(t->cell(r, 2))});
}

// The docsets there are, by name, their entries not read yet.
std::vector<Docsets::Set> docsets_there() {
    std::vector<Docsets::Set> sets;
    for (const std::string& folder : docset_folders())
        for (const FsEntry& e : fs_list(folder)) {
            if (!e.dir) continue;
            std::vector<std::string> dirs;
            if (e.name.ends_with(".docset")) dirs.push_back(folder + "/" + e.name);
            else  // (Dash's: a folder of its own for each)
                for (const FsEntry& in : fs_list(folder + "/" + e.name))
                    if (in.dir && in.name.ends_with(".docset")) dirs.push_back(folder + "/" + e.name + "/" + in.name);
            for (std::string& dir : dirs) {
                if (std::ranges::any_of(sets, [&](const Docsets::Set& s) { return s.dir == dir; })) continue;
                Docsets::Set s;
                s.name = docset_name(dir);
                s.dir = std::move(dir);
                sets.push_back(std::move(s));
            }
        }
    std::ranges::sort(sets, {}, &Docsets::Set::name);
    return sets;
}

}  // namespace

std::string DocsetsFeature::names_stamp() {
    std::string out;
    for (const Docsets::Set& s : docsets_there()) out += s.dir + " " + doc_file_stamp(s.dir + "/Contents/Resources/docSet.dsidx") + "\n";
    return out;
}

void DocsetsFeature::names(DocNames* to, std::string* wrong) {
    for (Docsets::Set& s : docsets_there()) {
        docset_read(s, {});
        if (!s.why.empty()) *wrong += (wrong->empty() ? "Docset " : "; docset ") + s.name + ": " + s.why;
        const u32 set = to->add_set(s.name + " docset", s.dir, doc_set_language(s.name));
        for (const Docsets::Entry& e : s.entries) to->add(set, e.name, e.type, e.path);
    }
}

// A docset's page (its path in the Documents folder, with its #anchor),
// read into the Docs tab; one that is a web address, as the Docs tab has
// such addresses.
bool DocsetsFeature::open_in(const std::string& dir, const std::string& path, const std::string& title) {
    if (path.starts_with("http://") || path.starts_with("https://")) {
        panels_.docs_url(path);
        return true;
    }
    const std::string file = dir + "/Contents/Resources/Documents/" + path.substr(0, path.find('#'));
    std::string text;
    if (!fs_read(file, &text, 64u << 20)) return status_.notify("Cannot read " + file, 1), true;
    const size_t hash = path.find('#');
    const std::string url = "file://" + file + (hash == std::string::npos ? std::string() : path.substr(hash));
    const HtmlDoc h = html_read(text, url);
    panels_.open_page(!title.empty() ? title : h.title.empty() ? path.substr(0, path.find('#')) : h.title, h.markdown, url);
    return true;
}

// K's lookup: the name as an entry of a docset (of several, the first's, by
// docset's name); false if none has it. Each docset is asked for the name
// alone (Dash's have an index of them), and none for long: K waits.
bool DocsetsFeature::lookup(const std::string& name) {
    if (!docsets_) {
        docsets_ = std::make_shared<Docsets>();
        docsets_->sets = docsets_there();
    }
    const auto quoted = [](const std::string& s) {
        std::string q = "'";
        for (const char c : s) q += c == '\'' ? std::string("''") : std::string(1, c);
        return q + "'";
    };
    const std::string names = quoted(name) + ", " + quoted(name + "()");
    constexpr u32 kLookMs = 500;
    for (Docsets::Set& s : docsets_->sets) {
        std::string why;
        if (!std::exchange(s.opened, true)) {
            s.index = docset_index(s, &why);
            if (s.index) s.index->time_limit(kLookMs);
        }
        if (!s.index) continue;
        const std::unique_ptr<SqlTable> t = docset_entries(*s.index, names, {}, &why);
        if (t && t->rows()) return open_in(s.dir, clean_path(t->cell(0, 2)), t->cell(0, 0));
    }
    return false;
}

// "Search the docsets…": their entries alone, read on a worker.
void DocsetsFeature::search() {
    if (std::exchange(searching_, true)) return;
    status_.notify(kReadingDocsets);
    tasks_.job([this](std::stop_token stop) -> std::function<void()> {
        auto ds = std::make_shared<Docsets>();
        ds->sets = docsets_there();
        for (Docsets::Set& s : ds->sets) docset_read(s, stop);
        return [this, ds] {
            searching_ = false;
            status_.unnotify(kReadingDocsets);
            choose(*ds);
        };
    });
}

void DocsetsFeature::choose(const Docsets& ds) {
    if (ds.sets.empty()) {  // (where they were looked for, by the program that downloads them, and what to use meanwhile)
#if defined(__APPLE__)
        const char* where = "~/Library/Application Support/Dash/DocSets or Zeal's";
        const char* who = "Dash or Zeal";
#else
        const char* where = "~/.local/share/Zeal/Zeal/docsets";
        const char* who = "Zeal";
#endif
        return status_.notify(std::string("No docsets in ") + where + ": " + who + " downloads them there. \"Search the documentation\xE2\x80\xA6\" searches what is on this machine meanwhile", 1);
    }
    std::vector<std::string> items;
    std::vector<std::pair<std::string, std::string>> where;  // (the docset's folder, the page)
    for (const Docsets::Set& s : ds.sets)
        for (const Docsets::Entry& e : s.entries) {
            items.push_back(e.name + "  \xC2\xB7 " + (e.type.empty() ? std::string() : e.type + "  \xC2\xB7 ") + s.name);
            where.emplace_back(s.dir, e.path);
        }
    for (const Docsets::Set& s : ds.sets)
        if (!s.why.empty()) status_.notify("Docset " + s.name + ": " + s.why, 1);
    if (items.empty()) return status_.notify("The docsets have no entries", 1);
    status_.choose("Docsets", std::move(items), [this, where](int i) {
        if (i >= 0 && static_cast<size_t>(i) < where.size()) (void)open_in(where[static_cast<size_t>(i)].first, where[static_cast<size_t>(i)].second);
    });
}

// ---------------------------------------------------------------- other markups

namespace {

struct Markup {
    const char* ext;
    const char* none;    // (said when nothing can read it: the machine's name after it)
    const char* script;  // (sh: the first program there is, its name said on stderr first)
};

constexpr Markup kMarkups[] = {
    {".rst", "neither rst2html (docutils) nor pandoc is installed on ",
     "for p in rst2html5 rst2html rst2html5.py rst2html.py; do if command -v $p >/dev/null 2>&1; then echo \"blit-engine $p\" >&2; exec $p; fi; done; "
     "if command -v pandoc >/dev/null 2>&1; then echo 'blit-engine pandoc' >&2; exec pandoc -f rst -t html5 -s; fi; exit 127"},
    {".rest", "neither rst2html (docutils) nor pandoc is installed on ",
     "for p in rst2html5 rst2html rst2html5.py rst2html.py; do if command -v $p >/dev/null 2>&1; then echo \"blit-engine $p\" >&2; exec $p; fi; done; "
     "if command -v pandoc >/dev/null 2>&1; then echo 'blit-engine pandoc' >&2; exec pandoc -f rst -t html5 -s; fi; exit 127"},
    {".org", "pandoc is not installed on ", "command -v pandoc >/dev/null 2>&1 || exit 127; echo 'blit-engine pandoc' >&2; exec pandoc -f org -t html5 -s"},
    {".textile", "pandoc is not installed on ", "command -v pandoc >/dev/null 2>&1 || exit 127; echo 'blit-engine pandoc' >&2; exec pandoc -f textile -t html5 -s"},
    {".mediawiki", "pandoc is not installed on ", "command -v pandoc >/dev/null 2>&1 || exit 127; echo 'blit-engine pandoc' >&2; exec pandoc -f mediawiki -t html5 -s"},
    {".wiki", "pandoc is not installed on ", "command -v pandoc >/dev/null 2>&1 || exit 127; echo 'blit-engine pandoc' >&2; exec pandoc -f mediawiki -t html5 -s"},
    {".adoc", "asciidoctor is not installed on ", "command -v asciidoctor >/dev/null 2>&1 || exit 127; echo 'blit-engine asciidoctor' >&2; exec asciidoctor -o - -"},
    {".asciidoc", "asciidoctor is not installed on ", "command -v asciidoctor >/dev/null 2>&1 || exit 127; echo 'blit-engine asciidoctor' >&2; exec asciidoctor -o - -"},
};

const Markup* markup_of(const std::string& path) {
    for (const Markup& m : kMarkups)
        if (path.ends_with(m.ext)) return &m;
    return nullptr;
}

}  // namespace

struct DocsetsFeature::MarkupUi {
    struct Done {
        std::string title, url, html, why, engine;
        std::thread::id by;  // (its worker, done but for ending)
    };
    std::mutex mu;
    std::vector<Done> done;
    std::vector<std::jthread> workers;
    u32 working = 0;
};

bool DocsetsFeature::is_markup_path(const std::string& path) { return markup_of(path) != nullptr; }

DocsetsFeature::DocsetsFeature(BufferAccess& docs, PanelHost& panels, Status& status, TaskRunner& tasks) : docs_(docs), panels_(panels), status_(status), tasks_(tasks) {}
// (Its workers, which use it, are stopped and joined as it goes.)
DocsetsFeature::~DocsetsFeature() = default;

// A markup file (the one in front) read through its program into the Docs tab.
void DocsetsFeature::markup_open() {
    const Doc& d = *docs_.front_doc();
    const Markup* m = markup_of(d.ed.path);
    if (!m) return status_.notify("Not a markup blit reads through another program", 1);
    if (!markup_ui_) markup_ui_ = std::make_unique<MarkupUi>();
    const std::unique_ptr<MarkupUi>& ui = markup_ui_;
    std::string host, there;
    if (is_remote(d.ed.path)) split_remote(d.ed.path, &host, &there);
    const std::string leaf = d.ed.path.substr(d.ed.path.find_last_of('/') + 1);
    const std::string url = is_remote(d.ed.path) ? std::string() : "file://" + full_path(d.ed.path);
    std::string text = d.ed.buf.text(0, d.ed.buf.size());
    ++ui->working;
    status_.notify("Reading " + leaf + "\xE2\x80\xA6");
    ui->workers.emplace_back([ui = ui.get(), host, leaf, url, text = std::move(text), m](std::stop_token stop) {
        MarkupUi::Done done;
        done.title = leaf, done.url = url, done.by = std::this_thread::get_id();
        std::string err, why;
        int code = 0;
        if (!engine_capture(host, {"/bin/sh", "-c", m->script}, text, 60'000, stop, &done.html, &err, &code, &why)) done.why = why;
        else if (code == 127) {
            done.why = m->none + machine_name(host);
            missing_note(std::string_view(m->none).starts_with("asciidoctor") ? "asciidoctor" : "pandoc", host);  // (its Install on this toast)
        }
        else if (code != 0) {
            std::string e = err;
            if (e.starts_with("blit-engine ")) e = e.substr(e.find('\n') == std::string::npos ? e.size() : e.find('\n') + 1);
            done.why = e.substr(0, e.find('\n'));
            if (done.why.empty()) done.why = "it ended (" + std::to_string(code) + ")";
        }
        if (err.starts_with("blit-engine ")) done.engine = err.substr(12, err.find('\n') - 12);
        std::lock_guard lock(ui->mu);
        ui->done.push_back(std::move(done));
        post_wake(Wake::kWorkbench);
    });
}

bool DocsetsFeature::markup_busy() const { return markup_ui_ && markup_ui_->working; }

void DocsetsFeature::markup_done() {
    if (!markup_ui_) return;
    MarkupUi& ui = *markup_ui_;
    std::vector<MarkupUi::Done> done;
    {
        std::lock_guard lock(ui.mu);
        done.swap(ui.done);
    }
    for (MarkupUi::Done& x : done) {
        ui.working = ui.working ? ui.working - 1 : 0;
        std::erase_if(ui.workers, [&](const std::jthread& th) { return th.get_id() == x.by; });  // (joined: it is at its end)
        status_.unnotify("Reading " + x.title + "\xE2\x80\xA6");
        if (!x.why.empty()) {
            status_.notify(x.title + ": " + x.why, 1);
            continue;
        }
        markup_engine_ = x.engine;
        const HtmlDoc h = html_read(x.html, x.url);
        panels_.open_page(h.title.empty() ? x.title : h.title, h.markdown, x.url);
    }
}

}  // namespace blit
