// Traces of a cluster's ranks read onto one clock: OTF2 archives as Score-P
// writes them (src/editor/traceotf2.cpp), and Nsight Systems' SQLite exports,
// one for each rank (src/editor/tracensys.cpp, nsysexport.cpp). Both are made
// here, byte by byte and table by table, as their published formats say.
//   ranktrace_test                     the checks
//   ranktrace_test make DIR            what tests/drive/ranktrace.py opens:
//                                      DIR/scorep/traces.otf2 (4 ranks) and
//                                      DIR/run_rank0.sqlite, run_rank1.sqlite
//   ranktrace_test otf2 DIR RANKS N    an archive of RANKS ranks, N turns each
//   ranktrace_test show FILE           what is read of a trace
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <stop_token>
#include <string>
#include <vector>

#include "json.hpp"
#include "nsysexport.hpp"
#include "ranklinks.hpp"
#include "sql.hpp"
#include "systrace.hpp"
#include "tracereaders.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("%s:\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
void check(const std::string& what, bool ok) {
    if (!ok) ++failed, std::printf("%s: no\n", what.c_str());
}

void spill(const std::string& path, const std::string& bytes) { std::ofstream(path, std::ios::binary) << bytes; }

// ---------------------------------------------------------------- OTF2

u64 kChunk = 4096;  // (small, so that events go over several; the library's own least is 256 KiB, for files it is to read)
constexpr u64 kNo = ~0ull;

// A file of OTF2's: records in chunks, each beginning with its header.
class Writer {
public:
    explicit Writer(bool big = false) : big_(big) { chunk(); }
    static std::string whole(u64 v, size_t n, bool big) {
        std::string s;
        for (size_t i = 0; i < n; ++i) s += static_cast<char>(v >> 8 * (big ? n - 1 - i : i));
        return s;
    }
    std::string fix(u64 v, size_t n) const { return whole(v, n, big_); }
    std::string num(u64 v) const {  // (packed)
        if (v == 0) return std::string(1, '\0');
        if (v == kNo) return "\xff";
        size_t n = 1;
        while (n < 8 && v >> 8 * n) ++n;
        return static_cast<char>(n) + fix(v, n);
    }
    std::string ref(u64 v) const { return v == kNo ? num(0xffffffff) : num(v); }
    void record(u8 type, const std::string& body) { ++records; put(static_cast<char>(type) + (static_cast<char>(body.size()) + body)); }
    void event(u64 time, u8 type, const std::string& body, const std::string& attributes = {}) {
        // (A time belongs to the event after it, in its chunk.)
        std::string all = "\x05" + fix(time, 8);
        if (!attributes.empty()) all += "\x06" + (static_cast<char>(attributes.size()) + attributes);
        // (An Enter, a Leave and their like are one packed number, no length before it.)
        all += static_cast<char>(type);
        if (type != 12 && type != 13 && type != 17) all += static_cast<char>(body.size());
        put(all + body);
    }
    u64 records = 0;
    std::string done() {
        out_ += '\x02';
        return out_;
    }

private:
    void chunk() { out_ += "\x03" + std::string(big_ ? "\x23" : "\x42") + fix(1, 8) + fix(1, 8); }
    void put(const std::string& bytes) {
        if (out_.size() % kChunk + bytes.size() + 1 > kChunk) {
            out_.resize((out_.size() / kChunk + 1) * kChunk, '\0');
            chunk();
        }
        out_ += bytes;
    }
    std::string out_;
    bool big_;
};

struct Archive {
    std::string anchor;
    std::map<std::string, std::string> files;
};

constexpr u64 kWall = 1'780'000'000'000'000'000;
constexpr u64 kZero = 1'000'000'000; // (the trace's first time on the master's clock)

// How far a rank's own clock is behind the master's at a time of its own: a
// fixed part, and one that grows. Rank 0 is the master.
i64 behind(u32 rank, u64 own) { return static_cast<i64>(rank) * 5'000'000 + static_cast<i64>(own / 1000 * rank); }

// `ranks` ranks, each with `turns` turns of: work, a message to the next rank,
// one from the rank before, an Allreduce; and counts of instructions.
Archive scorep(u32 ranks, u32 turns, bool big = false) {
    Archive a;
    Writer d(big);
    std::vector<std::string> strings;
    auto text = [&](const std::string& s) -> std::string {
        for (size_t i = 0; i < strings.size(); ++i)
            if (strings[i] == s) return d.num(i);
        strings.push_back(s);
        d.record(10, d.num(strings.size() - 1) + s + '\0');
        return d.num(strings.size() - 1);
    };
    d.record(5, d.num(1'000'000'000) + d.num(kZero) + d.num(1'000'000'000) + d.num(kWall));
    const std::string machine = text("cluster"), kind = text("machine"), none = d.ref(kNo);
    d.record(12, d.num(0) + machine + kind + none);
    const std::string node = text("node");
    for (u32 n = 0; n < (ranks + 1) / 2; ++n) {
        const std::string name = text("node" + std::to_string(n));
        d.record(12, d.num(n + 1) + name + node + d.num(0));
    }
    for (u32 r = 0; r < ranks; ++r) {
        const std::string name = text("MPI Rank " + std::to_string(r)), thread = text("Master thread");
        d.record(13, d.num(r) + name + '\x01' + d.num(r / 2 + 1) + none);
        d.record(14, d.num(r) + thread + '\x01' + d.num(2 + 15 * turns) + d.num(r));
    }
    const std::string file = text("/work/ring.c"), empty = text("");
    const std::pair<const char*, u8> regions[] = {{"main", 2}, {"compute", 2}, {"MPI_Isend", 4}, {"MPI_Recv", 4}, {"MPI_Allreduce", 4}, {"MPI_Wait", 4}};
    for (u32 i = 0; i < std::size(regions); ++i) {
        const std::string name = text(regions[i].first);
        const bool own = regions[i].second == 2;
        d.record(15, d.num(i) + name + empty + '\x01' + (own ? file : none) + d.num(own ? 10 + i * 10 : 0) + d.num(own ? 18 + i * 10 : 0) + name + '\x01' + static_cast<char>(regions[i].second) + d.num(0));
    }
    std::string all;
    for (u32 r = 0; r < ranks; ++r) all += d.num(r);
    const std::string world = text("MPI_COMM_WORLD");
    d.record(18, d.num(0) + empty + '\x04' + d.num(ranks) + all + '\x04' + '\x04' + d.num(0));  // (the ranks' locations)
    d.record(18, d.num(1) + world + '\x05' + d.num(ranks) + all + '\x05' + '\x04' + d.num(0));  // (the communicator's, as places in those)
    d.record(22, d.num(0) + world + d.num(1) + none + d.num(0));
    const std::string count = text("PAPI_TOT_INS"), unit = text("#");
    d.record(19, d.num(0) + count + empty + '\x01' + '\x00' + '\x04' + '\x01' + d.num(0) + unit);
    d.record(20, d.num(0) + '\x01' + d.num(0) + '\x00' + '\x00');
    a.anchor = "\x03" + std::string(big ? "\x23" : "\x42") + std::string("OTF2\0", 5) + '\x03' + '\x02' + std::string("\x03\x01\x01", 3) + Writer::whole(kChunk, 8, big) + Writer::whole(kChunk, 8, big) + '\x01' + '\x01' +
               Writer::whole(ranks, 8, big) + Writer::whole(d.records, 8, big) + std::string("cluster\0", 8) + std::string("Score-P 8.4\0", 12) + std::string("\0", 1) + std::string(4 + 8 + 4 + 4, '\0') + '\x02';
    a.files["traces.def"] = d.done();

    // The events, each at its true time as its rank's own clock had it.
    for (u32 r = 0; r < ranks; ++r) {
        auto own = [&](u64 t) {
            u64 o = t;
            for (int k = 0; k < 4; ++k) o = t - static_cast<u64>(behind(r, o));
            return o;
        };
        Writer e(big), l(big);
        constexpr u64 base = kZero + 100'000'000;
        const u64 turn = 4'000'000, last = base + turn * turns + 1'000'000;
        // (Its regions are numbered from the other end in its own file: the table says which each is.)
        std::string map = std::string(1, '\x03') + l.num(std::size(regions)) + '\0';
        for (u32 i = 0; i < std::size(regions); ++i) map += l.num(std::size(regions) - 1 - i);
        l.record(5, map);
        for (const u64 t : {own(kZero), own(last)}) l.record(6, l.fix(t, 8) + l.num(static_cast<u64>(behind(r, t))) + l.fix(0, 8));
        auto enter = [&](u64 t, u32 region) { e.event(own(t), 12, e.num(std::size(regions) - 1 - region)); };
        auto leave = [&](u64 t, u32 region) { e.event(own(t), 13, e.num(std::size(regions) - 1 - region)); };
        const u32 next = (r + 1) % ranks, before = (r + ranks - 1) % ranks;
        enter(kZero, 0);
        for (u32 k = 0; k < turns; ++k) {
            const u64 t = base + turn * k;
            enter(t, 1), leave(t + 1'000'000, 1);
            e.event(own(t + 1'000'000), 31, e.num(0) + '\x01' + '\x04' + e.num(1000ull * (k + 1) * (r + 1)));
            enter(t + 1'000'000, 2);
            e.event(own(t + 1'050'000), 15, e.num(next) + e.num(0) + e.num(7) + e.num(65536) + e.num(k));
            leave(t + 1'100'000, 2);
            enter(t + 1'200'000, 3);
            e.event(own(t + 2'000'000), 18, e.num(before) + e.num(0) + e.num(7) + e.num(65536), std::string("\x01\x01\x00\x04\x01\x09", 6));  // (with an attribute)
            leave(t + 2'010'000, 3);
            enter(t + 2'020'000, 5), leave(t + 2'030'000, 5);
            enter(t + 2'100'000 + r * 100'000, 4);
            e.event(own(t + 2'100'000 + r * 100'000), 22, "");
            e.event(own(t + 3'000'000), 23, '\x0b' + (e.num(0) + e.ref(kNo) + e.num(8) + e.num(8)));
            leave(t + 3'000'000, 4);
        }
        leave(last, 0);
        a.files["traces/" + std::to_string(r) + ".evt"] = e.done();
        a.files["traces/" + std::to_string(r) + ".def"] = l.done();
    }
    return a;
}

void write(const Archive& a, const std::string& dir) {
    std::filesystem::create_directories(dir + "/traces");
    spill(dir + "/traces.otf2", a.anchor);
    for (const auto& [name, bytes] : a.files) spill(dir + "/" + name, bytes);
}

bool read(const Archive& a, TraceIndex* x, TraceAbout* about, std::string* why) {
    return read_otf2_trace(a.anchor, "traces", [&](const std::string& name, std::string* bytes, std::string*) {
        const auto f = a.files.find(name);
        return f != a.files.end() && (*bytes = f->second, true);
    }, {}, x, about, why);
}

std::string tree(const TraceIndex& x) {
    std::string out;
    for (const TraceTrack& t : x.tracks()) out += (t.parent < 0 ? std::string() : x.tracks()[static_cast<size_t>(t.parent)].name + "/") + t.name + "|";
    return out;
}
// The nth span of a name on a track under a group whose name has `in` in it.
const TraceSpan* span(const TraceIndex& x, const std::string& in, const std::string& name, size_t nth = 0) {
    for (size_t t = 0; t < x.tracks().size(); ++t) {
        std::string path;
        for (i32 p = static_cast<i32>(t); p >= 0; p = x.tracks()[static_cast<size_t>(p)].parent) path = x.tracks()[static_cast<size_t>(p)].name + "/" + path;
        if (path.find(in) == std::string::npos) continue;
        size_t n = 0;
        for (u32 r = 0; r < x.tracks()[t].rows; ++r)
            for (const u32 s : x.row(static_cast<u32>(t), r))
                if (x.name_of(x.spans()[s].name) == name && n++ == nth) return &x.spans()[s];
    }
    return nullptr;
}
std::string said(const TraceIndex& x, const TraceSpan* s) {
    if (!s) return "no such span";
    return std::to_string(s->t0 / 1000) + "+" + std::to_string((s->t1 - s->t0) / 1000) + " " + x.detail_of(s->detail) + (s->place ? " @" + x.name_of(s->place) : "");
}
std::string joined(const TraceIndex& x, const TraceSpan* s) {
    if (!s) return "no such span";
    std::string out;
    for (const u32 k : x.flow(static_cast<u32>(s - x.spans().data()))) {
        i32 g = static_cast<i32>(x.spans()[k].track);
        while (x.tracks()[static_cast<size_t>(g)].parent >= 0) g = x.tracks()[static_cast<size_t>(g)].parent;
        out += x.tracks()[static_cast<size_t>(g)].name.substr(0, x.tracks()[static_cast<size_t>(g)].name.find(" \xC2\xB7")) + " " + x.name_of(x.spans()[k].name) + "; ";
    }
    return out;
}

void otf2_ranks(bool big) {
    const std::string at = big ? " (big endian)" : "";
    TraceIndex x;
    TraceAbout about;
    std::string why;
    if (!read(scorep(4, 40, big), &x, &about, &why)) return check("an archive read" + at, why, "");
    check("what it is" + at, about.kind + ", " + about.host + ", " + std::to_string(about.ranks) + " ranks, " + std::to_string(about.messages) + " messages, " + std::to_string(about.spans) + " spans, clocks " + std::to_string(about.clocks) + about.broken,
          "OTF2 \xC2\xB7 Score-P 8.4, cluster, 4 ranks, 160 messages, 804 spans, clocks 4");
    check("a group for each rank, its node said, its thread and counter under it" + at, tree(x).substr(0, tree(x).find("MPI Rank 1")),
          "MPI Rank 0 \xC2\xB7 node0|MPI Rank 0 \xC2\xB7 node0/Master thread|MPI Rank 0 \xC2\xB7 node0/PAPI_TOT_INS \xC2\xB7 Master thread|");
    check("the wall clock's times" + at, about.wall_clock && x.start() == kWall);
    // Every rank began each turn's work at the same moment, whatever its clock said.
    u64 worst = 0;
    for (u32 r = 0; r < 4; ++r)
        for (size_t k = 0; k < 40; ++k)
            if (const TraceSpan* s = span(x, "MPI Rank " + std::to_string(r) + " ", "compute", k)) {
                const u64 want = 100'000'000 + 4'000'000 * k;
                worst = std::max(worst, s->t0 > want ? s->t0 - want : want - s->t0);
            } else {
                worst = kNo;
            }
    check("ranks on one clock, to 5 us" + at + " (" + std::to_string(worst) + " ns)", worst <= 5000);
    const TraceSpan* send = span(x, "MPI Rank 1 ", "MPI_Isend", 3);
    check("a send: to whom, how much" + at, said(x, send).substr(said(x, send).find(' ') + 1), "MPI \xC2\xB7 to MPI Rank 2, 64.0 KB");
    check("joined to its receive on the other rank" + at, joined(x, send), "MPI Rank 2 MPI_Recv; ");
    const TraceSpan* recv = span(x, "MPI Rank 2 ", "MPI_Recv", 3);
    check("which ends after the send began" + at, send && recv && recv->t1 > send->t0);
    check("a collective: every rank's call" + at, joined(x, span(x, "MPI Rank 0 ", "MPI_Allreduce", 5)), "MPI Rank 1 MPI_Allreduce; MPI Rank 2 MPI_Allreduce; MPI Rank 3 MPI_Allreduce; ");
    check("a function's place" + at, [&] { const auto* s = span(x, "MPI Rank 3 ", "compute"); return s ? x.name_of(s->place) : ""; }(), "/work/ring.c:20");
    u32 counter = 0;
    while (counter < x.tracks().size() && x.tracks()[counter].kind != TraceKind::kCounter) ++counter;
    check("a metric as a counter" + at, counter < x.tracks().size() && x.samples(counter).size() == 40 && x.samples(counter)[1].second == 2000);
}

void otf2_not_whole() {
    std::string why;
    Archive a = scorep(3, 10);
    auto reason = [&](const Archive& of) {
        TraceIndex x;
        TraceAbout about;
        why.clear();
        return read(of, &x, &about, &why) ? "read; " + about.broken : why;
    };
    Archive b = a;
    b.files.erase("traces/1.evt");
    check("a rank's file missing: the others shown", reason(b), "read; 1 of 3 event files missing");
    b = a;
    b.files["traces/1.evt"].resize(700);
    check("one cut short: as far as it goes", reason(b).starts_with("read; "));
    b = a;
    b.files.erase("traces.def");
    check("no definitions", reason(b), "its definitions, traces.def beside it, could not be read");
    for (u32 r = 0; r < 3; ++r) a.files.erase("traces/" + std::to_string(r) + ".evt");
    check("none of its events", reason(a).starts_with("none of its events' files could be read (traces/0.evt, and 2 more)"));
    b = a = scorep(2, 3);
    b.anchor[7 + 2 + 3 + 16] = 2;
    check("SIONlib containers said", reason(b).find("SIONlib") != std::string::npos);
    // Changed anywhere, it is read or refused, never otherwise.
    for (auto& [name, bytes] : a.files)
        for (size_t i = 0; i < bytes.size(); i += 3) {
            const char was = bytes[i];
            bytes[i] = static_cast<char>(was ^ (1 << (i % 8)));
            reason(a);
            bytes[i] = was;
        }
}

// ------------------------------------------------------- Nsight Systems

constexpr i64 kEpoch = 1'780'000'000'000'000'000;

// Rank `rank`'s export: a process of its own on a node of its own, its nsys
// started `late` ns after the first one's.
bool nsys_file(const std::string& path, u32 rank, i64 late, std::string* why) {
    std::filesystem::remove(path);
    spill(path, "");
    const auto db = SqlDb::open_file(path, why, true);
    if (!db) return false;
    auto run = [&](const std::string& sql) {
        SqlSaid s;
        db->ask(sql, 1, {}, "", true, &s);
        if (!s.why.empty() && why->empty()) *why = s.why + " in " + sql;
    };
    const i64 pid = 4000 + rank, process = (1ll << 48) | (pid << 24), main = process | pid, helper = process | (pid + 1);
    std::vector<std::string> strings;
    auto id = [&](const std::string& s) {
        for (size_t i = 0; i < strings.size(); ++i)
            if (strings[i] == s) return std::to_string(i);
        strings.push_back(s);
        return std::to_string(strings.size() - 1);
    };
    auto us = [&](i64 t) { return std::to_string(t * 1000 - late); };  // (a time of the run's, in us, as this one's nsys counts)
    const std::string g = std::to_string(main), h = std::to_string(helper), p = std::to_string(process);
    for (const char* q : {
             "CREATE TABLE StringIds (id INTEGER PRIMARY KEY, value TEXT NOT NULL)",
             "CREATE TABLE META_DATA_EXPORT (name TEXT, value TEXT)",
             "INSERT INTO META_DATA_EXPORT VALUES ('EXPORT_PRODUCT_VERSION', '2026.5.2.448')",
             "CREATE TABLE TARGET_INFO_SYSTEM_ENV (globalVid INTEGER, devStateName TEXT, name TEXT, nameEnum INTEGER, value TEXT)",
             "CREATE TABLE TARGET_INFO_SESSION_START_TIME (utcEpochNs INTEGER, utcTime TEXT, localTime TEXT)",
             "CREATE TABLE ANALYSIS_DETAILS (globalVid INTEGER, duration INTEGER, startTime INTEGER, stopTime INTEGER)",
             "INSERT INTO ANALYSIS_DETAILS VALUES (0, 12000000, 0, 12000000)",
             "CREATE TABLE PROCESSES (globalPid INTEGER, pid INTEGER, name TEXT)",
             "CREATE TABLE ThreadNames (nameId INTEGER, priority INTEGER, globalTid INTEGER)",
             "CREATE TABLE TARGET_INFO_GPU (vmId INTEGER, id INTEGER, name TEXT)",
             "INSERT INTO TARGET_INFO_GPU VALUES (0, 0, 'Test GPU')",
             "CREATE TABLE MPI_RANKS (globalTid INTEGER, rank INTEGER)",
             "CREATE TABLE MPI_COMMUNICATORS (rank INTEGER, timestamp INTEGER, commHandle INTEGER, localRank INTEGER, size INTEGER, commUid INTEGER)",
             "CREATE TABLE MPI_P2P_EVENTS (start INTEGER, \"end\" INTEGER, globalTid INTEGER, textId INTEGER, commHandle INTEGER, commUid INTEGER, tag INTEGER, remoteRank INTEGER, size INTEGER, requestHandle INTEGER)",
             "CREATE TABLE MPI_COLLECTIVES_EVENTS (start INTEGER, \"end\" INTEGER, globalTid INTEGER, textId INTEGER, commUid INTEGER, rootRank INTEGER, size INTEGER, recvSize INTEGER, requestHandle INTEGER)",
             "CREATE TABLE MPI_START_WAIT_EVENTS (start INTEGER, \"end\" INTEGER, globalTid INTEGER, textId INTEGER, requestHandle INTEGER)",
             "CREATE TABLE NVTX_EVENTS (start INTEGER, \"end\" INTEGER, eventType INTEGER, category INTEGER, text TEXT, globalTid INTEGER, textId INTEGER, domainId INTEGER, int64Value INTEGER)",
             "CREATE TABLE CUPTI_ACTIVITY_KIND_RUNTIME (start INTEGER, \"end\" INTEGER, globalTid INTEGER, correlationId INTEGER, nameId INTEGER, returnValue INTEGER)",
             "CREATE TABLE CUPTI_ACTIVITY_KIND_KERNEL (start INTEGER, \"end\" INTEGER, deviceId INTEGER, contextId INTEGER, streamId INTEGER, correlationId INTEGER, globalPid INTEGER, demangledName INTEGER, shortName INTEGER, registersPerThread INTEGER,"
             " gridX INTEGER, gridY INTEGER, gridZ INTEGER, blockX INTEGER, blockY INTEGER, blockZ INTEGER, staticSharedMemory INTEGER, dynamicSharedMemory INTEGER, localMemoryPerThread INTEGER)",
             "CREATE TABLE CUPTI_ACTIVITY_KIND_MEMCPY (start INTEGER, \"end\" INTEGER, deviceId INTEGER, contextId INTEGER, streamId INTEGER, correlationId INTEGER, globalPid INTEGER, bytes INTEGER, copyKind INTEGER, srcKind INTEGER, dstKind INTEGER)",
             "CREATE TABLE ENUM_CUDA_MEMCPY_OPER (id INTEGER, name TEXT, label TEXT)",
             "INSERT INTO ENUM_CUDA_MEMCPY_OPER VALUES (1, 'HTOD', 'Host-to-Device')",
             "CREATE TABLE ENUM_CUDA_MEM_KIND (id INTEGER, name TEXT, label TEXT)",
             "INSERT INTO ENUM_CUDA_MEM_KIND VALUES (1, 'P', 'Pinned'), (2, 'D', 'Device')",
             "CREATE TABLE ENUM_CUDA_DEV_MEM_EVENT_OPER (id INTEGER, name TEXT, label TEXT)",
             "INSERT INTO ENUM_CUDA_DEV_MEM_EVENT_OPER VALUES (0, 'A', 'Allocation'), (1, 'D', 'Deallocation')",
             "CREATE TABLE CUDA_GPU_MEMORY_USAGE_EVENTS (start INTEGER, globalPid INTEGER, deviceId INTEGER, bytes INTEGER, memKind INTEGER, memoryOperationType INTEGER)",
             "CREATE TABLE CUPTI_ACTIVITY_KIND_OPENACC_LAUNCH (start INTEGER, \"end\" INTEGER, nameId INTEGER, globalTid INTEGER, lineNo INTEGER, srcFile INTEGER, funcName INTEGER, correlationId INTEGER)",
             "CREATE TABLE FUTURE_API (start INTEGER, \"end\" INTEGER, globalTid INTEGER, nameId INTEGER)",
             "CREATE TABLE COMPOSITE_EVENTS (id INTEGER PRIMARY KEY, start INTEGER, cpu INTEGER, threadState INTEGER, globalTid INTEGER, cpuCycles INTEGER)",
             "CREATE TABLE SAMPLING_CALLCHAINS (id INTEGER, symbol INTEGER, module INTEGER, stackDepth INTEGER)",
             "CREATE TABLE TARGET_INFO_GPU_METRICS (typeId INTEGER, sourceId INTEGER, typeName TEXT, metricId INTEGER, metricName TEXT)",
             "INSERT INTO TARGET_INFO_GPU_METRICS VALUES (256, 1, 'General', 3, 'GPU Active [Throughput %]')",
             "CREATE TABLE GPU_METRICS (rawTimestamp INTEGER, timestamp INTEGER, typeId INTEGER, metricId INTEGER, value INTEGER)",
         })
        run(q);
    run("INSERT INTO TARGET_INFO_SYSTEM_ENV VALUES (0, '', 'Hostname', 0, 'node" + std::to_string(rank) + "')");
    run("INSERT INTO TARGET_INFO_SESSION_START_TIME VALUES (" + std::to_string(kEpoch + late) + ", '', '')");
    run("INSERT INTO PROCESSES VALUES (" + p + ", " + std::to_string(pid) + ", '/work/halo --steps 2')");
    run("INSERT INTO MPI_RANKS VALUES (" + g + ", " + std::to_string(rank) + ")");
    run("INSERT INTO ThreadNames VALUES (" + id("halo") + ", 0, " + g + "), (" + id("cuda-worker") + ", 0, " + h + ")");
    // (A communicator whose ranks are the other way round.)
    run("INSERT INTO MPI_COMMUNICATORS VALUES (" + std::to_string(rank) + ", 0, 1, " + std::to_string(rank) + ", 2, 11), (" + std::to_string(rank) + ", 0, 2, " + std::to_string(1 - rank) + ", 2, 22)");
    run("INSERT INTO NVTX_EVENTS VALUES (0, NULL, 75, NULL, 'solver', " + g + ", NULL, 5, NULL), (" + us(500) + ", " + us(6000) + ", 59, NULL, NULL, " + g + ", " + id("step") + ", 5, 1), (" + us(550) + ", NULL, 34, NULL, 'begin', " + g + ", NULL, 0, NULL)");
    auto call = [&](i64 t0, i64 t1, const std::string& name, int corr, int returned = 0) {
        run("INSERT INTO CUPTI_ACTIVITY_KIND_RUNTIME VALUES (" + us(t0) + ", " + us(t1) + ", " + g + ", " + std::to_string(corr) + ", " + id(name) + ", " + std::to_string(returned) + ")");
    };
    call(600, 700, "cuMemcpyHtoDAsync_v2_v3020", 1), call(800, 850, "cudaLaunchKernel_v7000", 2), call(5000, 5100, "cudaMemAlloc_v3020", 3, 2);
    run("INSERT INTO CUPTI_ACTIVITY_KIND_MEMCPY VALUES (" + us(650) + ", " + us(1650) + ", 0, 1, 7, 1, " + p + ", 8000000, 1, 1, 2)");
    run("INSERT INTO CUPTI_ACTIVITY_KIND_KERNEL VALUES (" + us(1700) + ", " + us(3700) + ", 0, 1, 7, 2, " + p + ", " + id("void halo::sweep<float>(float *, int)") + ", " + id("sweep") + ", 24, 64, 64, 1, 256, 1, 1, 0, 2048, 0)");
    run("INSERT INTO CUPTI_ACTIVITY_KIND_OPENACC_LAUNCH VALUES (" + us(780) + ", " + us(860) + ", " + id("acc_ev_enqueue_launch_start") + ", " + g + ", 42, " + id("/work/halo.c") + ", " + id("sweep_acc") + ", NULL)");
    run("INSERT INTO FUTURE_API VALUES (" + us(0) + ", " + us(20) + ", " + h + ", " + id("futureCall") + ")");
    run("INSERT INTO CUDA_GPU_MEMORY_USAGE_EVENTS VALUES (" + us(300) + ", " + p + ", 0, 4096, 2, 0), (" + us(5900) + ", " + p + ", 0, 1024, 2, 1)");
    run("INSERT INTO GPU_METRICS VALUES (0, " + us(1000) + ", 256, 3, 20), (0, " + us(2000) + ", 256, 3, 97)");
    // (Two samples of the main thread, the second in libc.)
    run("INSERT INTO COMPOSITE_EVENTS VALUES (1, " + us(200) + ", 0, 1, " + g + ", 1), (2, " + us(400) + ", 0, 1, " + g + ", 1)");
    run("INSERT INTO SAMPLING_CALLCHAINS VALUES (1, " + id("setup") + ", " + id("/work/halo") + ", 0), (1, " + id("main") + ", " + id("/work/halo") + ", 1), (2, " + id("memcpy") + ", " + id("/lib/libc.so.6") + ", 0)");
    // Rank 0 sends to rank 1, which posted its receive first and waits; both swap; both reduce.
    auto message = [&](i64 t0, i64 t1, const std::string& name, int comm, int tag, int other, int size, int request) {
        run("INSERT INTO MPI_P2P_EVENTS VALUES (" + us(t0) + ", " + us(t1) + ", " + g + ", " + id(name) + ", 1, " + std::to_string(comm) + ", " + std::to_string(tag) + ", " + std::to_string(other) + ", " + std::to_string(size) + ", " + (request ? std::to_string(request) : "NULL") + ")");
    };
    if (rank == 0) {
        message(4000, 4100, "MPI_Send", 11, 7, 1, 65536, 0);
    } else {
        message(3900, 3910, "MPI_Irecv", 11, 7, 0, 65536, 77);
        run("INSERT INTO MPI_START_WAIT_EVENTS VALUES (" + us(3920) + ", " + us(4120) + ", " + g + ", " + id("MPI_Wait") + ", 77)");
    }
    // (In the communicator turned round, rank 0 is 1 and rank 1 is 0: each names the other by its number there.)
    message(4300, 4400, "MPI_Sendrecv", 22, 1, static_cast<int>(rank), 512, 0);
    message(4500, 4600, "MPI_Recv", 11, 9, -1, 0, 0);  // (from any rank)
    run("INSERT INTO MPI_COLLECTIVES_EVENTS VALUES (" + us(4700 + 100 * static_cast<i64>(rank)) + ", " + us(4950) + ", " + g + ", " + id("MPI_Allreduce") + ", 11, NULL, 8, 8, NULL)");
    for (size_t i = 0; i < strings.size(); ++i) run("INSERT INTO StringIds VALUES (" + std::to_string(i) + ", '" + strings[i] + "')");
    return why->empty();
}

void nsys_ranks(const std::string& dir) {
    std::string why;
    const std::string a = dir + "/run_rank0.sqlite", b = dir + "/run_rank1.sqlite";
    if (!nsys_file(a, 0, 0, &why) || !nsys_file(b, 1, 3'000'000, &why)) return check("the exports made", why, "");
    TraceIndex x;
    TraceAbout about;
    if (!read_nsys_files(b, {}, &x, &about, &why)) return check("the exports read", why, "");
    check("what it is, from either rank's file", about.kind + ", " + about.program + " on " + about.host + ", " + about.gpu + ", " + std::to_string(about.ranks) + " ranks, clocks " + std::to_string(about.clocks) + about.broken,
          "Nsight Systems 2026.5.2, halo on 2 machines, Test GPU, 2 ranks, clocks 2");
    check("counts", std::to_string(about.api) + " " + std::to_string(about.dispatches) + " " + std::to_string(about.copies) + " " + std::to_string(about.markers) + " " + std::to_string(about.samples) + " " + std::to_string(about.messages) + " " + std::to_string(about.collectives), "19 2 2 4 4 3 1");
    const std::string all = tree(x), r0 = "Rank 0 \xC2\xB7 halo 4000 \xC2\xB7 node0", gpu = "/GPU 0 \xC2\xB7 Test GPU";
    for (const std::string& t : std::initializer_list<std::string>{"|" + r0 + "/Main thread 4000|", "|" + r0 + "/NVTX \xC2\xB7 Main thread 4000|", "|" + r0 + "/cuda-worker 4001|", "|" + r0 + "/CPU samples \xC2\xB7 Main thread 4000|", "|" + r0 + gpu + "|", "|GPU 0 \xC2\xB7 Test GPU/Stream 7|", "|GPU 0 \xC2\xB7 Test GPU/Host to device|", "|GPU 0 \xC2\xB7 Test GPU/Device memory in use (bytes)|", "|node0/GPU 0 metrics \xC2\xB7 Test GPU|", "|GPU 0 metrics \xC2\xB7 Test GPU/GPU Active [Throughput %]|"})
        check("a track " + t, ("|" + all).find(t) != std::string::npos);
    check("the wall clock's times", about.wall_clock && x.start() == static_cast<u64>(kEpoch));
    // The same moment of the run on both ranks, whose nsys started 3 ms apart.
    check("a kernel on rank 0", said(x, span(x, "Rank 0 ", "void halo::sweep<float>(float *, int)")), "1700+2000 grid 64\xC3\x97" "64\xC3\x97" "1 \xC2\xB7 block 256\xC3\x97" "1\xC3\x97" "1 \xC2\xB7 24 registers \xC2\xB7 shared 2 KB");
    check("and on rank 1, on the same clock", said(x, span(x, "Rank 1 ", "void halo::sweep<float>(float *, int)")).substr(0, 9), "1700+2000");
    check("a kernel joined to its own rank's launch", joined(x, span(x, "Rank 1 ", "void halo::sweep<float>(float *, int)")), "Rank 1 cudaLaunchKernel; ");
    check("a copy: from where to where, its size and speed", said(x, span(x, "Rank 0 ", "Host to device 7.629 MB")), "650+1000 Pinned \xE2\x86\x92 Device \xC2\xB7 7.629 MB \xC2\xB7 stream 7 \xC2\xB7 8 GB/s");
    check("a call without the version in its name, joined to its copy", joined(x, span(x, "Rank 0 ", "cuMemcpyHtoDAsync_v2")), "Rank 0 Host to device 7.629 MB; ");
    check("a call that failed", said(x, span(x, "Rank 0 ", "cudaMemAlloc")), "5000+100 CUDA API \xC2\xB7 returned 2");
    check("OpenACC's: its function and line", said(x, span(x, "Rank 0 ", "acc_ev_enqueue_launch_start")), "780+80 OpenACC \xC2\xB7 in sweep_acc @/work/halo.c:42");
    check("a table this reader was not told of", said(x, span(x, "Rank 0 ", "futureCall")), "0+20 Future api");
    check("NVTX: its domain and payload", said(x, span(x, "Rank 0 ", "step")), "500+5500 NVTX \xC2\xB7 solver \xC2\xB7 payload 1");
    check("CPU samples, each until the next", said(x, span(x, "Rank 0 ", "setup")) + " | " + said(x, span(x, "Rank 0 ", "memcpy")), "200+200 CPU sample \xC2\xB7 in /work/halo | 400+1000 CPU sample \xC2\xB7 in /lib/libc.so.6");
    check("a send", said(x, span(x, "Rank 0 ", "MPI_Send")), "4000+100 MPI \xC2\xB7 to rank 1 \xC2\xB7 64 KB \xC2\xB7 tag 7");
    check("joined to its receive on the other rank, and the wait for it", joined(x, span(x, "Rank 0 ", "MPI_Send")), "Rank 1 MPI_Irecv; Rank 1 MPI_Wait; ");
    check("a swap, its peer's rank in all", said(x, span(x, "Rank 0 ", "MPI_Sendrecv")), "4300+100 MPI \xC2\xB7 to rank 1 \xC2\xB7 512 B \xC2\xB7 tag 1");
    check("both ways", joined(x, span(x, "Rank 0 ", "MPI_Sendrecv")), "Rank 1 MPI_Sendrecv; ");
    check("a receive from any rank joined to none", said(x, span(x, "Rank 0 ", "MPI_Recv")) + joined(x, span(x, "Rank 0 ", "MPI_Recv")), "4500+100 MPI \xC2\xB7 from any rank \xC2\xB7 0 B \xC2\xB7 tag 9");
    check("a collective", joined(x, span(x, "Rank 1 ", "MPI_Allreduce")), "Rank 0 MPI_Allreduce; ");
    for (u32 t = 0; t < x.tracks().size(); ++t)
        if (x.tracks()[t].name == "Device memory in use (bytes)") {
            check("memory in use: allocations less frees", x.samples(t).size() == 2 && x.samples(t)[1].second == 3072);
            break;
        }

    // Another run's file of the same kind of name is left out: it is of another time.
    check("a later run made", nsys_file(dir + "/run_rank2.sqlite", 0, 3'600'000'000'000, &why));
    TraceIndex y;
    TraceAbout two;
    check("a later run's file not taken for a rank", read_nsys_files(a, {}, &y, &two, &why) && two.ranks == 2 && two.broken.empty());
    // One not a database is said, the rest shown.
    spill(dir + "/run_rank3.sqlite", "no database");
    TraceIndex z;
    TraceAbout three;
    check("a rank's file that is no export: said", read_nsys_files(a, {}, &z, &three, &why) && three.ranks == 2 && three.broken.starts_with("run_rank3.sqlite: "));
}

void names() {
    const std::vector<std::string> in{"a.sqlite", "run_rank10.sqlite", "run_rank2.sqlite", "run_rank2.nsys-rep", "run_rank02x.sqlite", "report1.sqlite", "report2.sqlite"};
    auto of = [&](const std::string& n) {
        std::string out;
        for (const std::string& s : nsys_rank_names(in, n)) out += s + " ";
        return out;
    };
    check("ranks by their numbers", of("run_rank2.sqlite"), "run_rank2.sqlite run_rank10.sqlite ");
    check("nsys's own names, one run after another", of("report1.sqlite"), "report1.sqlite ");
    check("a name with no number", of("a.sqlite"), "a.sqlite ");
}

// Messages between two ranks matched in the order they were posted, tag by
// tag, whichever is read first; one with no other end joined to nothing.
void links() {
    RankLinks l(1000);
    const u64 s1 = l.fresh(), s2 = l.fresh(), s3 = l.fresh(), r2 = l.fresh(), r1 = l.fresh(), lone = l.fresh();
    l.send({0, 0, 1, 5, 20, s2}), l.send({0, 0, 1, 5, 10, s1}), l.send({0, 0, 1, 6, 5, s3});
    l.receive({0, 0, 1, 5, 40, r2}), l.receive({0, 0, 1, 5, 30, r1}), l.receive({1, 0, 1, 6, 1, lone});
    check("two matched", l.match() == 2);
    const std::vector<u64> to = l.joined();
    auto at = [&](u64 id) { return to[id - 1000]; };
    check("in their order", at(s1) == at(r1) && at(s2) == at(r2) && at(s1) != at(s2) && at(s1));
    check("one of another tag or communicator with none", at(s3) == 0 && at(lone) == 0);
}

int show(const std::string& path) {
    TraceIndex x;
    TraceAbout a;
    std::string why;
    const auto from = std::chrono::steady_clock::now();
    if (!read_trace_file(path, {}, &x, &a, &why)) return std::printf("not read: %s\n", why.c_str()), 1;
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
    std::printf("%s | %s | %s | %s | %u ranks, %llu messages, %llu collectives, %zu spans, %.3f ms | %s\nread in %.2f s, %zu MB\n", a.kind.c_str(), a.program.c_str(), a.host.c_str(), a.gpu.c_str(), a.ranks, static_cast<unsigned long long>(a.messages), static_cast<unsigned long long>(a.collectives),
                x.spans().size(), static_cast<double>(x.length()) / 1e6, a.broken.c_str(), s, x.memory() >> 20);
    for (u32 t = 0; t < x.tracks().size() && t < 200; ++t) {
        std::printf("%s%s (%u rows)\n", x.tracks()[t].parent < 0 ? "" : "  ", x.tracks()[t].name.c_str(), x.tracks()[t].rows);
        for (u32 r = 0, n = 0; r < x.tracks()[t].rows; ++r)
            for (const u32 k : x.row(t, r)) {
                if (n++ == 12) break;
                const TraceSpan& sp = x.spans()[k];
                std::printf("      %u %llu %llu %s | %s | corr %llu\n", r, static_cast<unsigned long long>(sp.t0), static_cast<unsigned long long>(sp.t1), x.name_of(sp.name).c_str(), x.detail_of(sp.detail).c_str(), static_cast<unsigned long long>(sp.corr));
            }
    }
    return 0;
}

// ------------------------------------------------------- rocpd

// A trace with more rows than are asked for: what was left out is said.
void rocpd_cut(const std::string& dir) {
    std::string why;
    const std::string path = dir + "/results.db";
    spill(path, "");
    const auto db = SqlDb::open_file(path, &why, true);
    if (!db) return check("a rocpd trace made", false);
    for (const char* sql : {"CREATE TABLE rocpd_metadata (tag TEXT, value TEXT)", "INSERT INTO rocpd_metadata VALUES ('schema_version', '3')",
                            "CREATE TABLE regions (category TEXT, name TEXT, pid INTEGER, tid INTEGER, start INTEGER, \"end\" INTEGER, stack_id INTEGER, line_info TEXT)",
                            "INSERT INTO regions VALUES ('HIP_RUNTIME_API', 'hipMalloc', 1, 1, 100, 200, 1, '{}'), ('HIP_RUNTIME_API', 'hipFree', 1, 1, 300, 400, 2, '{}'), ('HIP_RUNTIME_API', 'hipInit', 1, 1, 500, 600, 3, '{}')"}) {
        SqlSaid s;
        db->ask(sql, 1, {}, "", true, &s);
        if (!s.why.empty()) std::printf("%s in %s\n", s.why.c_str(), sql);
    }
    for (const u64 most : {2, 3}) {
        TraceIndex x;
        TraceAbout a;
        check("a rocpd trace read", read_rocpd_trace(*db, {}, &x, &a, &why, most));
        check("its calls", std::to_string(a.api), std::to_string(most));
        check("what was left out", a.said, most == 2 ? "cut at 2 rows: regions" : "");
    }
}

}  // namespace

// Each reader asked to stop as it reads: it does, and says so, whatever it
// had read by then (a trace of gigabytes, closed before it had opened).
void stopped() {
    std::stop_source asked;
    asked.request_stop();
    const std::stop_token stop = asked.get_token();
    constexpr int kMany = 5000;
    std::string chrome = "[{\"ph\":\"X\",\"pid\":1,\"tid\":1,\"ts\":0,\"dur\":1,\"name\":\"a\"}", csv = "\"Domain\",\"Function\",\"Process_Id\",\"Thread_Id\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n";
    std::string calls, usage, packets;
    for (int i = 1; i < kMany; ++i) {
        chrome += ",{\"ph\":\"X\",\"pid\":1,\"tid\":1,\"ts\":" + std::to_string(i) + ",\"dur\":1,\"name\":\"a\"}";
        csv += "\"HIP_RUNTIME_API\",\"hipInit\",1,1," + std::to_string(i) + "," + std::to_string(i * 10) + "," + std::to_string(i * 10 + 5) + "\n";
        calls += "2901  " + std::to_string(1797877327 + i) + ".385125 close(3) = 0 <0.000097>\n";
        usage += "10:10:10.123456  close  F=3   0.000005   prog.1234\n";
        // (TrackEvent, an instant named "a": { timestamp 1; track_event { type 3, name "a" } })
        packets += std::string("\x0a\x0a\x40\x01\x5a\x06\x48\x03\xba\x01\x01\x61", 12);
    }
    chrome += "]";
    const auto said = [&](const char* what, auto read) {
        for (const bool stops : {false, true}) {
            TraceIndex x;
            TraceAbout about;
            std::string why;
            const bool ok = read(&x, &about, &why, stops ? stop : std::stop_token{});
            check(std::string(what) + (stops ? ", asked to stop" : ", left to it"), ok ? "read" : why, stops ? "Stopped" : "read");
        }
    };
    said("Chrome's JSON", [&](TraceIndex* x, TraceAbout* about, std::string* why, std::stop_token s) { return read_chrome_trace(std::string_view(chrome), x, about, why, s); });
    said("rocprofv3's CSV", [&](TraceIndex* x, TraceAbout* about, std::string* why, std::stop_token s) { return read_rocprof_csv({{"/r/11/11_hip_api_trace.csv", csv}}, x, about, why, s); });
    said("Perfetto's", [&](TraceIndex* x, TraceAbout* about, std::string* why, std::stop_token s) { return read_perfetto_trace(packets, x, about, why, s); });
    said("strace's", [&](TraceIndex* x, TraceAbout* about, std::string* why, std::stop_token s) { return read_strace(calls, {}, x, about, why, s); });
    said("fs_usage's", [&](TraceIndex* x, TraceAbout* about, std::string* why, std::stop_token s) { return read_fs_usage(usage, {}, x, about, why, s); });
    json::Doc doc;
    check("JSON alone", !doc.parse(chrome, stop));
    check("JSON alone, left to it", doc.parse(chrome));
}

int main(int argc, char** argv) {
    const std::string what = argc > 1 ? argv[1] : "";
    if (what == "show" && argc == 3) return show(argv[2]);
    if (argc > 1) kChunk = 1 << 18;
    if (what == "otf2" && argc == 5) return write(scorep(static_cast<u32>(std::atoi(argv[3])), static_cast<u32>(std::atoi(argv[4]))), argv[2]), 0;
    if (what == "make" && argc == 3) {
        std::string why;
        const std::string dir = argv[2];
        write(scorep(4, 6), dir + "/scorep");
        if (!nsys_file(dir + "/run_rank0.sqlite", 0, 0, &why) || !nsys_file(dir + "/run_rank1.sqlite", 1, 3'000'000, &why)) return std::printf("%s\n", why.c_str()), 1;
        return 0;
    }
    links();
    names();
    otf2_ranks(false);
    otf2_ranks(true);
    otf2_not_whole();
    stopped();
    const char* tmp = std::getenv("TMPDIR");
    const std::string dir = std::string(tmp ? tmp : "/tmp") + "/ranktrace-" + std::to_string(::getpid());
    std::filesystem::create_directories(dir);
    nsys_ranks(dir);
    rocpd_cut(dir);
    std::filesystem::remove_all(dir);
    std::printf("%s\n", failed ? "FAILED" : "ok");
    return failed != 0;
}
