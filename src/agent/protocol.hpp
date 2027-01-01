#pragma once
// What blit and its agent on another machine say to one another, over the
// standard input and output of the agent (which ssh carries). Each message is
// a frame: its length (4 bytes, little-endian, not counting itself), an
// operation (1 byte), a request's number (4 bytes), and what goes with it.
// Numbers are little-endian; a string or a run of bytes is its length (4
// bytes) and then it.
//
// C++26 and the standard library, as the rest of blit: the agent is built
// here, with the same compiler, for the machines it goes to (build.sh).
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace blit_wire {

// What kHello begins with, always: nothing compares it, but the agents that
// are out there read past it. What each side can do is said by the levels
// (kAgentLevel, kBlitLevel, below).
constexpr uint32_t kHelloFirst = 2;

enum Op : uint8_t {
    // Asked by blit, answered with kReply and the same number.
    kHello = 1,  // u32 kHelloFirst, [u32 blit's level, [str session, u32 idle s, u32 keep s]] -> str agent version, str home,
                 //   str system, u32 process id, [u8 lasting]
                 //   (blit's level, from blit 3: what it understands of what the agent sends, kInFlow; an older
                 //   agent reads no further than kHelloFirst. From blit 4: the session, blit's own name for itself
                 //   (the same each time it connects again, so that what it left running is its own again), and
                 //   how long the agent waits with nothing to do and nobody attached, and with what was kept
                 //   running and nobody attached, before it ends. From agent 4: lasting, 1 when it outlives this
                 //   connection.)
    kStat,       // str path -> u8 kind (0 none, 1 file, 2 folder, 3 other), u64 size, i64 modified (ns), u32 mode
    kRead,       // str path, u64 most -> u8 status (0 read, 1 none, 2 not a file, 3 too big, 4 failed), bytes, i64 modified
    kWrite,      // str path, bytes -> u8 ok, str error, i64 modified (through a temporary file, keeping the mode; through a link to what it names)
    kList,       // str path -> u8 ok, u32 n, n * (str name, u8 kind: 1 file, 2 folder)
    kMkdir,      // str path, u8 parents -> u8 ok, str error
    kCreate,     // str path -> u8 ok, str error (a new empty file; fails if there is one)
    kRename,     // str from, str to -> u8 ok, str error
    kTrash,      // str path -> u8 ok, str error, [str where] (into the freedesktop trash of the agent's user; from
                 //   agent 14, where in it it went: what kUntrash takes it back from. An older blit reads no further
                 //   than the error)
    kRealpath,   // str path -> u8 ok, str real path
    kWalk,       // str root, u8 gitignore, u8 hidden, u32 most, u32 rules, * str -> u32 walk, u8 truncated, u32 n, n * str path (from the root)
    kGrep,       // u32 walk, u32 n (0: every file), n * u32 file, str typed, u64 most bytes, u32 most lines, [u8 flags]
                 //   -> u8 capped, u32 n, n * (u32 file, u32 line, u32 column, str text), u32 files, * u32 file (those with a line),
                 //   u8 gone (1: the agent no longer has that walk, of which it keeps the last few, and searched
                 //   nothing: blit walks again. An older blit reads no further than the files), u32 too big (how many
                 //   text files it passed over for being larger than most bytes; an older agent does not say)
                 //   (flags, from agent 17: kNoGenerated, not in files whose first lines say they were generated)
    kSpawn,      // u32 process, str folder, u32 argc, * str, u32 envc, * str "NAME=value", [u8 flags, [str done]] -> u8 ok, str error
                 //   (flags, from agent 2: kQuiet, what it writes as errors goes to /dev/null there; an older agent
                 //   reads no further than the environment, and sends them. From agent 4: kKeep, kWork; and done,
                 //   what it writes when a piece of work kBusy began has ended. From agent 11: kAskpass)
    kStdin,     // u32 process, bytes (none: its input is closed) -> nothing
    kKill,       // u32 process, i32 signal -> nothing
    kWhich,      // str program -> str path (empty: not found on the agent's PATH)
    kSpawnPty,   // u32 process, str folder, u32 rows, u32 columns, u32 argc, * str, u32 envc, * str, [u8 flags] -> u8 ok, str error
                 //   (on a pseudo-terminal: its output comes as stream 1, its input goes in with kStdin; flags as
                 //   kSpawn's, from agent 4)
    kResize,     // u32 process, u32 rows, u32 columns, [u32 width, u32 height] -> nothing (its pseudo-terminal's size;
                 //   in pixels too, from blit 3: an older agent reads no further than the columns)
    kFlow,       // u32 process, u8 paused -> nothing (from agent 2: while paused, its output is not read, so
                 //   that it waits for blit to take what it has; an older agent answers "unknown request")
    kWritePart,  // u32 write, u8 part (kFirst, kLast, kChecked), str path, [u8 want, i64 modified, u8 force], bytes
                 //   -> (the last part only) as kWrite, [u8 how]
                 //   (from agent 3: a file written a part at a time, so that what else is sent goes between the
                 //   parts; the parts of one write come in order, and only the last is answered. From agent 20,
                 //   kChecked with kFirst, for a save: what is to be there (safewrite.hpp's FileWant, its kind and
                 //   its time), looked at as the writing begins and again as the last part is in, and whether a
                 //   read-only file is written all the same. Anything else there is left as it is, and how says
                 //   what it was (SafeWrite's kOpen: written, kReadOnly, kFailed, kChanged, kGone, kExists; i64
                 //   modified is then the time of what is there))
    kResume,     // u32 n, n * (u32 process, u64 output had, u64 errors had) -> u32 n, n * (u32 process, u8 there)
                 //   (from agent 4, once kHello has named the session again: the programs kept running while
                 //   blit was away; what each wrote that blit has not had follows, then its end if it has ended.
                 //   One not there is gone: the machine restarted, say)
    kBusy,       // u32 process -> nothing (from agent 4: it has been given a piece of work, which ends when it
                 //   writes its done; until then it counts as working)
    kGoodbye,    // u8 keep -> u8 ok (from agent 4: blit is quitting. What it started ends, but with keep what is
                 //   working; the agent ends at once if nothing else holds it)
    kStop,       // -> nothing (from agent 4: everything it runs, for every blit, ends, and so does it)
    kReadAt,     // str path, u64 offset, u64 length -> u8 status (as kRead's), u64 size (the whole file's), i64 modified, bytes
                 //   (from agent 5: a part of a file, no more than kReadAtMost of it; what is past its end is not
                 //   there. blit fetches a large file as a run of these, about 1 MB each)
    kQuery,      // str path, str sql, u64 most rows -> u8 status (0 answered, 1 failed), str error, u8 cut, u32 n,
                 //   n * str column, u64 rows, rows * n * str cell, n * u8 seen
                 //   (from agent 7: a SQLite database there asked, read only, one statement that reads; only the
                 //   answer crosses, its cells as text (a null empty, a blob as hex), and each column's kinds of
                 //   value seen (1 whole number, 2 other number, 4 text); cut: there were more rows than `most`,
                 //   or more than kQueryMost of answer. A large answer comes in kPart frames)
    kWatch,      // u32 watch, u8 what (kWatchStop, kWatchRoot, kWatchDir, kWatchFile), str path -> nothing
                 //   (from agent 8: a folder there watched for what changes in it, as watch.hpp watches one here:
                 //   kWatchRoot begins it again from that folder, kWatchDir adds a folder under it as the tree reads
                 //   it, kWatchFile a file, heard as it is written; what changes is told with kChanged, a moment
                 //   after it has begun. An agent that cannot watch (no inotify there) says so in a kChanged)
    kSample,     // u32 most -> u8 ok, str error, bytes (sample.hpp's machine_sample_encode)
                 //   (from agent 9: one look at the machine: its CPUs since the look before, memory, swap, load,
                 //   and the `most` processes using most CPU and most memory)
    kTable,      // u8 what, then by what (from agent 9: a CSV or TSV file there read as a table by the agent, table.hpp's
                 //   indexer compiled in, so that only the rows shown cross; blit asks it for files larger than it fetches):
                 //   kTableOpen: str path -> u8 ok, str error, u32 table, u64 rows, str kind, u32 n, n * (str name, u8 type, u32 width)
                 //   kTableRows: u32 table, u64 from, u32 count -> u32 n, n * (u64 row's number, u32 cells, cells * str)
                 //     (rows of its order: the file's, until kTableOrder gives it another)
                 //   kTableOrder: u32 table, u32 n, n * (u32 column (from agent 19, ~0: the whole row), str filter as typed), i64 sort column (-1: none), u8 ascending,
                 //     i64 keep (a row's number), from agent 18 u32 n, n * (u32 column, u8 ascending: sorted by after it)
                 //     -> u8 ok, str error, u64 rows, i64 where keep is in them (-1: not)
                 //   kTableFind: u32 table, u64 from, str needle, i64 column (-1: any), u8 forward -> i64 found (-1: none)
                 //   kTableStats: u32 table, u32 column -> bytes (table_stats_encode)
                 //   kTableGroup (from agent 18): u32 table, u32 n, n * u32 column grouped by, u32 n, n * u32 column summed
                 //     -> u8 ok, str error, str the groups as CSV (table_groups_csv)
                 //   kTableClose: u32 table -> nothing
                 //   A table the agent does not have (it was opened over a connection that has gone): u8 kTableGone alone,
                 //     an answer shorter than any other of these. (An older agent: no rows, or "the table is closed".)
    kEdited,     // u32 edit -> nothing (from agent 9: the files kEdit asked blit to open have had their tabs closed;
                 //   the program waiting for them, `blit-agent --edit` as EDITOR in a terminal, ends)
    kWave,       // u8 what, then by what (from agent 10: a dump there, VCD, FST or an ILA capture's CSV, read there as
                 //   blit reads one, with wave.cpp and libfst compiled in, and only its lanes sent, wavewire.hpp's
                 //   bytes: a VCD's are a third to a fifth of its text, and an FST is not fetched whole):
                 //   kWaveRead: str path, u64 most bytes of memory -> u8 ok, str error, str lanes (a file there,
                 //     fetched as any file is, kReadAt), u64 its size
                 //   kWaveDone: str lanes -> nothing (that file removed, once fetched; those it made only)
                 //   kWaveOpen (from agent 12): str path, u64 most bytes of memory -> u8 ok, str error, u32 wave,
                 //     str header (wave_encode_header: the scopes and variables, the lanes empty), once its
                 //     definitions are read; it is read on, and followed as it grows, while it is open
                 //   kWaveLanes: u32 wave, u32 n, n * (u32 lane, u64 from), u64 most bytes -> u8 ok (2: the file was
                 //     written again from its start, and is to be read again), str error,
                 //     str lanes (wave_encode_lanes: each lane's changes from `from`, as many lanes as fit in
                 //     `most`, and how far it is read)
                 //   kWaveClose: u32 wave -> nothing
    kAnswer,     // u32 ask, u8 how (kAnswered, kCancelled, kTimedOut), str text -> nothing (from agent 11: what was
                 //   typed in blit's box for a question kAsk brought, or why nothing was; the askpass waiting prints it)
    kPing,       // -> nothing but the reply (from agent 13: answered on the agent's own loop, touching no file system,
                 //   so that its round trip is the link's alone: what blit times to see a link that has gone)
    kCancel,     // u32 request -> nothing (from agent 13: a search (kGrep) blit no longer wants stops between files;
                 //   it is answered all the same, with what it had found)
    kSnapshot,   // str folder, u8 deep, u32 most, u32 n, n * str name skipped -> u8 ok, u32 folders, folders * (str folder,
                 //   u32 n, n * (str name, u8 folder, i64 modified, i64 size)) (from agent 13: what a folder holds, each
                 //   entry's time and size, and with deep the folders under it too (not .git, nor those named), no more
                 //   than `most` entries in all: the language servers' file watching, filewatch.hpp, for a project there)
    kUntrash,    // str where, str path -> u8 ok, str error (from agent 14: what kTrash sent to a trash, at `where` in it,
                 //   moved back to `path`, which must be free, and the trash's note of it let go: an undo of it.
                 //   An older agent answers "unknown request")
    kCopy,       // str from, str to -> u8 ok, str error, i64 modified (from agent 16: a file there copied to another name
                 //   there, written as a save is, but over no read-only file; kCancel stops it, and leaves what was
                 //   at `to`. From an older agent blit reads the file and writes it back)
    kProxyEnv = 90,  // u32 n, n * str "NAME=value" (from blit-agent --attach, before blit's first: the environment of
                     //   this connection there, the PATH a login has now and SSH_AUTH_SOCK, for the programs started on it)
    // Sent by the agent.
    kReply = 100,  // the answer to a request
    kOutput,       // u32 process, u8 stream (1 output, 2 errors), bytes
    kExit,         // u32 process, i32 status (exit code, or 128 + signal)
    kInFlow,       // u32 process, u8 paused (to a blit of level 3: what it sends to the program's input waits
                   //   while paused, the program not having taken what it has been sent)
    kWorking,      // u32 process, u8 working (to a blit of level 4, for a program kept running: whether it is
                   //   working, as the agent counts it, which is what quitting asks about)
    kPart,         // u8 last, bytes (to a blit of level 5: a reply larger than kPartMost, a piece at a time, with the
                   //   number of its request; put together, the pieces are what kReply would have carried. The
                   //   reverse of kWritePart: what else the agent sends goes between the pieces)
    kChanged,      // u32 watch, u8 flags (kChangedLost, kChangedAll, kChangedPolled), u32 n, n * str folder (to a blit that
                   //   asked kWatch: the folders something changed in, a file watched told as its folder; kChangedAll: it
                   //   lost track (inotify's queue overflowed), every folder under the root to be looked at again;
                   //   kChangedLost: it cannot watch, or can no longer (no inotify, or too many folders): blit looks
                   //   itself. From agent 13, to a blit of level 8, kChangedPolled alone: the folders named are on a
                   //   network or FUSE file system, where inotify hears only this machine's changes, and are looked at
                   //   every few seconds instead; nothing changed in them)
    kEdit,         // u32 edit, u32 n, n * str path (to a blit of level 6 whose terminal ran `blit-agent --edit`, the
                   //   EDITOR the agent gives its terminals: those files, whole paths there, to open, and kEdited
                   //   sent once their tabs are closed)
    kAsk,          // u32 ask, str prompt, str who, u8 flags (kAskSecret, kAskConfirm) (to a blit of level 7: a program
                   //   there asks, through the askpass the agent gave it (GIT_ASKPASS, SSH_ASKPASS, SUDO_ASKPASS, or its
                   //   pinentry): a password, a key's passphrase, a yes or no; who is the program asking (git, ssh,
                   //   sudo, gpg-agent). blit answers with kAnswer)
    kAskGone,      // u32 ask (to a blit of level 7: the program that asked has gone, unanswered: the box closes)
};

// kSpawn's flags. kKeep: it outlives the connection (a terminal, a task, a
// profiling run, the kernel), its output kept meanwhile, up to a few MB.
// kWork: while it runs it counts as working (a task's terminal; a shell's
// counts only while a program is in front of it, and one given kBusy only
// until its done).
// kAsk (from agent 11): it is given an askpass, GIT_ASKPASS, SSH_ASKPASS
// (with SSH_ASKPASS_REQUIRE=force) and SUDO_ASKPASS, which asks in blit's box.
enum : uint8_t { kQuiet = 1, kKeep = 2, kWork = 4, kAskpass = 8 };
// kGrep's flags.
enum : uint8_t { kNoGenerated = 1 };
// kAsk's flags, and kAnswer's how.
enum : uint8_t { kAskSecret = 1, kAskConfirm = 2 };
enum : uint8_t { kCancelled = 0, kAnswered = 1, kTimedOut = 2 };
// kTable's what.
enum : uint8_t { kTableOpen = 1, kTableRows, kTableOrder, kTableFind, kTableStats, kTableClose, kTableGroup };
constexpr uint8_t kTableGone = 0xff;
// kWave's what.
enum : uint8_t { kWaveRead = 1, kWaveDone, kWaveOpen, kWaveLanes, kWaveClose };

// kWatch's what, and kChanged's flags.
enum : uint8_t { kWatchStop = 0, kWatchRoot = 1, kWatchDir = 2, kWatchFile = 3 };
enum : uint8_t { kChangedLost = 1, kChangedAll = 2, kChangedPolled = 4 };
// kWritePart's parts.
enum : uint8_t { kFirst = 1, kLast = 2, kChecked = 4 };
// The most of a reply one frame carries (to a blit of level 5): a larger
// one goes in kPart frames of this much, so that no frame the agent sends
// is larger than a few MB (and what else it sends waits behind a piece of a
// large answer, not all of it). And the most one kReadAt reads.
constexpr size_t kPartMost = 1u << 20;
constexpr uint64_t kReadAtMost = 16u << 20;
// The most any frame is, either way (its length, not counting itself): one
// that says more is not one, and ends the connection.
constexpr uint32_t kFrameMost = 1u << 30;
// The most of an answer kQuery sends (the rows past it left out, and said).
constexpr size_t kQueryMost = 256u << 20;

// The agent's own version, the number at the end of what it says to kHello
// ("blit-agent 3"). It counts what an agent can do that one before it
// could not (2: kFlow, kQuiet; 3: kWritePart, kInFlow; 4: it outlives the
// connection, kResume, kKeep, kBusy, kGoodbye, kStop, kWorking; 5: kReadAt,
// and large replies in kPart frames; 6: the pumps, `blit-agent --serial` and
// `--connect`, which blit starts as programs with kSpawn: pump.hpp; 7:
// kQuery, SQLite linked in; 8: kWatch and kChanged; 9: `--accept`, a port
// there listened on for one on blit's machine, kSample and kTable; 10:
// kWave, the waves read there; 11: kAsk, kAnswer, the askpass and
// pinentry it gives what it starts, `--askpass` and `--pinentry`; 12:
// kWaveOpen, kWaveLanes, kWaveClose, a dump's lanes sent as they are
// asked for; 13: kPing, kCancel, kSnapshot, kChangedPolled, a network file system's
// folders polled, file work off its loop (a hung NFS mount holds up no
// terminal), and each volume's own trash; 14: kTrash says where it went,
// kUntrash; 15: `--kernel`, `--kernels`, `--kernel-end`, kernels that
// outlive blit and the agent: kernelkeep.hpp; 16: kCopy; 17: kGrep's flags, UTF-16 files and letters past
// ASCII in either case searched; 18: kTableGroup, and kTableOrder by several columns;
// 19: kTableOrder's filters of whole rows, and every filter in the one language, fieldfilter.hpp;
// 20: kWritePart's kChecked, a save that says what it goes over), so that
// blit asks an older one only for what it knows. (A blit always brings its own agent; an older one is
// met only when the release src/agent/agents.cmake names was built from
// older sources, until the agents workflow publishes newer ones.) blit says its own level the same way, in kHello (5: it puts
// kPart frames together; 6: it opens what kEdit asks, and says kEdited;
// 7: it answers kAsk with kAnswer; 8: it takes kChangedPolled).
constexpr uint32_t kAgentLevel = 20;
constexpr uint32_t kBlitLevel = 8;

// A message being put together.
struct Writer {
    std::string b;
    Writer& u8(uint8_t v) {
        b.push_back(static_cast<char>(v));
        return *this;
    }
    Writer& u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
        return *this;
    }
    Writer& u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) b.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
        return *this;
    }
    Writer& i64(int64_t v) { return u64(static_cast<uint64_t>(v)); }
    Writer& str(const char* p, size_t n) {
        u32(static_cast<uint32_t>(n));
        b.append(p, n);
        return *this;
    }
    Writer& str(const std::string& s) { return str(s.data(), s.size()); }
};

// A message being read. Reading past its end gives zeros and sets ok false.
struct Reader {
    const char* p = nullptr;
    size_t n = 0;
    bool ok = true;
    Reader(const char* data, size_t size) : p(data), n(size) {}
    bool take(size_t k) {
        if (!ok || n < k) return ok = false;
        return true;
    }
    uint8_t u8() {
        if (!take(1)) return 0;
        const uint8_t v = static_cast<uint8_t>(*p);
        ++p, --n;
        return v;
    }
    uint32_t u32() {
        if (!take(4)) return 0;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(static_cast<uint8_t>(p[i])) << (8 * i);
        p += 4, n -= 4;
        return v;
    }
    uint64_t u64() {
        if (!take(8)) return 0;
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(static_cast<uint8_t>(p[i])) << (8 * i);
        p += 8, n -= 8;
        return v;
    }
    int64_t i64() { return static_cast<int64_t>(u64()); }
    // A count of what follows, each at least `each` bytes on the wire (4 for
    // a string, a number's own size): 0, and ok false, if more than what is
    // left could hold, so that no count makes room for more than its frame
    // carries (a vector of 4 billion strings, from one damaged frame).
    uint32_t count(size_t each) {
        const uint32_t k = u32();
        if (!ok || (each && k > n / each)) return ok = false, 0;
        return k;
    }
    std::string str() {
        const uint32_t k = u32();
        if (!take(k)) return {};
        std::string s(p, k);
        p += k, n -= k;
        return s;
    }
};

// A whole frame: the length, the operation, the number, the rest.
inline std::string frame(uint8_t op, uint32_t id, const std::string& payload) {
    Writer w;
    w.u32(static_cast<uint32_t>(5 + payload.size())).u8(op).u32(id);
    w.b += payload;
    return std::move(w.b);
}

}  // namespace blit_wire
