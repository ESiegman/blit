#pragma once
// Debug bundles (appbundle.cpp): the stop the debugger is at saved as one
// file to share, with its program, logs, registers, versions and the steps
// that lead to it, and secrets left out; and one opened, on any machine, as a
// session to read only. A feature of its own, through the parts of AppCore
// it takes; what it asks the debugger is DebugFeature's to lend.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "bundle.hpp"
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class DebugFeature;
struct BundleSource;

class BundleFeature {
public:
    BundleFeature(DebugFeature& debugging, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                  DebugAccess& debug, SessionAccess& session, WriteAccess& writes);
    ~BundleFeature();
    void save();                          // "Save the debug state as a bundle to share…"
    void choose();                        // "Open a debug bundle…"
    bool open(const std::string& path);   // a bundle's file (.blitbundle)
    bool key(const SDL_KeyboardEvent& k);  // in its tab: Enter, d
    bool busy() const;                    // (one being saved or opened)
    std::string dump() const;             // (the tests: the tab's lines, joined by |)

private:
    struct Shown;
    void write(const std::shared_ptr<FileWrite>& out, const std::string& steps);
    void gather(BundleSource* s);
    void make(BundleSource s, const std::shared_ptr<FileWrite>& out);
    void take(const std::string& path, bool session, std::vector<BundleLook> look = {});
    DebugFeature& debugging_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    SessionAccess& session_;
    WriteAccess& writes_;
    std::unique_ptr<Shown> ui_;
};

}  // namespace blit
