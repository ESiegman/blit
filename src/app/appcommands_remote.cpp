// The commands of other machines: a server's project, dev containers,
// Slurm, forwarded ports and a shared session. And of secrets: the
// services' tokens kept in the keychain (tokens.hpp), and secrets drawn
// masked on screen (redact.hpp).
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <algorithm>
#include <string>
#include <vector>

#include "app.hpp"
#include "appartifacts.hpp"
#include "appcommands.hpp"
#include "appcontainer.hpp"
#include "appcontainers.hpp"
#include "appforward.hpp"
#include "appgit.hpp"
#include "appgitea.hpp"
#include "appmachine.hpp"
#include "appdiskuse.hpp"
#include "appremote.hpp"
#include "appshare.hpp"
#include "appslurm.hpp"
#include "giteaapi.hpp"
#include "strutil.hpp"
#include "appthrowaway.hpp"
#include "tokens.hpp"

namespace blit {

BLIT_COMMANDS(Remote, 2800) {
    cmds.own("Connect to a server\xE2\x80\xA6", {}, [this] { remote().machines_open(MachineGroup::kServers); });
    cmds.own("Open a machine\xE2\x80\xA6", {}, [this] { remote().machines_open(); });
    cmds.own("Open a container\xE2\x80\xA6", {}, [this] { remote().machines_open(MachineGroup::kContainers); });
    cmds.own("Reconnect to the servers that dropped", {}, [this] { remote().reconnect(); });
    cmds.own("Stop the agent on the server", {}, [this] { remote().stop_agent(); });
    cmds.own("Show the agent's messages as a sequence diagram", {}, [this] { remote().sequence(); });
    cmds.own("Show the remote log", {}, [this] { remote().log(); });
    cmds.own("Open in the dev container", {}, [this] { dev_container().open(false); });
    cmds.own("Rebuild the dev container", {}, [this] { dev_container().open(true); });
    cmds.own("Save a copy on this machine\xE2\x80\xA6", {}, [this] { remote().copy_pick(true); });
    cmds.own("Save a copy on another machine\xE2\x80\xA6", {}, [this] { remote().copy_pick(false); });
    cmds.own("Slurm: Submit the file as a job", {}, [this] { slurm().job_submit("slurm"); });
    cmds.renamed("Submit the file as a Slurm job", "Slurm: Submit the file as a job");
    cmds.own("HTCondor: Submit the file as a job", {}, [this] { slurm().job_submit("condor"); });
    cmds.own("Show the batch jobs", {}, [this] {
        panel_show_build();
        slurm().jobs_look();
    });
    cmds.own("Open a throwaway container\xE2\x80\xA6", {}, [this] { throwaways().open(); });
    cmds.own("Close the throwaway container", {}, [this] { throwaways().close(); });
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
    cmds.own("Make a guest of the session read only, or let them edit\xE2\x80\xA6", {}, [this] { sharing().guest_pick(false); });
    cmds.own("Remove a guest from the session\xE2\x80\xA6", {}, [this] { sharing().guest_pick(true); });
    cmds.own("Copy the join string", {}, [this] { sharing().copy_join(); });
    cmds.own("Download from another machine\xE2\x80\xA6", {}, [this] { remote().download(); });
    // What a build there made, brought here (.blit/sync.toml: appartifacts.cpp).
    cmds.own("Fetch the build's files from the project's machine", {}, [this] { artifacts().fetch(); });
    cmds.own("Choose which files a remote build sends back", {}, [this] { artifacts().rules(); });
    cmds.own("Slurm: An interactive allocation\xE2\x80\xA6", {}, [this] { remote().salloc(); });
    cmds.own("Open a job's node\xE2\x80\xA6", {}, [this] { remote().machines_open(MachineGroup::kJobs); });
    cmds.own("Open a WSL distribution\xE2\x80\xA6", {}, [this] { remote().machines_open(MachineGroup::kWsl); });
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
    out.push_back("Gitea or Forgejo (pull requests, Actions runs)  (one for each server)");
    return out;
}

std::string trimmed(const std::string& typed) { return std::string(str_trim(typed, " \n\r")); }

}  // namespace

// Which, then the token, typed into a line that hides it; kept under
// "token:NAME" and handed to the tool in its environment from then on.
void App::tokens_keep_pick() {
    find_choose_item("Keep which token in the keychain", token_names(), [this](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) >= token_kinds().size()) return server_token_ask("The server the token is for", [this](const std::string& address) {
            find_ask_hidden("Token of " + address + " (hidden as it is typed)", [this, address](const std::string& typed) -> std::string {
                std::string value = trimmed(typed), why;
                if (value.empty()) return notify("No token given: nothing kept"), std::string();
                const bool kept = server_token_keep(address, value, &why);
                std::fill(value.begin(), value.end(), '\0');
                if (!kept) return notify("Not kept in the keychain: " + why, 1), std::string();
                notify("The token of " + address + " kept in the keychain: blit signs in there with it from now on");
                return {};
            });
        });
        const TokenKind& t = token_kinds()[static_cast<size_t>(i)];
        find_ask_hidden(std::string(t.env) + " (hidden as it is typed)", [this, &t](const std::string& typed) -> std::string {
            std::string value = trimmed(typed);
            if (value.empty()) return notify("No token given: nothing kept"), std::string();
            std::string why;
            const bool kept = token_keep(t, value, &why);
            std::fill(value.begin(), value.end(), '\0');
            if (!kept) return notify("Not kept in the keychain: " + why, 1), std::string();
            notify(std::string(t.env) + " kept in the keychain: " + t.program + " is given it from now on");
            return {};
        });
    });
}

// Which Gitea or Forgejo: origin's, there to start with, or the one typed.
void App::server_token_ask(const std::string& prompt, std::function<void(const std::string& address)> then) {
    const std::string here = git().forge() == "gitea" ? gitea().address() : std::string();
    find_choose(kFindInput, prompt, here.empty() ? "https://" : here, [then = std::move(then)](const std::string& typed) -> std::string {
        const std::string address = gitea_address(typed);
        if (address.empty()) return "Not a server's address: " + typed;
        then(address);
        return {};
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
        if (std::ranges::any_of(some, [](int i) { return static_cast<size_t>(i) >= token_kinds().size(); }))
            server_token_ask("The server whose token to forget", [this](const std::string& address) {
                if (std::string why; !server_token_forget(address, &why)) notify("Not forgotten: " + why, 1);
                else notify("The token of " + address + " is no longer kept in the keychain");
            });
        if (!gone.empty()) notify(files_said(gone) + (gone.size() == 1 ? " is" : " are") + " no longer kept in the keychain");
    });
}

}  // namespace blit
