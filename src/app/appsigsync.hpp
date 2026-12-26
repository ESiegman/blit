#pragma once
// A C or C++ function's declaration and its definition kept matching
// (appsigsync.cpp, over signatures.hpp): the two marked where they no
// longer do, one's signature carried to the other through the preview of
// changes, and the one that is missing written. A feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "inputaccess.hpp"
#include "refactoraccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;
struct SigFound;   // (a file's signatures and those of the files that go with it: appsigsync.cpp)
struct SigStore;   // (what has been read, kept by the worker)

class SigSyncFeature {
public:
    SigSyncFeature(BufferAccess& docs, FrameAccess& frame, Status& status, Workspace& workspace, TaskRunner& tasks, SessionAccess& session,
                   RefactorAccess& refactor, InputAccess& input);
    ~SigSyncFeature();

    // The commands: this side's signature carried to the other, the other's
    // taken for this one, the side that is missing written, and a list of
    // those in the file that do not match.
    void carry() { with_files(Then::kCarry); }
    void take() { with_files(Then::kTake); }
    void create() { with_files(Then::kCreate); }
    void list() { with_files(Then::kList); }

    // Getters and setters written for the fields of the class at the cursor, those chosen from a list.
    void accessors();

    // What Option+Enter offers at the cursor: each one's title, and what
    // run() is given to do it.
    std::vector<std::pair<std::string, std::string>> actions();
    void run(std::string_view what);

    void marks(FrameDesc& fd);
    int wait_ms() const;       // until the files are to be read again (-1: they are not)
    bool busy() const { return asked_ > 0; }  // a command waits for the files
    std::string dump();        // (the tests: each mark in the file in front, once the files are read)

private:
    enum class Then : u8 { kMarks, kCarry, kTake, kCreate, kList };
    void with_files(Then then);
    void start(Then then);
    void found(std::shared_ptr<const SigFound> f, Then then);
    void show(const SigFound& f, std::map<size_t, std::vector<struct PlanEdit>> edits, const std::vector<std::string>& notes, const std::string& title, const std::string& what,
              const std::string& done, const std::string& made_path);
    void carry_now(const SigFound& f, bool take);
    void create_now(const SigFound& f);
    void list_now(const SigFound& f);
    std::string there(const SigFound& f, size_t file, size_t sig) const;  // "widget.hpp:12"
    u64 state_of() const;  // (changes with the open C and C++ files' texts)

    BufferAccess& docs_;
    FrameAccess& frame_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    SessionAccess& session_;
    RefactorAccess& refactor_;
    InputAccess& input_;

    std::shared_ptr<SigStore> store_;
    std::shared_ptr<const SigFound> now_;
    u64 doc_ = 0, seen_ = 0;       // what now_ was asked for: the tab, the state of the files
    u64 due_ns_ = 0, last_ns_ = 0;
    bool reading_ = false, again_ = false;
    int asked_ = 0;
    Then pending_ = Then::kMarks;  // (what start() is given then)

    struct Note {
        std::string text;
        std::vector<u32> cells;
        u64 font = 0;
    };
    std::map<std::string, Note> notes_;     // (each text's cells, kept from frame to frame)
    std::vector<std::vector<GridNote>> note_views_;
    std::vector<std::vector<GridDeco>> deco_views_;
};

}  // namespace blit
