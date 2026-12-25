#pragma once
// The queries in notes (appnotequeries.cpp, over notequery.hpp and
// notequeryrun.hpp): the ```query blocks that previews, and notes drawn as
// they are edited, show, answered by a worker from the notes' index and
// again whenever a note changes, saved or not; what a click in one does;
// a new one put in a note; and what is wrong in an open note, in a query or
// a property, underlined where it is as it is typed. The live results
// (appnoteresults.hpp) hand it the blocks that are queries.
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "common.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class NoteLinksFeature;
class NotesFeature;
class NotesIndex;
struct NoteMistake;
struct NoteQueryAsk;

class NoteQueriesFeature {
public:
    NoteQueriesFeature(NotesFeature& notes, NoteLinksFeature& links, BufferAccess& docs, BuildAccess& build, Status& status, TaskRunner& tasks);
    ~NoteQueriesFeature();
    NoteQueriesFeature(const NoteQueriesFeature&) = delete;
    NoteQueriesFeature& operator=(const NoteQueriesFeature&) = delete;

    // Whether a result block (NoteLookup::result's) is a query's; and as
    // NoteResultsFeature's of the same names, for those that are.
    static bool is(const std::string& block);
    std::function<std::string(const std::string& block)> shown(const std::string& note) const;
    void want(u64 view, const std::vector<std::string>& blocks, const std::string& note);
    u64 gen(const std::string& block, const std::string& note) const;
    bool follow(const std::string& url, u64 doc);

    void insert();  // "Insert a query…"

    void tick();    // each time round: asked again if a note is another now; what is wrong in the notes open
    int wait_ms();  // until it is to be called again (-1: no need)
    bool busy() const;  // (the tests)

private:
    struct Entry {
        std::string block, in;  // its own lines; a note of the folder it is asked for
        std::shared_ptr<const std::string> said;  // (its Markdown; null: not answered yet)
        u64 gen = 0, stamp = 0;
        const NotesIndex* reading = nullptr;  // (the one asked: a folder let go of answers no more)
        std::set<u64> views;
    };
    // A note open in a tab, as it was last looked at for mistakes.
    struct Open {
        std::string path, in;
        u64 revision = ~0ull, stamp = 0, due_ns = 0;
        bool may = false;
        const NotesIndex* reading = nullptr;
        std::vector<NoteMistake> found;
    };
    using Known = std::map<std::string, std::shared_ptr<const std::string>>;

    std::string key_of(const std::string& note, const std::string& block) const;
    NoteQueryAsk ask_of(const std::string& block, const std::string& in);
    void read(const std::string& key);
    void check(u64 doc, Open& o);
    void put(u64 doc, std::string block);

    NotesFeature& notes_;
    NoteLinksFeature& links_;
    BufferAccess& docs_;
    BuildAccess& build_;
    Status& status_;
    TaskRunner& tasks_;
    std::map<std::string, Entry> entries_;  // by key_of
    std::shared_ptr<const Known> known_;
    std::map<u64, Open> open_;
    std::shared_ptr<const std::map<std::string, std::string>> unsaved_;  // (as they were at unsaved_at_)
    u64 unsaved_at_ = ~0ull, gens_ = 0;
    u64 due_ns_ = 0;  // when a note is to be looked at for mistakes (0: none is)
    std::string day_;
    bool behind_ = false;  // a query waits until the notes that changed have been read
    bool asking_ = false;  // (what a new one may name)
};

}  // namespace blit
