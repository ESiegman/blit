#pragma once
// Working on another machine's files, over ssh. A path there is written
// "ssh://host/path/on/it" (the host as ~/.ssh/config or ssh knows it), or,
// where a program reaches the machine rather than ssh (hops.hpp: a
// container, a pod, a batch job's node), "docker://NAME/path", and
// everywhere blit goes to the files themselves (opening, saving, listing a
// folder, the finder, git, a language server) it asks remote.hpp when the
// path is such a one. blit's agent (agent/blit-agent.cpp) does the work on
// that machine: it is started over ssh, copied there the first time.
// A commit's files ("git://") and what is inside a firmware image ("fw://")
// are asked for the same way, though no machine is: treehost.hpp.
//
// A connection is made the first time a host is asked for, on a thread of
// its own; until it is ready, what is asked of it from the main thread
// fails at once (and the main thread is told when it is ready, see
// Remote::set_notify), while a worker thread may wait for it. A call waits
// for its answer, so the main thread makes none: what it wants of another
// machine is asked on a worker thread (appremote.cpp, the tree's reader, git's
// worker), and only what does not wait for an answer (kill, resize) goes
// from the main thread.
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "hops.hpp"
#include "safewrite.hpp"

namespace blit {

struct FinderOptions;
struct FileIndex;
struct FindHit;
class TreeHost;

// "ssh://host/path": the host and the path on it ("/" at least).
// (BLIT_NO_REMOTE: a build for measuring what the checks cost, in which no path is one.)
#if defined(BLIT_NO_REMOTE)
inline bool is_remote(std::string_view) { return false; }
inline bool split_remote(std::string_view, std::string*, std::string*) { return false; }
#else
bool is_remote(std::string_view path);
bool split_remote(std::string_view path, std::string* host, std::string* there);
#endif
std::string remote_path(std::string_view host, std::string_view there);
// What a host's paths start with: "ssh://host", or a hop's "docker://NAME"
// (whose host is "docker:NAME"), "slurm://48211@login" ("slurm:48211@login").
std::string remote_prefix(std::string_view host);
// What a path starts with, as it is written, up to where its machine's own
// path begins, and that path: "ssh://lab" and "/work/a.c". One here: "", and
// the path as it is.
std::string remote_start(std::string_view path, std::string* there);
// What was typed into a box, from the last address in it on: "ssh://" or
// "docker://" typed after the folder the box starts in begins again there.
std::string_view remote_typed(std::string_view typed);
// A path that a project's settings name (.blit/run.json's program, elf,
// svd): one that is not whole is from the project's folder, and a whole one
// in a project on another machine is a path there.
std::string path_in(const std::string& root, const std::string& path);
// A path typed into a box: a whole one as it is (here, or "ssh://HOST/..."),
// else from the folder.
std::string typed_path(const std::string& root, const std::string& typed);
// A host as a path writes it ("bench:2222", "me@bench:2222", "[fe80::1]:22"):
// the host ssh is given, and the port ("" for ssh's own), ssh -p's.
void host_port(const std::string& written, std::string* host, std::string* port);

// POSIX cksum's checksum of the bytes (what the bootstrap checks a copied agent against).
u32 remote_cksum(std::string_view bytes);
// Whether a hidden answer to what ssh asks may be kept to answer it next
// time (remote.remember_passwords): a password's or a passphrase's, never a
// one-time code's (a verification code, Duo, an OTP, a token): sent again,
// it would fail, and count toward a lockout.
bool remote_prompt_keepable(std::string_view prompt);

class Remote;
// How long a worker thread waits for a machine's connection.
inline constexpr int kRemoteWaitMs = 30'000;
// The connection a remote path is on, and the path there. Null if the path
// is not remote, or if the connection is not ready after waiting no more
// than wait_ms for it (the main thread waits for nothing: what it asks of a
// host still connecting fails, and it is told when the host is ready);
// stop ends the wait sooner.
std::shared_ptr<Remote> remote_for(std::string_view path, std::string* there, int wait_ms = 0, std::stop_token stop = {});
// While one is there, nothing this thread asks of another machine is waited
// for past its time (now_ns; 0: as long as usual): the answer is then none,
// as from a machine that is gone. What a script asks on the main thread
// (blit.fs) is held to the script's own limit so.
class RemoteUntil {
public:
    explicit RemoteUntil(u64 until_ns);
    ~RemoteUntil();
    RemoteUntil(const RemoteUntil&) = delete;
    RemoteUntil& operator=(const RemoteUntil&) = delete;

private:
    u64 was_;
};
// What the machine `path` is on runs, as `uname -s -m` has it ("Linux
// x86_64", "Darwin arm64", "Windows x86_64"): "" for one not connected to
// (but a Windows machine known from before), and for a path here.
std::string remote_system(std::string_view path);
// Why there is no connection for that path ("connecting to host", or what failed).
std::string remote_error(std::string_view path);
// Whether the machine a path is on is not connected yet and may be soon:
// worth waiting for (it is connected to, if it was not being).
bool remote_coming(std::string_view path);

// A ping sent at `sent`, given until `dead` to be answered (now_ns's times),
// and not answered yet: whether the link has gone, and how long to wait
// before looking again (0: as long as with no ping on its way). Anything
// heard since it was sent says the link is there, busy: the answer is behind
// what else is coming, and the link has gone only once nothing more has come
// for as long. (bulk: something large is being sent, or was a moment ago:
// what is behind that is no sign either.)
struct PingLook {
    bool dead = false;
    int wait_ms = 0;
};
PingLook ping_look(u64 now, u64 sent, u64 dead, u64 heard, bool bulk);

// A question ssh asks while connecting (a password, a key's passphrase,
// whether to trust a host it has not seen), waiting for the person at blit.
// Or one a program asks (git, ssh, sudo -A, gpg-agent's pinentry), through
// the askpass blit gives what it starts: on another machine, its agent's
// (kAsk); here, blit itself (askpass_env).
struct RemoteAsk {
    u64 id = 0;
    std::string host, prompt;
    bool secret = true;  // typed hidden (all but a yes-or-no question, or a name)
    bool program = false;  // asked by a program, not by ssh connecting
    std::string who;       // (which: git, ssh, sudo, gpg-agent; "" if not known)
    bool keep = false;     // a key's passphrase, which may be kept in the keychain
};

// What a program blit runs here is given to ask in blit's box (git, and the
// ssh it runs): GIT_ASKPASS and SSH_ASKPASS, blit itself (remote_askpass),
// on a socket of this blit's. None where remote.askpass is off.
std::vector<std::string> askpass_env();

// blit run by ssh as its SSH_ASKPASS: hands the question to the blit that
// started that ssh (over the socket named in BLIT_ASKPASS_SOCKET) and prints
// the answer. main() calls it before anything else.
int remote_askpass(const char* socket, const char* prompt);
// This program's own path (what ssh is told to run to ask).
std::string program_path();

struct RemoteStat {
    int kind = 0;  // 0 nothing there, 1 a file, 2 a folder, 3 something else
    u64 size = 0;
    i64 modified_ns = 0;
    u32 mode = 0;  // (st_mode there; 0 where it is not said)
};

// A file on its way from another machine (Remote::fetch), one large
// enough to be shown on the bottom row as it comes.
struct RemoteFetch {
    u64 id = 0;
    std::string path;          // its whole name, "ssh://host/path"
    u64 done = 0, total = 0;   // bytes come, of how many
};
// What Remote::fetch says when it was stopped.
inline constexpr int kFetchStopped = 7;

struct RemoteEntry {
    std::string name;
    bool dir = false;
};

// A program running there, as local pipes: what is written to `in` goes to
// its input, its output and errors come out of `out` and `err`. Its output
// is held here for whoever reads `out` (and `err`) only up to a few MB:
// past that, the agent stops reading it there until it has been taken, and
// the program waits, as one writing into a full pipe does.
// A host's own settings (init.lua's remote.hosts.NAME, config.hpp's
// HostSettings): what every program started there has, what it is started
// under, and where blit's agent is kept there.
struct MachineSample;

struct RemoteHost {
    std::vector<std::string> env;   // "NAME=value", under a program's own
    std::vector<std::string> wrap;  // a command's words, put before every program's (apptainer exec --rocm img.sif)
    std::string agent_dir;          // in place of ~/.cache/blit
    std::vector<std::string> via;   // the agent started under these words there (srun --jobid=48211 --overlap)
    std::string user;               // a container's: whom docker exec runs the agent as (devcontainer.json's remoteUser)
    bool forward_agent = false;     // ssh -A: the ssh agent here answers for git and ssh there
    bool control_master = false;    // ~/.ssh/config's ControlMaster used; else ssh is told to use none
};

struct RemoteProc {
    u32 id = 0;
    int in = -1, out = -1, err = -1;
    // (Asked before spawn: false, its errors are not wanted. They go to
    // /dev/null there rather than over the connection, and `err` is -1.)
    bool errors = true;
    // (Asked before spawn.) keep: it outlives the connection, and is given
    // back with what it wrote meanwhile when the connection is made again
    // (a terminal, a task, a profiling run, the kernel); until then it waits,
    // its pipes open. work: while it runs it counts as working (a task's: a
    // shell counts only while a program is in front of it). done: what it
    // writes when a piece of work given it (busy) has ended.
    bool keep = false, work = false;
    std::string done;
    // (Asked before spawn.) An interactive shell's terminal: given the
    // askpass (kAskpass) only where set_askpass_options says terminals are.
    bool shell = false;
    // (Asked before spawn.) blit's own, for the machine itself: not started
    // under the host's wrapper (RemoteHost::wrap).
    bool bare = false;
};

// A frame blit and its agent passed, its head only (Remote::frames).
struct RemoteFrame {
    u64 ns = 0;        // when (now_ns)
    bool sent = false;  // blit's to the agent (else the agent's)
    u8 op = 0;          // protocol.hpp's Op
    u32 id = 0;         // its request's number (0: none)
    u32 size = 0;       // what came after the head, in bytes
};

class Remote {
public:
    enum State { kConnecting, kReady, kFailed };

    // The connection to a host, made when first asked for.
    static std::shared_ptr<Remote> get(const std::string& host);
    // Told (on the connection's own thread) when a connection is ready or has failed.
    static void set_notify(std::function<void()> fn);
    // Every connection there is, for the status bar and the tests.
    // (Not the trees of commits and images, which are no machines: treehost.hpp.)
    static std::vector<std::shared_ptr<Remote>> all();
    // A commit's or an image's tree itself (null: another machine, or not read yet).
    std::shared_ptr<TreeHost> tree();
    // One that failed, made again now (even one refused, or whose agent was
    // stopped); and those on the way to it that failed.
    static void reconnect(const std::string& host);
    // One that went and is being made again by itself, tried now; one that
    // is up, pinged at once and waited for less (the window has come to the
    // front: the network may be back, or may have changed).
    static void nudge();
    // The hosts something is open on (a tab, the folder): a connection to
    // one is made again by itself when it goes, as one with programs kept
    // running there is; and so is one to each machine on the way to it.
    static void set_wanted(const std::vector<std::string>& hosts);
    // How long an agent waits with nothing working and no blit attached
    // before it ends, and with something kept working and no blit attached.
    static void set_agent_times(u32 idle_s, u32 keep_s);
    // The program ssh is to run to ask its questions (blit itself, see
    // remote_askpass). Without one ssh never asks: it fails instead (BatchMode).
    static void set_askpass(std::string program);
    // The askpass blit gives what it starts (askpass_env here, the agent's
    // there, kAskpass): whether it does (remote.askpass), to interactive
    // shells' terminals too (remote.askpass_terminals), and how long a
    // program's question waits in the box before it is given up
    // (remote.askpass_timeout).
    static void set_askpass_options(bool on, bool terminals, u32 timeout_s);
    // The host table, by host as written (me@box:2222), as ssh is given it,
    // or bare (box): the next connection's agent folder, and each program's
    // wrapper and variables from now on.
    static void set_hosts(std::map<std::string, RemoteHost> hosts);
    // A host's settings blit gives it itself (a dev container's remoteEnv and
    // remoteUser), under the host table's.
    static void set_own_host(const std::string& host, RemoteHost h);
    static RemoteHost host_settings(const std::string& host);
    // What blit gives every program it starts on another machine (the Plots
    // tab's blit_mpl there: appplots.cpp): asked on the thread starting it,
    // just before, so it may make what its variables name there first (and
    // wait for that). Variables under the host table's and the program's own;
    // "NAME+=folder" is one put first in NAME's list of folders, whichever of
    // them says it.
    static void set_spawn_env(std::function<std::vector<std::string>(Remote&)> fn);
    // Questions waiting for an answer, oldest first; and an answer to one
    // (null: the person would not answer, and connecting fails).
    static std::vector<RemoteAsk> asks();
    static void answer(u64 id, const std::string* text);
    // A question of blit's own put the same way (sudo's password, for an
    // install): it waits for the answer (nullopt: none was given, or stop).
    // Never on the main thread.
    static std::optional<std::string> ask(const std::string& host, const std::string& prompt, bool secret, std::stop_token stop);
    // Each connection closed. An agent that lasts is told: what it runs for
    // this blit ends, but with keep_working what is working. for_good
    // (blit is quitting): from then on get makes none, and what asks for one
    // has one that failed (a worker still going must not start another).
    static void close_all(bool keep_working = false, bool for_good = false);

    ~Remote();
    State state() const;
    std::string error() const;
    std::string progress() const;  // what connecting is doing now ("copying blit's agent", "reconnecting to host")
    bool retrying() const;   // it went, and is being made again by itself
    bool stopped() const;    // its agent was told to stop (stop_agent): not made again until asked to by hand
    bool lasting() const;    // its agent outlives the connection (what was started kept is kept running)
    const std::string& host() const { return host_; }
    std::string home() const;
    std::string system() const;  // "Linux x86_64"
    bool windows() const;        // a Windows machine (windowshost.hpp)
    std::string cache() const;       // blit's folder there (~/.cache/blit, or the host table's agent_dir): "" until connected
    std::string agent_path() const;  // blit's agent there (blit-agent --usb lists its USB devices; its pumps: pump.hpp); "" until connected
    u32 agent_level() const;         // what it can do (protocol.hpp's kAgentLevel, as it said it: 6 has the pumps); 0 until connected
    bool coming() const;  // not connected yet, and may be soon
    bool wait_ready(int ms, std::stop_token stop = {});  // for threads that may wait

    // Calls: false (with *err where there is one) when they fail or the connection does.
    bool stat(const std::string& path, RemoteStat* out);
    // A whole file (fetch's way, from an agent of level 5): 0 read, 1 none, 2 not a file, 3 too big, 4 failed, 5 no connection
    // (kFetchStopped: a large one stopped from the bottom row).
    int read(const std::string& path, u64 most, std::string* out, i64* modified_ns = nullptr);
    // A file there, or the part of it from `offset`, `length` bytes long
    // (~0: to its end), into *out; no larger than `most` (3 if it would be).
    // A worker's call: it waits, and calls progress(done, total) on this
    // thread as each part comes. From an agent of level 5 it comes as parts
    // of about 1 MB (kReadAt), a few on their way at once, with what else
    // the connection carries (a terminal's output, a language server's
    // answers, other requests) going between them; one larger than a few MB
    // is listed meanwhile (fetches), for the bottom row. It stops between
    // parts once `stop` is asked for, or stop_fetch: kFetchStopped. (From an
    // older agent the whole file comes at once, up to 1 GiB, and the part is
    // cut from it.) The status as read's, or kFetchStopped; modified_ns is
    // the file's time when its first part was read (a file that changes
    // meanwhile is read as each part finds it; one that becomes shorter fails).
    int fetch(const std::string& path, u64 offset, u64 length, u64 most, std::string* out, std::stop_token stop = {},
              const std::function<void(u64 done, u64 total)>& progress = {}, i64* modified_ns = nullptr);
    // The fetches under way that are larger than a few MB, oldest first (any
    // thread's to ask, the main thread's too: it waits for nothing); and one
    // of them stopped.
    // (Told with set_notify when one begins or ends, and a few times a second as it comes.)
    static std::vector<RemoteFetch> fetches();
    static void stop_fetch(u64 id);
    // A copy of blit's own between here and there (fs_copy), shown with the
    // fetches as it goes: listed (path, its size), how far it has come
    // (false: stopped from the bottom row), and taken off.
    static u64 transfer_shown(const std::string& path, u64 total);
    static bool transfer_done(u64 id, u64 done);
    static void transfer_end(u64 id);
    // (The text is moved into the request as it is: a big file is not copied again.)
    bool write(const std::string& path, std::string data, std::string* err, i64* modified_ns = nullptr);
    // A file saved there over what it is known to be (safewrite.hpp's
    // FileWant), a read-only one only with force: SafeWrite's kOpen once it is
    // written, or what was there instead, the file left as it is
    // (*modified_ns is then that one's time); kNoAnswer: no connection, and
    // whether it was written is not known. The agent there looks as it begins
    // and again with the whole text in hand. (One before level 20 cannot: it
    // is asked what is there first, and a change between that and the
    // writing, two messages apart, is not seen.)
    static constexpr int kNoAnswer = -1;
    int write_over(const std::string& path, std::string data, FileWant want, bool force, std::string* err, i64* modified_ns);
    // What is there held against what is wanted to be: as write_over, nothing
    // written (kOpen: it is that). A file that cannot be looked at is kFailed,
    // never taken for one that has gone.
    int look(const std::string& path, FileWant want, bool force, std::string* err, i64* modified_ns);
    // A file written there a part at a time, as next gives them (false: it
    // cannot, and the file there is left as it was; *last with the last),
    // with no more than about a MB of it waiting here to go at once: a
    // file larger than blit should hold. (An agent older than 3 takes a
    // file whole: there the parts are gathered first.)
    bool write_parts(const std::string& path, const std::function<bool(std::string* part, bool* last)>& next, std::string* err);
    // A file there copied to another name there, over no read-only file,
    // with nothing of it sent here (agent 16: kCopy). `unwanted` is looked
    // at as it goes: once true, it stops.
    bool copies_there() const { return agent_level() >= 16; }
    bool copy_there(const std::string& from, const std::string& to, const std::function<bool()>& unwanted, std::string* err);
    bool list(const std::string& path, std::vector<RemoteEntry>* out);
    // What folders hold, with each entry's time and size (kSnapshot, agent
    // 13: false from an older one): the folder, and with deep those under
    // it (not .git, nor those named in skip), at most `most` entries in all.
    struct Stamped {
        std::string name;
        bool dir = false;
        i64 modified_ns = 0, size = 0;
    };
    bool snapshot(const std::string& path, bool deep, u32 most, const std::vector<std::string>& skip,
                  std::vector<std::pair<std::string, std::vector<Stamped>>>* folders);
    bool make_dir(const std::string& path, bool parents, std::string* err);
    bool create(const std::string& path, std::string* err);
    bool rename(const std::string& from, const std::string& to, std::string* err);
    // (*into: where in that machine's trash it went, from an agent that says
    // (14 on); empty from an older one.)
    bool trash(const std::string& path, std::string* err, std::string* into = nullptr);
    // What trash sent there, at `into` in the trash, moved back to `path`
    // (which must be free) and the trash's note of it let go: an undo of it.
    bool untrash(const std::string& into, const std::string& path, std::string* err);
    std::string realpath(const std::string& path);
    std::string which(const std::string& program, bool* answered = nullptr);  // (answered: false where the connection failed the question)
    // A table there (kTable, agent 9: remotetable.hpp): what, as protocol.hpp has it, and what goes with it.
    // (Waited for until a stop is asked for, at the longest: the agent stops what it does for it too.)
    bool table(u8 what, const std::string& body, std::string* answer, const std::stop_token& stop = {});
    void table_close(const std::string& body);  // (its number: not waited for)
    bool reads_tables() const { return agent_level() >= 9; }
    bool groups_tables() const { return agent_level() >= 18; }  // (and sorts them by several columns)
    bool filters_rows() const { return agent_level() >= 19; }   // (a table's, by any of their columns at once)
    static u64 table_fetch_most();  // a CSV or TSV is fetched whole up to this many bytes; a larger one is read there
    bool table_is_large(const std::string& path);  // whether the file there is larger than that (asked: it waits)
    // One look at the machine (kSample, agent 9: sample.hpp), the `most` processes of each kind.
    bool sample(u32 most, MachineSample* out, std::string* why);
    // A dump there read there (kWave, agent 10: wavewire.hpp), within `most`
    // bytes of memory: its lanes in a file there (`lanes`, its size), to be
    // fetched and then let go (wave_done). 1 if the agent is too old to,
    // 2 (and why) if it could not be read, 0 if it was.
    int wave_read(const std::string& path, u64 most, std::string* lanes, u64* size, std::string* why);
    void wave_done(const std::string& lanes);
    // A dump there opened there (kWaveOpen, agent 12): read there and kept
    // open, its header here (`wave`, its number there; wave_encode_header's
    // bytes), and then only the lanes asked for (wave_lanes: wavewire.hpp's
    // wave_encode_lanes, at most about `most` bytes), until wave_close.
    // wave_open is 1 if the agent is too old to, 2 (and why) if it could not
    // be read, 0 if it was.
    int wave_open(const std::string& path, u64 most, u32* wave, std::string* header, std::string* why);
    // (wave_lanes: 0, 1 if the file there was written again from its start, 2 and why if it failed.)
    int wave_lanes(u32 wave, const std::vector<std::pair<u32, u64>>& ask, u64 most, std::string* lanes, std::string* why);
    void wave_close(u32 wave);
    // A SQLite database there asked (kQuery, agent 7): the answer as the agent sends it (sql.cpp reads it). Stopped as a table's is.
    bool query(const std::string& path, const std::string& sql, u64 most, std::string* answer, const std::stop_token& stop = {});
    // The finder's work, done there: a folder's files, and text searched for in them.
    bool walk(const std::string& root, const FinderOptions& o, FileIndex* out, u32* walk_id);
    // (stopped: asked as it waits, a search no longer wanted, which the agent
    // is told to stop (kCancel, agent 13): false at once. gone: false is
    // because that walk, one of the last few, is no longer kept there.
    // too_big: how many files it passed over as larger than most_bytes.)
    bool grep(u32 walk_id, const std::vector<u32>* only, const std::string& typed, u64 most_bytes, u32 most_lines, bool no_generated, std::vector<FindHit>* hits,
              std::vector<u32>* hit_files, bool* capped, u64* too_big, const std::function<bool()>& stopped = {}, bool* gone = nullptr);

    // A program, run in `cwd` there.
    // (rows and cols: on a pseudo-terminal of that size there; its output and
    // what it writes as errors both come out of `out`.)
    bool spawn(const std::vector<std::string>& argv, const std::string& cwd, const std::vector<std::string>& env, RemoteProc* out, std::string* err,
               unsigned rows = 0, unsigned cols = 0);
    void resize(u32 proc, unsigned rows, unsigned cols, unsigned width_px = 0, unsigned height_px = 0);  // its pseudo-terminal's size
    // A folder there watched (kWatch, from an agent of level 8): what and
    // path as protocol.hpp has them. Waits for nothing (the main thread's
    // to call). What the agent hears comes to set_watch_notify's function,
    // on the connection's reading thread.
    void watch(u32 watch, u8 what, const std::string& path);
    // Each host's log (the hosts connected to since blit started, and a
    // host's lines, oldest first): what its connection did and what ssh said.
    static std::vector<std::string> log_hosts();
    static std::vector<std::string> log(const std::string& host);
    static void set_watch_notify(std::function<void(const std::string& host, u32 watch, u8 flags, std::vector<std::string> dirs)> fn);
    // EDITOR in a terminal the agent started (`blit-agent --edit`, agent 9):
    // the files it was given, whole paths there, come to `fn` (called on the
    // connection's reading thread), and edited() is said once their tabs are
    // closed, for the program to end.
    static void set_edit_notify(std::function<void(const std::string& host, u32 edit, std::vector<std::string> files)> fn);
    void edited(u32 edit);
    // How many times it has been up: a watch is asked for again when this
    // changes (the agent there forgets them with the connection).
    u32 connection() const;
    // Its latency: the round trip, in ms, of the last of the requests made
    // every few seconds while it is up (one still unanswered counts as long
    // as it has waited), rounded the more the larger it is. -1: not known
    // (not up). Told with set_notify when the number shown changes.
    i64 latency_ms() const;
    int wait(u32 proc, int ms = -1);  // its exit status, once it has ended (-1 if the connection went; -2 still running after ms)
    void kill(u32 proc, int sig);
    // It ended, whatever it takes, as process_end does it here: `alone_ms` for
    // it to end by itself, SIGTERM and `asked_ms` more (0: not asked), then
    // SIGKILL; and waited for, so that the connection keeps nothing of it.
    int end(u32 proc, int asked_ms, int alone_ms = 0);
    void busy(u32 proc);  // a piece of work given to one started with `done`: it counts as working until it writes that
    // The programs kept running there that are working (what quitting asks about).
    int working() const;
    // The agent there told to end, with all it runs (for every blit): false
    // if there is no connection to it, or it does not last.
    bool stop_agent();
    // The most output held at once for one program, waiting for its reader,
    // since the connection was made (for the tests: it stays a few MB).
    u64 held_most() const;
    // The largest frame the agent has sent since the connection was made,
    // with its length (for the tests: from an agent of level 5, no more
    // than a kPart frame's 1 MB and its head, whatever it answered).
    u64 frame_most() const;
    // The last 2,000 frames each way, oldest first, since the connection was
    // first made (the agent's messages as a sequence diagram).
    std::vector<RemoteFrame> frames() const;

    struct Impl;

private:
    explicit Remote(std::string host);
    bool send_file(const std::string& path, std::string data, const std::string* check, std::string* answer);
    std::string host_;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit
