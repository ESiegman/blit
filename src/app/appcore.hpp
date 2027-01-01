#pragma once
// AppCore: the part of the App a feature talks to, made of interfaces,
// each in a header of its own and each of one domain:
//
//   BufferAccess (bufferaccess.hpp)  the documents open and the file in front
//   PanelHost (panelhost.hpp)        a feature's own tabs, the Problems and
//                                    quickfix lists, the side panel
//   TaskRunner (taskrunner.hpp)      commands, programs and workers
//   Status (status.hpp)              what the user is told and asked
//   Workspace (workspace.hpp)        the settings and the folders worked in
//   BuildAccess (buildaccess.hpp)    the build: its targets, run
//                                    configurations, tasks and problems
//   GitAccess (gitaccess.hpp)        git and its tabs
//   ForgeAccess (forgeaccess.hpp)    GitHub's and GitLab's pull requests,
//                                    runs and pipelines
//   DebugAccess (debugaccess.hpp)    the debugger and the board it debugs
//   BoardAccess (boardaccess.hpp)    the board's probe, flash, serial ports,
//                                    RTT and firmware
//   DeviceAccess (deviceaccess.hpp)  who has each probe, cable, port and
//                                    meter, one owner at a time
//   HdlAccess (hdlaccess.hpp)        Vivado, the HDL index, simulations and
//                                    the waves
//   LspAccess (lspaccess.hpp)        the language servers, the outline,
//                                    formatting
//   PythonAccess (pythonaccess.hpp)  the project's Python
//   NotebookAccess (notebookaccess.hpp)  notebooks and their kernels
//   MatlabAccess (matlabaccess.hpp)  MATLAB's session, figures and plots
//   ScriptAccess (scriptaccess.hpp)  init.lua and the plugins
//   DocsAccess (docsaccess.hpp)      the Docs tab and Markdown shown
//   TestAccess (testaccess.hpp)      the tests
//   PerfAccess (perfaccess.hpp)      profiles, the GPU kit, assembly
//   TermAccess (termaccess.hpp)      the terminals
//   FrameAccess (frameaccess.hpp)    the frame's drawing: the font, the
//                                    theme, the view in front, popups
//   LayoutAccess (layoutaccess.hpp)  the splits and tabs, the side panel,
//                                    the dock and the right strip
//   InputAccess (inputaccess.hpp)    the keys: Vim, the find box, the
//                                    commands, the clipboard
//   SessionAccess (sessionaccess.hpp)  saving, other machines' files, a
//                                    shared session, the window, quitting
//   ViewAccess (viewaccess.hpp)      tables, pictures, plots, results tabs
//   WriteAccess (writeaccess.hpp)    a file written for the user: asked about
//                                    where one is there, kept to be undone
//
// A feature that is a class of its own (appulp.hpp, appspice.hpp,
// appgit.hpp...) owns its state and its methods and takes only the
// interfaces it needs (its constructor names them; App::Features hands it
// the same Lent for each), so its header includes neither this nor
// app.hpp: a change to App, or to an interface it does not take, rebuilds
// none of it, and it cannot read or write another feature's state.
// .github/ci/domains.py checks that no feature header includes this.
//
// App lends it (App::Lent, appcore.cpp), as App::DebugUi lends the
// debugger its Debugger::Host. Calls are from the main thread; a worker
// posts to main_queue().

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "deviceaccess.hpp"
#include "docsaccess.hpp"
#include "forgeaccess.hpp"
#include "frameaccess.hpp"
#include "gitaccess.hpp"
#include "hdlaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "matlabaccess.hpp"
#include "notebookaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "pythonaccess.hpp"
#include "refactoraccess.hpp"
#include "scriptaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "testaccess.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class AppCore : public BufferAccess, public PanelHost, public TaskRunner, public Status,
                public Workspace, public BuildAccess, public GitAccess, public ForgeAccess,
                public DebugAccess, public BoardAccess, public DeviceAccess, public HdlAccess,
                public LspAccess, public PythonAccess, public NotebookAccess, public MatlabAccess,
                public ScriptAccess, public DocsAccess, public TestAccess, public PerfAccess,
                public TermAccess, public FrameAccess, public LayoutAccess, public InputAccess,
                public SessionAccess, public ViewAccess, public RefactorAccess,
                public WriteAccess {
public:
    virtual ~AppCore() = default;
};

}  // namespace blit
