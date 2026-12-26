// The document library in the app (doclib.hpp): its folders from the
// settings (docs.pdfs, the user's and the project file's), "Search the
// document library…", K on a register's name, and DOCID#page=N links.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <memory>
#include <utility>

#include "applibrary.hpp"
#include "doc.hpp"
#include "doclib.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "paths.hpp"
#include "remote.hpp"

namespace blit {

namespace {

// A register's name as datasheets write it: capitals, digits and "_",
// three or more, a capital first (RCC_AHB1ENR, MODER, CR1).
bool register_like(const std::string& w) {
    if (w.size() < 3 || !std::isupper(static_cast<unsigned char>(w[0]))) return false;
    for (const char c : w)
        if (!std::isupper(static_cast<unsigned char>(c)) && !std::isdigit(static_cast<unsigned char>(c)) && c != '_') return false;
    return true;
}

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

}  // namespace

void LibraryFeature::sync(bool again) {
    std::vector<std::string> folders;
    const std::string* root = workspace_.open_folder();
    for (const std::string& f : workspace_.config().docs_pdfs) {
        if (f.empty() || is_remote(f)) continue;  // (this machine's only)
        if (f == "~" || f.starts_with("~/")) folders.push_back(home_dir() + f.substr(1));
        else if (f[0] == '/') folders.push_back(f);
        else if (root && !is_remote(*root)) folders.push_back(*root + "/" + f);
    }
    if (const std::string packs = cache_dir() + "/docs/packs"; !cache_dir().empty() && fs_kind(packs) == 2) folders.push_back(packs);  // (the books of the packs fetched: apppacks.cpp)
    if (folders.empty() && !library_) return;
    if (library_ && folders == library_->folders() && !again) return;
    if (!library_) {
        const std::string cache = cache_dir();
        if (cache.empty()) return;
        library_ = std::make_shared<DocLibrary>(cache + "/docs/library.db");
    }
    library_->set_folders(std::move(folders));
}

bool LibraryFeature::busy() const { return library_ && library_->busy(); }

bool LibraryFeature::any() const { return library_ && !library_->folders().empty(); }
std::vector<std::string> LibraryFeature::named(const std::string& file) const { return library_ ? library_->named(file) : std::vector<std::string>(); }
std::vector<std::pair<std::string, int>> LibraryFeature::having(const std::string& words) const { return library_ ? library_->having(words) : std::vector<std::pair<std::string, int>>(); }
std::string LibraryFeature::database() const { return library_ && !library_->folders().empty() ? cache_dir() + "/docs/library.db" : std::string(); }

// "Search the document library…": its pages with every word typed (the
// best first, each with its words in their place); with nothing typed, its
// documents. Looked for on a worker, for a large library takes a while: the
// rows before stay until the answer to what is typed last has come. One
// chosen opens at its page, the words found there.
struct LibraryFeature::Box {
    u64 asked = 0;  // (the last question; an answer to one before it is dropped)
    std::string words;  // what the rows are for
    std::vector<DocLibrary::Hit> hits;
};

void LibraryFeature::search() {
    if (!library_ || library_->folders().empty()) return status_.notify("No document library: docs.pdfs in Settings names its folders", 1);
    if (!reader_) reader_ = std::make_shared<const DocLibraryReader>(cache_dir() + "/docs/library.db");
    auto box = std::make_shared<Box>();
    status_.find_live_rows(
        "Search the document library", [this, box](const std::string& typed) { ask(box, typed); },
        [this, box](int i) {
            if (i < 0 || static_cast<size_t>(i) >= box->hits.size()) return;
            const DocLibrary::Hit h = box->hits[static_cast<size_t>(i)];
            std::string find, w;  // (its longest word found there: a page's words are seldom side by side as typed)
            for (const char c : box->words + " ") {
                if (c != ' ') w += c;
                else if (w.size() > find.size()) find = std::exchange(w, {});
                else w.clear();
            }
            open(h.path, h.page, find);
        });
    status_.find_ask_footer(library_->status());
}

void LibraryFeature::ask(const std::shared_ptr<Box>& box, const std::string& typed) {
    asks_.post([this, typed, asked = ++box->asked, weak = std::weak_ptr<Box>(box), reader = reader_, main = tasks_.main_queue().handle()](const CancelToken& token) {
        std::vector<DocLibrary::Hit> hits;
        std::vector<std::string> rows;
        if (typed.find_first_not_of(' ') == std::string::npos) {
            for (const DocLibrary::Doc& d : reader->docs()) {
                hits.push_back({d.path, d.id, 0, {}});
                rows.push_back(d.id + "   " + std::to_string(d.pages) + (d.pages == 1 ? " page   " : " pages   ") + tilde_path(parent_of(d.path)));
            }
        } else {
            hits = reader->search(typed, 200);
            for (const DocLibrary::Hit& h : hits) rows.push_back(h.id + " p. " + std::to_string(h.page + 1) + "   " + h.snippet);
        }
        if (!token.current()) return;
        main.post([this, typed, asked, weak, hits = std::move(hits), rows = std::move(rows)]() mutable {
            const std::shared_ptr<Box> b = weak.lock();  // (the box may be shut by now)
            if (!b || b->asked != asked) return;
            b->words = typed;
            b->hits = std::move(hits);
            status_.find_set_items(std::move(rows));
        });
    });
}

// A document of the library at a page (from 0), what is looked for found
// there: in its tab if it has one, else in a split to the right of a file
// being edited (where the Docs tab is, if there is one), as K's pages go.
void LibraryFeature::open(const std::string& path, int page, const std::string& find) { panels_.pdf_open_beside(path, page, find); }

// K on a register's name (RCC_AHB1ENR; AHB1ENR in RCC->AHB1ENR, its
// peripheral's name and its own as the manuals write them tried first):
// the library's page for it. False where it is not one, or the library
// has no page with it (K goes on to the server's hover).
bool LibraryFeature::k() {
    if (!library_ || library_->folders().empty() || docs_.front_doc()->docs || docs_.front_doc()->pdf || docs_.front_doc()->image) return false;
    const Buffer& b = docs_.front_doc()->ed.buf;
    const u64 off = docs_.front_doc()->ed.cursor(), line = b.line_of(off), start = b.line_start(line);
    const std::string text = b.text(start, docs_.front_doc()->ed.line_end(line) - start);
    size_t w0 = static_cast<size_t>(off - start), w1 = w0;
    while (w0 > 0 && name_char(text[w0 - 1])) --w0;
    while (w1 < text.size() && name_char(text[w1])) ++w1;
    const std::string word = text.substr(w0, w1 - w0);
    if (!register_like(word)) return false;
    std::vector<std::string> tries;
    size_t p = w0;  // (RCC->AHB1ENR, RCC.AHB1ENR: RCC_AHB1ENR first)
    if (p >= 2 && text.compare(p - 2, 2, "->") == 0) p -= 2;
    else if (p >= 1 && text[p - 1] == '.') p -= 1;
    if (p < w0) {
        size_t q = p;
        while (q > 0 && name_char(text[q - 1])) --q;
        if (const std::string periph = text.substr(q, p - q); register_like(periph)) tries.push_back(periph + "_" + word);
    }
    tries.push_back(word);
    for (const std::string& t : tries)
        if (const std::vector<DocLibrary::Hit> hits = library_->name(t, 1); !hits.empty()) {
            open(hits[0].path, hits[0].page, t);
            return true;
        }
    return false;
}

// A link to a document of the library and a page of it: DOCID#page=N
// (RM0090#page=123: the reference manual RM0090, its page 123), or
// DOCID#N. False if it is not one, or no document has that id.
bool LibraryFeature::link(const std::string& link) {
    if (!library_) return false;
    const size_t hash = link.find('#');
    if (hash == std::string::npos || hash == 0 || link.find('/') != std::string::npos || link.find(':') != std::string::npos) return false;
    std::string n = link.substr(hash + 1);
    if (n.starts_with("page=")) n.erase(0, 5);
    if (n.empty() || n.size() > 6 || !std::all_of(n.begin(), n.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) return false;
    const std::string path = library_->path_of(link.substr(0, hash));
    if (path.empty()) return false;
    open(path, std::max(0, std::stoi(n) - 1), {});
    return true;
}

// (The tests.) "status": what it holds or is doing; "docs": its documents;
// "find:WORDS": the pages found; "name:WORD": K's pages for it.
std::string LibraryFeature::dump(const std::string& what) {
    if (!library_) return "no library";
    std::string out;
    if (what == "status" || what.empty()) return library_->status();
    if (what == "docs") {
        for (const DocLibrary::Doc& d : library_->docs()) out += (out.empty() ? "" : " | ") + d.id + " " + std::to_string(d.pages);
        return out;
    }
    const bool name = what.starts_with("name:");
    if (what.starts_with("find:") || name) {
        const std::vector<DocLibrary::Hit> hits = name ? library_->name(what.substr(5), 5) : library_->search(what.substr(5), 5);
        for (const DocLibrary::Hit& h : hits) out += (out.empty() ? "" : " | ") + h.id + " p" + std::to_string(h.page + 1) + (h.snippet.empty() ? "" : ": " + h.snippet);
        return out.empty() ? "none" : out;
    }
    return "?";
}

}  // namespace blit
