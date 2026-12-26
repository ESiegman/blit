#pragma once
// What MATLAB's checker (checkcode) says of a MATLAB file, with its fixes; calls hinted and completed from arguments blocks (appmatlabcode.cpp).
// A feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <map>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "lspaccess.hpp"
#include "matlabaccess.hpp"
#include "mlargs.hpp"
#include "mlcheck.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;

class MatlabCheckFeature;

class MatlabCodeFeature {
public:
    MatlabCodeFeature(BufferAccess& docs, FrameAccess& frame, LspAccess& code, MatlabAccess& matlab, PanelHost& panels, Status& status, TaskRunner& tasks, Workspace& workspace, MatlabCheckFeature& checks)
        : checks_(checks), docs_(docs), frame_(frame), code_(code), matlab_(matlab), panels_(panels), status_(status), tasks_(tasks), workspace_(workspace) {}

    // The file in front checked, its messages in the Problems tab; every
    // fix the checker has for it made, as one change.
    void check();
    void fix_all();

    // What can be done about the messages on the cursor's line: each its
    // title, and what run() is given to do it.
    std::vector<std::pair<std::string, std::string>> actions();
    void run(std::string_view what);

    void marks(FrameDesc& fd);  // (each frame: the messages drawn, the file checked again once typing pauses)
    int wait_ms() const;        // until it is to be checked (-1: it is not)

    // (These three: LspAccess's.)
    bool names(bool asked, u64* from, u32* tail, std::vector<CompletionItem>* out);
    bool signature(SignatureInfo* out);
    std::vector<std::string> hover(u64 at);

    bool busy() const { return checking_ || reading_; }
    std::string dump();  // (the tests: the messages of the file in front)

private:
    enum class After : u8 { kMarks, kProblems, kFix };
    struct Look {  // what the checker said of an open file
        u64 revision = 0;
        bool looked = false;
        std::vector<MlFinding> found;
        u64 problems = 0;  // its set in the Problems tab (0: not asked for)
    };
    struct Front {  // the file in front, as it is now
        std::string text, path;
        std::shared_ptr<const MlFile> file;
        u64 doc = 0, revision = ~0ull;
    };

    bool matlab_doc(const Doc* d) const;  // (a MATLAB file that can be typed in)
    bool served(const Doc& d) const;      // (a language server checks it)
    void look(const Doc& d, After then);
    void next();
    void said(u64 doc, u64 revision, const std::string& path, const std::string& text, const std::string& output, const std::string& why, After then, bool points = false);
    void say(const Doc& d);
    void tell(Look& l, const std::string& path, const std::string& text);
    bool change(const std::vector<TextChange>& changes);
    const Front* front();
    void read_project(const std::string& path);
    const MlProject& project();

    MatlabCheckFeature& checks_;  // (blit's own checks: told what MATLAB's checker says, so nothing is said twice)
    BufferAccess& docs_;
    FrameAccess& frame_;
    LspAccess& code_;
    MatlabAccess& matlab_;
    PanelHost& panels_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;

    u64 server_said_ = 0, server_doc_ = 0, server_revision_ = 0;  // (a language server's messages, as last passed on)
    std::map<u64, Look> looks_;  // by document
    u64 seen_doc_ = 0, seen_revision_ = ~0ull, due_ns_ = 0;
    After asked_ = After::kMarks;  // (asked for while a check ran: done once it has ended)
    u64 asked_doc_ = 0;
    bool checking_ = false;
    std::string no_checker_;  // the MATLAB (its folder) found to have no checker's program

    MlProject all_;                 // the project's files, and the open ones as they are now
    std::map<u64, u64> open_read_;  // (an open file's revision, as all_ has it)
    std::string root_;              // the folder read
    u64 read_ns_ = 0;
    bool reading_ = false;
    Front front_;

    struct Note {
        std::vector<u32> cells;
        u64 font = 0;
    };
    std::map<std::string, Note> notes_;  // (each text's cells, kept from frame to frame)
    std::vector<std::vector<GridNote>> note_views_;
    std::vector<std::vector<GridDeco>> deco_views_;
};

}  // namespace blit
