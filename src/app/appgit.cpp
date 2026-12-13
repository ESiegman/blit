// Git in the editor: the Git tab of the side panel (what has changed, a
// commit message, push and pull, stashes, branches, tags, history), the
// marks in the line numbers for lines changed since the last commit (and
// what a click on one offers), blame, and tabs that show a diff, in one
// column or two, whose hunks and lines can be staged. git itself runs on
// its own thread (git.cpp); this file asks it things and puts the answers
// on screen.
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <thread>

#include <unistd.h>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appremote.hpp"
#include "appdired.hpp"
#include "apppdf.hpp"
#include "appworkset.hpp"
#include "apppr.hpp"
#include "appnotebook.hpp"
#include "appmatlab.hpp"
#include "apppytools.hpp"
#include "apphdl.hpp"
#include "appcompare.hpp"
#include "apphexdiff.hpp"
#include "appencoding.hpp"
#include "builds.hpp"
#include "shell.hpp"
#include "git.hpp"
#include "secretscan.hpp"
#include "datafile.hpp"
#include "build.hpp"
#include "encoding.hpp"
#include "fsio.hpp"
#include "strutil.hpp"
#include "texdata.hpp"
#include "imagetabs.hpp"
#include "gitpanel.hpp"
#include "grammars.hpp"
#include "highlight.hpp"
#include "syntax.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "textbox.hpp"
#include "trust.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

using namespace gitui;

namespace {

constexpr u64 kBlameAfterNs = 400'000'000;  // a blame is asked for this long after the text last changed
constexpr u64 kGitMaxBytes = 16u << 20;     // files larger than this are not compared or blamed







i64 stamp_of(const std::string& path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0;
}

// What a file's diff tab shows: what is staged of it, or what is not. (The
// prefixes are spelt out: a patch of it goes back to git apply, whatever
// the user's settings for diffs.)
std::vector<std::string> diff_args(const std::string& rel, bool staged) {
    std::vector<std::string> args = {"diff", "--no-ext-diff", "--src-prefix=a/", "--dst-prefix=b/"};
    if (staged) args.push_back("--cached");
    args.insert(args.end(), {"--", rel});
    return args;
}

// The columns of text a split shows, for laying a diff out in two (or a merge in three):
// left of its minimap, `map_px` wide (0: none). (Less one: the scroll bar's strip is over
// the last.)
u32 text_cols(const Pane& p, int cell_w, int map_px) { return static_cast<u32>(std::max(1, (p.x1 - p.text_x - map_px) / std::max(1, cell_w) - 1)); }

// The file a path names, from the top of a repository; empty if it is not
// in it. (Git names the top by its real path: so is a file here.)
std::string in_repo(const std::string& root, std::string full) {
    char real[PATH_MAX];
    if (!is_remote(full) && realpath(full.c_str(), real)) full = real;
    if (root.empty() || !full.starts_with(root + "/")) return {};
    return full.substr(root.size() + 1);
}

}  // namespace

// A merge tab: a conflicted file's three versions, merged (GitMerge), what
// is taken of each conflict, and how it was laid out.
struct MergeView {
    std::string full, rel;  // the file
    std::shared_ptr<GitMerge> m;
    std::vector<u32> chunk_of_row;
    u32 cols = 0;
    bool asked = false;
    bool alone = false;  // (blit --merge: three files given, nothing staged)
};

// An interactive rebase's tab: the commits since the base, oldest first,
// each with what is to be done with it (as git's to-do says: pick, reword,
// edit, squash, fixup, drop) and, reworded, its new subject.
struct RebaseView {
    std::string base;
    struct Item {
        std::string hash, full, subject, body, action = "pick", reword;
    };
    std::vector<Item> items;
    bool asked = false;
    u64 coloured = ~0ull;  // the text's revision its colours were made for
};

// A diff tab's own state (see Doc::gitview).
struct GitView {
    u8 kind = kViewOther;
    std::string path;               // the file, from the top of the repository (changes and staged)
    std::vector<std::string> args;  // the git command whose output it shows
    bool two = false;               // in two columns
    u32 cols = 0;                   // the room those were laid out for
    bool asked = false;             // its text has been asked for, and is not here yet
    u32 goto_line = 0;              // when it comes: the cursor to the hunk with this line of the file (from 1)
    int keep_hunk = -1;             // or to this hunk (after one was staged, the one after it is in its place)
    std::shared_ptr<const std::string> source;  // the diff as git printed it
    std::shared_ptr<const GitDiff> diff;
    std::vector<u32> left, right;   // two columns: the diff's lines each line of the tab shows
    std::vector<u32> plain_off;     // its colours as laid out, before its code's are put in (for the tests)
    std::vector<u8> plain_style;
    // The keys for the hunk the cursor is in, after its heading.
    std::vector<u32> note_cells;
    GridNote note;
    u64 note_key = 0;

    // The line of the diff a line of the tab shows (in two columns the
    // left's, else the right's), or ~0u.
    u32 diff_line(u64 row) const {
        if (left.empty()) return row < (diff ? diff->lines() : 0) ? static_cast<u32>(row) : ~0u;
        if (row >= left.size()) return ~0u;
        return left[row] != ~0u ? left[row] : right[row];
    }
    // The first line of the tab that shows this line of the diff, or one
    // after it. (In two columns those lines go up as the tab's do.)
    u64 row_of(u32 line) const {
        if (left.empty()) return line;
        size_t lo = 0, hi = left.size();
        while (lo < hi) {
            const size_t mid = (lo + hi) / 2;
            if (diff_line(mid) < line) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }
    int hunk_at_row(u64 row) const {
        const u32 l = diff_line(row);
        return diff && l != ~0u ? diff->hunk_at(l) : -1;
    }
};

// A diff or a merge tab's code, coloured on a thread of its own: what it
// was asked for (the tab, its text's revision), and what came of it: the
// tab's marks with the code's colours in them, the code's styles by name.
struct CodeColours {
    u64 doc = 0, rev = 0;
    std::atomic<bool> done{false};
    bool any = false;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<std::string> names;
};

struct App::GitUi final : GitPanel::Host {
    App& app;
    GitPanel panel;
    std::vector<std::pair<std::shared_ptr<CodeColours>, std::jthread>> colouring;  // (joined as blit goes)
    GitModel& m() { return panel.model(); }
    const GitModel& m() const { return panel.model(); }

    explicit GitUi(App& a) : app(a), panel(*this, *a.git_, a.git_gen_) {}

    TabLooks looks() override { return app.tab_looks(); }
    void redraw() override { app.dirty_ = true; }
    bool git_on() override { return app.cfg_.git; }
    int panel_px() override { return app.panel_px(); }
    u32 guide_inks() override { return app.guide_inks_; }
    std::string blame_keys() override {  // (as init.lua's blit.keys may have changed it)
        SDL_KeyboardEvent e{};
        return app.command_key_now("Show or hide who changed each line (git blame)", &e) ? chord_text(e.key, e.mod) : std::string();
    }
    bool mouse_at(int* px, int* py) override {
        if (!app.win_ || SDL_GetMouseFocus() != app.win_ || app.mouse_x_ < 0) return false;
        *px = static_cast<int>(app.mouse_x_ * app.density_) - app.panel_x0(), *py = static_cast<int>(app.mouse_y_ * app.density_) - app.panel_y0();
        return *px >= 0;
    }
    void notify(const std::string& text, int level) override { app.notify(text, level); }
    bool confirm(const std::string& question, const char* yes) override { return app.confirm(question, yes); }
    // (git diff read straight, not through a login shell, on a worker; on
    // the machine the repository is on. In a folder not trusted, with what
    // keeps its own git settings from running anything: git.hpp.)
    bool secret_in_commit(const std::string& root, bool staged, std::function<void(const std::string&)> then) override {
        if (!app.cfg_.secret_scan || root.empty()) return false;
        std::string host, dir = root;
        if (is_remote(root) && !split_remote(root, &host, &dir)) return false;
        std::vector<std::string> argv = {"git", "-C", dir, "diff"};
        if (staged) argv.push_back("--cached");
        else argv.push_back("HEAD");
        argv.insert(argv.end(), {"-U0", "--no-color", "--no-ext-diff", "--no-textconv"});
        std::weak_ptr<GitUi> ui = app.gitui_;
        app.cpp_job([host, root, argv = std::move(argv), ui, then = std::move(then)](std::stop_token stop) mutable -> std::function<void(App&)> {
            const std::vector<std::string> guard = git_guard("git", root);
            argv.insert(argv.begin() + 1, guard.begin(), guard.end());
            std::string diff, err, why;
            std::string said;
            if (engine_capture(host, std::move(argv), "", 10'000, stop, &diff, &err, nullptr, &why)) {
                const std::vector<SecretHit> hits = secret_scan_diff(diff);
                if (!hits.empty())
                    said = hits[0].rule + " in " + hits[0].path + ":" + std::to_string(hits[0].line) + " (" + hits[0].shown + ")" +
                           (hits.size() > 1 ? " and " + std::to_string(hits.size() - 1) + " more" : std::string());
            }
            return [ui, then = std::move(then), said = std::move(said)](App&) {
                if (ui.lock()) then(said);
            };
        });
        return true;
    }
    bool open_path(const std::string& path) override { return app.open_path(path.c_str()); }
    u64 front_doc(bool* read_only) override {
        *read_only = app.pane_->doc->read_only || app.pane_->doc->rebase;  // (a rebase's to-do, typed in, is nobody's project either)
        return app.pane_->doc->id;
    }
    // (With other folders in the session: the one the file in front is in,
    // else the one it was last; a tab of no file's keeps it.)
    std::string folder() override {
        const std::string* root = app.panel_root();
        if (!root) return {};
        if (!app.panel_has_extras()) return *root;
        const Doc& d = *app.pane_->doc;
        if (!d.ed.path.empty() && d.title.empty()) {
            const std::string full = full_path(d.ed.path);
            if (!last_file.empty() && full == last_file) return last_top.empty() ? *root : last_top;
            last_file = full;
            if (std::string top = app.panel_extras_top(full); !top.empty()) last_top = std::move(top);
        }
        if (last_top.empty() || app.panel_extras_top(last_top) != last_top) last_top = *root;
        return last_top;
    }
    std::string last_file, last_top;
    std::string default_workdir() override { return app.default_workdir(); }
    void init_repo(const std::string& dir) override { app.builds().build_command(dir, "git init -q", "git init"); }
    void set_workdir(const std::string& dir) override { app.panel_set_workdir(dir); }
    void show_git() override { app.panel_show_git(); }
    void worktree_open(const std::string& tree, const std::string& root) override { app.worktree_open(tree, root); }
    void open_view(std::vector<std::string> args, const std::string& title, u8 kind, const std::string& path, u32 goto_line) override {
        app.git_open_view(std::move(args), title, kind, path, goto_line);
    }
    void merge_open(const std::string& full) override { app.git_merge_open(full); }
    void choose_item(const std::string& title, std::vector<std::string> items, std::function<void(int)> chose) override { app.find_choose_item(title, std::move(items), std::move(chose)); }
    void rebase_open(const std::string& base) override { app.git_rebase_open(base); }
    std::string branch_pr(const std::string& root, const std::string& branch) override { return app.prs().branch_state(root, branch); }
    void view_toggle() override { app.git_view_toggle(); }
    void stage_here(bool stage) override { app.git_stage_here(stage); }
    void bisect_pick() override { app.git_bisect_pick(); }
    void blame_toggle() override {
        app.pane_->doc->blame_on = !app.pane_->doc->blame_on;
        app.pane_->cache_rev = ~0ull;
    }

    // Blame of the cursor's line, as cells.
    std::vector<u32> note_cells;
    GridNote blame_note;
    u64 note_key = 0;

    // What a click on a change's mark in the gutter offers: its actions in
    // a small box beside it.
    struct Offer {
        bool open = false;
        u64 doc = 0;
        GitHunk hunk;
        u32 items[4] = {};
        u32 count = 0, sel = 0;
        int x = 0, y = 0;  // where it goes, in pixels
        TextBox box;
        u64 drawn = ~0ull;
        SDL_Rect rect{};
    } offer;

    // A change's old text, in a box under its lines: what the last commit
    // had there (taken away) and what is there now (added), and the keys
    // that revert it, stage it and go on to the next.
    struct Before {
        bool open = false;
        u64 doc = 0, rev = 0;
        GitHunk hunk;
        TextBox box;
        std::vector<std::string> said;  // (its rows as text, for the tests)
        u64 drawn = ~0ull;
    } before;
};

void App::git_create() {
    gitui_ = std::make_shared<GitUi>(*this);
    // (Git in a folder not trusted runs none of what its own .git/config and hooks name: git.hpp.)
    git_trust_check([](const std::string& root) { return folder_held_back(root); });
}

// The top of the repository being worked in (empty: none).
std::string App::git_root() const { return gitui_ && gitui_->m().status.repo ? gitui_->m().status.root : std::string(); }
std::string App::git_origin() const { return gitui_ && gitui_->m().status.repo ? gitui_->m().status.origin : std::string(); }
// The folder git looks at, a repository or not ("": none yet).
std::string App::git_folder() const { return gitui_ ? gitui_->m().dir : std::string(); }

// Whether saying yes loses something that cannot be had back (a change
// thrown away, a branch, a stash, a file written over, a program ended) or
// lets a folder's own code run: by the word on its button. Then Return is
// Cancel's, not yes's: Enter pressed by habit never does it.
bool App::confirm_destructive(std::string_view yes) {
    for (const std::string_view w : {"Discard", "Delete", "Drop", "Remove", "Write over", "Overwrite", "Reset", "Force", "Trust", "Quit", "Close", "Stop", "Undo",
                                     "Throw", "Clear", "Run again", "Cancel it", "Rebase", "Amend"})
        if (yes.starts_with(w)) return true;
    return false;
}

// (enter_yes false: Return is `no`'s whatever the word, as for trusting a folder.)
bool App::confirm(const std::string& what, const char* yes, const char* no, bool enter_yes) {
    const bool careful = !enter_yes || confirm_destructive(yes);
    const SDL_MessageBoxButtonData buttons[] = {
        {careful ? 0u : SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, yes},
        {careful ? SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT : SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, no},
    };
    SDL_MessageBoxData box{};
    box.flags = SDL_MESSAGEBOX_WARNING;
    box.window = win_;
    box.title = "blit";
    box.message = what.c_str();
    box.numbuttons = 2;
    box.buttons = buttons;
    int hit = 0;
#if BLIT_DEV
    if (!win_) return asked_ = what, asked_default_ = careful ? no : yes, true;  // scripted runs have nobody to ask (the tests read what was asked, and what Return would do)
#endif
    SDL_ShowMessageBox(&box, &hit);
    return hit == 1;
}

// ---------------------------------------------------------------- talking to git

// Takes in what git has finished.
void App::sync_git() {
    GitUi& g = *gitui_;
    git_colours_take();
    // A frame is drawn only for news that shows: an answer that changes
    // nothing on screen (a status while the Git tab is shut, changed lines
    // that are the ones already marked) costs no frame.
    bool shows = false;
    for (Git::Result& r : git_->poll()) {
        switch (r.kind) {
            case Git::kStatus: {
                if (!r.ok) {
                    g.panel.take_status(r);
                    break;
                }
                const bool was_merging = g.m().status.merging || g.m().status.picking || g.m().status.rebasing;
                const bool moved = g.panel.take_status(r);
                workset().status();  // (another branch checked out: its working set back)
                script_git_status(g.m().status.root, g.m().status.branch);  // (the scripts' GitStatus handlers: blit.git.on)
                shows |= panel_px() > 0;
                // (A merge committed or aborted: its merge tabs, unless they
                // have edits not saved, say so rather than show what was.)
                if (was_merging && !g.m().status.merging && !g.m().status.picking && !g.m().status.rebasing)
                    for (const std::unique_ptr<Pane>& p : panes_)
                        for (const std::shared_ptr<Doc>& d : p->docs)
                            if (d->merge && !d->ed.modified()) {
                                d->merge.reset();
                                d->measurer = {};
                                d->marks.reset();
                                d->read_only = true;
                                d->ed.open_bytes({}, "The merge is over (committed or aborted): nothing is left to resolve here.\n");
                                d->ed.mark_saved();
                                if (const size_t at = d->title.rfind(" (merge)"); at != std::string::npos) d->title = d->title.substr(0, at) + " (merge done)";
                                p->cache_rev = ~0ull;
                            }
                if (moved)  // another commit to compare with: ask again
                    for (const std::unique_ptr<Pane>& p : panes_)
                        for (const std::shared_ptr<Doc>& d : p->docs) d->hunks_asked = d->hunks_rev = d->blame_asked = d->blame_rev = ~0ull;
                // What is staged and what is not may be other than it was:
                // the diff tabs of files are read again (and change only if
                // their text does).
                // (And so are a diff of the files against a commit, "All
                // changes": a stash or a commit changes what it shows. A
                // commit's or a range's own is what it was.)
                const auto of_files = [](const GitView& v) {
                    if (v.args.empty() || v.args[0] != "diff") return false;
                    for (const std::string& a : v.args)
                        if (a == "--cached" || a == "--staged" || a.find("..") != std::string::npos) return false;
                    return true;
                };
                for (const std::unique_ptr<Pane>& p : panes_)
                    for (const std::shared_ptr<Doc>& d : p->docs)
                        if (d->gitview && (d->gitview->kind != kViewOther || of_files(*d->gitview)) && !d->gitview->asked) git_view_ask(*d, false);
                break;
            }
            case Git::kAction: {
                // (A commit its pre-commit hook stopped: what the hook said, in a
                // tab, and the files it was of kept, to stage its fixes again.)
                if (!r.ok && r.label == "Commit") {
                    const GitStatus& st = g.m().status;
                    const bool any_staged = std::ranges::any_of(st.entries, [](const GitEntry& e) { return e.staged(); });
                    std::vector<std::string> files;
                    for (const GitEntry& e : st.entries)
                        if (any_staged ? e.staged() : e.unstaged() && e.index != '?') files.push_back(e.path);
                    py_tools().git_hook_failed(r.text, files, st.root);
                }
                if (!r.ok) g.m().switching_ns = 0;  // (a change of branch that did not happen: the next one seen is not taken for it)
                if (const std::string tree = g.panel.take_action(r); !tree.empty()) worktree_open(tree, std::string(g.m().status.root));
                shows = true;
                reload_changed();  // a pull, a merge, a change of branch: files may be other files now
                for (const std::unique_ptr<Pane>& p : panes_)
                    for (const std::shared_ptr<Doc>& d : p->docs) d->hunks_asked = d->hunks_rev = d->blame_asked = d->blame_rev = ~0ull;
                break;
            }
            case Git::kHunks: {
                Doc* d = find_doc(r.doc);
                if (!d) break;
                // (Asked again since it was asked, as another commit is
                // checked out or the file was read again: this answer may
                // be against what was, and the one asked for comes.)
                if (d->hunks_asked == ~0ull) break;
                d->hunks_rev = r.revision;
                d->hunks_base = std::move(r.base);
                if (r.hunks != d->hunks) {
                    d->hunks = std::move(r.hunks);
                    ++d->hunks_gen;
                    shows = true;
                }
                break;
            }
            case Git::kBlame: {
                Doc* d = find_doc(r.doc);
                if (!d) break;
                if (d->blame_asked == ~0ull) break;  // (so too)
                d->blame_rev = r.revision;
                if (!r.ok && !d->blame_at.empty()) notify("git blame: " + gitui::first_line(r.text), 1);
                d->blame = r.ok ? std::move(r.blame) : nullptr;
                ++d->blame_gen;
                shows |= blame_shown(*d);
                if (d->blame_then != ~0ull && r.revision == d->ed.revision()) git_blame_then(*d);
                break;
            }
            case Git::kText: {
                if (const auto it = git_asks_.find(r.doc); it != git_asks_.end()) {  // (asked by git_ask: for the code that asked)
                    auto then = std::move(it->second);
                    git_asks_.erase(it);
                    then(r.ok, std::move(r.text));
                    shows = true;
                    break;
                }
                Pane* where = nullptr;
                Doc* d = find_doc(r.doc, &where);
                if (const auto it = pic_diffs_.find(r.doc); it != pic_diffs_.end()) {  // a picture's version, for its diff tab (git_picture_view)
                    PicDiff& p = it->second;
                    std::string err;
                    const std::string& file = p.got++ == 0 ? p.a : p.b;
                    if (d && d->image && (!r.ok || !fs_write(file, r.text, &err))) {
                        ImageTabs::compare_failed(*d->image, r.ok ? err : "git show: " + r.text);
                        pic_diffs_.erase(it);
                    } else if (!d || !d->image) {
                        pic_diffs_.erase(it);
                    } else if (--p.waiting == 0) {
                        ImageTabs::compare(*d->image, p.a, p.b, p.name_a, p.name_b);
                        pic_diffs_.erase(it);
                    }
                    dirty_ = true;
                    break;
                }
                if (hexdiffs().git_waiting(r.doc)) {  // a binary file's version, for its hex diff (apphexdiff.cpp)
                    hexdiffs().git_text(r.doc, r.ok, std::move(r.text));
                    dirty_ = true;
                    break;
                }
                if (!d) break;
                if (d->rebase) {  // the commits to rebase: hash, whole hash, parents, subject, body, each record ending in \x1e
                    RebaseView& rv = *d->rebase;
                    rv.asked = false;
                    rv.items.clear();
                    u32 merges = 0;
                    std::string_view text = r.text;
                    while (r.ok && !text.empty()) {
                        const size_t end = text.find('\x1e');
                        std::string_view rec = text.substr(0, end);
                        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
                        while (!rec.empty() && (rec.front() == '\n' || rec.front() == '\r')) rec.remove_prefix(1);
                        RebaseView::Item it;
                        std::string parents;
                        std::string* const fields[] = {&it.hash, &it.full, &parents, &it.subject, &it.body};
                        for (std::string* f : fields) {
                            const size_t sep = rec.find('\x1f');
                            *f = rec.substr(0, sep);
                            rec = sep == std::string_view::npos ? std::string_view{} : rec.substr(sep + 1);
                        }
                        while (!it.body.empty() && (it.body.back() == '\n' || it.body.back() == ' ')) it.body.pop_back();
                        if (parents.find(' ') != std::string::npos) ++merges;  // (a merge: git rebase -i leaves it out, its commits picked one by one)
                        else if (!it.full.empty()) rv.items.push_back(std::move(it));
                    }
                    // (What is lost, said before it is: a merge's own resolution of its conflicts.)
                    if (r.ok && merges)
                        notify(std::to_string(merges) + (merges == 1 ? " merge commit" : " merge commits") + " since " + rv.base +
                                   ": this rebase flattens " + (merges == 1 ? "it" : "them") + " into the commits listed, and their conflicts' resolutions are lost (git rebase --rebase-merges keeps them)",
                               1);
                    if (!r.ok || rv.items.empty()) {
                        d->rebase.reset();
                        d->measurer = {};
                        d->ed.open_bytes({}, r.ok ? std::string("Nothing to rebase onto ") + rv.base + "\n" : "git: " + r.text + "\n");
                        d->ed.mark_saved();
                        where->cache_rev = ~0ull;
                    } else {
                        d->ed.move_to(0, false);
                        git_rebase_lay(*d);
                    }
                    shows = true;
                    break;
                }
                if (!d->blame_at.empty()) {  // a blame tab's text: the file as its commit has it, coloured as the file is
                    d->measurer = {};
                    d->ed.open_bytes({}, r.ok ? r.text : "git: " + r.text + "\n");
                    d->ed.mark_saved();
                    d->blame_loaded = r.ok;
                    const u64 line = std::min<u64>(d->goto_line == ~0ull ? 0 : d->goto_line, d->ed.buf.line_count() - 1);
                    d->goto_line = ~0ull;
                    d->ed.move_to(d->ed.buf.line_start(line), false);
                    if (r.ok) {
                        const std::string first = r.text.substr(0, std::min<size_t>(r.text.find('\n'), 128));
                        const std::string lang = Syntax::language_for(d->blame_rel, first, cfg_.grammars);
                        if (!lang.empty()) set_language(*d, lang);
                    }
                    where->cache_rev = ~0ull;
                    if (where->doc == d) {
                        Pane* const keep = pane_;
                        pane_ = where;
                        scroll_to_cursor();
                        pane_ = keep;
                    }
                    shows = true;
                    break;
                }
                d->ed.insert(r.ok ? r.text : "git: " + r.text + "\n");
                d->ed.move_to(0, false);
                d->ed.mark_saved();
                where->cache_rev = ~0ull;
                shows = true;
                break;
            }
            case Git::kMerge: {
                Pane* where = nullptr;
                Doc* d = find_doc(r.doc, &where);
                if (!d || !d->merge) break;
                d->merge->asked = false;
                if (!r.ok || !r.merge) {
                    d->measurer = {};
                    d->ed.open_bytes({}, "git: " + r.text + "\n");
                    d->ed.mark_saved();
                    where->cache_rev = ~0ull;
                    shows = true;
                    break;
                }
                d->merge->m = std::move(r.merge);
                // (The cursor to the first conflict.)
                i64 first = -1;
                for (size_t k = 0; k < d->merge->m->chunks.size() && first < 0; ++k)
                    if (d->merge->m->chunks[k].kind == GitMerge::Chunk::kConflict) first = static_cast<i64>(k);
                git_merge_lay(*d, first);
                shows = true;
                break;
            }
            case Git::kView: {
                Pane* where = nullptr;
                Doc* d = find_doc(r.doc, &where);
                if (!d || !d->gitview) break;
                git_view_set(*where, *d, r);
                shows = true;
                break;
            }
            default: break;
        }
    }
    shows |= g.panel.take_busy(git_->busy());
    ++git_gen_;
    git_rows();
    dirty_ = dirty_ || shows;
}

// Once a frame for each document on show: asks for its changed lines when
// the text is not the one they were worked out for, and for its blame a
// little after the text last changed. One question at a time per document;
// the next goes out when the answer is in.
const GitStatus* App::git_status_known() const {
    if (!cfg_.git || !gitui_ || !gitui_->m().status.repo) return nullptr;
    return &gitui_->m().status;
}

const std::vector<GitCommit>* App::git_log_known() const {
    if (!cfg_.git || !gitui_ || !gitui_->m().status.repo) return nullptr;
    return &gitui_->m().log;
}

const std::vector<GitBranch>* App::git_branches_known() const {
    if (!cfg_.git || !gitui_ || !gitui_->m().status.repo) return nullptr;
    return &gitui_->m().branches;
}

const std::vector<GitStash>* App::git_stashes_known() const {
    if (!cfg_.git || !gitui_ || !gitui_->m().status.repo) return nullptr;
    return &gitui_->m().stashes;
}

// A command that changes the repository, run as the Git tab's are: the tab
// says it is busy, then how it went, and the status is read again.
void App::git_act(std::vector<std::string> args, const std::string& label, std::string input) {
    GitUi& g = *gitui_;
    if (!args.empty() && (args[0] == "checkout" || args[0] == "switch")) git_switch_mark();  // (its working set back without asking)
    g.m().busy = label;
    g.m().note.clear();
    git_->run(std::move(args), label, std::move(input));
    ++git_gen_;
    dirty_ = true;
}

// What a git command prints, for the main thread to do something with
// (not shown in a tab): `then` is called with it once it has come
// (sync_git), with whether git succeeded (else the text is what it said).
void App::git_ask(std::vector<std::string> args, const std::string& label, std::function<void(bool ok, std::string text)> then) {
    const u64 id = (1ull << 62) + ++git_asked_;  // (above any document's number)
    git_asks_[id] = std::move(then);
    git_->text(id, std::move(args), label);
}

void App::git_switch_mark() {
    if (gitui_) gitui_->m().switching_ns = now_ns();
}

bool App::git_switched_here() {
    if (!gitui_) return false;
    u64& at = gitui_->m().switching_ns;
    const bool ours = at && now_ns() - at < 120'000'000'000ull;
    at = 0;
    return ours;
}

std::string App::git_forge() const {
    const GitStatus* st = git_status_known();
    const std::string url = st ? st->origin : std::string();
    if (const std::string host = forge_host(url); !host.empty())
        for (const auto& [h, forge] : cfg_.git_forges)
            if (h == host) return forge;
    if (cfg_.git_forge != "auto") return cfg_.git_forge;
    return forge_of(url);
}

GitSummary App::git_summary() const {
    GitSummary s;
    if (!cfg_.git || !gitui_) return s;
    const GitStatus& st = gitui_->m().status;
    s.repo = st.repo;
    s.missing = st.missing;
    s.merging = st.merging;
    s.root = st.root;
    s.branch = st.branch;
    s.head = st.head;
    s.ahead = st.ahead;
    s.behind = st.behind;
    s.changed = st.entries.size();
    for (const GitEntry& e : st.entries) s.untracked += e.index == '?';
    return s;
}

void App::git_want(Doc& d) {
    const GitUi& g = *gitui_;
    if (d.gitview) return git_view_want(d);
    if (d.rebase) {  // (its colours made again for its text as it is now)
        if (!d.rebase->items.empty() && !d.rebase->asked && d.rebase->coloured != d.ed.revision()) git_rebase_colour(d);
        return;
    }
    if (d.merge) {  // (laid out again for another width: its own split's, focused or not, as a side panel opens beside it)
        Pane* where = nullptr;
        find_doc(d.id, &where);
        const Pane& at = where ? *where : *pane_;
        if (d.merge->m && at.doc == &d && text_cols(at, pane_font(at).cell_w(), minimap_px(at)) != d.merge->cols) git_merge_lay(d, -1);
        return;
    }
    if (!d.blame_at.empty()) {  // a blame tab: its commit's version blamed, once it has come
        const u64 rev = d.ed.revision();
        if (cfg_.git && g.m().status.repo && d.blame_loaded && d.blame_asked != rev && d.blame_asked == d.blame_rev) {
            d.git = git_.get();
            d.blame_asked = rev;
            git_->set_blame_ignore_revs(cfg_.git_blame_ignore_revs);
            git_->blame_at(d.id, rev, d.blame_at, d.blame_rel);
        }
        return;
    }
    if (!cfg_.git || !g.m().status.repo || d.ed.path.empty() || d.read_only || d.ed.buf.size() > kGitMaxBytes) return;
    const u64 rev = d.ed.revision();
    const u64 now = now_ns();
    if (d.seen_rev != rev) {
        d.seen_rev = rev;
        d.changed_ns = now;
    }
    if ((cfg_.line_numbers || cfg_.status_bar) && d.hunks_asked != rev && d.hunks_asked == d.hunks_rev) {
        std::vector<Piece> pieces;
        d.ed.buf.snapshot(&pieces);
        d.git = git_.get();
        d.hunks_asked = rev;
        git_->hunks(d.id, rev, full_path(d.ed.path), std::move(pieces), d.encoding);
    }
    if ((blame_shown(d) || (lab_inspector_on() && &d == pane_->doc)) && d.blame_asked != rev && d.blame_asked == d.blame_rev) {  // (git is not asked until blame is turned on, or the Inspector shows who changed a line last)
        if (now - d.changed_ns < kBlameAfterNs) {  // still typing: come back to it
            const u64 due = d.changed_ns + kBlameAfterNs;
            if (!git_due_ns_ || due < git_due_ns_) git_due_ns_ = due;
            return;
        }
        std::vector<Piece> pieces;
        d.ed.buf.snapshot(&pieces);
        d.git = git_.get();
        d.blame_asked = rev;
        git_->set_blame_ignore_revs(cfg_.git_blame_ignore_revs);
        git_->blame(d.id, rev, full_path(d.ed.path), std::move(pieces), d.encoding);
    }
}

// How long the idle loop may sleep before git_tick() has something to do.
int App::git_wait_ms() const {
    if (!git_due_ns_) return -1;
    const u64 now = now_ns();
    return now >= git_due_ns_ ? 0 : static_cast<int>((git_due_ns_ - now) / 1'000'000) + 1;
}

void App::git_tick() {
    if (git_due_ns_ && now_ns() >= git_due_ns_) {
        git_due_ns_ = 0;
        dirty_ = true;  // the next frame asks (see git_want)
    }
}

// Files that changed on disk under an open tab (git checked out another
// branch, pulled, merged; or another program wrote them) are read again,
// unless the tab has changes of its own that reading would lose.
void App::reload_changed() {
    for (const std::unique_ptr<Pane>& p : panes_) {
        for (const std::shared_ptr<Doc>& d : p->docs) {
            if (d->ed.path.empty() || d->read_only) continue;
            if (is_remote(d->ed.path)) {  // (another machine's: looked at on a thread, read again there if it changed)
                remote().load(*d, true);
                continue;
            }
            const i64 stamp = stamp_of(d->ed.path);
            if (!stamp && d->disk_stamp && !d->gone) {  // (moved or deleted by another program: the tab says so, and what was said of the file goes)
                d->gone = true;
                d->disk_stamp = 0;
                hdl().file_gone(d->ed.path);
                const size_t slash = d->ed.path.rfind('/');
                notify(d->ed.path.substr(slash + 1) + " is no longer on disk: its tab keeps the text, and saving writes it back", 1);
                continue;
            }
            if (!stamp || stamp == d->disk_stamp) continue;
            d->disk_stamp = stamp;
            d->gone = false;
            if (d->ed.modified()) {  // (left alone, but not without a word: saving it asks first)
                disk_changed_under(*d);
                continue;
            }
            reread(*p, *d, nullptr);
            project_files_check(d->ed.path);  // (a task file, the run configurations, a build file: read again, as saving them here would)
        }
    }
    picture_recheck();  // (and pictures, for their tabs and the Markdown preview)
    pdfs().recheck();      // (and PDFs)
    wave_recheck();     // (and dumps: a rerun, or a simulation still writing one)
    watch_files();      // (one replaced by another program's save: the new file watched)
    pick_theme();
    dirty_ = true;
}

void App::reread_written(const std::string& path, const std::string& text) {
    Pane* where = nullptr;
    size_t have = 0;
    if (!find_open(full_path(path), &where, &have) || !where || have >= where->docs.size()) return;
    Doc& d = *where->docs[have];
    if (d.ed.modified()) return;
    reread(*where, d, &text);
    d.disk_stamp = stamp_of(d.ed.path);
}

namespace {

// The lines of `now` that differ from the editor's text put in their place,
// as one step that undo takes back, the text then marked saved: its undo
// history, marks, folds and carets kept, and the cursor on the same text
// (Vim's 'undoreload'). False, with nothing done, where the lines cannot be
// lined up to make `now` exactly (a last line that lost its line break).
bool reread_lines(Editor& ed, std::string_view now) {
    const std::string was = ed.buf.text(0, ed.buf.size());
    const std::vector<GitHunk> hunks = diff_lines(line_hashes(was), line_hashes(now));
    auto starts = [](std::string_view t) {
        std::vector<u64> s{0};
        for (size_t i = 0; i < t.size(); ++i)
            if (t[i] == '\n') s.push_back(i + 1);
        return s;
    };
    const std::vector<u64> a = starts(was), b = starts(now);
    auto at = [](const std::vector<u64>& s, u64 size, i64 l) { return l >= 0 && static_cast<size_t>(l) < s.size() ? s[static_cast<size_t>(l)] : size; };
    struct Cut {
        u64 a0, a1, b0, b1;
        i64 line_a0, line_b0, line_b1;  // (the lines they start and end on)
    };
    std::vector<Cut> cuts;
    i64 shift = 0;  // (a line of `now`, less this, is that line of the editor's)
    for (const GitHunk& h : hunks) {
        const i64 b0 = h.line, b1 = b0 + h.count, a0 = b0 - shift, a1 = a0 + h.removed;
        cuts.push_back({at(a, was.size(), a0), at(a, was.size(), a1), at(b, now.size(), b0), at(b, now.size(), b1), a0, b0, b1});
        shift += static_cast<i64>(h.count) - static_cast<i64>(h.removed);
    }
    std::string made;
    u64 from = 0;
    for (const Cut& c : cuts) {
        if (c.a0 < from || c.a1 < c.a0 || c.b1 < c.b0) return false;
        made.append(was, from, c.a0 - from);
        made.append(now.substr(c.b0, c.b1 - c.b0));
        from = c.a1;
    }
    if (from > was.size()) return false;
    made.append(was, from);
    if (made != now) return false;
    // (The cursor stays by its text: after lines put in before it, or at
    // its line's start. One in lines that changed stays on the same line
    // of them, and column, as a whole read keeps it; on the last line of an
    // empty file, or past a last line break, it stays where the new lines
    // start. Each replace below would leave it at the end of what it put
    // in, as typing does.)
    const u64 cur = ed.cursor();
    i64 cur_line = -1, delta = 0;
    u32 cur_col = 0;
    for (const Cut& c : cuts) {
        if ((cur >= c.a0 && cur < c.a1) || (c.a0 == c.a1 && cur == c.a0 && cur == was.size())) {
            const i64 line = static_cast<i64>(ed.buf.line_of(cur));
            cur_col = ed.col_between(ed.buf.line_start(static_cast<u64>(line)), cur);
            cur_line = c.line_b1 > c.line_b0 ? std::min(c.line_b0 + (line - c.line_a0), c.line_b1 - 1) : c.line_b0;
            break;
        }
        if (c.a1 > cur) break;
        delta += static_cast<i64>(c.b1 - c.b0) - static_cast<i64>(c.a1 - c.a0);
    }
    ed.begin_group();
    for (size_t k = cuts.size(); k-- > 0;) ed.replace(cuts[k].a0, cuts[k].a1, now.substr(cuts[k].b0, cuts[k].b1 - cuts[k].b0));
    ed.end_group();
    ed.mark_saved();
    if (cur_line >= 0) ed.move_to(ed.off_at(std::min(static_cast<u64>(cur_line), ed.buf.line_count() - 1), cur_col), false);
    else ed.move_to(std::min(static_cast<u64>(static_cast<i64>(cur) + delta), ed.buf.size()), false);
    return true;
}

}  // namespace

// Reads a file again (or takes these bytes for it), keeping the cursor's
// line and the view. A plain UTF-8 file of up to 8 MB keeps more: only its
// lines that changed are put in their place, as one step that undo takes
// back (reread_lines), so its undo history, marks, folds and carets
// outlive another program's change (a formatter's, git checkout's, an
// agent's), and the language server and the syntax hear of the lines that
// changed, as they would of typing.
void App::reread(Pane& p, Doc& d, const std::string* bytes) {
    constexpr u64 kInPlaceMost = 8u << 20;
    if (!d.nb && !d.mlx && d.encoding == 0 && !d.binary && !d.loading && d.ed.buf.size() <= kInPlaceMost && (bytes || !is_remote(d.ed.path))) {
        std::string read;
        const std::string* now = bytes;
        if (!now && fs_read(d.ed.path, &read, kInPlaceMost + 1) && read.size() <= kInPlaceMost) now = &read;
        if (now && now->size() <= kInPlaceMost && encoding_guess(std::string_view(*now).substr(0, 64u << 10), now->size() <= (64u << 10)) == Encoding::kUtf8 &&
            reread_lines(d.ed, *now)) {
            git_->forget(d.id);
            d.disk_moved = false;  // (what is on disk is what it has now)
            d.hunks_asked = d.hunks_rev = d.blame_asked = d.blame_rev = d.widest_rev = d.indent_rev = ~0ull;
            d.blame.reset();
            ++d.blame_gen;
            p.cache_rev = ~0ull;
            dirty_ = true;
            return;
        }
    }
    Pane* const focused = pane_;
    Doc* const front = p.doc;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    const u32 col = d.ed.col_between(d.ed.buf.line_start(line), d.ed.cursor());
    pane_ = &p;
    p.doc = &d;
    if (lsp_doc_ == &d) {
        stop_lsp(true);
        lsp_pending_ = true;
    }
    stop_syntax();
    git_->forget(d.id);
    remote().forget(d.id);
    d.measurer = {};
    d.disk_moved = false;  // (what is on disk is what it has now)
    std::string err;
    bool read = true;
    if (bytes) d.ed.open_bytes(d.ed.path, *bytes);
    else read = d.ed.open(d.ed.path.c_str(), &err);
    if (read && !bytes && !d.nb && !d.mlx) d.encoding = 0, encodings().detect(d);  // (its encoding, as its bytes are now)
    if (read && d.nb && !NotebookFeature::script(d)) notebooks().load(d);  // (a notebook: the script of its cells again)
    if (read && d.mlx) matlab().mlx_load(d);  // (a live script: its script again)
    if (read) {
        const u64 last = d.ed.buf.line_count() - 1;
        d.ed.move_to(d.ed.off_at(std::min(line, last), col), false);
    }
    start_syntax(static_cast<u64>(std::max(0.0, &d == front ? p.target_y : d.scroll_y)) / static_cast<u64>(text_ch()));
    d.hunks_asked = d.hunks_rev = d.blame_asked = d.blame_rev = d.widest_rev = d.indent_rev = ~0ull;
    d.blame.reset();
    ++d.blame_gen;
    p.cache_rev = ~0ull;
    p.doc = front;
    pane_ = focused;
    dirty_ = true;
}

// A new tab holding what a git command prints (a commit, a stash). The
// text arrives in a moment, see sync_git().
void App::git_open_text(std::vector<std::string> args, const std::string& title) { git_open_view(std::move(args), title, kViewOther, {}); }

// ---------------------------------------------------------------- diff tabs

// A tab for a diff (or a commit, or a stash). One already open for the
// same is shown instead, and read again. `goto_line`: when it comes, the
// cursor goes to the hunk with that line of the file in it.
void App::git_open_view(std::vector<std::string> args, const std::string& title, u8 kind, const std::string& path, u32 goto_line) {
    GitUi& g = *gitui_;
    if (git_picture_view(args, title, kind, path)) return;
    if (hexdiffs().git_view(args, title, kind, path, g.m().status.root)) return;  // (a binary file's: a hex diff, apphexdiff.cpp)
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i) {
            Doc& d = *p->docs[i];
            if (!d.gitview || d.gitview->args != args) continue;
            focus_pane(p.get());
            tab_show(i);
            panel_focus(false);
            d.gitview->goto_line = goto_line;
            git_view_ask(d, false);
            return;
        }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = title;
    if (std::string host, there; split_remote(g.m().dir, &host, &there))  // (a repository on another machine: which, "notes.txt (changes, box)")
        d->title = title.ends_with(')') ? title.substr(0, title.size() - 1) + ", " + host + ")" : title + " (" + host + ")";
    d->read_only = true;
    d->gitview = std::make_shared<GitView>();
    GitView& v = *d->gitview;
    v.kind = kind;
    v.path = path;
    v.args = std::move(args);
    v.two = g.m().two_columns;
    v.goto_line = goto_line;
    tab_show(pane_->tab + 1);
    panel_focus(false);
    git_view_ask(*d, false);
}

bool App::git_picture_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& rel) {
    if (rel.empty() || args.empty() || args[0] != "diff" || !(ImageTabs::is_picture_path(rel) || texture_path(rel))) return false;
    // Which two: the index's and the file (changes), HEAD's and the
    // index's (staged), or a commit's and the file ("against": the
    // revision before the "--"; not a range).
    std::string old_rev;
    if (kind == kViewStaged) {
        old_rev = "HEAD";
    } else if (kind == kViewOther) {
        const auto dd = std::ranges::find(args, std::string("--"));
        if (dd == args.begin() || dd == args.end() || (dd - 1)->starts_with("-") || (dd - 1)->find("..") != std::string::npos) return false;
        old_rev = *(dd - 1);
    }
    // (Shown again where it is open.)
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->image && ImageTabs::is_data(*p->docs[i]->image) && p->docs[i]->title == title && !pic_diffs_.contains(p->docs[i]->id)) {
                focus_pane(p.get());
                tab_show(i);
                panel_focus(false);
                return true;
            }
    GitUi& g = *gitui_;
    const std::string root = g.m().status.root;
    Doc* d = add_doc(pane_->tab + 1);
    d->title = title;
    d->read_only = true;
    d->image = picture_compare_view({}, {}, {}, {});
    std::string dir = cache_dir() + "/git-pictures", err;
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    const std::string ext = rel.substr(rel.find_last_of('.'));
    PicDiff& p = pic_diffs_[d->id];
    p.a = dir + "/" + std::to_string(::getpid()) + "-" + std::to_string(d->id) + "-a" + ext;
    p.name_a = old_rev.empty() ? "index" : old_rev.size() == 40 ? old_rev.substr(0, 10) : old_rev;
    git_->text(d->id, {"show", old_rev + ":" + rel}, {});
    ++p.waiting;
    if (kind == kViewStaged) {
        p.b = dir + "/" + std::to_string(::getpid()) + "-" + std::to_string(d->id) + "-b" + ext;
        p.name_b = "staged";
        git_->text(d->id, {"show", ":" + rel}, {});
        ++p.waiting;
    } else {
        p.b = root + "/" + rel;
        p.name_b = "now";
    }
    tab_show(pane_->tab + 1);
    panel_focus(false);
    dirty_ = true;
    return true;
}

// Asks for a diff tab's text: from git (again), or with `again` the diff it
// has laid out once more (in one column or two, or for another width).
void App::git_view_ask(Doc& d, bool again) {
    GitView& v = *d.gitview;
    Pane* where = nullptr;
    find_doc(d.id, &where);
    v.asked = true;
    const Pane& at = where ? *where : *pane_;
    const u32 cols = v.two ? text_cols(at, pane_font(at).cell_w(), minimap_px(at)) : 0;
    git_->view(d.id, v.args, again ? v.source : nullptr, cols, d.ed.tab_width);
}

void App::git_colour_code(Doc& d, std::vector<GitCode> codes, std::vector<GitCodeRun> runs, bool all, const std::string& path) {
    d.code_styles.clear();
    d.line_signs.clear();
    if (!cfg_.syntax || runs.empty() || !d.marks) return;
    size_t bytes = 0;
    for (const GitCode& c : codes) bytes += c.text.size();
    if (bytes > (8u << 20) || d.ed.buf.size() > (16u << 20)) return;  // (too much to colour at once)
    auto job = std::make_shared<CodeColours>();
    job->doc = d.id;
    job->rev = d.ed.revision();
    // (The marks as laid out, a style a byte, for the code's to go over.)
    std::vector<u8> base(d.ed.buf.size(), 0);
    for (size_t i = 0; i < d.marks->size(); ++i) {
        const u64 from = d.marks->at(i), to = i + 1 < d.marks->size() ? d.marks->at(i + 1) : base.size();
        std::fill(base.begin() + static_cast<i64>(std::min<u64>(from, base.size())), base.begin() + static_cast<i64>(std::min<u64>(to, base.size())), d.marks->style[i]);
    }
    SyntaxOptions so;
    so.parser_dirs = cfg_.parser_dirs;
    so.query_dirs = cfg_.query_dirs;
    so.parsers = grammar_parsers(grammar_list(cfg_.grammars));
    so.max_bytes = static_cast<u64>(cfg_.syntax_max_mb * 1048576.0f);
    std::vector<GrammarSource> own = cfg_.grammars;
    std::jthread t([job, codes = std::move(codes), runs = std::move(runs), base = std::move(base), so, own, all, path]() mutable {
        // Each code coloured as its file's language is; their styles' names
        // made one list (a tab's code may be of several languages).
        std::vector<std::vector<u8>> styles(codes.size());
        std::vector<std::vector<u8>> ids(codes.size());
        for (size_t c = 0; c < codes.size(); ++c) {
            const std::string& p = codes[c].path.empty() ? path : codes[c].path;
            const std::string_view first = std::string_view(codes[c].text).substr(0, codes[c].text.find('\n'));
            const std::string lang = Syntax::language_for(p, first, own);
            std::vector<std::string> names;
            if (lang.empty() || codes[c].text.empty() || !Syntax::highlight_text(lang, codes[c].text, so, &styles[c], &names)) continue;
            ids[c].assign(names.size(), 0);
            for (size_t k = 1; k < names.size(); ++k) {
                auto at = std::ranges::find(job->names, names[k]);
                if (at == job->names.end()) {
                    if (job->names.size() + 5 >= 256) continue;
                    job->names.push_back(names[k]);
                    at = job->names.end() - 1;
                }
                ids[c][k] = static_cast<u8>(5 + (at - job->names.begin()));
            }
        }
        for (const GitCodeRun& r : runs) {
            if (r.code >= codes.size() || ids[r.code].empty()) continue;
            const std::vector<u8>& st = styles[r.code];
            for (u32 k = 0; k < r.len && r.out + k < base.size() && r.at + k < st.size(); ++k) {
                u8& b = base[r.out + k];
                const u8 s = st[r.at + k] < ids[r.code].size() ? ids[r.code][st[r.at + k]] : 0;
                if (all) b = s, job->any |= s != 0;  // (every line of code: its colours, else plain)
                else if (b == 0 && s) b = s, job->any = true;  // (what did not change: its colours)
            }
        }
        for (u32 i = 0; i < base.size(); ++i)
            if (job->style.empty() || job->style.back() != base[i]) job->off.push_back(i), job->style.push_back(base[i]);
        job->done = true;
        post_wake(Wake::kGit);
    });
    gitui_->colouring.emplace_back(std::move(job), std::move(t));
}

bool App::gitui_colouring_idle() const {
    return std::ranges::all_of(gitui_->colouring, [](const auto& c) { return c.first->done.load(); });
}

bool App::gitui_scanning() const { return git_jobs_ > 0 || (gitui_ && gitui_->panel.scanning()); }

// The colours worked out for diff and merge tabs, taken by those whose
// text is still what they were worked out for.
void App::git_colours_take() {
    auto& list = gitui_->colouring;
    bool took = false;
    for (size_t i = 0; i < list.size();) {
        CodeColours& c = *list[i].first;
        if (!c.done) {
            ++i;
            continue;
        }
        Doc* d = find_doc(c.doc);
        if (d && d->marks && d->ed.revision() == c.rev && c.any) {
            auto h = std::make_unique<Highlights>();
            h->base = 0;
            h->end = d->ed.buf.size();
            h->off = std::move(c.off);
            h->style = std::move(c.style);
            h->seal();
            d->marks = std::move(h);
            d->code_styles = std::move(c.names);
            if (d->gitview && !d->gitview->two) {  // (one column: each line of code's bar, by its sign)
                const Buffer& b = d->ed.buf;
                d->line_signs.assign(b.line_count(), 0);
                const GitDiff* diff = d->gitview->diff.get();
                for (const GitDiff::Hunk& hk : diff ? diff->hunks : std::vector<GitDiff::Hunk>{})
                    for (u32 l = hk.first + 1; l < hk.last && l < b.line_count(); ++l) {
                        char ch = 0;
                        b.read(b.line_start(l), &ch, 1);
                        d->line_signs[l] = ch == '+' ? 1 : ch == '-' ? 2 : 0;
                    }
                ++d->hunks_gen;
            }
            took = true;
        }
        list.erase(list.begin() + static_cast<i64>(i));
    }
    if (!took) return;
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    pick_theme();
}

// A diff tab's text has come: it takes the place of what the tab showed (if
// it is another), with the cursor on the hunk it was on, or the one asked for.
void App::git_view_set(Pane& p, Doc& d, Git::Result& r) {
    GitView& v = *d.gitview;
    v.asked = false;
    if (!r.ok || !r.view) {
        if (v.source || d.ed.buf.size()) return;  // (it showed something: that stays)
        d.ed.insert("git: " + r.text + "\n");
        d.ed.move_to(0, false);
        d.ed.mark_saved();
        p.cache_rev = ~0ull;
        return;
    }
    GitDiffView& view = *r.view;
    const bool same = v.source && *v.source == *r.source && v.cols == view.cols && v.two == (view.cols > 0);
    const bool history = !v.args.empty() && v.args[0] == "log";  // (a history opens at its top: the newest commit's heading)
    if (!v.source && v.keep_hunk < 0 && !v.goto_line && !history) v.keep_hunk = 0;  // (opened: at the first hunk)
    if (same && !v.goto_line && v.keep_hunk < 0) return;  // (nothing to show that is not shown)
    // Where the cursor was: in which hunk, or on which line.
    const bool front = p.doc == &d && pane_ == &p;
    u64 row = d.ed.buf.line_of(d.ed.cursor());
    int hunk = v.keep_hunk >= 0 ? v.keep_hunk : v.hunk_at_row(row);
    v.keep_hunk = -1;
    if (!same) {
        if (front && cfg_.modal) {  // (Visual mode's ends are in the text that goes)
            vim_attach();
            if (vim_->visual()) {
                vim_->keys(d.ed, "<Esc>");
                vim_after(Vim::kHandled);
            }
        }
        d.measurer = {};  // (it may be reading the text that goes)
        d.ed.open_bytes({}, view.text);
        d.ed.mark_saved();
        auto h = std::make_unique<Highlights>();
        h->base = 0;
        h->end = view.text.size();
        v.plain_off = view.off;
        v.plain_style = view.style;
        h->off = std::move(view.off);
        h->style = std::move(view.style);
        h->seal();
        d.marks = std::move(h);
        d.widest_rev = d.indent_rev = ~0ull;
        v.source = r.source;
        v.diff = r.diff;
        v.left = std::move(view.left);
        v.right = std::move(view.right);
        v.cols = view.cols;
        v.two = view.cols > 0;
        v.note_key = 0;
        git_colour_code(d, std::move(view.codes), std::move(view.runs), !v.two, v.path);
    }
    const std::vector<GitDiff::Hunk>& hunks = v.diff->hunks;
    if (v.goto_line) {  // the hunk with that line of the file, or the first after it
        hunk = -1;
        for (size_t k = 0; k < hunks.size() && hunk < 0; ++k)
            if (hunks[k].new_start + hunks[k].new_count >= v.goto_line) hunk = static_cast<int>(k);
        if (hunk < 0 && !hunks.empty()) hunk = static_cast<int>(hunks.size()) - 1;
        v.goto_line = 0;
    }
    if (hunk >= 0 && !hunks.empty()) row = v.row_of(hunks[static_cast<size_t>(std::min<size_t>(static_cast<size_t>(hunk), hunks.size() - 1))].first);
    row = std::min<u64>(row, d.ed.buf.line_count() - 1);
    if (!same || d.ed.buf.line_of(d.ed.cursor()) != row) d.ed.move_to(d.ed.buf.line_start(row), false);
    p.cache_rev = ~0ull;
    if (p.doc == &d) {
        Pane* const keep = pane_;
        pane_ = &p;
        scroll_to_cursor();
        pane_ = keep;
    }
    pick_theme();
}

// Once a frame for a diff tab on show: two columns are laid out again when
// the split has become narrower than they are, or a good deal wider.
void App::git_view_want(Doc& d) {
    GitView& v = *d.gitview;
    if (!v.two || !v.source || v.asked) return;
    const u32 now = text_cols(*pane_, pane_font(*pane_).cell_w(), minimap_px(*pane_));
    if (now < v.cols || now > v.cols + 2) git_view_ask(d, true);
}

// A diff tab in two columns, or back in one; and the tabs opened from now on too.
void App::git_view_toggle() {
    Doc& d = *pane_->doc;
    if (!d.gitview) return;
    GitView& v = *d.gitview;
    v.two = !v.two;
    gitui_->m().two_columns = v.two;
    v.keep_hunk = v.hunk_at_row(d.ed.buf.line_of(d.ed.cursor()));
    if (v.source) git_view_ask(d, true);
    dirty_ = true;
}

// Stages (or unstages) what is chosen at the cursor. In a diff tab: the
// lines selected, or with none, the hunk the cursor is in, through a patch
// of them (git apply --cached). In a file: the run of changed lines the
// cursor is on, as the text is now.
void App::git_stage_here(bool stage) {
    GitUi& g = *gitui_;
    if (!cfg_.git || !g.m().status.repo) return;
    Doc& d = *pane_->doc;
    const char* label = stage ? "Stage" : "Unstage";
    if (!d.gitview) {
        const u64 line = d.ed.buf.line_of(d.ed.cursor());
        for (const GitHunk& h : d.hunks)
            if ((h.kind == GitHunk::kDeleted && h.line == line) || (h.kind != GitHunk::kDeleted && line >= h.line && line < u64(h.line) + h.count)) {
                std::vector<Piece> pieces;
                d.ed.buf.snapshot(&pieces);
                d.git = git_.get();
                g.m().busy = label;
                g.m().note.clear();
                git_->stage(d.id, full_path(d.ed.path), std::move(pieces), h.line, h.line + h.count, stage, label, d.encoding);
                ++git_gen_;
                dirty_ = true;
                return;
            }
        notify(std::string("No change at the cursor to ") + (stage ? "stage" : "unstage"));
        return;
    }
    GitView& v = *d.gitview;
    // ("All changes", git diff HEAD: what has not been committed, which is
    // staged as the changes' tab's is, where nothing of the file is staged yet.)
    const bool all = v.kind == kViewOther && d.title == "All changes";
    if (all && !stage) return notify("Unstage from the Git tab's staged files, or their (staged) diff: All changes shows staged and not as one");
    if (!v.diff || (v.kind == kViewOther && !all) || (!all && (v.kind == kViewChanges) != stage))
        return notify(std::string("Nothing to ") + (stage ? "stage" : "unstage") + " in this tab: a file's changes, or its (changes) or (staged) diff, can be");
    // The lines chosen: those selected (with Vim, Visual mode's), else the
    // hunk the cursor is in.
    std::vector<u8> chosen(v.diff->lines(), 0);
    u64 lo = d.ed.sel_min(), hi = d.ed.sel_max();
    if (cfg_.modal) {
        vim_attach();
        if (vim_selection(&lo, &hi)) {
            vim_->keys(d.ed, "<Esc>");
            vim_after(Vim::kHandled);
        } else {
            lo = hi = d.ed.cursor();
        }
    }
    const u64 r0 = d.ed.buf.line_of(lo);
    int hunk = v.hunk_at_row(r0);
    if (hi > lo) {
        u64 r1 = d.ed.buf.line_of(hi);
        if (r1 > r0 && d.ed.buf.line_start(r1) == hi) --r1;  // (a selection that ends at a line's start is of the lines before)
        for (u64 r = r0; r <= r1; ++r) {
            if (v.left.empty()) {
                if (r < chosen.size()) chosen[r] = 1;
                continue;
            }
            for (const u32 l : {v.left[r], v.right[r]})
                if (l < chosen.size()) chosen[l] = 1;
            if (hunk < 0) hunk = v.hunk_at_row(r);
        }
    } else if (hunk >= 0) {
        const GitDiff::Hunk& h = v.diff->hunks[static_cast<size_t>(hunk)];
        std::fill(chosen.begin() + h.first, chosen.begin() + h.last, 1);
    }
    const std::string patch = diff_patch(*v.source, *v.diff, chosen, !stage);
    if (patch.empty()) {
        notify(std::string("No change there to ") + (stage ? "stage" : "unstage"));
        return;
    }
    v.keep_hunk = std::max(hunk, 0);
    std::vector<std::string> args = {"apply", "--cached", "--recount", "--whitespace=nowarn"};
    if (!stage) args.push_back("-R");
    args.push_back("-");
    g.m().busy = label;
    g.m().note.clear();
    git_->run(std::move(args), label, patch);
    ++git_gen_;
    dirty_ = true;
}

// ---------------------------------------------------------------- a file's changes

namespace {

// The change a line of the text is in (as the gutter marks them: lines
// taken away are marked on the line after them, or the last line).
const GitHunk* hunk_on(const std::vector<GitHunk>& hunks, u64 line, u64 lines) {
    for (const GitHunk& h : hunks)
        if (h.kind == GitHunk::kDeleted ? (h.line == line || (h.line >= lines && line + 1 == lines)) : line >= h.line && line < u64(h.line) + h.count) return &h;
    return nullptr;
}

// Lines [first, first + count) of a text, each with its end.
std::string lines_of(std::string_view text, u32 first, u32 count) {
    size_t at = 0;
    for (u32 l = 0; l < first && at < text.size(); ++l) {
        const size_t nl = text.find('\n', at);
        at = nl == std::string_view::npos ? text.size() : nl + 1;
    }
    size_t end = at;
    for (u32 l = 0; l < count && end < text.size(); ++l) {
        const size_t nl = text.find('\n', end);
        end = nl == std::string_view::npos ? text.size() : nl + 1;
    }
    return std::string(text.substr(at, end - at));
}

// A line as a box shows it: tabs as spaces to the next stop, no end.
std::string shown_line(std::string_view line, u32 tab) {
    std::string out;
    u32 col = 0;
    for (const char c : line) {
        if (c == '\n' || c == '\r') break;
        if (c == '\t') {
            const u32 n = tab - col % std::max(1u, tab);
            out.append(n, ' ');
            col += n;
            continue;
        }
        out += c;
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++col;
    }
    return out;
}

constexpr u32 kBeforeMostRows = 24;  // lines a change's box shows (then how many more)

}  // namespace

// The cursor to the change n after the cursor's line (n < 0: before it),
// in a file as the gutter marks them, or in a diff tab its hunks (as ] and
// [ go). Vim's ]c and [c, Option+F5 and Shift+Option+F5. Not round to the
// other end: said when there is none.
void App::git_change_go(i64 n) {
    Doc& d = *pane_->doc;
    if (n == 0) return;
    if (d.gitview) {
        GitView& v = *d.gitview;
        if (!v.diff || v.diff->hunks.empty()) return notify("No changes");
        const u64 row = d.ed.buf.line_of(d.ed.cursor());
        u64 to = row;
        i64 left = n > 0 ? n : -n;
        const std::vector<GitDiff::Hunk>& hs = v.diff->hunks;
        for (u64 at = row; left > 0; --left) {
            bool moved = false;
            if (n > 0) {
                for (const GitDiff::Hunk& h : hs)
                    if (v.row_of(h.first) > at) {
                        at = to = v.row_of(h.first), moved = true;
                        break;
                    }
            } else {
                for (size_t i = hs.size(); i-- > 0;)
                    if (v.row_of(hs[i].first) < at) {
                        at = to = v.row_of(hs[i].first), moved = true;
                        break;
                    }
            }
            if (!moved) break;
        }
        if (to == row) return notify(n > 0 ? "No change after the cursor" : "No change before the cursor");
        d.ed.move_to(d.ed.buf.line_start(to), false);
        scroll_to_cursor();
        dirty_ = true;
        return;
    }
    if (!cfg_.git || !gitui_->m().status.repo) return notify(gitui_->m().status.missing.empty() ? "Not in a git repository" : gitui_->m().status.missing, gitui_->m().status.missing.empty() ? 0 : 1);
    if (d.hunks.empty()) return notify("No changes since the last commit");
    const u64 lines = d.ed.buf.line_count();
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    auto start = [&](const GitHunk& h) { return std::min<u64>(h.line, lines ? lines - 1 : 0); };
    u64 at = row;
    bool any = false;
    for (i64 left = n > 0 ? n : -n; left > 0; --left) {
        const GitHunk* next = nullptr;
        if (n > 0) {
            for (const GitHunk& h : d.hunks)
                if (start(h) > at) {
                    next = &h;
                    break;
                }
        } else {
            for (size_t i = d.hunks.size(); i-- > 0;)
                if (start(d.hunks[i]) < at) {
                    next = &d.hunks[i];
                    break;
                }
        }
        if (!next) break;
        at = start(*next);
        any = true;
    }
    // (None after it: round to the first, as gitsigns goes, and said; the
    // one change there is, at the cursor already: said as none other.)
    if (!any) {
        const GitHunk& round = n > 0 ? d.hunks.front() : d.hunks.back();
        if (start(round) == row) return notify(n > 0 ? "No change after the cursor" : "No change before the cursor");
        at = start(round);
        notify(n > 0 ? "Round to the first change" : "Round to the last change");
    }
    if (gitui_->before.open && gitui_->before.doc == d.id) gitui_->before.open = false;
    d.ed.move_to(d.ed.buf.line_start(at), false);
    scroll_to_cursor();
    dirty_ = true;
}

// The change at the cursor's old text, in a box under its lines.
void App::git_before_show() {
    GitUi& g = *gitui_;
    Doc& d = *pane_->doc;
    if (!cfg_.git || !g.m().status.repo || d.gitview || d.ed.path.empty()) return notify("Not a file in a git repository");
    const GitHunk* h = hunk_on(d.hunks, d.ed.buf.line_of(d.ed.cursor()), d.ed.buf.line_count());
    if (!h) return notify("No change at the cursor");
    if (!d.hunks_base) return notify("Not in the last commit: no old text");
    GitUi::Before& b = g.before;
    b.open = true;
    b.doc = d.id;
    b.rev = d.hunks_rev;
    b.hunk = *h;
    b.drawn = ~0ull;
    g.offer.open = false;
    lsp_close(kPopAll);
    dirty_ = true;
}

// The change at the cursor put back as the last commit has it: its lines
// replaced by the ones they took the place of, as one step that undo takes
// back.
void App::git_revert_here() {
    GitUi& g = *gitui_;
    Doc& d = *pane_->doc;
    if (!cfg_.git || !g.m().status.repo || d.gitview || d.ed.path.empty()) return notify("Not a file in a git repository");
    if (d.read_only) return notify("This tab is only to read");
    if (d.hunks_rev != d.ed.revision()) return notify("The changes are still being worked out: try again in a moment");
    const u64 lines = d.ed.buf.line_count();
    const GitHunk* h = hunk_on(d.hunks, d.ed.buf.line_of(d.ed.cursor()), lines);
    if (!h) return notify("No change at the cursor to revert");
    if (!d.hunks_base) return notify("Not in the last commit: nothing to revert to");
    const GitHunk hunk = *h;
    std::string old = lines_of(*d.hunks_base, hunk.old_line, hunk.removed);
    // Where its lines are now: from the start of its first to the start of
    // the line after its last (the end of the text for the last).
    const u64 size = d.ed.buf.size();
    const u64 a = hunk.line < lines ? d.ed.buf.line_start(hunk.line) : size;
    const u64 last = u64(hunk.line) + hunk.count;
    u64 b = last < lines ? d.ed.buf.line_start(last) : size;
    if (hunk.count == 0) b = a;
    // (at the end of the text with no newline after it: the committed
    // lines' last newline goes before them, or is left off after them)
    if (a == size && size > 0 && d.ed.buf.text(size - 1, 1) != "\n" && !old.empty()) {
        old.insert(old.begin(), '\n');
        if (old.ends_with('\n')) old.pop_back();
    } else if (b == size && !old.empty() && old.ends_with('\n') && (size == 0 || d.ed.buf.text(size - 1, 1) != "\n")) {
        old.pop_back();
    }
    if (g.before.open && g.before.doc == d.id) g.before.open = false;
    d.ed.begin_group();
    d.ed.replace(a, b, old);
    d.ed.end_group();
    d.ed.move_to(d.ed.buf.line_start(std::min<u64>(hunk.line, d.ed.buf.line_count() - 1)), false);
    if (cfg_.modal) vim_attach();
    pane_->cache_rev = ~0ull;
    notify(hunk.kind == GitHunk::kAdded ? "Reverted: the lines added taken away" : "Reverted to the last commit's text");
    dirty_ = true;
}

// The box of a change's old text, under its lines: a heading with its keys,
// the lines the last commit had (taken away), then those there now (added).
void App::git_before_layout(FrameDesc& fd) {
    GitUi::Before& b = gitui_->before;
    if (!b.open) return;
    Doc& d = *pane_->doc;
    if (d.id != b.doc || !d.hunks_base || fd.popup_count >= std::size(fd.popups)) {
        b.open = false;
        return;
    }
    if (d.hunks_rev != b.rev) {  // (the text changed: the change as it is now, if the cursor is still in one)
        const GitHunk* h = hunk_on(d.hunks, d.ed.buf.line_of(d.ed.cursor()), d.ed.buf.line_count());
        if (!h) {
            b.open = false;
            return;
        }
        b.hunk = *h;
        b.rev = d.hunks_rev;
        b.drawn = ~0ull;
    }
    Font& font = *font_;
    const Look l = look();
    const int cw = font.cell_w(), ch = font.cell_h();
    const GitHunk& h = b.hunk;
    const u64 key = (static_cast<u64>(font.generation()) << 40) ^ (b.rev * 1000003) ^ (u64(h.line) << 20) ^ h.count ^ (u64(px_w_) << 8);
    if (key != b.drawn) {
        b.drawn = key;
        std::vector<std::pair<std::string, Ink>> rows;
        const std::string old = lines_of(*d.hunks_base, h.old_line, h.removed);
        for (size_t at = 0; at < old.size();) {
            size_t nl = old.find('\n', at);
            if (nl == std::string::npos) nl = old.size();
            rows.push_back({"- " + shown_line(std::string_view(old).substr(at, nl - at), d.ed.tab_width), ink::kRemoved});
            at = nl + 1;
        }
        for (u32 k = 0; k < h.count && h.line + k < d.ed.buf.line_count(); ++k) {
            const u64 ln = h.line + k;
            rows.push_back({"+ " + shown_line(d.ed.buf.text(d.ed.buf.line_start(ln), d.ed.line_end(ln) - d.ed.buf.line_start(ln)), d.ed.tab_width), ink::kAdded});
        }
        size_t more = 0;
        if (rows.size() > kBeforeMostRows) more = rows.size() - (kBeforeMostRows - 1), rows.resize(kBeforeMostRows - 1);
        const std::string title = h.kind == GitHunk::kAdded ? "Added since the last commit" : h.kind == GitHunk::kDeleted ? "Taken away since the last commit" : "Changed since the last commit";
        const Hint hints[] = {{"Enter", "revert"}, {"s", "stage"}, {"n p", "next, before"}, {"Esc", "close"}};
        const u32 room = static_cast<u32>(std::max(20, (pane_->x1 - pane_->text_x) / std::max(1, cw) - 2));
        u32 widest = std::max(width_of(title), hints_width(hints, font));
        for (const auto& [text, in] : rows) widest = std::max(widest, width_of(text));
        if (more) widest = std::max(widest, width_of("\xE2\x80\xA6 " + std::to_string(more) + " more lines"));
        const u32 cols = std::min(widest, room);
        b.box.resize(cols, static_cast<u32>(rows.size()) + 2 + (more ? 1 : 0));
        put(b.box, font, 0, 0, fit_text(title, cols), ink::kHeading);
        put_hints(b.box, font, 1, 0, hints);
        b.said = {title};
        u32 r = 2;
        for (const auto& [text, in] : rows) {
            put(b.box, font, r++, 0, fit_text(text, cols), in);
            b.said.push_back(text);
        }
        if (more) {
            put(b.box, font, r, 0, "\xE2\x80\xA6 " + std::to_string(more) + " more lines", ink::kMuted);
            b.said.push_back(std::to_string(more) + " more lines");
        }
    }
    // Under the change's last line (a change of lines taken away: under the line before where they were).
    const u64 lines = d.ed.buf.line_count();
    const u64 after = h.count ? u64(h.line) + h.count : std::min<u64>(h.line, lines);
    const u64 row = after < lines ? row_of_line(after) : view_line_count();
    Popup& p = fd.popups[fd.popup_count++];
    p.cols = b.box.cols;
    p.rows = b.box.rows;
    p.cells = b.box.cells.data();
    p.pad_x = l.edge;
    p.pad_y = l.pad_y;
    p.w = static_cast<int>(p.cols) * cw + 2 * p.pad_x;
    p.h = static_cast<int>(p.rows) * ch + 2 * p.pad_y;
    p.x = std::clamp(pane_->text_x, 0, std::max(0, px_w_ - p.w));
    p.y = std::clamp(pane_->text_y + static_cast<int>(static_cast<i64>(row) * ch - std::llround(pane_->scroll_y)) + l.gap, 0, std::max(0, px_h_ - p.h));
    p.border_px = static_cast<float>(l.hair);
    fx_float(p, kFxMenu);
}

// (Tests.) The box of a change's old text: its rows, "/" between.
std::string App::git_before_dump() {
    const GitUi::Before& b = gitui_->before;
    if (!b.open || b.drawn == ~0ull) return "no old text";
    std::string out;
    for (const std::string& row : b.said) out += (out.empty() ? "" : " / ") + row;
    return out;
}

// The keys of a diff tab in front, and of the box a change's mark offers.
bool App::git_view_key(const SDL_KeyboardEvent& k) {
    GitUi& g = *gitui_;
    if (g.before.open && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) {  // a change's old text: its keys
        GitUi::Before& b = g.before;
        dirty_ = true;
        const bool shift = k.mod & SDL_KMOD_SHIFT;
        switch (k.key) {
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                b.open = false;
                git_revert_here();
                term_drop_text_ = true;
                return true;
            case SDLK_S:
                if (shift) break;
                b.open = false;
                git_stage_here(true);
                term_drop_text_ = true;
                return true;
            case SDLK_N:
            case SDLK_P:
                if (shift) break;
                b.open = false;
                git_change_go(k.key == SDLK_N ? 1 : -1);
                if (hunk_on(pane_->doc->hunks, pane_->doc->ed.buf.line_of(pane_->doc->ed.cursor()), pane_->doc->ed.buf.line_count())) git_before_show();
                term_drop_text_ = true;
                return true;
            case SDLK_ESCAPE:
                b.open = false;
                term_drop_text_ = true;
                return true;
            default: break;
        }
        b.open = false;  // (any other key: the box goes, and the key does what it does)
    }
    if (g.offer.open) {
        GitUi::Offer& o = g.offer;
        dirty_ = true;
        switch (k.key) {
            case SDLK_UP: o.sel = (o.sel + o.count - 1) % o.count; return true;
            case SDLK_DOWN: o.sel = (o.sel + 1) % o.count; return true;
            case SDLK_RETURN:
            case SDLK_KP_ENTER: {
                o.open = false;
                const u32 a = o.items[o.sel];
                if (Doc* d = find_doc(o.doc); d && d == pane_->doc) {
                    const GitHunk h = o.hunk;
                    if (a == kActBeforeHere || a == kActRevertHere) {
                        d->ed.move_to(d->ed.buf.line_start(std::min<u64>(h.line, d->ed.buf.line_count() - 1)), false);
                        if (a == kActBeforeHere) git_before_show();
                        else git_revert_here();
                    } else if (a == kActShowHere) {
                        const std::string rel = in_repo(g.m().status.root, full_path(d->ed.path));
                        if (!rel.empty())
                            git_open_view(diff_args(rel, h.staged), std::string(name_of(rel)) + (h.staged ? " (staged)" : " (changes)"), h.staged ? kViewStaged : kViewChanges,
                                          rel, h.line + 1);
                    } else {
                        std::vector<Piece> pieces;
                        d->ed.buf.snapshot(&pieces);
                        d->git = git_.get();
                        const bool stage = a == kActStageHere;
                        g.m().busy = stage ? "Stage" : "Unstage";
                        g.m().note.clear();
                        git_->stage(d->id, full_path(d->ed.path), std::move(pieces), h.line, h.line + h.count, stage, g.m().busy, d->encoding);
                        ++git_gen_;
                    }
                }
                term_drop_text_ = true;
                return true;
            }
            case SDLK_ESCAPE: o.open = false; return true;
            default: o.open = false; break;  // (any other key: the box goes, and the key does what it does)
        }
    }
    if (!find_open_ && !panel_has_keyboard() && pane_->doc->settings) return settings_key(k);
    if (cfg_.git && !find_open_ && !panel_has_keyboard() && pane_->doc->merge) return git_merge_key(k);
    if (cfg_.git && !find_open_ && !panel_has_keyboard() && pane_->doc->rebase) return git_rebase_key(k);
    if (!find_open_ && !panel_has_keyboard() && pane_->doc->dired && dired().key(k)) return true;
    if (cfg_.git && !find_open_ && !panel_has_keyboard() && !pane_->doc->blame_at.empty() && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) &&
        !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT))) {  // a blame tab: the line's commit
        if (cfg_.modal) {
            vim_attach();
            const Vim::Mode m = vim_->mode();
            if (m == Vim::kCommand || vim_->awaiting_char() || !vim_->showcmd().empty()) return false;
        }
        git_blame_commit();
        term_drop_text_ = true;
        return true;
    }
    if (!cfg_.git || find_open_ || panel_has_keyboard() || !pane_->doc->gitview) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
    if (cfg_.modal) {  // (not while a command or a search is typed)
        vim_attach();
        const Vim::Mode m = vim_->mode();
        if (m == Vim::kCommand || m == Vim::kInsert || m == Vim::kReplace || vim_->awaiting_char() || !vim_->showcmd().empty()) return false;
    }
    Doc& d = *pane_->doc;
    GitView& v = *d.gitview;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (v.kind == kViewOther) {  // a history's: the commit there, all of it
                if (!v.args.empty() && (v.args[0] == "diff" || v.args[0] == "show")) {  // a diff's: the file there
                    if (!git_view_goto_file(d)) return false;
                    break;
                }
                if (v.args.empty() || v.args[0] != "log") return false;
                const std::string commit = git_commit_at(d);
                if (commit.empty()) return false;
                git_open_view({"show", "--stat", "--patch", "--no-ext-diff", commit}, commit.substr(0, 10), kViewOther, {});
                break;
            }
            git_stage_here(v.kind == kViewChanges);
            break;
        case SDLK_S:
            if (shift || v.kind != kViewChanges) return false;
            git_stage_here(true);
            break;
        case SDLK_U:
            if (shift || v.kind != kViewStaged) return false;
            git_stage_here(false);
            break;
        case SDLK_RIGHTBRACKET:
        case SDLK_LEFTBRACKET: {  // to the next hunk, or the one before
            if (!v.diff || v.diff->hunks.empty() || shift) return false;
            const u64 row = d.ed.buf.line_of(d.ed.cursor());
            const std::vector<GitDiff::Hunk>& hs = v.diff->hunks;
            u64 to = row;
            if (k.key == SDLK_RIGHTBRACKET) {
                for (const GitDiff::Hunk& h : hs)
                    if (v.row_of(h.first) > row) {
                        to = v.row_of(h.first);
                        break;
                    }
            } else {
                for (size_t i = hs.size(); i-- > 0;)
                    if (v.row_of(hs[i].first) < row) {
                        to = v.row_of(hs[i].first);
                        break;
                    }
            }
            if (cfg_.modal && vim_->visual()) {
                vim_->keys(d.ed, "<Esc>");
                vim_after(Vim::kHandled);
            }
            d.ed.move_to(d.ed.buf.line_start(to), false);
            scroll_to_cursor();
            break;
        }
        case SDLK_PIPE:
        case SDLK_BACKSLASH:
            if (k.key == SDLK_BACKSLASH && !shift) return false;
            git_view_toggle();
            break;
        default: return false;
    }
    term_drop_text_ = true;  // (the letter is not typed after it)
    dirty_ = true;
    return true;
}

// A click on a change's mark beside the line numbers: a small box beside it
// offers to stage the change (or unstage it, if it is staged) and to show
// the file's diff there. A click anywhere else puts the box away.
bool App::git_gutter_click(const SDL_MouseButtonEvent& b) {
    GitUi& g = *gitui_;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    if (g.offer.open) {
        GitUi::Offer& o = g.offer;
        o.open = false;
        dirty_ = true;
        const SDL_Rect& r = o.rect;
        if (b.button == SDL_BUTTON_LEFT && px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h) {
            const int row = (py - r.y - look().pad_y) / font_->cell_h();
            if (row >= 0 && static_cast<u32>(row) < o.count) {
                o.sel = static_cast<u32>(row);
                o.open = true;
                SDL_KeyboardEvent enter{};
                enter.key = SDLK_RETURN;
                git_view_key(enter);
            }
            return true;
        }
    }
    if (b.button != SDL_BUTTON_LEFT || !cfg_.git || !cfg_.line_numbers || !g.m().status.repo) return false;
    Doc& d = *pane_->doc;
    if (d.hunks.empty() || d.read_only || d.ed.path.empty()) return false;
    const int cw = text_cw(), ch = text_ch();
    if (px < pane_->text_x - cw || px >= pane_->text_x || py < pane_->text_y || py >= pane_->y1) return false;
    const i64 y = py - pane_->text_y + std::llround(pane_->scroll_y);
    if (y < 0) return false;
    const u64 lines = d.ed.buf.line_count(), line = static_cast<u64>(y / ch) < view_line_count() ? line_of_row(static_cast<u64>(y / ch)) : lines;  // (rows, with lines folded)
    if (line >= lines) return false;
    // The run of lines the mark there is for (as the gutter draws them).
    const GitHunk* hit = nullptr;
    for (const GitHunk& h : d.hunks) {
        if (h.kind == GitHunk::kDeleted ? (h.line == line || (h.line >= lines && line + 1 == lines)) : line >= h.line && line < u64(h.line) + h.count) hit = &h;
        if (hit) break;
    }
    if (!hit) return false;
    GitUi::Offer& o = g.offer;
    o.open = true;
    o.doc = d.id;
    o.hunk = *hit;
    o.count = 0;
    o.items[o.count++] = hit->staged ? kActUnstageHere : kActStageHere;
    o.items[o.count++] = kActShowHere;
    if (d.hunks_base) {  // (a file in the last commit: its old text, and back to it)
        o.items[o.count++] = kActBeforeHere;
        if (!d.read_only) o.items[o.count++] = kActRevertHere;
    }
    o.sel = 0;
    o.drawn = ~0ull;
    o.x = pane_->text_x;
    o.y = pane_->text_y + static_cast<int>(static_cast<i64>(line + 1) * ch - std::llround(pane_->scroll_y));
    lsp_close(kPopAll);
    dirty_ = true;
    return true;
}

// The box a change's mark offers, under the line it was clicked on.
void App::git_offer_layout(FrameDesc& fd) {
    GitUi::Offer& o = gitui_->offer;
    if (!o.open) return;
    if (pane_->doc->id != o.doc || fd.popup_count >= std::size(fd.popups)) {
        o.open = false;
        return;
    }
    Font& font = *font_;
    const Look l = look();
    const int cw = font.cell_w(), ch = font.cell_h();
    const u64 key = (static_cast<u64>(font.generation()) << 32) | (o.sel << 4) | o.items[0];
    if (key != o.drawn) {
        o.drawn = key;
        auto label = [](u32 a) {
            return a == kActStageHere ? "Stage this change" : a == kActUnstageHere ? "Unstage this change" : a == kActBeforeHere ? "Show the old text" : a == kActRevertHere ? "Revert this change" : "Show the diff";
        };
        const std::string enter = key_symbols("Enter", font);
        u32 widest = 0;
        for (u32 i = 0; i < o.count; ++i) widest = std::max(widest, width_of(label(o.items[i])));
        const u32 cols = widest + 3 + width_of(enter);
        o.box.resize(cols, o.count);
        for (u32 i = 0; i < o.count; ++i) {
            put(o.box, font, i, 0, label(o.items[i]), ink::kText);
            if (i == o.sel) {
                put(o.box, font, i, cols - width_of(enter), enter, ink::kMuted);
                o.box.select_row(i);
            }
        }
    }
    Popup& p = fd.popups[fd.popup_count++];
    p.cols = o.box.cols;
    p.rows = o.box.rows;
    p.cells = o.box.cells.data();
    p.pad_x = l.edge;
    p.pad_y = l.pad_y;
    p.w = static_cast<int>(p.cols) * cw + 2 * p.pad_x;
    p.h = static_cast<int>(p.rows) * ch + 2 * p.pad_y;
    p.x = std::clamp(o.x, 0, std::max(0, px_w_ - p.w));
    p.y = std::clamp(o.y + l.gap, 0, std::max(0, px_h_ - p.h));
    p.border_px = static_cast<float>(l.hair);
    p.ui = true;
    o.rect = {p.x, p.y, p.w, p.h};
    fx_float(p, kFxMenu);
}

// In a diff tab whose changes can be staged: after the heading of the hunk
// the cursor is in, the key that stages it (or unstages it).
void App::git_view_note(FrameDesc& fd) {
    Doc& d = *pane_->doc;
    if (!d.gitview || focus_view_ >= fd.view_count || panel_has_keyboard()) return;
    GitView& v = *d.gitview;
    if (!v.diff || v.kind == kViewOther) return;
    GridSpec& grid = fd.views[focus_view_].grid;
    if (!grid.notes.empty()) return;
    const int hunk = v.hunk_at_row(pane_->cur_line);
    if (hunk < 0) return;
    const bool lines = pane_->has_sel;
    const u64 head = v.row_of(v.diff->hunks[static_cast<size_t>(hunk)].first);
    if (head >= d.ed.buf.line_count()) return;
    const u64 key = ((static_cast<u64>(hunk) * 4 + (lines ? 2 : 0) + v.kind) << 16) ^ (static_cast<u64>(font_->generation()) << 48) ^ d.id;
    if (key != v.note_key) {
        v.note_key = key;
        const char* what = v.kind == kViewChanges ? (lines ? "stage the lines" : "stage") : (lines ? "unstage the lines" : "unstage");
        const Hint hint{"Enter", what};
        TextBox box;
        box.resize(hints_width({&hint, 1}, *font_), 1);
        put_hints(box, *font_, 0, 0, {&hint, 1});
        v.note_cells = std::move(box.cells);
    }
    const u64 start = d.ed.buf.line_start(head);
    v.note = {head, d.ed.col_between(start, d.ed.line_end(head)) + 4, v.note_cells.data(), static_cast<u32>(v.note_cells.size())};
    grid.notes = {&v.note, 1};
}

// ---------------------------------------------------------------- interactive rebase

// The commits since `base` (the merges left out, as git rebase does), oldest
// first, in a tab of text as git's own to-do is: a line a commit, what is
// done with it first (pick, reword, edit, squash, fixup, drop), its hash,
// its subject. It is edited as any text is (cw on "pick", dd on a line, the
// lines moved with Alt+Up and Alt+Down); Alt+P, Alt+R, Alt+E, Alt+S, Alt+F
// and Alt+D put that word first on the cursor's line (Alt+R asking for a
// new subject). A reword line whose subject has been changed rewords the
// commit to it. Cmd+S or :w starts the rebase: blit is git's sequence
// editor, and writes the to-do. A stop (edit, a conflict) is handled as a
// rebase's stops are: continued or abandoned from the Git tab. Closing the
// tab leaves everything as it was.
namespace {

std::string_view trimmed_view(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

constexpr std::string_view kRebaseHelp =
    "\n\n# p pick, r reword (to the subject written here), e edit (it stops there), s squash into the one before, f fixup (its message dropped), d drop\n"
    "# A line taken out drops its commit; the lines are done from the top. Cmd+S or :w starts the rebase.";

// The action a to-do line's first word names ("" none): git's words and their letters.
std::string_view rebase_action(std::string_view w) {
    static constexpr std::string_view names[] = {"pick", "reword", "edit", "squash", "fixup", "drop", "exec", "break"};
    for (const std::string_view n : names)
        if (w == n || (w.size() == 1 && w[0] == n[0] && n != "exec" && n != "break") || (w == "x" && n == "exec") || (w == "b" && n == "break")) return n;
    return {};
}

}  // namespace

// The tab's text read as a to-do: its commits (each a RebaseView item, its
// action and, reworded, its new subject) in their order, with exec and
// break lines as they are; false (and why) when a line cannot be read.
bool App::git_rebase_parse(const Doc& d, std::vector<RebaseLine>* out, std::string* why) const {
    const RebaseView& rv = *d.rebase;
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    u64 n = 0;
    for (size_t at = 0; at <= text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        const std::string_view line = trimmed_view(std::string_view(text).substr(at, nl - at));
        at = nl + 1;
        ++n;
        if (line.empty() || line.starts_with('#')) continue;
        const size_t sp = line.find_first_of(" \t");
        const std::string_view word = line.substr(0, sp), rest = sp == std::string_view::npos ? std::string_view{} : trimmed_view(line.substr(sp));
        const std::string_view action = rebase_action(word);
        if (action.empty()) return *why = "line " + std::to_string(n) + ": \"" + std::string(word) + "\" is not something a rebase does", false;
        RebaseLine l;
        l.action = action;
        if (action == "exec" || action == "break") {
            l.verbatim = std::string(line);
            out->push_back(std::move(l));
            continue;
        }
        const size_t sp2 = rest.find_first_of(" \t");
        const std::string_view hash = rest.substr(0, sp2), subject = sp2 == std::string_view::npos ? std::string_view{} : trimmed_view(rest.substr(sp2));
        l.item = ~size_t{0};
        for (size_t i = 0; i < rv.items.size() && hash.size() >= 4; ++i)
            if (rv.items[i].full.starts_with(hash)) l.item = i;
        if (l.item == ~size_t{0}) return *why = "line " + std::to_string(n) + ": no commit " + std::string(hash) + " in this rebase", false;
        if (action == "reword" && !subject.empty() && subject != rv.items[l.item].subject) l.reword = std::string(subject);
        if ((action == "squash" || action == "fixup") && std::ranges::none_of(*out, [](const RebaseLine& o) { return o.item != ~size_t{0}; }))
            return *why = "line " + std::to_string(n) + ": nothing before it to fold it into", false;
        out->push_back(std::move(l));
    }
    return true;
}

void App::git_rebase_open(const std::string& base) {
    GitUi& g = *gitui_;
    if (!cfg_.git || !g.m().status.repo) return notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    if (g.m().status.rebasing || g.m().status.merging || g.m().status.picking) return notify("A rebase, merge or cherry-pick is under way");
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->rebase) {  // (one at a time: that one, onto this base)
                focus_pane(p.get());
                tab_show(i);
                panel_focus(false);
                Doc& d = *p->docs[i];
                d.rebase->base = base;
                d.rebase->asked = true;
                d.read_only = true;
                d.title = "Rebase onto " + base;
                git_->text(d.id, {"log", "--reverse", "--format=%h%x1f%H%x1f%P%x1f%s%x1f%b%x1e", base + "..HEAD", "--"}, "Rebase");
                return;
            }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = "Rebase onto " + base;
    d->read_only = true;  // (until the commits have come)
    d->rebase = std::make_shared<RebaseView>();
    d->rebase->base = base;
    d->rebase->asked = true;
    git_->text(d->id, {"log", "--reverse", "--format=%h%x1f%H%x1f%P%x1f%s%x1f%b%x1e", base + "..HEAD", "--"}, "Rebase");
    tab_show(pane_->tab + 1);
    panel_focus(false);
}

// The tab's text, once the commits have come: a line a commit, as git's
// to-do writes it, and a few lines of help after them.
void App::git_rebase_lay(Doc& d) {
    const RebaseView& rv = *d.rebase;
    std::string text;
    for (const RebaseView::Item& it : rv.items) {
        text += it.action;
        text.append(7 - std::min<size_t>(7, it.action.size()), ' ');
        text += it.hash + " " + (it.reword.empty() ? it.subject : it.reword) + "\n";
    }
    if (!text.empty()) text.pop_back();
    text += kRebaseHelp;
    d.measurer = {};
    d.read_only = false;
    d.ed.open_bytes({}, text);
    d.ed.mark_saved();
    d.ed.move_to(0, false);
    git_rebase_colour(d);
    Pane* where = nullptr;
    find_doc(d.id, &where);
    if (where) where->cache_rev = ~0ull;
    dirty_ = true;
}

// Its colours, made again whenever its text has changed (git_want): the
// action in the accent (unless picked), dropped lines muted, those folded
// into the one before quieter too, the hashes and the help muted.
void App::git_rebase_colour(Doc& d) {
    RebaseView& rv = *d.rebase;
    rv.coloured = d.ed.revision();
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    std::vector<u32> off;
    std::vector<u8> style;
    auto mark = [&](size_t at, u8 st) {
        if (!style.empty() && style.back() == st) return;
        if (!off.empty() && off.back() == at) style.back() = st;
        else off.push_back(static_cast<u32>(at)), style.push_back(st);
    };
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        const std::string_view line(text.data() + at, nl - at);
        const size_t sp = line.find(' ');
        const std::string_view action = rebase_action(line.substr(0, sp));
        if (line.starts_with('#') || action.empty()) {
            mark(at, 4);
        } else {
            const bool drop = action == "drop", folded = action == "squash" || action == "fixup";
            mark(at, drop ? 4 : action == "pick" ? 0 : 3);
            size_t h = sp == std::string_view::npos ? line.size() : line.find_first_not_of(' ', sp);
            if (h == std::string_view::npos) h = line.size();
            mark(at + h, 4);
            const size_t subj = line.find(' ', h);
            if (subj != std::string_view::npos) mark(at + subj, drop || folded ? 4 : 0);
        }
        at = nl + 1;
    }
    // (Made again in the same place: the frame being drawn may hold it.)
    if (!d.marks) d.marks = std::make_unique<Highlights>();
    Highlights& h = *d.marks;
    h.base = 0;
    h.end = text.size();
    h.off = std::move(off);
    h.style = std::move(style);
    h.seal();
    d.style_bits[1] = kInkAdded << kCellInkShift;
    d.style_bits[2] = kInkDiagnostic << kCellInkShift;
    d.style_bits[3] = kInkAccent << kCellInkShift;
    d.style_bits[4] = kInkMuted << kCellInkShift;
    d.widest_rev = d.indent_rev = ~0ull;
    Pane* where = nullptr;
    find_doc(d.id, &where);
    if (where) where->cache_rev = ~0ull;
}

bool App::git_rebase_key(const SDL_KeyboardEvent& k) {
    Doc& d = *pane_->doc;
    RebaseView& rv = *d.rebase;
    if ((k.mod & kPrimaryMod) && k.key == SDLK_S) {
        git_rebase_start();
        term_drop_text_ = true;
        return true;
    }
    if (rv.items.empty() || rv.asked) return false;
    // Alt and a letter: that action first on the cursor's line.
    if (!(k.mod & SDL_KMOD_ALT) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    const char* action = nullptr;
    switch (k.key) {
        case SDLK_P: action = "pick"; break;
        case SDLK_R: action = "reword"; break;
        case SDLK_E: action = "edit"; break;
        case SDLK_S: action = "squash"; break;
        case SDLK_F: action = "fixup"; break;
        case SDLK_D: action = "drop"; break;
        default: return false;
    }
    term_drop_text_ = true;  // (Option and a letter types a character of its own on a Mac)
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    const u64 a = d.ed.buf.line_start(row);
    const u64 b = row + 1 < d.ed.buf.line_count() ? d.ed.buf.line_start(row + 1) - 1 : d.ed.buf.size();
    const std::string line = d.ed.buf.text(a, b - a);
    const size_t sp = line.find(' ');
    const std::string_view was = rebase_action(std::string_view(line).substr(0, sp));
    if (was.empty() || was == "exec" || was == "break") {
        notify("Not a commit's line");
        return true;
    }
    const size_t h = line.find_first_not_of(' ', sp);
    const size_t h_end = h == std::string::npos ? line.size() : std::min(line.size(), line.find(' ', h));
    const std::string hash = h == std::string::npos ? std::string() : line.substr(h, h_end - h);
    std::string subject = h_end < line.size() ? std::string(trimmed_view(std::string_view(line).substr(h_end))) : std::string();
    auto put = [this, id = d.id, row](const std::string& act, const std::string& hash_, const std::string& subj) {
        Doc* doc = find_doc(id);
        if (!doc || !doc->rebase || row >= doc->ed.buf.line_count()) return;
        const u64 a2 = doc->ed.buf.line_start(row);
        const u64 b2 = row + 1 < doc->ed.buf.line_count() ? doc->ed.buf.line_start(row + 1) - 1 : doc->ed.buf.size();
        std::string now = act;
        now.append(7 - std::min<size_t>(7, act.size()), ' ');
        now += hash_ + " " + subj;
        doc->ed.begin_group();
        doc->ed.replace(a2, b2, now);
        doc->ed.end_group();
        doc->ed.move_to(doc->ed.buf.line_start(row), false);
        if (cfg_.modal) vim_attach();
        git_rebase_colour(*doc);
        dirty_ = true;
    };
    if (std::string_view(action) == "reword") {  // a new subject for it
        find_choose(kFindInput, "Subject", subject, [put, hash](const std::string& typed) {
            if (!trimmed_view(typed).empty()) put("reword", hash, std::string(trimmed_view(typed)));
        });
        return true;
    }
    if ((std::string_view(action) == "squash" || std::string_view(action) == "fixup")) {
        bool first = true;
        for (u64 r = 0; r < row && first; ++r) {
            const std::string l = d.ed.buf.text(d.ed.buf.line_start(r), d.ed.buf.line_start(r + 1) - d.ed.buf.line_start(r));
            const std::string_view w = rebase_action(std::string_view(l).substr(0, l.find_first_of(" \n")));
            first = w.empty() || w == "exec" || w == "break" || w == "drop";
        }
        if (first) {
            notify("Nothing before it to fold it into");
            return true;
        }
    }
    put(action, hash, subject);
    return true;
}


// The rebase started, with the tab's to-do: git's sequence editor is `cat >`,
// which writes it into git's file from what blit sends it (so that it
// works where the repository is on another machine too). A reworded commit
// is picked, then its message amended by an exec, the new subject over the
// old body.
void App::git_rebase_start() {
    Doc& d = *pane_->doc;
    if (!d.rebase || d.rebase->items.empty() || d.rebase->asked) return;
    const RebaseView rv = *d.rebase;
    std::vector<RebaseLine> lines;
    std::string why;
    if (!git_rebase_parse(d, &lines, &why)) return notify("Not started: " + why, 1);
    std::string todo;
    for (const RebaseLine& l : lines) {
        if (l.item == ~size_t{0}) {
            todo += l.verbatim + "\n";
            continue;
        }
        const RebaseView::Item& it = rv.items[l.item];
        const bool reword = l.action == "reword" && !l.reword.empty();
        todo += (l.action == "reword" ? std::string("pick") : l.action) + " " + it.full + " " + it.subject + "\n";
        if (reword) {
            std::string printf_args = sh_quote(l.reword);
            if (!it.body.empty()) {
                printf_args += " ''";
                size_t at = 0;
                while (at <= it.body.size()) {
                    size_t nl = it.body.find('\n', at);
                    if (nl == std::string::npos) nl = it.body.size();
                    printf_args += " " + sh_quote(std::string_view(it.body).substr(at, nl - at));
                    at = nl + 1;
                }
            }
            todo += "exec printf '%s\\n' " + printf_args + " | git commit --amend --only --no-verify --cleanup=verbatim -F -\n";
        }
    }
    if (todo.empty()) todo = "noop\n";  // (every line taken out: every commit dropped, as git's own empty to-do would not)
    GitUi& g = *gitui_;
    g.m().busy = "Rebase";
    g.m().note.clear();
    git_->run({"-c", "sequence.editor=cat >", "rebase", "-i", rv.base}, "Rebase", todo);
    ++git_gen_;
    Pane* where = nullptr;
    size_t at = 0;
    if (find_doc(d.id, &where, &at) && where == pane_) tab_close(at, true);
}

// The rebase tab in front, for the tests: each commit's action and subject,
// as its text reads now.
std::string App::git_rebase_dump() {
    const Doc& d = *pane_->doc;
    if (!d.rebase) return "no rebase";
    std::vector<RebaseLine> lines;
    std::string why;
    if (!git_rebase_parse(d, &lines, &why)) return why;
    std::string out;
    for (const RebaseLine& l : lines)
        out += (out.empty() ? "" : "; ") + (l.item == ~size_t{0} ? l.verbatim : l.action + " " + (l.reword.empty() ? d.rebase->items[l.item].subject : l.reword));
    return out;
}

// ---------------------------------------------------------------- the merge tool

// A conflicted file in a merge tab: theirs, the result and yours side by
// side. In it, t takes theirs for the conflict at the cursor, y yours, b
// both (yours first; B theirs first), e each side's changes where they only
// touch, x opens it again, a takes each side's in every such simple one;
// ] and [ go to the next conflict and the one before. Cmd+S writes the
// result to the file, and stages it once no conflict is open.
void App::git_merge_open(const std::string& full) {
    GitUi& g = *gitui_;
    if (!cfg_.git || !g.m().status.repo) return notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->merge && p->docs[i]->merge->full == full) {
                focus_pane(p.get());
                tab_show(i);
                panel_focus(false);
                return;
            }
    const std::string rel = in_repo(g.m().status.root, full);
    if (rel.empty()) return notify("Not in the repository");
    // (Three columns want the room: in a split of the files', not the
    // bottom panel's beside the terminal that had the keyboard last.)
    if (pane_ == dock_pane() || pane_->floating)
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p.get() != dock_pane() && !p->floating) {
                focus_pane(p.get());
                break;
            }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = std::string(name_of(rel)) + " (merge)";
    d->read_only = true;
    d->merge = std::make_shared<MergeView>();
    d->merge->full = full;
    d->merge->rel = rel;
    d->merge->asked = true;
    git_->merge(d->id, full);
    tab_show(pane_->tab + 1);
    panel_focus(false);
}

// blit --diff A B and blit --merge LOCAL REMOTE BASE MERGED (and git
// difftool -d's two folders): the tab made, whose closing ends the wait
// (0: none made).
u64 App::compare_open(const std::string& how, const std::vector<std::string>& files) {
    auto local_dir = [](const std::string& p) { return !is_remote(p) && fs_kind(p) == 2; };
    if (how == "diff" && (files.size() == 2 || files.size() == 3)) {
        if (local_dir(files[0]) && local_dir(files[1])) return folder_cmp().compare(files[0], files[1]);
        // (git difftool's temporary files: the file's own name for both sides, where git gives it: blit --diff "$LOCAL" "$REMOTE" "$MERGED")
        const std::string name = files.size() == 3 ? std::string(path_base(files[2])) : std::string();
        return hexdiffs().files(files[0], files[1], name.empty() ? std::string() : name + " (A)", name.empty() ? std::string() : name + " (B)");
    }
    if (how == "merge" && files.size() == 4) return merge_files(files[0], files[1], files[2], files[3]);
    notify("blit --diff takes two files or folders; blit --merge takes LOCAL REMOTE BASE MERGED", 1);
    return 0;
}

// blit --merge (git mergetool): the three versions given as files, merged
// into `merged`, in a merge tab as a conflicted file's is (theirs, the
// result, yours). Cmd+S writes the result there; nothing is staged (git
// mergetool does that). The tab's document, 0 when a file cannot be read.
u64 App::merge_files(const std::string& local, const std::string& remote, const std::string& base, const std::string& merged) {
    std::string yours, theirs, was;
    if (!fs_read(local, &yours)) return notify("Cannot read " + local, 2), 0;
    if (!fs_read(remote, &theirs)) return notify("Cannot read " + remote, 2), 0;
    fs_read(base, &was);  // (none where both sides added the file)
    if (pane_ == dock_pane() || pane_->floating)
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p.get() != dock_pane() && !p->floating) {
                focus_pane(p.get());
                break;
            }
    Doc* d = add_doc(pane_->tab + 1);
    const std::string name(name_of(merged));
    d->title = name + " (merge)";
    d->read_only = true;
    d->merge = std::make_shared<MergeView>();
    d->merge->full = merged;
    d->merge->rel = name;
    d->merge->alone = true;
    d->merge->m = std::make_shared<GitMerge>(merge3(was, yours, theirs));
    tab_show(pane_->tab + 1);
    panel_focus(false);
    i64 first = -1;
    for (size_t k = 0; k < d->merge->m->chunks.size() && first < 0; ++k)
        if (d->merge->m->chunks[k].kind == GitMerge::Chunk::kConflict) first = static_cast<i64>(k);
    git_merge_lay(*d, first);
    const u32 open = d->merge->m->open();
    notify(name + ": " + (open ? std::to_string(open) + (open == 1 ? " conflict" : " conflicts") + " to settle; Cmd+S saves, closing the tab hands it back" : std::string("no conflicts; Cmd+S saves")));
    return d->id;
}

// The merge laid out (again) as wide as the split, the cursor where it was,
// or at the first row of chunk `chunk`.
void App::git_merge_lay(Doc& d, i64 chunk) {
    MergeView& mv = *d.merge;
    if (!mv.m) return;
    Pane* where = nullptr;
    find_doc(d.id, &where);
    const Pane& at = where ? *where : *pane_;
    const u32 cols = text_cols(at, pane_font(at).cell_w(), minimap_px(at));
    GitMergeView view;
    merge_view(*mv.m, cols, d.ed.tab_width, &view);
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    mv.cols = cols;
    mv.chunk_of_row = std::move(view.chunk_of_row);
    d.measurer = {};  // (it may be reading the text that goes)
    if (cfg_.modal && where == pane_ && pane_->doc == &d) {  // (Visual mode's ends are in the text that goes)
        vim_attach();
        if (vim_->visual()) {
            vim_->keys(d.ed, "<Esc>");
            vim_after(Vim::kHandled);
        }
    }
    d.ed.open_bytes({}, view.text);
    d.ed.mark_saved();
    auto h = std::make_unique<Highlights>();
    h->base = 0;
    h->end = view.text.size();
    h->off = std::move(view.off);
    h->style = std::move(view.style);
    h->seal();
    d.marks = std::move(h);
    d.style_bits[1] = kInkAdded << kCellInkShift;
    d.style_bits[2] = kInkDiagnostic << kCellInkShift;
    d.style_bits[3] = kInkAccent << kCellInkShift;
    d.style_bits[4] = kInkMuted << kCellInkShift;
    d.widest_rev = d.indent_rev = ~0ull;
    git_colour_code(d, std::move(view.codes), std::move(view.runs), false, mv.rel);
    u64 to = std::min<u64>(row, d.ed.buf.line_count() - 1);
    if (chunk >= 0)
        for (size_t r = 0; r < mv.chunk_of_row.size(); ++r)
            if (mv.chunk_of_row[r] == static_cast<u32>(chunk)) {
                to = r;
                break;
            }
    d.ed.move_to(d.ed.buf.line_start(to), false);
    if (where) {
        where->cache_rev = ~0ull;
        if (where->doc == &d) {
            Pane* const keep = pane_;
            pane_ = where;
            scroll_to_cursor();
            pane_ = keep;
        }
    }
    dirty_ = true;
}

bool App::git_merge_key(const SDL_KeyboardEvent& k) {
    Doc& d = *pane_->doc;
    MergeView& mv = *d.merge;
    if ((k.mod & kPrimaryMod) && k.key == SDLK_S) {
        git_merge_save();
        term_drop_text_ = true;
        return true;
    }
    if (!mv.m || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    if (cfg_.modal) {  // (not while a command or a search is typed)
        vim_attach();
        const Vim::Mode m = vim_->mode();
        if (m == Vim::kCommand || m == Vim::kInsert || m == Vim::kReplace || vim_->awaiting_char() || !vim_->showcmd().empty()) return false;
    }
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    using C = GitMerge::Chunk;
    switch (k.key) {
        case SDLK_T: git_merge_take(C::kTakeTheirs, false); break;
        case SDLK_Y: git_merge_take(C::kTakeYours, false); break;
        case SDLK_B: git_merge_take(shift ? C::kTakeTheirsYours : C::kTakeYoursTheirs, false); break;
        case SDLK_E: git_merge_take(C::kTakeEach, false); break;
        case SDLK_X: git_merge_take(C::kOpen, false); break;
        case SDLK_A: git_merge_take(C::kTakeEach, true); break;
        case SDLK_RIGHTBRACKET:
        case SDLK_LEFTBRACKET: {  // to the next conflict, or the one before
            if (shift) return false;
            const u64 row = d.ed.buf.line_of(d.ed.cursor());
            const u32 here = row < mv.chunk_of_row.size() ? mv.chunk_of_row[row] : ~0u;
            const std::vector<C>& cs = mv.m->chunks;
            i64 to = -1;
            if (k.key == SDLK_RIGHTBRACKET) {
                for (size_t c = here == ~0u ? 0 : here + 1; c < cs.size() && to < 0; ++c)
                    if (cs[c].kind == C::kConflict) to = static_cast<i64>(c);
            } else {
                for (size_t c = here == ~0u ? 0 : here; c-- > 0 && to < 0;)
                    if (cs[c].kind == C::kConflict) to = static_cast<i64>(c);
            }
            if (to < 0) break;
            for (size_t r = 0; r < mv.chunk_of_row.size(); ++r)
                if (mv.chunk_of_row[r] == static_cast<u32>(to)) {
                    if (cfg_.modal && vim_->visual()) {
                        vim_->keys(d.ed, "<Esc>");
                        vim_after(Vim::kHandled);
                    }
                    d.ed.move_to(d.ed.buf.line_start(r), false);
                    scroll_to_cursor();
                    break;
                }
            break;
        }
        default: return false;
    }
    term_drop_text_ = true;  // (the letter is not typed after it)
    dirty_ = true;
    return true;
}

// The conflict at the cursor taken as `take` (or, all_simple, each side's
// changes in every simple conflict still open).
void App::git_merge_take(u8 take, bool all_simple) {
    Doc& d = *pane_->doc;
    if (!d.merge || !d.merge->m) return;
    MergeView& mv = *d.merge;
    using C = GitMerge::Chunk;
    if (all_simple) {
        u32 n = 0;
        for (C& c : mv.m->chunks)
            if (c.kind == C::kConflict && c.simple && c.take == C::kOpen) c.take = C::kTakeEach, ++n;
        if (n == 0) return notify("No simple conflicts to resolve");
        git_merge_lay(d, -1);
        return;
    }
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    const u32 at = row < mv.chunk_of_row.size() ? mv.chunk_of_row[row] : ~0u;
    if (at == ~0u || mv.m->chunks[at].kind != C::kConflict) return notify("No conflict at the cursor");
    C& c = mv.m->chunks[at];
    if (take == C::kTakeEach && !c.simple) return notify("Both sides changed the same lines here");
    c.take = static_cast<C::Take>(take);
    git_merge_lay(d, at);
}

// The result written to the file; staged once no conflict is open.
void App::git_merge_save() {
    Doc& d = *pane_->doc;
    if (!d.merge || !d.merge->m) return;
    const MergeView& mv = *d.merge;
    std::string err;
    if (!fs_write(mv.full, mv.m->result(), &err)) return notify("Cannot write " + mv.rel + ": " + err);
    reload_changed();  // (the file, where it is open)
    const u32 open = mv.m->open();
    if (mv.alone) return notify(open ? "Saved " + mv.rel + ", with " + std::to_string(open) + (open == 1 ? " conflict" : " conflicts") + " open" : "Saved " + mv.rel);
    if (open) return notify("Saved, with " + std::to_string(open) + (open == 1 ? " conflict" : " conflicts") + " open: not staged");
    GitUi& g = *gitui_;
    g.m().busy = "Stage";
    g.m().note.clear();
    git_->run({"add", "--", mv.rel}, "Stage");
    ++git_gen_;
    notify("Saved and staged " + mv.rel);
}

// The merge tab in front, for the tests: each chunk that is a change (its
// kind and what is taken), and how many conflicts are open.
std::string App::git_merge_dump() {
    const Doc& d = *pane_->doc;
    if (!d.merge || !d.merge->m) return "no merge";
    static const char* const kKind[] = {"same", "yours", "theirs", "both", "conflict"};
    static const char* const kTake[] = {"open", "theirs", "yours", "yours+theirs", "theirs+yours", "each"};
    std::string out;
    for (const GitMerge::Chunk& c : d.merge->m->chunks) {
        if (c.kind == GitMerge::Chunk::kSame) continue;
        out += (out.empty() ? "" : " ") + std::string(kKind[c.kind]);
        if (c.kind == GitMerge::Chunk::kConflict) out += std::string(c.simple ? "(simple)" : "") + ":" + kTake[c.take];
    }
    return out + " | open " + std::to_string(d.merge->m->open());
}

// ---------------------------------------------------------------- comparing with a revision

// "Git: Compare the file with…": the file in front against a branch, a tag
// or a commit chosen from a list (the branches, the tags, then the
// history's commits, newest first), in a diff tab: what the file has now
// that it had there. (What is typed and is none of them, a revision git
// knows, is compared with as it is.)
void App::git_compare_pick() {
    GitUi& g = *gitui_;
    if (!cfg_.git || !g.m().status.repo) return notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    Doc& d = *pane_->doc;
    if (d.ed.path.empty() || d.gitview || d.term || d.prof || d.loading) return notify("Not a file in the repository");
    const std::string rel = in_repo(g.m().status.root, full_path(d.ed.path));
    if (rel.empty()) return notify("Not in the repository");
    std::vector<std::string> revs, rows;
    for (const GitBranch& b : g.m().branches) {
        if (b.current) continue;
        revs.push_back(b.name);
        rows.push_back(b.name + "  \xC2\xB7 " + (b.remote ? "remote branch" : "branch"));
    }
    for (const std::string& t : g.m().tags) {
        revs.push_back(t);
        rows.push_back(t + "  \xC2\xB7 tag");
    }
    for (const GitCommit& c : g.m().log) {
        revs.push_back(c.full.empty() ? c.hash : c.full);
        rows.push_back(c.hash + "  " + c.subject + "  \xC2\xB7 " + c.author + ", " + c.when);
    }
    revs.push_back("HEAD");
    rows.push_back("HEAD  \xC2\xB7 the last commit");
    const std::string name(name_of(rel));
    find_choose_item("Compare " + name + " with", std::move(rows), [this, revs, rel, name](int i) {
        if (i < 0 || static_cast<size_t>(i) >= revs.size()) return;
        git_compare(revs[static_cast<size_t>(i)], rel);
    });
    find_take_typed([this, rel](const std::string& typed) {
        const size_t a = typed.find_first_not_of(" \t"), b = typed.find_last_not_of(" \t");
        if (a != std::string::npos) git_compare(typed.substr(a, b + 1 - a), rel);
    });
}

// "Git: Merge another branch…", "Switch branch…", "Rebase onto branch…":
// the branches listed, local ones first (a name not listed may be typed).
void App::git_branch_pick(const std::string& prompt, std::string_view action) {
    GitUi& g = *gitui_;
    std::vector<std::string> names, rows;
    for (const bool remote : {false, true})
        for (const GitBranch& b : g.m().branches) {
            if (b.current || b.remote != remote) continue;
            names.push_back(b.name);
            rows.push_back(b.name + "  \xC2\xB7 " + (b.remote ? "remote branch" : "branch"));
        }
    const std::string act(action);
    auto go = [this, act](const std::string& name) {
        if (name.empty()) return;
        panel_show_git();
        git_command(act, name);
    };
    if (names.empty()) return find_choose(kFindInput, prompt, {}, go);
    find_choose_item(prompt, std::move(rows), [names, go](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) go(names[static_cast<size_t>(i)]);
    });
    find_take_typed([go](const std::string& typed) {
        const size_t a = typed.find_first_not_of(" \t"), b = typed.find_last_not_of(" \t");
        if (a != std::string::npos) go(typed.substr(a, b + 1 - a));
    });
}

void App::git_compare(const std::string& rev, const std::string& rel) {
    const std::string shown = rev.size() == 40 ? rev.substr(0, 10) : rev;
    git_open_view({"diff", "--no-ext-diff", "--src-prefix=a/", "--dst-prefix=b/", rev, "--", rel}, std::string(name_of(rel)) + " (against " + shown + ")", kViewOther, rel);
}

// ---------------------------------------------------------------- the project's diff

// "Git: Compare the project with…" (every file as it is against a branch,
// a tag or a commit) or, `branch`, "Git: Compare the branch with…" (what
// the branch checked out has committed since it left the one picked).
void App::git_project_pick(bool branch) {
    GitUi& g = *gitui_;
    if (!cfg_.git || !g.m().status.repo) return notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    std::vector<std::string> revs, rows;
    // (the branch it follows first, for a branch: what it is most often compared with)
    const std::string up = g.m().status.upstream;
    if (branch && !up.empty()) {
        revs.push_back(up);
        rows.push_back(up + "  \xC2\xB7 the branch it follows");
    }
    for (const GitBranch& b : g.m().branches) {
        if (b.current || (branch && b.name == up)) continue;
        revs.push_back(b.name);
        rows.push_back(b.name + "  \xC2\xB7 " + (b.remote ? "remote branch" : "branch"));
    }
    for (const std::string& t : g.m().tags) {
        revs.push_back(t);
        rows.push_back(t + "  \xC2\xB7 tag");
    }
    if (!branch) {
        for (const GitCommit& c : g.m().log) {
            revs.push_back(c.full.empty() ? c.hash : c.full);
            rows.push_back(c.hash + "  " + c.subject + "  \xC2\xB7 " + c.author + ", " + c.when);
        }
        revs.push_back("HEAD");
        rows.push_back("HEAD  \xC2\xB7 the last commit (every change not committed)");
    }
    const std::string here = g.m().status.branch.empty() ? std::string("HEAD") : g.m().status.branch;
    find_choose_item(branch ? "Compare " + here + " with" : std::string("Compare the project with"), std::move(rows), [this, revs, branch](int i) {
        if (i >= 0 && static_cast<size_t>(i) < revs.size()) git_project_diff(revs[static_cast<size_t>(i)], branch);
    });
    find_take_typed([this, branch](const std::string& typed) {
        const size_t a = typed.find_first_not_of(" \t"), b = typed.find_last_not_of(" \t");
        if (a != std::string::npos) git_project_diff(typed.substr(a, b + 1 - a), branch);
    });
}

// The diff tab of the whole project: the files changed, then their hunks.
// Enter on a file's line goes to its diff; on a hunk's line, to the file
// at that line.
void App::git_project_diff(const std::string& rev, bool branch) {
    GitUi& g = *gitui_;
    if (!cfg_.git || !g.m().status.repo) return notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    const std::string shown = rev.size() == 40 ? rev.substr(0, 10) : rev;
    const std::string here = g.m().status.branch.empty() ? std::string("HEAD") : g.m().status.branch;
    std::vector<std::string> args = {"diff", "--no-ext-diff", "--src-prefix=a/", "--dst-prefix=b/", "--patch-with-stat", branch ? rev + "...HEAD" : rev, "--"};
    const std::string title = branch ? here + " since " + shown + " (branch)" : rev == "HEAD" ? std::string("All changes") : "Project (against " + shown + ")";
    git_open_view(std::move(args), title, kViewOther, {});
}

// Enter in a diff tab of more than one file: on a line of its list of
// files, that file's diff in it; on a hunk's line, the file at that line
// (as it is now: its new side's line, or for a line taken away, the line
// after where it was).
bool App::git_view_goto_file(Doc& d) {
    if (!d.gitview || !d.gitview->diff || !d.gitview->source) return false;
    GitView& v = *d.gitview;
    const std::string& text = *v.source;
    const std::vector<u64>& off = v.diff->line_off;
    auto line_at = [&](u32 l) -> std::string_view {
        if (l + 1 >= off.size()) return {};
        std::string_view s(text.data() + off[l], off[l + 1] - off[l]);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.remove_suffix(1);
        return s;
    };
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    const u32 l = v.diff_line(row);
    if (l == ~0u) return false;
    const int h = v.diff->hunk_at(l);
    const std::string root = gitui_->m().status.root;
    if (h < 0) {  // a line of the list of files (" path | 3 ++-"): that file's diff, below
        const std::string_view s = line_at(l);
        const size_t bar = s.find(" | ");
        if (bar == std::string_view::npos) return false;
        std::string_view name = s.substr(0, bar);
        while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
        while (!name.empty() && name.back() == ' ') name.remove_suffix(1);
        if (name.empty()) return false;
        for (const GitDiff::Hunk& hk : v.diff->hunks) {
            const std::string_view head = line_at(hk.head0);
            const bool shortened = name.starts_with("...");  // (a long path cut at its start)
            const std::string_view tail = shortened ? name.substr(3) : name;
            if (!head.starts_with("diff --git ") || !(head.ends_with(std::string(" b/") + std::string(tail)) || (shortened && head.ends_with(tail)))) continue;
            d.ed.move_to(d.ed.buf.line_start(std::min<u64>(v.row_of(hk.first), d.ed.buf.line_count() - 1)), false);
            scroll_to_cursor();
            dirty_ = true;
            return true;
        }
        return false;
    }
    const GitDiff::Hunk& hk = v.diff->hunks[static_cast<size_t>(h)];
    std::string path;
    for (u32 k = hk.head0; k < hk.head1; ++k)
        if (const std::string_view s = line_at(k); s.starts_with("+++ ")) path = std::string(s.substr(4));
    if (path == "/dev/null") return notify("That file is taken away: nothing to open"), true;
    if (path.starts_with("b/") && (fs_kind(root + "/" + path) != 1 || fs_kind(root + "/" + path.substr(2)) == 1)) path = path.substr(2);
    if (path.empty()) return false;
    u32 n = hk.new_start ? hk.new_start : 1;
    for (u32 k = hk.first + 1; k < l && k < hk.last; ++k) {
        const std::string_view s = line_at(k);
        if (s.empty() || s[0] == ' ' || s[0] == '+') ++n;
    }
    remember_place();
    go_to_place(root + "/" + path, n, 0);
    return true;
}

// ---------------------------------------------------------------- a file's history

// The commits that changed the file in front (followed through renames),
// or the lines chosen in it (the cursor's, if none: as git log -L finds
// them in the commits before), each with its change, in a diff tab. Enter
// on a commit there shows all of it.
void App::git_history(bool lines) {
    GitUi& g = *gitui_;
    if (!cfg_.git || !g.m().status.repo) return notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    Doc& d = *pane_->doc;
    if (d.ed.path.empty() || d.gitview || d.term || d.prof || d.loading) return notify("Not a file in the repository");
    const std::string rel = in_repo(g.m().status.root, full_path(d.ed.path));
    if (rel.empty()) return notify("Not in the repository");
    std::vector<std::string> args{"log", "--pretty=medium", "--no-ext-diff"};
    std::string title = std::string(name_of(rel));
    if (lines) {
        const u64 a = std::min(d.ed.cursor(), d.ed.anchor()), b = std::max(d.ed.cursor(), d.ed.anchor());
        const u64 first = d.ed.buf.line_of(a);
        u64 last = d.ed.buf.line_of(b);
        if (last > first && b == d.ed.buf.line_start(last)) --last;  // (a selection to the start of a line ends on the line before)
        return git_history_of(d, first, last);
    } else {
        args.insert(args.end(), {"--follow", "--patch", "--", rel});
        title += " (history)";
    }
    git_open_view(std::move(args), title, kViewOther, {});
}

void App::git_history_of(const Doc& d, u64 first, u64 last) {
    GitUi& g = *gitui_;
    if (!cfg_.git || !g.m().status.repo) return notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    if (d.ed.path.empty()) return notify("Not a file in the repository");
    const std::string rel = in_repo(g.m().status.root, full_path(d.ed.path));
    if (rel.empty()) return notify("Not in the repository");
    std::vector<std::string> args{"log", "--pretty=medium", "--no-ext-diff"};
    const std::string span = std::to_string(first + 1) + "," + std::to_string(last + 1);
    args.push_back("-L" + span + ":" + rel);
    const std::string title = std::string(name_of(rel)) + ":" + std::to_string(first + 1) + (last > first ? "-" + std::to_string(last + 1) : std::string()) + " (history)";
    git_open_view(std::move(args), title, kViewOther, {});
}

// A web link to the lines chosen (the cursor's, if none) as the commit
// checked out has them, on the server origin is on (GitHub, GitLab,
// Bitbucket, Gitea and the like: see permalink()), put on the clipboard.
// In a blame tab, as that tab's commit has them. Said with the link, and
// with what may make it show other lines: changes since the commit, or a
// commit the server does not have yet.
void App::git_permalink() {
    GitUi& g = *gitui_;
    if (!cfg_.git || !g.m().status.repo) return notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    const GitStatus& st = g.m().status;
    Doc& d = *pane_->doc;
    std::string rel = d.blame_at.empty() ? std::string() : d.blame_rel;
    std::string sha = d.blame_at.empty() ? st.head_full : d.blame_at;
    if (rel.empty()) {
        if (d.ed.path.empty() || d.gitview || d.term || d.loading) return notify("Not a file in the repository");
        rel = in_repo(st.root, full_path(d.ed.path));
    }
    if (rel.empty()) return notify("Not in the repository");
    if (sha.empty()) return notify("Nothing committed yet");
    std::string url = st.origin;
    if (url.empty()) return notify("No remote called origin to link to");
    const u64 a = std::min(d.ed.cursor(), d.ed.anchor()), b = std::max(d.ed.cursor(), d.ed.anchor());
    const u32 first = static_cast<u32>(d.ed.buf.line_of(a));
    u32 last = static_cast<u32>(d.ed.buf.line_of(b));
    if (last > first && b == d.ed.buf.line_start(last)) --last;  // (a selection to the start of a line ends on the line before)
    const std::string forge = git_forge();
    const std::string link = permalink(url, forge, sha, rel, first + 1, last + 1);
    if (link.empty()) return notify("Cannot make a web address of origin's URL (" + url + ")", 1);
    if (win_) SDL_SetClipboardText(link.c_str());
    std::string note;
    if (d.blame_at.empty()) {
        for (const GitHunk& h : d.hunks)
            if (h.line <= last && h.line + std::max<u32>(h.count, 1) > first) note = " (these lines have changed since the commit: the link shows them as it has them)";
        if (note.empty() && st.ahead > 0) note = " (the commit is not on the server until it is pushed)";
    }
    // (A server blit cannot tell the kind of from its name: the link is in
    // GitHub's form, the commonest, and how to say otherwise is said.)
    const std::string host = forge_host(url);
    if (note.empty() && cfg_.git_forge == "auto" && !forge_named(url) && std::ranges::none_of(cfg_.git_forges, [&](const auto& f) { return f.first == host; }))
        note = " (" + host + " is taken for a GitHub server: if it is GitLab's, Gitea's or Bitbucket's, say so with git.forges[\"" + host + "\"] = \"gitlab\" in init.lua)";
    notify("Copied " + link + note);
}

// The commit a line of a history tab (or any log with patches) is in: the
// last "commit <hash>" at or above it.
std::string App::git_commit_at(const Doc& d) {
    if (!d.gitview || !d.gitview->source || !d.gitview->diff) return {};
    const GitView& v = *d.gitview;
    const std::string& text = *v.source;
    const std::vector<u64>& off = v.diff->line_off;
    u32 line = ~0u;  // (the cursor's row, or the nearest above that shows a line of the diff)
    for (u64 r = d.ed.buf.line_of(d.ed.cursor()) + 1; r-- > 0 && line == ~0u;) line = v.diff_line(r);
    if (line == ~0u) return {};
    for (u32 l = line + 1; l-- > 0;) {
        if (l + 1 >= off.size()) continue;
        const std::string_view s(text.data() + off[l], off[l + 1] - off[l]);
        if (!s.starts_with("commit ")) continue;
        size_t n = 7;
        while (n < s.size() && std::isxdigit(static_cast<unsigned char>(s[n]))) ++n;
        if (n >= 7 + 7) return std::string(s.substr(7, n - 7));
    }
    return {};
}

// ---------------------------------------------------------------- blame, further

// The commit that last changed the cursor's line, shown in a tab (as a
// commit of History is). With no blame of the text as it is yet, blame is
// turned on and the commit shown when it comes.
void App::git_blame_commit() {
    GitUi& g = *gitui_;
    Doc& d = *pane_->doc;
    if (!cfg_.git || !g.m().status.repo) return notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    if (d.blame_at.empty() && (d.ed.path.empty() || d.gitview || d.term || d.read_only)) return notify("Not a file in the repository");
    d.blame_then = d.ed.buf.line_of(d.ed.cursor());
    d.blame_then_do = 1;
    if (d.blame && d.blame_rev == d.ed.revision()) return git_blame_then(d);
    d.blame_on = true;
    pane_->cache_rev = ~0ull;
    dirty_ = true;
}

// The file as the parent of the commit that last changed the cursor's line
// had it, blamed, in a tab, the cursor on that line's place there: blame
// before that commit. In such a tab, again from there.
void App::git_blame_back() {
    GitUi& g = *gitui_;
    Doc& d = *pane_->doc;
    if (!cfg_.git || !g.m().status.repo) return notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    if (d.blame_at.empty() && (d.ed.path.empty() || d.gitview || d.term || d.read_only)) return notify("Not a file in the repository");
    d.blame_then = d.ed.buf.line_of(d.ed.cursor());
    d.blame_then_do = 2;
    if (d.blame && d.blame_rev == d.ed.revision()) return git_blame_then(d);
    d.blame_on = true;
    pane_->cache_rev = ~0ull;
    dirty_ = true;
}

// What was asked of a line's blame, now that it is here.
void App::git_blame_then(Doc& d) {
    const u64 line = d.blame_then;
    const u8 what = d.blame_then_do;
    d.blame_then = ~0ull;
    d.blame_then_do = 0;
    if (!d.blame || line >= d.blame->lines.size()) return notify("No blame for that line");
    const GitBlame::Commit& c = d.blame->commits[d.blame->lines[line]];
    if (c.hash.find_first_not_of('0') == std::string::npos) return notify("That line is not committed yet");
    const std::string shown = c.hash.substr(0, 10);
    if (what == 1) {
        git_open_view({"show", "--stat", "--patch", "--no-ext-diff", c.hash}, shown, kViewOther, {});
        return;
    }
    if (c.previous.empty()) return notify("That line came in with " + shown + ", the first commit of the file: nothing before it");
    const u32 orig = line < d.blame->orig.size() ? d.blame->orig[line] : 0;
    git_blame_open(c.previous, c.previous_path.empty() ? c.path : c.previous_path, orig ? orig - 1 : 0);
}

// A blame tab: a file as a commit had it (`rel`, its name there), blamed,
// the cursor on `line` (from 0). One already open of the same is shown.
// Enter shows the commit that last changed the line there; "Git: Blame
// the line's commit's parent" goes back again.
void App::git_blame_open(const std::string& rev, const std::string& rel, u32 line, bool blame) {
    const std::string shown = rev.size() == 40 ? rev.substr(0, 10) : rev;
    const std::string title = std::string(name_of(rel)) + " at " + shown + (blame ? " (blame)" : "");
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i) {
            Doc& d = *p->docs[i];
            if (d.blame_at != rev || d.blame_rel != rel) continue;
            if (blame) d.blame_on = true;
            focus_pane(p.get());
            tab_show(i);
            panel_focus(false);
            d.ed.move_to(d.ed.buf.line_start(std::min<u64>(line, d.ed.buf.line_count() - 1)), false);
            scroll_to_cursor();
            return;
        }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = title;
    d->read_only = true;
    d->blame_at = rev;
    d->blame_rel = rel;
    d->blame_on = blame;
    d->goto_line = line;
    tab_show(pane_->tab + 1);
    panel_focus(false);
    git_->text(d->id, {"show", rev + ":" + rel}, {});
    dirty_ = true;
}

// ---------------------------------------------------------------- doing things


// ---------------------------------------------------------------- in the text view

// Who last changed the cursor's line, after the end of that line. (And in
// a diff tab, the key for the hunk the cursor is in; and the box a change's
// mark offers.)
void App::git_note(FrameDesc& fd) {
    GitUi& g = *gitui_;
    git_offer_layout(fd);
    git_before_layout(fd);
    git_view_note(fd);
    const Doc& d = *pane_->doc;
    if (!blame_shown(d) || focus_view_ >= fd.view_count || !d.blame || d.blame_rev != d.ed.revision() || panel_has_keyboard()) return;
    GridSpec& grid = fd.views[focus_view_].grid;
    if (!grid.notes.empty() || pane_->cur_line >= d.blame->lines.size()) return;  // (a problem's message has the line already)
    const GitBlame::Commit& c = d.blame->commits[d.blame->lines[pane_->cur_line]];
    const u64 key = (d.id * 1000003 + d.blame_gen) * 1000003 + pane_->cur_line + (static_cast<u64>(font_->generation()) << 48);
    if (key != g.note_key) {
        g.note_key = key;
        std::string text = c.time ? c.author + ", " + relative_age(c.time, static_cast<i64>(std::time(nullptr))) + " \xC2\xB7 " + c.summary : c.author;
        text = fit_text(text, 120);
        TextBox box;
        box.resize(width_of(text), 1);
        put(box, *font_, 0, 0, text, ink::kMuted);  // (upright: the font's italic may be a script)
        g.note_cells = std::move(box.cells);
    }
    const u64 start = d.ed.buf.line_start(pane_->cur_line);
    g.blame_note = {pane_->cur_line, d.ed.col_between(start, d.ed.line_end(pane_->cur_line)) + 4, g.note_cells.data(), static_cast<u32>(g.note_cells.size())};
    grid.notes = {&g.blame_note, 1};
}

// ---------------------------------------------------------------- the Git tab










// History as the Git tab draws it: each commit's lanes, what points at it
// and its subject, a line each (for the tests).
std::string App::git_searched() const { return gitui_->m().log_find; }
std::string App::git_upstream() const { return gitui_->m().status.upstream; }

// ---------------------------------------------------------------- the Git tab's own (gitpanel.hpp)

void App::git_follow() { gitui_->panel.git_follow(); }
void App::git_do(u32 action, const std::string& arg) { gitui_->panel.git_do(action, arg); }
void App::git_command(std::string_view name, const std::string& arg) { gitui_->panel.git_command(name, arg); }
void App::git_rows() { gitui_->panel.git_rows(); }
void App::git_panel_draw(TextBox& box, bool focused) { gitui_->panel.git_panel_draw(box, focused); }
bool App::git_panel_key(const SDL_KeyboardEvent& k) { return gitui_->panel.git_panel_key(k); }
bool App::git_panel_text(std::string_view text) { return gitui_->panel.git_panel_text(text); }
void App::git_panel_click(int row, int col, const SDL_MouseButtonEvent& b) { gitui_->panel.git_panel_click(row, col, b); }
void App::git_panel_wheel(float dy) { gitui_->panel.git_panel_wheel(dy); }
void App::git_message_changed() { gitui_->panel.git_message_changed(); }
std::string App::git_graph_dump() { return gitui_->panel.git_graph_dump(); }
std::string App::git_field_dump() { return gitui_->panel.git_field_dump(); }
std::string App::git_note_dump() { return gitui_->panel.git_note_dump(); }


// What git has told the editor, on one line (for the tests).
// "Bisect run…": a task of the folder's (run from its folder, as the Build
// tab runs it) or a command typed; then what decides: its exit status, as
// git bisect run takes it (0 good, 125 skipped, else bad), or the benchmark
// results it writes, compared with a run kept beside the project (a commit
// bad where any benchmark is slower beyond the noise; a run that fails, or
// writes none, skipped).
void App::git_bisect_pick() {
    const GitStatus& st = gitui_->m().status;
    if (!st.repo || !st.bisect.on) return;
    std::vector<std::string> lines, rows;
    const std::string folder = panel_root() ? *panel_root() : default_workdir();
    // (From the top of the repository, where git bisect run runs: the folder's place in it.)
    std::string from = folder.starts_with(st.root + "/") ? folder.substr(st.root.size() + 1) : std::string();
    const TaskVars vars = build_vars();
    for (const BuildTask& t : builds().build_tasks()) {
        if (t.config || t.cmd.empty() || !t.action.empty() || t.keys || !t.choices.empty() || t.foreign) continue;
        std::string dir = from;
        if (!t.cwd.empty()) dir += (dir.empty() ? "" : "/") + t.cwd;
        std::string line = dir.empty() ? std::string() : "cd " + sh_word(dir) + " && ";
        if (!t.setup.empty()) line += t.setup + " && ";
        lines.push_back(line + with_vars(t.cmd, vars));
        rows.push_back(t.name + "  \xC2\xB7 " + t.cmd);
    }
    rows.push_back("A command\xE2\x80\xA6");
    auto decide = [this, from](std::string line) {
        find_choose_item("Bisect run: what decides", {"Its exit status (0 good, 125 skip, any other bad)", "Its benchmark results, against a run kept\xE2\x80\xA6"},
                         [this, from, line](int i) {
            if (i == 0) return gitui_->panel.git_command("bisectrun", line);
            if (i != 1) return;
            const std::string root = gitui_->m().status.root;
            if (is_remote(root)) return notify("Benchmark results decide a bisect only of a repository on this machine", 1);
            const std::string dir = project_state(panel_root() ? *panel_root() : default_workdir(), "bench");
            std::vector<std::string> kept;
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir && (e.name.ends_with(".json") || e.name.ends_with(".jsonl"))) kept.push_back(dir + "/" + e.name);
            std::ranges::sort(kept, std::greater<>());
            std::vector<std::string> names;
            for (const std::string& k : kept) names.push_back(k.substr(k.rfind('/') + 1));
            names.push_back("A file\xE2\x80\xA6");
            auto results = [this, from, line](std::string base) {
                find_choose(kFindInput, "The benchmark results it writes (a file, from the folder)", {}, [this, from, line, base](const std::string& typed) {
                    if (typed.empty()) return;
                    const std::string file = typed[0] == '/' || from.empty() ? typed : from + "/" + typed;
                    gitui_->panel.git_command("bisectrun", sh_word(program_path()) + " --bisect-bench " + sh_word(base) + " " + sh_word(file) + " sh -c " + sh_word(line));
                });
            };
            find_choose_item("The base: a run kept", std::move(names), [this, kept, results](int k) {
                if (k < 0) return;
                if (static_cast<size_t>(k) < kept.size()) return results(kept[static_cast<size_t>(k)]);
                find_choose(kFindInput, "The base (a file of benchmark results)", {}, [this, results](const std::string& typed) {
                    if (typed.empty()) return;
                    results(typed[0] == '/' ? typed : (panel_root() ? *panel_root() : default_workdir()) + "/" + typed);
                });
            });
        });
    };
    find_choose_item("Bisect run with", std::move(rows), [this, lines, decide](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) < lines.size()) return decide(lines[static_cast<size_t>(i)]);
        find_choose(kFindInput, "The command (run by sh at the top of the repository)", {}, [decide](const std::string& typed) {
            if (!typed.empty()) decide(typed);
        });
    });
}

std::string App::git_dump() {
    const GitUi& g = *gitui_;
    if (!g.m().status.repo) return g.m().status.missing.empty() ? "no repository" : "no repository: " + g.m().status.missing;
    std::string out = g.m().status.branch.empty() ? "(no branch)" : g.m().status.branch;
    if (g.m().status.ahead) out += " +" + std::to_string(g.m().status.ahead);
    if (g.m().status.behind) out += " -" + std::to_string(g.m().status.behind);
    if (g.m().status.merging) out += " merging";
    if (g.m().status.rebasing) out += " rebasing";
    if (g.m().status.picking) out += " cherry-picking";
    auto list = [&](const char* label, auto&& wanted, auto&& letter) {
        std::string s;
        for (const GitEntry& e : g.m().status.entries)
            if (wanted(e)) s += std::string(" ") + letter(e) + ":" + e.path;
        if (!s.empty()) out += std::string(" | ") + label + s;
    };
    list("conflicts", [](const GitEntry& e) { return e.conflict; }, [](const GitEntry&) { return 'U'; });
    list("staged", [](const GitEntry& e) { return e.staged(); }, [](const GitEntry& e) { return e.index; });
    list("changes", [](const GitEntry& e) { return e.unstaged(); }, [](const GitEntry& e) { return e.index == '?' ? '?' : e.work; });
    if (!g.m().stashes.empty()) {
        out += " | stashes";
        for (const GitStash& st : g.m().stashes) out += " \"" + st.subject + "\"";
    }
    out += " | branches";
    for (const GitBranch& b : g.m().branches) out += std::string(" ") + (b.current ? "*" : "") + b.name;
    if (!g.m().tags.empty()) {
        out += " | tags";
        for (const std::string& t : g.m().tags) out += " " + t;
    }
    if (g.m().worktrees.size() > 1) {
        out += " | worktrees";
        for (const GitWorktree& w : g.m().worktrees) out += " " + (w.branch.empty() ? std::string("(detached)") : w.branch) + "@" + std::string(name_of(w.path));
    }
    if (!g.m().submodules.empty()) {
        out += " | submodules";
        for (const GitSubmodule& m : g.m().submodules) out += std::string(" ") + (m.state == ' ' ? "" : std::string(1, m.state)) + m.path;
    }
    if (const GitStatus::Bisect& b = g.m().status.bisect; b.on) {  // its marks, by the commits' subjects
        auto subject = [&](const std::string& hash) {
            for (const GitCommit& c : g.m().log)
                if (c.full == hash) return "\"" + c.subject + "\"";
            return hash.substr(0, 7);
        };
        out += " | bisect";
        if (!b.bad.empty()) out += " bad " + subject(b.bad);
        for (const std::string& h : b.good) out += " good " + subject(h);
        for (const std::string& h : b.skip) out += " skip " + subject(h);
        out += " left " + std::to_string(b.left);
    }
    out += " | commits " + std::to_string(g.m().log.size());
    if (!g.m().log_of.empty()) out += " of " + g.m().log_of;
    if (!g.m().log_find.empty()) out += " found \"" + g.m().log_find + "\"";
    if (!g.m().log.empty()) out += " \"" + g.m().log[0].subject + "\"";
    const Doc& d = *pane_->doc;
    if (!d.blame_at.empty()) {  // a blame tab: whose version, and the cursor's line's blame
        out += " | blame tab " + (d.blame_at.size() == 40 ? d.blame_at.substr(0, 10) : d.blame_at) + ":" + d.blame_rel;
        if (d.blame && d.blame_rev == d.ed.revision() && pane_->cur_line < d.blame->lines.size()) {
            const GitBlame::Commit& c = d.blame->commits[d.blame->lines[pane_->cur_line]];
            out += " | blame " + c.author + ": " + c.summary;
        }
    }
    if (!d.ed.path.empty()) {
        out += " | lines";
        for (const GitHunk& h : d.hunks)
            out += " " + std::to_string(h.line + 1) + (h.kind == GitHunk::kAdded ? "+" : h.kind == GitHunk::kModified ? "~" : "-") + (h.count > 1 ? std::to_string(h.count) : "") +
                   (h.staged ? "s" : "");
        if (blame_shown(d) && d.blame && pane_->cur_line < d.blame->lines.size()) {  // (what shows: the note and the column)
            const GitBlame::Commit& c = d.blame->commits[d.blame->lines[pane_->cur_line]];
            out += " | blame " + (c.time ? c.author + ": " + c.summary : c.author);
        }
    }
    if (!g.m().note.empty()) out += " | note " + g.m().note;
    if (g.offer.open) {
        out += " | offer";
        for (u32 i = 0; i < g.offer.count; ++i)
            out += std::string(i ? ", " : " ") +
                   (g.offer.items[i] == kActStageHere ? "stage" : g.offer.items[i] == kActUnstageHere ? "unstage" : g.offer.items[i] == kActBeforeHere ? "old text" : g.offer.items[i] == kActRevertHere ? "revert" : "diff");
    }
    return out;
}

// The diff tab in front (for the tests): what it is, the hunk the cursor is
// in, then its lines, with what is coloured as added {+so+} and as taken
// away [-so-] (in two columns, within a changed line only what changed).
std::string App::git_view_dump() {
    const Doc& d = *pane_->doc;
    if (!d.gitview) return "no diff tab";
    const GitView& v = *d.gitview;
    const char* kinds[] = {"changes", "staged", "other"};
    std::string out = std::string(kinds[v.kind]) + " " + (v.path.empty() ? d.title : v.path) + (v.two ? ", two columns" : ", one column");
    const int hunk = v.hunk_at_row(d.ed.buf.line_of(d.ed.cursor()));
    out += ": " + std::to_string(v.diff ? v.diff->hunks.size() : 0) + " hunks, cursor " + (hunk < 0 ? std::string("in none") : "in " + std::to_string(hunk + 1));
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    size_t m = 0;
    u8 now = 0, open = 0;  // the style here, and the colour open in the line
    std::string line;
    auto set = [&](u8 st) {
        if (st == open) return;
        if (open) {
            while (line.ends_with(' ')) line.pop_back();
            line += open == 1 ? "+}" : "-]";
        }
        if (st) line += st == 1 ? "{+" : "[-";
        open = st;
    };
    for (size_t i = 0; i <= text.size(); ++i) {
        while (m < v.plain_off.size() && v.plain_off[m] <= i) now = v.plain_style[m++];
        if (i == text.size() || text[i] == '\n') {
            set(0);
            while (line.ends_with(' ')) line.pop_back();
            out += "\n" + line;
            line.clear();
            continue;
        }
        set(now == 1 || now == 2 ? now : 0);
        line += text[i];
    }
    while (out.ends_with("\n")) out.pop_back();
    return out;
}


}  // namespace blit
