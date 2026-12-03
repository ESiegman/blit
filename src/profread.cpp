#include "profread.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

#include "fsio.hpp"
#include "json.hpp"
#include "profile.hpp"
#include "remote.hpp"
#include "build.hpp"
#include "sql.hpp"
#include "table.hpp"

namespace blit {

namespace {

constexpr u64 kFileMost = 1ull << 30;     // (a profile's file read whole, at most)
constexpr u64 kRemoteDbMost = 512ull << 20;  // (a database fetched from an older agent's machine)

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return s;
}

std::string_view base_of(std::string_view path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

// "func (file.py:12)", py-spy's and Tachyon's way of naming a frame with its line.
Profile::Frame frame_of(std::string_view s) {
    Profile::Frame f;
    f.name = s;
    if (s.ends_with(')')) {
        const size_t open = s.rfind(" (");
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

// A Python function's file in a library (site-packages, the standard
// library) or Python's own (a built-in, a frozen module): not the
// program's.
bool python_library(std::string_view file) {
    return file.empty() || file.front() == '<' || file.find("/site-packages/") != std::string_view::npos || file.find("/dist-packages/") != std::string_view::npos ||
           file.find("/lib/python3") != std::string_view::npos || file.find("/lib/pypy") != std::string_view::npos;
}

void mark_own_python(Profile* p) {
    for (size_t i = 1; i < p->funcs.size(); ++i) p->funcs[i].own = !python_library(p->funcs[i].file);
}

// The Python where a file is, to read it with: the project's virtual
// environment's (in its folder or one above), else python3.
constexpr const char* kPythonNear =
    "for d in . .. ../.. ../../..; do for v in .venv venv; do if [ -x \"$d/$v/bin/python\" ]; then exec \"$d/$v/bin/python\" \"$@\"; fi; done; done; "
    "exec python3 \"$@\"";

extern const char kPyprofHelper[];

}  // namespace

const char* pyprof_helper() { return kPyprofHelper; }

bool parse_pyprof(std::string_view text, Profile* out, std::string* why) {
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
    for (const json::Value s : root["stacks"]) {
        stack.clear();
        const json::Value ids = s.at(0);
        for (size_t k = ids.size(); k-- > 0;) {  // (written outermost first)
            const i64 i = ids.at(k).integer(-1);
            if (i < 0 || static_cast<size_t>(i) >= fs.size()) return *why = "the helper's frames do not match its stacks", false;
            const F& f = fs[static_cast<size_t>(i)];
            stack.push_back({f.name, f.file.empty() ? std::string_view("built-in") : std::string_view(f.file), f.file, f.line});
        }
        if (stack.empty()) continue;
        const u64 w = static_cast<u64>(std::max<i64>(0, s.at(1).integer()));
        if (w == 0) continue;  // (a line that ran in no measurable time)
        p.add(stack, w);
        if (lines && s.size() > 2 && !stack.front().file.empty()) p.lines[std::string(stack.front().file)][stack.front().line].hits += static_cast<u64>(s.at(2).integer());
    }
    if (!p.samples) return *why = std::string(root["note"].str().empty() ? std::string_view("no time in it") : root["note"].str()), false;
    p.unit = "ns";
    p.backend = std::string(root["tool"].str());
    p.note = std::string(root["note"].str());
    if (lines) {
        if (!p.note.empty()) p.note += "; ";
        p.note += "each line's time is with what it called: a function that calls another that was profiled counts that time too";
    }
    mark_own_python(&p);
    return true;
}

bool parse_scalene(std::string text, Profile* out, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::move(text))) return *why = "not JSON", false;
    const json::Value root = doc.root();
    if (!root["files"].is_object() || !root["elapsed_time_sec"].exists()) return *why = "not Scalene's (no files, no elapsed_time_sec)", false;
    Profile& p = *out;
    const double elapsed = root["elapsed_time_sec"].number(0);
    std::vector<Profile::Frame> stack;
    std::vector<std::string> keep;  // (the frames' names and files, alive while added)
    // Its stacks: "file func:line;" each, the outermost first, with the
    // Python and native seconds spent in them.
    for (const json::Value s : root["stacks"]) {
        const json::Value frames = s.at(0), t = s.at(1);
        const double secs = t["python_time"].number(0) + t["c_time"].number(0);
        if (!frames.is_array() || secs <= 0) continue;
        keep.clear();
        keep.reserve(frames.size() * 2);
        stack.clear();
        for (size_t k = frames.size(); k-- > 0;) {
            std::string_view f = trim(frames.at(k).str());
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
        std::snprintf(b, sizeof b, "its memory at most %.1f MB (line %lld of %s)", mb, static_cast<long long>(root["max_footprint_lineno"].integer()),
                      std::string(base_of(root["max_footprint_fname"].str())).c_str());
        p.note = b;
    }
    mark_own_python(&p);
    return true;
}

namespace {
}  // namespace

bool parse_pc_samples(std::string samples, std::string kernels, Profile* out, std::string* why) {
    Profile& p = *out;
    auto s = CsvSource::from_bytes(std::move(samples), "samples.csv", {}, {}, why);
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
        if (auto k = CsvSource::from_bytes(std::move(kernels), "kernel_trace.csv", {}, {}, &ignore)) {
            const i64 id = column_of(*k, "Dispatch_Id"), name = column_of(*k, "Kernel_Name"), agent = column_of(*k, "Agent_Id");
            if (id >= 0 && name >= 0)
                for (u64 r = 0; r < k->rows(); ++r)
                    dispatches[k->cell(r, static_cast<u32>(id))] = {k->cell(r, static_cast<u32>(name)), agent >= 0 ? k->cell(r, static_cast<u32>(agent)) : std::string()};
        }
    }
    auto cell = [&](u64 r, i64 c) { return c < 0 ? std::string() : s->cell(r, static_cast<u32>(c)); };
    std::map<std::string, u64> lanes;
    std::vector<Profile::Frame> frames(1);
    double t0 = INFINITY, t1 = -INFINITY;
    std::string kernel, file;
    for (u64 r = 0; r < s->rows(); ++r) {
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

bool parse_collapsed(std::string_view text, Profile* out, std::string* why) {
    Profile& p = *out;
    std::vector<std::string_view> parts;
    std::vector<Profile::Frame> frames;
    size_t lines = 0;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = trim(text.substr(at, nl - at));
        at = nl + 1;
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

bool parse_speedscope(std::string text, Profile* out, std::string* why) {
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
            const json::Value samples = pr["samples"], weights = pr["weights"];
            for (size_t i = 0; i < samples.size(); ++i) {
                stack.clear();
                const json::Value s = samples.at(i);
                for (size_t k = s.size(); k-- > 0;) stack.push_back(frame(s.at(k).integer()));  // (written root first)
                const double w = i < weights.size() ? weights.at(i).number(1) : 1;
                p.add(stack, static_cast<u64>(std::llround(w * scale)), thread, name);
            }
        } else if (pr["type"].str() == "evented") {
            // (Each stretch between events weighs its length, for what was open through it.)
            std::vector<i64> open;
            double last = pr["startValue"].number(0);
            for (const json::Value e : pr["events"]) {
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
    if (auto a = ask(db, "SELECT product_name, name FROM rocpd_info_agent WHERE type = 'GPU' ORDER BY absolute_index", stop, &ignore); a && a->rows())
        gpu = a->cell(0, 0).empty() ? a->cell(0, 1) : a->cell(0, 0) + " (" + a->cell(0, 1) + ")";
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
        if ((r & 0xfff) == 0 && stop.stop_requested()) return false;
        const std::string name = ks->cell(r, 0);
        const double start = number(ks->cell(r, 1)), end = number(ks->cell(r, 2));
        if (!std::isfinite(start) || !std::isfinite(end) || end < start) continue;
        const std::string where = "GPU " + ks->cell(r, 3) + " \xC2\xB7 " + (ks->cell(r, 4).empty() ? std::string("queue") : ks->cell(r, 4));
        frames[0] = {name, name.starts_with("__amd_rocclr") ? runtime : p.program, {}, 0};
        frames[1] = {kernels, {}, {}, 0};
        p.add(frames, static_cast<u64>(end - start), lane(where), where, start * 1e-9);
        t0 = std::min(t0, start), t1 = std::max(t1, end);
    }
    // And each memory copy, on a lane of its own.
    if (auto cs = ask(db, "SELECT name, start, \"end\" FROM memory_copies ORDER BY start", stop, &ignore)) {
        for (u64 r = 0; r < cs->rows(); ++r) {
            std::string name = cs->cell(r, 0);
            if (name.starts_with("MEMORY_COPY_")) {  // ("MEMORY_COPY_HOST_TO_DEVICE": "Host to device")
                name = name.substr(12);
                for (char& c : name) c = c == '_' ? ' ' : static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
                if (!name.empty()) name[0] = static_cast<char>(name[0] - 'a' + 'A');
            }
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
            if ((r & 0xfff) == 0 && stop.stop_requested()) return false;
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

bool read_profile_file(const std::string& path, std::stop_token stop, Profile* out, std::string* why) {
    if (is_db_path(path)) {
        std::unique_ptr<SqlDb> db;
        if (is_remote(path)) {
            std::string there;
            std::shared_ptr<Remote> r;
            for (int waited = 0; !r && waited < 30000 && !stop.stop_requested(); waited += 200) r = remote_for(path, &there, 200);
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
    // helper, run with the Python where the file is (there, for another
    // machine's).
    const std::string_view ext = path.substr(std::min(path.size(), path.find_last_of('.') + 1));
    if (ext == "prof" || ext == "pstats" || ext == "cprof" || ext == "lprof") {
        std::string host, there, folder, name;
        const bool remote = split_remote(path, &host, &there);
        const size_t slash = path.find_last_of('/');
        folder = slash == std::string::npos ? "." : path.substr(0, slash ? slash : 1);
        name = path.substr(slash + 1);
        std::string text;
        const std::string cmd = std::string("sh -c ") + sh_word(kPythonNear) + " sh -c " + sh_word(kPyprofHelper) + " " + sh_word(name);
        if (!fs_run(folder, cmd, &text, 120000) || text.empty())
            return *why = "Python could not read it (" + std::string(remote ? "on " + host : "here") + "; is python3 installed?)", false;
        if (!parse_pyprof(text, out, why)) return false;
        if (out->program.empty()) out->program = name;
        if (remote) {
            const std::string prefix = remote_prefix(host);
            for (ProfileFunc& f : out->funcs)
                if (f.file.starts_with('/')) f.file = prefix + f.file;
            std::map<std::string, std::map<u32, ProfileLine>> lines;
            for (auto& [file, by_line] : out->lines) lines[file.starts_with('/') ? prefix + file : file] = std::move(by_line);
            out->lines = std::move(lines);
        }
        return true;
    }
    std::string text;
    if (!fs_read_whole(path, &text, why, kFileMost, stop)) return false;
    // rocprofv3's PC samples ("run_pc_sampling_stochastic.csv"), with the kernels traced beside them ("run_kernel_trace.csv").
    if (const size_t at = path.rfind("_pc_sampling_"); at != std::string::npos && path.ends_with(".csv")) {
        std::string kernels, ignore;
        fs_read_whole(path.substr(0, at) + "_kernel_trace.csv", &kernels, &ignore, kFileMost, stop);
        if (!parse_pc_samples(std::move(text), std::move(kernels), out, why)) return false;
        if (out->program.empty()) out->program = std::string(base_of(path));
        // (another machine's samples: their source files are that machine's)
        if (std::string host, there; split_remote(path, &host, &there)) {
            const std::string prefix = remote_prefix(host);
            for (ProfileFunc& f : out->funcs)
                if (f.file.starts_with('/')) f.file = prefix + f.file;
            std::map<std::string, std::map<u32, ProfileLine>> lines;
            for (auto& [file, by_line] : out->lines) lines[file.starts_with('/') ? prefix + file : file] = std::move(by_line);
            out->lines = std::move(lines);
        }
        return true;
    }
    const std::string_view t = trim(text);
    if (t.starts_with('{')) {
        if (t.find("\"blit_profile\"") != std::string_view::npos) return Profile::from_json(text, out, why);
        if (t.find("\"elapsed_time_sec\"") != std::string_view::npos && t.find("\"files\"") != std::string_view::npos) return parse_scalene(std::move(text), out, why);
        const bool ok = parse_speedscope(std::move(text), out, why);
        if (ok && out->program.empty()) out->program = std::string(base_of(path));
        return ok;
    }
    std::string not_collapsed;
    if (parse_collapsed(t, out, &not_collapsed)) {
        out->program = std::string(base_of(path));
        return true;
    }
    *out = Profile{};
    if (parse_perf_script(t, {}, out, why) && out->samples && out->funcs.size() > 1) return true;  // (a sample with a frame: perf script reads any line as a sample)
    *out = Profile{};
    *why = "not a profile this reader knows (rocpd, speedscope, collapsed stacks, perf script, cProfile, line_profiler, Scalene, blit's own)";
    return false;
}

namespace {

// clang-format off
const char kPyprofHelper[] = R"PY(# blit's reader of Python's profiles that only Python reads: cProfile's
# (pstats, marshal) and line_profiler's .lprof (a pickle). Writes one line
# of JSON for blit (profread.cpp): its frames (name, file, line) and its
# stacks (frame numbers, the outermost first) each with its weight in ns.
import json, marshal, os, pickle, sys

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


class Reader(pickle.Unpickler):
    def find_class(self, module, name):
        if module.startswith("line_profiler") and name == "LineStats":
            return Stats
        if module in ("builtins", "copyreg", "collections", "_codecs"):
            return super().find_class(module, name)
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
        total = sum(raw[fn][3] for fn in roots) or 1e-9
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
                if frame(*kid) in path:  # (recursion: its time stays with the call that came round again)
                    out["stacks"].append([list(path) + [frame(*kid)], int(round(kt * 1e9))])
                    budget[0] -= 1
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
