#pragma once
// Waveforms: a simulation's dump read into lanes (timeline.hpp), with the
// scopes and variables it declares. VCD is read here, as IEEE 1364-2005
// section 18 has it, and as the tools write it (Verilator, Icarus, Yosys,
// pyvcd, Vivado's ILA captures), with GTKWave's string values; FST through
// libfst, in wavefst.cpp; an ILA capture's CSV form in waveila.cpp.
// Like timeline.cpp, this knows no window and nothing of the app, so that
// the agent can carry it.
//
// A VCD is read in one pass, eagerly, every variable's changes into its
// lane as the file goes by (a large FST, whose blocks keep each signal's
// changes apart, a lane at a time, those on show first: WaveLoad); fed in
// pieces split anywhere, so that a file can come from another machine a
// part at a time, or be followed as it grows; under a memory budget (the setting timeline.max_mb), at which it
// stops and says so; on a thread of its own (WaveLoad), with progress and
// a way to stop it. A dump still being written is read as far as it goes
// and then followed: what is added to it is read as it comes.
#include <atomic>
#include <charconv>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "maythread.hpp"
#include "timeline.hpp"

namespace blit {

enum class ScopeKind : u8 {
    kModule, kTask, kFunction, kBegin, kFork,
    // SystemVerilog's and the simulators' own:
    kGenerate, kStruct, kUnion, kClass, kInterface, kPackage, kProgram,
    kOther,
};

// A number written in full in a dump's text, in decimal; false for anything else in it.
template <class T>
bool dump_number(std::string_view s, T* out) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), *out);
    return !s.empty() && r.ec == std::errc() && r.ptr == s.data() + s.size();
}
// A declared range, "[7:0]" or "[3]".
inline bool dump_range(std::string_view s, i32* msb, i32* lsb) {
    if (s.size() < 3 || s.front() != '[' || s.back() != ']') return false;
    s = s.substr(1, s.size() - 2);
    const size_t colon = s.find(':');
    if (colon != std::string_view::npos) return dump_number(s.substr(0, colon), msb) && dump_number(s.substr(colon + 1), lsb);
    if (!dump_number(s, msb)) return false;
    *lsb = *msb;
    return true;
}

// The radix a dump asks a variable be shown in (an ILA capture's CSV says
// it for each probe), else kNone.
enum class DumpRadix : u8 { kNone, kBinary, kOctal, kHex, kUnsigned, kSigned, kAscii };

enum class VarKind : u8 {
    kWire, kReg, kLogic, kBit, kInteger, kInt, kShortInt, kLongInt, kByte, kTime, kParameter,
    kReal, kRealTime, kShortReal, kString, kEvent, kEnum, kPort,
    kSupply0, kSupply1, kTri, kTriAnd, kTriOr, kTriReg, kTri0, kTri1, kWAnd, kWOr, kUWire,
    kOther,
};
std::string_view var_kind_name(VarKind k);

struct WaveScope {
    std::string name;
    ScopeKind kind = ScopeKind::kModule;
    u32 parent = 0;            // (the root's is itself)
    std::vector<u32> scopes;   // the scopes inside it, in the order declared
    std::vector<u32> vars;     // and its variables
};

struct WaveVar {
    std::string name;      // as declared, without its range: "count"
    std::string code;      // the dump's identifier code (an FST's handle, in decimal); variables with the same one share a lane
    u32 scope = 0;
    u32 lane = 0;
    VarKind kind = VarKind::kWire;
    DumpRadix radix = DumpRadix::kNone;
    u32 width = 1;         // as declared
    bool ranged = false;   // declared with a range or a bit: [7:0] (msb 7, lsb 0), [3] (both 3)
    i32 msb = 0, lsb = 0;
    // What an FST says of it: names for its values (its enum table:
    // Wave::names[names - 1]; 0 none), and where its source declares it
    // (its source stem: Wave::sources[src - 1], at line; 0 none).
    u32 names = 0, src = 0, line = 0;
};

struct Wave {
    std::vector<WaveScope> scopes{1};  // [0] is the root, unnamed: the dump's top scopes are in it
    std::vector<WaveVar> vars;
    std::vector<Lane> lanes;
    // A unit of the dump's time is unit_mult * 10^unit_exp seconds (1 ps:
    // 1 and -12; 10 ns: 10 and -9). unit_given: the dump said so (else 1 ns).
    u32 unit_mult = 1;
    i32 unit_exp = -9;
    bool unit_given = false;
    u64 start = 0, end = 0;  // the first and last time the dump reaches
    // An ILA capture (Vivado's write_hw_ila_data, as VCD or CSV): its times
    // are the numbers of its samples in the ILA's buffer, from 0, not a unit
    // of time. Once it is read: the samples it triggered at (one a window)
    // and the first sample of each window after the first.
    bool samples = false;
    std::vector<u64> triggers, windows;
    // The stretches between a $dumpoff and its $dumpon (~0: none came).
    std::vector<std::pair<u64, u64>> off;
    // An FST's enum tables (each value's name: Verilator's --trace-fst,
    // nvc's and GHDL's write them) and its source files, as its variables
    // name them (WaveVar::names, WaveVar::src).
    std::vector<std::vector<std::pair<u64, std::string>>> names;
    std::vector<std::string> sources;
    std::string date, version;
    // How far it is read. Once `header` is set the scopes and variables are
    // all there and stay as they are; while it reads, the lanes have every
    // change before `reached` (and maybe some at it); `done` once it is read
    // to the end, or stopped (`error` says why).
    bool header = false;
    bool done = false;
    u64 reached = 0;
    std::string error;
    // Read to the end of what the file has so far, and not done: it is
    // followed, and more may come (VcdReader::settle). `reached` is its end
    // until more comes.
    bool settled = false;
    // An FST its writer has not closed yet (libfst cannot read it until it
    // has): not read, and `error` says so.
    bool writing = false;
    // What was wrong but did not stop it, said once each ("line 12: ...").
    std::vector<std::string> notes;
    u64 changes = 0;  // in all the lanes (once done)
    // Another machine's dump, read there and its lanes fetched as they are
    // wanted (WaveSource): a lane not here yet (empty until it comes) is
    // marked here. Empty for every other dump: all its lanes are here.
    std::vector<u8> absent;
    // A load (WaveLoad) holds this exclusively while it adds a piece of the
    // file (at most 1 MB of it, a few milliseconds); hold it shared around
    // any reading while one may be running.
    mutable std::shared_mutex mu;

    // "tb.u_cnt.count": the scopes' names and the variable's, with dots.
    std::string path(u32 var) const;
    // The variable at such a path, or -1.
    i64 find(std::string_view path) const;
    // A time as a person reads it, in the unit that suits it: "12.5 ns" (a
    // capture's sample number as it is: "100").
    std::string time_text(u64 t) const;
    // A time read from text, `digits` with `frac` of them after the point,
    // in units of mult * 10^exp seconds (unit) or in the dump's own (not
    // unit), as the dump's nearest time; false if it is too large for one,
    // or has a unit and the dump counts samples.
    bool time_of(u64 digits, u32 frac, bool unit, u32 mult, i32 exp, u64* out) const;
    // The memory the lanes and the names hold, in bytes.
    size_t bytes() const;
};

// The reader: fed a dump's bytes in pieces split anywhere, it fills a Wave
// (empty at the start). It takes the Wave's lock for each piece of at most
// 1 MB; a thread of the caller's own (WaveLoad's) is where it belongs.
class VcdReader {
public:
    // max_bytes: the memory the Wave may take (0: no limit). Past it the
    // reader stops, and error says how far it got.
    explicit VcdReader(Wave* into, u64 max_bytes = 0);
    // A reader of a part of the same dump's body (WaveLoad's parts read at
    // once), into a Wave of its own with `of`'s lanes, empty: fed bytes from
    // the start of a line that starts with a #time, to the start of another.
    // A $dumpon whose $dumpoff came before the part is kept as a stretch
    // from ~0, for the parts to be put together.
    VcdReader(Wave* part, const VcdReader& of, u64 max_bytes);
    ~VcdReader();
    VcdReader(const VcdReader&) = delete;
    VcdReader& operator=(const VcdReader&) = delete;

    // The next bytes of the dump. False once it has stopped (the budget, or
    // finish()); what was read until then stays.
    bool feed(std::string_view bytes);
    // The end of what there is for now, in a dump still being written: what
    // was fed is read, but for a token the end of it cuts (which waits for
    // the next feed), and the Wave is `settled` until the next feed. The
    // lanes give back what they took on beyond their size the first time.
    void settle();
    // The end of the dump: a last token with no newline after it is read,
    // the lanes give back what they took on beyond their size, and the
    // Wave is done.
    void finish();
    u64 memory() const { return mem_; }
    // In the body, between tokens, in nothing begun: where a part may start.
    bool between() const { return body_ && !skip_ && !want_ && carry_.empty() && !stopped_; }
    u64 line() const { return line_; }
    u64 now() const { return now_; }
    bool timed() const { return timed_; }
    // Parts read at once were put in place of what comes next in the
    // dump: read on after them, at `now` (their last time; `start`, their
    // first, where none came before), `lines` and `mem` bytes further on,
    // with notes_dropped more notes than were kept.
    // Past the budget it stops, as it would have.
    void went_on(u64 start, u64 now, u64 lines, u64 mem, u32 notes_dropped);
    u32 notes_dropped() const { return notes_dropped_; }
    // It stops, and says why (where a part could not be read).
    void fail(std::string why);

private:
    struct Ids;

    void run(std::string_view in, bool last);
    void stop(std::string why);
    void token(std::string_view t);
    void header_token(std::string_view t);
    void declaration();
    void body_token(std::string_view t);
    void value(char kind, std::string_view code);
    void keep_pending();
    void over();
    void scalar(char c, u32 lane);
    void vector(std::string_view v, u32 lane);
    void real(std::string_view v, u32 lane);
    void dumpoff(bool on);
    void note(std::string s);
    i64 lane_of(std::string_view code) const;

    Wave* w_;
    u64 max_ = 0, mem_ = 0;
    std::shared_ptr<Ids> ids_;  // (a part's: its dump's, as they were once the header was read)
    bool part_ = false;
    std::string carry_;     // a token cut by the end of the last piece
    u64 line_ = 1;          // (for notes: the line the token being read is on)
    // In the definitions: the keyword being read and its words so far.
    std::string kw_;
    std::vector<std::string> args_;
    bool body_ = false;
    bool skip_ = false;     // in the body, in a $comment (or another block): until $end
    char want_ = 0;         // a 'b', 'r' or 's' value read: its code is the next token
    std::string_view pend_; // (the value: in the piece being read, or in pending_ if owned_)
    bool owned_ = false;
    bool shrunk_ = false;   // (settled once: the lanes made no larger than they are)
    std::string pending_;
    u32 cur_scope_ = 0;
    u64 now_ = 0;
    bool timed_ = false;    // a #time has been read
    bool stopped_ = false;
    u32 notes_dropped_ = 0;
    std::vector<u64> val_, xz_, ext_;  // a vector value being put together (ext_: VHDL's other values, two bits a bit)
};

// An ILA capture's CSV form, as Vivado's write_hw_ila_data -csv_file
// writes it, read into a Wave (empty at the start) as VcdReader reads a VCD:
// fed in pieces split anywhere, under the same lock and memory budget. Its
// first line names the columns (Sample in Buffer, Sample in Window,
// TRIGGER, then a probe each: "count[7:0]"), its second gives each one's
// radix ("Radix - UNSIGNED,UNSIGNED,UNSIGNED,HEX,..."), then a sample a
// line. The probes go in a scope "dut", as its VCD form has them; each
// sample's Sample in Buffer is its time; a sample with TRIGGER 1 is a
// trigger, one whose Sample in Window is 0 starts a window. The radixes are
// the probes' (WaveVar::radix). A file that is not one, or has no radix row
// (-legacy_csv_file: its values cannot be read for sure), is said in
// `error`; so is a line that is wrong, where it stops (keeping what came
// before it).
//
// Two of Vivado's ways of showing a probe lose part of its value, and are
// read for what they keep. ASCII writes the probe's lowest byte as a
// character in quotes ("A"), and nothing ("") for a byte that is not
// printable: such a probe is read as that byte (a wider one as its lowest
// eight bits, "pair[7:0]"), x where it was not printable. A probe given
// names for its values (add_hw_probe_enum) has those values written as
// their names in quotes ("IDLE") and the rest in its radix, the names'
// values said nowhere: its lane is the text as written (VarKind::kEnum).
// (Neither quote is escaped: `"""` is a quote, `","` a comma.) The scopes
// and variables are there (`header`) once it is read to its end, as a
// probe is known to have names only once one comes.
class IlaCsvReader {
public:
    explicit IlaCsvReader(Wave* into, u64 max_bytes = 0);
    ~IlaCsvReader();
    IlaCsvReader(const IlaCsvReader&) = delete;
    IlaCsvReader& operator=(const IlaCsvReader&) = delete;

    bool feed(std::string_view bytes);  // false once it has stopped
    void finish();
    u64 memory() const { return mem_; }

private:
    struct Column;

    void line(std::string_view l);
    void header(std::string_view l);
    void radixes(std::string_view l);
    void sample(std::string_view l);
    void to_names(Column& c);
    void stop(std::string why);

    Wave* w_;
    u64 max_ = 0, mem_ = 0;
    std::string carry_;  // a line cut by the end of the last piece
    u64 line_ = 0;
    bool stopped_ = false;
    std::vector<Column> cols_;
    i32 in_buffer_ = -1, in_window_ = -1, trigger_ = -1;  // (which columns they are)
    bool have_ = false;  // a sample read
    u64 last_ = 0;
    std::vector<std::string_view> fields_;
    std::vector<u64> val_, xz_;
};

// What a dump is, from its first bytes (16 are enough): FST if they are an
// FST header block (or the gzip wrapper some writers put around a whole
// file), an ILA capture's CSV if they are its first column's name ("Sample
// in Buffer"), else VCD's text.
enum class DumpKind : u8 { kVcd, kFst, kIlaCsv };
DumpKind dump_kind(std::string_view head);
inline constexpr u64 kDumpHead = 16;  // (the bytes dump_kind needs)

// An FST file read into a Wave (empty at the start) through libfst
// (third_party/libfst), on the caller's thread, which it keeps until the
// file is read: the header and the hierarchy (variables with their kinds,
// widths and ranges, aliases sharing a lane, $dumpoff stretches), then
// every change, eagerly, into the lanes. libfst reads a file by its path,
// so a remote one is fetched whole first (kReadAt parts into a local file)
// until the agent reads it where it is.
//
// As VcdReader does, it holds the Wave's lock while it sets the hierarchy
// up, then for each piece of changes (about 1 MB of them, buffered while
// libfst uncompresses the next, so the lock is never held through that);
// `reached` says how far the lanes go. It stops at max_bytes (0: no limit),
// or when `stop` is asked, keeping what it read; a file that is not FST,
// is cut short or is damaged is said in `error`, never a crash (libfst's
// own checks come back to it instead of ending the process). When it
// stops early, `end` is the last time read (as for VCD), not the header's.
// `progress` is told after each piece about how many bytes into the file
// it has got. Returns the memory the Wave took, as the budget counts it.
u64 read_fst(Wave* into, const std::string& path, u64 max_bytes = 0, std::stop_token stop = {},
             const std::function<void(u64 bytes)>& progress = {});

// A dump read on a thread of its own. The bytes come through read_at,
// called on that thread: a local file's (local_file) or, for a remote
// one, kReadAt parts. Their first bytes say which reader reads them: VCD's,
// or an ILA capture's CSV.
//
// A VCD may be followed (a simulation still writing it): at the end of
// the file the load settles (VcdReader::settle) and waits, on no timer,
// until more() says the file has changed; then it reads on from where it
// got to, if the file is the one it was reading, grown. One written again
// from its start (its first bytes, or those just before where the load got
// to, are not as they were; or it is shorter) is not read on: rewritten()
// says so and the load ends, for its tab to read it again whole.
// Another machine's dump read there and kept open (Remote::wave_open), its
// lanes had as they are wanted: open() has its header (wavewire.hpp's
// wave_encode_header) or, from an agent too old to keep it open, the whole
// of it as WaveLoad::Fetch has one (`whole`); lanes() has the lanes asked
// for, each from the change given (wave_encode_lanes: 0; 1 if the file was
// written again from its start, 2 and why if it failed); close() lets it go.
struct WaveSource {
    std::function<bool(std::stop_token stop, std::string* bytes, bool* whole, std::string* why)> open;
    std::function<int(std::stop_token stop, const std::vector<std::pair<u32, u64>>& ask, std::string* bytes, std::string* why)> lanes;
    std::function<void()> close;
};

class WaveLoad {
public:
    // Reads at most len bytes at offset; returns how many (0: the end), or -1 on an error.
    using ReadAt = std::function<i64(u64 offset, char* buf, size_t len)>;
    // Whether a VCD is followed at its end: not (it is finished there); once
    // its header has been read (one cut short in its header is finished, as
    // one that is not followed is, and says why); or always (a dump being
    // written again from its start, which may have no header yet).
    enum class Follow : u8 { kNo, kAfterHeader, kAlways };

    // size: the file's (for progress; 0 if not known). notify is called on
    // the load's thread once the definitions are read, then at most every
    // tenth of a second while it reads, and at the end (or each time it
    // settles, followed).
    WaveLoad(std::shared_ptr<Wave> into, ReadAt read_at, u64 size, u64 max_bytes, std::function<void()> notify = {}, Follow follow = Follow::kNo);
    // An FST file, by its path (read_fst), told about in the same way;
    // read() is an estimate, from where libfst has got to. A large one (64
    // MB or more) is read a lane at a time: its hierarchy, then the lanes
    // want() names, then the rest in order while they take less than
    // max_bytes; those not read are absent (as another machine's are), and
    // are read once they are wanted.
    WaveLoad(std::shared_ptr<Wave> into, std::string fst_path, u64 max_bytes, std::function<void()> notify = {});
    // A dump had first by `fetch`, on the load's thread (another machine's:
    // its bytes, or false and why, which becomes the wave's error), then read
    // as its first bytes say: the lanes blit's agent sent of one it read
    // there (wavewire.hpp), taken as they are; an FST, written into a file
    // in `scratch` (libfst reads only a file), read as above and removed; a
    // VCD or an ILA capture's CSV, read from the bytes (not followed).
    using Fetch = std::function<bool(std::stop_token stop, std::string* bytes, std::string* why)>;
    WaveLoad(std::shared_ptr<Wave> into, Fetch fetch, std::string scratch, u64 max_bytes, std::function<void()> notify = {});
    // A dump read on another machine (WaveSource): its header first, then
    // the lanes want() names, then the rest of them in order until
    // eager_bytes have come (the others come only once they are wanted),
    // and while it is read there, or followed there, what more there is
    // of the lanes here. A Wave's `reached` is as far as all the lanes
    // here are; `done` once they are all as read there as they will be.
    WaveLoad(std::shared_ptr<Wave> into, WaveSource source, std::string scratch, u64 max_bytes, u64 eager_bytes, std::function<void()> notify = {});
    ~WaveLoad();  // stops it, and waits for it
    WaveLoad(const WaveLoad&) = delete;
    WaveLoad& operator=(const WaveLoad&) = delete;

    // A local file's ReadAt, and its size; false (and why) if it cannot be opened.
    static bool local_file(const std::string& path, ReadAt* out, u64* size, std::string* error);

    const std::shared_ptr<Wave>& wave() const { return wave_; }
    u64 read() const { return read_.load(std::memory_order_relaxed); }  // bytes so far
    u64 size() const { return size_.load(std::memory_order_relaxed); }  // (a followed file's: as large as it has been read)
    bool finished() const { return finished_.load(std::memory_order_acquire); }
    // A VCD of 1 GB or more, on this machine, is read in
    // parts at once once its header is read: its body cut at lines with a
    // #time, every 64 MB or so, the parts read on threads of their own and
    // put in place in turn (the waves on show grow a part at a time). How
    // many parts it was cut into (0: read in one), and whether they are
    // being read now.
    u32 parts() const { return parts_.load(std::memory_order_relaxed); }
    bool in_parts() const { return in_parts_.load(std::memory_order_relaxed); }
    void stop();
    void wait();  // (for tests and tools)

    // Followed: the file has changed (any thread; cheap: the load's thread
    // looks). Whether it waits at the end now, how many times it has read
    // on past an end it waited at (the file grew while it was followed),
    // and whether the file turned out to be written again.
    void more();
    // The lanes on show (any thread; only a WaveSource's load, and a large
    // FST's, read a lane at a time, take note): those not here yet are had
    // before any other.
    void want(std::vector<u32> lanes);
    bool waiting() const;  // (not once more() has been called: until the load has looked)
    u64 grown() const { return grown_.load(std::memory_order_relaxed); }
    bool rewritten() const { return rewritten_.load(std::memory_order_acquire); }

private:
    void run(std::stop_token stop, ReadAt read_at, u64 max_bytes, Follow follow);
    void run_fst(std::stop_token stop, const std::string& path, u64 max_bytes);
    bool wait_more(std::stop_token stop);
    void run_fetched(std::stop_token stop, std::string bytes, const std::string& scratch, u64 max_bytes);
    void run_source(std::stop_token stop, WaveSource& source, const std::string& scratch, u64 max_bytes, u64 eager_bytes);
    u64 read_parts(std::stop_token stop, const ReadAt& read_at, u64 from, u64 size, VcdReader& vcd, u64 max_bytes);

    std::shared_ptr<Wave> wave_;
    std::atomic<u64> size_{0};  // (a fetched FST's is known only once it is here)
    std::function<void()> notify_;
    std::atomic<u64> read_{0};
    std::atomic<bool> finished_{false};
    std::atomic<bool> waiting_{false}, rewritten_{false};
    std::atomic<u64> grown_{0};
    std::atomic<u32> parts_{0};
    std::atomic<bool> in_parts_{false};
    mutable std::mutex more_mu_;
    std::condition_variable_any more_cv_;
    u64 asked_ = 0;  // (more_mu_) more() calls
    std::vector<u32> wanted_;  // (more_mu_) want()'s, not yet looked at
    bool wanted_new_ = false;  // (more_mu_)
    // Its thread begun, or its wave ended with an error that says it could not be.
    template <class F>
    bool begin(F f) {
        if (thread_.start(std::move(f))) return true;
        not_begun();
        return false;
    }
    void not_begun();
    MayThread thread_;  // (last: it stops before what it uses goes)
};

}  // namespace blit
