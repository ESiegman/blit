// "Git: Clone a repository…": its address asked for, then the folder to put
// it in; git clone run in the build panel's terminal (where it shows how far
// it is, and asks for a password), and the repository opened as the folder
// worked in once it is there. On the machine of the folder chosen.
#include "appgitclone.hpp"

#include <cstdlib>

#include "doc.hpp"
#include "fsio.hpp"
#include "gitclone.hpp"
#include "netlog.hpp"
#include "remote.hpp"

namespace blit {

// Beside the folder worked in; with none open, ~/Dev, else home.
std::string GitCloneFeature::start_folder() {
    if (const std::string* open = workspace_.open_folder()) {
        std::string host, there;
        if (split_remote(*open, &host, &there)) return remote_path(host, parent_of(there));
        return parent_of(*open);
    }
    const char* home = std::getenv("HOME");
    const std::string h = home && *home ? home : "";
    return fs_kind(h + "/Dev") == 2 ? h + "/Dev" : h;
}

void GitCloneFeature::ask() {
    if (!workspace_.config().git) return status_.notify("Git is off (git.enabled in Settings)");
    status_.ask("Clone (a URL, or a repository's path)", {}, [this](const std::string& typed) {
        const std::string address = clone_address(typed), name = clone_name(address);
        if (address.empty()) return;
        if (name.empty()) return status_.notify("Not a repository's address: " + clone_shown(address), 1);
        std::string start = start_folder();
        if (!start.ends_with('/')) start += '/';
        status_.ask_folder("Clone " + name + " into the folder", start, [this, address](const std::string& under) {
            if (!under.empty()) clone(address, under);
        });
    }, AskKeep::kNever);  // (a URL may have a token in it)
}

void GitCloneFeature::clone(const std::string& address, std::string under) {
    while (under.size() > 1 && under.ends_with('/')) under.pop_back();
    const std::string name = clone_name(address), to = (under == "/" ? std::string() : under) + "/" + name;
    // (Run in a folder that is there: git makes the one chosen, if it is new.)
    std::string host, there = to, from = under;
    if (split_remote(to, &host, &there)) from = remote_path(host, "/");
    else
        while (from.size() > 1 && fs_kind(from) != 2) from = parent_of(from);
    net_log("git clone", clone_shown(address));
    // (Opened when it is done, unless something else was gone on with by then: offered.)
    const std::string* const open = workspace_.open_folder();
    const std::string was = open ? *open : std::string();
    const Doc& d = *docs_.front_doc();
    tasks_.run_command(from, clone_command(address, there), "Clone " + name, [this, name, to, was, doc = d.id, revision = d.ed.revision()](int status) {
        if (status != 0) return status_.notify("Could not clone " + name + ": its terminal says why", 2);
        const std::string* const now = workspace_.open_folder();
        const Doc& front = *docs_.front_doc();
        if ((now ? *now : std::string()) == was && front.id == doc && front.ed.revision() == revision) {
            session_.open_project(to);
            return status_.notify("Cloned " + name + " to " + to);
        }
        status_.notify_act("Cloned " + name + " to " + to, 0, "Open it", [this, to] { session_.open_project(to); });
    });
}

}  // namespace blit
