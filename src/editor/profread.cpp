#include "profread.hpp"
#include "hops.hpp"
#include "strutil.hpp"
#include "shell.hpp"
#include "isa.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <ranges>
#include <unordered_map>
#include <vector>

#include "amdtools.hpp"
#include "amount.hpp"
#include "fsio.hpp"
#include "importtime.hpp"
#include "json.hpp"
#include "pyrun.hpp"
#include "ninjalog.hpp"
#include "profile.hpp"
#include "framename.hpp"
#include "proton.hpp"
#include "remote.hpp"
#include "build.hpp"
#include "sql.hpp"
#include "table.hpp"
#include "triton.hpp"

namespace blit {

namespace {

constexpr u64 kFileMost = 1ull << 30;     // (a profile's file read whole, at most)
constexpr u64 kRemoteDbMost = 512ull << 20;  // (a database fetched from an older agent's machine)

std::string_view trim(std::string_view s) { return str_trim(s, kSpace); }

std::string_view base_of(std::string_view path) { return path_base(path); }

// "func (file.py:12)", py-spy's and Tachyon's way of naming a frame with its line.
Profile::Frame frame_of(std::string_view s) {
    Profile::Frame f;
    f.name = s;
    if (s.ends_with(')')) {
        const size_t open = frame_place_open(s);
        const size_t colon = s.rfind(':');
        if (open != std::string_view::npos && colon != std::string_view::npos && colon > open) {
            const std::string_view digits = s.substr(colon + 1, s.size() - colon - 2);
            if (!digits.empty() && std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) {
                f.name = s.substr(0, open);
                f.file = s.substr(open + 2, colon - open - 2);
                f.line = static_cast<u32>(std::strtoul(std::string(digits).c_str(), nullptr, 10));
            }
        }
    }
    return f;
}

std::unique_ptr<SqlTable> ask(SqlDb& db, const std::string& sql, std::stop_token stop, std::string* why) {
    bool cut = false;
    return db.query(sql, ~0ull, stop, {}, &cut, why);
}

double number(const std::string& s) { return s.empty() ? NAN : std::strtod(s.c_str(), nullptr); }

// A column of a CSV by its name (-1: none such).
i64 column_of(const TableSource& t, std::string_view name) {
    const std::vector<TableColumn>& cols = t.columns();
    for (size_t c = 0; c < cols.size(); ++c)
        if (cols[c].name == name) return static_cast<i64>(c);
    return -1;
}

void mark_own_python(Profile* p) {
    p->own_said = true;
    for (size_t i = 1; i < p->funcs.size(); ++i) p->funcs[i].own = !python_library(p->funcs[i].file);
}

// A profile read from another machine's file: its source files are there.
void files_on(const std::string& prefix, Profile* out) {
    for (ProfileFunc& f : out->funcs)
        if (f.file.starts_with('/')) f.file = prefix + f.file;
    std::map<std::string, std::map<u32, ProfileLine>> lines;
    for (auto& [file, by_line] : out->lines) lines[file.starts_with('/') ? prefix + file : file] = std::move(by_line);
    out->lines = std::move(lines);
}

// Asked to stop: what was read so far is no profile.
bool stopped(const std::stop_token& stop, std::string* why) {
    if (!stop.stop_requested()) return false;
    *why = "Stopped";
    return true;
}

// The Python that reads a file: python3 on the PATH, and only its own
// modules (-I: none from the folder it is run in, which is the file's, and
// none the environment names). Not a .venv near the file: a folder a
// profile is only looked at in has nothing of its own run.
constexpr const char* kPython = "python3 -I -c ";

extern const char kPyprofHelper[];

}  // namespace

const char* pyprof_helper() { return kPyprofHelper; }

bool parse_pyprof(std::string_view text, Profile* out, std::string* why, std::stop_token stop) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_object()) return *why = "Python could not read it", false;
    const json::Value root = doc.root();
    if (root["error"].exists()) return *why = std::string(root["error"].str()), false;
    if (!root["blit_pyprof"].exists()) return *why = "Python could not read it", false;
    struct F {
        std::string name, file;
        u32 line = 0;
    };
    std::vector<F> fs;
    for (const json::Value f : root["frames"]) fs.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), static_cast<u32>(f.at(2).integer())});
    Profile& p = *out;
    const bool lines = root["tool"].str() == "line_profiler";
    std::vector<Profile::Frame> stack;
    std::map<size_t, std::pair<u64, std::vector<u32>>> by_func;  // (line_profiler's: each function's time, and its lines)
    std::vector<i64> ids;
    for (const json::Value s : root["stacks"]) {
        stack.clear();
        if (stopped(stop, why)) return false;
        ids.clear();
        for (const json::Value id : s.at(0)) ids.push_back(id.integer(-1));
        for (const i64 i : ids | std::views::reverse) {  // (written outermost first)
            if (i < 0 || static_cast<size_t>(i) >= fs.size()) return *why = "the helper's frames do not match its stacks", false;
            const F& f = fs[static_cast<size_t>(i)];
            stack.push_back({f.name, f.file.empty() ? std::string_view("built-in") : std::string_view(f.file), f.file, f.line});
        }
        if (stack.empty()) continue;
        const u64 w = static_cast<u64>(std::max<i64>(0, s.at(1).integer()));
        if (w == 0) continue;  // (a line that ran in no measurable time)
        p.add(stack, w);
        if (lines && s.size() > 2 && !stack.front().file.empty()) {
            p.lines[std::string(stack.front().file)][stack.front().line].hits += static_cast<u64>(s.at(2).integer());
            const u32 leaf = static_cast<u32>(ids.back());  // (a frame a line: its function is the first frame of the same name and file)
            const auto same = std::ranges::find_if(fs, [&](const F& f) { return f.name == fs[leaf].name && f.file == fs[leaf].file; });
            auto& its = by_func[static_cast<size_t>(same - fs.begin())];
            its.first += w;
            its.second.push_back(fs[leaf].line);
        }
    }
    if (lines)  // (what a line's share is of: its function's time)
        for (const auto& [f, its] : by_func)
            for (const u32 line : its.second) p.lines[fs[f].file][line].whole = its.first;
    if (!p.samples) return *why = std::string(root["note"].str().empty() ? std::string_view("no time in it") : root["note"].str()), false;
    p.unit = "ns";
    p.seconds = std::max(0.0, root["seconds"].number(0));
    p.backend = std::string(root["tool"].str());
    p.note = std::string(root["note"].str());
    if (lines) {
        if (!p.note.empty()) p.note += "; ";
        p.note += "each line's time is with what it called: a function that calls another that was profiled counts that time too";
    }
    mark_own_python(&p);
    return true;
}

bool parse_matlab_profile(std::string_view text, Profile* out, std::string* why, std::stop_token stop) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root()["blit_matlab_profile"].exists()) return *why = "not MATLAB's profile as blit writes it", false;
    struct F {
        std::string name, file;
        double total = 0;
        u32 line = 0;
        std::vector<std::pair<u32, double>> kids;  // (each child, and the time this one's calls of it took)
        std::vector<u32> parents;
    };
    std::vector<F> fs;
    const json::Value list = doc.root()["functions"];
    const size_t count = list.size();
    for (const json::Value f : list) {
        F x;
        x.name = std::string(f["name"].str());
        x.file = std::string(f["file"].str());
        x.total = f["total"].number(0);
        for (const json::Value k : f["children"]) {
            const i64 i = k.at(0).integer(0) - 1;  // (MATLAB's indices from 1)
            if (i < 0 || static_cast<size_t>(i) >= count) continue;
            x.kids.emplace_back(static_cast<u32>(i), k.at(1).number(0));
        }
        for (const json::Value k : f["parents"])
            if (const i64 i = k.integer(0) - 1; i >= 0 && static_cast<size_t>(i) < count) x.parents.push_back(static_cast<u32>(i));
        for (const json::Value l : f["lines"]) {
            const u32 line = static_cast<u32>(l.at(0).integer(0));
            if (line && (!x.line || line < x.line)) x.line = line;
        }
        fs.push_back(std::move(x));
    }
    Profile& p = *out;
    // The roots: what nothing called (the statement's own: a script, a
    // function); and, as cProfile's, the heaviest of what only a cycle calls.
    std::vector<u32> roots;
    for (u32 i = 0; i < fs.size(); ++i)
        if (std::ranges::all_of(fs[i].parents, [&](u32 c) { return c == i; })) roots.push_back(i);
    std::vector<bool> covered(fs.size(), false);
    auto reach = [&](u32 from) {
        std::vector<u32> todo{from};
        covered[from] = true;
        while (!todo.empty()) {
            const u32 at = todo.back();
            todo.pop_back();
            for (const auto& [k, t] : fs[at].kids)
                if (!covered[k]) covered[k] = true, todo.push_back(k);
        }
    };
    for (const u32 r : roots) reach(r);
    double top = 0;
    for (const F& f : fs) top = std::max(top, f.total);
    for (;;) {
        u32 best = ~0u;
        for (u32 i = 0; i < fs.size(); ++i)
            if (!covered[i] && fs[i].total > top * 0.01 && (best == ~0u || fs[i].total > fs[best].total)) best = i;
        if (best == ~0u) break;
        roots.push_back(best);
        reach(best);
    }
    double total = 0;
    for (const u32 r : roots) total += fs[r].total;
    const double least = total * 1e-5;
    int budget = 200000;
    std::vector<u32> path;
    std::vector<Profile::Frame> stack;
    auto emit = [&](double secs) {
        const u64 w = static_cast<u64>(std::llround(secs * 1e9));
        if (!w) return;
        stack.clear();
        for (size_t k = path.size(); k-- > 0;) {  // (innermost first)
            const F& f = fs[path[k]];
            stack.push_back({f.name, f.file.empty() ? std::string_view("built-in") : std::string_view(f.file), f.file, f.line});
        }
        p.add(stack, w);
        --budget;
    };
    auto walk = [&](auto& self, u32 fn, double t) -> void {
        if (budget <= 0) return;
        const F& f = fs[fn];
        const double share = f.total > 0 ? t / f.total : 0;
        path.push_back(fn);
        std::vector<std::pair<u32, double>> kids = f.kids;
        std::ranges::sort(kids, [](const auto& a, const auto& b) { return a.second > b.second; });
        // (Its own: all but what goes into the calls below. A call that comes
        // round to a function already on the way here is not gone into, so
        // the time in it stays here.)
        std::erase_if(kids, [&](const auto& kid) { return kid.second * share < least || std::ranges::find(path, kid.first) != path.end(); });
        double own = t;
        for (const auto& [k, edge] : kids) own -= edge * share;
        emit(std::max(0.0, own));
        for (const auto& [k, edge] : kids) self(self, k, edge * share);
        path.pop_back();
    };
    std::ranges::sort(roots, [&](u32 a, u32 b) { return fs[a].total > fs[b].total; });
    for (const u32 r : roots) walk(walk, r, fs[r].total);
    // Each line's time, and how often it ran.
    size_t i = 0;
    for (const json::Value entry : list) {  // (fs: one for each)
        if (stopped(stop, why)) return false;
        const F& f = fs[i++];
        if (f.file.empty()) continue;
        for (const json::Value l : entry["lines"]) {
            const u32 line = static_cast<u32>(l.at(0).integer(0));
            if (!line) continue;
            ProfileLine& pl = p.lines[f.file][line];
            const u64 ns = static_cast<u64>(std::llround(l.at(2).number(0) * 1e9));
            pl.self += ns, pl.total += ns;
            pl.hits += static_cast<u64>(l.at(1).integer(0));
        }
    }
    if (!p.samples) return *why = "MATLAB's profiler timed nothing", false;
    p.unit = "ns";
    p.backend = "MATLAB's profiler";
    if (budget <= 0) p.note = "its call tree cut at 200,000 paths";
    // (Its own code: what is not MATLAB's, in its toolbox folders, nor built in.)
    for (size_t k = 1; k < p.funcs.size(); ++k) {
        const std::string& file = p.funcs[k].file;
        p.funcs[k].own = !file.empty() && file.find("/toolbox/") == std::string::npos;
    }
    return true;
}

bool parse_scalene(std::string text, Profile* out, std::string* why, std::stop_token stop) {
    json::Doc doc;
    if (!doc.parse(std::move(text))) return *why = "not JSON", false;
    const json::Value root = doc.root();
    if (!root["files"].is_object() || !root["elapsed_time_sec"].exists()) return *why = "not Scalene's (no files, no elapsed_time_sec)", false;
    Profile& p = *out;
    const double elapsed = root["elapsed_time_sec"].number(0);
    std::vector<Profile::Frame> stack;
    std::vector<std::string> keep;  // (the frames' names and files, alive while added)
    std::vector<std::string_view> written;
    // Its stacks: "file func:line;" each, the outermost first, with the
    // Python and native seconds spent in them.
    for (const json::Value s : root["stacks"]) {
        const json::Value frames = s.at(0), t = s.at(1);
        const double secs = t["python_time"].number(0) + t["c_time"].number(0);
        if (!frames.is_array() || secs <= 0) continue;
        if (stopped(stop, why)) return false;
        written.clear();
        for (const json::Value f : frames) written.push_back(trim(f.str()));
        keep.clear();
        keep.reserve(written.size() * 2);
        stack.clear();
        for (std::string_view f : written | std::views::reverse) {
            if (f.ends_with(';')) f.remove_suffix(1);
            const size_t sp = f.rfind(' '), colon = f.rfind(':');
            if (sp == std::string_view::npos || colon == std::string_view::npos || colon < sp) continue;
            keep.emplace_back(f.substr(0, sp));
            const std::string& file = keep.back();
            keep.emplace_back(f.substr(sp + 1, colon - sp - 1));
            stack.push_back({keep.back(), file, file, static_cast<u32>(std::strtoul(std::string(f.substr(colon + 1)).c_str(), nullptr, 10))});
        }
        if (!stack.empty()) p.add(stack, static_cast<u64>(std::llround(secs * 1e9)));
    }
    // An older Scalene's, with no stacks: each line's share of the time,
    // in the function it is in (the last that starts at or above it).
    if (!p.samples) {
        for (const json::Value file : root["files"]) {
            const std::string path(file.key());
            std::vector<std::pair<u32, std::string>> funcs;
            for (const json::Value f : file["functions"]) funcs.emplace_back(static_cast<u32>(f["lineno"].integer()), std::string(f["line"].str()));
            std::ranges::sort(funcs);
            for (const json::Value l : file["lines"]) {
                const double share = l["n_cpu_percent_python"].number(0) + l["n_cpu_percent_c"].number(0) + l["n_sys_percent"].number(0);
                if (share <= 0) continue;
                const u32 line = static_cast<u32>(l["lineno"].integer());
                const u32 start = static_cast<u32>(l["start_function_line"].integer(0));
                std::string_view name = "<module>";
                for (const auto& [at, n] : funcs)
                    if (start ? at == start : at <= line) name = n;
                const Profile::Frame f{name, path, path, line};
                p.add(std::span(&f, 1), static_cast<u64>(std::llround(share / 100 * elapsed * 1e9)));
            }
        }
    }
    if (!p.samples) return *why = "no time in it (the program ran too briefly to be sampled?)", false;
    p.unit = "ns";
    p.backend = "Scalene";
    p.seconds = elapsed;
    p.program = std::string(base_of(root["program"].str()));
    if (const double mb = root["max_footprint_mb"].number(0); mb > 0) {
        char b[160];
        std::snprintf(b, sizeof b, "its memory at most %s (line %lld of %s)", size_text(static_cast<u64>(mb * 1048576)).c_str(), static_cast<long long>(root["max_footprint_lineno"].integer()),
                      std::string(base_of(root["max_footprint_fname"].str())).c_str());
        p.note = b;
    }
    mark_own_python(&p);
    return true;
}


bool parse_pc_samples(std::string samples, std::string kernels, Profile* out, std::string* why, std::stop_token stop) {
    Profile& p = *out;
    {
        // (By instruction too, for the ISA tab: not needed for the rest, so its failing fails nothing.)
        auto isa = std::make_shared<IsaSamples>();
        std::string ignore;
        if (read_isa_samples(samples, {}, isa.get(), &ignore)) p.isa = std::move(isa);
    }
    auto s = CsvSource::from_bytes(std::move(samples), "samples.csv", {}, {}, why, ',');
    if (!s) return false;
    const i64 c_time = column_of(*s, "Sample_Timestamp"), c_dispatch = column_of(*s, "Dispatch_Id"), c_where = column_of(*s, "Instruction_Comment"),
              c_kernel = column_of(*s, "Kernel_Name"), c_stall = column_of(*s, "Stall_Reason");
    if (column_of(*s, "Instruction") < 0 || c_dispatch < 0) return *why = "not rocprofv3's PC samples (no Instruction and Dispatch_Id columns)", false;
    // Each dispatch's kernel and GPU, from the kernels traced with them.
    struct Dispatch {
        std::string kernel, agent;
    };
    std::unordered_map<std::string, Dispatch> dispatches;
    if (!kernels.empty()) {
        std::string ignore;
        if (auto k = CsvSource::from_bytes(std::move(kernels), "kernel_trace.csv", {}, {}, &ignore, ',')) {
            const i64 id = column_of(*k, "Dispatch_Id"), name = column_of(*k, "Kernel_Name"), agent = column_of(*k, "Agent_Id");
            if (id >= 0 && name >= 0)
                for (u64 r = 0; r < k->rows() && !stop.stop_requested(); ++r)
                    dispatches[k->cell(r, static_cast<u32>(id))] = {k->cell(r, static_cast<u32>(name)), agent >= 0 ? k->cell(r, static_cast<u32>(agent)) : std::string()};
        }
    }
    auto cell = [&](u64 r, i64 c) { return c < 0 ? std::string() : s->cell(r, static_cast<u32>(c)); };
    std::map<std::string, u64> lanes;
    std::vector<Profile::Frame> frames(1);
    double t0 = INFINITY, t1 = -INFINITY;
    std::string kernel, file;
    for (u64 r = 0; r < s->rows(); ++r) {
        if (stopped(stop, why)) return false;
        const std::string id = cell(r, c_dispatch);
        const auto d = dispatches.find(id);
        kernel = cell(r, c_kernel);
        if (kernel.empty()) kernel = d != dispatches.end() ? d->second.kernel : "Dispatch " + id;
        // Its source line, as the code object's debug information has it:
        // "/path/k.hip:12", or where it was inlined from first, outward
        // ("amd_hip_runtime.h:251 -> amd_hip_runtime.h:305 -> /path/k.hip:13"
        // on an MI300X): the last is the kernel's own line.
        std::string where = cell(r, c_where);
        if (const size_t arrow = where.rfind(" -> "); arrow != std::string::npos) where = where.substr(arrow + 4);
        file.clear();
        u32 line = 0;
        if (const size_t colon = where.rfind(':'); colon != std::string::npos && colon > 0 && colon + 1 < where.size() &&
                                                   std::all_of(where.begin() + static_cast<std::ptrdiff_t>(colon) + 1, where.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            file = where.substr(0, colon);
            line = static_cast<u32>(std::strtoul(where.c_str() + colon + 1, nullptr, 10));
        }
        frames[0] = {kernel, kernel.starts_with("__amd_rocclr") ? std::string_view("ROCm runtime") : std::string_view(p.program), file, line};
        const std::string lane_name = d != dispatches.end() && !d->second.agent.empty() ? "GPU \xC2\xB7 " + d->second.agent : std::string("GPU");
        const u64 lane = lanes.try_emplace(lane_name, lanes.size() + 1).first->second;
        const double t = number(cell(r, c_time));
        p.add(frames, 1, lane, lane_name, std::isfinite(t) ? t * 1e-9 : -1);
        if (std::isfinite(t)) t0 = std::min(t0, t), t1 = std::max(t1, t);
    }
    if (!p.samples) return *why = "no samples in it (the kernels ran too briefly to be sampled?)", false;
    p.seconds = t1 > t0 ? (t1 - t0) * 1e-9 : 0;
    p.kind = "gpusamples";
    p.unit = "samples";
    p.backend = std::string("rocprofv3 \xC2\xB7 ") + (c_stall >= 0 ? "stochastic" : "host-trap") + " PC sampling";
    return true;
}

bool parse_thread_trace_stats(std::string csv, Profile* out, std::string* why, std::stop_token stop) {
    Profile& p = *out;
    auto s = CsvSource::from_bytes(std::move(csv), "stats.csv", {}, {}, why, ',');
    if (!s) return false;
    const i64 c_insn = column_of(*s, "Instruction"), c_hits = column_of(*s, "Hitcount"), c_lat = column_of(*s, "Latency"), c_stall = column_of(*s, "Stall"),
              c_idle = column_of(*s, "Idle"), c_src = column_of(*s, "Source");
    if (c_insn < 0 || c_hits < 0 || c_lat < 0 || c_src < 0) return *why = "not rocprofv3's thread-trace stats (no Instruction, Hitcount, Latency and Source columns)", false;
    auto cell = [&](u64 r, i64 c) { return c < 0 ? std::string() : s->cell(r, static_cast<u32>(c)); };
    auto whole = [&](u64 r, i64 c) { return static_cast<u64>(std::max(0.0, number(cell(r, c)))); };
    auto isa = std::make_shared<IsaSamples>();
    std::vector<Profile::Frame> frames(1);
    std::string kernel = "kernel";
    for (u64 r = 0; r < s->rows(); ++r) {
        if (stopped(stop, why)) return false;
        const std::string insn = cell(r, c_insn);
        if (insn.starts_with(';')) {  // ("; _Z4vaddPKfS0_Pfi": a kernel's start, its name in Source)
            kernel = cell(r, c_src).empty() ? insn.substr(insn.find_first_not_of("; ")) : cell(r, c_src);
            continue;
        }
        const u64 cycles = whole(r, c_lat);
        if (!cycles) continue;
        // Its source line, the last of where it was inlined from ("amd_hip_runtime.h:255 -> ... -> /root/m20/k.hip:8").
        std::string where = cell(r, c_src), file;
        if (const size_t arrow = where.rfind(" -> "); arrow != std::string::npos) where = where.substr(arrow + 4);
        u32 line = 0;
        if (const size_t colon = where.rfind(':'); colon != std::string::npos && colon > 0 && colon + 1 < where.size() &&
                                                   std::all_of(where.begin() + static_cast<std::ptrdiff_t>(colon) + 1, where.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            file = where.substr(0, colon);
            line = static_cast<u32>(std::strtoul(where.c_str() + colon + 1, nullptr, 10));
        }
        frames[0] = {kernel, p.program, file, line};
        p.add(frames, cycles, 1, "GPU", -1);
        if (!file.empty() && line) {
            // For the ISA tab: each instruction's cycles, as a PC sample's count is; how many of them stalled, and how many it sat idle.
            InsnSamples& is = (*isa)[file][line][insn_key(insn)];
            is.samples += cycles;
            if (const u64 st = whole(r, c_stall)) is.stalls["STALLED"] += st;
            if (const u64 id = whole(r, c_idle)) is.stalls["IDLE_BEFORE"] += id;
        }
    }
    if (!p.samples) return *why = "no instruction with cycles in it", false;
    p.isa = std::move(isa);
    p.kind = "gpucycles";
    p.unit = "cycles";
    p.backend = "rocprofv3 \xC2\xB7 thread trace";
    return true;
}

bool parse_collapsed(std::string_view text, Profile* out, std::string* why, std::stop_token stop) {
    Profile& p = *out;
    std::vector<std::string_view> parts;
    std::vector<Profile::Frame> frames;
    size_t lines = 0;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = trim(text.substr(at, nl - at));
        at = nl + 1;
        if (stopped(stop, why)) return false;
        if (line.empty() || line.front() == '#') continue;
        const size_t sp = line.find_last_of(" \t");
        if (sp == std::string_view::npos) return *why = "not collapsed stacks (a line without a count)", false;
        const std::string_view count = line.substr(sp + 1), stack = trim(line.substr(0, sp));
        if (count.empty() || !std::ranges::all_of(count, [](char c) { return c >= '0' && c <= '9'; }) || stack.empty())
            return *why = "not collapsed stacks (a line without a count)", false;
        parts.clear();
        for (size_t s = 0;;) {  // (outermost first, as written)
            const size_t semi = stack.find(';', s);
            parts.push_back(stack.substr(s, semi == std::string_view::npos ? std::string_view::npos : semi - s));
            if (semi == std::string_view::npos) break;
            s = semi + 1;
        }
        frames.clear();
        for (auto it = parts.rbegin(); it != parts.rend(); ++it) frames.push_back(frame_of(*it));
        p.add(frames, std::strtoull(std::string(count).c_str(), nullptr, 10));
        ++lines;
    }
    if (!lines) return *why = "no stacks in it", false;
    p.unit = "samples";
    p.backend = "collapsed stacks";
    return true;
}

bool parse_massif(std::string_view text, Profile* out, std::string* why, std::stop_token stop) {
    // Each snapshot: its time and heap, and (some) the tree of where it was
    // allocated. The peak's tree, else the detailed one with the most heap.
    struct Node {
        int depth = 0;
        u64 bytes = 0;
        std::string_view desc;
    };
    struct Snap {
        double t = 0;
        u64 heap = 0, extra = 0;
        bool peak = false;
        std::vector<Node> tree;
    };
    std::vector<Snap> snaps;
    std::string_view unit;
    bool in_tree = false;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view raw = text.substr(at, nl - at), line = trim(raw);
        at = nl + 1;
        if (stopped(stop, why)) return false;
        if (line.empty() || line.front() == '#') continue;
        auto value = [&](std::string_view key) { return line.substr(key.size()); };
        if (line.starts_with("time_unit:")) unit = trim(value("time_unit:"));
        else if (line.starts_with("snapshot=")) snaps.emplace_back(), in_tree = false;
        else if (snaps.empty()) continue;
        else if (line.starts_with("time=")) snaps.back().t = std::strtod(std::string(value("time=")).c_str(), nullptr);
        else if (line.starts_with("mem_heap_B=")) snaps.back().heap = std::strtoull(std::string(value("mem_heap_B=")).c_str(), nullptr, 10);
        else if (line.starts_with("mem_heap_extra_B=")) snaps.back().extra = std::strtoull(std::string(value("mem_heap_extra_B=")).c_str(), nullptr, 10);
        else if (line.starts_with("heap_tree=")) {
            snaps.back().peak = value("heap_tree=") == "peak";
            in_tree = value("heap_tree=") != "empty";
        } else if (in_tree && line.starts_with('n')) {
            // " n2: 6000 0x10916B: big (a.c:5)": its depth by its spaces, its bytes, where.
            const size_t colon = line.find(": ");
            if (colon == std::string_view::npos) continue;
            const std::string_view rest = line.substr(colon + 2);
            const size_t sp = rest.find(' ');
            Node n;
            n.depth = static_cast<int>(raw.find_first_not_of(' '));
            n.bytes = std::strtoull(std::string(rest.substr(0, sp)).c_str(), nullptr, 10);
            n.desc = sp == std::string_view::npos ? std::string_view{} : rest.substr(sp + 1);
            snaps.back().tree.push_back(n);
        }
    }
    if (snaps.empty()) return *why = "not massif's (no snapshots)", false;
    const Snap* best = nullptr;
    for (const Snap& sn : snaps)
        if (!sn.tree.empty() && (!best || (sn.peak && !best->peak) || (sn.peak == best->peak && sn.heap > best->heap))) best = &sn;
    Profile& p = *out;
    for (const Snap& sn : snaps) p.heap.push_back({sn.t, sn.heap + sn.extra});
    p.heap_unit = unit == "ms" ? "s" : std::string(unit);
    if (unit == "ms")
        for (Profile::HeapPoint& h : p.heap) h.t /= 1000;
    if (!best) return *why = "massif kept no tree of where the heap was allocated", false;
    // The tree's first level: where the allocator was called; below each,
    // what called that, out to main. A node's own bytes (its children's
    // taken away) are a sample with it and those above it as its stack,
    // innermost first.
    std::vector<std::string> names;  // (the frames' text, kept while they are added)
    std::vector<size_t> path;
    std::vector<Profile::Frame> frames;
    auto frame_for = [](std::string_view d) {
        Profile::Frame f;
        if (d.starts_with("in ") && d.find("places") != std::string_view::npos) {
            f.name = "(below massif's threshold)";
            return f;
        }
        if (d.starts_with("0x")) {
            const size_t c = d.find(": ");
            if (c != std::string_view::npos) d = d.substr(c + 2);
        }
        f.name = d;
        if (d.ends_with(')')) {
            const size_t open = frame_place_open(d);
            if (open != std::string_view::npos) {
                const std::string_view in = d.substr(open + 2, d.size() - open - 3);
                f.name = d.substr(0, open);
                if (in.starts_with("in ")) f.module = in.substr(3);
                else if (const size_t colon = in.rfind(':'); colon != std::string_view::npos) {
                    f.file = in.substr(0, colon);
                    f.line = static_cast<u32>(std::strtoul(std::string(in.substr(colon + 1)).c_str(), nullptr, 10));
                }
            }
        }
        return f;
    };
    const std::vector<Node>& tree = best->tree;
    for (size_t i = 1; i < tree.size(); ++i) {  // ([0]: all the heap, "(heap allocation functions)")
        while (!path.empty() && tree[path.back()].depth >= tree[i].depth) path.pop_back();
        path.push_back(i);
        u64 kids = 0;
        for (size_t k = i + 1; k < tree.size() && tree[k].depth > tree[i].depth; ++k)
            if (tree[k].depth == tree[i].depth + 1) kids += tree[k].bytes;
        if (tree[i].bytes <= kids) continue;
        frames.clear();
        for (const size_t k : path) frames.push_back(frame_for(tree[k].desc));
        // (Innermost first, as the path is: the allocator's caller, then what called it.)
        p.add(frames, tree[i].bytes - kids);
    }
    if (!p.samples) return *why = "massif's tree has nothing in it", false;
    p.unit = "bytes";
    p.kind = "heap";
    p.backend = "massif";
    return true;
}

bool parse_callgrind(std::string_view text, Profile* out, std::string* why, std::stop_token stop) {
    // Names given once, then by number: "fn=(3) main", later "fn=(3)".
    std::unordered_map<std::string, std::string> fl_names, fn_names, ob_names;
    auto named = [](std::unordered_map<std::string, std::string>& names, std::string_view v) {
        v = trim(v);
        if (v.starts_with('(')) {
            const size_t close = v.find(')');
            if (close != std::string_view::npos) {
                const std::string id(v.substr(1, close - 1));
                const std::string_view rest = trim(v.substr(close + 1));
                if (!rest.empty()) names[id] = std::string(rest);
                return names[id];
            }
        }
        return std::string(v);
    };
    struct Fn {
        std::string file, module;
        u64 self = 0;
        std::map<std::pair<std::string, u32>, u64> lines;  // own cost by file and line
        std::map<std::string, std::pair<u64, u32>> calls;    // what it called: inclusive cost, the line it called from
        bool called = false;
    };
    std::map<std::string, Fn> fns;
    std::string events, file, sub_file, module, fn, cfn;
    int positions = 1;  // ("positions: instr line": two numbers before the costs; the line the last)
    std::vector<i64> last(2, 0);
    i64 pending_calls = -1;  // a call's cost line comes next
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = trim(text.substr(at, nl - at));
        at = nl + 1;
        if (stopped(stop, why)) return false;
        if (stopped(stop, why)) return false;
        if (line.empty() || line.front() == '#') continue;
        const char c = line.front();
        if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '*') {
            // A cost line: its positions (each may be relative, or "*" the same), then its costs (the first event's kept).
            size_t k = 0;
            u32 at_line = 0;
            u64 cost = 0;
            int field = 0;
            while (k < line.size()) {
                while (k < line.size() && line[k] == ' ') ++k;
                const size_t e = line.find(' ', k);
                const std::string_view w = line.substr(k, e == std::string_view::npos ? std::string_view::npos : e - k);
                k = e == std::string_view::npos ? line.size() : e;
                if (w.empty()) break;
                if (field < positions) {
                    i64& v = last[static_cast<size_t>(field)];
                    if (w == "*") {
                    } else if (w[0] == '+' || w[0] == '-') {
                        v += std::strtoll(std::string(w).c_str(), nullptr, w.starts_with("+0x") || w.starts_with("-0x") ? 16 : 10);
                    } else {
                        v = std::strtoll(std::string(w).c_str(), nullptr, w.starts_with("0x") ? 16 : 10);
                    }
                    if (field == positions - 1) at_line = static_cast<u32>(std::max<i64>(0, v));
                } else if (field == positions) {
                    cost = std::strtoull(std::string(w).c_str(), nullptr, 10);
                }
                ++field;
            }
            if (fn.empty()) continue;
            Fn& f = fns[fn];
            if (pending_calls >= 0) {
                auto& call = f.calls[cfn];
                if (!call.first) call.second = at_line;
                call.first += cost;
                fns[cfn].called = true;
                pending_calls = -1;
            } else {
                f.self += cost;
                f.lines[{sub_file.empty() ? file : sub_file, at_line}] += cost;
            }
            continue;
        }
        const size_t eq = line.find('=');
        const size_t colon = line.find(':');
        if (colon != std::string_view::npos && (eq == std::string_view::npos || colon < eq)) {
            const std::string_view key = line.substr(0, colon), v = trim(line.substr(colon + 1));
            if (key == "events") events = std::string(v);
            else if (key == "positions") positions = std::max(1, static_cast<int>(std::ranges::count(v, ' ')) + 1), last.assign(static_cast<size_t>(positions), 0);
            continue;
        }
        if (eq == std::string_view::npos) continue;
        const std::string_view key = line.substr(0, eq), v = line.substr(eq + 1);
        if (key == "fl") file = named(fl_names, v), sub_file.clear();
        else if (key == "fi" || key == "fe") sub_file = named(fl_names, v);
        else if (key == "ob") module = named(ob_names, v);
        else if (key == "fn") {
            fn = named(fn_names, v), sub_file.clear();
            Fn& f = fns[fn];
            if (f.file.empty()) f.file = file, f.module = module;
        } else if (key == "cfn") cfn = named(fn_names, v);
        else if (key == "cfl" || key == "cfi") named(fl_names, v);
        else if (key == "cob") named(ob_names, v);
        else if (key == "calls") pending_calls = 1;
    }
    if (fns.empty() || events.empty()) return *why = "not callgrind's (no functions, no events)", false;
    // The call graph as stacks: from each function nothing called, its
    // inclusive cost shared out down the calls it made, each function's own
    // part a sample at its lines (a call back into one already on the stack
    // counted as the caller's own).
    auto incl = [&](const Fn& f) {
        u64 t = f.self;
        for (const auto& [g, c] : f.calls) t += c.first;
        return t;
    };
    u64 total = 0;
    std::vector<std::string_view> roots;
    for (const auto& [name, f] : fns)
        if (!f.called) roots.push_back(name), total += incl(f);
    if (roots.empty()) {
        const auto most = std::ranges::max_element(fns, {}, [&](const auto& kv) { return incl(kv.second); });
        roots.push_back(most->first);
        total = incl(most->second);
    }
    Profile& p = *out;
    std::vector<std::string_view> stack;
    std::vector<u32> call_lines;
    std::vector<Profile::Frame> frames;
    const double least = static_cast<double>(total) * 1e-5;
    auto emit = [&](std::string_view leaf_file, u32 leaf_line, double w) {
        if (w < 0.5) return;
        frames.clear();
        for (size_t k = stack.size(); k-- > 0;) {
            const Fn& f = fns.find(std::string(stack[k]))->second;
            Profile::Frame fr;
            fr.name = stack[k];
            fr.module = f.module;
            fr.file = k + 1 == stack.size() ? leaf_file : std::string_view(f.file);
            fr.line = k + 1 == stack.size() ? leaf_line : call_lines[k];
            frames.push_back(fr);
        }
        p.add(frames, static_cast<u64>(std::llround(w)));
    };
    std::function<void(std::string_view, double)> visit = [&](std::string_view name, double w) {
        if (stop.stop_requested()) return;
        const Fn& f = fns.find(std::string(name))->second;
        const double all = static_cast<double>(incl(f));
        if (all <= 0) return;
        stack.push_back(name);
        call_lines.push_back(0);
        double own = w * static_cast<double>(f.self) / all;
        for (const auto& [g, c] : f.calls) {
            const double wg = w * static_cast<double>(c.first) / all;
            if (std::ranges::find(stack, std::string_view(g)) != stack.end() || stack.size() >= 128 || wg < least) {
                own += wg;
                continue;
            }
            call_lines.back() = c.second;
            visit(g, wg);
        }
        if (own >= 0.5) {
            if (f.self) {
                for (const auto& [where, cost] : f.lines) emit(where.first, where.second, own * static_cast<double>(cost) / static_cast<double>(f.self));
            } else {
                emit(f.file, 0, own);
            }
        }
        stack.pop_back();
        call_lines.pop_back();
    };
    for (const std::string_view r : roots) visit(r, static_cast<double>(incl(fns.find(std::string(r))->second)));
    if (stopped(stop, why)) return false;
    if (!p.samples) return *why = "callgrind counted nothing", false;
    const std::string_view first_event = std::string_view(events).substr(0, events.find(' '));
    p.unit = first_event == "Ir" ? "instructions" : std::string(first_event);
    p.backend = "callgrind";
    return true;
}

namespace {

// A span of time on a thread: when it began and how long it took (in ns), what it was.
struct Span {
    double ts = 0, dur = 0;
    std::string label;
    i64 tid = 0;
    std::string file;  // (where it is in the source, if known)
    u32 line = 0;
};

// Spans nested by what holds what on each thread: each a sample of its own
// time (its children's taken away), with those holding it above it, and
// outer (if any) outside them all. thread: each span's (0: its tid's, named
// "thread N"); base: when 0 was, in ns on the samples' clock.
void add_spans(std::vector<Span>& spans, std::string_view outer, u64 thread, double base, Profile& p) {
    std::ranges::sort(spans, [](const Span& a, const Span& b) { return a.tid != b.tid ? a.tid < b.tid : a.ts != b.ts ? a.ts < b.ts : a.dur > b.dur; });
    std::vector<size_t> stack;
    std::vector<double> kids(spans.size(), 0);
    std::vector<std::vector<size_t>> above(spans.size());
    for (size_t i = 0; i < spans.size(); ++i) {
        while (!stack.empty() && (spans[stack.back()].tid != spans[i].tid || spans[stack.back()].ts + spans[stack.back()].dur <= spans[i].ts)) stack.pop_back();
        if (!stack.empty()) kids[stack.back()] += spans[i].dur;
        above[i] = stack;
        stack.push_back(i);
    }
    std::vector<Profile::Frame> frames;
    std::string thread_name;
    for (size_t i = 0; i < spans.size(); ++i) {
        const double own = std::max(0.0, spans[i].dur - kids[i]);
        if (own <= 0) continue;
        frames.clear();
        Profile::Frame f;
        f.name = spans[i].label, f.file = spans[i].file, f.line = spans[i].line;
        frames.push_back(f);
        for (size_t k = above[i].size(); k-- > 0;) {
            const Span& h = spans[above[i][k]];
            Profile::Frame g;
            g.name = h.label, g.file = h.file, g.line = h.line;
            frames.push_back(g);
        }
        if (!outer.empty()) {
            Profile::Frame g;
            g.name = outer;
            frames.push_back(g);
        }
        if (!thread) thread_name = "thread " + std::to_string(spans[i].tid);
        p.add(frames, static_cast<u64>(std::llround(own)), thread ? thread : static_cast<u64>(spans[i].tid), thread ? outer : std::string_view(thread_name), (base + spans[i].ts) * 1e-9);
    }
}

}  // namespace

bool parse_time_trace(std::string_view text, std::string_view name, u64 thread, Profile* out, std::string* why, double* from, double* to) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) return *why = "not JSON", false;
    const json::Value root = doc.root();
    const json::Value events = root.is_array() ? root : root["traceEvents"];
    if (!events.is_array()) return *why = "not a trace (no traceEvents)", false;
    // (Clang's: times in microseconds from beginningOfTime, which is since the epoch.)
    const double base = root["beginningOfTime"].is_number() ? root["beginningOfTime"].number() : 0;
    std::vector<Span> spans;
    // B events waiting for their E. (Clang since 19 writes a file's parse as
    // an async pair, b and e, its name on the first alone.)
    std::map<std::pair<i64, std::string>, std::vector<std::pair<double, std::string>>> open;
    for (const json::Value e : events) {
        const std::string_view ph = e["ph"].str();
        const bool begins = ph == "B" || ph == "b", ends = ph == "E" || ph == "e";
        if (ph != "X" && !begins && !ends) continue;
        std::string label(e["name"].str());
        if (label.starts_with("Total ")) continue;  // (Clang's sums of each kind, beside the spans)
        const std::string_view detail = e["args"]["detail"].str();
        const i64 tid = e["tid"].integer();
        const double ts = e["ts"].number() * 1000;
        if (ends) {
            auto it = open.find({tid, label});
            if (it == open.end() || it->second.empty()) continue;
            const double dur = ts - it->second.back().first;
            spans.push_back({ts - dur, dur, std::move(it->second.back().second), tid, {}, 0});
            it->second.pop_back();
            continue;
        }
        const std::string kind = label;
        if (!detail.empty()) label += ": " + (detail.starts_with('/') ? std::filesystem::path(detail).lexically_normal().string() : std::string(detail));  // ("/usr/bin/../lib/...": as short as it goes)
        if (begins) {
            open[{tid, kind}].emplace_back(ts, std::move(label));
            continue;
        }
        const double dur = e["dur"].number() * 1000;
        spans.push_back({ts, dur, std::move(label), tid, {}, 0});
    }
    if (spans.empty()) return *why = "no spans in it", false;
    double first = spans[0].ts, last = 0;
    for (const Span& sp : spans) first = std::min(first, sp.ts), last = std::max(last, sp.ts + sp.dur);
    if (from && to) *from = std::min(*from, (base * 1000 + first) * 1e-9), *to = std::max(*to, (base * 1000 + last) * 1e-9);
    else out->seconds = (last - first) * 1e-9;
    add_spans(spans, name, thread ? thread : 1, base * 1000, *out);
    out->unit = "ns";
    out->kind = "build";
    out->backend = "time trace";
    return true;
}

bool parse_tracy_csv(std::string_view text, Profile* out, std::string* why, std::stop_token stop) {
    // tracy-csvexport -u: a line for each zone run, "name,src_file,src_line,
    // ns_since_start,exec_time_ns,thread[,value]" (a name with commas in
    // quotes); by the header's names.
    std::vector<Span> spans;
    std::vector<std::string> head;
    int c_name = -1, c_file = -1, c_line = -1, c_start = -1, c_time = -1, c_thread = -1;
    auto split = [](std::string_view l) {
        std::vector<std::string> f;
        std::string cur;
        bool q = false;
        for (size_t i = 0; i < l.size(); ++i) {
            const char c = l[i];
            if (q) {
                if (c == '"' && i + 1 < l.size() && l[i + 1] == '"') cur += '"', ++i;
                else if (c == '"') q = false;
                else cur += c;
            } else if (c == '"') q = true;
            else if (c == ',') f.push_back(std::move(cur)), cur.clear();
            else cur += c;
        }
        f.push_back(std::move(cur));
        return f;
    };
    double last = 0;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = trim(text.substr(at, nl - at));
        at = nl + 1;
        if (stopped(stop, why)) return false;
        if (l.empty()) continue;
        std::vector<std::string> f = split(l);
        if (head.empty()) {
            head = f;
            for (int i = 0; i < static_cast<int>(f.size()); ++i) {
                const std::string& h = f[static_cast<size_t>(i)];
                if (h == "name") c_name = i;
                else if (h == "src_file") c_file = i;
                else if (h == "src_line") c_line = i;
                else if (h == "ns_since_start") c_start = i;
                else if (h == "exec_time_ns") c_time = i;
                else if (h == "thread") c_thread = i;
            }
            if (c_name < 0 || c_start < 0 || c_time < 0) return *why = "not tracy-csvexport -u's zones (it needs -u: each zone run, not their sums)", false;
            continue;
        }
        const int most = std::max({c_name, c_start, c_time, c_thread, c_file, c_line});
        if (static_cast<int>(f.size()) <= most) continue;
        Span s;
        s.label = f[static_cast<size_t>(c_name)];
        if (c_file >= 0) s.file = f[static_cast<size_t>(c_file)];
        if (c_line >= 0) s.line = static_cast<u32>(std::strtoul(f[static_cast<size_t>(c_line)].c_str(), nullptr, 10));
        s.ts = std::strtod(f[static_cast<size_t>(c_start)].c_str(), nullptr);
        s.dur = std::strtod(f[static_cast<size_t>(c_time)].c_str(), nullptr);
        s.tid = c_thread >= 0 ? std::strtoll(f[static_cast<size_t>(c_thread)].c_str(), nullptr, 10) : 0;
        last = std::max(last, s.ts + s.dur);
        spans.push_back(std::move(s));
    }
    if (spans.empty()) return *why = "no zones in it", false;
    add_spans(spans, {}, 0, 0, *out);
    out->seconds = last * 1e-9;
    out->unit = "ns";
    out->backend = "Tracy";
    return true;
}

bool parse_ninja_log(std::string_view text, Profile* out, std::string* why) {
    struct Edge {
        u64 start = 0, end = 0;
        std::string target;
    };
    std::vector<Edge> edges;  // (the last build's, a line for each output)
    for (NinjaStep& e : ninja_log_read(text))
        if (e.last)
            for (std::string& o : e.outs) edges.push_back({e.start, e.end, std::move(o)});
    if (edges.empty()) return *why = "no steps in it", false;
    // Each step on the lowest lane free when it started (as many lanes as
    // ran at once), weighing how long it took; its kind (by the output's
    // extension) above it.
    std::ranges::sort(edges, [](const Edge& a, const Edge& b) { return a.start != b.start ? a.start < b.start : a.target < b.target; });
    std::vector<u64> lane_free;
    Profile& p = *out;
    u64 end = 0;
    for (const Edge& e : edges) end = std::max(end, e.end);
    p.seconds = static_cast<double>(end - edges.front().start) / 1000;
    std::vector<Profile::Frame> frames;
    for (const Edge& e : edges) {
        size_t lane = 0;
        while (lane < lane_free.size() && lane_free[lane] > e.start) ++lane;
        if (lane == lane_free.size()) lane_free.push_back(0);
        lane_free[lane] = e.end;
        const std::string_view t = e.target;
        const std::string_view kind = ninja_step_kind(t);
        frames.clear();
        Profile::Frame leaf, outer;
        leaf.name = t;
        outer.name = kind;
        frames.push_back(leaf);
        frames.push_back(outer);
        const std::string lane_name = "job " + std::to_string(lane + 1);
        p.add(frames, (e.end - e.start) * 1'000'000, lane + 1, lane_name, static_cast<double>(e.start) / 1000);
    }
    p.unit = "ns";
    p.kind = "build";
    p.backend = "ninja";
    return true;
}

bool parse_speedscope(std::string text, Profile* out, std::string* why, std::stop_token stop) {
    json::Doc doc;
    if (!doc.parse(std::move(text))) return *why = "not JSON", false;
    const json::Value root = doc.root();
    const json::Value frames = root["shared"]["frames"];
    if (!frames.is_array() || !root["profiles"].is_array()) return *why = "not speedscope's (no shared frames, no profiles)", false;
    struct F {
        std::string name, file;
        u32 line = 0;
    };
    std::vector<F> fs;
    for (const json::Value f : frames) fs.push_back({std::string(f["name"].str()), std::string(f["file"].str()), static_cast<u32>(f["line"].integer())});
    Profile& p = *out;
    std::vector<Profile::Frame> stack;
    auto frame = [&](i64 i) {
        Profile::Frame f;
        if (i >= 0 && static_cast<size_t>(i) < fs.size()) f.name = fs[static_cast<size_t>(i)].name, f.file = fs[static_cast<size_t>(i)].file, f.line = fs[static_cast<size_t>(i)].line;
        else f.name = "?";
        return f;
    };
    std::string unit;
    u64 thread = 0;
    for (const json::Value pr : root["profiles"]) {
        ++thread;
        const std::string_view u = pr["unit"].str();
        const double scale = u == "nanoseconds" ? 1 : u == "microseconds" ? 1e3 : u == "milliseconds" ? 1e6 : u == "seconds" ? 1e9 : 1;
        const std::string this_unit = u == "bytes" ? "bytes" : scale != 1 || u == "nanoseconds" ? "ns" : "samples";
        if (unit.empty()) unit = this_unit;
        else if (unit != this_unit) return *why = "its profiles count in different units", false;
        const std::string name = pr["name"].exists() ? std::string(pr["name"].str()) : "profile " + std::to_string(thread);
        if (pr["type"].str() == "sampled") {
            // (Side by side, a sample and its weight: an array's element by its
            // number is found by walking to it.)
            const json::Value weights = pr["weights"];
            auto weight = weights.begin();
            for (const json::Value s : pr["samples"]) {
                if (stopped(stop, why)) return false;
                stack.clear();
                for (const json::Value f : s) stack.push_back(frame(f.integer()));
                std::ranges::reverse(stack);  // (written root first)
                double w = 1;
                if (weight != weights.end()) w = (*weight).number(1), ++weight;
                p.add(stack, static_cast<u64>(std::llround(w * scale)), thread, name);
            }
        } else if (pr["type"].str() == "evented") {
            // (Each stretch between events weighs its length, for what was open through it.)
            std::vector<i64> open;
            double last = pr["startValue"].number(0);
            for (const json::Value e : pr["events"]) {
                if (stopped(stop, why)) return false;
                const double at = e["at"].number(last);
                if (!open.empty() && at > last) {
                    stack.clear();
                    for (size_t k = open.size(); k-- > 0;) stack.push_back(frame(open[k]));
                    p.add(stack, static_cast<u64>(std::llround((at - last) * scale)), thread, name, last * scale * 1e-9);
                }
                last = at;
                const i64 f = e["frame"].integer(-1);
                if (e["type"].str() == "O") open.push_back(f);
                else if (e["type"].str() == "C") {
                    const auto it = std::find(open.rbegin(), open.rend(), f);
                    if (it != open.rend()) open.erase(std::next(it).base(), open.end());
                }
            }
            p.seconds = std::max(p.seconds, (pr["endValue"].number(last) - pr["startValue"].number(0)) * scale * 1e-9);
        } else {
            return *why = "a speedscope profile of a kind this reader doesn't know (" + std::string(pr["type"].str()) + ")", false;
        }
    }
    if (!p.samples) return *why = "no samples in it", false;
    p.unit = unit;
    p.backend = "speedscope";
    if (p.program.empty()) p.program = std::string(root["name"].str());
    return true;
}

bool read_rocpd(SqlDb& db, std::stop_token stop, Profile* out, std::string* why) {
    Profile& p = *out;
    auto meta = ask(db, "SELECT * FROM rocpd_metadata", stop, why);
    if (!meta) {
        if (!stop.stop_requested()) *why = "not a rocpd database (no rocpd_metadata in it)";
        return false;
    }
    std::string schema, created;
    for (u64 r = 0; r < meta->rows(); ++r) {
        if (meta->cell(r, 1) == "schema_version") schema = meta->cell(r, 2);
        if (meta->cell(r, 1) == "schema_creation_time") created = meta->cell(r, 2);
    }
    std::string ignore;
    if (auto pr = ask(db, "SELECT command, hostname FROM processes ORDER BY start LIMIT 1", stop, &ignore); pr && pr->rows()) {
        const std::string cmd = pr->cell(0, 0);
        const size_t sp = cmd.find(' ');
        p.program = cmd.substr(0, sp);
        if (sp != std::string::npos) p.args = cmd.substr(sp + 1);
        p.host = pr->cell(0, 1);
    }
    std::string gpu;
    std::map<std::string, std::string> gpu_names;  // (by absolute_index: "RX 7900 XT (gfx1100)", for the lanes)
    GpuNumbers gpu_number;
    if (auto a = ask(db, "SELECT product_name, name, absolute_index FROM rocpd_info_agent WHERE type = 'GPU' ORDER BY absolute_index", stop, &ignore); a && a->rows()) {
        gpu = a->cell(0, 0).empty() ? a->cell(0, 1) : a->cell(0, 0) + " (" + a->cell(0, 1) + ")";
        std::map<std::string, int> of_name;
        for (u64 r = 0; r < a->rows(); ++r) {
            std::string& name = gpu_names[a->cell(r, 2)];
            name = a->cell(r, 0).empty() ? a->cell(r, 1) : a->cell(r, 0) + " (" + a->cell(r, 1) + ")";
            gpu_number.add(std::strtoull(a->cell(r, 2).c_str(), nullptr, 10));
        }
        for (const auto& g : gpu_names) ++of_name[g.second];
        for (auto& [agent, name] : gpu_names)  // (several of one model, as eight MI300X: which one, first)
            if (of_name[name] > 1) name = "GPU " + std::to_string(gpu_number(std::strtoull(agent.c_str(), nullptr, 10))) + " " + name;
    }
    // (SQLite's CURRENT_TIMESTAMP, which rocpd's is: UTC; shown in this machine's time, as a profile blit records is)
    if (std::tm t{}; std::sscanf(created.c_str(), "%d-%d-%d %d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) == 6) {
        t.tm_year -= 1900, t.tm_mon -= 1;
        const std::time_t at = ::timegm(&t);
        std::tm local{};
        char when[8];
        if (::localtime_r(&at, &local) && std::strftime(when, sizeof when, "%H:%M", &local)) p.when = when;
    }
    p.backend = "rocpd " + schema + (gpu.empty() ? "" : " \xC2\xB7 " + gpu);
    p.kind = "gpu";
    p.unit = "ns";

    // Each dispatch a sample of its kernel, weighing how long it ran, on its queue's lane.
    auto ks = ask(db, "SELECT name, start, \"end\", agent_abs_index, queue FROM kernels ORDER BY start", stop, why);
    if (!ks) return false;
    double t0 = INFINITY, t1 = -INFINITY;
    std::map<std::string, u64> lanes;
    auto lane = [&](const std::string& name) {
        auto [it, fresh] = lanes.try_emplace(name, lanes.size() + 1);
        return it->second;
    };
    std::vector<Profile::Frame> frames(2);
    const std::string kernels = "Kernels", copies = "Memory copies", runtime = "ROCm runtime";
    for (u64 r = 0; r < ks->rows(); ++r) {
        if ((r & 0xfff) == 0 && stopped(stop, why)) return false;
        const std::string name = ks->cell(r, 0);
        const double start = number(ks->cell(r, 1)), end = number(ks->cell(r, 2));
        if (!std::isfinite(start) || !std::isfinite(end) || end < start) continue;
        // (Its GPU by name where there are two, an iGPU beside a card: "GPU 1" says which only to the runtime.)
        const auto named = gpu_names.size() > 1 ? gpu_names.find(ks->cell(r, 3)) : gpu_names.end();
        const std::string dev = named != gpu_names.end() ? named->second : "GPU " + std::to_string(gpu_number(std::strtoull(ks->cell(r, 3).c_str(), nullptr, 10)));
        const std::string where = dev + " \xC2\xB7 " + (ks->cell(r, 4).empty() ? std::string("queue") : ks->cell(r, 4));
        frames[0] = {name, name.starts_with("__amd_rocclr") ? runtime : p.program, {}, 0};
        frames[1] = {kernels, {}, {}, 0};
        p.add(frames, static_cast<u64>(end - start), lane(where), where, start * 1e-9);
        t0 = std::min(t0, start), t1 = std::max(t1, end);
    }
    // And each memory copy, on a lane of its own.
    if (auto cs = ask(db, "SELECT name, start, \"end\" FROM memory_copies ORDER BY start", stop, &ignore)) {
        for (u64 r = 0; r < cs->rows(); ++r) {
            if ((r & 0xfff) == 0 && stopped(stop, why)) return false;
            const std::string name = rocm_copy_name(cs->cell(r, 0));
            const double start = number(cs->cell(r, 1)), end = number(cs->cell(r, 2));
            if (!std::isfinite(start) || !std::isfinite(end) || end < start) continue;
            frames[0] = {name, runtime, {}, 0};
            frames[1] = {copies, {}, {}, 0};
            p.add(frames, static_cast<u64>(end - start), lane(copies), copies, start * 1e-9);
            t0 = std::min(t0, start), t1 = std::max(t1, end);
        }
    }
    // The CPU's samples (rocprof-sys's: timer_sampling, overflow_sampling),
    // each frame of a sample a row of its own, outermost first, at the
    // sample's time: a stack again, rocprof-sys's own frames left out and
    // the sampler's signal handler cut off (from the trampoline in). Each
    // weighs its thread's time between samples (the median, in ns).
    const bool gpu_seen = p.samples > 0;
    if (auto ss = ask(db,
                      "SELECT tid, timestamp, json_extract(extdata, '$.name'), json_extract(extdata, '$.file'), json_extract(line_info, '$.file'), json_extract(line_info, '$.line') "
                      "FROM samples WHERE category IN ('timer_sampling', 'overflow_sampling') ORDER BY tid, timestamp, event_id",
                      stop, &ignore);
        ss && ss->rows()) {
        struct Frame {
            std::string name, module, file;
            u32 line = 0;
        };
        struct Sample {
            double t = 0;
            std::vector<Frame> stack;  // (outermost first)
        };
        std::map<std::string, std::vector<Sample>> by_thread;
        bool cut = false;
        for (u64 r = 0; r < ss->rows(); ++r) {
            if ((r & 0xfff) == 0 && stopped(stop, why)) return false;
            const std::string tid = ss->cell(r, 0);
            const double t = number(ss->cell(r, 1));
            std::vector<Sample>& v = by_thread[tid];
            if (v.empty() || v.back().t != t) v.push_back({t, {}}), cut = false;
            if (cut) continue;
            std::string name = ss->cell(r, 2), module = ss->cell(r, 3);
            if (name == "__sigaction" || name == "__restore_rt" || name == "__kernel_rt_sigreturn") {
                cut = true;  // (from here in, the sampler's handler)
                continue;
            }
            if (module.find("librocprof-sys") != std::string::npos) continue;
            const std::string line = ss->cell(r, 5);
            v.back().stack.push_back({std::move(name), std::move(module), ss->cell(r, 4), static_cast<u32>(std::strtoul(line.c_str(), nullptr, 10))});
        }
        std::vector<Profile::Frame> stack;
        for (auto& [tid, samples] : by_thread) {
            std::vector<double> gaps;
            for (size_t i = 1; i < samples.size(); ++i) gaps.push_back(samples[i].t - samples[i - 1].t);
            double w = 1e6;  // (one sample alone: a millisecond)
            if (!gaps.empty()) {
                std::nth_element(gaps.begin(), gaps.begin() + static_cast<std::ptrdiff_t>(gaps.size() / 2), gaps.end());
                if (gaps[gaps.size() / 2] > 0) w = gaps[gaps.size() / 2];
            }
            const std::string where = "CPU \xC2\xB7 thread " + tid;
            const u64 l = lane(where);
            for (const Sample& s : samples) {
                if (stopped(stop, why)) return false;
                if (s.stack.empty()) continue;
                stack.clear();
                for (auto it = s.stack.rbegin(); it != s.stack.rend(); ++it) stack.push_back({it->name, it->module, it->file, it->line});
                p.add(stack, static_cast<u64>(w), l, where, s.t * 1e-9);
                t0 = std::min(t0, s.t), t1 = std::max(t1, s.t + w);
            }
        }
        if (!gpu_seen && p.samples) p.kind = "time";  // (the CPU's alone)
    }
    if (!p.samples) return *why = "no kernel dispatches, memory copies or CPU samples in it (traced without --kernel-trace?)", false;
    p.seconds = (t1 - t0) * 1e-9;
    return true;
}

namespace {

// Another machine's profile: its source files are that machine's.
void files_there(const std::string& path, Profile* out) {
    std::string host, there;
    if (!split_remote(path, &host, &there)) return;
    const std::string prefix = remote_prefix(host);
    files_on(prefix, out);
    if (!out->isa) return;
    auto isa = std::make_shared<IsaSamples>();
    for (const auto& [file, by_line] : *out->isa) (*isa)[file.starts_with('/') ? prefix + file : file] = by_line;
    out->isa = std::move(isa);
}

}  // namespace

bool read_profile_file(const std::string& path, std::stop_token stop, Profile* out, std::string* why) {
    if (is_db_path(path)) {
        std::unique_ptr<SqlDb> db;
        if (is_remote(path)) {
            std::string there;
            std::shared_ptr<Remote> r;
            r = remote_for(path, &there, kRemoteWaitMs, stop);
            if (!r) return *why = remote_error(path), false;
            if (r->agent_level() >= 7) {
                db = SqlDb::on(std::move(r), there, why);
            } else {
                std::string bytes;
                if (!fs_read_range(path, 0, ~0ull, kRemoteDbMost, &bytes, why, stop)) return false;
                db = SqlDb::from_bytes(bytes, why);
            }
        } else {
            db = SqlDb::open_file(path, why);
        }
        if (!db) return false;
        if (!read_rocpd(*db, stop, out, why)) return false;
        if (out->program.empty()) out->program = std::string(base_of(path));
        return true;
    }
    // Python's that Python reads: cProfile's and line_profiler's, by the
    // helper, run where the file is (there, for another machine's).
    const std::string_view ext = std::string_view(path).substr(std::min(path.size(), path.find_last_of('.') + 1));
    if (ext == "prof" || ext == "pstats" || ext == "cprof" || ext == "lprof") {
        std::string host, there, folder, name;
        const bool remote = split_remote(path, &host, &there);
        const size_t slash = path.find_last_of('/');
        folder = slash == std::string::npos ? "." : path.substr(0, slash ? slash : 1);
        name = path.substr(slash + 1);
        std::string text;
        const std::string cmd = kPython + sh_word(kPyprofHelper) + " " + sh_word(name);
        if (fs_kind(path) != 1) return *why = fs_kind(folder) == 2 ? "there is no such file" : "there is no such folder: " + folder, false;
        const bool ran = fs_run(folder, cmd, &text, 120'000, stop);
        if (stopped(stop, why)) return false;
        if (!ran || text.empty())
            return *why = "Python could not read it (" + std::string(remote ? "on " + host : "here") + "; is python3 installed?)", false;
        if (!parse_pyprof(text, out, why, stop)) return false;
        if (out->program.empty()) out->program = name;
        files_there(path, out);
        return true;
    }
    // perf's perf.data, Instruments' .trace: read by the profiler that made it.
    {
        std::string head, ignore;
        if (!path.ends_with(".trace") && !path.ends_with(".trace/")) (void)fs_read_range(path, 0, 8, 8, &head, &ignore, stop);  // (not read: no header to know it by)
        if (is_recording(path, head)) return read_recording(path, stop, out, why);
    }
    // Tracy's capture (.tracy): its zones, each run, by tracy-csvexport there.
    if (path.ends_with(".tracy")) {
        std::string host, there = path;
        split_remote(path, &host, &there);
        const std::string quoted = sh_quote(there);
        std::string said;
        const std::string dir = path.substr(0, path.find_last_of('/'));
        const bool ran = fs_run(dir.empty() ? "/" : dir, "tracy-csvexport -u " + quoted, &said, 300'000, stop);
        if (stopped(stop, why)) return false;
        if (!ran || said.empty())
            return *why = "tracy-csvexport could not read it (is Tracy's csvexport installed" + (host.empty() ? std::string() : " on " + hop_label(host)) + "?)", false;
        if (!parse_tracy_csv(said, out, why, stop)) return false;
        out->program = std::string(base_of(path));
        return true;
    }
    // heaptrack's recording (heaptrack.prog.PID.gz or .zst): heaptrack_print
    // there makes of it what was allocated at the peak as collapsed stacks,
    // and the heap over time as massif's.
    if (const std::string_view name = base_of(path); name.starts_with("heaptrack.") && (name.ends_with(".gz") || name.ends_with(".zst"))) {
        std::string host, there = path;
        split_remote(path, &host, &there);
        const std::string quoted = sh_quote(there);
        const std::string cmd = "d=$(mktemp -d) && heaptrack_print -f " + quoted +
                                " -F \"$d/f\" --flamegraph-cost-type peak -M \"$d/m\" >/dev/null 2>&1; [ -s \"$d/f\" ] && cat \"$d/f\" && echo '#blit-massif' && cat \"$d/m\" 2>/dev/null; e=$?; rm -rf \"$d\"; exit $e";
        std::string said;
        const std::string dir = path.substr(0, path.find_last_of('/'));
        const bool ran = fs_run(dir.empty() ? "/" : dir, cmd, &said, 300'000, stop);
        if (stopped(stop, why)) return false;
        if (!ran || said.empty())
            return *why = "heaptrack_print could not read it (is heaptrack installed" + (host.empty() ? std::string() : " on " + hop_label(host)) + "?)", false;
        const size_t cut = said.find("#blit-massif\n");
        const std::string_view folded = std::string_view(said).substr(0, cut), massif = cut == std::string::npos ? std::string_view{} : std::string_view(said).substr(cut + 13);
        Profile over_time;
        std::string ignore;
        if (!massif.empty()) parse_massif(massif, &over_time, &ignore, stop);  // (its heap over time only)
        if (!parse_collapsed(folded, out, why, stop)) return false;
        out->heap = std::move(over_time.heap);
        out->heap_unit = over_time.heap_unit;
        out->unit = "bytes";
        out->kind = "heap";
        out->backend = "heaptrack";
        out->program = std::string(name);
        return true;
    }
    std::string text;
    if (!fs_read_whole(path, &text, why, kFileMost, stop)) return false;
    // rocprofv3's PC samples ("run_pc_sampling_stochastic.csv"), with the kernels traced beside them ("run_kernel_trace.csv");
    // or its thread trace's stats ("stats_ui_output_agent_38380_dispatch_1.csv": each instruction's cycles).
    const bool att = path.ends_with(".csv") && text.starts_with("\"CodeObj\",\"Vaddr\",\"Instruction\",\"Hitcount\"");
    if (const size_t at = path.rfind("_pc_sampling_"); att || (at != std::string::npos && path.ends_with(".csv"))) {
        if (att) {
            if (!parse_thread_trace_stats(std::move(text), out, why, stop)) return false;
        } else {
            std::string kernels, ignore;
            (void)fs_read_whole(path.substr(0, at) + "_kernel_trace.csv", &kernels, &ignore, kFileMost, stop);  // (not there: left empty, which is said below)
            if (!parse_pc_samples(std::move(text), std::move(kernels), out, why, stop)) return false;
        }
        if (out->program.empty()) out->program = std::string(base_of(path));
        files_there(path, out);
        return true;
    }
    // Proton's: its kernels are found in the Python by the cache of the Triton that ran them, on its machine.
    if (proton_profile(text)) {
        const size_t slash = path.find_last_of('/');
        std::string listed;
        const bool cache = fs_run(slash == std::string::npos ? "." : path.substr(0, std::max<size_t>(slash, 1)), "sh -c " + sh_quote(triton_list_script(2000)), &listed, 60000, stop);
        if (!parse_proton(std::move(text), cache ? triton_places(triton_list_read(listed)) : std::map<std::string, std::pair<std::string, u32>>{}, out, why)) return false;
        if (out->program.empty()) out->program = std::string(base_of(path));
        files_there(path, out);
        return true;
    }
    const std::string_view t = trim(text);
    // Python's -X importtime, kept in a file: each module's import.
    if (is_importtime(t)) {
        const bool ok = parse_importtime(t, out, nullptr, why);
        if (ok && out->program.empty()) out->program = std::string(base_of(path));
        return ok;
    }
    // Valgrind's: massif's heap snapshots, callgrind's call graph.
    if (t.starts_with("desc:") && t.find("\nsnapshot=") != std::string_view::npos) {
        const bool ok = parse_massif(t, out, why, stop);
        if (ok && out->program.empty()) out->program = std::string(base_of(path));
        return ok;
    }
    if (t.starts_with("# callgrind format") || ((t.starts_with("version:") || t.starts_with("creator:")) && t.find("\nevents:") != std::string_view::npos)) {
        const bool ok = parse_callgrind(t, out, why, stop);
        if (ok && out->program.empty()) out->program = std::string(base_of(path));
        return ok;
    }
    if (t.starts_with("name,src_file,src_line,ns_since_start")) {  // (tracy-csvexport -u's)
        const bool ok = parse_tracy_csv(t, out, why, stop);
        if (ok && out->program.empty()) out->program = std::string(base_of(path));
        return ok;
    }
    // A build's times: ninja's log of its steps; Clang's -ftime-trace (a Chrome trace) of one file's compile.
    if (t.starts_with("# ninja log v")) {
        const bool ok = parse_ninja_log(t, out, why);
        if (ok && out->program.empty()) out->program = std::string(base_of(path));
        return ok;
    }
    if (t.starts_with('{') && t.substr(0, 64).find("\"traceEvents\"") != std::string_view::npos) {
        const bool ok = parse_time_trace(t, {}, 0, out, why, nullptr, nullptr);
        if (ok && out->program.empty()) out->program = std::string(base_of(path));
        return ok;
    }
    if (t.starts_with('{')) {
        if (t.substr(0, 64).find("\"blit_matlab_profile\"") != std::string_view::npos) {
            const bool ok = parse_matlab_profile(t, out, why, stop);
            if (ok && out->program.empty()) out->program = std::string(base_of(path));
            return ok;
        }
        if (t.find("\"blit_profile\"") != std::string_view::npos) return Profile::from_json(text, out, why);
        // (What blit's runner of a Python program wrote: each line's time, or its threads' waits.)
        if (const std::string_view start = t.substr(0, 64); start.find("\"blit_pyprof\"") != std::string_view::npos || start.find("\"blit_pyrun\"") != std::string_view::npos) {
            const bool ok = start.find("\"blit_pyprof\"") != std::string_view::npos ? parse_pyprof(t, out, why, stop) : pyrun_waits_profile(t, out, why);
            if (ok) mark_own_python(out);
            if (ok && out->program.empty()) out->program = std::string(base_of(path));
            if (std::string host, there; ok && split_remote(path, &host, &there)) files_on(remote_prefix(host), out);
            return ok;
        }
        if (t.find("\"elapsed_time_sec\"") != std::string_view::npos && t.find("\"files\"") != std::string_view::npos) return parse_scalene(std::move(text), out, why, stop);
        const bool ok = parse_speedscope(std::move(text), out, why, stop);
        if (ok && out->program.empty()) out->program = std::string(base_of(path));
        return ok;
    }
    std::string not_collapsed;
    if (parse_collapsed(t, out, &not_collapsed, stop)) {
        out->program = std::string(base_of(path));
        return true;
    }
    if (stopped(stop, why)) return false;
    *out = Profile{};
    if (parse_perf_script(t, {}, out, why, 1, nullptr, stop) && out->samples && out->funcs.size() > 1) return true;  // (a sample with a frame: perf script reads any line as a sample)
    if (stopped(stop, why)) return false;
    *out = Profile{};
    *why = "not a profile this reader knows (rocpd, speedscope, collapsed stacks, perf script, cProfile, line_profiler, Scalene, Proton, blit's own)";
    return false;
}

namespace {

// clang-format off
const char kPyprofHelper[] = R"PY(# blit's reader of Python's profiles that only Python reads: cProfile's
# (pstats, marshal) and line_profiler's .lprof (a pickle). Writes one line
# of JSON for blit (profread.cpp): its frames (name, file, line) and its
# stacks (frame numbers, the outermost first) each with its weight in ns.
import collections, json, marshal, os, pickle, sys

path = sys.argv[1]
here = os.path.dirname(os.path.abspath(path))
out = {"blit_pyprof": 1, "frames": [], "stacks": [], "note": ""}
ids = {}


def where(file):  # (a relative path, as cProfile keeps a script run by its name: from the profile's folder, where it is there)
    if file and not os.path.isabs(file) and not file.startswith("<") and file != "~":
        full = os.path.join(here, file)
        if os.path.exists(full):
            return os.path.normpath(full)
    return file


def frame(file, line, name):
    key = (file, line, name)
    i = ids.get(key)
    if i is None:
        i = ids[key] = len(out["frames"])
        if file == "~":  # (a built-in: "<built-in method time.sleep>", in no file)
            out["frames"].append([name, "", 0])
        else:
            out["frames"].append([name, where(file), line])
    return i


class Stats:  # (line_profiler's LineStats, read without line_profiler)
    def __init__(self, *a, **k):
        if len(a) >= 2:
            self.timings, self.unit = a[0], a[1]

    def __setstate__(self, state):
        self.__dict__.update(state if isinstance(state, dict) else state[1] if isinstance(state, tuple) and len(state) > 1 and isinstance(state[1], dict) else {})


# What a LineStats is made of: plain values and the containers of them,
# each by its name. Nothing else a pickle asks for is given to it, whatever
# module it is in.
PLAIN = {("builtins", t.__name__): t for t in (bool, int, float, complex, str, bytes, bytearray, list, dict, tuple, set, frozenset, object)}
PLAIN.update({("collections", t.__name__): t for t in (collections.OrderedDict, collections.defaultdict)})


class Reader(pickle.Unpickler):
    def find_class(self, module, name):
        if module.split(".")[0] == "line_profiler" and name == "LineStats":
            return Stats
        if (module, name) in PLAIN:
            return PLAIN[module, name]
        raise pickle.UnpicklingError("not line_profiler's: %s.%s" % (module, name))


with open(path, "rb") as f:
    head = f.read(1)
    f.seek(0)
    if head == b"\x80":
        try:
            stats = Reader(f).load()
        except Exception as e:
            print(json.dumps({"error": "not line_profiler's .lprof (%s)" % e}))
            sys.exit(0)
        out["tool"] = "line_profiler"
        unit = float(getattr(stats, "unit", 1e-6) or 1e-6)
        hits = 0
        for (file, first, name), lines in sorted(getattr(stats, "timings", {}).items()):
            for line, n, t in lines:
                hits += n
                out["stacks"].append([[frame(file, line, name)], int(round(t * unit * 1e9)), n])
        # (Its seconds: the longest a function profiled took, its lines'
        # times together; one called by another is in the other's.)
        funcs = {}
        for (file, first, name), lines in getattr(stats, "timings", {}).items():
            funcs[(file, first, name)] = funcs.get((file, first, name), 0) + sum(t for _, _, t in lines) * unit
        out["seconds"] = max(funcs.values(), default=0)
        if not out["stacks"]:
            out["note"] = "no line was run while it profiled (none decorated, or none called)"
    else:
        try:
            raw = marshal.load(f)
        except Exception as e:
            print(json.dumps({"error": "not cProfile's (%s)" % e}))
            sys.exit(0)
        if not isinstance(raw, dict):
            print(json.dumps({"error": "not cProfile's (no table of functions)"}))
            sys.exit(0)
        out["tool"] = "cProfile"
        # cProfile keeps each function's own time (tt) and time with what it
        # called (ct), and the same for each caller: not stacks. They are
        # made from it, each function's time shared out among its callers
        # as each caller's call of it took (as gprof2dot and flameprof do).
        callees = {}
        for fn, (cc, nc, tt, ct, callers) in raw.items():
            for caller, edge in callers.items():
                callees.setdefault(caller, []).append((fn, edge[3] if len(edge) > 3 else edge))
        roots = [fn for fn, v in raw.items() if not v[4] or all(c == fn for c in v[4])]

        def reach(starts):
            seen, todo = set(starts), list(starts)
            while todo:
                for kid, _ in callees.get(todo.pop(), ()):
                    if kid in raw and kid not in seen:
                        seen.add(kid)
                        todo.append(kid)
            return seen

        # A function called only from a cycle it is in (python -m cProfile -m:
        # exec, runpy's _run_code, exec again) has no caller-less root above
        # it: the heaviest left out is a root too, until all that took time is in.
        covered = reach(roots)
        top = max((v[3] for v in raw.values()), default=0)
        while True:
            left = [fn for fn in raw if fn not in covered and raw[fn][3] > top * 0.01]
            if not left:
                break
            fn = max(left, key=lambda f: raw[f][3])
            roots.append(fn)
            covered |= reach([fn])
        total = sum(raw[fn][3] for fn in roots) or 1e-9
        out["seconds"] = total  # (what its roots took with what they called: no sample keeps a time)
        least = total * 1e-5  # (a path under a hundred-thousandth of it not followed)
        budget = [200000]

        def walk(fn, t, path):
            if budget[0] <= 0:
                return
            cc, nc, tt, ct, callers = raw[fn]
            share = t / ct if ct > 0 else 0
            path.append(frame(*fn))
            own = tt * share
            if own > 0:
                out["stacks"].append([list(path), int(round(own * 1e9))])
                budget[0] -= 1
            for kid, edge_ct in sorted(callees.get(fn, ()), key=lambda k: -k[1]):
                kt = edge_ct * share
                if kt < least or kid not in raw:
                    continue
                if frame(*kid) in path:  # (recursion: its time is in the call it came round to already, whose own time and callees are of every level)
                    continue
                walk(kid, kt, path)
            path.pop()

        for fn in sorted(roots, key=lambda r: -raw[r][3]):
            walk(fn, raw[fn][3], [])
        if budget[0] <= 0:
            out["note"] = "its call tree cut at 200,000 paths"
        out["calls"] = sum(v[1] for v in raw.values())
print(json.dumps(out))
)PY";
// clang-format on

}  // namespace

}  // namespace blit
