// A working set per branch (workset.hpp): each frame, the file in front and
// the place in it are a visit, kept for the branch checked out; when git's
// status says another branch is, its files come back (git.working_set):
// at once when the branch was changed from blit (the Git tab, a command,
// a pull request checked out), else offered in a message with a button
// (a git switch typed in a terminal, a script's checkout), so that what is
// being read is not taken away unasked; the tree and Go to file narrow to
// them.
#include <ctime>

#include <SDL3/SDL.h>
#include <memory>

#include "appworkset.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "workset.hpp"

namespace blit {

struct WorksetFeature::WorkSetUi {
    std::string root, branch;  // the repository and branch the visits go to
    WorkSets sets;
    bool loaded = false;
    std::string file;  // the state file (project_state(root, "git")/working-sets.txt)
    std::string last_path;
    u32 last_line = 0;
    bool narrowed = false;

    // What is kept, read once for the repository; written when it changes.
    void load(const std::string& at) {
        if (loaded && root == at) return;
        *this = {};
        root = at;
        loaded = true;
        file = project_state(at, "git") + "/working-sets.txt";
        std::string text;
        if (fs_read(file, &text)) sets = workset_parse(text);
        written->ours = written->all = sets;
    }
    // (Written on the session's writer, beside itself and then in its
    // place: a tab switched to does not wait for the disk. With what
    // another blit on the repository has written since.)
    struct Written {
        WorkSets ours, all;  // (as last read or written: the writer's own, workset_merge)
    };
    std::shared_ptr<Written> written = std::make_shared<Written>();
    void save(SessionAccess& session) const {
        session.state_merge(file, [w = written, ours = sets](std::string_view there) {
            w->all = workset_merge(w->ours, w->all, ours, workset_parse(there));
            w->ours = ours;
            return workset_text(w->all);
        });
    }
};

namespace {

std::string under(const std::string& root, const std::string& full) {
    return full.starts_with(root + "/") ? full.substr(root.size() + 1) : std::string();
}

}  // namespace

void WorksetFeature::note() {
    if (!workspace_.config().working_set || !workspace_.config().git) return;
    const GitSummary g = repo_.git_summary();
    if (!g.repo || g.branch.empty() || g.root.empty() || is_remote(g.root)) return;
    if (!workset_) workset_ = std::make_shared<WorkSetUi>();
    WorkSetUi& w = *workset_;
    w.load(g.root);
    if (w.branch.empty()) w.branch = g.branch;
    if (w.branch != g.branch) return;  // (the switch is workset_status's, when git's status says so)
    const Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || !d.title.empty() || d.read_only) return;
    const std::string rel = under(g.root, full_path(d.ed.path));
    if (rel.empty() || rel.starts_with(".blit/") || rel.starts_with(".git/")) return;
    const u32 line = static_cast<u32>(d.ed.buf.line_of(d.ed.cursor())) + 1;
    if (rel == w.last_path && (line > w.last_line ? line - w.last_line : w.last_line - line) <= kWorkPlaceLines) {
        // (The same place: only where in it.)
        std::vector<WorkFile>& files = w.sets[w.branch];
        if (!files.empty() && files.front().path == rel && !files.front().lines.empty()) files.front().lines.front() = line;
        w.last_line = line;
        return;
    }
    w.last_path = rel;
    w.last_line = line;
    if (workset_visit(w.sets[w.branch], rel, line, static_cast<i64>(std::time(nullptr)))) w.save(session_);
}

// Git's status read again: a branch other than the one the visits went to
// is checked out. What was in front is kept for the old one (the place as
// it is now); the new one's files opened (or offered), the latest last (in
// front, at its place), and the tree narrowed to them again if it was.
void WorksetFeature::status() {
    if (!workspace_.config().working_set || !workspace_.config().git || !workset_) return;
    const GitSummary g = repo_.git_summary();
    WorkSetUi& w = *workset_;
    if (!g.repo || g.branch.empty() || g.root != w.root || w.branch.empty() || g.branch == w.branch) return;
    const std::string was = w.branch;
    w.save(session_);
    w.branch = g.branch;
    w.last_path.clear();
    w.last_line = 0;
    const auto it = w.sets.find(g.branch);
    if (it == w.sets.end() || it->second.empty()) {
        // (What is in front was visited on the old branch: not on this one
        // until it is moved from.)
        const Doc& d = *docs_.front_doc();
        if (!d.ed.path.empty()) {
            w.last_path = under(g.root, full_path(d.ed.path));
            w.last_line = static_cast<u32>(d.ed.buf.line_of(d.ed.cursor())) + 1;
        }
        // (Narrowed to nothing, the tree would be empty: every file, until a
        // branch with a working set is back.)
        const bool wide = w.narrowed && repo_.panel_narrowed();
        if (wide) repo_.panel_narrow({}, false);
        repo_.git_switched_here();  // (taken: it was this one)
        return status_.notify("On " + g.branch + " (from " + was + "): nothing visited on it yet" + (wide ? ", so the tree shows every file" : ""));
    }
    if (!repo_.git_switched_here()) {  // (not changed from blit: offered)
        // (Until it is taken, what is in front is not a visit on the new
        // branch: what was being read is the old one's.)
        const Doc& d = *docs_.front_doc();
        if (!d.ed.path.empty()) {
            w.last_path = under(g.root, full_path(d.ed.path));
            w.last_line = static_cast<u32>(d.ed.buf.line_of(d.ed.cursor())) + 1;
        }
        const size_t n = it->second.size();
        const std::string branch = g.branch;
        status_.notify_act("On " + g.branch + " (from " + was + "): its working set, " + std::to_string(n) + (n == 1 ? " file" : " files") + ", can come back", 0, "Bring Back",
                   [this, branch, was] {
                       const GitSummary now = repo_.git_summary();
                       if (!workset_ || now.branch != branch || workset_->branch != branch) return status_.notify("No longer on " + branch);
                       bring(was);
                   });
        return;
    }
    bring(was);
}

void WorksetFeature::bring(const std::string& was) {
    const GitSummary g = repo_.git_summary();
    if (!workset_ || !g.repo || g.root != workset_->root) return;
    WorkSetUi& w = *workset_;
    const auto it = w.sets.find(w.branch);
    if (it == w.sets.end() || it->second.empty()) return;
    const std::vector<WorkFile> files = it->second;  // (opening them makes visits)
    size_t opened = 0, there = 0;
    std::vector<std::string> fulls;
    for (auto f = files.rbegin(); f != files.rend(); ++f) {
        const std::string full = g.root + "/" + f->path;
        if (!SDL_GetPathInfo(full.c_str(), nullptr)) continue;  // (not on this branch)
        fulls.push_back(full);
        bool open = false;
        for (const Doc* d : docs_.open_docs()) open |= !d->ed.path.empty() && full_path(d->ed.path) == full;
        ++there;
        if (!open && opened < 12 && docs_.open_file(full.c_str(), true)) ++opened;
    }
    const WorkFile& latest = files.front();
    const std::string full = g.root + "/" + latest.path;
    if (SDL_GetPathInfo(full.c_str(), nullptr)) docs_.go_to(full, latest.lines.empty() ? 1 : latest.lines.front(), 0);
    w.last_path = latest.path;
    w.last_line = latest.lines.empty() ? 1 : latest.lines.front();
    if (w.narrowed) repo_.panel_narrow(fulls, !fulls.empty());  // (none of them on this branch: every file)
    status_.notify("On " + g.branch + " (from " + was + "): its working set back, " + std::to_string(there) + (there == 1 ? " file" : " files") +
           (opened ? " (" + std::to_string(opened) + " opened)" : std::string()));
    status_.redraw();
}

std::vector<std::string> WorksetFeature::files() {
    std::vector<std::string> out;
    if (!workset_ || !workspace_.config().working_set) return out;
    const WorkSetUi& w = *workset_;
    const auto it = w.sets.find(w.branch);
    if (it == w.sets.end()) return out;
    for (const WorkFile& f : it->second) out.push_back(w.root + "/" + f.path);
    return out;
}

void WorksetFeature::go() {
    if (!workset_ || files().empty()) return status_.notify("Nothing visited on this branch yet (its working set is the files and places opened while it is checked out)");
    const WorkSetUi& w = *workset_;
    std::vector<std::string> items;
    std::vector<std::pair<std::string, u32>> where;
    for (const WorkFile& f : w.sets.at(w.branch)) {
        if (f.lines.empty()) {
            items.push_back(f.path);
            where.emplace_back(w.root + "/" + f.path, 1);
        }
        for (const u32 l : f.lines) {
            items.push_back(f.path + ":" + std::to_string(l));
            where.emplace_back(w.root + "/" + f.path, l);
        }
    }
    status_.choose("Go to a place visited on " + w.branch, std::move(items), [this, where](int i) {
        if (i < 0 || static_cast<size_t>(i) >= where.size()) return;
        docs_.go_to(where[static_cast<size_t>(i)].first, where[static_cast<size_t>(i)].second, 0);
    });
}

void WorksetFeature::narrow() {
    if (!workset_) workset_ = std::make_shared<WorkSetUi>();
    WorkSetUi& w = *workset_;
    if (repo_.panel_narrowed()) {
        w.narrowed = false;
        repo_.panel_narrow({}, false);
        return status_.notify("The tree shows every file again");
    }
    const std::vector<std::string> files = this->files();
    if (files.empty()) return status_.notify("Nothing visited on this branch yet: the tree is as it was");
    w.narrowed = true;
    repo_.panel_narrow(files, true);
    status_.notify("The tree narrowed to " + w.branch + "'s working set: " + std::to_string(files.size()) + (files.size() == 1 ? " file" : " files"));
}

void WorksetFeature::forget() {
    if (!workset_ || files().empty()) return status_.notify("Nothing visited on this branch yet");
    WorkSetUi& w = *workset_;
    w.sets.erase(w.branch);
    w.last_path.clear();
    w.save(session_);
    if (w.narrowed) {
        w.narrowed = false;
        repo_.panel_narrow({}, false);
    }
    status_.notify("Forgot " + w.branch + "'s working set");
}

std::string WorksetFeature::dump() {
    if (!workset_) return "workset: none";
    const WorkSetUi& w = *workset_;
    std::string out = "workset " + w.branch + ":";
    const auto it = w.sets.find(w.branch);
    if (it != w.sets.end())
        for (const WorkFile& f : it->second) {
            out += " " + f.path;
            for (size_t i = 0; i < f.lines.size(); ++i) out += (i ? "," : "@") + std::to_string(f.lines[i]);
        }
    return out + (repo_.panel_narrowed() ? " (narrowed)" : "");
}

}  // namespace blit
