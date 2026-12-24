#pragma once
// Where "Search the documentation" looks (docsearch.hpp says how what is
// found is told apart and listed): the docsets' entries, the man pages, the
// PDF library's index and the project's own documents, each read on a
// worker thread and kept, so that what is typed is answered from memory (or
// the library's index) at once, by those already read, while the others
// are still being read. (The notes have an index of their own, notesindex.hpp.)
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "docsearch.hpp"
#include "finder.hpp"

namespace blit {

class DocLibraryReader;

// What a question is asked with: its words, the front file's language, how
// many answers at most.
struct DocAsk {
    DocWords words;
    std::string typed, lang;
    size_t most = 200;
};

class DocFinder {
public:
    virtual ~DocFinder() = default;
    // Read, or read again what has changed (a worker's call, one at a time;
    // `more` told as there is more to find, before its end).
    virtual void look(std::stop_token stop, const std::function<void()>& more) = 0;
    // The best answers from what has been read, the best first (a worker's
    // call, one at a time, also while look() goes on). False: nothing has
    // been read yet.
    virtual bool find(const DocAsk& ask, std::vector<DocHit>* out) = 0;
    // Why it has less than it should ("" nothing is wrong).
    std::string wrong() const;

protected:
    void say(std::string wrong);
    mutable std::mutex mu_;

private:
    std::string wrong_;
};

// The docsets' entries: DevDocs' sets, Dash's and Zeal's, as `read` gives
// them, asked again when `stamp` says something else than last time (a set
// downloaded or taken away).
class DocSetFinder : public DocFinder {
public:
    DocSetFinder(std::function<std::string()> stamp, std::function<void(DocNames*, std::string* wrong)> read) : stamp_(std::move(stamp)), read_(std::move(read)) {}
    void look(std::stop_token stop, const std::function<void()>& more) override;
    bool find(const DocAsk& ask, std::vector<DocHit>* out) override;

private:
    std::function<std::string()> stamp_;
    std::function<void(DocNames*, std::string*)> read_;
    std::string at_;                         // (look's)
    std::shared_ptr<const DocNames> names_;  // (under mu_)
};

// The man pages of a machine ("" this one): the files in the folders man looks in.
class DocManFinder : public DocFinder {
public:
    explicit DocManFinder(std::string host) : host_(std::move(host)) {}
    const std::string& host() const { return host_; }
    void look(std::stop_token stop, const std::function<void()>& more) override;
    bool find(const DocAsk& ask, std::vector<DocHit>* out) override;

private:
    const std::string host_;
    std::shared_ptr<const std::vector<std::string>> pages_;  // (under mu_)
    std::shared_ptr<const std::vector<std::string>> named_;  // (find's: those names_ was made of, and for which language)
    std::string lang_;
    DocNames names_;
};

// The document library's pages, from its index (doclib.hpp).
class DocPdfFinder : public DocFinder {
public:
    explicit DocPdfFinder(std::string db_path);  // ("": there is no library)
    ~DocPdfFinder() override;
    void look(std::stop_token, const std::function<void()>&) override {}
    bool find(const DocAsk& ask, std::vector<DocHit>* out) override;

private:
    std::unique_ptr<DocLibraryReader> reader_;
};

// The project's own documents (doc_file's), here or on another machine.
class DocProjectFinder : public DocFinder {
public:
    struct Where {
        std::string root;     // ("" none)
        FinderOptions files;  // what is left out, the session's other folders
        std::vector<std::string> vendor;  // others' code (search.vendor): its documents come after
        std::vector<std::string> without;  // folders left out (the notes', which are listed as notes)
    };
    void set(Where at);  // (for the next look)
    void look(std::stop_token stop, const std::function<void()>& more) override;
    bool find(const DocAsk& ask, std::vector<DocHit>* out) override;

private:
    struct Kept {
        std::string full, stamp;
        std::shared_ptr<const DocText> doc;
    };
    using Docs = std::vector<Kept>;
    bool look_there(const std::string& root, std::vector<Kept>& docs, std::vector<int> less, std::stop_token stop, std::string* wrong);
    Where want_;                        // (under mu_)
    std::string root_;                  // (look's)
    std::shared_ptr<const Docs> docs_;  // (under mu_)
};

// A file's size and time as one word, which tells whether it has changed
// ("": it is not there). Its size in *size, if given.
std::string doc_file_stamp(const std::string& path, u64* size = nullptr);

// What another machine's `cat` of several files says, each after a line
// "MARK N PATH" (its bytes counted): the path and the text of each.
std::vector<std::pair<std::string, std::string>> doc_files_read(std::string_view said, std::string_view mark);

}  // namespace blit
