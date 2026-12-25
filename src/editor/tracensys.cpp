// Nsight Systems into a TraceIndex (tracereaders.hpp): the SQLite file nsys
// writes of a report (`nsys export --type sqlite`, or --export sqlite as it
// records), whose tables NVIDIA documents ("Exporter SQLite Schema"). The
// report itself (.nsys-rep) is a format of nsys's own: nsysexport.cpp has
// nsys turn it into this.
// - each process a group (its MPI rank first), a track for each of its
//   threads: every table of calls that has a thread and a name (CUDA, MPI,
//   the OS runtime, OpenACC, OpenMP, cuBLAS, graphics APIs, system calls,
//   ones not known here too), nested as they were;
// - NVTX's ranges and marks on a track of their own beside each thread;
// - the process's GPUs under it: a track for each stream's kernels, for each
//   direction of copy, for waits and for page faults;
// - CPU samples, GPU and network metrics, GPU memory in use.
// Several files are one run's ranks, each recorded by an nsys of its own:
// their times count from each one's start, whose time of day each file
// gives, which puts them on one clock. A kernel and its launch share a
// correlation id; a message's two ends and a collective's calls are joined
// across ranks (ranklinks.hpp).
// A table or a column that a version of nsys leaves out is left out here: its
// tables are listed first, and only what is there is asked for.
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <unordered_map>

#include "gpulinks.hpp"
#include "ranklinks.hpp"
#include "sql.hpp"
#include "tracereaders.hpp"

namespace blit {

namespace {

constexpr u64 kMost = 8'000'000;           // rows asked for at most, of each table
constexpr u64 kLinks = 1ull << 62;         // (correlation ids from here on are ranks' messages)
constexpr u64 kSampleMost = 1'000'000;     // (a sample is drawn until the next one, or this long: ns)
constexpr const char* kDot = " \xC2\xB7 ";
constexpr const char* kTimes = "\xC3\x97";

std::unique_ptr<SqlTable> ask(SqlDb& db, std::string_view sql, std::stop_token stop, bool* cut, std::string* why) {
    bool more = false;
    return db.query(sql, kMost, stop, "trace", cut ? cut : &more, why);
}

i64 whole(const std::string& s) {
    i64 v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

std::string bytes_text(i64 n) {
    char b[32];
    const double d = static_cast<double>(n);
    if (n >= (1ll << 30)) std::snprintf(b, sizeof b, "%.4g GB", d / (1ll << 30));
    else if (n >= (1ll << 20)) std::snprintf(b, sizeof b, "%.4g MB", d / (1ll << 20));
    else if (n >= 1024) std::snprintf(b, sizeof b, "%.4g KB", d / 1024);
    else std::snprintf(b, sizeof b, "%lld B", static_cast<long long>(n));
    return b;
}

// "Host-to-Device": "Host to device"; "GPU_PAGE_FAULTS": "Gpu page faults"
std::string sentence(std::string s) {
    bool first = true;
    for (char& c : s) {
        if (c == '-' || c == '_') c = ' ';
        if (first && c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        else if (!first && c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        first = false;
    }
    return s;
}

// What a table of calls is of, by its name's start.
struct Family {
    std::string_view table, label;
    u32 ids = 0;  // whose correlation ids its are: 0 CUDA's, else a space of their own (4: none at all)
};
constexpr Family kFamilies[] = {
    {"CUPTI_ACTIVITY_KIND_RUNTIME", "CUDA API", 0},
    {"CUPTI_ACTIVITY_KIND_OPENACC", "OpenACC", 0},
    {"CUDNN_", "cuDNN", 4},
    {"CUBLAS_", "cuBLAS", 4},
    {"MPI_", "MPI", 4},
    {"UCP_", "UCX", 4},
    {"OSRT_", "OS runtime", 4},
    {"SYSCALL", "System call", 4},
    {"OPENMP_", "OpenMP", 4},
    {"OPENGL_", "OpenGL", 1},
    {"KHR_DEBUG", "OpenGL debug", 4},
    {"VULKAN_", "Vulkan", 2},
    {"DX12_", "Direct3D 12", 3},
    {"D3D12_", "Direct3D 12", 4},
    {"D3D11_", "Direct3D 11", 4},
    {"DXGI_", "DXGI", 4},
    {"NVAPI_", "NVAPI", 4},
    {"NVVIDEO_", "Video", 4},
    {"PROFILER_OVERHEAD", "Nsight Systems' own work", 4},
};

Family family_of(std::string_view table) {
    for (const Family& f : kFamilies)
        if (table.starts_with(f.table)) return f;
    return {table, {}, 4};
}

// A word in a name, whatever its case ("MPI_Irecv", "mpi_irecv_": recv).
bool has_word(std::string_view name, std::string_view low) {
    return std::ranges::search(name, low, [](char a, char b) { return (a >= 'A' && a <= 'Z' ? a - 'A' + 'a' : a) == b; }).begin() != name.end();
}

struct Process {
    u32 index = 0;     // among every file's, from 0
    i64 pid = 0;
    i64 rank = -1;     // MPI's
    std::string name;  // its program's
    i32 group = -1;    // its track, once it has one
};

// What is the same for every file read.
struct Run {
    TraceIndex& out;
    TraceAbout& about;
    RankLinks links{kLinks};
    u32 processes = 0;
    bool many_hosts = false;
    std::map<std::pair<i64, i64>, i64> ranks_of{};       // a communicator's (its uid) rank: the rank in all
    std::set<std::pair<u64, u64>> collectives{};
    GpuTraffic traffic{};
};

class File {
public:
    File(Run& run, const std::string& name, SqlDb& db, i64 epoch, std::stop_token stop) : run_(run), out_(run.out), about_(run.about), name_(name), db_(db), epoch_(epoch), stop_(std::move(stop)) {}

    // Its tables and columns, its machine, processes and ranks.
    bool begin(std::string* why) {
        auto t = ask(db_, "SELECT m.name, p.name FROM sqlite_master m, pragma_table_info(m.name) p WHERE m.type IN ('table', 'view')", stop_, nullptr, why);
        if (!t) return false;
        for (u64 r = 0; r < t->rows(); ++r) tables_[t->cell(r, 0)].insert(t->cell(r, 1));
        each("TARGET_INFO_SYSTEM_ENV", "SELECT value FROM TARGET_INFO_SYSTEM_ENV WHERE name = 'Hostname' LIMIT 1", [&](const auto& c) { host_ = c[0]; });
        each("PROCESSES", "SELECT globalPid, name FROM PROCESSES", [&](const auto& c) {
            const std::string path = c[1].substr(0, c[1].find(' '));
            process(pid_of(whole(c[0]))).name = path.substr(path.find_last_of('/') + 1);
        });
        each("MPI_RANKS", "SELECT globalTid, rank FROM MPI_RANKS", [&](const auto& c) { process(pid_of(whole(c[0]))).rank = whole(c[1]); });
        each("MPI_COMMUNICATORS", "SELECT " + col("MPI_COMMUNICATORS", "commUid") + ", localRank, rank FROM MPI_COMMUNICATORS", [&](const auto& c) {
            if (!c[0].empty() && !c[1].empty() && !c[2].empty()) run_.ranks_of[{whole(c[0]), whole(c[1])}] = whole(c[2]);
        });
        const std::string gpu = "TARGET_INFO_GPU", device = "TARGET_INFO_CUDA_DEVICE";
        each(gpu, "SELECT id, name, " + col(gpu, "busLocation") + " FROM TARGET_INFO_GPU ORDER BY id", [&](const auto& c) { gpu_names_[whole(c[0])] = c[1], buses_[whole(c[0])] = gpu_bus(c[2]); });
        each(device, "SELECT pid, cudaId, gpuId FROM TARGET_INFO_CUDA_DEVICE WHERE gpuId IS NOT NULL", [&](const auto& c) { gpu_of_[{whole(c[0]), whole(c[1])}] = whole(c[2]); });
        return !stop_.stop_requested();
    }
    const std::string& host() const { return host_; }
    size_t ranks() const {
        return static_cast<size_t>(std::ranges::count_if(processes_, [](const auto& p) { return p.second.rank >= 0; }));
    }
    std::string program() const {
        // (The ranks' program; else the only one, or the first that has a name: nsys names them all, its own helpers too.)
        std::string any;
        for (const auto& [pid, p] : processes_) {
            if (p.group < 0 || p.name.empty()) continue;
            if (p.rank >= 0) return p.name;
            if (any.empty()) any = p.name;
        }
        return any;
    }
    std::string gpu() const { return gpu_names_.empty() ? std::string() : gpu_names_.begin()->second; }

    bool read() {
        thread_names();
        nvtx();
        messages();
        for (const auto& [table, cols] : tables_) {
            if (stop_.stop_requested()) return false;
            calls(table, cols);
        }
        kernels();
        copies();
        waits();
        samples();
        metrics();
        memory();
        return !stop_.stop_requested();
    }

private:
    static i64 pid_of(i64 global) { return static_cast<i64>((static_cast<u64>(global) >> 24) & 0xFFFFFF); }
    static i64 tid_of(i64 global) { return global & 0xFFFFFF; }

    bool has(const std::string& table, const std::string& column = {}) const {
        const auto t = tables_.find(table);
        return t != tables_.end() && (column.empty() || t->second.contains(column));
    }
    // A column, or NULL where this version's table has none by that name.
    std::string col(const std::string& table, const std::string& column) const { return has(table, column) ? "\"" + column + "\"" : std::string("NULL"); }

    // Each row of a question about a table, if the table is there. What it
    // could not answer, or not whole, is said.
    template <typename Fn>
    void each(const std::string& table, const std::string& sql, Fn&& fn) {
        if (!has(table) || stop_.stop_requested()) return;
        bool cut = false;
        std::string why;
        auto t = ask(db_, sql, stop_, &cut, &why);
        if (!t) {
            if (!why.empty() && !stop_.stop_requested()) say(table + " was not read: " + why);
            return;
        }
        if (cut) say("only the first " + std::to_string(kMost / 1'000'000) + " million rows of " + table + " are shown");
        std::vector<std::string> cells;
        for (u64 r = 0; r < t->rows(); ++r) {
            if ((r & 0xfff) == 0 && stop_.stop_requested()) return;
            t->row(r, cells);
            fn(cells);
        }
    }
    void say(const std::string& what) { about_.broken += (about_.broken.empty() ? "" : "; ") + name_ + ": " + what; }

    // The strings that a table's column of ids names, by id.
    std::unordered_map<i64, std::string> strings(const std::string& table, const std::string& column) {
        std::unordered_map<i64, std::string> got;
        if (has(table, column) && has("StringIds"))
            each(table, "SELECT id, value FROM StringIds WHERE id IN (SELECT DISTINCT \"" + column + "\" FROM " + SqlDb::quoted(table) + ")", [&](const auto& c) { got.emplace(whole(c[0]), c[1]); });
        return got;
    }
    // The same, as the trace's names.
    std::unordered_map<i64, u32> names(const std::string& table, const std::string& column, bool versions = false) {
        std::unordered_map<i64, u32> got;
        for (auto& [id, text] : strings(table, column)) {
            // (CUPTI's names carry the version an entry point came with: cuMemAlloc_v2_v3020, cudaLaunchKernel_v3020.)
            const size_t v = versions ? text.rfind("_v") : std::string::npos;
            const bool cut = v != std::string::npos && v > 0 && text.size() == v + 6 && std::ranges::all_of(std::string_view(text).substr(v + 2), [](char ch) { return ch >= '0' && ch <= '9'; });
            got.emplace(id, out_.name(cut ? std::string_view(text).substr(0, v) : std::string_view(text)));
        }
        return got;
    }
    std::unordered_map<i64, std::string> labels(const std::string& table) {
        std::unordered_map<i64, std::string> got;
        each(table, "SELECT id, " + (has(table, "label") ? std::string("label") : std::string("name")) + " FROM " + SqlDb::quoted(table), [&](const auto& c) { got.emplace(whole(c[0]), c[1]); });
        return got;
    }
    template <typename T>
    static T find(const std::unordered_map<i64, T>& in, i64 id, T none = {}) {
        const auto it = in.find(id);
        return it == in.end() ? none : it->second;
    }

    u64 at(const std::string& t) const { return static_cast<u64>(std::max<i64>(0, epoch_ + whole(t))); }

    Process& process(i64 pid) {
        auto [it, first] = processes_.try_emplace(pid);
        if (first) it->second.pid = pid, it->second.index = run_.processes++;
        return it->second;
    }
    u32 group(Process& p) {
        if (p.group < 0) {
            std::string name = (p.name.empty() ? std::string("Process") : p.name) + " " + std::to_string(p.pid);
            if (p.rank >= 0) name = "Rank " + std::to_string(p.rank) + kDot + name;
            if (run_.many_hosts && !host_.empty()) name += kDot + host_;
            p.group = static_cast<i32>(out_.track(name, -1, TraceKind::kGroup, static_cast<u32>(p.rank >= 0 ? p.rank : 1'000'000 + p.index)));
        }
        return static_cast<u32>(p.group);
    }
    // Each process's threads as they come: the main one first, the rest by number.
    enum Beside : u32 { kCalls, kMarks, kSamples };
    u32 thread(i64 global, Beside what) {
        const auto [it, first] = threads_.try_emplace({global, what});
        if (first) {
            const i64 pid = pid_of(global), tid = tid_of(global);
            const auto named = thread_names_.find(global);
            const std::string own = pid == tid ? "Main thread " + std::to_string(tid) : (named != thread_names_.end() && !named->second.empty() ? named->second + " " : std::string("Thread ")) + std::to_string(tid);
            const u32 order = pid == tid ? what : static_cast<u32>(tid) * 4 + 4 + what;
            const std::string name = what == kMarks ? "NVTX" + std::string(kDot) + own : what == kSamples ? "CPU samples" + std::string(kDot) + own : own;
            it->second = out_.track(name, static_cast<i32>(group(process(pid))), what == kMarks ? TraceKind::kMarker : TraceKind::kThread, order);
            // (A thread's calls know their ranges: gpuuse.hpp.)
            const auto calls = threads_.find({global, kCalls}), marks = threads_.find({global, kMarks});
            if (calls != threads_.end() && marks != threads_.end()) about_.use->markers[calls->second] = marks->second;
        }
        return it->second;
    }
    u32 device(Process& p, i64 id) {
        const auto [it, first] = gpus_.try_emplace({p.pid, id});
        if (first) {
            const auto name = gpu_names_.find(id);
            it->second = out_.track("GPU " + std::to_string(id) + (name != gpu_names_.end() && !name->second.empty() ? kDot + name->second : std::string()), static_cast<i32>(group(p)), TraceKind::kGroup, 100'000'000 + static_cast<u32>(id & 0xFFFF));
        }
        return it->second;
    }
    // A track of a GPU's: a stream's, a direction of copy's.
    u32 lane(Process& p, i64 gpu, const std::string& name, TraceKind kind, u32 order) {
        const u32 on = device(p, gpu);
        const auto [it, first] = lanes_.try_emplace({on, name});
        if (first) it->second = out_.track(name, static_cast<i32>(on), kind, order);
        return it->second;
    }
    u32 stream(Process& p, i64 gpu, i64 context, i64 id) {
        const auto [first, ours] = contexts_.try_emplace({p.pid, gpu}, context);
        const auto named = stream_names_.find({p.pid, context, id});
        std::string name = "Stream " + std::to_string(id);
        if (named != stream_names_.end()) name = named->second + " (stream " + std::to_string(id) + ")";
        if (first->second != context) name += std::string(kDot) + "context " + std::to_string(context);
        return lane(p, gpu, name, TraceKind::kQueue, static_cast<u32>(id & 0xFFFFFF));
    }
    // The GPU as gpuuse.hpp names it: a process's own, where there are several.
    u32 used(Process& p, i64 gpu) { return about_.use->device(out_.tracks()[group(p)].name + ", GPU " + std::to_string(gpu)); }
    // A correlation id as this whole trace knows it: a process's own.
    static u64 corr(const Process& p, i64 id, u32 space = 0) { return id <= 0 || space > 3 ? 0 : (static_cast<u64>(p.index) << 34) | (static_cast<u64>(space) << 32) | static_cast<u32>(id); }

    void thread_names() {
        each("ThreadNames", "SELECT T.globalTid, S.value FROM ThreadNames T JOIN StringIds S ON S.id = T.nameId", [&](const auto& c) { thread_names_[whole(c[0])] = c[1]; });
        const std::string text = "coalesce(" + col("NVTX_EVENTS", "text") + ", (SELECT value FROM StringIds WHERE id = " + col("NVTX_EVENTS", "textId") + "))";
        // (Named by the program itself, through NVTX: what it wants them called.)
        if (has("NVTX_EVENTS")) each("NVTX_EVENTS", "SELECT globalTid, " + text + " FROM NVTX_EVENTS WHERE eventType = 39", [&](const auto& c) {
            if (!c[1].empty()) thread_names_[whole(c[0])] = c[1];
        });
        each("TARGET_INFO_NVTX_CUDA_STREAM", "SELECT processId, contextId, streamId, name FROM TARGET_INFO_NVTX_CUDA_STREAM", [&](const auto& c) { stream_names_[{whole(c[0]), whole(c[1]), whole(c[2])}] = c[3]; });
    }

    // --- NVTX: ranges, marks, and what its domains and categories are called.
    void nvtx() {
        const std::string t = "NVTX_EVENTS";
        if (!has(t)) return;
        const std::string text = "coalesce(" + col(t, "text") + ", (SELECT value FROM StringIds WHERE id = " + col(t, "textId") + "))", domain = col(t, "domainId"), category = col(t, "category");
        std::map<std::pair<i64, i64>, std::string> domains;
        std::map<std::tuple<i64, i64, i64>, std::string> categories;
        each(t, "SELECT eventType, globalTid, " + domain + ", " + category + ", " + text + " FROM NVTX_EVENTS WHERE eventType IN (33, 75)", [&](const auto& c) {
            const i64 pid = pid_of(whole(c[1]));
            if (c[0] == "75") domains[{pid, whole(c[2])}] = c[4];
            else categories[{pid, whole(c[2]), whole(c[3])}] = c[4];
        });
        const auto registered = names(t, "textId");
        std::string payload = "NULL";
        for (const char* p : {"uint64Value", "int64Value", "doubleValue", "uint32Value", "int32Value", "floatValue", "jsonText"})
            if (has(t, p)) payload = payload == "NULL" ? "coalesce(\"" + std::string(p) + "\"" : payload + ", \"" + p + "\"";
        if (payload != "NULL") payload += ", NULL)";
        each(t, "SELECT start, \"end\", eventType, globalTid, " + domain + ", " + category + ", " + col(t, "text") + ", " + col(t, "textId") + ", " + payload + " FROM NVTX_EVENTS WHERE eventType IN (34, 59, 60, 65, 70, 71) ORDER BY start", [&](const auto& c) {
            const i64 global = whole(c[3]), pid = pid_of(global);
            const u32 track = thread(global, kMarks), name = c[6].empty() ? find(registered, whole(c[7])) : out_.name(c[6]);
            ++about_.markers;
            if (c[1].empty()) return out_.instant(track, at(c[0]), out_.name_of(name));
            std::string detail = "NVTX";
            if (const auto d = domains.find({pid, whole(c[4])}); d != domains.end() && !d->second.empty()) detail += kDot + d->second;
            if (const auto k = categories.find({pid, whole(c[4]), whole(c[5])}); k != categories.end()) detail += kDot + k->second;
            if (!c[8].empty()) detail += std::string(kDot) + "payload " + c[8];
            out_.span_of_names(track, at(c[0]), std::max(at(c[0]), at(c[1])), name, 0, out_.detail(std::move(detail)), 0);
        });
    }

    // --- MPI: the calls that carry something between ranks.
    // A rank within a communicator, as the rank in all.
    i64 rank_in(i64 comm, i64 local) const {
        const auto it = run_.ranks_of.find({comm, local});
        return it == run_.ranks_of.end() ? local : it->second;
    }
    void messages() {
        const std::string p2p = "MPI_P2P_EVENTS";
        std::map<std::pair<i64, i64>, std::vector<std::pair<u64, u64>>> requests;  // a process's request: when each call made it, its link
        // (A Sendrecv whose two halves differ is two rows, the send first; else
        // one row for both: what it receives waits here for the row after it.)
        std::optional<RankLinks::End> half;
        std::string last;
        u64 link = 0;
        const auto called = strings(p2p, "textId");
        each(p2p, "SELECT start, \"end\", globalTid, textId, " + col(p2p, "commUid") + ", " + col(p2p, "tag") + ", " + col(p2p, "remoteRank") + ", " + col(p2p, "size") + ", " + col(p2p, "requestHandle") + " FROM MPI_P2P_EVENTS ORDER BY start, globalTid, rowid", [&](const auto& c) {
            const std::string name = find(called, whole(c[3]));
            const bool both = has_word(name, "sendrecv"), receives = !both && has_word(name, "recv");
            const std::string key = both ? c[0] + " " + c[1] + " " + c[2] : std::string();
            const bool second = both && key == last;
            if (half && !second) run_.links.receive(*half);
            half.reset();
            last = second ? std::string() : key;

            const i64 global = whole(c[2]), comm = whole(c[4]), tag = whole(c[5]);
            Process& p = process(pid_of(global));
            const bool known = !c[6].empty() && whole(c[6]) >= 0;  // (not MPI_ANY_SOURCE, MPI_PROC_NULL)
            const i64 other = known ? rank_in(comm, whole(c[6])) : -1;
            const u64 t0 = at(c[0]), t1 = c[1].empty() ? t0 : std::max(t0, at(c[1]));
            if (!second) {
                std::string words = "MPI";
                if (known) words += std::string(kDot) + (receives ? "from rank " : "to rank ") + std::to_string(other);
                else words += std::string(kDot) + (receives ? "from any rank" : "to no rank");
                if (!c[7].empty()) words += kDot + bytes_text(whole(c[7]));
                if (!c[5].empty() && tag >= 0) words += std::string(kDot) + "tag " + c[5];
                link = run_.links.fresh();
                out_.span_of_names(thread(global, kCalls), t0, t1, out_.name(name), link, out_.detail(std::move(words)), 0);
                ++about_.api;
                if (!c[8].empty() && whole(c[8])) requests[{p.pid, whole(c[8])}].emplace_back(t0, link);
            }
            if (!known || p.rank < 0 || tag < 0) return;
            const u32 me = static_cast<u32>(p.rank), they = static_cast<u32>(other);
            const RankLinks::End sent{static_cast<u64>(comm), me, they, static_cast<u32>(tag), t0, link}, got{static_cast<u64>(comm), they, me, static_cast<u32>(tag), t0, link};
            if (!second && !receives) run_.links.send(sent);
            if (second || receives) run_.links.receive(got);
            else if (both) half = got;
        });
        if (half) run_.links.receive(*half);

        const std::string coll = "MPI_COLLECTIVES_EVENTS";
        const auto what = names(coll, "textId");
        std::map<std::pair<i64, i64>, u64> nth;  // a process's calls on a communicator so far
        each(coll, "SELECT start, \"end\", globalTid, textId, " + col(coll, "commUid") + ", " + col(coll, "rootRank") + ", " + col(coll, "size") + ", " + col(coll, "recvSize") + ", " + col(coll, "requestHandle") + " FROM MPI_COLLECTIVES_EVENTS ORDER BY start", [&](const auto& c) {
            const i64 global = whole(c[2]), comm = whole(c[4]);
            Process& p = process(pid_of(global));
            std::string words = "MPI";
            if (!c[5].empty() && whole(c[5]) >= 0) words += std::string(kDot) + "root rank " + std::to_string(rank_in(comm, whole(c[5])));
            if (!c[6].empty()) words += std::string(kDot) + "sent " + bytes_text(whole(c[6]));
            if (!c[7].empty()) words += std::string(kDot) + "received " + bytes_text(whole(c[7]));
            const u64 t0 = at(c[0]), t1 = c[1].empty() ? t0 : std::max(t0, at(c[1])), made = run_.links.fresh();
            out_.span_of_names(thread(global, kCalls), t0, t1, find(what, whole(c[3])), made, out_.detail(std::move(words)), 0);
            ++about_.api;
            const u64 n = nth[{p.pid, comm}]++;
            run_.links.collective(static_cast<u64>(comm), n, made);
            run_.collectives.emplace(static_cast<u64>(comm), n);
            if (!c[8].empty() && whole(c[8])) requests[{p.pid, whole(c[8])}].emplace_back(t0, made);
        });

        const std::string wait = "MPI_START_WAIT_EVENTS";
        const auto waits = names(wait, "textId");
        each(wait, "SELECT start, \"end\", globalTid, textId, " + col(wait, "requestHandle") + " FROM MPI_START_WAIT_EVENTS ORDER BY start", [&](const auto& c) {
            const i64 global = whole(c[2]);
            const u64 t0 = at(c[0]), t1 = c[1].empty() ? t0 : std::max(t0, at(c[1])), made = run_.links.fresh();
            out_.span_of_names(thread(global, kCalls), t0, t1, find(waits, whole(c[3])), made, out_.detail("MPI"), 0);
            ++about_.api;
            // (The request it waited for: the last one made by that handle.)
            const auto r = requests.find({pid_of(global), whole(c[4])});
            if (c[4].empty() || r == requests.end()) return;
            const auto after = std::ranges::upper_bound(r->second, t0, {}, [](const auto& q) { return q.first; });
            if (after != r->second.begin()) run_.links.join(std::prev(after)->second, made);
        });
    }

    // --- Every other table of calls: a start, a thread and a name.
    void calls(const std::string& table, const std::set<std::string>& cols) {
        static const std::set<std::string> kElsewhere{"NVTX_EVENTS", "NVTXT_EVENTS", "MPI_P2P_EVENTS", "MPI_COLLECTIVES_EVENTS", "MPI_START_WAIT_EVENTS"};
        const std::string by = cols.contains("nameId") ? "nameId" : "textId";
        if (kElsewhere.contains(table) || !cols.contains("start") || !cols.contains("end") || !cols.contains("globalTid") || !cols.contains(by)) return;
        const Family f = family_of(table);
        const std::string label = f.label.empty() ? sentence(table) : std::string(f.label);
        const auto called = names(table, by, f.table == "CUPTI_ACTIVITY_KIND_RUNTIME");
        const auto files = strings(table, "srcFile"), in = strings(table, "funcName");
        const bool gpu = cols.contains("gpu") && table.ends_with("_WORKLOAD"), cuda = table == "CUPTI_ACTIVITY_KIND_RUNTIME" || table.starts_with("CUPTI_ACTIVITY_KIND_OPENACC");
        const u32 plain = out_.detail(label);
        each(table, "SELECT start, \"end\", globalTid, " + by + ", " + col(table, "correlationId") + ", " + col(table, "srcFile") + ", " + col(table, "lineNo") + ", " + col(table, "funcName") + ", " + col(table, "bytes") + ", " + col(table, "gpu") + ", " + (cuda ? col(table, "returnValue") : "NULL") + " FROM " + SqlDb::quoted(table) + " ORDER BY start", [&](const auto& c) {
            if (c[2].empty()) return;
            const i64 global = whole(c[2]);
            Process& p = process(pid_of(global));
            const u32 name = find(called, whole(c[3])), track = gpu ? lane(p, whole(c[9]), label, TraceKind::kQueue, 0x2000000 + f.ids) : thread(global, kCalls);
            ++(gpu ? about_.dispatches : about_.api);
            if (c[1].empty()) return out_.instant(track, at(c[0]), out_.name_of(name));
            u32 detail = plain, place = 0;
            if (!c[7].empty() || !c[8].empty() || (!c[10].empty() && c[10] != "0")) {
                std::string words = label;
                if (const std::string fn = find(in, whole(c[7])); !c[7].empty() && !fn.empty()) words += std::string(kDot) + "in " + fn;
                if (!c[8].empty()) words += kDot + bytes_text(whole(c[8]));
                if (!c[10].empty() && c[10] != "0") words += std::string(kDot) + "returned " + c[10];
                detail = out_.detail(std::move(words));
            }
            if (const std::string file = find(files, whole(c[5])); !c[5].empty() && !file.empty()) place = out_.name(file + ":" + (whole(c[6]) > 0 ? c[6] : std::string("1")));
            out_.span_of_names(track, at(c[0]), std::max(at(c[0]), at(c[1])), name, corr(p, whole(c[4]), f.ids), detail, place);
        });
    }

    // --- A process's GPUs.
    void kernels() {
        const std::string t = "CUPTI_ACTIVITY_KIND_KERNEL";
        const std::string by = has(t, "demangledName") ? "demangledName" : "shortName";
        const auto called = names(t, by);
        each(t, "SELECT start, \"end\", globalPid, deviceId, contextId, streamId, correlationId, " + by + ", gridX, gridY, gridZ, blockX, blockY, blockZ, " + col(t, "registersPerThread") + ", " + col(t, "staticSharedMemory") + ", " + col(t, "dynamicSharedMemory") + ", " + col(t, "localMemoryPerThread") + " FROM CUPTI_ACTIVITY_KIND_KERNEL ORDER BY start", [&](const auto& c) {
            Process& p = process(pid_of(whole(c[2])));
            std::string words = "grid " + c[8] + kTimes + c[9] + kTimes + c[10] + kDot + "block " + c[11] + kTimes + c[12] + kTimes + c[13];
            if (!c[14].empty()) words += kDot + c[14] + " registers";
            if (const i64 n = whole(c[15]) + whole(c[16])) words += std::string(kDot) + "shared " + bytes_text(n);
            if (const i64 n = whole(c[17])) words += std::string(kDot) + "local " + bytes_text(n);
            const u32 on = stream(p, whole(c[3]), whole(c[4]), whole(c[5]));
            about_.use->queue(on, used(p, whole(c[3])), 0, whole(c[5]));
            out_.span_of_names(on, at(c[0]), std::max(at(c[0]), at(c[1])), find(called, whole(c[7])), corr(p, whole(c[6])), out_.detail(std::move(words)), 0);
            ++about_.dispatches;
        });
        const std::string g = "CUPTI_ACTIVITY_KIND_GRAPH_TRACE";
        each(g, "SELECT start, \"end\", globalPid, deviceId, contextId, streamId, correlationId, " + col(g, "graphId") + " FROM CUPTI_ACTIVITY_KIND_GRAPH_TRACE ORDER BY start", [&](const auto& c) {
            Process& p = process(pid_of(whole(c[2])));
            const u32 on = stream(p, whole(c[3]), whole(c[4]), whole(c[5]));
            about_.use->queue(on, used(p, whole(c[3])), 0, whole(c[5]));
            out_.span(on, at(c[0]), std::max(at(c[0]), at(c[1])), "CUDA graph " + c[7], corr(p, whole(c[6])), "a whole graph's kernels");
            ++about_.dispatches;
        });
    }
    // A process's CUDA device as the machine's GPU.
    u32 card(const Process& p, i64 cuda) {
        const auto g = gpu_of_.find({p.pid, cuda});
        const i64 id = g == gpu_of_.end() ? cuda : g->second;
        const u32 at = run_.traffic.gpu(host_, static_cast<u32>(id));
        run_.traffic.gpus[at].name = find(gpu_names_, id), run_.traffic.gpus[at].bus = find(buses_, id);
        return at;
    }
    static std::string find(const std::map<i64, std::string>& in, i64 id) {
        const auto it = in.find(id);
        return it == in.end() ? std::string() : it->second;
    }
    void copies() {
        const auto kinds = labels("ENUM_CUDA_MEMCPY_OPER"), memory = labels("ENUM_CUDA_MEM_KIND");
        const std::string t = "CUPTI_ACTIVITY_KIND_MEMCPY";
        each(t, "SELECT start, \"end\", globalPid, deviceId, streamId, correlationId, bytes, copyKind, " + col(t, "srcKind") + ", " + col(t, "dstKind") + ", " + col(t, "srcDeviceId") + ", " + col(t, "dstDeviceId") + " FROM CUPTI_ACTIVITY_KIND_MEMCPY ORDER BY start", [&](const auto& c) {
            Process& p = process(pid_of(whole(c[2])));
            const std::string kind = sentence(find(kinds, whole(c[7]), "Copy of kind " + c[7]));
            const std::string size = bytes_text(whole(c[6])), from = find(memory, whole(c[8])), to = find(memory, whole(c[9]));
            std::string words = size + kDot + "stream " + c[4];
            if (!from.empty() && !to.empty() && !c[8].empty() && !c[9].empty()) words = from + " \xE2\x86\x92 " + to + kDot + words;
            // (Its speed: a GB/s counts 10^9 bytes.)
            if (const i64 ns = whole(c[1]) - whole(c[0]); ns > 0 && whole(c[6]) > 0) {
                char rate[32];
                std::snprintf(rate, sizeof rate, "%.3g GB/s", static_cast<double>(whole(c[6])) / static_cast<double>(ns));
                words += std::string(kDot) + rate;
            }
            const u32 on = lane(p, whole(c[3]), kind, TraceKind::kCopy, 0x3000000 + static_cast<u32>(whole(c[7]) & 0xFF));
            if (GpuUse::Way way; GpuUse::way_of(kind, &way)) about_.use->copies.push_back({at(c[0]), std::max(at(c[0]), at(c[1])), static_cast<u64>(std::max<i64>(0, whole(c[6]))), corr(p, whole(c[5])), used(p, whole(c[3])), on, way, (way == GpuUse::Way::kIn ? from : to) == "Pageable", whole(c[4])});
            out_.span(on, at(c[0]), std::max(at(c[0]), at(c[1])), kind + " " + size, corr(p, whole(c[5])), std::move(words));
            ++about_.copies;
            // (Between two GPUs: CUDA's DtoD, PtoP and unified memory's own.)
            if (const i64 k = whole(c[7]); (k == 8 || k == 10 || k == 13) && !c[10].empty() && !c[11].empty() && c[10] != c[11])
                run_.traffic.copies.push_back({at(c[0]), std::max(at(c[0]), at(c[1])), static_cast<u64>(std::max<i64>(0, whole(c[6]))), corr(p, whole(c[5])), card(p, whole(c[10])), card(p, whole(c[11])), k == 13 ? "Page migration" : ""});
        });
        each("CUPTI_ACTIVITY_KIND_MEMSET", "SELECT start, \"end\", globalPid, deviceId, streamId, correlationId, bytes, value FROM CUPTI_ACTIVITY_KIND_MEMSET ORDER BY start", [&](const auto& c) {
            Process& p = process(pid_of(whole(c[2])));
            const std::string size = bytes_text(whole(c[6]));
            out_.span(lane(p, whole(c[3]), "Memory set", TraceKind::kCopy, 0x3000100), at(c[0]), std::max(at(c[0]), at(c[1])), "Memory set " + size, corr(p, whole(c[5])), size + kDot + "to " + c[7] + kDot + "stream " + c[4]);
            ++about_.copies;
        });
        each("CUPTI_ACTIVITY_KIND_MEM_DECOMPRESS", "SELECT start, \"end\", globalPid, deviceId, streamId, correlationId, sourceBytes FROM CUPTI_ACTIVITY_KIND_MEM_DECOMPRESS ORDER BY start", [&](const auto& c) {
            Process& p = process(pid_of(whole(c[2])));
            const std::string size = bytes_text(whole(c[6]));
            out_.span(lane(p, whole(c[3]), "Decompression", TraceKind::kCopy, 0x3000101), at(c[0]), std::max(at(c[0]), at(c[1])), "Decompression " + size, corr(p, whole(c[5])), size + kDot + "stream " + c[4]);
            ++about_.copies;
        });
        const std::string f = "CUDA_UM_GPU_PAGE_FAULT_EVENTS";
        each(f, "SELECT start, \"end\", globalPid, deviceId, " + col(f, "numberOfPageFaults") + " FROM CUDA_UM_GPU_PAGE_FAULT_EVENTS ORDER BY start", [&](const auto& c) {
            out_.span(lane(process(pid_of(whole(c[2]))), whole(c[3]), "Page faults", TraceKind::kCopy, 0x3000102), at(c[0]), std::max(at(c[0]), at(c[1])), "Page faults " + c[4], 0, c[4] + " faults on unified memory");
        });
    }
    void waits() {
        const std::string t = "CUPTI_ACTIVITY_KIND_SYNCHRONIZATION";
        const auto kinds = labels("ENUM_CUPTI_SYNC_TYPE");
        each(t, "SELECT start, \"end\", globalPid, deviceId, streamId, correlationId, " + col(t, "syncType") + " FROM CUPTI_ACTIVITY_KIND_SYNCHRONIZATION ORDER BY start", [&](const auto& c) {
            Process& p = process(pid_of(whole(c[2])));
            const std::string kind = find(kinds, whole(c[6]), std::string("Wait"));
            const i64 on = static_cast<i32>(whole(c[4]));
            out_.span(lane(p, whole(c[3]), "Waits", TraceKind::kQueue, 0x2FFFFFF), at(c[0]), std::max(at(c[0]), at(c[1])), kind, corr(p, whole(c[5])), on < 0 ? "the whole context" : "stream " + std::to_string(on));
        });
    }

    // --- The CPU's samples: the function each was in, until the next one.
    void samples() {
        if (!has("SAMPLING_CALLCHAINS")) return;
        const auto called = names("SAMPLING_CALLCHAINS", "symbol"), modules = names("SAMPLING_CALLCHAINS", "module");
        i64 thread_id = 0, symbol = -1, module = -1;
        u64 from = 0;
        auto end = [&](u64 until) {
            if (symbol < 0) return;
            const u32 m = find(modules, module);
            out_.span_of_names(thread(thread_id, kSamples), from, std::min(until, from + kSampleMost), find(called, symbol), 0, out_.detail("CPU sample" + (m ? std::string(kDot) + "in " + out_.name_of(m) : std::string())), 0);
            ++about_.samples;
        };
        each("COMPOSITE_EVENTS", "SELECT C.globalTid, C.start, S.symbol, S.module FROM COMPOSITE_EVENTS C JOIN SAMPLING_CALLCHAINS S ON S.id = C.id AND S.stackDepth = 0 ORDER BY C.globalTid, C.start", [&](const auto& c) {
            const i64 global = whole(c[0]);
            const u64 t = at(c[1]);
            end(global == thread_id && t > from ? t : ~0ull);
            thread_id = global, from = t, symbol = whole(c[2]), module = whole(c[3]);
        });
        end(~0ull);
    }

    // --- Counters: a GPU's metrics, a network card's, memory in use.
    u32 machine() {
        if (machine_ < 0) machine_ = static_cast<i32>(out_.track(host_.empty() ? std::string("Machine") : host_, -1, TraceKind::kGroup, 3'000'000 + run_.processes));
        return static_cast<u32>(machine_);
    }
    void metrics() {
        std::map<std::pair<i64, i64>, u32> tracks;
        std::map<i64, u32> groups;
        for (const char* of : {"GPU", "SOC"}) {
            const std::string t = std::string(of) + "_METRICS", info = "TARGET_INFO_" + t;
            std::map<std::pair<i64, i64>, std::string> called;
            tracks.clear();
            each(info, "SELECT typeId, metricId, metricName FROM " + info, [&](const auto& c) { called[{whole(c[0]), whole(c[1])}] = c[2]; });
            each(t, "SELECT typeId, metricId, timestamp, value FROM " + t + " ORDER BY timestamp", [&](const auto& c) {
                const std::pair key{whole(c[0]), whole(c[1])};
                const auto [it, first] = tracks.try_emplace(key);
                if (first) {
                    const i64 id = key.first & 0xFF;  // (a type is a machine's GPU: its last byte which)
                    i32 under = static_cast<i32>(machine());
                    if (of[0] == 'G') {
                        const auto [g, fresh] = groups.try_emplace(id);
                        const auto name = gpu_names_.find(id);
                        if (fresh) g->second = out_.track("GPU " + std::to_string(id) + " metrics" + (name != gpu_names_.end() ? kDot + name->second : std::string()), under, TraceKind::kGroup, static_cast<u32>(id));
                        under = static_cast<i32>(g->second);
                    }
                    const auto n = called.find(key);
                    it->second = out_.track(n == called.end() ? "Metric " + c[1] : n->second, under, TraceKind::kCounter, static_cast<u32>(key.second & 0xFFFF));
                    if (of[0] == 'G' && n != called.end() && has_word(n->second, "nvlink")) run_.traffic.counters.push_back({run_.traffic.gpu(host_, static_cast<u32>(id)), n->second, it->second});
                }
                out_.counter(it->second, at(c[2]), std::strtod(c[3].c_str(), nullptr));
            });
        }
        // (A network card's: each a count over a period, shown as what it is a second.)
        const std::string nic = "NET_NIC_METRIC", info = "TARGET_INFO_NETWORK_METRICS";
        std::map<std::pair<i64, i64>, std::string> called;
        each(info, "SELECT metricsListId, metricsIdx, name FROM " + info, [&](const auto& c) { called[{whole(c[0]), whole(c[1])}] = c[2]; });
        std::map<std::tuple<i64, i64, i64, i64>, u32> cards;
        std::map<i64, u32> which;
        each(nic, "SELECT start, \"end\", globalId, portId, metricsListId, metricsIdx, value FROM NET_NIC_METRIC ORDER BY start", [&](const auto& c) {
            const auto [it, first] = cards.try_emplace({whole(c[2]), whole(c[3]), whole(c[4]), whole(c[5])});
            if (first) {
                const auto card = which.try_emplace(whole(c[2]), static_cast<u32>(which.size())).first->second;
                const auto n = called.find({whole(c[4]), whole(c[5])});
                it->second = out_.track("Network " + std::to_string(card) + kDot + (n == called.end() ? "metric " + c[5] : n->second) + " a second", static_cast<i32>(machine()), TraceKind::kCounter, 1000 + static_cast<u32>(cards.size()));
            }
            const i64 ns = whole(c[1]) - whole(c[0]);
            out_.counter(it->second, at(c[0]), ns > 0 ? std::strtod(c[6].c_str(), nullptr) * 1e9 / static_cast<double>(ns) : 0);
        });
    }
    void memory() {
        const auto kinds = labels("ENUM_CUDA_MEM_KIND"), does = labels("ENUM_CUDA_DEV_MEM_EVENT_OPER");
        auto frees = [&](i64 id) {
            const std::string what = find(does, id);
            return what.empty() ? id == 2 : has_word(what, "dealloc") || has_word(what, "release") || has_word(what, "free");  // (2: CUPTI's own number for it)
        };
        const std::string t = "CUDA_GPU_MEMORY_USAGE_EVENTS";
        const auto variables = strings(t, "name");
        each(t, "SELECT start, globalPid, deviceId, memKind, memoryOperationType, bytes, " + col(t, "address") + ", " + col(t, "correlationId") + ", " + col(t, "name") + " FROM CUDA_GPU_MEMORY_USAGE_EVENTS ORDER BY start", [&](const auto& c) {
            Process& p = process(pid_of(whole(c[1])));
            const i64 gpu = whole(c[2]), kind = whole(c[3]);
            const std::string what = find(kinds, kind);
            const bool host = what == "Pinned" || what == "Pageable";
            GpuUse& use = *about_.use;
            const u32 pool = use.pool(out_.tracks()[group(p)].name, host ? "Host" : "GPU " + std::to_string(gpu), what, static_cast<i32>(device(p, gpu)), 0x4000000 + static_cast<u32>(kind & 0xFF));
            use.events.push_back({at(c[0]), static_cast<u64>(whole(c[6])), static_cast<u64>(std::max<i64>(0, whole(c[5]))), corr(p, whole(c[7])), pool, -1, out_.name(find(variables, whole(c[8]), c[8])), frees(whole(c[4])), -1});
        });
    }

    Run& run_;
    TraceIndex& out_;
    TraceAbout& about_;
    std::string name_;
    SqlDb& db_;
    i64 epoch_ = 0;
    std::stop_token stop_;
    std::map<std::string, std::set<std::string>> tables_;  // each table's columns
    std::string host_;
    std::map<i64, Process> processes_;  // by pid
    std::map<i64, std::string> gpu_names_, buses_, thread_names_;
    std::map<std::pair<i64, i64>, i64> gpu_of_;  // (process, CUDA's number of a GPU): the machine's
    std::map<std::tuple<i64, i64, i64>, std::string> stream_names_;  // (process, context, stream)
    std::map<std::pair<i64, u32>, u32> threads_;
    std::map<std::pair<i64, i64>, u32> gpus_;
    std::map<std::pair<i64, i64>, i64> contexts_;
    std::map<std::pair<u32, std::string>, u32> lanes_;
    i32 machine_ = -1;
};

}  // namespace

bool looks_like_nsys(SqlDb& db, std::stop_token stop) {
    std::string why;
    const auto t = ask(db, "SELECT count(*) FROM sqlite_master WHERE name IN ('StringIds', 'META_DATA_CAPTURE', 'TARGET_INFO_SYSTEM_ENV', 'ENUM_NSYS_EVENT_TYPE', 'ANALYSIS_DETAILS')", stop, nullptr, &why);
    return t && t->rows() && whole(t->cell(0, 0)) >= 2;
}

NsysSession nsys_session(SqlDb& db, std::stop_token stop) {
    NsysSession s;
    std::string why;
    if (const auto t = ask(db, "SELECT utcEpochNs FROM TARGET_INFO_SESSION_START_TIME LIMIT 1", stop, nullptr, &why); t && t->rows()) s.start = static_cast<u64>(std::max<i64>(0, whole(t->cell(0, 0))));
    if (const auto t = ask(db, "SELECT max(duration) FROM ANALYSIS_DETAILS", stop, nullptr, &why); t && t->rows()) s.length = static_cast<u64>(std::max<i64>(0, whole(t->cell(0, 0))));
    return s;
}

bool read_nsys_trace(const std::vector<std::pair<std::string, SqlDb*>>& files, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why) {
    if (files.empty()) return *why = "no files to read", false;
    std::string version, ignore;
    if (const auto t = ask(*files[0].second, "SELECT value FROM META_DATA_EXPORT WHERE name = 'EXPORT_PRODUCT_VERSION'", stop, nullptr, &ignore); t && t->rows()) version = t->cell(0, 0);
    about->kind = "Nsight Systems" + (version.empty() ? std::string() : " " + version.substr(0, version.find_last_of('.')));

    Run run{*out, *about};
    std::vector<std::unique_ptr<File>> each;
    std::set<std::string> hosts;
    about->wall_clock = true;
    for (const auto& [name, db] : files) {
        const u64 start = nsys_session(*db, stop).start;
        if (!start) about->wall_clock = false;
        each.push_back(std::make_unique<File>(run, name, *db, static_cast<i64>(start), stop));
        if (!each.back()->begin(why)) return false;
        if (!each.back()->host().empty()) hosts.insert(each.back()->host());
        about->ranks += static_cast<u32>(each.back()->ranks());
    }
    run.many_hosts = hosts.size() > 1;
    if (files.size() > 1) about->clocks = static_cast<u32>(files.size());
    for (const auto& f : each) {
        if (!f->read()) return false;
        if (about->program.empty()) about->program = f->program();
        if (about->gpu.empty()) about->gpu = f->gpu();
    }
    if (hosts.size() == 1) about->host = *hosts.begin();
    else if (hosts.size() > 1) about->host = std::to_string(hosts.size()) + " machines";
    about->messages = run.links.match();
    about->collectives = run.collectives.size();
    about->use->settle(out);
    out->join(run.links.joined(), kLinks);
    if (!run.traffic.copies.empty() || !run.traffic.counters.empty()) {
        gpu_traffic_tracks(&run.traffic, about->links_of, out);
        about->traffic = std::make_shared<GpuTraffic>(std::move(run.traffic));
    }
    out->finish();
    if (stop.stop_requested()) return false;
    if (out->spans().empty() && !about->markers) return *why = "no calls, kernels, copies or ranges in it" + (about->broken.empty() ? std::string() : " (" + about->broken + ")"), false;
    return true;
}

}  // namespace blit
