// Git in the editor (appgit.hpp): the Git tab of the side panel (what has
// changed, a commit message, push and pull, stashes, branches, tags,
// history), the marks in the line numbers for lines changed since the last
// commit (and what a click on one offers), blame, and tabs that show a diff,
// in one column or two, whose hunks and lines can be staged. git itself runs
// on its own thread (git.cpp); this file asks it things and puts the answers
// on screen.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <thread>

#include <unistd.h>

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>

#include "amount.hpp"
#include "appgit.hpp"
#include "doc.hpp"
#include "jobqueue.hpp"
#include "build.hpp"
#include "config.hpp"
#include "conflictread.hpp"
#include "datafile.hpp"
#include "font.hpp"
#include "encoding.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "gitpanel.hpp"
#include "grammars.hpp"
#include "highlight.hpp"
#include "imagetabs.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "secretlook.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "syntax.hpp"
#include "texdata.hpp"
#include "textbox.hpp"
#include "treehost.hpp"
#include "vcs.hpp"
#include "wake.hpp"

namespace blit {

using namespace gitui;

namespace {

constexpr u64 kBlameAfterNs = 400'000'000;  // a blame is asked for this long after the text last changed
constexpr u64 kGitMaxBytes = 16u << 20;     // files larger than this are not compared or blamed

// A merge tab as wide as this has the common ancestor's column from the start.
constexpr u32 kFourColumns = 132;

// The first tab that fits shown, with the keyboard (its split's, not the
// panel's); null: none fits.
Doc* show_tab(LayoutAccess& layout, PanelHost& panels, BufferAccess& docs, const std::function<bool(const Doc&)>& fits) {
    Pane* in = nullptr;
    size_t at = 0;
    u64 id = 0;
    if (!layout.tab_where([&](const Doc& d) { return fits(d) && (id = d.id) != 0; }, &in, &at)) return nullptr;
    layout.tab_focus_at(in, at);
    panels.panel_focus(false);
    return docs.find_doc(id);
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
    std::string disk;        // the file as it was when it was merged, or last saved from here
    bool afresh = false;     // and it had been settled by hand, which the merge is without (Git::merge)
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
    bool edit = false;              // and that hunk opened to be edited
    int keep_hunk = -1;             // or to this hunk (after one was staged, the one after it is in its place)
    std::shared_ptr<const std::string> source;  // the diff as git printed it
    std::shared_ptr<const GitDiff> diff;
    std::vector<u32> left, right;   // two columns: the diff's lines each line of the tab shows
    std::vector<u32> plain_off;     // its colours as laid out, before its code's are put in (for the tests)
    std::vector<u8> plain_style;
    // The keys for the hunk the cursor is in, after its heading.
    std::vector<u32> note_cells;
    GridNote note;
    std::string note_said;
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
    u64 gen = 0;  // the document's buffer's generation (Buffer::current)
    std::atomic<bool> done{false};
    bool any = false;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<std::string> names;
};

struct GitFeature::Ui final : GitPanel::Host {
    GitFeature& git;
    GitPanel panel;
    std::vector<std::shared_ptr<CodeColours>> colouring;  // (worked out on the job queue, on its lane)
    JobLane colour{"git:colour"};
    GitModel& m() { return panel.model(); }
    const GitModel& m() const { return panel.model(); }

    // One more note on a view, beside those it has (the scroll bar's marks, folds').
    std::string note_said;  // (for the tests: the last frame's)
    void note_add(GridSpec& grid, const GridNote& note, std::string said) {
        note_said = std::move(said);
        notes.assign(grid.notes.begin(), grid.notes.end());
        notes.push_back(note);
        grid.notes = notes;
    }

    explicit Ui(GitFeature& g) : git(g), panel(*this, g.git_, g.gen_) {}

    TabLooks looks() override { return git.panels_.tab_looks(); }
    void redraw() override { git.status_.redraw(); }
    bool git_on() override { return git.workspace_.config().git; }
    int panel_px() override { return git.layout_.panel_px(); }
    u32 guide_inks() override { return git.frame_.guide_inks(); }
    std::string blame_keys() override { return git.input_.command_chord("Show or hide who changed each line (git blame)"); }  // (as init.lua's blit.keys may have changed it)
    bool mouse_at(int* px, int* py) override { return git.layout_.panel_mouse(px, py); }
    void notify(const std::string& text, int level) override { git.status_.notify(text, level); }
    bool confirm(const std::string& question, const char* yes) override { return git.status_.confirm(question, yes); }
    // (On a worker, on the machine the repository is on: secretlook.hpp.)
    bool secret_in_commit(const std::string& root, const Vcs& vcs, bool staged, std::function<void(const std::string&, const std::string&)> then) override {
        if (!git.workspace_.config().secret_scan || root.empty()) return false;
        std::string host, dir = root;
        if (is_remote(root) && !split_remote(root, &host, &dir)) return false;
        std::weak_ptr<Ui> ui = git.ui_;
        git.tasks_.job([host, root, dir, &vcs, staged, ui, then = std::move(then)](std::stop_token stop) mutable -> std::function<void()> {
            const SecretLook look = secret_look(host, root, dir, vcs, staged, stop);
            std::string said;
            if (!look.hits.empty())
                said = look.hits[0].rule + " in " + look.hits[0].path + ":" + std::to_string(look.hits[0].line) + " (" + look.hits[0].shown + ")" +
                       (look.hits.size() > 1 ? " and " + std::to_string(look.hits.size() - 1) + " more" : std::string());
            return [ui, then = std::move(then), said = std::move(said), unread = look.unread]() {
                if (ui.lock()) then(said, unread);
            };
        });
        return true;
    }
    bool open_path(const std::string& path) override { return git.docs_.open_file(path); }
    void copy(const std::string& text) override { git.input_.clip_set(text); }
    u64 front_doc(bool* read_only) override {
        const Doc& d = *git.docs_.front_doc();
        *read_only = d.read_only || d.for_git();  // (a rebase's to-do or a hunk, typed in, is nobody's project either)
        return d.id;
    }
    // (With other folders in the session: the one the file in front is in,
    // else the one it was last.)
    std::string folder() override { return git.workspace_.front_folder(); }
    std::string default_workdir() override { return git.workspace_.default_workdir(); }
    void init_repo(const std::string& dir) override { git.tasks_.run_command(dir, "git init -q", "git init"); }
    void set_workdir(const std::string& dir) override { git.session_.set_workdir(dir); }
    void show_git() override { git.repo_.panel_show_git(); }
    void worktree_open(const std::string& tree, const std::string& root) override { git.repo_.worktree_open(tree, root); }
    void open_view(std::vector<std::string> args, const std::string& title, u8 kind, const std::string& path, u32 goto_line) override {
        git.open_view(std::move(args), title, kind, path, goto_line);
    }
    void merge_open(const std::string& full) override { git.merge_open(full); }
    void choose_item(const std::string& title, std::vector<std::string> items, std::function<void(int)> chose) override { git.status_.choose(title, std::move(items), std::move(chose)); }
    void rebase_open(const std::string& base) override { git.rebase_open(base); }
    void browse(const std::string& rev) override { git.browse(rev); }
    std::string branch_pr(const std::string& root, const std::string& branch) override { return git.forge_.pr_branch_state(root, branch); }
    void view_toggle() override { git.view_toggle(); }
    void stage_here(bool stage) override { git.stage_here(stage); }
    void bisect_pick() override { git.bisect_pick(); }
    void blame_toggle() override {
        Doc& d = *git.docs_.front_doc();
        d.blame_on = !d.blame_on;
        git.layout_.split_stale(git.input_.keys_split());
    }

    // Blame of the cursor's line, as cells.
    std::vector<u32> note_cells;
    GridNote blame_note;
    std::string blame_said;
    std::vector<GridNote> notes;  // (the view's, one of git's among them)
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

GitFeature::GitFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                       GitAccess& repo, ForgeAccess& forge, LspAccess& code, PerfAccess& perf, FrameAccess& frame, LayoutAccess& layout,
                       InputAccess& input, SessionAccess& session, ViewAccess& views)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), repo_(repo), forge_(forge), code_(code),
      perf_(perf), frame_(frame), layout_(layout), input_(input), session_(session), views_(views), git_(repo.git_engine()),
      ui_(std::make_shared<Ui>(*this)) {}
GitFeature::~GitFeature() = default;

bool GitFeature::blame_shown(const Doc& d) const { return cfg().git && d.blame_on; }

// The top of the repository being worked in (empty: none).
std::string GitFeature::root() const { return ui_->m().status.repo ? ui_->m().status.root : std::string(); }
std::string GitFeature::origin() const { return ui_->m().status.repo ? ui_->m().status.origin : std::string(); }
// The folder git looks at, a repository or not ("": none yet).
std::string GitFeature::folder() const { return ui_->m().dir; }

// ---------------------------------------------------------------- talking to git

// Takes in what git has finished.
void GitFeature::sync() {
    Ui& g = *ui_;
    colours_take();
    // A frame is drawn only for news that shows: an answer that changes
    // nothing on screen (a status while the Git tab is shut, changed lines
    // that are the ones already marked) costs no frame.
    bool shows = false;
    for (Git::Result& r : git_.poll()) {
        switch (r.kind) {
            case Git::kStatus: {
                if (!r.ok) {
                    g.panel.take_status(r);
                    break;
                }
                const bool was_halfway = g.m().status.halfway();
                const bool moved = g.panel.take_status(r);
                repo_.workset_status();  // (another branch checked out: its working set back)
                repo_.script_git_status(g.m().status.root, g.m().status.branch);  // (the scripts' GitStatus handlers: blit.git.on)
                shows |= layout_.panel_px() > 0;
                // (A merge committed or aborted: its merge tabs, unless they
                // have edits not saved, say so rather than show what was.)
                if (was_halfway && !g.m().status.halfway())
                    layout_.each_tab_split([&](Pane* p, Doc& d, bool) {
                        if (!d.merge || d.merge->alone || d.ed.modified()) return;
                        d.merge.reset();
                        d.measurer = {};
                        d.marks.reset();
                        d.read_only = true;
                        d.ed.open_bytes({}, "The merge is over (committed or aborted): nothing is left to resolve here.\n");
                        d.ed.mark_saved();
                        if (const size_t at = d.title.rfind(" (merge)"); at != std::string::npos) d.title = d.title.substr(0, at) + " (merge done)";
                        layout_.split_stale(p);
                    });
                if (moved)  // another commit to compare with: ask again
                    layout_.each_tab([](Doc& d, bool) { d.hunks_asked = d.hunks_rev = d.blame_asked = d.blame_rev = ~0ull; });
                // What is staged and what is not may be other than it was:
                // the diff tabs of files are read again (and change only if
                // their text does).
                // (And so are a diff of the files against a commit, "All
                // changes": a stash or a commit changes what it shows. A
                // commit's or a range's own is what it was.)
                layout_.each_tab([&](Doc& d, bool) {
                    if (d.gitview && (d.gitview->kind != kViewOther || vcs_of_files(d.gitview->args)) && !d.gitview->asked) view_ask(d, false);
                });
                break;
            }
            case Git::kAction: {
                const bool was = status_.answering(true);  // (a command of the user's, come to its end)
                // (A commit its pre-commit hook stopped: what the hook said, in a
                // tab, and the files it was of kept, to stage its fixes again.)
                if (r.elsewhere) status_.notify(r.label + ": " + r.text, 1);  // (the Git tab shows the other one: said here)
                else if (!r.ok && r.label == "Commit") {
                    const GitStatus& st = g.m().status;
                    const bool any_staged = std::ranges::any_of(st.entries, [](const GitEntry& e) { return e.staged(); });
                    std::vector<std::string> files;
                    for (const GitEntry& e : st.entries)
                        if (any_staged ? e.staged() : e.unstaged() && e.index != '?') files.push_back(e.path);
                    repo_.hook_failed(r.text, files, st.root);
                }
                if (r.label == kHunkLabel) hunk_sent(r.ok, r.text);
                if (!r.ok) g.m().switching_ns = 0;  // (a change of branch that did not happen: the next one seen is not taken for it)
                if (const std::string tree = g.panel.take_action(r); !tree.empty()) repo_.worktree_open(tree, std::string(g.m().status.root));
                shows = true;
                status_.answering(was);
                session_.reload_changed();  // a pull, a merge, a change of branch: files may be other files now
                layout_.each_tab([](Doc& d, bool) { d.hunks_asked = d.hunks_rev = d.blame_asked = d.blame_rev = ~0ull; });
                break;
            }
            case Git::kHunks: {
                Doc* d = docs_.find_doc(r.doc);
                if (!d) break;
                // (Asked again since it was asked, as another commit is
                // checked out or the file was read again: this answer may
                // be against what was, and the one asked for comes.)
                if (d->hunks_asked == ~0ull) break;
                d->hunks_rev = r.revision;
                // (Worked out from a snapshot of text since edited: dropped,
                // the marks left as they were, and asked again at once, as
                // the revision it answers is no longer the document's, or,
                // for an edit that did not move that, as after a checkout.)
                if (!d->ed.buf.current(r.generation)) {
                    if (r.revision == d->ed.revision()) d->hunks_asked = d->hunks_rev = ~0ull;
                    shows = true;
                    break;
                }
                d->hunks_base = std::move(r.base);
                if (r.hunks != d->hunks) {
                    d->hunks = std::move(r.hunks);
                    ++d->hunks_gen;
                    shows = true;
                }
                break;
            }
            case Git::kBlame: {
                Doc* d = docs_.find_doc(r.doc);
                if (!d) break;
                if (d->blame_asked == ~0ull) break;  // (so too)
                d->blame_rev = r.revision;
                if (r.generation && !d->ed.buf.current(r.generation)) {  // (and so too: from text since edited. blame_at's is of a commit, and has none)
                    if (r.revision == d->ed.revision()) d->blame_asked = d->blame_rev = ~0ull;
                    shows = true;
                    break;
                }
                if (!r.ok && !d->blame_at.empty()) status_.notify("git blame: " + gitui::first_line(r.text), 1);
                d->blame = r.ok ? std::move(r.blame) : nullptr;
                ++d->blame_gen;
                shows |= blame_shown(*d);
                if (d->blame_then != ~0ull && r.revision == d->ed.revision()) blame_then(*d);
                break;
            }
            case Git::kText: {
                if (const auto it = asks_.find(r.doc); it != asks_.end()) {  // (asked by ask(): for the code that asked)
                    auto then = std::move(it->second);
                    asks_.erase(it);
                    then(r.ok, std::move(r.text));
                    shows = true;
                    break;
                }
                Doc* d = docs_.find_doc(r.doc);
                Pane* const where = d ? layout_.tab_split(r.doc) : nullptr;
                if (const auto it = pic_diffs_.find(r.doc); it != pic_diffs_.end()) {  // a picture's version, for its diff tab (picture_view)
                    PicDiff& p = it->second;
                    std::string err;
                    const bool first = p.got++ == 0;
                    std::string& file = first ? p.a : p.b;
                    if (d && d->image && (!r.ok || !fs_write(file, r.text, &err))) {
                        file.clear();  // (one side alone, a picture added or taken away; the other's answer still comes)
                        p.why = "no picture for " + (first ? p.name_a : p.name_b) + ": " + (r.ok ? err : gitui::why_failed(r.text));
                    }
                    if (--p.waiting == 0 && d && d->image) {
                        if (!p.a.empty() && !p.b.empty()) {
                            ImageTabs::compare(*d->image, p.a, p.b, p.name_a, p.name_b);
                        } else if (p.a.empty() && p.b.empty()) {
                            ImageTabs::compare_failed(*d->image, p.why);
                        } else {
                            ImageTabs::alone(*d->image, p.a.empty() ? p.b : p.a);
                            status_.notify("Shown alone: " + (p.a.empty() ? p.name_b : p.name_a) + ". There is " + p.why);
                        }
                    }
                    if (p.waiting == 0) pic_diffs_.erase(it);
                    status_.redraw();
                    break;
                }
                if (repo_.hexdiff_git_text(r.doc, r.ok, &r.text)) {  // a binary file's version, for its hex diff (apphexdiff.cpp)
                    status_.redraw();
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
                        status_.notify(std::to_string(merges) + (merges == 1 ? " merge commit" : " merge commits") + " since " + rv.base +
                                   ": this rebase flattens " + (merges == 1 ? "it" : "them") + " into the commits listed, and their conflicts' resolutions are lost (git rebase --rebase-merges keeps them)",
                               1);
                    if (!r.ok || rv.items.empty()) {
                        const std::string base = rv.base;  // (rv goes with it)
                        d->rebase.reset();
                        d->measurer = {};
                        d->ed.open_bytes({}, r.ok ? std::string("Nothing to rebase onto ") + base + "\n" : "git: " + r.text + "\n");
                        d->ed.mark_saved();
                        layout_.split_stale(where);
                    } else {
                        d->ed.move_to(0, false);
                        rebase_lay(*d);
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
                        const std::string lang = Syntax::language_for(d->blame_rel, first, cfg().grammars);
                        if (!lang.empty()) code_.set_language(*d, lang);
                    }
                    layout_.split_stale(where);
                    layout_.tab_cursor_shown(d->id);  // (where it is in front)
                    shows = true;
                    break;
                }
                d->ed.insert(r.ok ? r.text : "git: " + r.text + "\n");
                d->ed.move_to(0, false);
                d->ed.mark_saved();
                layout_.split_stale(where);
                shows = true;
                break;
            }
            case Git::kMerge: {
                Doc* d = docs_.find_doc(r.doc);
                if (!d || !d->merge) break;
                d->merge->asked = false;
                if (!r.ok || !r.merge) {
                    d->measurer = {};
                    d->ed.open_bytes({}, "git: " + r.text + "\n");
                    d->ed.mark_saved();
                    layout_.split_stale(layout_.tab_split(d->id));
                    shows = true;
                    break;
                }
                d->merge->m = std::move(r.merge);
                d->merge->disk = r.base ? *r.base : std::string();
                d->merge->afresh = r.text == "afresh";
                if (d->merge->afresh) status_.notify(d->merge->rel + " was settled by hand and not staged: this is git's merge without that, and saving asks before it takes its place", 1);
                if (r.text == "markers") {  // (git has no conflict there: the file's own markers, and nothing to stage)
                    d->merge->alone = true;
                    status_.notify("Read from the conflict markers in the file");
                }
                // (The cursor to the first conflict.)
                i64 first = -1;
                for (size_t k = 0; k < d->merge->m->chunks.size() && first < 0; ++k)
                    if (d->merge->m->chunks[k].kind == GitMerge::Chunk::kConflict) first = static_cast<i64>(k);
                merge_lay(*d, first);
                shows = true;
                break;
            }
            case Git::kView: {
                Doc* d = docs_.find_doc(r.doc);
                if (!d || !d->gitview) break;
                view_set(layout_.tab_split(d->id), *d, r);
                shows = true;
                break;
            }
            default: break;
        }
    }
    shows |= g.panel.take_busy(git_.busy());
    ++gen_;
    rows();
    if (shows) status_.redraw();
}

// Once a frame for each document on show: asks for its changed lines when
// the text is not the one they were worked out for, and for its blame a
// little after the text last changed. One question at a time per document;
// the next goes out when the answer is in.
const GitStatus* GitFeature::status_known() const {
    if (!cfg().git || !ui_->m().status.repo) return nullptr;
    return &ui_->m().status;
}

const std::vector<GitCommit>* GitFeature::log_known() const {
    if (!cfg().git || !ui_->m().status.repo) return nullptr;
    return &ui_->m().log;
}

const std::vector<GitBranch>* GitFeature::branches_known() const {
    if (!cfg().git || !ui_->m().status.repo) return nullptr;
    return &ui_->m().branches;
}

const std::vector<GitStash>* GitFeature::stashes_known() const {
    if (!cfg().git || !ui_->m().status.repo) return nullptr;
    return &ui_->m().stashes;
}

// A command that changes the repository, run as the Git tab's are: the tab
// says it is busy, then how it went, and the status is read again.
void GitFeature::act(std::vector<std::string> args, const std::string& label, std::string input) {
    Ui& g = *ui_;
    if (!args.empty() && (args[0] == "checkout" || args[0] == "switch")) switch_mark();  // (its working set back without asking)
    g.m().busy = label;
    g.m().note.clear();
    git_.run(std::move(args), label, std::move(input));
    ++gen_;
    status_.redraw();
}

// What a git command prints, for the main thread to do something with
// (not shown in a tab): `then` is called with it once it has come
// (sync), with whether git succeeded (else the text is what it said).
void GitFeature::ask(std::vector<std::string> args, const std::string& label, std::function<void(bool ok, std::string text)> then) {
    const u64 id = (1ull << 62) + ++asked_;  // (above any document's number)
    asks_[id] = std::move(then);
    git_.text(id, std::move(args), label);
}

void GitFeature::steps(GitSteps fn, const std::string& label, bool changes, std::function<void(bool ok, std::string text)> then) {
    const u64 id = (1ull << 62) + ++asked_;
    asks_[id] = std::move(then);
    git_.steps(id, std::move(fn), label, changes);
}

void GitFeature::switch_mark() {
    ui_->m().switching_ns = now_ns();
}

bool GitFeature::switched_here() {
    u64& at = ui_->m().switching_ns;
    const bool ours = at && now_ns() - at < 120'000'000'000ull;
    at = 0;
    return ours;
}

std::string GitFeature::forge() const {
    const GitStatus* st = status_known();
    const std::string url = st ? st->origin : std::string();
    if (const std::string host = forge_host(url); !host.empty())
        for (const auto& [h, forge] : cfg().git_forges)
            if (h == host) return forge;
    if (cfg().git_forge != "auto") return cfg().git_forge;
    return forge_of(url);
}

const Vcs& GitFeature::vcs() const { return ui_->panel.vcs(); }

GitSummary GitFeature::summary() const {
    GitSummary s;
    if (!cfg().git) return s;
    const GitStatus& st = ui_->m().status;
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

void GitFeature::want(Doc& d) {
    const Ui& g = *ui_;
    if (d.gitview) return view_want(d);
    if (d.rebase) {  // (its colours made again for its text as it is now)
        if (!d.rebase->items.empty() && !d.rebase->asked && d.rebase->coloured != d.ed.revision()) rebase_colour(d);
        return;
    }
    if (d.merge) {  // (laid out again for another width: its own split's, focused or not, as a side panel opens beside it)
        Pane* at = layout_.tab_split(d.id);
        if (!at) at = input_.keys_split();
        if (d.merge->m && layout_.split_doc(at) == &d && layout_.split_cols(at) != d.merge->cols) merge_lay(d, -1);
        return;
    }
    if (d.hunk_tab) return hunk_colour(d);
    if (!d.blame_at.empty()) {  // a blame tab: its commit's version blamed, once it has come
        const u64 rev = d.ed.revision();
        if (cfg().git && g.m().status.repo && d.blame_loaded && d.blame_asked != rev && d.blame_asked == d.blame_rev) {
            d.git = &git_;
            d.blame_asked = rev;
            git_.set_blame_ignore_revs(cfg().git_blame_ignore_revs);
            git_.blame_at(d.id, rev, d.blame_at, d.blame_rel);
        }
        return;
    }
    if (!cfg().git || !g.m().status.repo || d.ed.path.empty() || d.read_only || d.mlx || d.ed.buf.size() > kGitMaxBytes) return;  // (mlx: git has the package, not its code)
    const u64 rev = d.ed.revision();
    const u64 now = now_ns();
    if (d.seen_rev != rev) {
        d.seen_rev = rev;
        d.changed_ns = now;
    }
    if ((cfg().line_numbers || cfg().status_bar) && d.hunks_asked != rev && d.hunks_asked == d.hunks_rev) {
        d.git = &git_;
        d.hunks_asked = rev;
        git_.hunks(d.id, rev, full_path(d.ed.path), d.ed.buf.snapshot(), d.encoding);
    }
    if ((blame_shown(d) || (layout_.inspector_shown() && &d == docs_.front_doc())) && d.blame_asked != rev && d.blame_asked == d.blame_rev) {  // (git is not asked until blame is turned on, or the Inspector shows who changed a line last)
        if (now - d.changed_ns < kBlameAfterNs) {  // still typing: come back to it
            const u64 due = d.changed_ns + kBlameAfterNs;
            if (!due_ns_ || due < due_ns_) due_ns_ = due;
            return;
        }
        d.git = &git_;
        d.blame_asked = rev;
        git_.set_blame_ignore_revs(cfg().git_blame_ignore_revs);
        git_.blame(d.id, rev, full_path(d.ed.path), d.ed.buf.snapshot(), d.encoding);
    }
}

// How long the idle loop may sleep before tick() has something to do.
int GitFeature::wait_ms() const {
    if (!due_ns_) return -1;
    const u64 now = now_ns();
    return now >= due_ns_ ? 0 : static_cast<int>((due_ns_ - now) / 1'000'000) + 1;
}

void GitFeature::tick() {
    if (due_ns_ && now_ns() >= due_ns_) {
        due_ns_ = 0;
        status_.redraw();  // the next frame asks (see want)
    }
}

// A new tab holding what a git command prints (a commit, a stash). The
// text arrives in a moment, see sync().
void GitFeature::open_text(std::vector<std::string> args, const std::string& title) { open_view(std::move(args), title, kViewOther, {}); }

// ---------------------------------------------------------------- diff tabs

// A tab for a diff (or a commit, or a stash). One already open for the
// same is shown instead, and read again. `goto_line`: when it comes, the
// cursor goes to the hunk with that line of the file in it.
void GitFeature::open_view(std::vector<std::string> args, const std::string& title, u8 kind, const std::string& path, u32 goto_line) {
    Ui& g = *ui_;
    if (picture_view(args, title, kind, path)) return;
    if (repo_.hexdiff_git_view(args, title, kind, path, g.m().status.root)) return;  // (a binary file's: a hex diff, apphexdiff.cpp)
    if (Doc* open = show_tab(layout_, panels_, docs_, [&](const Doc& d) { return d.gitview && d.gitview->args == args; })) {
        open->gitview->goto_line = goto_line;
        view_ask(*open, false);
        return;
    }
    Doc* d = docs_.new_doc();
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
    docs_.show_doc(d->id);
    panels_.panel_focus(false);
    view_ask(*d, false);
}

bool GitFeature::picture_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& rel) {
    if (rel.empty() || !(ImageTabs::is_picture_path(rel) || texture_path(rel))) return false;
    // Which two: the index's and the file (changes), HEAD's and the
    // index's (staged), or a commit's and the file ("against": the
    // revision before the "--"; not a range).
    std::string old_rev;
    if (!vcs_old_side(args, kind == kViewStaged, &old_rev) || (kind == kViewOther && old_rev.empty())) return false;
    // (Shown again where it is open.)
    if (show_tab(layout_, panels_, docs_, [&](const Doc& d) { return d.image && ImageTabs::is_data(*d.image) && d.title == title && !pic_diffs_.contains(d.id); })) return true;
    Ui& g = *ui_;
    const std::string root = g.m().status.root;
    Doc* d = docs_.new_doc();
    d->title = title;
    d->read_only = true;
    d->image = views_.picture_compare({}, {}, {}, {});
    std::string dir = cache_dir() + "/git-pictures", err;
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    const std::string ext = rel.substr(rel.find_last_of('.'));
    PicDiff& p = pic_diffs_[d->id];
    p.a = dir + "/" + std::to_string(::getpid()) + "-" + std::to_string(d->id) + "-a" + ext;
    p.name_a = old_rev.empty() ? "index" : vcs_short(old_rev);
    git_.text(d->id, vcs().file_at(old_rev, rel), {});
    ++p.waiting;
    if (kind == kViewStaged) {
        p.b = dir + "/" + std::to_string(::getpid()) + "-" + std::to_string(d->id) + "-b" + ext;
        p.name_b = "staged";
        git_.text(d->id, vcs().file_at({}, rel), {});
        ++p.waiting;
    } else {
        p.b = root + "/" + rel;
        p.name_b = "now";
    }
    docs_.show_doc(d->id);
    panels_.panel_focus(false);
    status_.redraw();
    return true;
}

// Asks for a diff tab's text: from git (again), or with `again` the diff it
// has laid out once more (in one column or two, or for another width).
void GitFeature::view_ask(Doc& d, bool again) {
    GitView& v = *d.gitview;
    Pane* at = layout_.tab_split(d.id);
    v.asked = true;
    if (!at) at = input_.keys_split();
    const u32 cols = v.two ? layout_.split_cols(at) : 0;
    git_.view(d.id, v.args, again ? v.source : nullptr, cols, d.ed.tab_width);
}

void GitFeature::colour_code(Doc& d, std::vector<GitCode> codes, std::vector<GitCodeRun> runs, bool all, const std::string& path) {
    d.code_styles.clear();
    d.line_signs.clear();
    if (!cfg().syntax || runs.empty() || !d.marks) return;
    size_t bytes = 0;
    for (const GitCode& c : codes) bytes += c.text.size();
    if (bytes > (8u << 20) || d.ed.buf.size() > (16u << 20)) return;  // (too much to colour at once)
    auto job = std::make_shared<CodeColours>();
    job->doc = d.id;
    job->rev = d.ed.revision();
    job->gen = d.ed.buf.generation();
    // (The marks as laid out, a style a byte, for the code's to go over.)
    std::vector<u8> base(d.ed.buf.size(), 0);
    for (size_t i = 0; i < d.marks->size(); ++i) {
        const u64 from = d.marks->at(i), to = i + 1 < d.marks->size() ? d.marks->at(i + 1) : base.size();
        std::fill(base.begin() + static_cast<i64>(std::min<u64>(from, base.size())), base.begin() + static_cast<i64>(std::min<u64>(to, base.size())), d.marks->style[i]);
    }
    SyntaxOptions so;
    so.parser_dirs = cfg().parser_dirs;
    so.query_dirs = cfg().query_dirs;
    so.parsers = grammar_parsers(grammar_list(cfg().grammars));
    so.max_bytes = static_cast<u64>(cfg().syntax_max_mb * 1048576.0f);
    std::vector<GrammarSource> own = cfg().grammars;
    ui_->colour.post([job, codes = std::move(codes), runs = std::move(runs), base = std::move(base), so, own, all, path](const CancelToken& tok) mutable {
        // Each code coloured as its file's language is; their styles' names
        // made one list (a tab's code may be of several languages).
        std::vector<std::vector<u8>> styles(codes.size());
        std::vector<std::vector<u8>> ids(codes.size());
        for (size_t c = 0; c < codes.size(); ++c) {
            if (tok.cancelled()) return;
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
    }, {.priority = Priority::kNormal, .supersede = false});
    ui_->colouring.push_back(std::move(job));
}

bool GitFeature::colouring_idle() const {
    return std::ranges::all_of(ui_->colouring, [](const auto& c) { return c->done.load(); });
}

bool GitFeature::scanning() const { return jobs_ > 0 || ui_->panel.scanning(); }

// The colours worked out for diff and merge tabs, taken by those whose
// text is still what they were worked out for.
void GitFeature::colours_take() {
    auto& list = ui_->colouring;
    bool took = false;
    for (size_t i = 0; i < list.size();) {
        CodeColours& c = *list[i];
        if (!c.done) {
            ++i;
            continue;
        }
        Doc* d = docs_.find_doc(c.doc);
        if (d && d->marks && d->ed.revision() == c.rev && d->ed.buf.current(c.gen) && c.any) {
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
    perf_.views_stale();
    frame_.theme_pick();
}

// A diff tab's text has come: it takes the place of what the tab showed (if
// it is another), with the cursor on the hunk it was on, or the one asked for.
void GitFeature::view_set(Pane* p, Doc& d, Git::Result& r) {
    GitView& v = *d.gitview;
    v.asked = false;
    if (!r.ok || !r.view) {
        v.edit = false;
        if (v.source || d.ed.buf.size()) return;  // (it showed something: that stays)
        d.ed.insert(std::string(vcs().name()) + ": " + r.text + "\n");
        d.ed.move_to(0, false);
        d.ed.mark_saved();
        layout_.split_stale(p);
        return;
    }
    GitDiffView& view = *r.view;
    const bool same = v.source && *v.source == *r.source && v.cols == view.cols && v.two == (view.cols > 0);
    const bool history = vcs_verb(v.args) == "log";  // (a history opens at its top: the newest commit's heading)
    if (!v.source && v.keep_hunk < 0 && !v.goto_line && !history) v.keep_hunk = 0;  // (opened: at the first hunk)
    if (same && !v.goto_line && v.keep_hunk < 0) return;  // (nothing to show that is not shown)
    // Where the cursor was: in which hunk, or on which line.
    const bool front = layout_.split_doc(p) == &d && input_.keys_split() == p;
    u64 row = d.ed.buf.line_of(d.ed.cursor());
    int hunk = v.keep_hunk >= 0 ? v.keep_hunk : v.hunk_at_row(row);
    v.keep_hunk = -1;
    if (!same) {
        if (front && cfg().modal) input_.vim_visual_end();  // (Visual mode's ends are in the text that goes)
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
        colour_code(d, std::move(view.codes), std::move(view.runs), !v.two, v.path);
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
    layout_.split_stale(p);
    layout_.tab_cursor_shown(d.id);  // (where it is in front)
    frame_.theme_pick();
    if (std::exchange(v.edit, false) && docs_.front_doc() == &d) hunk_edit();
}

// Once a frame for a diff tab on show: two columns are laid out again when
// the split has become narrower than they are, or a good deal wider.
void GitFeature::view_want(Doc& d) {
    GitView& v = *d.gitview;
    if (!v.two || !v.source || v.asked) return;
    const u32 now = layout_.split_cols(input_.keys_split());
    if (now < v.cols || now > v.cols + 2) view_ask(d, true);
}

// A diff tab in two columns, or back in one; and the tabs opened from now on too.
void GitFeature::view_toggle() {
    Doc& d = *docs_.front_doc();
    if (!d.gitview) return;
    GitView& v = *d.gitview;
    v.two = !v.two;
    ui_->m().two_columns = v.two;
    v.keep_hunk = v.hunk_at_row(d.ed.buf.line_of(d.ed.cursor()));
    if (v.source) view_ask(d, true);
    status_.redraw();
}

namespace {

// The change a line of the text is in (as the gutter marks them: lines
// taken away are marked on the line after them, or the last line).
const GitHunk* hunk_on(const std::vector<GitHunk>& hunks, u64 line, u64 lines) {
    for (const GitHunk& h : hunks)
        if (h.kind == GitHunk::kDeleted ? (h.line == line || (h.line >= lines && line + 1 == lines)) : line >= h.line && line < u64(h.line) + h.count) return &h;
    return nullptr;
}

}  // namespace

// Stages (or unstages) what is chosen at the cursor. In a diff tab: the
// lines selected, or with none, the hunk the cursor is in, through a patch
// of them (git apply --cached). In a file: the run of changed lines the
// cursor is on, as the text is now.
void GitFeature::stage_here(bool stage) {
    Ui& g = *ui_;
    if (!cfg().git || !g.m().status.repo) return;
    if (!vcs().staging()) return status_.notify(vcs().step(stage ? kActStageAll : kActUnstageAll, {}, g.m().status).note);
    Doc& d = *docs_.front_doc();
    const char* label = stage ? "Stage" : "Unstage";
    if (!d.gitview) {
        const u64 line = d.ed.buf.line_of(d.ed.cursor());
        const GitHunk* h = hunk_on(d.hunks, line, d.ed.buf.line_count());
        if (!h) return status_.notify(std::string("No change at the cursor to ") + (stage ? "stage" : "unstage"));
        std::vector<Piece> pieces;
        d.ed.buf.snapshot(&pieces);
        d.git = &git_;
        g.m().busy = label;
        g.m().note.clear();
        git_.stage(d.id, full_path(d.ed.path), pieces, h->line, h->line + h->count, stage, label, d.encoding);
        ++gen_;
        status_.redraw();
        return;
    }
    GitView& v = *d.gitview;
    // ("All changes", git diff HEAD: what has not been committed, which is
    // staged as the changes' tab's is, where nothing of the file is staged yet.)
    // (Known by what it shows: on another machine its title has that machine's name after it.)
    const bool all = v.kind == kViewOther && (v.args == vcs().project_since(std::string(vcs().base()), false) || v.args == vcs().project_since("HEAD", false));
    if (all && !stage) return status_.notify("Unstage from the Git tab's staged files, or their (staged) diff: All changes shows staged and not as one");
    if (!v.diff || (v.kind == kViewOther && !all) || (!all && (v.kind == kViewChanges) != stage))
        return status_.notify(std::string("Nothing to ") + (stage ? "stage" : "unstage") + " in this tab: a file's changes, or its (changes) or (staged) diff, can be");
    // The lines chosen: those selected (with Vim, Visual mode's), else the
    // hunk the cursor is in.
    std::vector<u8> chosen(v.diff->lines(), 0);
    u64 lo = d.ed.sel_min(), hi = d.ed.sel_max();
    if (cfg().modal) {
        docs_.vim_attach();
        if (input_.vim_selected(&lo, &hi)) input_.vim_visual_end();
        else lo = hi = d.ed.cursor();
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
        status_.notify(std::string("No change there to ") + (stage ? "stage" : "unstage"));
        return;
    }
    v.keep_hunk = std::max(hunk, 0);
    std::vector<std::string> args = {"apply", "--cached", "--recount", "--whitespace=nowarn"};
    if (!stage) args.push_back("-R");
    args.push_back("-");
    g.m().busy = label;
    g.m().note.clear();
    git_.run(std::move(args), label, patch);
    ++gen_;
    status_.redraw();
}

// ---------------------------------------------------------------- a file's changes

namespace {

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
void GitFeature::change_go(i64 n) {
    Doc& d = *docs_.front_doc();
    if (n == 0) return;
    if (d.gitview) {
        GitView& v = *d.gitview;
        if (!v.diff || v.diff->hunks.empty()) return status_.notify("No changes");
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
        if (to == row) return status_.notify(n > 0 ? "No change after the cursor" : "No change before the cursor");
        d.ed.move_to(d.ed.buf.line_start(to), false);
        docs_.cursor_shown();
        status_.redraw();
        return;
    }
    if (!cfg().git || !ui_->m().status.repo) return status_.notify(ui_->m().status.missing.empty() ? "Not in a git repository" : ui_->m().status.missing, ui_->m().status.missing.empty() ? 0 : 1);
    if (d.hunks.empty()) return status_.notify("No changes since " + std::string(vcs().base_said()));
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
        if (start(round) == row) return status_.notify(n > 0 ? "No change after the cursor" : "No change before the cursor");
        at = start(round);
        status_.notify(n > 0 ? "Round to the first change" : "Round to the last change");
    }
    if (ui_->before.open && ui_->before.doc == d.id) ui_->before.open = false;
    d.ed.move_to(d.ed.buf.line_start(at), false);
    docs_.cursor_shown();
    status_.redraw();
}

// The change at the cursor's old text, in a box under its lines.
void GitFeature::before_show() {
    Ui& g = *ui_;
    Doc& d = *docs_.front_doc();
    if (!cfg().git || !g.m().status.repo || d.gitview || d.ed.path.empty()) return status_.notify("Not a file in a git repository");
    const GitHunk* h = hunk_on(d.hunks, d.ed.buf.line_of(d.ed.cursor()), d.ed.buf.line_count());
    if (!h) return status_.notify("No change at the cursor");
    if (!d.hunks_base) return status_.notify("Not in " + std::string(vcs().base_said()) + ": no old text");
    Ui::Before& b = g.before;
    b.open = true;
    b.doc = d.id;
    b.rev = d.hunks_rev;
    b.hunk = *h;
    b.drawn = ~0ull;
    g.offer.open = false;
    frame_.popups_close();
    status_.redraw();
}

// The change at the cursor put back as the last commit has it: its lines
// replaced by the ones they took the place of, as one step that undo takes
// back.
void GitFeature::revert_here() {
    Ui& g = *ui_;
    Doc& d = *docs_.front_doc();
    if (!cfg().git || !g.m().status.repo || d.gitview || d.ed.path.empty()) return status_.notify("Not a file in a git repository");
    if (d.read_only) return status_.notify("This tab is only to read");
    if (d.hunks_rev != d.ed.revision()) return status_.notify("The changes are still being worked out: try again in a moment");
    const u64 lines = d.ed.buf.line_count();
    const GitHunk* h = hunk_on(d.hunks, d.ed.buf.line_of(d.ed.cursor()), lines);
    if (!h) return status_.notify("No change at the cursor to revert");
    if (!d.hunks_base) return status_.notify("Not in " + std::string(vcs().base_said()) + ": nothing to revert to");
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
    if (cfg().modal) docs_.vim_attach();
    layout_.split_stale(input_.keys_split());
    status_.notify(hunk.kind == GitHunk::kAdded ? std::string("Reverted: the lines added taken away") : "Reverted to " + std::string(vcs().base_said()) + "'s text");
    status_.redraw();
}

// The box of a change's old text, under its lines: a heading with its keys,
// the lines the last commit had (taken away), then those there now (added).
void GitFeature::before_layout(FrameDesc& fd) {
    Ui::Before& b = ui_->before;
    if (!b.open) return;
    Doc& d = *docs_.front_doc();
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
    Font& font = frame_.font();
    const Look l = panels_.tab_looks().look;
    const int cw = font.cell_w(), ch = font.cell_h();
    const GitHunk& h = b.hunk;
    int win_w = 0, win_h = 0;
    frame_.window_px(&win_w, &win_h);
    Pane* const split = input_.keys_split();
    const SplitBox box = layout_.split_box(split);
    const u64 key = (static_cast<u64>(font.generation()) << 40) ^ (b.rev * 1000003) ^ (u64(h.line) << 20) ^ h.count ^ (u64(win_w) << 8);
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
        const Vcs& vcs = ui_->panel.vcs();
        const std::string title = (h.kind == GitHunk::kAdded ? "Added since " : h.kind == GitHunk::kDeleted ? "Taken away since " : "Changed since ") + std::string(vcs.base_said());
        std::vector<Hint> hints = {{"Enter", "revert"}, {"s", "stage"}, {"n p", "next, before"}, {"Esc", "close"}};
        if (!vcs.staging()) hints.erase(hints.begin() + 1);
        const u32 room = static_cast<u32>(std::max(20, (box.x1 - box.text_x) / std::max(1, cw) - 2));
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
    const u64 row = frame_.front_row(after);
    Popup& p = fd.popups[fd.popup_count++];
    p.cols = b.box.cols;
    p.rows = b.box.rows;
    p.cells = b.box.cells.data();
    p.pad_x = l.edge;
    p.pad_y = l.pad_y;
    p.w = static_cast<int>(p.cols) * cw + 2 * p.pad_x;
    p.h = static_cast<int>(p.rows) * ch + 2 * p.pad_y;
    p.x = std::clamp(box.text_x, 0, std::max(0, win_w - p.w));
    p.y = std::clamp(box.text_y + static_cast<int>(static_cast<i64>(row) * ch - std::llround(layout_.split_scroll(split))) + l.gap, 0, std::max(0, win_h - p.h));
    p.border_px = static_cast<float>(l.hair);
    frame_.float_menu(p);
}

// (Tests.) The box of a change's old text: its rows, "/" between.
std::string GitFeature::before_dump() {
    const Ui::Before& b = ui_->before;
    if (!b.open || b.drawn == ~0ull) return "no old text";
    std::string out;
    for (const std::string& row : b.said) out += (out.empty() ? "" : " / ") + row;
    return out;
}

// The keys of a change's old text's box, and of the box a change's mark offers.
bool GitFeature::boxes_key(const SDL_KeyboardEvent& k) {
    Ui& g = *ui_;
    if (g.before.open && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) {  // a change's old text: its keys
        Ui::Before& b = g.before;
        status_.redraw();
        const bool shift = k.mod & SDL_KMOD_SHIFT;
        switch (k.key) {
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                b.open = false;
                revert_here();
                panels_.key_taken();
                return true;
            case SDLK_S:
                if (shift) break;
                b.open = false;
                stage_here(true);
                panels_.key_taken();
                return true;
            case SDLK_N:
            case SDLK_P:
                if (shift) break;
                b.open = false;
                change_go(k.key == SDLK_N ? 1 : -1);
                if (const Doc& d = *docs_.front_doc(); hunk_on(d.hunks, d.ed.buf.line_of(d.ed.cursor()), d.ed.buf.line_count())) before_show();
                panels_.key_taken();
                return true;
            case SDLK_ESCAPE:
                b.open = false;
                panels_.key_taken();
                return true;
            default: break;
        }
        b.open = false;  // (any other key: the box goes, and the key does what it does)
    }
    if (g.offer.open) {
        Ui::Offer& o = g.offer;
        status_.redraw();
        switch (k.key) {
            case SDLK_UP: o.sel = (o.sel + o.count - 1) % o.count; return true;
            case SDLK_DOWN: o.sel = (o.sel + 1) % o.count; return true;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                offer_take();
                panels_.key_taken();
                return true;
            case SDLK_ESCAPE: o.open = false; return true;
            default: o.open = false; break;  // (any other key: the box goes, and the key does what it does)
        }
    }
    return false;
}

// What is picked in the box a change's mark offers, done.
void GitFeature::offer_take() {
    Ui& g = *ui_;
    Ui::Offer& o = g.offer;
    o.open = false;
    Doc* d = docs_.find_doc(o.doc);
    if (!d || d != docs_.front_doc()) return;
    const u32 a = o.items[o.sel];
    const GitHunk h = o.hunk;
    if (a == kActBeforeHere || a == kActRevertHere) {
        d->ed.move_to(d->ed.buf.line_start(std::min<u64>(h.line, d->ed.buf.line_count() - 1)), false);
        if (a == kActBeforeHere) before_show();
        else revert_here();
    } else if (a == kActShowHere) {
        const std::string rel = path_in_repo(g.m().status.root, full_path(d->ed.path));
        if (!rel.empty())
            open_view(vcs().file_diff(rel, h.staged), std::string(name_of(rel)) + (h.staged ? " (staged)" : " (changes)"), h.staged ? kViewStaged : kViewChanges, rel,
                      h.line + 1);
    } else {
        std::vector<Piece> pieces;
        d->ed.buf.snapshot(&pieces);
        d->git = &git_;
        const bool stage = a == kActStageHere;
        g.m().busy = stage ? "Stage" : "Unstage";
        g.m().note.clear();
        git_.stage(d->id, full_path(d->ed.path), pieces, h.line, h.line + h.count, stage, g.m().busy, d->encoding);
        ++gen_;
    }
}

// The keys of a merge, a rebase, a blame or a diff tab in front (where the
// text has the keyboard: not the box at the top, not the panel).
bool GitFeature::view_key(const SDL_KeyboardEvent& k) {
    const bool elsewhere = input_.keys_taken_elsewhere();
    const Doc& front = *docs_.front_doc();
    if (!elsewhere && front.merge) return merge_key(k);
    if (cfg().git && !elsewhere && front.rebase) return rebase_key(k);
    if (!elsewhere && front.hunk_tab && (k.mod & kPrimaryMod) && k.key == SDLK_S) {
        hunk_save();
        panels_.key_taken();
        return true;
    }
    if (cfg().git && !elsewhere && !front.blame_at.empty() && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) &&
        !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT))) {  // a blame tab: the line's commit
        if (cfg().modal && input_.vim_half_typed(false)) return false;
        blame_commit();
        panels_.key_taken();
        return true;
    }
    if (!cfg().git || elsewhere || !front.gitview) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
    if (cfg().modal && input_.vim_half_typed(true)) return false;  // (not while a command or a search is typed)
    Doc& d = *docs_.front_doc();
    GitView& v = *d.gitview;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (v.kind == kViewOther) {  // a history's: the commit there, all of it
                const std::string_view verb = vcs_verb(v.args);
                if (verb == "diff" || verb == "show") {  // a diff's: the file there
                    if (!view_goto_file(d)) return false;
                    break;
                }
                if (verb != "log") return false;
                const std::string commit = commit_at(d);
                if (commit.empty()) return false;
                open_view(vcs().show(commit), commit.substr(0, 10), kViewOther, {});
                break;
            }
            if (!vcs().staging()) {  // (nothing to stage: the file there)
                if (!view_goto_file(d)) return false;
                break;
            }
            stage_here(v.kind == kViewChanges);
            break;
        case SDLK_S:
            if (shift || v.kind != kViewChanges || !vcs().staging()) return false;
            stage_here(true);
            break;
        case SDLK_U:
            if (shift || v.kind != kViewStaged) return false;
            stage_here(false);
            break;
        case SDLK_E: {  // the hunk edited, then staged
            u64 lo = 0, hi = 0;
            if (shift || v.kind == kViewOther || (cfg().modal && input_.vim_selected(&lo, &hi))) return false;  // (e: to a word's end, in Visual mode)
            hunk_edit();
            break;
        }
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
            if (cfg().modal) input_.vim_visual_end();
            d.ed.move_to(d.ed.buf.line_start(to), false);
            docs_.cursor_shown();
            break;
        }
        case SDLK_PIPE:
        case SDLK_BACKSLASH:
            if (k.key == SDLK_BACKSLASH && !shift) return false;
            view_toggle();
            break;
        default: return false;
    }
    panels_.key_taken();  // (the letter is not typed after it)
    status_.redraw();
    return true;
}

bool GitFeature::offer_row(int row, double* px, double* py) const {
    const Ui::Offer& o = ui_->offer;
    if (!o.open || row < 0 || static_cast<u32>(row) >= o.count) return false;
    *px = o.rect.x + o.rect.w / 2.0;
    *py = o.rect.y + panels_.tab_looks().look.pad_y + (row + 0.5) * frame_.font().cell_h();
    return true;
}

// A click on a change's mark beside the line numbers: a small box beside it
// offers to stage the change (or unstage it, if it is staged) and to show
// the file's diff there. A click anywhere else puts the box away.
bool GitFeature::gutter_click(const SDL_MouseButtonEvent& b) {
    Ui& g = *ui_;
    const float density = frame_.density();
    const int px = static_cast<int>(b.x * density), py = static_cast<int>(b.y * density);
    if (g.offer.open) {
        Ui::Offer& o = g.offer;
        o.open = false;
        status_.redraw();
        const SDL_Rect& r = o.rect;
        if (b.button == SDL_BUTTON_LEFT && px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h) {
            const int top = r.y + panels_.tab_looks().look.pad_y;
            const int row = py < top ? -1 : (py - top) / frame_.font().cell_h();  // (not the padding above the first)
            if (row >= 0 && static_cast<u32>(row) < o.count) {
                o.sel = static_cast<u32>(row);
                offer_take();
            }
            return true;
        }
    }
    if (b.button != SDL_BUTTON_LEFT || !cfg().git || !cfg().line_numbers || !g.m().status.repo) return false;
    Doc& d = *docs_.front_doc();
    if (d.hunks.empty() || d.read_only || d.ed.path.empty()) return false;
    int cw = 0, ch = 0;
    frame_.text_cell(&cw, &ch);
    Pane* const split = input_.keys_split();
    const SplitBox at = layout_.split_box(split);
    const double scroll_y = layout_.split_scroll(split);
    if (px < at.text_x - cw || px >= at.text_x || py < at.text_y || py >= at.y1) return false;
    const i64 y = py - at.text_y + std::llround(scroll_y);
    if (y < 0) return false;
    const u64 lines = d.ed.buf.line_count(), line = frame_.front_line_at(static_cast<u64>(y / ch));  // (rows, with lines folded)
    if (line >= lines) return false;
    // The run of lines the mark there is for (as the gutter draws them).
    const GitHunk* hit = hunk_on(d.hunks, line, lines);
    if (!hit) return false;
    g.before.open = false;  // (another change's old text: its keys would come before this box's)
    Ui::Offer& o = g.offer;
    o.open = true;
    o.doc = d.id;
    o.hunk = *hit;
    o.count = 0;
    if (vcs().staging()) o.items[o.count++] = hit->staged ? kActUnstageHere : kActStageHere;
    o.items[o.count++] = kActShowHere;
    if (d.hunks_base) {  // (a file in the last commit: its old text, and back to it)
        o.items[o.count++] = kActBeforeHere;
        if (!d.read_only) o.items[o.count++] = kActRevertHere;
    }
    o.sel = 0;
    o.drawn = ~0ull;
    o.x = at.text_x;
    o.y = at.text_y + static_cast<int>(static_cast<i64>(line + 1) * ch - std::llround(scroll_y));
    frame_.popups_close();
    status_.redraw();
    return true;
}

// The box a change's mark offers, under the line it was clicked on.
void GitFeature::offer_layout(FrameDesc& fd) {
    Ui::Offer& o = ui_->offer;
    if (!o.open) return;
    if (docs_.front_doc()->id != o.doc || fd.popup_count >= std::size(fd.popups)) {
        o.open = false;
        return;
    }
    Font& font = frame_.font();
    const Look l = panels_.tab_looks().look;
    int win_w = 0, win_h = 0;
    frame_.window_px(&win_w, &win_h);
    const int cw = font.cell_w(), ch = font.cell_h();
    const u64 key = (static_cast<u64>(font.generation()) << 32) | (o.sel << 4) | o.items[0] | (o.items[1] << 16);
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
    p.x = std::clamp(o.x, 0, std::max(0, win_w - p.w));
    p.y = std::clamp(o.y + l.gap, 0, std::max(0, win_h - p.h));
    p.border_px = static_cast<float>(l.hair);
    p.ui = true;
    o.rect = {p.x, p.y, p.w, p.h};
    frame_.float_menu(p);
}

// In a diff tab whose changes can be staged: after the heading of the hunk
// the cursor is in, the key that stages it (or unstages it).
void GitFeature::view_note(FrameDesc& fd) {
    Doc& d = *docs_.front_doc();
    const u32 view = frame_.front_view();
    if (!d.gitview || view >= fd.view_count || layout_.panel_keys()) return;
    GitView& v = *d.gitview;
    if (!v.diff || v.kind == kViewOther || !vcs().staging()) return;
    GridSpec& grid = fd.views[view].grid;
    u64 cur_line = 0;
    bool lines = false;
    frame_.front_laid_out(&cur_line, &lines);
    const int hunk = v.hunk_at_row(cur_line);
    if (hunk < 0) return;
    const u64 head = v.row_of(v.diff->hunks[static_cast<size_t>(hunk)].first);
    if (head >= d.ed.buf.line_count()) return;
    Font& font = frame_.font();
    const u64 key = ((static_cast<u64>(hunk) * 4 + (lines ? 2 : 0) + v.kind) << 16) ^ (static_cast<u64>(font.generation()) << 48) ^ d.id;
    if (key != v.note_key) {
        v.note_key = key;
        const char* what = v.kind == kViewChanges ? (lines ? "stage the lines" : "stage") : (lines ? "unstage the lines" : "unstage");
        const Hint hints[] = {{"Enter", what}, {"e", "edit"}};
        const std::span<const Hint> shown(hints, lines ? 1 : 2);
        v.note_said = "Enter " + std::string(what) + (lines ? "" : ", e edit");
        TextBox box;
        box.resize(hints_width(shown, font), 1);
        put_hints(box, font, 0, 0, shown);
        v.note_cells = std::move(box.cells);
    }
    const u64 start = d.ed.buf.line_start(head);
    v.note = {head, d.ed.col_between(start, d.ed.line_end(head)) + 4, v.note_cells.data(), static_cast<u32>(v.note_cells.size())};
    ui_->note_add(grid, v.note, v.note_said);
}

// The hunk at the cursor in a tab of its own (appgithunk.cpp). In a file:
// its diff opened first, at the change there.
void GitFeature::hunk_edit() {
    Ui& g = *ui_;
    if (!cfg().git || !g.m().status.repo) return;
    if (!vcs().staging()) return status_.notify("Jujutsu stages nothing: the file itself is edited, and its change with it");
    const Doc& d = *docs_.front_doc();
    if (!d.gitview) {
        const std::string rel = d.ed.path.empty() ? std::string() : path_in_repo(g.m().status.root, full_path(d.ed.path));
        const u64 line = d.ed.buf.line_of(d.ed.cursor());
        const GitHunk* h = rel.empty() ? nullptr : hunk_on(d.hunks, line, d.ed.buf.line_count());
        if (!h) return status_.notify("No change at the cursor to edit");
        if (d.ed.modified()) return status_.notify("Save the file first: a hunk is edited as git has it");
        const bool staged = h->staged;
        open_view(vcs().file_diff(rel, staged), std::string(name_of(rel)) + (staged ? " (staged)" : " (changes)"), staged ? kViewStaged : kViewChanges, rel, h->line + 1);
        if (Doc* opened = docs_.front_doc(); opened->gitview) opened->gitview->edit = true;
        return;
    }
    const GitView& v = *d.gitview;
    if (!v.diff || v.kind == kViewOther) return status_.notify("Only a hunk of a file's changes, or of what is staged, can be edited");
    const int hunk = v.hunk_at_row(d.ed.buf.line_of(d.ed.cursor()));
    if (hunk < 0) return status_.notify("No hunk at the cursor");
    hunk_open(v.source, v.diff, static_cast<size_t>(hunk), v.kind == kViewStaged, std::string(name_of(v.path)));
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

std::string_view trimmed_view(std::string_view s) { return str_trim(s, kIsSpace); }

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
bool GitFeature::rebase_parse(const Doc& d, std::vector<RebaseLine>* out, std::string* why) const {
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

void GitFeature::rebase_open(const std::string& base) {
    Ui& g = *ui_;
    if (cfg().git && g.m().status.repo && !vcs().staging())
        return status_.notify("In a Jujutsu repository commits are changed one at a time: on a row in History, s squashes, n starts one, Backspace abandons");
    if (!cfg().git || !g.m().status.repo) return status_.notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    if (g.m().status.halfway()) return status_.notify("A rebase, merge, cherry-pick or revert is under way");
    if (Doc* open = show_tab(layout_, panels_, docs_, [](const Doc& d) { return d.rebase != nullptr; })) {  // (one at a time: that one, onto this base)
        Doc& d = *open;
        d.rebase->base = base;
        d.rebase->asked = true;
        d.read_only = true;
        d.title = "Rebase onto " + base;
        git_.text(d.id, {"log", "--reverse", "--format=%h%x1f%H%x1f%P%x1f%s%x1f%b%x1e", base + "..HEAD", "--"}, "Rebase");
        return;
    }
    Doc* d = docs_.new_doc();
    d->title = "Rebase onto " + base;
    d->read_only = true;  // (until the commits have come)
    d->rebase = std::make_shared<RebaseView>();
    d->rebase->base = base;
    d->rebase->asked = true;
    git_.text(d->id, {"log", "--reverse", "--format=%h%x1f%H%x1f%P%x1f%s%x1f%b%x1e", base + "..HEAD", "--"}, "Rebase");
    docs_.show_doc(d->id);
    panels_.panel_focus(false);
}

// The tab's text, once the commits have come: a line a commit, as git's
// to-do writes it, and a few lines of help after them.
void GitFeature::rebase_lay(Doc& d) {
    const RebaseView& rv = *d.rebase;
    std::string text;
    for (const RebaseView::Item& it : rv.items) {
        text += it.action;
        text.append(7 - std::min<size_t>(7, it.action.size()), ' ');
        text += it.hash + " " + (it.reword.empty() ? it.subject : it.reword) + "\n";
    }
    if (!text.empty()) text.pop_back();
    text += key_words(kRebaseHelp);
    d.measurer = {};
    d.read_only = false;
    d.ed.open_bytes({}, text);
    d.ed.mark_saved();
    d.ed.move_to(0, false);
    rebase_colour(d);
    layout_.split_stale(layout_.tab_split(d.id));
    status_.redraw();
}

// Its colours, made again whenever its text has changed (git_want): the
// action in the accent (unless picked), dropped lines muted, those folded
// into the one before quieter too, the hashes and the help muted.
void GitFeature::rebase_colour(Doc& d) {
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
    layout_.split_stale(layout_.tab_split(d.id));
}

bool GitFeature::rebase_key(const SDL_KeyboardEvent& k) {
    Doc& d = *docs_.front_doc();
    RebaseView& rv = *d.rebase;
    if ((k.mod & kPrimaryMod) && k.key == SDLK_S) {
        rebase_start();
        panels_.key_taken();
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
    panels_.key_taken();  // (Option and a letter types a character of its own on a Mac)
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    const u64 a = d.ed.buf.line_start(row);
    const u64 b = row + 1 < d.ed.buf.line_count() ? d.ed.buf.line_start(row + 1) - 1 : d.ed.buf.size();
    const std::string line = d.ed.buf.text(a, b - a);
    const size_t sp = line.find(' ');
    const std::string_view was = rebase_action(std::string_view(line).substr(0, sp));
    if (was.empty() || was == "exec" || was == "break") {
        status_.notify("Not a commit's line");
        return true;
    }
    const size_t h = line.find_first_not_of(' ', sp);
    const size_t h_end = h == std::string::npos ? line.size() : std::min(line.size(), line.find(' ', h));
    const std::string hash = h == std::string::npos ? std::string() : line.substr(h, h_end - h);
    std::string subject = h_end < line.size() ? std::string(trimmed_view(std::string_view(line).substr(h_end))) : std::string();
    auto put = [this, id = d.id, row](const std::string& act, const std::string& hash_, const std::string& subj) {
        Doc* doc = docs_.find_doc(id);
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
        if (cfg().modal) docs_.vim_attach();
        rebase_colour(*doc);
        status_.redraw();
    };
    if (std::string_view(action) == "reword") {  // a new subject for it
        status_.ask("Subject", subject, [put, hash](const std::string& typed) {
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
            status_.notify("Nothing before it to fold it into");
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
void GitFeature::rebase_start() {
    Doc& d = *docs_.front_doc();
    if (!d.rebase || d.rebase->items.empty() || d.rebase->asked) return;
    const RebaseView rv = *d.rebase;
    std::vector<RebaseLine> lines;
    std::string why;
    if (!rebase_parse(d, &lines, &why)) return status_.notify("Not started: " + why, 1);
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
    Ui& g = *ui_;
    g.m().busy = "Rebase";
    g.m().rebasing.clear();  // (not the last Rebase onto, to be offered again)
    g.m().note.clear();
    git_.run({"-c", "sequence.editor=cat >", "rebase", "-i", rv.base}, "Rebase", todo);
    ++gen_;
    layout_.tab_close_here(d.id);
}

// The rebase tab in front, for the tests: each commit's action and subject,
// as its text reads now.
std::string GitFeature::rebase_dump() {
    const Doc& d = *docs_.front_doc();
    if (!d.rebase) return "no rebase";
    std::vector<RebaseLine> lines;
    std::string why;
    if (!rebase_parse(d, &lines, &why)) return why;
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
//
// A file git has no conflict for (committed with its markers in, written by
// another program, in no repository) is merged from its own markers.
void GitFeature::merge_open(const std::string& full) {
    Ui& g = *ui_;
    if (show_tab(layout_, panels_, docs_, [&](const Doc& d) { return d.merge && d.merge->full == full; })) return;
    const std::string rel = cfg().git && g.m().status.repo ? path_in_repo(g.m().status.root, full) : std::string();
    if (rel.empty()) {
        std::string text, why;
        if (!merge_file_read(full, &text, &why)) return status_.notify("Cannot read " + full + ": " + why, 2);
        std::string shown = text;
        const u8 encoding = merge_as_text(&shown, {});
        auto m = std::make_shared<GitMerge>(read_conflicts(shown));
        m->encoding = encoding;
        if (!m->open()) return status_.notify(std::string(name_of(full)) + " has no conflict markers");
        merge_alone(full, std::move(m), key_words("Cmd+S") + " saves", std::move(text));
        return;
    }
    // (Three columns want the room: in a split of the files', not the
    // bottom panel's beside the terminal that had the keyboard last.)
    input_.keys_to_files();
    Doc* d = docs_.new_doc();
    d->title = std::string(name_of(rel)) + " (merge)";
    d->read_only = true;
    d->merge = std::make_shared<MergeView>();
    d->merge->full = full;
    d->merge->rel = rel;
    d->merge->asked = true;
    git_.merge(d->id, full);
    docs_.show_doc(d->id);
    panels_.panel_focus(false);
}

// blit --merge (git mergetool): the three versions given as files, merged
// into `merged`, in a merge tab as a conflicted file's is (theirs, the
// result, yours). Cmd+S writes the result there; nothing is staged (git
// mergetool does that). The tab's document, 0 when a file cannot be read.
u64 GitFeature::merge_files(const std::string& local, const std::string& remote, const std::string& base, const std::string& merged) {
    std::string yours, theirs, was, file;  // (was: none where both sides added the file; file: what git wrote there, its markers in it)
    const std::pair<const std::string*, std::string*> read[] = {{&local, &yours}, {&remote, &theirs}, {&base, &was}, {&merged, &file}};
    for (const auto& [path, text] : read) {
        std::string why;
        if (text != &was && text != &file && !fs_kind(*path)) return status_.notify("Cannot read " + *path + ": there is no such file", 2), 0;
        if (!merge_file_read(*path, text, &why)) return status_.notify("Cannot read " + *path + ": " + why, 2), 0;
    }
    std::string disk = file;  // (its bytes, which a save looks for)
    const u8 encoding = merge_as_text(&file, {&yours, &theirs, &was});
    auto m = std::make_shared<GitMerge>(merge_with_file(was, yours, theirs, file));
    m->encoding = encoding;
    const bool afresh = merge_leaves_out(*m, yours, theirs, file);
    return merge_alone(merged, std::move(m), key_words("Cmd+S") + " saves, closing the tab hands it back", std::move(disk), afresh);
}

// A merge tab of a file git is not asked about, saved and not staged.
u64 GitFeature::merge_alone(const std::string& full, std::shared_ptr<GitMerge> m, const std::string& then, std::string disk, bool afresh) {
    input_.keys_to_files();
    Doc* d = docs_.new_doc();
    const std::string name(name_of(full));
    d->title = name + " (merge)";
    d->read_only = true;
    d->merge = std::make_shared<MergeView>();
    d->merge->full = full;
    d->merge->rel = name;
    d->merge->alone = true;
    d->merge->m = std::move(m);
    d->merge->disk = std::move(disk);
    d->merge->afresh = afresh;
    docs_.show_doc(d->id);
    panels_.panel_focus(false);
    i64 first = -1;
    for (size_t k = 0; k < d->merge->m->chunks.size() && first < 0; ++k)
        if (d->merge->m->chunks[k].kind == GitMerge::Chunk::kConflict) first = static_cast<i64>(k);
    merge_lay(*d, first);
    const u32 open = d->merge->m->open();
    status_.notify(name + ": " + (open ? std::to_string(open) + (open == 1 ? " conflict" : " conflicts") + " to settle; " + then : "no conflicts; " + key_words("Cmd+S") + " saves"));
    return d->id;
}

// The merge laid out (again) as wide as the split, the cursor where it was,
// or at the first row of chunk `chunk`.
void GitFeature::merge_lay(Doc& d, i64 chunk) {
    MergeView& mv = *d.merge;
    if (!mv.m) return;
    Pane* const where = layout_.tab_split(d.id);
    const u32 cols = layout_.split_cols(where ? where : input_.keys_split());
    GitMergeView view;
    const bool base = merge_base_ < 0 ? cols >= kFourColumns : merge_base_ > 0;
    merge_view(*mv.m, cols, d.ed.tab_width, &view, base);
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    mv.cols = cols;
    mv.chunk_of_row = std::move(view.chunk_of_row);
    d.measurer = {};  // (it may be reading the text that goes)
    if (cfg().modal && where == input_.keys_split() && docs_.front_doc() == &d) input_.vim_visual_end();  // (Visual mode's ends are in the text that goes)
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
    colour_code(d, std::move(view.codes), std::move(view.runs), false, mv.rel);
    u64 to = std::min<u64>(row, d.ed.buf.line_count() - 1);
    if (chunk >= 0)
        for (size_t r = 0; r < mv.chunk_of_row.size(); ++r)
            if (mv.chunk_of_row[r] == static_cast<u32>(chunk)) {
                to = r;
                break;
            }
    d.ed.move_to(d.ed.buf.line_start(to), false);
    if (where) {
        layout_.split_stale(where);
        layout_.tab_cursor_shown(d.id);  // (where it is in front)
    }
    status_.redraw();
}

bool GitFeature::merge_key(const SDL_KeyboardEvent& k) {
    Doc& d = *docs_.front_doc();
    MergeView& mv = *d.merge;
    if ((k.mod & kPrimaryMod) && k.key == SDLK_S) {
        merge_save();
        panels_.key_taken();
        return true;
    }
    if (!mv.m || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    if (cfg().modal && input_.vim_half_typed(true)) return false;  // (not while a command or a search is typed)
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    using C = GitMerge::Chunk;
    switch (k.key) {
        case SDLK_T: shift ? merge_take_all(C::kTakeTheirs) : merge_take(C::kTakeTheirs, false); break;
        case SDLK_Y: shift ? merge_take_all(C::kTakeYours) : merge_take(C::kTakeYours, false); break;
        case SDLK_B: merge_take(shift ? C::kTakeTheirsYours : C::kTakeYoursTheirs, false); break;
        case SDLK_E: merge_take(C::kTakeEach, false); break;
        case SDLK_X: merge_take(C::kOpen, false); break;
        case SDLK_A: merge_take(C::kTakeEach, true); break;
        case SDLK_C:
            if (shift) return false;
            merge_base_toggle();
            break;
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
                    if (cfg().modal) input_.vim_visual_end();
                    d.ed.move_to(d.ed.buf.line_start(r), false);
                    docs_.cursor_shown();
                    break;
                }
            break;
        }
        default: return false;
    }
    panels_.key_taken();  // (the letter is not typed after it)
    status_.redraw();
    return true;
}

// The conflict at the cursor taken as `take` (or, all_simple, each side's
// changes in every simple conflict still open).
void GitFeature::merge_take(u8 take, bool all_simple) {
    Doc& d = *docs_.front_doc();
    if (!d.merge || !d.merge->m) return;
    MergeView& mv = *d.merge;
    using C = GitMerge::Chunk;
    if (all_simple) {
        u32 n = 0;
        for (C& c : mv.m->chunks)
            if (c.kind == C::kConflict && c.simple && c.take == C::kOpen) c.take = C::kTakeEach, ++n;
        if (n == 0) return status_.notify("No simple conflicts to resolve");
        merge_lay(d, -1);
        return;
    }
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    const u32 at = row < mv.chunk_of_row.size() ? mv.chunk_of_row[row] : ~0u;
    if (at == ~0u || mv.m->chunks[at].kind != C::kConflict) return status_.notify("No conflict at the cursor");
    C& c = mv.m->chunks[at];
    if (take == C::kTakeEach && !c.simple) return status_.notify("Both sides changed the same lines here");
    c.take = static_cast<C::Take>(take);
    merge_lay(d, at);
}

// Every conflict of the merge in front taken as one side has it, those
// settled already too (a generated file, a lock file).
void GitFeature::merge_take_all(u8 take) {
    Doc& d = *docs_.front_doc();
    if (!d.merge || !d.merge->m) return status_.notify("Not in a merge tab (\"Git: Merge the file's conflicts\" opens one)");
    using C = GitMerge::Chunk;
    size_t n = 0;
    for (C& c : d.merge->m->chunks)
        if (c.kind == C::kConflict) c.take = static_cast<C::Take>(take), ++n;
    if (!n) return status_.notify("No conflicts in this merge");
    merge_lay(d, -1);
    status_.notify(std::string(take == C::kTakeTheirs ? "Theirs" : "Yours") + (n == 1 ? " taken for the one conflict" : " taken for " + std::to_string(n) + " conflicts") + ": " + key_words("Cmd+S") + " saves");
}

void GitFeature::merge_base_toggle() {
    Doc& d = *docs_.front_doc();
    if (!d.merge || !d.merge->m) return status_.notify("Not in a merge tab");
    const bool shown = merge_base_ < 0 ? d.merge->cols >= kFourColumns : merge_base_ > 0;
    merge_base_ = shown ? 0 : 1;
    // (The cursor stays on the conflict it was on, whose rows may be more or fewer.)
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    const u32 at = row < d.merge->chunk_of_row.size() ? d.merge->chunk_of_row[row] : ~0u;
    layout_.each_tab([&](Doc& other, bool) {
        if (other.merge && other.merge->m) merge_lay(other, &other == &d && at != ~0u ? static_cast<i64>(at) : -1);
    });
}

// The result written to the file; staged once no conflict is open. Asked
// first where the file has what someone did by hand and the result has not.
void GitFeature::merge_save() {
    Doc& d = *docs_.front_doc();
    if (!d.merge || !d.merge->m) return;
    MergeView& mv = *d.merge;
    std::string err, now;
    size_t lost = 0;
    std::string result = encoding_encode(mv.m->result(), static_cast<Encoding>(mv.m->encoding), &lost);
    if (lost) {  // (the other side has text the file's encoding has no way to write)
        const std::string in = encoding_name(static_cast<Encoding>(mv.m->encoding));
        if (!status_.confirm(std::to_string(lost) + (lost == 1 ? " character" : " characters") + " of the merge cannot be written in " + in + ", which " + mv.rel + " is in. Save it as UTF-8?", "Save as UTF-8"))
            return status_.notify("Not saved: " + mv.rel + " is in " + in + ", which has no way to write all of the merge", 1);
        mv.m->encoding = static_cast<u8>(Encoding::kUtf8);
        result = mv.m->result();
    }
    if (!merge_file_read(mv.full, &now, &err)) return status_.notify("Not saved: " + mv.rel + " could not be looked at first: " + err, 2);
    if ((mv.afresh || now != mv.disk) && now != result) {
        const std::string what = mv.afresh ? " was settled by hand before this merge was opened" : " has changed since this merge was opened";
        if (!status_.confirm(mv.rel + what + ", and the merge does not have that. Write the merge over it?", "Overwrite"))
            return status_.notify("Not saved: " + mv.rel + " is as it was" + (mv.afresh ? "" : ". Close this tab and open the merge again to go on from it"));
    }
    if (!fs_write(mv.full, result, &err)) return status_.notify("Cannot write " + mv.rel + ": " + err);
    mv.disk = std::move(result);
    mv.afresh = false;
    session_.reload_changed();  // (the file, where it is open)
    const u32 open = mv.m->open();
    if (mv.alone) return status_.notify(open ? "Saved " + mv.rel + ", with " + std::to_string(open) + (open == 1 ? " conflict" : " conflicts") + " open" : "Saved " + mv.rel);
    Ui& g = *ui_;
    const bool staging = vcs().staging();
    if (open) return status_.notify("Saved, with " + std::to_string(open) + (open == 1 ? " conflict" : " conflicts") + (staging ? " open: not staged" : " open"));
    if (!staging) {  // (the file is all jj goes by)
        git_.refresh();
        return status_.notify("Saved " + mv.rel + ": its conflicts are settled");
    }
    g.m().busy = "Stage";
    g.m().note.clear();
    git_.run({"add", "--", git_pathspec(mv.rel)}, "Stage");
    ++gen_;
    status_.notify("Saved and staged " + mv.rel);
}

// What git says after a line of the text in front, as last drawn, for the
// tests: a hunk's keys, who last changed the cursor's line.
std::string GitFeature::line_note_dump() { return ui_->note_said.empty() ? "no note" : ui_->note_said; }

// The merge tab in front, for the tests: each chunk that is a change (its
// kind and what is taken), and how many conflicts are open.
std::string GitFeature::merge_dump() {
    const Doc& d = *docs_.front_doc();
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
void GitFeature::compare_pick() {
    Ui& g = *ui_;
    if (!cfg().git || !g.m().status.repo) return status_.notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    Doc& d = *docs_.front_doc();
    if (d.file().empty() || d.gitview || d.term || d.prof || d.loading) return status_.notify("Not a file in the repository");
    const std::string rel = path_in_repo(g.m().status.root, full_path(d.file()));
    if (rel.empty()) return status_.notify("Not in the repository");
    std::vector<std::string> revs, rows;
    for (const GitBranch& b : g.m().branches) {
        if (b.current && vcs().staging()) continue;  // (a bookmark is only near the change, not the same)
        revs.push_back(b.name);
        rows.push_back(b.name + "  \xC2\xB7 " + (b.remote ? "remote " : "") + vcs().branch_said());
    }
    for (const std::string& t : g.m().tags) {
        revs.push_back(t);
        rows.push_back(t + "  \xC2\xB7 tag");
    }
    for (const GitCommit& c : g.m().log) {
        revs.push_back(c.full.empty() ? c.hash : c.full);
        rows.push_back(c.hash + "  " + c.subject + "  \xC2\xB7 " + c.author + ", " + c.when);
    }
    const Vcs& vcs = ui_->panel.vcs();
    revs.push_back(vcs.base());
    rows.push_back(std::string(vcs.base()) + "  \xC2\xB7 " + vcs.base_said());
    const std::string name(name_of(rel));
    status_.choose("Compare " + name + " with", std::move(rows), [this, revs, rel, name](int i) {
        if (i < 0 || static_cast<size_t>(i) >= revs.size()) return;
        compare(revs[static_cast<size_t>(i)], rel);
    });
    status_.choose_typed([this, rel](const std::string& typed) {
        const size_t a = typed.find_first_not_of(" \t"), b = typed.find_last_not_of(" \t");
        if (a != std::string::npos) compare(typed.substr(a, b + 1 - a), rel);
    });
}

// "Git: Browse the files of a commit…": a branch, a tag, a commit of
// History's or any revision typed, its files a top folder of the Files tab.
void GitFeature::browse_pick() {
    Ui& g = *ui_;
    if (!cfg().git || !g.m().status.repo) return status_.notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    std::vector<std::string> revs, rows;
    for (const GitCommit& c : g.m().log) {
        revs.push_back(c.full.empty() ? c.hash : c.full);
        rows.push_back(c.hash + "  " + c.subject + "  \xC2\xB7 " + c.author + ", " + c.when);
    }
    for (const GitBranch& b : g.m().branches) {
        revs.push_back(b.name);
        rows.push_back(b.name + "  \xC2\xB7 " + (b.remote ? "remote " : "") + vcs().branch_said());
    }
    for (const std::string& t : g.m().tags) {
        revs.push_back(t);
        rows.push_back(t + "  \xC2\xB7 tag");
    }
    status_.choose("Browse the files of", std::move(rows), [this, revs](int i) {
        if (i >= 0 && static_cast<size_t>(i) < revs.size()) browse(revs[static_cast<size_t>(i)]);
    });
    status_.choose_typed([this](const std::string& typed) {
        if (const std::string rev(str_trim(typed)); !rev.empty()) browse(rev);
    });
}

// (By its commit's own hash: a branch that moves on leaves what is being read as it is.)
void GitFeature::browse(const std::string& rev) {
    Ui& g = *ui_;
    if (rev.starts_with('-')) return status_.notify("\"" + rev + "\" is no revision", 1);
    const bool jj = g.m().status.kind == VcsKind::kJj;
    std::vector<std::string> args = jj ? std::vector<std::string>{"jj", "log", "--no-graph", "-n", "1", "-T", "commit_id", "-r", rev}
                                       : std::vector<std::string>{"rev-parse", "--verify", "--quiet", rev + "^{commit}"};
    repo_.git_ask(std::move(args), "Find " + rev, [this, rev, root = g.m().status.root](bool ok, const std::string& said) {
        const std::string hash(str_trim(std::string_view(said).substr(0, said.find('\n'))));
        if (!ok || !is_object_id(hash)) return status_.notify("There is no revision \"" + rev + "\" here", 1);
        panels_.browse_tree(git_address(root, hash));
    });
}

// "Git: Merge another branch…", "Switch branch…", "Rebase onto branch…":
// the branches listed, local ones first (a name not listed may be typed).
void GitFeature::branch_pick(const std::string& prompt, std::string_view action) {
    Ui& g = *ui_;
    std::vector<std::string> names, rows;
    for (const bool remote : {false, true})
        for (const GitBranch& b : g.m().branches) {
            if ((b.current && vcs().staging()) || b.remote != remote) continue;
            names.push_back(b.name);
            rows.push_back(b.name + "  \xC2\xB7 " + (b.remote ? "remote " : "") + vcs().branch_said());
        }
    const std::string act(action);
    auto go = [this, act](const std::string& name) {
        if (name.empty()) return;
        repo_.panel_show_git();
        command(act, name);
    };
    if (names.empty()) return status_.ask(prompt, {}, go);
    status_.choose(prompt, std::move(rows), [names, go](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) go(names[static_cast<size_t>(i)]);
    });
    status_.choose_typed([go](const std::string& typed) {
        const size_t a = typed.find_first_not_of(" \t"), b = typed.find_last_not_of(" \t");
        if (a != std::string::npos) go(typed.substr(a, b + 1 - a));
    });
}

// "Jujutsu: Edit a change…", "Rebase onto a change…", "Abandon a change…":
// History's changes, newest first (`mutable_only`: those that may be
// rewritten), a bookmark or any revision to be typed.
void GitFeature::change_pick(const std::string& prompt, std::string_view action, bool mutable_only) {
    Ui& g = *ui_;
    if (g.m().status.kind != VcsKind::kJj) return command(action, {});  // (said there: it is Jujutsu's)
    std::vector<std::string> ids, rows;
    for (const GitCommit& c : g.m().log) {
        if (mutable_only && (c.marks & GitCommit::kImmutable)) continue;
        ids.push_back(c.hash);
        rows.push_back(c.hash + "  " + (c.subject.empty() ? std::string("(no description set)") : c.subject) + "  \xC2\xB7 " + c.author + ", " + c.when);
    }
    const std::string act(action);
    auto go = [this, act](const std::string& typed) {
        const size_t a = typed.find_first_not_of(" \t"), b = typed.find_last_not_of(" \t");
        if (a == std::string::npos) return;
        repo_.panel_show_git();
        command(act, typed.substr(a, b + 1 - a));
    };
    if (ids.empty()) return status_.ask(prompt, {}, go);
    status_.choose(prompt, std::move(rows), [ids, go](int i) {
        if (i >= 0 && static_cast<size_t>(i) < ids.size()) go(ids[static_cast<size_t>(i)]);
    });
    status_.choose_typed(go);
}

void GitFeature::compare(const std::string& rev, const std::string& rel) {
    open_view(vcs().file_since(rev, rel), std::string(name_of(rel)) + " (against " + vcs_short(rev) + ")", kViewOther, rel);
}

// ---------------------------------------------------------------- the project's diff

// "Git: Compare the project with…" (every file as it is against a branch,
// a tag or a commit) or, `branch`, "Git: Compare the branch with…" (what
// the branch checked out has committed since it left the one picked).
void GitFeature::project_pick(bool branch) {
    Ui& g = *ui_;
    if (!cfg().git || !g.m().status.repo) return status_.notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    std::vector<std::string> revs, rows;
    // (the branch it follows first, for a branch: what it is most often compared with)
    const std::string up = g.m().status.upstream;
    if (branch && !up.empty()) {
        revs.push_back(up);
        rows.push_back(up + "  \xC2\xB7 the " + vcs().branch_said() + " it follows");
    }
    for (const GitBranch& b : g.m().branches) {
        if ((b.current && vcs().staging()) || (branch && b.name == up)) continue;
        revs.push_back(b.name);
        rows.push_back(b.name + "  \xC2\xB7 " + (b.remote ? "remote " : "") + vcs().branch_said());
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
        const Vcs& vcs = ui_->panel.vcs();
        revs.push_back(vcs.base());
        rows.push_back(std::string(vcs.base()) + "  \xC2\xB7 " + vcs.base_said() + " (every change not committed)");
    }
    const std::string here = g.m().status.branch.empty() ? std::string(this->vcs().base()) : g.m().status.branch;
    status_.choose(branch ? "Compare " + here + " with" : std::string("Compare the project with"), std::move(rows), [this, revs, branch](int i) {
        if (i >= 0 && static_cast<size_t>(i) < revs.size()) project_diff(revs[static_cast<size_t>(i)], branch);
    });
    status_.choose_typed([this, branch](const std::string& typed) {
        const size_t a = typed.find_first_not_of(" \t"), b = typed.find_last_not_of(" \t");
        if (a != std::string::npos) project_diff(typed.substr(a, b + 1 - a), branch);
    });
}

// The diff tab of the whole project: the files changed, then their hunks.
// Enter on a file's line goes to its diff; on a hunk's line, to the file
// at that line.
void GitFeature::project_diff(const std::string& rev, bool branch) {
    Ui& g = *ui_;
    if (!cfg().git || !g.m().status.repo) return status_.notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    const Vcs& vcs = ui_->panel.vcs();
    const std::string shown = vcs_short(rev);
    const std::string here = g.m().status.branch.empty() ? std::string(vcs.base()) : g.m().status.branch;
    const std::string title = branch ? here + " since " + shown + " (branch)" : rev == "HEAD" || rev == vcs.base() ? std::string("All changes") : "Project (against " + shown + ")";
    open_view(vcs.project_since(rev, branch), title, kViewOther, {});
}

// Enter in a diff tab of more than one file: on a line of its list of
// files, that file's diff in it; on a hunk's line, the file at that line
// (as it is now: its new side's line, or for a line taken away, the line
// after where it was).
bool GitFeature::view_goto_file(Doc& d) {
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
    const std::string root = ui_->m().status.root;
    if (h < 0) {  // a line of the list of files (" path | 3 ++-"): that file's diff, below
        const std::string_view s = line_at(l);
        const size_t bar = s.find(" | ");
        if (bar == std::string_view::npos) return false;
        std::string_view name = s.substr(0, bar);
        while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
        while (!name.empty() && name.back() == ' ') name.remove_suffix(1);
        if (name.empty()) return false;
        // (By its name as it is, then as a renamed file's now. Its first
        // hunk, or its heading where it has none: a file only renamed, a
        // binary one.)
        const std::string now = stat_name_now(name);
        for (const std::string_view as : {name, std::string_view(now)}) {
            const bool shortened = as.starts_with("...");  // (a long path cut at its start)
            const std::string tail = shortened ? std::string(as.substr(3)) : " b/" + std::string(as);
            u32 k = l + 1;
            while (k < v.diff->lines() && !(line_at(k).starts_with("diff --git ") && line_at(k).ends_with(tail))) ++k;
            if (k == v.diff->lines()) continue;
            const auto hk = std::ranges::find(v.diff->hunks, k, &GitDiff::Hunk::head0);
            d.ed.move_to(d.ed.buf.line_start(std::min<u64>(v.row_of(hk == v.diff->hunks.end() ? k : hk->first), d.ed.buf.line_count() - 1)), false);
            docs_.cursor_shown();
            status_.redraw();
            return true;
        }
        return false;
    }
    const GitDiff::Hunk& hk = v.diff->hunks[static_cast<size_t>(h)];
    std::string path;
    for (u32 k = hk.head0; k < hk.head1; ++k)
        if (const std::string_view s = line_at(k); s.starts_with("+++ ")) path = std::string(s.substr(4));
    if (path == "/dev/null") return status_.notify("That file is taken away: nothing to open"), true;
    if (path.starts_with("b/") && (fs_kind(root + "/" + path) != 1 || fs_kind(root + "/" + path.substr(2)) == 1)) path = path.substr(2);
    if (path.empty()) return false;
    u32 n = hk.new_start ? hk.new_start : 1;
    for (u32 k = hk.first + 1; k < l && k < hk.last; ++k) {
        const std::string_view s = line_at(k);
        if (s.empty() || s[0] == ' ' || s[0] == '+') ++n;
    }
    input_.remember_place();
    docs_.go_to(root + "/" + path, n, 0);
    return true;
}

// ---------------------------------------------------------------- a file's history

// The commits that changed the file in front (followed through renames),
// or the lines chosen in it (the cursor's, if none: as git log -L finds
// them in the commits before), each with its change, in a diff tab. Enter
// on a commit there shows all of it.
void GitFeature::history(bool lines) {
    Ui& g = *ui_;
    if (!cfg().git || !g.m().status.repo) return status_.notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    Doc& d = *docs_.front_doc();
    if (d.file().empty() || d.gitview || d.term || d.prof || d.loading) return status_.notify("Not a file in the repository");
    const std::string rel = path_in_repo(g.m().status.root, full_path(d.file()));
    if (rel.empty()) return status_.notify("Not in the repository");
    if (lines && d.page_of.empty()) {
        const u64 a = std::min(d.ed.cursor(), d.ed.anchor()), b = std::max(d.ed.cursor(), d.ed.anchor());
        const u64 first = d.ed.buf.line_of(a);
        u64 last = d.ed.buf.line_of(b);
        if (last > first && b == d.ed.buf.line_start(last)) --last;  // (a selection to the start of a line ends on the line before)
        return history_of(d, first, last);
    }
    open_view(vcs().file_history(rel), std::string(name_of(rel)) + " (history)", kViewOther, {});
}

void GitFeature::history_of(const Doc& d, u64 first, u64 last) {
    Ui& g = *ui_;
    if (!cfg().git || !g.m().status.repo) return status_.notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    if (d.ed.path.empty()) return status_.notify("Not a file in the repository");
    const std::string rel = path_in_repo(g.m().status.root, full_path(d.ed.path));
    if (rel.empty()) return status_.notify("Not in the repository");
    // (jj has no history of lines: git has it, where its folder is there too.)
    if (g.m().status.kind == VcsKind::kJj && !g.m().status.change.colocated) {
        status_.notify("jj has no history of chosen lines: the whole file's is shown");
        return open_view(vcs().file_history(rel), std::string(name_of(rel)) + " (history)", kViewOther, {});
    }
    std::vector<std::string> args{"log", "--pretty=medium", "--no-ext-diff"};
    const std::string span = std::to_string(first + 1) + "," + std::to_string(last + 1);
    args.push_back("-L" + span + ":" + rel);
    const std::string title = std::string(name_of(rel)) + ":" + std::to_string(first + 1) + (last > first ? "-" + std::to_string(last + 1) : std::string()) + " (history)";
    open_view(std::move(args), title, kViewOther, {});
}

// A web link to the lines chosen (the cursor's, if none) as the commit
// checked out has them, on the server origin is on (GitHub, GitLab,
// Bitbucket, Gitea and the like: see permalink()), put on the clipboard.
// In a blame tab, as that tab's commit has them. Said with the link, and
// with what may make it show other lines: changes since the commit, or a
// commit the server does not have yet.
void GitFeature::permalink() {
    Ui& g = *ui_;
    if (!cfg().git || !g.m().status.repo) return status_.notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    const GitStatus& st = g.m().status;
    Doc& d = *docs_.front_doc();
    std::string rel = d.blame_at.empty() ? std::string() : d.blame_rel;
    std::string sha = d.blame_at.empty() ? st.head_full : d.blame_at;
    if (rel.empty()) {
        if (d.file().empty() || d.gitview || d.term || d.loading) return status_.notify("Not a file in the repository");
        rel = path_in_repo(st.root, full_path(d.file()));
    }
    if (rel.empty()) return status_.notify("Not in the repository");
    if (sha.empty()) return status_.notify("Nothing committed yet");
    std::string url = st.origin;
    if (url.empty()) return status_.notify("No remote called origin to link to");
    const u64 a = std::min(d.ed.cursor(), d.ed.anchor()), b = std::max(d.ed.cursor(), d.ed.anchor());
    const u32 first = static_cast<u32>(d.ed.buf.line_of(a));
    u32 last = static_cast<u32>(d.ed.buf.line_of(b));
    if (last > first && b == d.ed.buf.line_start(last)) --last;  // (a selection to the start of a line ends on the line before)
    const std::string kind = forge();
    const std::string link = blit::permalink(url, kind, sha, rel, first + 1, last + 1);
    if (link.empty()) return status_.notify("Cannot make a web address of origin's URL (" + url + ")", 1);
    if (workspace_.windowed()) SDL_SetClipboardText(link.c_str());
    std::string note;
    if (d.blame_at.empty()) {
        for (const GitHunk& h : d.hunks)
            if (h.line <= last && h.line + std::max<u32>(h.count, 1) > first) note = " (these lines have changed since the commit: the link shows them as it has them)";
        if (note.empty() && st.ahead > 0) note = " (the commit is not on the server until it is pushed)";
    }
    // (A server blit cannot tell the kind of from its name: the link is in
    // GitHub's form, the commonest, and how to say otherwise is said.)
    const std::string host = forge_host(url);
    if (note.empty() && cfg().git_forge == "auto" && !forge_named(url) && std::ranges::none_of(cfg().git_forges, [&](const auto& f) { return f.first == host; }))
        note = " (" + host + " is taken for a GitHub server: if it is GitLab's, Gitea's or Bitbucket's, say so with git.forges[\"" + host + "\"] = \"gitlab\" in init.lua)";
    status_.notify("Copied " + link + note);
}

// The commit a line of a history tab (or any log with patches) is in: the
// last "commit <hash>" at or above it.
std::string GitFeature::commit_at(const Doc& d) {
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
void GitFeature::blame_commit() {
    Ui& g = *ui_;
    Doc& d = *docs_.front_doc();
    if (!cfg().git || !g.m().status.repo) return status_.notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    if (d.blame_at.empty() && (d.ed.path.empty() || d.gitview || d.term || d.read_only)) return status_.notify("Not a file in the repository");
    d.blame_then = d.ed.buf.line_of(d.ed.cursor());
    d.blame_then_do = 1;
    if (d.blame && d.blame_rev == d.ed.revision()) return blame_then(d);
    d.blame_on = true;
    layout_.split_stale(input_.keys_split());
    status_.redraw();
}

// The file as the parent of the commit that last changed the cursor's line
// had it, blamed, in a tab, the cursor on that line's place there: blame
// before that commit. In such a tab, again from there.
void GitFeature::blame_back() {
    Ui& g = *ui_;
    Doc& d = *docs_.front_doc();
    if (!cfg().git || !g.m().status.repo) return status_.notify(g.m().status.missing.empty() ? "Not in a git repository" : g.m().status.missing, g.m().status.missing.empty() ? 0 : 1);
    if (d.blame_at.empty() && (d.ed.path.empty() || d.gitview || d.term || d.read_only)) return status_.notify("Not a file in the repository");
    d.blame_then = d.ed.buf.line_of(d.ed.cursor());
    d.blame_then_do = 2;
    if (d.blame && d.blame_rev == d.ed.revision()) return blame_then(d);
    d.blame_on = true;
    layout_.split_stale(input_.keys_split());
    status_.redraw();
}

// What was asked of a line's blame, now that it is here.
void GitFeature::blame_then(Doc& d) {
    const u64 line = d.blame_then;
    const u8 what = d.blame_then_do;
    d.blame_then = ~0ull;
    d.blame_then_do = 0;
    if (!d.blame || line >= d.blame->lines.size()) return status_.notify("No blame for that line");
    const GitBlame::Commit& c = d.blame->commits[d.blame->lines[line]];
    if (c.hash.find_first_not_of('0') == std::string::npos) return status_.notify("That line is not committed yet");
    const std::string shown = c.hash.substr(0, 10);
    if (what == 1) {
        open_view(vcs().show(c.hash), shown, kViewOther, {});
        return;
    }
    if (c.previous.empty()) return status_.notify("That line came in with " + shown + ", the first commit of the file: nothing before it");
    const u32 orig = line < d.blame->orig.size() ? d.blame->orig[line] : 0;
    blame_open(c.previous, c.previous_path.empty() ? c.path : c.previous_path, orig ? orig - 1 : 0);
}

// A blame tab: a file as a commit had it (`rel`, its name there), blamed,
// the cursor on `line` (from 0). One already open of the same is shown.
// Enter shows the commit that last changed the line there; "Git: Blame
// the line's commit's parent" goes back again.
void GitFeature::blame_open(const std::string& rev, const std::string& rel, u32 line, bool blame) {
    const std::string shown = vcs_short(rev);
    const std::string title = std::string(name_of(rel)) + " at " + shown + (blame ? " (blame)" : "");
    Pane* in = nullptr;
    size_t at = 0;
    u64 open = 0;
    if (layout_.tab_where([&](const Doc& d) { return d.blame_at == rev && d.blame_rel == rel && (open = d.id) != 0; }, &in, &at)) {
        Doc& d = *docs_.find_doc(open);
        if (blame) d.blame_on = true;
        layout_.tab_focus_at(in, at);
        panels_.panel_focus(false);
        d.ed.move_to(d.ed.buf.line_start(std::min<u64>(line, d.ed.buf.line_count() - 1)), false);
        docs_.cursor_shown();
        return;
    }
    Doc* d = docs_.new_doc();
    d->title = title;
    d->read_only = true;
    d->blame_at = rev;
    d->blame_rel = rel;
    d->blame_on = blame;
    d->goto_line = line;
    docs_.show_doc(d->id);
    panels_.panel_focus(false);
    git_.text(d->id, vcs().file_at(rev, rel), {});
    status_.redraw();
}

// ---------------------------------------------------------------- in the text view

// Who last changed the cursor's line, after the end of that line. (And in
// a diff tab, the key for the hunk the cursor is in; and the box a change's
// mark offers.)
void GitFeature::note(FrameDesc& fd) {
    Ui& g = *ui_;
    g.note_said.clear();
    offer_layout(fd);
    before_layout(fd);
    view_note(fd);
    const Doc& d = *docs_.front_doc();
    const u32 view = frame_.front_view();
    if (!blame_shown(d) || view >= fd.view_count || !d.blame || d.blame_rev != d.ed.revision() || layout_.panel_keys()) return;
    GridSpec& grid = fd.views[view].grid;
    u64 cur_line = 0;
    bool selected = false;
    frame_.front_laid_out(&cur_line, &selected);
    if (cur_line >= d.blame->lines.size() || std::ranges::any_of(grid.notes, [&](const GridNote& n) { return n.row < 0 && n.line == cur_line; })) return;  // (a problem's message has the line already)
    const GitBlame::Commit& c = d.blame->commits[d.blame->lines[cur_line]];
    Font& font = frame_.font();
    const u64 key = (d.id * 1000003 + d.blame_gen) * 1000003 + cur_line + (static_cast<u64>(font.generation()) << 48);
    if (key != g.note_key) {
        g.note_key = key;
        std::string text = c.time ? c.author + ", " + ago_text(static_cast<i64>(std::time(nullptr)) - c.time) + " \xC2\xB7 " + c.summary : c.author;
        text = fit_text(text, 120);
        g.blame_said = text;
        TextBox box;
        box.resize(width_of(text), 1);
        put(box, font, 0, 0, text, ink::kMuted);  // (upright: the font's italic may be a script)
        g.note_cells = std::move(box.cells);
    }
    const u64 start = d.ed.buf.line_start(cur_line);
    g.blame_note = {cur_line, d.ed.col_between(start, d.ed.line_end(cur_line)) + 4, g.note_cells.data(), static_cast<u32>(g.note_cells.size())};
    g.note_add(grid, g.blame_note, g.blame_said);
}

// ---------------------------------------------------------------- the Git tab

// Git's work on a worker of cpp_job's begun (more) or heard of.
void GitFeature::busy(bool more) {
    if (more) ++jobs_;
    else --jobs_;
}

std::string GitFeature::searched() const { return ui_->m().log_find; }
std::string GitFeature::upstream() const { return ui_->m().status.upstream; }

// ---------------------------------------------------------------- the Git tab's own (gitpanel.hpp)

void GitFeature::follow() { ui_->panel.git_follow(); }
void GitFeature::action(u32 what, const std::string& arg) { ui_->panel.git_do(what, arg); }
void GitFeature::command(std::string_view name, const std::string& arg) { ui_->panel.git_command(name, arg); }
void GitFeature::rows() { ui_->panel.git_rows(); }
void GitFeature::checked(bool staged, const std::string& not_done, std::function<void()> go) { ui_->panel.secrets_then(staged, not_done, std::move(go)); }
void GitFeature::panel_draw(TextBox& box, bool focused) { ui_->panel.git_panel_draw(box, focused); }
bool GitFeature::panel_key(const SDL_KeyboardEvent& k) { return ui_->panel.git_panel_key(k); }
bool GitFeature::panel_text(std::string_view text) { return ui_->panel.git_panel_text(text); }
void GitFeature::panel_click(int row, int col, const SDL_MouseButtonEvent& b) { ui_->panel.git_panel_click(row, col, b); }
void GitFeature::panel_wheel(float dy) { ui_->panel.git_panel_wheel(dy); }
void GitFeature::message_changed() { ui_->panel.git_message_changed(); }
// History as the Git tab draws it: each commit's lanes, what points at it
// and its subject, a line each (for the tests).
std::string GitFeature::graph_dump() { return ui_->panel.git_graph_dump(); }
std::string GitFeature::field_dump() { return ui_->panel.git_field_dump(); }
std::string GitFeature::note_dump() { return ui_->panel.git_note_dump(); }

// "Bisect run…": a task of the folder's (run from its folder, as the Build
// tab runs it) or a command typed; then what decides: its exit status, as
// git bisect run takes it (0 good, 125 skipped, else bad), or the benchmark
// results it writes, compared with a run kept beside the project (a commit
// bad where any benchmark is slower beyond the noise; a run that fails, or
// writes none, skipped).
void GitFeature::bisect_pick() {
    const GitStatus& st = ui_->m().status;
    if (!st.repo || !st.bisect.on) return;
    std::vector<std::string> lines, rows;
    const std::string folder = workspace_.open_folder() ? *workspace_.open_folder() : workspace_.default_workdir();
    // (From the top of the repository, where git bisect run runs: the folder's place in it.)
    std::string from = folder.starts_with(st.root + "/") ? folder.substr(st.root.size() + 1) : std::string();
    for (const BuildTask& t : build_.build_tasks()) {
        if (t.config || t.cmd.empty() || !t.action.empty() || t.keys || !t.choices.empty() || t.foreign) continue;
        std::string dir = from;
        if (!t.cwd.empty()) dir += (dir.empty() ? "" : "/") + t.cwd;
        std::string line = dir.empty() ? std::string() : "cd " + sh_word(dir) + " && ";
        if (!t.setup.empty()) line += t.setup + " && ";
        lines.push_back(line + build_.with_build_vars(t.cmd));
        rows.push_back(t.name + "  \xC2\xB7 " + t.cmd);
    }
    rows.push_back("A command\xE2\x80\xA6");
    auto decide = [this, from](std::string line) {
        status_.choose("Bisect run: what decides", {"Its exit status (0 good, 125 skip, any other bad)", "Its benchmark results, against a run kept\xE2\x80\xA6"},
                     [this, from, line](int i) {
            if (i == 0) return ui_->panel.git_command("bisectrun", line);
            if (i != 1) return;
            const std::string root = ui_->m().status.root;
            if (is_remote(root)) return status_.notify("Benchmark results decide a bisect only of a repository on this machine", 1);
            const std::string dir = project_state(workspace_.open_folder() ? *workspace_.open_folder() : workspace_.default_workdir(), "bench");
            std::vector<std::string> kept;
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir && (e.name.ends_with(".json") || e.name.ends_with(".jsonl"))) kept.push_back(dir + "/" + e.name);
            std::ranges::sort(kept, std::greater<>());
            std::vector<std::string> names;
            for (const std::string& k : kept) names.push_back(k.substr(k.rfind('/') + 1));
            names.push_back("A file\xE2\x80\xA6");
            auto results = [this, from, line](std::string base) {
                status_.ask("The benchmark results it writes (a file, from the folder)", {}, [this, from, line, base](const std::string& typed) {
                    if (typed.empty()) return;
                    const std::string file = typed[0] == '/' || from.empty() ? typed : from + "/" + typed;
                    ui_->panel.git_command("bisectrun", sh_word(program_path()) + " --bisect-bench " + sh_word(base) + " " + sh_word(file) + " sh -c " + sh_word(line));
                });
            };
            status_.choose("The base: a run kept", std::move(names), [this, kept, results](int k) {
                if (k < 0) return;
                if (static_cast<size_t>(k) < kept.size()) return results(kept[static_cast<size_t>(k)]);
                status_.ask("The base (a file of benchmark results)", {}, [this, results](const std::string& typed) {
                    if (typed.empty()) return;
                    results(typed[0] == '/' ? typed : (workspace_.open_folder() ? *workspace_.open_folder() : workspace_.default_workdir()) + "/" + typed);
                });
            });
        });
    };
    status_.choose("Bisect run with", std::move(rows), [this, lines, decide](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) < lines.size()) return decide(lines[static_cast<size_t>(i)]);
        status_.ask("The command (run by sh at the top of the repository)", {}, [decide](const std::string& typed) {
            if (!typed.empty()) decide(typed);
        });
    });
}

// What git has told the editor, on one line (for the tests).
std::string GitFeature::dump() {
    const Ui& g = *ui_;
    if (!g.m().status.repo) return g.m().status.missing.empty() ? "no repository" : "no repository: " + g.m().status.missing;
    std::string out = g.m().status.branch.empty() ? "(no branch)" : g.m().status.branch;
    if (g.m().status.ahead) out += " +" + std::to_string(g.m().status.ahead);
    if (g.m().status.behind) out += " -" + std::to_string(g.m().status.behind);
    if (g.m().status.merging) out += " merging";
    if (g.m().status.rebasing) out += " rebasing";
    if (g.m().status.picking) out += " cherry-picking";
    if (g.m().status.reverting) out += " reverting";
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
    if (g.m().status.kind == VcsKind::kJj) {  // the change worked on, and what can be taken back
        const GitStatus::Change& c = g.m().status.change;
        out += " | change \"" + c.description.substr(0, c.description.find('\n')) + "\"";
        if (c.empty) out += " empty";
        if (c.conflict) out += " conflict";
        if (!c.undo.empty()) out += " | undo " + c.undo;
        if (!c.redo.empty()) out += " | redo " + c.redo;
    }
    out += std::string(" | ") + (g.m().status.kind == VcsKind::kJj ? "bookmarks" : "branches");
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
    if (!g.m().log_find.empty()) out += " found \"" + g.m().log_find + "\"" + (g.m().log_more ? " and more" : "");
    if (!g.m().log.empty()) out += " \"" + g.m().log[0].subject + "\"";
    const Doc& d = *docs_.front_doc();
    u64 cur_line = 0;
    bool selected = false;
    frame_.front_laid_out(&cur_line, &selected);
    if (!d.blame_at.empty()) {  // a blame tab: whose version, and the cursor's line's blame
        out += " | blame tab " + vcs_short(d.blame_at) + ":" + d.blame_rel;
        if (d.blame && d.blame_rev == d.ed.revision() && cur_line < d.blame->lines.size()) {
            const GitBlame::Commit& c = d.blame->commits[d.blame->lines[cur_line]];
            out += " | blame " + c.author + ": " + c.summary;
        }
    }
    if (!d.ed.path.empty()) {
        out += " | lines";
        for (const GitHunk& h : d.hunks)
            out += " " + std::to_string(h.line + 1) + (h.kind == GitHunk::kAdded ? "+" : h.kind == GitHunk::kModified ? "~" : "-") + (h.count > 1 ? std::to_string(h.count) : "") +
                   (h.staged ? "s" : "");
        if (blame_shown(d) && d.blame && cur_line < d.blame->lines.size()) {  // (what shows: the note and the column)
            const GitBlame::Commit& c = d.blame->commits[d.blame->lines[cur_line]];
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
std::string GitFeature::view_dump() {
    const Doc& d = *docs_.front_doc();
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
