// The repository's remotes: "Git: Remotes…" lists them with their
// addresses; the one chosen is fetched, its address copied or changed,
// renamed or removed (asked first). "Git: Add a remote…" asks for a name
// and an address, which a push where there is no remote yet does too, and
// then pushes there. A Jujutsu repository's through jj. An address is shown
// without a password or token it has in it, and is not kept with what is
// typed.
#include "appgitremotes.hpp"

#include <algorithm>

#include "git.hpp"
#include "gitclone.hpp"
#include "paths.hpp"
#include "remote.hpp"

namespace blit {

void GitRemotesFeature::read(std::function<void(const std::vector<GitRemote>&)> then) {
    if (!repo_.git_status_known()) return status_.notify("Not in a git repository");
    repo_.git_ask(git_remotes_words(repo_.git_vcs().kind()), "Remotes", [this, then = std::move(then)](bool ok, const std::string& text) {
        if (!ok) return status_.notify("The remotes could not be read: " + text, 1);
        then(git_remotes_read(text));
    });
}

void GitRemotesFeature::list() {
    read([this](const std::vector<GitRemote>& all) {
        if (all.empty()) return add();
        std::vector<std::string> rows;
        for (const GitRemote& r : all) rows.push_back(r.name + "  " + clone_shown(r.address) + (r.pushes.empty() ? "" : "  \xC2\xB7 pushes to " + clone_shown(r.pushes)));
        rows.push_back("Add a remote\xE2\x80\xA6");
        status_.choose("Remotes", std::move(rows), [this, all](int i) {
            if (i < 0) return;
            if (static_cast<size_t>(i) < all.size()) menu(all[static_cast<size_t>(i)], all);
            else add();
        });
    });
}

void GitRemotesFeature::menu(const GitRemote& r, const std::vector<GitRemote>& all) {
    status_.choose(r.name, {"Fetch it", "Copy its address", "Change its address\xE2\x80\xA6", "Rename it\xE2\x80\xA6", "Remove it\xE2\x80\xA6"}, [this, r, all](int i) {
        switch (i) {
            case 0: fetch(r.name); break;
            case 1:
                input_.clip_set(r.address);
                status_.notify("Copied the address of " + r.name);
                break;
            case 2: {
                const std::string shown = clone_shown(r.address);  // (one with a token in it is typed again, not shown)
                ask_address("New address of " + r.name, shown == r.address ? shown : std::string(), [this, r](const std::string& address) {
                    change(RemoteChange::kAddress, r.name, address, "Change " + r.name + "'s address", [this, r, address] {
                        status_.notify(r.name + " is " + clone_shown(address) + " now" + (r.pushes.empty() ? "" : " (it still pushes to " + clone_shown(r.pushes) + ")"));
                    });
                });
                break;
            }
            case 3: rename(r, all); break;
            case 4:
                if (!status_.confirm("Remove the remote " + r.name + " (" + clone_shown(r.address) + ")?\n\nIts branches as last fetched (" + r.name + "/\xE2\x80\xA6) go with it. Nothing changes on the server.", "Remove")) return;
                change(RemoteChange::kRemove, r.name, {}, "Remove " + r.name, [this, r] { status_.notify("Removed the remote " + r.name); });
                break;
            default: break;
        }
    });
}

void GitRemotesFeature::rename(const GitRemote& r, const std::vector<GitRemote>& all) {
    status_.ask("Rename " + r.name + " to", r.name, [this, r, all](const std::string& to) -> std::string {
        if (to.empty() || to == r.name) return {};
        if (!git_remote_name_ok(to)) return "Not a name git takes for a remote: " + to;
        if (std::ranges::contains(all, to, &GitRemote::name)) return "There is a remote " + to + " already";
        change(RemoteChange::kRename, r.name, to, "Rename " + r.name, [this, r, to] { status_.notify(r.name + " is " + to + " now"); });
        return {};
    });
}

void GitRemotesFeature::add(const std::string& then) {
    read([this, then](const std::vector<GitRemote>& all) {
        status_.ask("Name of the new remote", git_remote_name_new(all), [this, then, all](const std::string& name) -> std::string {
            if (name.empty()) return {};
            if (!git_remote_name_ok(name)) return "Not a name git takes for a remote: " + name;
            if (std::ranges::contains(all, name, &GitRemote::name)) return "There is a remote " + name + " already: \"Git: Remotes\xE2\x80\xA6\" changes it";
            ask_address("Address of " + name, {}, [this, then, name](const std::string& address) {
                change(RemoteChange::kAdd, name, address, "Add " + name, [this, then, name, address] {
                    if (!then.empty()) return repo_.git_command(then, name);
                    status_.notify_act("Added the remote " + name + ": " + clone_shown(address), 0, "Fetch it", [this, name] { fetch(name); });
                });
            });
            return {};
        });
        if (!then.empty()) status_.find_ask_footer("There is no remote to push to yet: once added, this one is");
    });
}

void GitRemotesFeature::ask_address(const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> then) {
    status_.ask(prompt, typed, [this, then = std::move(then)](const std::string& answer) {
        std::string address = clone_address(answer);
        if (address.empty()) return;
        // (git takes "~/x" for a folder named "~"; on another machine, its home is not known here)
        const GitStatus* st = repo_.git_status_known();
        if (address.starts_with("~/") && st && !is_remote(st->root)) address = from_tilde(address);
        then(address);
    }, AskKeep::kNever);  // (a URL may have a token in it)
    status_.find_ask_footer("A URL, or a repository's path");
}

void GitRemotesFeature::change(RemoteChange what, const std::string& name, const std::string& to, const std::string& label, std::function<void()> done) {
    repo_.git_steps(
        [words = git_remote_words(repo_.git_vcs().kind(), what, name, to)](const GitCaller& git, std::string* said) {
            const GitRan r = git(words, {}, {});
            if (r.code != 0) *said = r.err.empty() ? r.out : r.err;
            return r.code == 0;
        },
        label, true, [this, label, done = std::move(done)](bool ok, const std::string& said) {
            if (!ok) return status_.notify(label + ": " + said, 1);
            done();
        });
}

void GitRemotesFeature::fetch(const std::string& name) { repo_.git_act(git_remote_fetch_words(repo_.git_vcs().kind(), name), "Fetch " + name, {}); }

}  // namespace blit
