// An OTF2 archive into a TraceIndex (tracereaders.hpp): what Score-P, and
// the tools that write its format (TAU, Extrae's converter, APEX), record of
// a program on many ranks. The format is the Open Trace Format 2 library's
// (BSD), read here directly, as its sources describe it:
// - traces.otf2, the anchor: "OTF2", its versions, the size of the chunks
//   the other files are cut into, how they are kept, who wrote it;
// - traces.def, the definitions every location shares: strings, regions
//   (functions, with their source), the locations (a rank's threads, a
//   GPU's streams), groups and communicators, metrics, the clock;
// - traces/N.evt, location N's events, and traces/N.def, its own numbers
//   for the shared definitions and its clock's offsets from the master's.
// A chunk starts with a byte 3, its byte order and two counts; a record is a
// type, a length and its fields, whole numbers without their leading zero
// bytes. A field added by a later version is past those read, and a record
// of a type not known is passed over by its length.
//
// The clocks: every machine's runs its own way, so each location measures its
// offset from the master's now and then; a time between two of these is moved
// by the offset between them (as the library does), so that the ranks' tracks
// line up and a message is not received before it was sent.
//
// A message's two ends are matched by communicator, ranks and tag, in the
// order they were posted, as MPI matches them, and the calls they are in
// joined by a correlation id; a collective's calls on every rank likewise.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <unordered_map>

#include "ranklinks.hpp"
#include "tracereaders.hpp"

namespace blit {

namespace {

constexpr u32 kNone = 0xffffffff;       // (an undefined reference)
constexpr u64 kMostSpans = 20'000'000;  // (the rest are counted as not shown)

// A buffer's records, a chunk after another.
class Records {
public:
    // (`events`: a file of events, where 5 is the time of those after it and 6 their attributes; definitions have records of their own by those numbers.)
    Records(std::string_view b, u64 chunk, bool events) : b_(b), chunk_(chunk), events_(events) {}

    // The next record's type and fields; false at the end (or where it is broken: bad()).
    bool next(u8* type) {
        for (;;) {
            if (record_end_) at_ = record_end_, record_end_ = 0;
            if (at_ >= end_ && !open_chunk()) return false;
            const u8 t = byte();
            if (t == 0) {  // (the rest of the chunk is empty)
                at_ = end_;
                continue;
            }
            if (t == 1 || t == 2) return false;  // (the buffer's or the file's end)
            if (t == 5 && events_) {
                time_ = full64();
                if (bad_) return false;
                continue;
            }
            const size_t at = at_;
            const bool one = events_ && singleton(t);
            u64 n = byte();
            if (n == 255) n = one ? 0 : full64();
            if (bad_ || n > end_ - at_) return bad_ = true, false;
            record_end_ = at_ + n;
            if (one) at_ = at;
            if (t == 6 && events_) continue;  // (attributes of the event after it)
            *type = t;
            return true;
        }
    }
    bool bad() const { return bad_; }
    u64 time() const { return time_; }

    // The record's fields, in turn (0 past its end: a field an older version did not have).
    u8 byte() { return at_ < limit() ? static_cast<u8>(b_[at_++]) : (fault(), u8{0}); }
    u64 full64() {
        if (limit() - at_ < 8) return at_ = limit(), fault(), 0;
        return raw(8);
    }
    double real() {
        const u64 v = full64();
        double d;
        std::memcpy(&d, &v, sizeof d);
        return d;
    }
    // (packed: how many bytes, then those; 0xff, the largest there is: undefined)
    u64 u() {
        if (at_ >= limit()) return 0;
        const u8 n = static_cast<u8>(b_[at_++]);
        if (n == 0) return 0;
        if (n == 0xff) return ~0ull;
        if (n > 8 || n > limit() - at_) return bad_ = true, 0;
        return raw(n);
    }
    u32 u4() {
        const u64 v = u();
        return v > kNone ? kNone : static_cast<u32>(v);
    }
    std::string_view string() {
        const size_t z = b_.substr(0, limit()).find('\0', at_);
        if (z == std::string_view::npos) return bad_ = true, std::string_view();
        const std::string_view s = b_.substr(at_, z - at_);
        at_ = z + 1;
        return s;
    }
    bool more() const { return at_ < limit(); }

private:
    // The events whose record is one packed number and no length before it:
    // Enter, Leave, MpiIsendComplete, MpiIrecvRequest, MpiRequestTest,
    // MpiRequestCancelled, OmpFork, OmpTaskCreate, ...Switch, ...Complete
    // (there will be no others, its authors say).
    static bool singleton(u8 t) { return t == 12 || t == 13 || t == 16 || t == 17 || t == 20 || t == 21 || t == 24 || (t >= 28 && t <= 30); }
    size_t limit() const { return record_end_ ? record_end_ : end_; }
    void fault() {
        if (!record_end_) bad_ = true;  // (in a record: a field it does not have)
    }
    u64 raw(size_t n) {
        u64 v = 0;
        for (size_t i = 0; i < n; ++i) {
            const u64 c = static_cast<u8>(b_[at_ + i]);
            v |= c << 8 * (big_ ? n - 1 - i : i);
        }
        at_ += n;
        return v;
    }
    bool open_chunk() {
        if (next_ >= b_.size() || !chunk_) return false;
        at_ = next_, end_ = std::min<u64>(b_.size(), next_ + chunk_);
        next_ = end_;
        if (end_ - at_ < 18 || b_[at_] != 3) return bad_ = true, false;
        const u8 order = static_cast<u8>(b_[at_ + 1]);
        if (order != 0x42 && order != 0x23) return bad_ = true, false;
        big_ = order == 0x23;
        at_ += 18;
        return true;
    }
    std::string_view b_;
    u64 chunk_ = 0;
    size_t at_ = 0, end_ = 0, next_ = 0, record_end_ = 0;
    u64 time_ = 0;
    bool events_ = false, big_ = false, bad_ = false;
};

struct Anchor {
    u64 event_chunk = 0, def_chunk = 0;
    std::string creator, machine;
};

bool read_anchor(std::string_view b, Anchor* a, std::string* why) {
    size_t at = 2;
    bool cut = false;
    const bool big = b.size() > 1 && static_cast<u8>(b[1]) == 0x23;
    auto number = [&](size_t n) {
        u64 v = 0;
        if (b.size() - at < n) return cut = true, v;
        for (size_t i = 0; i < n; ++i) v |= static_cast<u64>(static_cast<u8>(b[at + i])) << 8 * (big ? n - 1 - i : i);
        at += n;
        return v;
    };
    auto string = [&]() -> std::string {
        const size_t z = b.find('\0', at);
        if (z == std::string_view::npos) return cut = true, std::string();
        std::string s(b.substr(at, z - at));
        at = z + 1;
        return s;
    };
    string();
    number(1), number(1), number(3);  // the anchor's version, the trace's, the library's
    a->event_chunk = number(8), a->def_chunk = number(8);
    const u64 kept = number(1), packed = number(1);
    number(8), number(8);
    a->machine = string(), a->creator = string();
    if (cut) return *why = "the anchor file (.otf2) is cut short", false;
    if (kept == 2) return *why = "its events are kept in SIONlib containers, which blit does not read: `otf2-print` reads them, or record with SCOREP_TRACING_USE_SION=false", false;
    if (kept != 1) return *why = "it was recorded without files for its events", false;
    if (packed == 2) return *why = "its files are packed with zlib, as only an early OTF2 did, and blit does not read them", false;
    return true;
}

struct Region {
    u32 name = kNone, canonical = kNone, file = kNone, line = 0;
    u8 paradigm = 0;
};
struct Group {
    u8 type = 0, paradigm = 0;
    u32 flags = 0;
    std::vector<u64> members;
};
struct Comm {
    u32 group = kNone, other = kNone;  // (an intercommunicator's two)
};
struct Location {
    u64 id = 0;
    u32 name = kNone, process = kNone;
    u8 type = 0;
};
struct Process {
    u32 name = kNone, node = kNone, creator = kNone;
    u8 type = 0;
};
struct Member {
    u32 name = kNone, unit = kNone;
    u8 value = 0, base = 0;
    i64 exponent = 0;
};
struct Context {
    u32 region = kNone, place = kNone, parent = kNone;
};

struct Defs {
    std::unordered_map<u32, std::string> strings;
    std::unordered_map<u32, Region> regions;
    std::unordered_map<u32, Group> groups;
    std::unordered_map<u32, Comm> comms, windows;  // (a window's: its communicator, as `group`)
    std::vector<Location> locations;
    std::map<u32, Process> processes;
    std::unordered_map<u32, std::pair<u32, u32>> nodes;  // name, parent
    std::unordered_map<u32, Member> members;
    std::unordered_map<u32, std::vector<u32>> classes;
    std::unordered_map<u32, u32> instances;  // a metric instance's class
    std::unordered_map<u32, Context> contexts;
    std::unordered_map<u32, std::pair<u32, u32>> places;  // file, line
    std::unordered_map<u32, u32> parameters;              // their names
    std::unordered_map<u32, u32> io_files, io_handles;    // their names; a handle's file or name
    std::unordered_map<u64, u32> process_of;              // a location's
    std::unordered_map<u8, std::vector<u64>> rank_locations;  // a paradigm's ranks
    u64 resolution = 1'000'000'000, offset = 0, realtime = ~0ull;

    u64 wall() const { return realtime == ~0ull ? 0 : realtime; }  // (when the clock's zero was, Unix ns; 0 not kept)
    const std::string& string(u32 id) const {
        static const std::string none;
        const auto it = strings.find(id);
        return it == strings.end() ? none : it->second;
    }
};

bool read_defs(std::string_view b, u64 chunk, Defs* d, std::string* why) {
    Records r(b, chunk, false);
    u8 type = 0;
    while (r.next(&type)) {
        switch (type) {
            case 5: {  // ClockProperties: resolution, global offset, length, real time
                d->resolution = r.u(), d->offset = r.u();
                r.u();
                d->realtime = r.more() ? r.u() : ~0ull;
                break;
            }
            case 10: {
                const u32 self = r.u4();
                d->strings[self] = std::string(r.string());
                break;
            }
            case 12: {  // SystemTreeNode: name, class, parent
                const u32 self = r.u4(), name = r.u4();
                r.u4();
                d->nodes[self] = {name, r.u4()};
                break;
            }
            case 13: {  // LocationGroup: name, type, node, creating group
                const u32 self = r.u4();
                Process p;
                p.name = r.u4(), p.type = r.byte(), p.node = r.u4();
                p.creator = r.more() ? r.u4() : kNone;
                d->processes[self] = p;
                break;
            }
            case 14: {  // Location: name, type, events, group
                Location l;
                l.id = r.u(), l.name = r.u4(), l.type = r.byte();
                r.u();
                l.process = r.u4();
                d->locations.push_back(l);
                break;
            }
            case 15: {  // Region: name, description, type, file, begin, end, canonical name, role, paradigm, flags
                const u32 self = r.u4();
                Region g;
                g.name = r.u4();
                r.u4(), r.byte();
                g.file = r.u4(), g.line = r.u4();
                r.u4();
                g.canonical = r.u4();
                r.byte();
                g.paradigm = r.byte();
                d->regions[self] = g;
                break;
            }
            case 18: {  // Group: name, (type), members, type, paradigm, flags
                const u32 self = r.u4();
                Group g;
                r.u4(), r.byte();
                const u32 n = r.u4();
                for (u32 i = 0; i < n && r.more(); ++i) g.members.push_back(r.u());
                g.type = r.byte(), g.paradigm = r.byte(), g.flags = r.u4();
                if (g.type == 4) d->rank_locations[g.paradigm] = g.members;
                d->groups[self] = std::move(g);
                break;
            }
            case 19: {  // MetricMember: name, description, type, mode, value type, base, exponent, unit
                const u32 self = r.u4();
                Member m;
                m.name = r.u4();
                r.u4(), r.byte(), r.byte();
                m.value = r.byte(), m.base = r.byte(), m.exponent = static_cast<i64>(r.u()), m.unit = r.u4();
                d->members[self] = m;
                break;
            }
            case 20: {  // MetricClass: its members
                const u32 self = r.u4();
                const u8 n = r.byte();
                std::vector<u32>& of = d->classes[self];
                for (u32 i = 0; i < n; ++i) of.push_back(r.u4());
                break;
            }
            case 21: {
                const u32 self = r.u4();
                d->instances[self] = r.u4();
                break;
            }
            case 22: {  // Comm: name, group
                const u32 self = r.u4();
                r.u4();
                d->comms[self].group = r.u4();
                break;
            }
            case 23: {
                const u32 self = r.u4();
                d->parameters[self] = r.u4();
                break;
            }
            case 24: {  // RmaWin: name, comm
                const u32 self = r.u4();
                r.u4();
                d->windows[self].group = r.u4();
                break;
            }
            case 33: {
                const u32 self = r.u4(), file = r.u4();
                d->places[self] = {file, r.u4()};
                break;
            }
            case 34: {  // CallingContext: region, place, parent
                const u32 self = r.u4();
                Context c;
                c.region = r.u4(), c.place = r.u4(), c.parent = r.u4();
                d->contexts[self] = c;
                break;
            }
            case 38:
            case 39: {  // IoRegularFile, IoDirectory
                const u32 self = r.u4();
                d->io_files[self] = r.u4();
                break;
            }
            case 40: {  // IoHandle: name, file
                const u32 self = r.u4(), name = r.u4(), file = r.u4();
                const auto f = d->io_files.find(file);
                d->io_handles[self] = f == d->io_files.end() ? name : f->second;
                break;
            }
            case 43: {  // InterComm: name, group A, group B
                const u32 self = r.u4();
                r.u4();
                Comm& c = d->comms[self];
                c.group = r.u4(), c.other = r.u4();
                break;
            }
            default: break;
        }
        if (r.bad()) break;
    }
    if (r.bad()) return *why = "its definitions (.def) are damaged", false;
    for (const Location& l : d->locations) d->process_of[l.id] = l.process;
    if (!d->resolution) d->resolution = 1'000'000'000;
    return true;
}

// One location's own numbers, and its clock.
struct Local {
    struct Offset {
        u64 at = 0;
        i64 by = 0;
    };
    std::vector<Offset> offsets;
    std::unordered_map<u64, u64> map[16];

    u32 of(u8 kind, u64 id) const {
        if (kind < 16)
            if (const auto it = map[kind].find(id); it != map[kind].end()) id = it->second;
        return id > kNone ? kNone : static_cast<u32>(id);
    }
};
enum Mapped : u8 { kString = 0, kRegion = 3, kMetric = 5, kComm = 6, kParameter = 7, kWindow = 8, kContext = 10, kHandle = 13 };

bool read_local(std::string_view b, u64 chunk, Local* l) {
    Records r(b, chunk, false);
    u8 type = 0;
    while (r.next(&type)) {
        if (type == 5) {  // MappingTable: what it maps, then how many, dense (0: the numbers in turn) or in pairs
            const u8 kind = r.byte();
            const u64 n = r.u();
            const u8 pairs = r.byte();
            for (u64 i = 0; i < n && r.more(); ++i) {
                const u64 from = pairs ? r.u() : i, to = r.u();
                if (kind < 16) l->map[kind][from] = to;
            }
        } else if (type == 6) {  // ClockOffset: when, by how much
            Local::Offset o;
            o.at = r.full64(), o.by = static_cast<i64>(r.u());
            l->offsets.push_back(o);
        }
    }
    std::ranges::stable_sort(l->offsets, {}, &Local::Offset::at);
    return !r.bad();
}

// A location's times on the master's clock.
class Clock {
public:
    Clock(const std::vector<Local::Offset>& o, const Defs& d) : o_(o), d_(d) {}
    u64 ns(u64 t) {
        if (o_.size() > 1) {
            while (k_ + 2 < o_.size() && t > o_[k_ + 1].at) ++k_;
            const Local::Offset &a = o_[k_], &b = o_[k_ + 1];
            const double slope = b.at > a.at ? static_cast<double>(b.by - a.by) / static_cast<double>(b.at - a.at) : 0;
            const double since = t >= a.at ? static_cast<double>(t - a.at) : -static_cast<double>(a.at - t);
            t += static_cast<u64>(a.by + static_cast<i64>(std::rint(slope * since)));
        } else if (o_.size() == 1) {
            t += static_cast<u64>(o_[0].by);
        }
        t = t > d_.offset ? t - d_.offset : 0;
        if (d_.resolution == 1'000'000'000) return t + d_.wall();
        const u64 whole = t / d_.resolution, rest = t % d_.resolution;
        return d_.wall() + whole * 1'000'000'000 + static_cast<u64>(static_cast<double>(rest) * 1e9 / static_cast<double>(d_.resolution));
    }

private:
    const std::vector<Local::Offset>& o_;
    const Defs& d_;
    size_t k_ = 0;
};

const char* paradigm_name(u8 p) {
    static constexpr const char* kNames[] = {nullptr, "User", "Compiler", "OpenMP", "MPI", "CUDA", "Score-P", "pthread", "HMPP", "OmpSs", "Hardware", "GASPI", "UPC", "SHMEM", "Windows thread", "Qt thread", "ACE thread", "TBB thread", "OpenACC", "OpenCL", "MTAPI", "Sampling", "none", "HIP", "Kokkos", "OpenMP target"};
    return p < std::size(kNames) ? kNames[p] : nullptr;
}

const char* collective_name(u8 op) {
    static constexpr const char* kNames[] = {"Barrier", "Bcast", "Gather", "Gatherv", "Scatter", "Scatterv", "Allgather", "Allgatherv", "Alltoall", "Alltoallv", "Alltoallw", "Allreduce", "Reduce", "Reduce_scatter", "Scan", "Exscan", "Reduce_scatter_block", "Create handle", "Destroy handle", "Allocate", "Deallocate", "Create handle and allocate", "Destroy handle and deallocate"};
    return op < std::size(kNames) ? kNames[op] : "Collective";
}

std::string bytes_text(u64 n) {
    char b[32];
    if (n >= (1ull << 30)) std::snprintf(b, sizeof b, "%.1f GB", static_cast<double>(n) / (1ull << 30));
    else if (n >= (1ull << 20)) std::snprintf(b, sizeof b, "%.1f MB", static_cast<double>(n) / (1ull << 20));
    else if (n >= 1024) std::snprintf(b, sizeof b, "%.1f KB", static_cast<double>(n) / 1024.0);
    else std::snprintf(b, sizeof b, "%llu B", static_cast<unsigned long long>(n));
    return b;
}

// What a call was found to do as its events went by, said when it ends.
struct Call {
    u32 name = 0;            // TraceIndex's
    u64 t0 = 0;
    u32 region = kNone;      // (or a context's)
    u32 context = kNone;
    u32 place = 0;
    u64 link = 0;            // its number among those joined (0: none)
    u32 sent = 0, received = 0;
    u64 sent_bytes = 0, received_bytes = 0;
    u32 to = kNone, from = kNone;  // (processes: kNone - 1, several)
    std::string said;
};

class Reader {
public:
    Reader(const Defs& d, TraceIndex* out, TraceAbout* about) : d_(d), out_(*out), about_(*about) {
        // The ranks, each a group of tracks; what a rank started (a GPU's streams) under it.
        for (const auto& [id, p] : d.processes) order_[id] = static_cast<u32>(order_.size());
    }

    bool location(const Location& l, const Local& local, std::string_view events, u64 chunk, std::stop_token stop);
    u32 ranks() const {
        size_t most = 0;
        for (const auto& [p, of] : d_.rank_locations) most = std::max(most, of.size());
        return static_cast<u32>(most);
    }
    std::vector<u64> joins() {
        links_.match();
        return links_.joined();
    }

private:
    u32 process(u32 id) {
        if (const auto it = tracks_.find(id); it != tracks_.end()) return it->second;
        const auto p = d_.processes.find(id);
        std::string name = p == d_.processes.end() ? std::string() : d_.string(p->second.name);
        if (name.empty()) name = "Process " + std::to_string(id);
        i32 parent = -1;
        if (p != d_.processes.end() && p->second.creator != kNone && p->second.creator != id && d_.processes.contains(p->second.creator) && ++nesting_ < 8) {
            parent = static_cast<i32>(process(p->second.creator));
        } else if (p != d_.processes.end()) {
            if (const auto n = d_.nodes.find(p->second.node); n != d_.nodes.end() && n->second.second != kNone && !d_.string(n->second.first).empty()) name += " \xC2\xB7 " + d_.string(n->second.first);
        }
        nesting_ = 0;
        return tracks_[id] = out_.track(name, parent, TraceKind::kGroup, parent < 0 ? order_[id] : 500 + order_[id]);
    }
    // The process that is rank r of a communicator, seen from process `me`.
    u32 rank(u32 comm, u32 r, u32 me) {
        const auto c = d_.comms.find(comm);
        if (c == d_.comms.end()) return kNone;
        u32 group = c->second.group;
        if (c->second.other != kNone && holds(group, me)) group = c->second.other;  // (between two groups: a rank is one of the other's)
        return member(group, r);
    }
    u32 member(u32 group, u64 r) const {
        const auto g = d_.groups.find(group);
        if (g == d_.groups.end() || r >= g->second.members.size()) return kNone;
        u64 m = g->second.members[r];
        if (g->second.type == 7) return m > kNone ? kNone : static_cast<u32>(m);  // (processes themselves)
        if (g->second.type == 5 && !(g->second.flags & 1)) {  // (each a place in the paradigm's list of ranks)
            const auto w = d_.rank_locations.find(g->second.paradigm);
            if (w == d_.rank_locations.end() || m >= w->second.size()) return kNone;
            m = w->second[m];
        }
        const auto p = d_.process_of.find(m);
        return p == d_.process_of.end() ? kNone : p->second;
    }
    bool holds(u32 group, u32 process) {
        auto [it, fresh] = held_.try_emplace(group);
        if (fresh)
            if (const auto g = d_.groups.find(group); g != d_.groups.end())
                for (size_t i = 0; i < g->second.members.size(); ++i) it->second[member(group, i)] = true;
        return it->second.contains(process);
    }
    std::string process_name(u32 id) const {
        const auto p = d_.processes.find(id);
        const std::string name = p == d_.processes.end() ? std::string() : d_.string(p->second.name);
        return id == kNone ? std::string("a rank not known") : name.empty() ? "process " + std::to_string(id) : name;
    }
    u32 region_name(u32 id) {
        if (const auto it = names_.find(id); it != names_.end()) return it->second;
        const auto g = d_.regions.find(id);
        std::string name = g == d_.regions.end() ? std::string() : d_.string(g->second.name);
        if (name.empty() && g != d_.regions.end()) name = d_.string(g->second.canonical);
        return names_[id] = out_.name(name.empty() ? "region " + std::to_string(id) : name);
    }
    u32 place(u32 file, u32 line) {
        if (file == kNone || !line) return 0;
        const u64 key = static_cast<u64>(file) << 32 | line;
        if (const auto it = placed_.find(key); it != placed_.end()) return it->second;
        const std::string& f = d_.string(file);
        return placed_[key] = f.empty() ? 0 : out_.name(f + ":" + std::to_string(line));
    }
    Call call_of(u32 region, u64 t) {
        Call c;
        c.t0 = t, c.region = region, c.name = region_name(region);
        if (const auto g = d_.regions.find(region); g != d_.regions.end()) c.place = place(g->second.file, g->second.line);
        return c;
    }
    void end(u32 track, const Call& c, u64 t1) {
        if (about_.spans >= kMostSpans) return void(++about_.skipped);
        ++about_.spans;
        std::string detail;
        auto say = [&](const std::string& s) { detail += (detail.empty() ? "" : " \xC2\xB7 ") + s; };
        if (const auto g = d_.regions.find(c.region); g != d_.regions.end())
            if (const char* p = paradigm_name(g->second.paradigm)) say(p);
        if (c.sent) say(messages(c.sent, "to ", c.to) + ", " + bytes_text(c.sent_bytes));
        if (c.received) say(messages(c.received, "from ", c.from) + ", " + bytes_text(c.received_bytes));
        if (!c.said.empty()) say(c.said);
        out_.span_of_names(track, c.t0, std::max(t1, c.t0), c.name, c.link, out_.detail(std::move(detail)), c.place);
    }
    std::string messages(u32 n, const char* way, u32 who) const {
        if (n == 1) return way + process_name(who);
        const std::string of = std::to_string(n) + " messages ";
        return of + way + (who == kNone - 1 ? std::string("several ranks") : process_name(who));
    }
    void message(std::vector<Call>& stack, bool sent, u32 comm, u32 peer, u32 tag, u64 bytes, u32 me, u64 posted) {
        const u32 other = rank(comm, peer, me);
        if (sent) ++about_.messages;
        if (stack.empty()) return;
        Call& c = stack.back();
        if (!c.link) c.link = links_.fresh();
        (sent ? c.sent : c.received)++;
        (sent ? c.sent_bytes : c.received_bytes) += bytes;
        u32& who = sent ? c.to : c.from;
        who = (sent ? c.sent : c.received) == 1 || who == other ? other : kNone - 1;
        if (other == kNone) return;
        const RankLinks::End e{comm, sent ? me : other, sent ? other : me, tag, posted, c.link};
        if (sent) links_.send(e);
        else links_.receive(e);
    }

    const Defs& d_;
    TraceIndex& out_;
    TraceAbout& about_;
    std::unordered_map<u32, u32> tracks_, order_, names_;
    std::unordered_map<u64, u32> placed_;
    std::unordered_map<u32, std::unordered_map<u32, bool>> held_;
    RankLinks links_;
    int nesting_ = 0;
};

bool Reader::location(const Location& l, const Local& local, std::string_view events, u64 chunk, std::stop_token stop) {
    const u32 group = process(l.process);
    const std::string own = d_.string(l.name).empty() ? "Location " + std::to_string(l.id) : d_.string(l.name);
    const u32 at = static_cast<u32>(l.id & 0xfffff);
    u32 track = kNone;
    auto calls = [&] {
        if (track == kNone) track = out_.track(own, static_cast<i32>(group), l.type == 2 ? TraceKind::kQueue : TraceKind::kThread, at * 4);
        return track;
    };
    u32 moved = kNone, io = kNone;
    std::unordered_map<u64, u32> counters;

    Clock clock(local.offsets, d_);
    std::vector<Call> stack;
    std::unordered_map<u64, u64> posted;                    // a receive's request: when it was asked for
    struct Probe {
        u32 from = 0, comm = 0, tag = 0;
        u64 time = 0;
    };
    std::unordered_map<u64, Probe> probed;                  // by the message's number
    std::unordered_map<u64, u64> asked;                     // a request's message
    std::unordered_map<u64, std::pair<u64, std::string>> transfers, operations;  // by matching id: when it began, what it is
    std::unordered_map<u32, u64> nth;                       // collectives of a communicator so far
    u64 t = 0;
    // (Stacks of calls told whole, as calling contexts: the calls from the outermost to context `c`.)
    auto path_of = [&](u32 c) {
        std::vector<u32> p;
        for (; c != kNone && p.size() < 4096; ) {
            const auto it = d_.contexts.find(c);
            if (it == d_.contexts.end()) break;
            p.push_back(c);
            c = it->second.parent;
        }
        std::ranges::reverse(p);
        return p;
    };
    auto become = [&](const std::vector<u32>& path, size_t kept_most) {
        size_t same = 0;
        while (same < stack.size() && same < path.size() && same < kept_most && stack[same].context == path[same]) ++same;
        while (stack.size() > same) end(calls(), stack.back(), t), stack.pop_back();
        for (size_t i = same; i < path.size(); ++i) {
            const Context& cx = d_.contexts.at(path[i]);
            Call c = call_of(cx.region, t);
            c.context = path[i];
            if (const auto s = d_.places.find(cx.place); s != d_.places.end())
                if (const u32 p = place(s->second.first, s->second.second)) c.place = p;
            stack.push_back(std::move(c));
        }
    };
    auto collective = [&](u8 op, u32 comm, u32 root, u64 sent, u64 received) {
        ++about_.collectives;
        const u64 n = nth[comm]++;
        if (stack.empty()) return;
        Call& c = stack.back();
        if (!c.link) c.link = links_.fresh();
        // (A communicator of one rank's own has the same number on every rank.)
        const auto cm = d_.comms.find(comm);
        const auto g = cm == d_.comms.end() ? d_.groups.end() : d_.groups.find(cm->second.group);
        size_t size = g == d_.groups.end() ? 0 : g->second.members.size();
        if (g != d_.groups.end() && g->second.type != 6) {
            links_.collective(comm, n, c.link);
        } else {
            size = 1;
        }
        c.said = std::string(c.said.empty() ? "" : c.said + ", ") + collective_name(op) + (size ? ", " + std::to_string(size) + (size == 1 ? " rank" : " ranks") : "") + (root < size && root != kNone ? ", root " + std::to_string(root) : "") +
                 (sent ? ", " + bytes_text(sent) + " sent" : "") + (received ? ", " + bytes_text(received) + " received" : "");
    };

    Records r(events, chunk, true);
    u8 type = 0;
    u64 count = 0;
    while (r.next(&type)) {
        if ((++count & 0xffff) == 0 && stop.stop_requested()) return false;
        t = clock.ns(r.time());
        switch (type) {
            case 10: {  // BufferFlush: until when (the tool writing its trace, not the program)
                const u64 until = clock.ns(r.full64());
                Call c;
                c.t0 = t, c.name = out_.name("Trace buffer flushed");
                end(calls(), c, until);
                break;
            }
            case 11: out_.instant(calls(), t, r.byte() == 1 ? "Measurement on" : "Measurement off"); break;
            case 12: stack.push_back(call_of(local.of(kRegion, r.u()), t)); break;
            case 13:
            case 84:
                if (type == 13) {
                    const u32 region = local.of(kRegion, r.u());
                    if (stack.empty() || stack.back().region != region) {  // (a Leave without its Enter, in a trace cut short)
                        ++about_.skipped;
                        break;
                    }
                    end(calls(), stack.back(), t);
                    stack.pop_back();
                }
                break;
            case 14:
            case 15:
            case 18:
            case 19: {  // MpiSend, MpiIsend, MpiRecv, MpiIrecv
                const u32 peer = r.u4(), comm = local.of(kComm, r.u()), tag = r.u4();
                const u64 bytes = r.u();
                u64 when = t;
                if (type == 19)
                    if (const auto p = posted.find(r.u()); p != posted.end()) when = p->second, posted.erase(p);
                message(stack, type < 18, comm, peer, tag, bytes, l.process, when);
                break;
            }
            case 17: posted[r.u()] = t; break;
            case 89: {  // MpiProbe: a message found, received by its own number
                Probe p;
                p.from = r.u4(), p.comm = local.of(kComm, r.u()), p.tag = r.u4(), p.time = t;
                probed[r.u()] = p;
                break;
            }
            case 91: {  // MpiImrecvRequest: the message's number, the request's
                const u64 id = r.u();
                asked[r.u()] = id;
                break;
            }
            case 90:
            case 92: {  // MpiMrecv, MpiImrecv
                u64 id = r.u();
                const u64 bytes = r.u();
                if (type == 92)
                    if (const auto a = asked.find(id); a != asked.end()) id = a->second, asked.erase(a);
                if (const auto p = probed.find(id); p != probed.end()) {
                    message(stack, false, p->second.comm, p->second.from, p->second.tag, bytes, l.process, p->second.time);
                    probed.erase(p);
                }
                break;
            }
            case 21: posted.erase(r.u()); break;  // MpiRequestCancelled
            case 32:
            case 33:
            case 34: {  // ParameterString, ParameterInt, ParameterUnsignedInt
                const auto p = d_.parameters.find(local.of(kParameter, r.u()));
                const u64 v = r.u();
                if (stack.empty() || p == d_.parameters.end()) break;
                std::string& said = stack.back().said;
                said += (said.empty() ? "" : ", ") + d_.string(p->second) + " = " + (type == 32 ? d_.string(local.of(kString, v)) : type == 33 ? std::to_string(static_cast<i64>(v)) : std::to_string(v));
                break;
            }
            case 23:
            case 86: {  // MpiCollectiveEnd, NonBlockingCollectiveComplete
                const u8 op = r.byte();
                const u32 comm = local.of(kComm, r.u()), root = r.u4();
                const u64 sent = r.u(), received = r.u();
                collective(op, comm, root, sent, received);
                break;
            }
            case 31: {  // Metric: an instance or a class, its values' types, the values
                const u32 metric = local.of(kMetric, r.u());
                const u8 n = r.byte();
                u8 types[256];
                for (u32 i = 0; i < n; ++i) types[i] = r.byte();
                const auto in = d_.instances.find(metric);
                const auto cl = d_.classes.find(in == d_.instances.end() ? metric : in->second);
                for (u32 i = 0; i < n && r.more(); ++i) {
                    const u64 bits = r.u();
                    if (cl == d_.classes.end() || i >= cl->second.size()) continue;
                    const auto m = d_.members.find(cl->second[i]);
                    if (m == d_.members.end()) continue;
                    double v = 0;
                    if (types[i] == 10) std::memcpy(&v, &bits, sizeof v);
                    else v = types[i] == 8 ? static_cast<double>(static_cast<i64>(bits)) : static_cast<double>(bits);
                    v *= std::pow(m->second.base == 0 ? 2.0 : 10.0, static_cast<double>(m->second.exponent));
                    const u64 key = static_cast<u64>(metric) << 8 | i;
                    auto c = counters.find(key);
                    if (c == counters.end()) {
                        std::string name = d_.string(m->second.name);
                        if (const std::string& unit = d_.string(m->second.unit); !unit.empty() && unit != "#") name += " (" + unit + ")";
                        if (l.type != 3) name += " \xC2\xB7 " + own;
                        c = counters.emplace(key, out_.track(name, static_cast<i32>(group), TraceKind::kCounter, 1'000'000 + at * 16 + static_cast<u32>(counters.size() & 15))).first;
                    }
                    out_.counter(c->second, t, v);
                }
                break;
            }
            case 46:
            case 47: {  // RmaPut, RmaGet: window, rank, bytes, matching id
                const u32 win = local.of(kWindow, r.u()), remote = r.u4();
                const u64 bytes = r.u(), id = r.u();
                const auto w = d_.windows.find(win);
                const u32 other = w == d_.windows.end() ? kNone : rank(w->second.group, remote, l.process);
                std::string what = std::string(type == 46 ? "Put " : "Get ") + bytes_text(bytes);
                if (other != kNone && other != l.process) what += (type == 46 ? " to " : " from ") + process_name(other);
                transfers[id] = {t, std::move(what)};
                break;
            }
            case 49:
            case 50:
            case 52: {  // RmaOpCompleteBlocking, ...NonBlocking, ...Remote: window, matching id
                r.u();
                const auto op = transfers.find(r.u());
                if (op == transfers.end()) break;
                if (moved == kNone) moved = out_.track("Transfers \xC2\xB7 " + own, static_cast<i32>(group), TraceKind::kCopy, at * 4 + 1);
                out_.span(moved, op->second.first, std::max(t, op->second.first), op->second.second);
                ++about_.copies;
                transfers.erase(op);
                break;
            }
            case 75: {  // IoOperationBegin: handle, mode, flags, bytes, matching id
                const u32 handle = local.of(kHandle, r.u());
                const u8 mode = r.byte();
                r.u4();
                const u64 bytes = r.u(), id = r.u();
                const auto h = d_.io_handles.find(handle);
                std::string what = std::string(mode == 0 ? "Read " : mode == 1 ? "Write " : "Flush ") + (h == d_.io_handles.end() ? std::string("a file") : d_.string(h->second));
                if (bytes && bytes != ~0ull) what += ", " + bytes_text(bytes);
                operations[id] = {t, std::move(what)};
                break;
            }
            case 78: {  // IoOperationComplete: handle, bytes, matching id
                r.u();
                r.u();
                const auto op = operations.find(r.u());
                if (op == operations.end()) break;
                if (io == kNone) io = out_.track("Files \xC2\xB7 " + own, static_cast<i32>(group), TraceKind::kCopy, at * 4 + 2);
                out_.span(io, op->second.first, std::max(t, op->second.first), op->second.second);
                operations.erase(op);
                break;
            }
            case 66: {  // CallingContextEnter: the call entered, those round it as they are now
                const std::vector<u32> p = path_of(local.of(kContext, r.u()));
                if (!p.empty()) become(p, p.size() - 1);
                break;
            }
            case 67: {
                std::vector<u32> p = path_of(local.of(kContext, r.u()));
                if (p.empty()) break;
                p.pop_back();
                become(p, p.size());
                break;
            }
            case 68: {  // CallingContextSample
                const std::vector<u32> p = path_of(local.of(kContext, r.u()));
                if (!p.empty()) become(p, p.size());
                ++about_.samples;
                break;
            }
            case 83:
                if (about_.program.empty()) about_.program = d_.string(local.of(kString, r.u()));
                break;
            default:
                if (type > 92) ++about_.skipped;  // (a later version's; the others, a lock taken, a team of threads begun, are what the calls round them say already)
                break;
        }
        if (r.bad()) break;
    }
    // (Calls still open at the end, of a program that was stopped: until the last event.)
    while (!stack.empty()) end(calls(), stack.back(), t), stack.pop_back();
    if (r.bad()) about_.broken += (about_.broken.empty() ? "" : "; ") + own + " is damaged: read as far as it goes";
    return true;
}

}  // namespace

bool looks_like_otf2(std::string_view head) { return head.size() > 7 && head[0] == 3 && (head[1] == 0x42 || head[1] == 0x23) && head.substr(2, 5) == std::string_view("OTF2\0", 5); }

bool read_otf2_trace(std::string_view anchor, const std::string& stem, const TraceFileReader& read, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why) {
    Anchor a;
    if (!looks_like_otf2(anchor)) return *why = "not an OTF2 trace", false;
    if (!read_anchor(anchor, &a, why)) return false;
    about->kind = "OTF2" + (a.creator.empty() ? std::string() : " \xC2\xB7 " + a.creator);
    Defs d;
    {
        std::string bytes, said;
        if (!read(stem + ".def", &bytes, &said)) {
            if (!stop.stop_requested()) *why = "its definitions, " + stem + ".def beside it, could not be read" + (said.empty() ? "" : ": " + said);
            return false;
        }
        if (!read_defs(bytes, a.def_chunk, &d, why)) return false;
    }
    if (d.locations.empty()) return *why = "it has no location (a rank, a thread) in its definitions", false;
    about->host = a.machine;
    about->wall_clock = d.wall() != 0;
    std::ranges::stable_sort(d.locations, {}, &Location::id);
    Reader rd(d, out, about);
    size_t missing = 0;
    std::string first;
    for (const Location& l : d.locations) {
        if (stop.stop_requested()) return why->clear(), false;
        const std::string base = stem + "/" + std::to_string(l.id);
        std::string bytes, said;
        if (!read(base + ".evt", &bytes, &said)) {
            if (stop.stop_requested()) return why->clear(), false;
            if (first.empty()) first = base + ".evt";
            ++missing;
            continue;
        }
        Local local;
        if (std::string defs; read(base + ".def", &defs, &said) && !read_local(defs, a.def_chunk, &local)) about->broken += (about->broken.empty() ? "" : "; ") + base + ".def is damaged";
        if (!local.offsets.empty()) ++about->clocks;
        if (!rd.location(l, local, bytes, a.event_chunk, stop)) return why->clear(), false;
    }
    if (missing == d.locations.size()) return *why = "none of its events' files could be read (" + first + ", " + (missing == 1 ? "the only one" : "and " + std::to_string(missing - 1) + " more") + "): the folder " + stem + " belongs beside it", false;
    if (missing) about->broken += (about->broken.empty() ? "" : "; ") + std::to_string(missing) + " of " + std::to_string(d.locations.size()) + " event files missing";
    about->ranks = rd.ranks();
    out->join(rd.joins());
    if (!out->finish(stop)) return *why = "Stopped", false;
    if (!about->spans && !about->copies && !about->samples && out->length() == 0) return *why = "no events in it", false;
    return true;
}

}  // namespace blit
