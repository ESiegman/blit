// A document's citations (appcite.hpp).
#include "appcite.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include <sys/stat.h>

#include "doc.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "notefolders.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostOffered = 100;       // keys, in the list an @ opens
constexpr u64 kMostBib = 64u << 20;        // a .bib file larger than this is not read
constexpr u64 kLookAgain = 2'000'000'000;  // how long after files were looked at they are looked at again (another machine's: 8 times that)
constexpr u64 kFront = 16 * 1024;          // the front matter is looked for in this much of a text

std::string stamp_of(const std::string& path) {
    if (is_remote(path)) return std::to_string(fs_remote_stamp(path));
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return "none";
    return std::to_string(static_cast<long long>(st.st_mtime)) + "," + std::to_string(static_cast<long long>(st.st_size)) + "," + std::to_string(static_cast<unsigned long long>(st.st_ino));
}

std::string of_home(const std::string& path) {  // ("~/x": the home folder's)
    const char* const home = std::getenv("HOME");
    return path.starts_with("~/") && home ? home + path.substr(1) : path;
}

bool under(const std::string& path, std::string root) {
    while (root.ends_with('/')) root.pop_back();
    return !root.empty() && (path == root || (path.starts_with(root) && path[root.size()] == '/'));
}

}  // namespace

std::string CiteAsk::key() const {
    std::string k = folder + "\n" + root;
    for (const std::string& f : files) k += "\n" + f;
    return k;
}

std::shared_ptr<const CiteBook> cite_load(const CiteAsk& ask, std::string* stamp, std::stop_token stop) {
    std::vector<std::string> files;
    for (const std::string& f : ask.files) {
        if (f.starts_with('/')) {
            std::string host, there;
            files.push_back(split_remote(ask.folder, &host, &there) ? remote_path(host, f) : f);
        } else {
            files.push_back(f.starts_with("~/") ? of_home(f) : ask.folder + "/" + f);
        }
        if (!files.back().ends_with(".bib") && fs_kind(files.back()) == 0) files.back() += ".bib";  // (as BibTeX's \bibliography has them)
    }
    if (ask.files.empty())
        for (std::string dir = ask.folder; files.empty() && !stop.stop_requested();) {
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir && e.name.ends_with(".bib") && !e.name.starts_with('.')) files.push_back(dir + "/" + e.name);
            const std::string up = parent_of(dir);
            if (dir == ask.root || up == dir || up.size() >= dir.size() || !under(up, ask.root)) break;
            dir = up;
        }
    std::string now = "read\n";  // (never as before it was read, even with no files)
    for (const std::string& f : files) now += f + " " + stamp_of(f) + "\n";
    if (now == *stamp) return nullptr;
    *stamp = now;
    auto book = std::make_shared<CiteBook>();
    for (const std::string& f : files) {
        std::string bytes, why;
        if (fs_read_whole(f, &bytes, &why, kMostBib, stop)) {
            book->add(f, bib_read(bytes));
        } else {
            book->files.push_back(f);
            book->wrong.push_back(std::string(path_base(f)) + " could not be read: " + why);
        }
    }
    return book;
}

// ---------------------------------------------------------------- the files

const CiteFeature::Of& CiteFeature::of(const Doc& d) {
    if (of_.size() > 256) of_.clear();
    Of& o = of_[d.id];
    if (o.rev == d.ed.revision() && o.path == d.ed.path) return o;
    o.rev = d.ed.revision(), o.path = d.ed.path;
    o.ask = {};
    o.style.clear();
    if (d.ed.path.empty()) return o;
    const std::string full = full_path(d.ed.path);
    o.ask.folder = parent_of(full);
    // How far up: the open folder, or the notes', if it is in one of them.
    std::string notes;
    for (const NoteFolder& f : workspace_.notes_folders().all())
        for (const std::string& top : {f.path, f.real})
            if (notes.empty() && !top.empty() && under(full, top)) notes = top;
    const std::string* const open = workspace_.open_folder();
    o.ask.root = open && under(full, *open) ? *open : !notes.empty() ? notes : o.ask.folder;
    while (o.ask.root.size() > 1 && o.ask.root.ends_with('/')) o.ask.root.pop_back();
    const FrontMatter front = front_matter(d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), kFront)));
    if (const auto it = front.find("bibliography"); it != front.end()) o.ask.files = it->second;
    if (const auto it = front.find("citations"); it != front.end() && !it->second.empty()) o.style = str_lower(it->second[0]);
    return o;
}

CiteAsk CiteFeature::ask_of(const Doc& d, BibStyle* style) {
    const Of& o = of(d);
    if (!bib_style(o.style, style) && !bib_style(workspace_.config().markdown_citation_style, style)) *style = BibStyle::kNumbers;
    return o.ask;
}

// The files as they were last read; read now if they never were, or (`now`,
// or a while after) if they have changed.
CiteFeature::Shelf& CiteFeature::shelf(const CiteAsk& ask, bool now) {
    const std::string key = ask.key();
    Shelf& s = shelves_[key];
    const bool remote = is_remote(ask.folder);
    if (s.asking || (s.book && !now && now_ns() - s.looked_ns < kLookAgain * (remote ? 8 : 1))) return s;
    s.asking = true;
    ++asking_;
    auto work = [this, ask, key, stamp = s.stamp](std::stop_token stop) mutable -> std::function<void()> {
        std::shared_ptr<const CiteBook> book = cite_load(ask, &stamp, stop);
        return [this, key, book = std::move(book), stamp = std::move(stamp)] {
            --asking_;
            Shelf& there = shelves_[key];
            there.asking = false;
            there.looked_ns = now_ns();
            if (book) {
                there.book = book, there.stamp = stamp, there.gen = ++gens_;
                status_.redraw();
                if (std::exchange(wanted_, false)) code_.lsp_typed("@");  // (one being typed: its list now)
            }
            for (const std::function<void()>& f : std::exchange(there.then, {})) f();
        };
    };
    if (!remote) tasks_.job(std::move(work));
    else if (!tasks_.remote_errand(std::move(work))) s.asking = false, --asking_, s.book = std::make_shared<const CiteBook>();
    return s;
}

CiteLook CiteFeature::look(const Doc& d) {
    CiteLook out;
    const CiteAsk ask = ask_of(d, &out.style);
    if (ask.folder.empty()) return out;
    const Shelf& s = shelf(ask, false);
    out.book = s.book;
    out.gen = s.gen * 2 + (out.style == BibStyle::kAuthorYear);
    return out;
}

void CiteFeature::saved(const std::string& path) {
    if (!path.ends_with(".bib")) return;
    for (auto& [key, s] : shelves_) s.looked_ns = 0;
    status_.redraw();
}

// ---------------------------------------------------------------- typed

bool CiteFeature::complete(bool begin, u64* from, u32* tail, std::vector<CompletionItem>* out) {
    out->clear();
    Doc* d = docs_.front_doc();
    if (!d || d->read_only || d->loading || d->drawn_over() || d->ed.path.empty() || docs_.doc_language(*d) != "markdown") return false;
    const u64 cur = d->ed.cursor(), line = d->ed.buf.line_of(cur), start = d->ed.buf.line_start(line);
    if (cur - start > 20'000) return false;
    const std::string text = d->ed.buf.text(start, std::min<u64>(d->ed.line_end(line) - start, 40'000));
    size_t at = 0, rest = 0;
    if (!cite_typing(text, cur - start, &at, &rest)) return false;
    if (begin) {  // (not in code, math or the front matter: there an @ is something else)
        std::string whole = d->ed.buf.text(0, d->ed.buf.size());
        const size_t here = static_cast<size_t>(start) + at;
        whole.insert(static_cast<size_t>(cur), "x");  // (a key, though nothing of it is typed yet)
        const std::vector<Citation> all = citations_find(whole);
        if (std::ranges::none_of(all, [&](const Citation& c) { return c.from <= here && here <= c.to; })) return false;
    }
    const CiteLook look = this->look(*d);
    if (!look.book) {
        wanted_ = true;
        return false;
    }
    *from = start + at;
    *tail = static_cast<u32>(rest);
    for (const u32 k : cite_complete(*look.book, std::string_view(text).substr(at, cur - start - at), kMostOffered)) {
        const BibEntry& e = look.book->entries[k];
        CompletionItem it;
        it.label = it.insert = it.filter = e.key;
        it.detail = bib_line(e);
        it.kind = 18;  // (the protocol's Reference)
        it.replace_from = *from;
        it.replace_tail = *tail;
        out->push_back(std::move(it));
    }
    return true;
}

// The citation's key at a byte of a document (null: none).
const CiteItem* CiteFeature::item_at(const Doc& d, u64 at, std::vector<Citation>* all) const {
    if (d.drawn_over() || d.loading || d.ed.path.empty() || docs_.doc_language(d) != "markdown" || at > d.ed.buf.size()) return nullptr;
    const u64 line = d.ed.buf.line_of(at), start = d.ed.buf.line_start(line);
    if (!d.ed.buf.text(start, std::min<u64>(d.ed.line_end(line) - start, 40'000)).contains('@')) return nullptr;
    *all = citations_find(d.ed.buf.text(0, d.ed.buf.size()));
    for (const Citation& c : *all)
        for (const CiteItem& i : c.items)
            if (i.from <= at && at < i.to) return &i;
    return nullptr;
}

bool CiteFeature::follow(u64 at) {
    const Doc* d = docs_.front_doc();
    std::vector<Citation> all;
    const CiteItem* i = d ? item_at(*d, at, &all) : nullptr;
    const CiteLook look = i ? this->look(*d) : CiteLook();
    const BibEntry* e = look.book ? look.book->find(i->key) : nullptr;
    if (!e) return false;
    input_.jump_record();
    docs_.open_at(look.book->files[e->file], e->line, 0);
    return true;
}

std::vector<std::string> CiteFeature::hover(u64 at) {
    const Doc* d = docs_.front_doc();
    std::vector<Citation> all;
    const CiteItem* i = d ? item_at(*d, at, &all) : nullptr;
    const CiteLook look = i ? this->look(*d) : CiteLook();
    if (!look.book || look.book->files.empty()) return {};
    const BibEntry* e = look.book->find(i->key);
    std::string files;
    for (const std::string& f : look.book->files) files += (files.empty() ? "" : ", ") + std::string(path_base(f));
    if (!e) return {i->key + " is not in " + files};
    std::vector<std::string> out{std::string(e->field("title").empty() ? std::string_view(e->key) : e->field("title"))};
    std::string names;
    for (const BibName& n : e->authors.empty() ? e->editors : e->authors) names += (names.empty() ? "" : ", ") + n.shown();
    if (e->more_authors) names += ", et al.";
    if (!names.empty()) out.push_back(names);
    std::string in;
    for (const std::string_view f : {"journal", "journaltitle", "booktitle", "publisher", "institution", "school", "howpublished"})
        if (in.empty()) in = e->field(f);
    if (const std::string y = e->year(); !y.empty()) in += (in.empty() ? "" : ", ") + y;
    if (!in.empty()) out.push_back(in);
    if (const std::string u = e->url(); !u.empty()) out.push_back(u);
    out.push_back(std::string(path_base(look.book->files[e->file])) + ":" + std::to_string(e->line + 1));
    return out;
}

// ---------------------------------------------------------------- chosen

void CiteFeature::insert() {
    const Doc* d = docs_.front_doc();
    if (!d || d->drawn_over() || docs_.doc_language(*d) != "markdown") return status_.notify("Citations go in a Markdown file or a note", 1);
    if (d->read_only) return status_.notify("The file in front is read-only", 1);
    BibStyle style{};
    const CiteAsk ask = ask_of(*d, &style);
    const u64 id = d->id;
    const std::string key = ask.key();
    Shelf& s = shelf(ask, true);  // (as the files are now)
    const auto then = [this, id, key] { insert_from(shelves_[key].book, id); };
    if (s.asking) s.then.push_back(then);
    else then();
}

void CiteFeature::insert_from(const std::shared_ptr<const CiteBook>& book, u64 doc) {
    const Doc* const front = docs_.front_doc();
    if (!front || front->id != doc) return;
    if (!book || book->files.empty()) return status_.notify("There is no .bib file beside this one or above it: name one in its front matter (bibliography: refs.bib)", 1);
    if (!book->wrong.empty()) status_.notify(book->wrong[0], 1, [&] {
        std::string all;
        for (const std::string& w : book->wrong) all += w + "\n";
        return all;
    }());
    if (book->entries.empty()) return status_.notify(std::string(path_base(book->files[0])) + " has no entries", 1);
    std::vector<u32> order(book->entries.size());
    for (u32 k = 0; k < order.size(); ++k) order[k] = k;
    std::ranges::sort(order, {}, [&](u32 k) { return str_lower(bib_line(book->entries[k])); });
    std::vector<std::string> rows;
    for (const u32 k : order) rows.push_back(bib_line(book->entries[k]) + "  \xC2\xB7 " + book->entries[k].key);
    status_.choose("Cite", std::move(rows), [this, book, order, doc](int i) {
        const Doc* d = docs_.front_doc();
        if (i < 0 || static_cast<size_t>(i) >= order.size() || !d || d->id != doc) return;
        const std::string& key = book->entries[order[static_cast<size_t>(i)]].key;
        const bool plain = std::ranges::all_of(key, [](char c) { return static_cast<u8>(c) > ' ' && !std::string_view("[]{};,").contains(c); });
        // (Beside another's key in the same brackets: one citation of both.)
        const u64 cur = d->ed.cursor();
        bool beside = false;
        for (const Citation& c : citations_find(d->ed.buf.text(0, d->ed.buf.size()))) beside |= !c.in_text && c.from < cur && cur < c.to;
        const std::string cite = plain ? "@" + key : "@{" + key + "}";
        docs_.front_changes({{cur, cur, beside ? "; " + cite : "[" + cite + "]"}}, {cur + cite.size() + 2});
        docs_.cursor_shown();
        status_.redraw();
    });
}

}  // namespace blit
