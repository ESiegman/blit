// The commands of other machines: a server's project, dev containers,
// Slurm, forwarded ports and a shared session. And of secrets: the
// services' tokens kept in the keychain (tokens.hpp), and secrets drawn
// masked on screen (redact.hpp).
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appartifacts.hpp"
#include "appcommands.hpp"
#include "appcontainer.hpp"
#include "appcontainers.hpp"
#include "appforward.hpp"
#include "appmachine.hpp"
#include "appdiskuse.hpp"
#include "appremote.hpp"
#include "appshare.hpp"
#include "appslurm.hpp"
#include "tokens.hpp"

namespace blit {

BLIT_COMMANDS(Remote, 2800) {
    cmds.own("Connect to a server\xE2\x80\xA6", {}, [this] { find_open(kFindFolder, "ssh://"); });
    cmds.own("Reconnect to the servers that dropped", {}, [this] { remote().reconnect(); });
    cmds.own("Stop the agent on the server", {}, [this] { remote().stop_agent(); });
    cmds.own("Show the agent's messages as a sequence diagram", {}, [this] { remote().sequence(); });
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
    // What a build there made, brought here (.blit/sync.toml: appartifacts.cpp).
    cmds.own("Fetch the build's files from the project's machine", {}, [this] { artifacts().fetch(); });
    cmds.own("Choose which files a remote build sends back", {}, [this] { artifacts().rules(); });
    cmds.own("Slurm: An interactive allocation\xE2\x80\xA6", {}, [this] { remote().salloc(); });
    // Secrets.
    cmds.own("Keep a token in the keychain\xE2\x80\xA6", {}, [this] { tokens_keep_pick(); });
    cmds.own("Forget a token kept in the keychain\xE2\x80\xA6", {}, [this] { tokens_forget_pick(); });
    cmds.own("Show or hide the secrets on screen", {}, [this] {
        if (!cfg_.redact_secrets) return notify("Secrets are not hidden: editor.redact_secrets is off");
        secrets_shown_ = !secrets_shown_;
        dirty_ = true;
        notify(secrets_shown_ ? "Secrets shown, until blit is closed or this is chosen again" : "Secrets hidden again");
    }).state = [this] { return cfg_.redact_secrets && !secrets_shown_ ? 1 : 0; };
}

namespace {

std::vector<std::string> token_names() {
    std::vector<std::string> out;
    for (const TokenKind& t : token_kinds()) out.push_back(std::string(t.name) + "  (" + t.env + ")");
    return out;
}

}  // namespace

// Which, then the token, typed into a line that hides it; kept under
// "token:NAME" and handed to the tool in its environment from then on.
void App::tokens_keep_pick() {
    find_choose_item("Keep which token in the keychain", token_names(), [this](int i) {
        if (i < 0 || static_cast<size_t>(i) >= token_kinds().size()) return;
        const TokenKind& t = token_kinds()[static_cast<size_t>(i)];
        find_ask_hidden(std::string(t.env) + " (hidden as it is typed)", [this, &t](const std::string& typed) {
            std::string value = typed;
            while (!value.empty() && (value.back() == ' ' || value.back() == '\n' || value.back() == '\r')) value.pop_back();
            while (!value.empty() && value.front() == ' ') value.erase(0, 1);
            if (value.empty()) return notify("No token given: nothing kept");
            std::string why;
            if (!token_keep(t, value, &why)) notify("Not kept in the keychain: " + why, 1);
            else notify(std::string(t.env) + " kept in the keychain: " + t.program + " is given it from now on");
            std::fill(value.begin(), value.end(), '\0');
        });
    });
}

void App::tokens_forget_pick() {
    find_choose_items("Forget which token", token_names(), [this](const std::vector<int>& some) {
        std::vector<std::string> gone;
        for (const int i : some) {
            if (static_cast<size_t>(i) >= token_kinds().size()) continue;
            const TokenKind& t = token_kinds()[static_cast<size_t>(i)];
            if (std::string why; !token_forget(t, &why)) notify("Not forgotten: " + why, 1);
            else gone.push_back(t.env);
        }
        if (!gone.empty()) notify(files_said(gone) + (gone.size() == 1 ? " is" : " are") + " no longer kept in the keychain");
    });
}

}  // namespace blit
