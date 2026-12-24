#pragma once
// The document library (milestone 12): the PDFs in the folders docs.pdfs
// names (datasheets, reference manuals, errata), their text read page by
// page on a thread of its own into an SQLite full-text index (FTS5's) in
// blit's cache, kept from one run to the next: a file is read again only
// when its size or time has changed, and one no longer in those folders
// taken out. It is searched by words (FTS5's ranking), for K on a name (a
// register's: the pages that have it, those that look like its own section
// first), and a document is found by its id: its file's name without
// ".pdf", or the start of it up to a "_", "-", " " or "." (RM0090 for
// RM0090_rev19.pdf), for DOCID#page=N links.
//
// The index is written on the library's thread and read on the main one
// (SQLite's WAL lets both at once): a search is a query of the index, a few
// milliseconds for thousands of pages.
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "common.hpp"

struct sqlite3;

namespace blit {

class DocLibraryReader;

class DocLibrary {
public:
    explicit DocLibrary(std::string db_path);  // (empty: none, nothing kept)
    ~DocLibrary();
    DocLibrary(const DocLibrary&) = delete;
    DocLibrary& operator=(const DocLibrary&) = delete;

    // The folders (or single PDFs) it holds: looked through again from now,
    // on its thread. The same ones again look again (files may have come).
    void set_folders(std::vector<std::string> folders);
    const std::vector<std::string>& folders() const { return folders_; }
    bool busy() const { return busy_.load(std::memory_order_acquire); }
    // What it holds, or is doing: "3 documents, 1 204 pages", "reading
    // RM0090.pdf (2 of 3)"; and the last file it could not read, and why.
    std::string status() const;

    struct Doc {
        std::string path, id;
        int pages = 0;
    };
    std::vector<Doc> docs() const;
    // The files of this name, in any folder of it (any case; those that could not be read too).
    std::vector<std::string> named(const std::string& file) const;
    // The pages with these words side by side, in their order: each its document's path and page (from 0).
    std::vector<std::pair<std::string, int>> having(const std::string& words) const;
    // A document by its id (any case): its path, or "".
    std::string path_of(const std::string& id) const;

    struct Hit {
        std::string path, id;
        int page = 0;          // (from 0)
        std::string snippet;   // the words found in their place, on one line
    };
    // Pages with every word typed (the last one as a word's start, as it is
    // being typed), the best first.
    std::vector<Hit> search(const std::string& words, size_t most) const;
    // K on a name: the pages that have it as a word (or as a phrase of its
    // parts between "_"s), those where it is the name of a section, in
    // brackets or after a "_" ("(RCC_AHB1ENR)" for AHB1ENR), first; then
    // where it is most.
    std::vector<Hit> name(const std::string& word, size_t most) const;

private:
    void run(std::stop_token stop);
    void index(std::stop_token stop, const std::vector<std::string>& folders);
    const DocLibraryReader& reader() const;

    std::string db_path_;
    std::vector<std::string> folders_;
    std::mutex mu_;
    std::vector<std::string> wanted_;  // (under mu_: folders for the thread, and whether there are)
    bool want_ = false;
    std::condition_variable_any cv_;
    std::atomic<bool> busy_{false};
    mutable std::mutex status_mu_;
    std::string doing_, failed_;
    mutable std::unique_ptr<DocLibraryReader> reader_;
    std::jthread thread_;
};

// The library's index read, by one thread at a time (the main one's is
// DocLibrary's; "Search the documentation" has one on a worker). There is
// nothing in it until its file is there.
class DocLibraryReader {
public:
    explicit DocLibraryReader(std::string db_path) : db_path_(std::move(db_path)) {}
    ~DocLibraryReader();
    DocLibraryReader(const DocLibraryReader&) = delete;
    DocLibraryReader& operator=(const DocLibraryReader&) = delete;
    std::vector<DocLibrary::Doc> docs() const;
    std::vector<DocLibrary::Hit> search(const std::string& words, size_t most) const;
    sqlite3* db() const;  // (null: it is not there yet)

private:
    std::string db_path_;
    mutable sqlite3* db_ = nullptr;
};

}  // namespace blit
