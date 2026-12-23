#pragma once
// Citations in the app (appcite.cpp, over bibtex.hpp and citations.hpp): a
// document's .bib files found and read off the main thread, and again when
// they change; a key completed as it is typed, what is under the pointer
// said, gone to in its file; one chosen from a list. The preview and the
// PDF take a document's entries from here. A feature of its own, through
// the parts of AppCore it takes.
#include <functional>
#include <map>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "bibtex.hpp"
#include "bufferaccess.hpp"
#include "citations.hpp"
#include "inputaccess.hpp"
#include "lspaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

// Where a document's entries are: the files its front matter names
// (bibliography:, relative to it), else every .bib beside it, else in the
// nearest folder above it that has one, up to `root`.
struct CiteAsk {
    std::string folder, root;
    std::vector<std::string> files;
    std::string key() const;
};
// Those files read (a worker's call); null: they are as `stamp` says they
// were. `stamp` made what they are now.
std::shared_ptr<const CiteBook> cite_load(const CiteAsk& ask, std::string* stamp, std::stop_token stop);

struct CiteLook {
    std::shared_ptr<const CiteBook> book;  // null: being read, or there is nowhere to look
    BibStyle style = BibStyle::kNumbers;
    u64 gen = 0;  // another number whenever what is drawn with these changes
};

class CiteFeature {
public:
    CiteFeature(BufferAccess& docs, Status& status, TaskRunner& tasks, LspAccess& code, InputAccess& input, Workspace& workspace)
        : docs_(docs), status_(status), tasks_(tasks), code_(code), input_(input), workspace_(workspace) {}

    // A document's entries as far as they are read (read now, if they were
    // not or have changed: the window is drawn again once they are).
    CiteLook look(const Doc& d);
    CiteAsk ask_of(const Doc& d, BibStyle* style);

    // (These four: LspAccess's.)
    bool complete(bool begin, u64* from, u32* tail, std::vector<CompletionItem>* out);
    bool follow(u64 at);
    std::vector<std::string> hover(u64 at);
    void saved(const std::string& path);  // (a .bib file: read again)

    void insert();  // "Insert a citation…"
    bool busy() const { return asking_ > 0; }  // (the tests)

private:
    struct Shelf {
        std::shared_ptr<const CiteBook> book;
        std::string stamp;
        u64 gen = 0, looked_ns = 0;
        bool asking = false;
        std::vector<std::function<void()>> then;  // (called once read)
    };
    struct Of {  // what a document's front matter says
        u64 rev = ~0ull;
        std::string path;
        CiteAsk ask;
        std::string style;
    };
    const Of& of(const Doc& d);
    Shelf& shelf(const CiteAsk& ask, bool now);
    void insert_from(const std::shared_ptr<const CiteBook>& book, u64 doc);
    const CiteItem* item_at(const Doc& d, u64 at, std::vector<Citation>* all) const;

    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    LspAccess& code_;
    InputAccess& input_;
    Workspace& workspace_;
    std::map<std::string, Shelf> shelves_;  // by CiteAsk::key
    std::map<u64, Of> of_;                  // by document
    u64 gens_ = 0;
    u32 asking_ = 0;
    bool wanted_ = false;  // (a key was typed before its files were read)
};

}  // namespace blit
