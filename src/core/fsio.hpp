#pragma once
// Files and folders, here or on another machine (ssh://host/path, through
// blit's agent): what the build systems are found from and new projects
// are written with.
#include <cstring>
#include <functional>
#include <initializer_list>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// errno's words, as std::strerror gives them, but safe on any thread
// (strerror's buffer is shared: strerror_r, in whichever of its two forms
// the C library has).
namespace detail {
inline const char* strerror_words(int r, const char* buf) { return r == 0 ? buf : "unknown error"; }
inline const char* strerror_words(const char* r, const char*) { return r; }
}  // namespace detail
inline std::string errno_text(int e) {
    char buf[256] = "";
#if defined(_WIN32)
    return strerror_s(buf, sizeof buf, e) == 0 ? buf : "unknown error";
#else
    return detail::strerror_words(::strerror_r(e, buf, sizeof buf), buf);
#endif
}

struct FsEntry {
    std::string name;
    bool dir = false;
};

// A path's folder (another machine's: its folder there), and a path made
// whole: from the current directory, without its "." and ".." (another
// machine's keeps its "..", whose links only it knows).
std::string parent_of(const std::string& path);
// A path as the machine it is on has it, for a command run there.
std::string path_there(const std::string& path);
// A path as the folder it is in has it, its slash kept ("/src/a.c" of
// "/home/me/p/src/a.c" in "/home/me/p"), to look for a folder's name in what
// a project has and not in where the project is; one not in it, as it is.
std::string_view path_inside(std::string_view path, std::string_view folder);
std::string full_path(const std::string& path);
// A path with no "./", "../" or "//" in it, so that one file has one name,
// however it was typed. (Where a link to a folder makes "link/.." another
// folder than the text says, that folder's own path.)
std::string plain_path(const std::string& path);
// Whether two paths name one file: the same path, or (here) one file on
// disk under two names (a link, letters of another case where that is one).
bool is_same_file(const std::string& a, const std::string& b);
// The folder's entries, sorted by name (none if it cannot be read, and *why
// then says so). A link to nothing here is one of them, unless only what can
// be opened is wanted (kWorking: a plugin folder's link to a folder since
// removed must not stop blit).
enum class FsLinks : u8 { kAll, kWorking };
std::vector<FsEntry> fs_list(const std::string& dir, FsLinks links = FsLinks::kAll, std::string* why = nullptr);
// The files of a folder here not written to for `seconds` taken away (its
// folders, and what is in them, left).
void fs_drop_old(const std::string& dir, i64 seconds);
// 0: nothing there (a link to nothing too), 1: a file, 2: a folder. *why is
// set where it could not be asked, and left as it is when nothing is there.
int fs_kind(const std::string& path, std::string* why = nullptr);
// Whether it is known that nothing is there (false too where it cannot be
// told: another machine that does not answer, a folder not to be looked in).
bool fs_missing(const std::string& path);
// Whether two names in one folder that differ in case are one file there (a
// disk that does not tell them apart): `from` is what the folder lists, and
// `to` is not in its list, though something answers to it.
bool fs_same_but_case(const std::string& from, const std::string& to);
// The files under a folder here whose names end with one of `ends`, as far
// as `depth` folders in (hidden ones and node_modules left out), at most
// `most` of them, in order of their paths. On another machine they are
// found by one command there: still not for the UI's thread.
std::vector<std::string> files_under(const std::string& dir, std::initializer_list<std::string_view> ends, int depth, size_t most);
// What a build made: the files under a folder whose names end with one of
// `ends`, the newest first, at most `most`. Hidden folders are looked in
// too (PlatformIO's .pio, Swift's .build), but for a repository's own, a
// tool's cache and blit's. The newest ELF or map is always asked for here.
std::vector<std::string> built_under(const std::string& dir, const std::vector<std::string>& ends, int depth, size_t most = 1);
// files_under, for a search through what is in them: on another machine only
// those with a line that `regex` (grep -E's) matches, looked through there
// by the same command; here all of them, for the caller to read.
std::vector<std::string> files_under_with(const std::string& dir, std::initializer_list<std::string_view> ends, int depth, size_t most, const std::string& regex);
// The file's text (at most `most` bytes); false if it cannot be read.
// (Not [[nodiscard]], unlike the writes: a file that may not be there is
// read as empty text, which is often the answer wanted.)
bool fs_read(const std::string& path, std::string* text, u64 most = 4u << 20);
// A whole file, as large as `most` bytes (a picture, a PDF), here or on
// another machine, whose connection is waited for a while (it may be coming
// up; not past `stop`, so that quitting does not wait), and a large one
// comes in parts (Remote::fetch), shown on the bottom row, where a click
// stops it. False, and why, if it cannot be read, is larger, or was stopped.
// (modified: another machine's file's change time, as that machine has it.)
[[nodiscard]] bool fs_read_whole(const std::string& path, std::string* bytes, std::string* why, u64 most, std::stop_token stop, i64* modified = nullptr);
// A part of a file, from `offset`, `length` bytes long (~0: to its end; no
// more than `most`, or it fails as too big), here or on another machine
// (whose connection is waited for as fs_read_whole's is). A worker's call:
// there, it comes in parts of about 1 MB (Remote::fetch), what else the
// connection carries going between them, one larger than a few MB shown on
// the bottom row, where a click stops it; progress(done, total) is told on
// this thread as the parts come. It stops between parts once `stop` is
// asked for. False, and why, if it cannot be read, is too big, or was stopped.
[[nodiscard]] bool fs_read_range(const std::string& path, u64 offset, u64 length, u64 most, std::string* bytes, std::string* why, std::stop_token stop,
                   const std::function<void(u64 done, u64 total)>& progress = {}, i64* modified = nullptr);
// The end of a file, no more than `most` bytes of it, as fs_read_range reads
// a part (a worker's call); *left_out, the bytes before what was read.
[[nodiscard]] bool fs_read_tail(const std::string& path, u64 most, std::string* bytes, std::string* why, std::stop_token stop, u64* left_out);
// Another machine's dump read there by blit's agent (Remote::wave_read:
// VCD, FST or an ILA capture's CSV, under `most` bytes of memory there),
// and its lanes fetched here as a file is (in parts, on the bottom row), up
// to fetch_most bytes of them: wavewire.hpp's bytes. 0 read; 1 the agent
// there is too old to (fetch the dump itself); 2, and why, it could not
// be; 3 its lanes are more than fetch_most.
int fs_remote_wave(const std::string& path, u64 most, u64 fetch_most, std::string* bytes, std::string* why, std::stop_token stop);
// A file's change time on another machine (a worker's call: it waits for
// the answer, though not for a connection); 0 if it is not there, or there
// is no connection now.
i64 fs_remote_stamp(const std::string& path);
// A file's (or folder's) change time on this machine, in nanoseconds: what
// says that it is another file now. 0 when it is not there, and for another
// machine's, so it never waits. (Of a stat already made: mtime_ns, vfs.hpp.)
i64 file_stamp(const std::string& path);
// Either of the two: a worker's call.
i64 fs_stamp(const std::string& path);
// A file written whole: on this machine beside itself and then put in its
// place (safewrite.hpp: a read-only file refused unless flags has
// SafeWrite::kForce); on another, through its agent, which does the same.
[[nodiscard]] bool fs_write(const std::string& path, std::string_view text, std::string* err, unsigned flags = 0);
// A file copied, here or to or from another machine, a part of a few MB at
// a time (a dump or a core of gigabytes is never held here whole), written
// beside the file named and put in its place once all of it is there. One
// larger than a few MB is shown on the bottom row as it goes, where a click
// stops it, as `stop` does. False, and why, if it could not be (the file
// named is then as it was, but for one that safewrite.hpp has to write
// where it is: a hard link, say; a read-only file is refused). A worker's
// call.
[[nodiscard]] bool fs_copy(const std::string& from, const std::string& to, std::string* why, std::stop_token stop);
// The folder and those above it that are not there yet.
// A file removed, wherever it is (one that is not there: nothing).
void fs_forget(const std::string& path);
// The same of a file made for one tab to show (Doc::made_file), with the
// part of a picture that may be beside it (NAME-part.npy).
void fs_forget_made(const std::string& path);
[[nodiscard]] bool fs_mkdirs(const std::string& path, std::string* err);
// blit's cache folder, here ("" if there is none): the GPU's compiled
// pipelines, pictures fetched from the web and a notebook's pictures.
std::string cache_dir();
// A folder for temporary files, this run of blit's own: made the first time
// it is asked for, by a name nobody can know before and for this user alone
// (0700), as other users share the system's; gone as blit quits. What blit
// runs or reads again from a temporary folder goes in here (a script, a
// report). "" and why if none could be made. Any thread.
std::string private_tmp(std::string* why = nullptr);
// The same on the machine `root` is on (a path, another machine's with its
// prefix), as blit names it: there, the folder of blit's agent. "" and why
// when that machine is not connected.
std::string private_tmp_on(const std::string& root, std::string* why = nullptr);
// The same, another folder each time, which stays until it is removed: for
// what must outlive blit ("reduce": /tmp/blit-reduce-Xb3k9Q).
std::string private_tmp_new(std::string_view name, std::string* why);
// blit's own data (grammars, fetched helpers, sessions): $XDG_DATA_HOME/blit,
// else ~/.local/share/blit (a Mac's too, as blit has always kept it there).
std::string blit_data_dir();
// What blit keeps of its own state for a project: $XDG_STATE_HOME/blit (else
// ~/.local/state/blit); on a Mac ~/Library/Application Support/blit.
// BLIT_STATE_DIR overrides it (the tests).
std::string blit_state_dir();
// blit's cache, data and state folders (and `more`, its settings' folder)
// made if they are not there, and made the user's alone (0700): they keep
// copies of what the user works on, saved passwords' names, sessions.
void fs_private_roots(const std::string& more);
// Where blit keeps what it makes for the project at `root` (`what`: its
// "profiles", "sizes", "bench", "waves", "ila", "captures", "gpu-dumps"):
// not in the project, which blit does not write into uninvited, but in
// blit's state folder, under projects/<name>-<hash of the path>/what. A
// project whose .blit/<what> is there already keeps it (it was put there
// before, and is read where it is), as does every project when
// project.state_in_repo is on (set_state_in_repo), and a folder on another
// machine, where the programs that write it run.
std::string project_state(const std::string& root, std::string_view what);
// The same on this machine, wherever the project is (what blit keeps here of
// one on another machine: "fetched"); "" if there is no home folder.
std::string project_state_here(const std::string& root, std::string_view what);
void set_state_in_repo(bool on);
// The git folders of the working tree whose top is `top` (here, or on
// another machine): its own (HEAD, and the like), and the one its hooks,
// branches and settings are in. Both are top/.git but in a linked worktree
// or a submodule, where .git is a file that says where they are. False: no
// .git there.
bool git_dirs(const std::string& top, std::string* own, std::string* common);
// A command run by a login shell in `dir` (another machine's: run there by
// blit's agent), its output collected (its own alone: what the shell's own
// files print before it is left out); false if it could not run, failed,
// or took longer than `ms`. (For small questions: what is installed where.)
bool fs_run(const std::string& dir, const std::string& command, std::string* out, int ms = 10000);
// The same, stopped (killed, it and what it started) once `stop` is asked
// to: a long measurement on a worker (perf stat, energy) that Stop ends.
bool fs_run(const std::string& dir, const std::string& command, std::string* out, int ms, std::stop_token stop);
// The user's processes here (but this one), for a list to choose from:
// "name  pid  command" each with its pid, by name. False: ps could not be run.
bool user_processes(const std::string& dir, std::vector<std::pair<std::string, i64>>* out);

}  // namespace blit
