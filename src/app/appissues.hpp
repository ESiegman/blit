#pragma once
// The repository's GitHub issues, listed, opened, commented on, closed and
// opened again through gh (appissues.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "forgeaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class IssuesFeature {
public:
    IssuesFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, ForgeAccess& forge, LspAccess& code);
    void list(bool closed = false);
    void open_number();  // "Git: Open an issue by number…"
    void tell(const std::string& what);
    void create();

private:
    bool served();
    void tab(i64 n);
    bool failed(int code, const std::string& out, const std::string& err);  // (said, if it did)
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    ForgeAccess& forge_;
    std::shared_ptr<class ForgeTabs> tabs_;
};

}  // namespace blit
