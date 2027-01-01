#pragma once
// Finding in the file in front and Search in files (appfindfile.cpp): the
// box's in-file search (its matches chosen, counted and lit, a terminal's
// lines searched in place of a file's text) and replacing there; Search in
// files' files (globs, scope, vendored code) and replacing in them; the
// toggles; F4's hits and Cmd+G's; a results tab's hits. A feature of its own,
// through the parts of AppCore it takes. (The box itself, its keys, rows and
// drawing, is App's: appfind.cpp; its state is FindBox, findbox.hpp.)
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "gitaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "refactoraccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"

namespace blit {

class Buffer;
struct FindBox;
struct FindScope;
struct RegexMatch;
struct ResultHit;
struct ResultReplace;
struct TermLit;
struct VimPattern;

class FindFeature {
public:
    FindFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, GitAccess& repo, TermAccess& terms, FrameAccess& frame,
                LayoutAccess& layout, InputAccess& input, SessionAccess& session, RefactorAccess& refactors, TaskRunner& tasks);
    FindFeature(const FindFeature&) = delete;
    FindFeature& operator=(const FindFeature&) = delete;

    // The box that finds in the file in front (kFindFile), with "Replace
    // with" under it if asked; Search in files with that field (Cmd+Shift+H);
    // Cmd+G's next (1) or previous (-1) match of the last, with the box
    // shut; what the box has typed, to light in the file in front.
    // [sel_lo, sel_hi): what is selected, for "only in the selection".
    void file_open(bool replace, const std::string& typed, u64 sel_lo = 0, u64 sel_hi = 0);
    void replace_in_files();
    void replace_shown_first();
    void file_step(int by);
    const VimPattern* highlight();

    // A toggle (App::kToggle*) on or off, in the box or said; Search in
    // files' scope (App::kScope*, a folder's path), the next one, and the
    // In files field (Option+G).
    void toggle(int which);
    void scope(int scope, const std::string& folder = {});
    void scope_next();
    void globs();

    // F4: the next (1) or previous (-1) hit of the last search in files;
    // Search in files' hits on show, else the last, for a results tab.
    void step(int by);
    bool results(std::vector<ResultHit>* out, std::string* what, ResultReplace* replace);

    // Where the matches in a file start, while the box finds in it; a
    // terminal's: a key for what is found on it (0: nothing) and the
    // matches on its rows, in columns.
    const std::vector<u64>* file_matches(u64 doc);
    u64 term_key(u64 doc);
    void term_lit(u64 doc, u64 top, u32 rows, u32 cols, bool alt, std::vector<TermLit>* out);

    // What the box asks as it is typed in and keys are pressed: the file's
    // search read again and its first match chosen; the next match from
    // `from` (or at it), or the one before; the matches counted; one
    // replaced, or all; where a step goes on from; a terminal's lines
    // taken again (moving `from` with them), or let go of; replacing in
    // files asked about, then done; the files Search in files looks in.
    void file_query();
    bool file_go(u64 from, bool forward, bool at_from);
    void file_count();
    void file_replace(bool all);
    u64 from_of();
    void term_take(u64* from);
    void term_let_go();
    void files_ask();
    bool files_ready(u64* hits);
    void files_replace();
    // Quitting while files are being replaced in waits for that (true), then
    // goes on; asked for again, it does not wait.
    bool hold_quit();
    void files_preview();  // every hit replaced, each shown first in a tab, to be ticked or not
    FindScope scope_of();

private:
    FindBox& box();
    Doc& front();
    void say(const std::string& text);
    bool file_go_part(u64 from, bool forward, bool at_from, RegexMatch* out);  // file_go's, in the selection
    void file_select(const RegexMatch& m);
    const Buffer& text_of();  // what is searched: the file's text, or the terminal's lines
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    GitAccess& repo_;
    TermAccess& terms_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    SessionAccess& session_;
    RefactorAccess& refactors_;
    TaskRunner& tasks_;
    // Replacing in files, on a worker: none begun while one is at work;
    // quitting waits for it.
    struct Replacing;
    bool replacing_free();
    void replacing_said(size_t done, size_t of, const char* what);
    void replacing_over();
    void files_replaced(const std::shared_ptr<Replacing>& w);
    bool replacing_ = false, quit_held_ = false;
    std::string replacing_at_;  // how far it is
    void replacing_begun();
};

}  // namespace blit
