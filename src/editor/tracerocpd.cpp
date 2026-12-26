// rocpd into a TraceIndex (tracereaders.hpp): rocprofv3's and rocprof-sys's
// database, through its views (rocprofiler-sdk's data_views.sql):
// - regions: each thread's API calls (HIP, HSA) and its markers (ROCTx),
//   each process a group with its threads under it, markers on a track
//   of their own beside each thread's calls;
// - kernels: each GPU a group, its queues under it, each dispatch with its
//   grid, workgroup, LDS and scratch;
// - memory_copies: a group of their own, a track for each direction;
// - memory_allocations: into TraceAbout::use, and a counter of what is in
//   use under each GPU;
// - counters (rocprof-sys's telemetry), each a track under its process,
//   where the database has them.
// An API call and the dispatch or copy it made share their correlation id:
// rocprofiler-sdk's own, which rocpd keeps as each event's stack_id (its
// corr_id column is the external one: a ROCTx range's, or 0), as an
// MI300X's rocprofv3 1.4.1 trace showed (2026-12-04).
// Apart from tracereaders.cpp because it needs SQLite (sql.hpp), which
// blit's agent doesn't carry. read_trace_file, which reads each kind (and
// strace's and fs_usage's output, systrace.hpp; uftrace's and magic-trace's
// recordings, tracecpu.hpp), is here too.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>

#include <sys/stat.h>
#include <time.h>

#include "amount.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "gpulinks.hpp"
#include "inflate.hpp"
#include "itrace.hpp"
#include "json.hpp"
#include "nsysexport.hpp"
#include "remote.hpp"
#include "sql.hpp"
#include "strutil.hpp"
#include "sysview.hpp"
#include "systrace.hpp"
#include "tracecpu.hpp"
#include "gfxcapture.hpp"
#include "rgpfile.hpp"
#include "tracereaders.hpp"

namespace blit {

namespace {

constexpr u64 kMost = 8'000'000;  // rows asked for at most, of a query
constexpr u64 kFileMost = 1ull << 30;         // (a JSON trace read whole, at most)
constexpr u64 kRemoteDbMost = 512ull << 20;  // (a database fetched from an older agent's machine)

constexpr u64 kGzipMost = 2ull << 30;  // (a gzipped trace unpacked, PyTorch's export_chrome_trace to a .json.gz, a CI artefact's)

std::unique_ptr<SqlTable> ask(SqlDb& db, std::string_view sql, std::stop_token stop, std::string* why, u64 most = kMost, bool* more = nullptr) {
    bool cut = false;
    return db.query(sql, most, std::move(stop), "trace", more ? more : &cut, why);
}

u64 whole(const std::string& s) { return s.empty() ? 0 : std::strtoull(s.c_str(), nullptr, 10); }

// "MEMORY_COPY_HOST_TO_DEVICE": "Host to device"
std::string copy_name(std::string name) {
    if (!name.starts_with("MEMORY_COPY_")) return name;
    name = name.substr(12);
    for (char& c : name) c = c == '_' ? ' ' : static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    if (!name.empty()) name[0] = static_cast<char>(name[0] - 'a' + 'A');
    return name;
}

}  // namespace

bool read_rocpd_trace(SqlDb& db, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why, u64 most) {
    std::string cut_views;  // (those with more rows than are asked for: said in the heading)
    // (A view or a column an older database has not is left out; any other
    // failure, a link that dropped or a database that is busy, fails the read.)
    std::string failed;
    const auto ask = [&](SqlDb& of, std::string_view sql, std::stop_token until, std::string* bad) -> std::unique_ptr<SqlTable> {
        if (!failed.empty()) return nullptr;
        bool cut = false;
        bad->clear();
        auto t = blit::ask(of, sql, until, bad, most, &cut);
        if (!t && !until.stop_requested() && bad->find("no such ") == std::string::npos) failed = bad->empty() ? "the database did not answer" : *bad;
        if (t && cut) {
            const size_t from = sql.find(" FROM ") + 6;
            cut_views += (cut_views.empty() ? "" : ", ") + std::string(sql.substr(from, sql.find(' ', from) - from));
        }
        return t;
    };
    std::string ignore;
    auto meta = ask(db, "SELECT * FROM rocpd_metadata", stop, &ignore);
    if (!meta) {
        if (!stop.stop_requested()) *why = failed.empty() ? "not a rocpd database (no rocpd_metadata in it)" : failed;
        return false;
    }
    std::string schema;
    for (u64 r = 0; r < meta->rows(); ++r)
        if (meta->cell(r, 1) == "schema_version") schema = meta->cell(r, 2);
    about->no_source = "rocprofv3 keeps an API call's place only with its call stacks";
    about->kind = "rocpd" + (schema.empty() ? std::string() : " " + schema);

    // Processes, named for their programs.
    std::map<std::string, std::string> commands;
    if (auto pr = ask(db, "SELECT pid, command, hostname FROM processes ORDER BY start", stop, &ignore)) {
        for (u64 r = 0; r < pr->rows(); ++r) {
            std::string cmd = pr->cell(r, 1);
            if (about->program.empty()) about->program = cmd.substr(0, cmd.find(' '));
            if (about->host.empty()) about->host = pr->cell(r, 2);
            cmd = cmd.substr(0, cmd.find(' '));
            commands[pr->cell(r, 0)] = cmd.substr(cmd.find_last_of('/') + 1);
        }
    }
    // The GPUs, what joins them (rocprofiler-sdk keeps each as the driver
    // describes it: its place on the bus, its links to the others).
    GpuTraffic traffic;
    if (auto a = ask(db, "SELECT absolute_index, product_name, extdata FROM rocpd_info_agent WHERE type = 'GPU' ORDER BY absolute_index", stop, &ignore)) {
        std::vector<json::Doc> said(a->rows());
        std::map<i64, u32> node;  // (the driver's number of each)
        for (u64 r = 0; r < a->rows(); ++r) {
            const u32 g = traffic.gpu(about->host, static_cast<u32>(whole(a->cell(r, 0))));
            traffic.gpus[g].name = a->cell(r, 1);
            if (!said[r].parse(a->cell(r, 2))) continue;
            const json::Value v = said[r].root();
            node[v["node_id"].integer(-1)] = g;
            if (const u32 at = static_cast<u32>(v["location_id"].integer())) {
                char bus[32];
                std::snprintf(bus, sizeof bus, "%x:%02x:%02x.%x", static_cast<u32>(v["domain"].integer()), at >> 8 & 0xFF, at >> 3 & 0x1F, at & 7);
                traffic.gpus[g].bus = bus;
            }
        }
        for (const json::Doc& d : said)
            for (const json::Value l : d.root()["io_links"]) {
                const auto from = node.find(l["node_from"].integer(-1)), to = node.find(l["node_to"].integer(-1));
                const i64 type = l["type"].integer();
                if (from == node.end() || to == node.end() || (type != 11 && type != 2)) continue;  // (HSA's: 11 is XGMI, 2 PCI Express)
                traffic.add_link({from->second, to->second, type == 11 ? "XGMI" : "PCIe", 0, l["max_bandwidth"].number() / 1000, false});
            }
        if (!traffic.links.empty()) traffic.links_from = "the trace";
    }
    std::map<std::string, std::string> agents;  // absolute index: its name
    if (auto a = ask(db, "SELECT absolute_index, product_name, name FROM rocpd_info_agent WHERE type = 'GPU' ORDER BY absolute_index", stop, &ignore)) {
        for (u64 r = 0; r < a->rows(); ++r) {
            const std::string name = a->cell(r, 1).empty() ? a->cell(r, 2) : a->cell(r, 1) + " (" + a->cell(r, 2) + ")";
            agents[a->cell(r, 0)] = name;
            if (about->gpu.empty()) about->gpu = name;
        }
    }

    // The tracks: processes first (by pid), then GPUs, then copies.
    std::map<std::string, u32> procs, gpus;
    std::map<std::pair<std::string, std::string>, u32> threads, markers, queues;
    std::map<std::string, u32> copy_tracks;
    GpuUse& use = *about->use;
    i32 copies_group = -1;
    auto proc = [&](const std::string& pid) {
        if (auto it = procs.find(pid); it != procs.end()) return it->second;
        const auto c = commands.find(pid);
        return procs[pid] = out->track((c != commands.end() && !c->second.empty() ? c->second : std::string("Process")) + " " + pid, -1, TraceKind::kGroup, static_cast<u32>(procs.size()));
    };
    auto thread = [&](const std::string& pid, const std::string& tid) {
        if (auto it = threads.find({pid, tid}); it != threads.end()) return it->second;
        return threads[{pid, tid}] = out->track((pid == tid ? "Main thread " : "Thread ") + tid, static_cast<i32>(proc(pid)), TraceKind::kThread, static_cast<u32>(whole(tid) * 2));
    };
    auto marker = [&](const std::string& pid, const std::string& tid) {
        if (auto it = markers.find({pid, tid}); it != markers.end()) return it->second;
        const u32 of = thread(pid, tid);
        return use.markers[of] = markers[{pid, tid}] = out->track("Markers " + tid, static_cast<i32>(proc(pid)), TraceKind::kMarker, static_cast<u32>(whole(tid) * 2 + 1));
    };
    auto gpu = [&](const std::string& index) {
        if (auto it = gpus.find(index); it != gpus.end()) return it->second;
        const auto a = agents.find(index);
        return gpus[index] = out->track("GPU " + index + (a != agents.end() ? " \xC2\xB7 " + a->second : std::string()), -1, TraceKind::kGroup, 1000 + static_cast<u32>(whole(index)));
    };
    auto queue = [&](const std::string& index, const std::string& name) {
        if (auto it = queues.find({index, name}); it != queues.end()) return it->second;
        const u32 g = gpu(index);
        return queues[{index, name}] = out->track(name.empty() ? std::string("Queue") : name, static_cast<i32>(g), TraceKind::kQueue, static_cast<u32>(queues.size()));
    };

    // The API calls and markers.
    if (auto rs = ask(db,
                      "SELECT category, name, pid, tid, start, \"end\", stack_id, json_extract(line_info, '$.file'), json_extract(line_info, '$.line') "
                      "FROM regions ORDER BY start",
                      stop, &ignore)) {
        for (u64 r = 0; r < rs->rows(); ++r) {
            if ((r & 0xfff) == 0 && stop.stop_requested()) return false;
            const std::string cat = rs->cell(r, 0), pid = rs->cell(r, 2), tid = rs->cell(r, 3);
            const u64 t0 = whole(rs->cell(r, 4)), t1 = whole(rs->cell(r, 5));
            if (t1 < t0) continue;
            const bool is_marker = cat.find("MARKER") != std::string::npos;
            const std::string file = rs->cell(r, 7), line = rs->cell(r, 8);
            const std::string place = file.empty() ? std::string() : file + ":" + (line.empty() ? std::string("1") : line);
            std::string detail = cat;
            out->span(is_marker ? marker(pid, tid) : thread(pid, tid), t0, t1, rs->cell(r, 1), is_marker ? 0 : whole(rs->cell(r, 6)), std::move(detail), place);
            out->span_of(cat, {});
            ++(is_marker ? about->markers : about->api);
        }
    }

    // The dispatches, each on its GPU's queue.
    if (auto ks = ask(db,
                      "SELECT name, agent_abs_index, queue, queue_id, start, \"end\", stack_id, grid_x, grid_y, grid_z, workgroup_x, workgroup_y, workgroup_z, lds_size, scratch_size, dispatch_id "
                      "FROM kernels ORDER BY start",
                      stop, &ignore)) {
        for (u64 r = 0; r < ks->rows(); ++r) {
            if ((r & 0xfff) == 0 && stop.stop_requested()) return false;
            const u64 t0 = whole(ks->cell(r, 4)), t1 = whole(ks->cell(r, 5));
            if (t1 < t0) continue;
            std::string q = ks->cell(r, 2);
            if (q.empty() && !ks->cell(r, 3).empty()) q = "Queue " + ks->cell(r, 3);
            const u32 on = queue(ks->cell(r, 1), q);
            use.queue(on, use.device("GPU " + ks->cell(r, 1)));
            const std::string detail = "dispatch " + ks->cell(r, 15) + " \xC2\xB7 grid " + ks->cell(r, 7) + "\xC3\x97" + ks->cell(r, 8) + "\xC3\x97" + ks->cell(r, 9) + " \xC2\xB7 workgroup " + ks->cell(r, 10) + "\xC3\x97" + ks->cell(r, 11) + "\xC3\x97" + ks->cell(r, 12) +
                                       " \xC2\xB7 LDS " + size_text(whole(ks->cell(r, 13))) + " \xC2\xB7 scratch " + size_text(whole(ks->cell(r, 14)));
            out->span(on, t0, t1, ks->cell(r, 0), whole(ks->cell(r, 6)), detail);
            ++about->dispatches;
        }
    }

    // The copies, a track for each direction.
    // (An older database's view says less of the agents, or nothing.)
    const auto of_agents = ask(db, "SELECT sum(name IN ('src_agent_type', 'dst_agent_type')), sum(name IN ('src_agent_abs_index', 'dst_agent_abs_index')) FROM pragma_table_info('memory_copies')", stop, &ignore);
    auto has = [&](u32 c) { return of_agents && of_agents->rows() && whole(of_agents->cell(0, c)) == 2; };
    const std::string of_each = std::string(has(0) ? "src_agent_type, dst_agent_type, " : "'', '', ") + (has(1) ? "src_agent_abs_index, dst_agent_abs_index" : "0, 0");
    if (auto cs = ask(db, "SELECT name, start, \"end\", stack_id, size, src_device, dst_device, " + of_each + " FROM memory_copies ORDER BY start", stop, &ignore)) {
        for (u64 r = 0; r < cs->rows(); ++r) {
            if ((r & 0xfff) == 0 && stop.stop_requested()) return false;
            const u64 t0 = whole(cs->cell(r, 1)), t1 = whole(cs->cell(r, 2));
            if (t1 < t0) continue;
            const std::string name = copy_name(cs->cell(r, 0));
            if (copies_group < 0) copies_group = static_cast<i32>(out->track("Memory copies", -1, TraceKind::kGroup, 2000));
            auto it = copy_tracks.find(name);
            if (it == copy_tracks.end()) it = copy_tracks.emplace(name, out->track(name, copies_group, TraceKind::kCopy, static_cast<u32>(copy_tracks.size()))).first;
            const u64 size = whole(cs->cell(r, 4));
            if (GpuUse::Way way; GpuUse::way_of(name, &way)) use.copies.push_back({t0, t1, size, whole(cs->cell(r, 3)), use.device("GPU " + cs->cell(r, way == GpuUse::Way::kIn ? 10 : 9)), it->second, way, false, -1});
            out->span(it->second, t0, t1, name + " " + size_text(size), whole(cs->cell(r, 3)), cs->cell(r, 5) + " \xE2\x86\x92 " + cs->cell(r, 6) + " \xC2\xB7 " + size_text(size));
            ++about->copies;
            if (cs->cell(r, 7) == "GPU" && cs->cell(r, 8) == "GPU" && cs->cell(r, 9) != cs->cell(r, 10))
                traffic.copies.push_back({t0, t1, size, whole(cs->cell(r, 3)), traffic.gpu(about->host, static_cast<u32>(whole(cs->cell(r, 9)))), traffic.gpu(about->host, static_cast<u32>(whole(cs->cell(r, 10)))), ""});
        }
    }

    // What was allocated and freed. (Scratch is the queues' own: it comes and goes with the kernels.)
    if (auto ms = ask(db, "SELECT pid, start, type, agent_abs_index, agent_type, address, size, stack_id FROM memory_allocations WHERE level IS NOT 'SCRATCH' ORDER BY start", stop, &ignore)) {
        for (u64 r = 0; r < ms->rows(); ++r) {
            if ((r & 0xfff) == 0 && stop.stop_requested()) return false;
            const std::string pid = ms->cell(r, 0), type = ms->cell(r, 2), index = ms->cell(r, 3);
            const bool frees = type == "FREE", host = ms->cell(r, 4) == "CPU";
            if (!frees && type != "ALLOC") continue;
            // (A free says no agent: any pool of its process's will do.)
            const std::string process = out->tracks()[proc(pid)].name;
            const auto known = std::ranges::find(use.pools, process, &GpuUse::Pool::process);
            if (frees && known == use.pools.end()) continue;
            const u32 pool = frees ? static_cast<u32>(known - use.pools.begin()) : use.pool(process, host ? "Host" : "GPU " + index, "", static_cast<i32>(proc(pid)), 900000 + static_cast<u32>(whole(index)));
            use.events.push_back({whole(ms->cell(r, 1)), whole(ms->cell(r, 5)), whole(ms->cell(r, 6)), whole(ms->cell(r, 7)), pool, -1, 0, frees, -1});
        }
        use.settle(out);
    }

    // The CPU's samples (rocprof-sys's: each frame of a sample a row of its
    // own, outermost first), as spans on a track of each thread's: the
    // function it was in (its innermost frame, rocprof-sys's own and its
    // signal handler's left out), lasting until the next sample (a
    // millisecond at most).
    if (auto ss = ask(db,
                      "SELECT pid, tid, timestamp, json_extract(extdata, '$.name'), json_extract(extdata, '$.file'), json_extract(line_info, '$.file'), json_extract(line_info, '$.line') "
                      "FROM samples WHERE category IN ('timer_sampling', 'overflow_sampling') ORDER BY tid, timestamp, event_id",
                      stop, &ignore);
        ss && ss->rows()) {
        struct Sample {
            std::string pid, tid, name, place;
            u64 t = 0;
            bool cut = false;
        };
        std::vector<Sample> got;
        for (u64 r = 0; r < ss->rows(); ++r) {
            if ((r & 0xfff) == 0 && stop.stop_requested()) return false;
            const u64 t = whole(ss->cell(r, 2));
            const std::string tid = ss->cell(r, 1);
            if (got.empty() || got.back().t != t || got.back().tid != tid) got.push_back({ss->cell(r, 0), tid, {}, {}, t, false});
            Sample& s = got.back();
            if (s.cut) continue;
            const std::string name = ss->cell(r, 3), module = ss->cell(r, 4);
            if (name == "__sigaction" || name == "__restore_rt" || name == "__kernel_rt_sigreturn") {
                s.cut = true;  // (from here in, the sampler's handler)
                continue;
            }
            if (module.find("librocprof-sys") != std::string::npos) continue;
            s.name = name;
            s.place = ss->cell(r, 5).empty() ? std::string() : ss->cell(r, 5) + ":" + ss->cell(r, 6);
        }
        std::map<std::pair<std::string, std::string>, u32> sampled;
        for (size_t i = 0; i < got.size(); ++i) {
            const Sample& s = got[i];
            if (s.name.empty()) continue;
            const bool next = i + 1 < got.size() && got[i + 1].tid == s.tid;
            const u64 t1 = s.t + std::min<u64>(1'000'000, next && got[i + 1].t > s.t ? got[i + 1].t - s.t : 1'000'000);
            auto it = sampled.find({s.pid, s.tid});
            if (it == sampled.end())
                it = sampled.emplace(std::pair{s.pid, s.tid}, out->track("CPU samples " + s.tid, static_cast<i32>(proc(s.pid)), TraceKind::kThread, static_cast<u32>(whole(s.tid) * 2 + 1) + 500000)).first;
            out->span(it->second, s.t, t1, s.name, 0, "CPU sample", s.place);
            ++about->samples;
        }
    }

    // Counters sampled over time (rocprof-sys's telemetry: busy, temperature, power, memory), each on its process.
    const std::string sampled = "rocpd_pmc_event E "
                                "JOIN rocpd_sample S ON S.event_id = E.event_id AND S.guid = E.guid "
                                "JOIN rocpd_info_pmc I ON I.id = E.pmc_id AND I.guid = E.guid "
                                "JOIN rocpd_info_process P ON P.id = I.pid AND P.guid = I.guid ";
    auto ps = ask(db, "SELECT I.name, P.pid, S.timestamp, E.value, A.absolute_index FROM " + sampled + "LEFT JOIN rocpd_info_agent A ON A.id = I.agent_id AND A.guid = I.guid ORDER BY S.timestamp", stop, &ignore);
    if (!ps) ps = ask(db, "SELECT I.name, P.pid, S.timestamp, E.value, NULL FROM " + sampled + "ORDER BY S.timestamp", stop, &ignore);
    if (ps) {
        struct Counter {
            u32 track = 0;
            // One of a GPU's links: the KB it has carried since the GPU
            // started, shown as what it carries a second.
            bool sum = false;
            u64 at = 0;
            double kb = -1;
        };
        std::map<std::tuple<std::string, std::string, std::string>, Counter> counters;
        for (u64 r = 0; r < ps->rows(); ++r) {
            const std::string name = ps->cell(r, 0), pid = ps->cell(r, 1), agent = ps->cell(r, 4);
            const auto [it, fresh] = counters.try_emplace({pid, name, agent});
            Counter& c = it->second;
            const u64 at = whole(ps->cell(r, 2));
            const double value = std::strtod(ps->cell(r, 3).c_str(), nullptr);
            if (fresh) {
                const std::string low = str_lower(name);
                const bool reads = low.find("read") != std::string::npos, writes = low.find("write") != std::string::npos;
                c.sum = !agent.empty() && low.find("xgmi") != std::string::npos && (reads || writes);
                if (c.sum) {
                    const size_t link = low.rfind("link");
                    const std::string which = link == std::string::npos ? std::string() : low.substr(low.find_first_of("0123456789", link) == std::string::npos ? low.size() : low.find_first_of("0123456789", link));
                    const std::string said = "XGMI link" + (which.empty() ? std::string("s") : " " + which) + (reads ? " read" : " written") + " (GB/s)";
                    const u32 g = traffic.gpu(about->host, static_cast<u32>(whole(agent)));
                    if (traffic.group < 0) traffic.group = static_cast<i32>(out->track("GPU links", -1, TraceKind::kGroup, 1900));
                    c.track = out->track("GPU " + agent + " \xC2\xB7 " + said, traffic.group, TraceKind::kCounter, 1000 + static_cast<u32>(counters.size()));
                    traffic.counters.push_back({g, said, c.track});
                } else {
                    c.track = out->track(name, static_cast<i32>(proc(pid)), TraceKind::kCounter, 1000000 + static_cast<u32>(counters.size()));
                }
            }
            if (!c.sum) {
                out->counter(c.track, at, value);
                continue;
            }
            if (c.kb >= 0 && at > c.at && value >= c.kb) out->counter(c.track, c.at, (value - c.kb) * 1024 / static_cast<double>(at - c.at));
            c.at = at, c.kb = value;
        }
    }
    if (!failed.empty() && !stop.stop_requested()) return *why = "not all of it could be read: " + failed, false;
    if (!traffic.copies.empty() || !traffic.counters.empty()) {
        gpu_traffic_tracks(&traffic, about->links_of, out);
        about->traffic = std::make_shared<GpuTraffic>(std::move(traffic));
    }
    if (stop.stop_requested()) return false;
    if (!cut_views.empty()) about->said = "cut at " + (most % 1'000'000 ? std::to_string(most) : std::to_string(most / 1'000'000) + " million") + " rows: " + cut_views;
    if (!out->finish(stop)) return *why = "Stopped", false;
    if (!about->api && !about->dispatches && !about->copies && !about->markers && !about->samples && use.events.empty()) return *why = "no API calls, dispatches or copies in it (traced without --hip-trace or --kernel-trace?)", false;
    return true;
}

bool is_trace_path(std::string_view path) {
    return is_nsys_path(path) || path.ends_with(".otf2") || path.ends_with(".rgp") || path.ends_with(".SVDat") || path.ends_with(".svdat") || path.ends_with(".SVdat");
}

std::unique_ptr<SqlDb> open_trace_db(const std::string& path, std::stop_token stop, std::string* why) {
    if (!is_remote(path)) return SqlDb::open_file(path, why);
    std::string there;
    std::shared_ptr<Remote> r;
    for (int waited = 0; !r && waited < 30000 && !stop.stop_requested(); waited += 200) r = remote_for(path, &there, 200);
    if (!r) return *why = remote_error(path), nullptr;
    if (r->agent_level() >= 7) return SqlDb::on(std::move(r), there, why);
    std::string bytes;
    if (!fs_read_range(path, 0, ~0ull, kRemoteDbMost, &bytes, why, stop)) return nullptr;
    return SqlDb::from_bytes(bytes, why);
}

namespace {

bool read_whichever(const std::string& path, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why, const std::function<void(double)>& progress);

}  // namespace

bool read_trace_file(const std::string& path, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why, const std::function<void(double)>& progress) {
    // The links between a machine's GPUs, asked for by a reader whose trace
    // has none: what its tools printed, saved beside the trace, else the
    // tools themselves, where the trace is on the machine it is of.
    about->links_of = [&](const std::string& host, std::string* from) {
        const std::string dir = path.substr(0, path.find_last_of('/') + 1);
        std::string text, bad;
        for (const std::string& name : {"gpu-links." + host + ".txt", std::string("gpu-links.txt")})
            if (name.find('/') == std::string::npos && fs_kind(dir + name) == 1 && fs_read_whole(dir + name, &text, &bad, 16u << 20, stop)) return *from = name, text;
        const bool there = is_remote(path);
        std::string own;
        if (host.empty() || (there && !split_remote(path, &own, &bad))) return std::string();
        EngineSpec ask;
        ask.host = own, ask.argv = {"sh", "-c", gpu_links_script(host)}, ask.timeout_ms = 20'000;
        text = engine_say(std::move(ask), stop, {.most = size_t{4} << 20}).out;
        *from = "the machine's nvidia-smi or amd-smi";
        return text;
    };
    const bool ok = read_whichever(path, stop, out, about, why, progress);
    about->links_of = {};
    return ok;
}

namespace {

bool read_whichever(const std::string& path, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why, const std::function<void(double)>& progress) {
    if (is_nsys_path(path)) return read_nsys_files(path, stop, out, about, why);  // (exported by nsys first)
    // Every call of a program on the CPU: a uftrace folder, a Fuchsia trace (tracecpu.hpp).
    if (const std::string folder = uftrace_folder_of(path); !folder.empty()) return read_uftrace_folder(folder, {stop, progress}, out, about, why);
    if (read_fxt_file(path, {stop, progress}, out, about, why)) return true;
    if (!why->empty()) return false;
    if (is_db_path(path)) {
        const auto db = open_trace_db(path, stop, why);
        if (!db) return false;
        if (looks_like_nsys(*db, stop)) return read_nsys_files(path, stop, out, about, why);
        return !stop.stop_requested() && read_rocpd_trace(*db, stop, out, about, why);
    }
    if (looks_like_rocprof_csv(path) && !is_remote(path)) {
        // rocprofv3's CSV files: all of them beside this one, and those of the
        // other processes of the run (each in a folder of its own beside this
        // one's: rocprofv3's %hostname%/%pid%).
        const std::string dir = path.substr(0, path.find_last_of('/'));
        const std::string up = dir.substr(0, dir.find_last_of('/'));
        std::vector<std::string> dirs{dir};
        for (const FsEntry& e : fs_list(up))
            if (e.dir && up + "/" + e.name != dir && dirs.size() < 256) dirs.push_back(up + "/" + e.name);
        std::vector<std::pair<std::string, std::string>> files;
        for (const std::string& d : dirs)
            for (const FsEntry& e : fs_list(d)) {
                if (e.dir || !(looks_like_rocprof_csv(d + "/" + e.name) || e.name.ends_with("agent_info.csv"))) continue;
                std::string text;
                if (!fs_read_whole(d + "/" + e.name, &text, why, kFileMost, stop)) return false;
                files.emplace_back(d + "/" + e.name, std::move(text));
            }
        return read_rocprof_csv(files, out, about, why, stop);
    }
    std::string text;
    if (!fs_read_whole(path, &text, why, kFileMost, stop)) return false;
    if (text.size() > 2 && static_cast<u8>(text[0]) == 0x1F && static_cast<u8>(text[1]) == 0x8B) {  // (gzipped: a .json.gz)
        std::string plain;
        if (!gunzip(text, &plain, kGzipMost, why, stop)) return false;
        text = std::move(plain);
    }
    if (looks_like_otf2(text)) {  // (an archive's anchor: Score-P's traces.otf2, its other files read beside it)
        const std::string stem = path.substr(0, path.find_last_of('.'));
        const size_t folder = stem.find_last_of('/') + 1;
        const TraceFileReader beside = [&](const std::string& name, std::string* bytes, std::string* bad) { return fs_read_whole(path.substr(0, folder) + name, bytes, bad, kFileMost, stop); };
        return read_otf2_trace(text, stem.substr(folder), beside, stop, out, about, why);
    }
    if (rgp_is(text)) return read_rgp_trace(text, stop, out, about, why);  // (AMD's, a frame's waves)
    if (gfx_is_rdc(text)) {
        // (A RenderDoc capture: the AMD profile that can be kept in one.)
        std::string profile;
        if (!gfx_rdc_section(text, 6, &profile, why)) return *why = "the capture has no AMD GPU profile in it (" + *why + ")", false;
        return read_rgp_trace(profile, stop, out, about, why);
    }
    if (looks_like_sysview(std::string_view(text).substr(0, 4096), path)) return read_sysview_trace(text, out, about, why, stop);  // (SEGGER SystemView's)
    if (looks_like_itrace(text)) return read_itrace(text, out, about, why, stop);  // (a chip's instruction trace, blit's own recording)
    if (looks_like_chrome_trace(text)) return read_chrome_trace(std::move(text), out, about, why, stop);  // (parsed where it is)
    if (text.substr(0, 4096).find("\"rocprofiler-sdk-tool\"") != std::string::npos)
        return *why = "rocprofv3's own JSON, which blit doesn't read: open the rocpd database it wrote beside it (rocprofv3 writes one with --output-format rocpd, the default)", false;
    if (looks_like_perfetto(text)) return read_perfetto_trace(text, out, about, why, stop);
    const std::string_view head = std::string_view(text).substr(0, 4096);
    if (looks_like_strace(head) || looks_like_fs_usage(head)) {
        // (Times of day are of the day it was written: its mtime here, now for another machine's.)
        SysClock clock;
        struct stat st{};
        const time_t when = !is_remote(path) && ::stat(path.c_str(), &st) == 0 ? st.st_mtime : ::time(nullptr);
        clock.ref_ns = static_cast<i64>(when) * 1'000'000'000;
        struct tm tm{};
        if (::localtime_r(&when, &tm)) clock.utc_offset_s = static_cast<i32>(tm.tm_gmtoff);
        return looks_like_strace(head) ? read_strace(text, clock, out, about, why, stop) : read_fs_usage(text, clock, out, about, why, stop);
    }
    return *why = "not a trace blit reads (a rocpd database, an Nsight Systems report, an OTF2 archive, an AMD RGP profile, a Perfetto trace, Chrome trace JSON, a SystemView recording, a uftrace recording, a Fuchsia trace, strace's or fs_usage's output)", false;
}

}  // namespace

}  // namespace blit
