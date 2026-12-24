#pragma once
// A note's live results in the app (appnoteresults.cpp, over noteresult.hpp
// and noteresultread.hpp): those the previews on show have, read by a worker
// and read again as their projects' runs and their files change; one put
// into a note, or copied for one; one frozen at a run, or let follow the
// newest again. A feature of its own, through the parts of AppCore it takes.
// Nothing here runs anything: a result is what was kept of a run.
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "common.hpp"
#include "inputaccess.hpp"
#include "noteresultread.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class NoteQueriesFeature;
class NotesFeature;
class PathWatch;
struct NoteResultAsk;
struct NoteResultShown;

class NoteResultsFeature {
public:
    NoteResultsFeature(NotesFeature& notes, NoteQueriesFeature& queries, BufferAccess& docs, Status& status, TaskRunner& tasks, Workspace& workspace, InputAccess& input);
    ~NoteResultsFeature();
    NoteResultsFeature(const NoteResultsFeature&) = delete;
    NoteResultsFeature& operator=(const NoteResultsFeature&) = delete;

    // The results as they are known now, for a note drawn on a worker
    // (NoteSources::result). `note`, here and below: its file, whose folder says
    // what may be read for it and where that is kept. One not read yet is said to be on its way.
    std::function<std::string(const std::string& block, i64 line)> shown(const std::string& note) const;
    // The blocks a preview shows: read if they are not yet, and again as
    // what they are of changes, for as long as a preview has them. `view`:
    // its document; or, with kSplit, a split that shows them in the note's
    // own text, which says so itself once it has none ({}).
    static constexpr u64 kSplit = u64{1} << 63;
    void want(u64 view, const std::vector<std::string>& blocks, const std::string& note = {});
    u64 gen(const std::vector<std::string>& blocks, const std::string& note) const;  // another number once one of them reads otherwise

    void embed();        // "Embed a live result…"
    void freeze_here();  // "Freeze a live result at a run…": the block at the cursor
    // A shown result's link followed, in the note `doc` ("result:freeze:12:...",
    // its line counted from `from`). False: it is no such link.
    bool follow(const std::string& url, u64 doc, u32 from = 0);

    bool busy() const;  // (the tests)

private:
    struct Entry {
        std::string block;
        NoteResultHome home;
        std::shared_ptr<const NoteResultShown> now;  // (null: not read yet)
        std::string said;                            // (its Markdown: whether it reads otherwise)
        u64 gen = 0;
        bool reading = false, again = false;  // (again: changed while it was read)
        std::set<u64> views;
        std::vector<std::string> watched;
    };
    struct Watch {
        std::unique_ptr<PathWatch> on;
        std::set<std::string> keys;
    };
    using Known = std::map<std::string, std::shared_ptr<const NoteResultShown>>;

    NoteResultHome home_of(const std::string& note) const;
    void read(const std::string& key);
    void changed(const std::string& path);  // (a watch's news)
    void watch(const std::string& key, const std::vector<std::string>& paths);
    void forget(const std::string& key);
    bool in_note() const;  // the file in front is a note, and can be written in
    void put(const NoteResultAsk& ask, bool note, u64 doc);
    void freeze(u64 doc, u32 line, i64 run);

    NotesFeature& notes_;
    NoteQueriesFeature& queries_;  // (a block that is one is its own)
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;
    InputAccess& input_;
    std::map<std::string, Entry> entries_;  // by whose they are and the blocks' own lines (key_of)
    std::map<std::string, Watch> watches_;  // by what they watch
    std::shared_ptr<const Known> known_;
    u64 gens_ = 0;
    u32 under_way_ = 0;  // (reads, and questions not answered yet)
};

}  // namespace blit
