#pragma once
// Pull requests, of the server origin is on (forgeserver.hpp): listed, open
// or closed; one checked out, its changes shown, the comments on its lines
// listed, answered and shown after those lines; one approved, sent back for
// changes, commented on or merged; one made, its branch pushed: a feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "forgeaccess.hpp"
#include "forgeserver.hpp"
#include "frameaccess.hpp"
#include "gitaccess.hpp"
#include "inputaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "scriptaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
struct FrameDesc;

class PrFeature {
public:
    PrFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, GitAccess& repo, ForgeAccess& forge, LspAccess& code,
              ScriptAccess& scripts, FrameAccess& frame, InputAccess& input, SessionAccess& session);
    void list(bool closed = false);  // (closed: those closed and merged)
    void open_number();              // one asked for by its number, open or not
    void marks(FrameDesc& fd, Font& font);  // (each frame) the comments on a file's lines, after them
    void tab(i64 n);
    bool tab_key(const SDL_KeyboardEvent& k);
    void tell(const std::string& what);
    void pending_add();
    void pending_submit();
    void create();
    std::string branch_state(const std::string& root, const std::string& branch);  // (the Git tab's: its pull request's checks)
    std::string dump();

private:
    ForgeServer& server();
    bool failed(const ForgeFault& f);  // (said, if anything is)
    void menu(const PrInfo& pr);
    std::string url_of(i64 n);
    void browse();
    void checkout(i64 n);
    void changes(i64 n);
    void comments(i64 n, bool show);
    void comment_menu(i64 n, const PrComment& c);
    void review(i64 n, const std::string& kind);
    void merge(i64 n);
    struct Branch;  // (the branch a pull request is made of: apppr.cpp)
    void create_ask(std::shared_ptr<Branch> b);
    void create_send(std::shared_ptr<Branch> b, const PrNew& pr);
    void tab_fill(i64 n, const PrView& v);
    void pending_send(i64 n);
    i64 here();
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    GitAccess& repo_;
    ForgeAccess& forge_;
    ScriptAccess& scripts_;
    FrameAccess& frame_;
    InputAccess& input_;
    SessionAccess& session_;
    std::shared_ptr<class ForgeTabs> tabs_;
    struct PrBranch {
        std::string key, state;  // (root and branch, as last asked; what the server said)
        u64 at_ns = 0;
        bool asking = false;
    } branch_;
    std::shared_ptr<struct PrUi> pr_;
};

}  // namespace blit
