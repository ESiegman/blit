// "Git: Send patches by mail…", and the button of the message that says
// patches were saved: `git send-email` run on them where the repository is,
// as git is set up there (sendemail.*: the server, or a program). Who they
// go to is asked for; then git says, sending nothing (--dry-run), who each
// would reach, those the patches name included, and all of that is shown and
// asked about before a mail leaves.
#include "appgitmail.hpp"

#include <algorithm>
#include <memory>

#include "fsio.hpp"
#include "git.hpp"
#include "gitmail.hpp"
#include "netlog.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string patches(size_t n) { return std::to_string(n) + (n == 1 ? " patch" : " patches"); }

std::string listed(const std::vector<std::string>& all, size_t most, const char* between) {
    std::string out;
    for (size_t i = 0; i < std::min(all.size(), most); ++i) out += (i ? between : "") + all[i];
    if (all.size() > most) out += std::string(between) + "and " + std::to_string(all.size() - most) + " more";
    return out;
}

}  // namespace

void GitMailFeature::pick() {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    const std::string root = st->root;
    // (Where the last ones were, else where they are saved to start with, if that is there.)
    std::string start = root == root_ && !dir_.empty() ? dir_ : is_remote(root) || fs_kind(root + "/patches") != 2 ? root : root + "/patches";
    if (!start.ends_with('/')) start += '/';
    status_.ask_folder("Send the patches in the folder", start, [this, root](std::string dir) -> std::string {
        while (dir.size() > 1 && dir.ends_with('/')) dir.pop_back();
        if (dir.empty()) return {};
        const std::string there = path_for_repo(root, dir);
        if (there.empty()) return "The folder must be on the repository's machine";
        tasks_.job([this, root, dir, there, refuse = status_.ask_again()](std::stop_token) -> std::function<void()> {
            std::vector<std::string> files;
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir && e.name.ends_with(".patch")) files.push_back(path_join(there, e.name));
            std::ranges::sort(files);  // (0001-…, 0002-…: the order format-patch gave them)
            return [this, root, dir, refuse, files = std::move(files)] {
                if (files.empty()) return refuse("No patches (*.patch) in " + dir + ": \"Git: Save commits as patches\xE2\x80\xA6\" makes them");
                send(root, dir, files);
            };
        });
        return {};
    });
}

void GitMailFeature::send(const std::string& root, const std::string& dir, std::vector<std::string> files) {
    if (root != root_) root_ = root, to_.clear(), cc_.clear();
    dir_ = dir;
    if (!to_.empty()) return ask_to(std::move(files), to_);
    repo_.git_ask({"config", "--get-all", "sendemail.to"}, {}, [this, files = std::move(files)](bool ok, const std::string& text) mutable {
        std::string typed;
        if (ok)
            for (const std::string_view line : str_lines(text))
                if (!line.empty()) typed += (typed.empty() ? "" : ", ") + std::string(line);
        ask_to(std::move(files), typed);
    });
}

void GitMailFeature::ask_to(std::vector<std::string> files, const std::string& typed) {
    const std::string title = "Send " + patches(files.size()) + " to";  // (before the files move on)
    status_.ask(title, typed, [this, files = std::move(files)](const std::string& to) -> std::string {
        if (str_trim(to).empty()) return "No one to send to: nothing sent";
        status_.ask("Copies to (Cc)", cc_, [this, files, to](const std::string& cc) {
            to_ = to, cc_ = cc;
            look(files, to, std::string(str_trim(cc)));
        });
        status_.find_ask_footer("A comma between two; may be empty");
        return {};
    });
    status_.find_ask_footer("A comma between two");
}

// What went wrong, with all git send-email said of it in the messages' list.
void GitMailFeature::said(const std::string& what, int level, const std::string& output) { status_.notify(what, level, what + "\n" + output); }

void GitMailFeature::look(std::vector<std::string> files, const std::string& to, const std::string& cc) {
    repo_.git_ask(git_mail_words(to, cc, files, true), "Look at who the patches go to", [this, files, to, cc](bool ok, const std::string& text) {
        if (!ok) return said("Nothing sent: " + git_mail_failed(text), 1, text);
        const GitMail m = git_mail_read(text);
        if (!m.count || (m.to.empty() && m.cc.empty())) return said("Nothing sent: git send-email did not say who the patches go to", 1, text);
        std::string what = "Send " + std::to_string(m.count) + (m.count == 1 ? " mail?" : " mails?") + "\n\nFrom: " + m.from + "\nTo: " + listed(m.to, 20, ", ");
        if (!m.cc.empty()) what += "\nCc: " + listed(m.cc, 20, ", ");
        if (!m.hidden.empty()) what += "\nBcc: " + listed(m.hidden, 20, ", ");
        if (!m.through.empty()) what += "\nThrough: " + m.through;
        std::vector<std::string> names;
        for (const std::string& f : files) names.emplace_back(path_base(f));
        what += "\n\n" + listed(names, 12, "\n");
        if (!status_.confirm(what, "Send")) return;
        net_log("git send-email", m.through);
        post(files, to, cc);
    });
}

void GitMailFeature::post(std::vector<std::string> files, const std::string& to, const std::string& cc) {
    const size_t all = files.size();
    auto went = std::make_shared<GitMail>();
    repo_.git_steps(
        [words = git_mail_words(to, cc, files, false), went](const GitCaller& git, std::string* said) {
            const GitRan r = git(words, {}, {});
            *went = git_mail_read(r.out);
            if (r.code != 0) *said = r.err.empty() ? r.out : r.err;
            return r.code == 0;
        },
        "Send " + patches(all), true, [this, all, went](bool ok, const std::string& output) {
            if (ok) return status_.notify("Sent " + patches(went->count) + " to " + listed(went->to, 3, ", "));
            const std::string why = git_mail_failed(output);
            if (!went->count) return said("Nothing sent: " + why, 2, output);
            said("Only " + std::to_string(went->count) + " of " + patches(all) + " went: " + why, 2, output);
        });
}

}  // namespace blit
