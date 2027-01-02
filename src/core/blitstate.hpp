#pragma once
// blit's own databases (statedb.hpp). Its own, state.db in its state
// folder: each file's undo history kept between sessions (appundo.cpp) and
// the changes to many files kept for undoing and redoing them
// (appfiletx.cpp), how often commands are run and the answers given to
// questions (appcmduse.cpp), the bookmarks (appbookmarks.cpp), the notes hidden
// (appnoteshere.cpp), the files written out of notes (appliterate.cpp), how
// each test went last (apptest.cpp), wave, table and trace tabs as they were
// left (keptviews.hpp). Each project's, state.db beside the project's other
// state (project_state): the runs kept for "Where did this file come
// from?" (appprov.cpp), and the Recent Runs feed with the numbers kept at
// each commit (runfeed.hpp; those of a project on another machine too). Their schemas (migrations, each moving in what was
// kept in files before it), their caps, and each opened once and shared.
#include <memory>
#include <string>

#include "statedb.hpp"

namespace blit {

// blit's own: undo (each file's history, 64 MB in all), file_tx (changes
// to files, the last 200 and 64 MB), command_use (how often each command is
// run, 2,000 commands) and ask_history (answers given to questions, the last
// 2,000 and 1 MB), test_results (how each project's tests went last, the
// last 100,000 and 32 MB: testresults.hpp), 192 MB for the whole file; bookmarks (bookmarks.hpp) and
// notes_hidden (noteshere.hpp), all of them; literate (literate.hpp: files
// written out of notes, the last 5,000 and 32 MB) and note_ran (runs of
// notes' cells that gave nothing, the last 20,000); tab_views (tabs as they
// were left, the last 5,000 and 64 MB: keptviews.hpp). The undo
// files kept before in `old_undo_dir` (one a file, named by a hash of its
// path) are moved in, and their folder taken away; so is `old_commands`, the
// file that had the commands run lately.
StateSchema blit_state_schema(const std::string& old_undo_dir, const std::string& old_commands = {});
// A project's: runs (the last 1,000), runs.jsonl's lines moved in from
// `old_runs` (then taken away); feed (the Recent Runs feed, the last 2,000
// and 32 MB of their output, and those pinned) with run_files (the files
// runs made, runresults.hpp's: they are in a folder beside it), and telemetry (the numbers kept at each
// commit, the last 50,000 and 16 MB of their runs), runfeed.hpp's; compile_times (each file's
// compile time at each commit, the last 200,000), compiletimes.hpp's;
// fpga_runs (each FPGA build's numbers and modules, the last 1,000 and
// 32 MB), fpgahistory.hpp's; chosen (the configuration in use of each of the
// project's files of them), namedconfigs.hpp's.
StateSchema project_state_schema(const std::string& old_runs);

// Where blit's own is (empty: none is kept, as in a run with no window),
// set once as blit starts; `old_undo_dir` and `old_commands` where those were kept.
// BLIT_STATE_DB, when set, names the file for any run (the tests).
void blit_state_use(const std::string& path, const std::string& old_undo_dir, const std::string& old_commands = {});
// blit's own, opened on first use (null: none kept, or it cannot be
// opened: blit_state_note says why), for any thread.
StateDb* blit_state();
// What opening it had to say, once (moved aside, could not be opened): "" for nothing.
std::string blit_state_note();

// A project's, here (null: on another machine, or it cannot be opened),
// opened on first use and kept.
std::shared_ptr<StateDb> project_state_db(const std::string& root);
// The same wherever the project is: one on another machine has its own here
// too, named for its path with the machine (project_state_here), but for a
// throwaway container, of which nothing is kept (null). For what
// this blit saw itself, the runs and their numbers (runfeed.hpp).
std::shared_ptr<StateDb> project_runs_db(const std::string& root);

}  // namespace blit
