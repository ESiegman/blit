#pragma once
// The repository's GitHub issues, listed, opened, commented on, closed and
// opened again through gh (appissues.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <map>

#include "bufferaccess.hpp"
#include "forgeaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class IssuesFeature {
public:
    IssuesFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, ForgeAccess& forge, LspAccess& code)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), forge_(forge), code_(code) {}
    void list(bool closed = false);
    void open_number();  // "Git: Open an issue by number…"
    void tell(const std::string& what);
    void create();

private:
    bool served();
    void tab(i64 n);
    i64 here();
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    ForgeAccess& forge_;
    LspAccess& code_;
    std::map<i64, u64> issue_tabs_;  // (each issue's tab, by its number)
    std::map<i64, std::string> urls_;  // (and its page)
};

}  // namespace blit
