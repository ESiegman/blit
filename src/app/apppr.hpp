#pragma once
// Pull requests, through GitHub's own command, gh: the open ones listed; one
// checked out, its changes shown, the comments on its lines listed, answered
// and shown after those lines; one approved, sent back for changes, or
// commented on: a feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "forgeaccess.hpp"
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
              ScriptAccess& scripts, FrameAccess& frame, InputAccess& input, SessionAccess& session)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), repo_(repo), forge_(forge), code_(code), scripts_(scripts),
          frame_(frame), input_(input), session_(session) {}
    void run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done);
    void list();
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
    bool gh_there(std::vector<std::string>& args, std::string* cwd);  // (a repository on another machine: gh -R, run here)
    void menu(i64 n);
    void checkout(i64 n);
    void changes(i64 n);
    void comments(i64 n, bool show);
    void comment_menu(size_t i);
    void review(i64 n, const std::string& kind);
    void tab_fill(i64 n, const std::string& view);
    i64 here();
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    GitAccess& repo_;
    ForgeAccess& forge_;
    LspAccess& code_;
    ScriptAccess& scripts_;
    FrameAccess& frame_;
    InputAccess& input_;
    SessionAccess& session_;
    std::map<i64, u64> tabs_;  // (each pull request's tab, by its number)
    struct PrBranch {
        std::string key, state;  // (root and branch, as last asked; what gh said)
        u64 at_ns = 0;
        bool asking = false;
    } branch_;
    std::shared_ptr<struct PrUi> pr_;
};

}  // namespace blit
