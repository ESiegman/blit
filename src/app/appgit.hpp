#pragma once
// Git in the editor: the Git tab of the side panel (gitpanel.hpp draws it and
// runs its actions), the marks in the line numbers for lines changed since the
// last commit and what a click on one offers, blame, diff tabs whose hunks and
// lines can be staged, an interactive rebase's to-do and the merge tool
// (appgit.cpp): a feature of its own, through the parts of AppCore it takes.
// (git itself, git.hpp, is App's: the documents' changed lines are asked of
// it.)
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "forgeaccess.hpp"
#include "frame.hpp"
#include "frameaccess.hpp"
#include "gitaccess.hpp"
#include "gitrun.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class Git;
class RevisionChooser;
struct RevisionAsk;
struct GitResult;
struct GitCode;
struct GitDiff;
struct GitMerge;
struct GitCodeRun;
struct TextBox;

class GitFeature {
public:
    GitFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, GitAccess& repo,
               ForgeAccess& forge, LspAccess& code, PerfAccess& perf, FrameAccess& frame, LayoutAccess& layout, InputAccess& input,
               SessionAccess& session, ViewAccess& views);
    ~GitFeature();
    GitFeature(const GitFeature&) = delete;
    GitFeature& operator=(const GitFeature&) = delete;

    // What git has finished, taken in (Wake::kGit); once a frame for each
    // tab on show, its changed lines and blame asked for when they are not
    // the text's; how long the idle loop may sleep before tick() has
    // something to do, and that; whether a blame is due, a tab's code is
    // being coloured, a commit waits to be looked at for secrets (or git's
    // work on a worker is not done); a count that goes up whenever what the
    // Git tab shows may have changed; git's work on a worker counted.
    void sync();
    void want(Doc& d);
    int wait_ms() const;
    void tick();
    bool due() const { return due_ns_ != 0; }
    bool colouring_idle() const;
    bool scanning() const;
    u64 gen() const { return gen_; }
    void busy(bool more);

    // The repository worked in: its top, origin's URL, the folder git looks
    // at ("": none); what the status bar says of it; what git last said of
    // it, the commits, branches and stashes the Git tab lists (null: none,
    // or git is off); what History is searched for; the branch the one
    // checked out follows; the kind of server origin is on (git.forge and
    // git.forges, else as its URL says: forge_of).
    std::string root() const;
    std::string origin() const;
    std::string folder() const;
    GitSummary summary() const;
    // What the repository's version control is asked in, Git or Jujutsu
    // (vcs.hpp): a commit shown, a file at one.
    const Vcs& vcs() const;
    const GitStatus* status_known() const;
    const std::vector<GitCommit>* log_known() const;
    const std::vector<GitBranch>* branches_known() const;
    const std::vector<GitStash>* stashes_known() const;
    std::string searched() const;
    std::string upstream() const;
    std::string forge() const;
    // A command that changes the repository, as the Git tab runs one; one
    // whose output is for code (then: with it, once it has come), or several
    // one after another (GitAccess::git_steps); a change of
    // branch asked for here lately (not in a terminal), marked and taken.
    void act(std::vector<std::string> args, const std::string& label, std::string input = {});
    void ask(std::vector<std::string> args, const std::string& label, std::function<void(bool ok, std::string text)> then);
    void steps(GitSteps fn, const std::string& label, bool changes, std::function<void(bool ok, std::string text)> then);
    void switch_mark();
    bool switched_here();

    // The Git tab's own (gitpanel.hpp): git following the file in front, an
    // action by its number or its name ("stage", "push"), its rows made,
    // drawn, its keys, typing, clicks and the wheel, the commit message
    // changed.
    void follow();
    void action(u32 action, const std::string& arg = {});
    void command(std::string_view name, const std::string& arg);
    void checked(bool staged, const std::string& not_done, std::function<void()> go);  // (GitAccess::git_checked)
    void rows();
    void panel_draw(TextBox& box, bool focused);
    bool panel_key(const SDL_KeyboardEvent& k);
    bool panel_text(std::string_view text);
    void panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    void panel_wheel(float dy);
    void message_changed();

    // Tabs of what git says: a command's text (a commit, a stash); a diff,
    // in one column or two (`kind` and `path` as the Git tab's views have
    // them, gitpanel.hpp; goto_line: the cursor to the hunk with that line
    // of the file), one already open shown and read again; the one in front
    // in two columns or back in one; what is chosen at the cursor staged or
    // unstaged (in a diff tab its lines or hunk, in a file the change there).
    void open_text(std::vector<std::string> args, const std::string& title);
    void open_view(std::vector<std::string> args, const std::string& title, u8 kind, const std::string& path, u32 goto_line = 0);
    void view_toggle();
    void stage_here(bool stage);
    // The hunk at the cursor (a diff tab's; in a file, its change's there,
    // in the diff opened for it) in a tab of its own, to be edited; what is
    // there staged (Cmd+S, :w); and a patch file about to be saved, its
    // headings made to count its lines (appgithunk.cpp).
    void hunk_edit();
    void hunk_save();
    void patch_saving(Doc& d);
    // Keys: a change's old text's box and what a change's mark offers (first,
    // before anything else has them); a merge's, a rebase's, a blame tab's and
    // a diff tab's (the tab in front's, where the text has the keyboard). A
    // click beside the line numbers on a change's mark (or what it offers).
    // Each frame: the blame of the cursor's line after its end, a diff tab's
    // hunk's keys, and those boxes.
    bool boxes_key(const SDL_KeyboardEvent& k);
    bool view_key(const SDL_KeyboardEvent& k);
    bool gutter_click(const SDL_MouseButtonEvent& b);
    bool offer_row(int row, double* px, double* py) const;  // (for the tests: where a row of what it offers is, false when nothing is)
    void note(FrameDesc& fd);
    // A file's changes since the last commit: the cursor to the next (n > 0)
    // or one before (n < 0), a change's old text in a box under it, and a
    // change put back as it was committed.
    void change_go(i64 n);
    void before_show();
    void revert_here();
    // An interactive rebase's tab onto `base`, and the rebase started with
    // its to-do (Cmd+S, :w); a conflicted file's merge tab, the conflict at
    // the cursor taken (or, all_simple, each side's changes in every simple
    // one), and blit --merge's three files merged into a fourth in one (its
    // number; 0: a file could not be read).
    void rebase_open(const std::string& base);
    void rebase_start();
    void merge_open(const std::string& full);
    void merge_take(u8 take, bool all_simple);
    void merge_take_all(u8 take);
    // The common ancestor's column in the merge tabs, shown or not (until
    // it is asked for: where there is room for four).
    void merge_base_toggle();
    u64 merge_files(const std::string& local, const std::string& remote, const std::string& base, const std::string& merged);
    // The file's (or, lines, the lines chosen's) history; lines first..last
    // (from 0) of a file's, as git log -L has it; a web link to the lines
    // chosen on the clipboard; the file compared with a revision picked; the
    // branches listed, then the git command on the one chosen; Jujutsu's
    // changes likewise (those that may be rewritten alone, or all); the project
    // (or, branch, the branch since it left another) compared with one
    // picked, or with `rev`.
    void history(bool lines);
    void history_of(const Doc& d, u64 first, u64 last);
    void permalink();
    void compare_pick();
    // A revision's files browsed in the Files tab, nothing checked out: one
    // picked, or `rev`.
    void browse_pick();
    void browse(const std::string& rev);
    void branch_pick(const std::string& prompt, std::string_view action);
    void change_pick(const std::string& prompt, std::string_view action, bool mutable_only);
    void project_pick(bool branch);
    void project_diff(const std::string& rev, bool branch);
    // Blame: the commit that last changed the cursor's line, shown; the file
    // as that commit's parent had it, blamed, in a tab; a file as a commit
    // had it, in a tab (blame false: read only, with no blame column).
    void blame_commit();
    void blame_back();
    void blame_open(const std::string& rev, const std::string& rel, u32 line, bool blame = true);
    // A commit, a branch or a tag asked for (GitAccess::git_choose); what a
    // bisect starts with, a bad commit and then a good one; a commit to copy.
    void choose_revision(RevisionAsk ask);
    void bisect_start_pick();
    void cherry_pick_pick();
    // What git bisect run runs: a task of the folder's or a command typed,
    // decided by its exit status or by the benchmark results it writes
    // compared with a run kept (blit --bisect-bench).
    void bisect_pick();

    // (Tests.) What git has told the editor, on one line; the diff tab in
    // front; History's lanes; the commit message; the Git tab's note; a
    // change's old text's box; the rebase and the merge tab in front.
    std::string dump();
    std::string view_dump();
    std::string graph_dump();
    std::string field_dump();
    std::string note_dump();
    std::string before_dump();
    std::string rebase_dump();
    std::string merge_dump();
    std::string line_note_dump();

private:
    static constexpr std::string_view kHunkLabel = "Stage the edited hunk";
    // A hunk's tab opened, its colours made again for its text as it is,
    // and what git said of it.
    void hunk_open(std::shared_ptr<const std::string> source, std::shared_ptr<const GitDiff> diff, size_t hunk, bool staged, const std::string& name);
    void hunk_colour(Doc& d);
    void hunk_sent(bool ok, const std::string& text);

    struct Ui;
    // A line of a rebase tab's to-do, read: its action, the commit (an index
    // of the tab's; none for an exec or a break, kept as it is written), and
    // a reworded commit's new subject.
    struct RebaseLine {
        std::string action;
        size_t item = ~size_t{0};
        std::string reword, verbatim;
    };
    // A picture's diff tab: its two versions' files and names, and how many
    // of them git show is still to give.
    struct PicDiff {
        std::string a, b, name_a, name_b, why;  // (a or b empty: git could not give it, and why)
        int waiting = 0, got = 0;
    };

    const Config& cfg() const { return workspace_.config(); }
    bool blame_shown(const Doc& d) const;
    // A picture's diff (a changed PNG, an EXR): its two versions compared in
    // the inspector (inspect.hpp) rather than as text: the one at the commit
    // (or in the index) got with git show into blit's cache, against the file
    // (or the index's). False where it is not a picture's diff.
    bool picture_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& rel);
    void view_ask(Doc& d, bool again);
    void view_set(Pane* p, Doc& d, GitResult& r);
    void view_want(Doc& d);
    void view_note(FrameDesc& fd);
    bool view_goto_file(Doc& d);  // Enter in a diff tab of more than one file: the file at the line the cursor is on
    std::string commit_at(const Doc& d);
    // A diff or a merge tab's code given its syntax colours, worked out on a
    // thread of their own and taken once its text is still the same (in one
    // column every line of code: the sign and the gutter say what changed;
    // elsewhere the code that did not change).
    void colour_code(Doc& d, std::vector<GitCode> codes, std::vector<GitCodeRun> runs, bool all, const std::string& path);
    void colours_take();
    void offer_layout(FrameDesc& fd);
    void before_layout(FrameDesc& fd);
    bool rebase_parse(const Doc& d, std::vector<RebaseLine>* out, std::string* why) const;
    void rebase_lay(Doc& d);
    void rebase_colour(Doc& d);
    bool rebase_key(const SDL_KeyboardEvent& k);
    void merge_lay(Doc& d, i64 chunk);
    bool merge_key(const SDL_KeyboardEvent& k);
    void merge_save();
    u64 merge_alone(const std::string& full, std::shared_ptr<GitMerge> m, const std::string& then, std::string disk = {}, bool afresh = false);
    void offer_take();
    void compare(const std::string& rev, const std::string& rel);
    void blame_then(Doc& d);

    BufferAccess& docs_;

    PanelHost& panels_;

    TaskRunner& tasks_;

    Status& status_;

    Workspace& workspace_;

    BuildAccess& build_;

    GitAccess& repo_;

    ForgeAccess& forge_;

    LspAccess& code_;

    PerfAccess& perf_;

    FrameAccess& frame_;

    LayoutAccess& layout_;

    InputAccess& input_;

    SessionAccess& session_;

    ViewAccess& views_;
    Git& git_;
    u64 gen_ = 1;      // counts up whenever what the Git tab shows may have changed
    u64 due_ns_ = 0;   // when to look again whether a blame is wanted (0: no need)
    u32 jobs_ = 0;     // (git's work on workers not yet heard: a hook looked for, files staged again)
    std::map<u64, std::function<void(bool, std::string)>> asks_;  // (ask's, by the number they were asked with)
    u64 asked_ = 0;
    int merge_base_ = -1;  // the merge tabs' common ancestor: shown (1), not (0), or where there is room (-1)
    u64 hunk_sent_ = 0;    // the hunk's tab whose patch git has now
    std::map<u64, PicDiff> pic_diffs_;  // (a picture's diff tab, by its document: what git show is still to give it)
    std::unique_ptr<RevisionChooser> chooser_;
    std::shared_ptr<Ui> ui_;  // (last: the Git tab, which holds gen_ and git_; its colouring threads joined as it goes)
};

}  // namespace blit
