// The commands of other machines: a server's project, dev containers,
// Slurm, forwarded ports and a shared session.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "appcontainer.hpp"
#include "appcontainers.hpp"
#include "appforward.hpp"
#include "appmachine.hpp"
#include "appdiskuse.hpp"
#include "appremote.hpp"
#include "appshare.hpp"
#include "appslurm.hpp"

namespace blit {

BLIT_COMMANDS(Remote, 2800) {
    cmds.own("Connect to a server\xE2\x80\xA6", {}, [this] { find_open(kFindFolder, "ssh://"); });
    cmds.own("Reconnect to the servers that dropped", {}, [this] { remote().reconnect(); });
    cmds.own("Stop the agent on the server", {}, [this] { remote().stop_agent(); });
    cmds.own("Show the remote log", {}, [this] { remote().log(); });
    cmds.own("Open in the dev container", {}, [this] { dev_container().open(false); });
    cmds.own("Rebuild the dev container", {}, [this] { dev_container().open(true); });
    cmds.own("Save a copy on this machine\xE2\x80\xA6", {}, [this] { remote().copy_pick(true); });
    cmds.own("Save a copy on another machine\xE2\x80\xA6", {}, [this] { remote().copy_pick(false); });
    cmds.own("Slurm: Submit the file as a job", {}, [this] { slurm().job_submit(); });
    cmds.renamed("Submit the file as a Slurm job", "Slurm: Submit the file as a job");
    cmds.own("Show the containers", {}, [this] { container_tabs().open(); });
    cmds.own("Show the machine", {}, [this] { machine().choose(); });
    cmds.own("Who holds a port or device\xE2\x80\xA6", {}, [this] { machine().hold_pick(); });
    cmds.own("Show the disk use", {}, [this] { disk_use().open(); });
    // A TCP port on the project's machine reached as one here (appforward.cpp).
    cmds.own("Reach a port on the project's machine\xE2\x80\xA6", {}, [this] { forwards().forward_pick(); });
    cmds.own("Stop reaching a port on another machine\xE2\x80\xA6", {}, [this] { forwards().forward_stop_pick(); });
    cmds.own("Show the ports", {}, [this] { forwards().ports_open(); });
    // Two blits editing the same files (appshare.cpp).
    cmds.own("Share this session\xE2\x80\xA6", {}, [this] { sharing().pick(); });
    cmds.own("Join a shared session\xE2\x80\xA6", {}, [this] { sharing().join_pick(); });
    cmds.own("Stop sharing, or leave the shared session", {}, [this] { sharing().stop(); });
    cmds.own("Follow someone in the session\xE2\x80\xA6", {}, [this] { sharing().follow_pick(); });
    cmds.own("Show the terminal to the session's guests, or stop", {}, [this] { sharing().term(); });
    cmds.own("Copy the join string", {}, [this] { sharing().copy_join(); });
    cmds.own("Download from another machine\xE2\x80\xA6", {}, [this] { remote().download(); });
    cmds.own("Slurm: An interactive allocation\xE2\x80\xA6", {}, [this] { remote().salloc(); });
}

}  // namespace blit
