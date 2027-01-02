// The live heap map's runs kept, and two maps compared (appheapkept.hpp).
#include "appheapkept.hpp"

#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <system_error>

#include "amount.hpp"
#include "blitstate.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "hops.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "runresults.hpp"
#include "shell.hpp"
#include "statedb.hpp"
#include "strutil.hpp"

namespace blit {

// A run's maps read for the last time, as they are kept.
struct HeapGathered {
    std::vector<RunResult> results;
    std::vector<std::pair<long, std::string>> named;  // (each process, and its file's name)
    std::string summary, log;
    u64 ms = 0;  // (how long the program had run at its last allocation)
};

namespace {

constexpr const char* kDot = " \xC2\xB7 ";
constexpr const char* kFacts = "/run.json";  // (in a run's folder while it is not kept)
constexpr const char* kMaker = "heap map";
constexpr u8 kAccentStyle = 3, kMutedStyle = 4, kFaultStyle = 5;
constexpr size_t kFewRows = 40, kLogHolders = 20;
constexpr size_t kMostMaps = 16;  // (of a run that starts many processes: those that held the most)
constexpr size_t kMostRuns = 2000;

bool alive(long pid) { return pid > 0 && (::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM); }

void folder_gone(const std::string& dir) {
    for (const std::string& f : heap_files(dir)) (void)::unlink(f.c_str());
    (void)::unlink((dir + kFacts).c_str());
    (void)::rmdir(dir.c_str());
}

// What names a program's frames, but for those named already.
std::string frames_unnamed(const HeapRaw& raw, const HeapNames& names) {
    const std::string all = heap_frames_text(raw, 0);
    if (names.empty()) return all;
    std::string out;
    for (size_t at = 0; at < all.size();) {
        const size_t end = std::min(all.find('\n', at), all.size() - 1) + 1;
        if (!names.contains(std::strtoull(all.c_str() + at + 2, nullptr, 16))) out.append(all, at, end - at);  // ("a ADDRESS ...")
        at = end;
    }
    return out;
}

// A worker's: every process's map in a run's folder, as it is now.
HeapGathered gather(const HeapMapRun& run, const std::string& how, const std::stop_token& stop) {
    HeapGathered g;
    struct One {
        std::string path;
        HeapShareHead head;
    };
    std::vector<One> all;
    std::string why;
    for (const std::string& f : heap_files(run.dir)) {
        One o{.path = f, .head = {}};
        if (heap_file_head(f, &o.head, &why)) all.push_back(std::move(o));
        else g.log += std::string(path_base(f)) + " could not be read: " + why + "\n";
    }
    std::ranges::stable_sort(all, [](const One& a, const One& b) { return a.head.bytes > b.head.bytes; });
    const size_t more = all.size() - std::min(all.size(), kMostMaps);
    all.resize(all.size() - more);
    std::ranges::sort(all, {}, [](const One& o) { return o.head.pid; });
    u64 bytes = 0, blocks = 0;
    for (const One& o : all) {
        if (stop.stop_requested()) break;
        HeapRaw raw;
        if (!heap_file_read(o.path, &raw, &why)) {
            g.log += std::string(path_base(o.path)) + " could not be read: " + why + "\n";
            continue;
        }
        const bool shown = static_cast<long>(o.head.pid) == run.pid;
        HeapNames known = shown && run.names ? *run.names : HeapNames();
        std::string missing;
        if (const std::string text = frames_unnamed(raw, known); !text.empty()) known.merge(addresses_named_inlined(text, &missing, stop));
        HeapKeptMap m{.view = heap_file_view(raw, known), .command = run.command, .dir = run.cwd, .started = run.started, .how = how};
        if (!missing.empty()) m.view.note += (m.view.note.empty() ? "" : ". ") + std::string("No source lines: ") + missing + " was not installed";
        m.view.ended = true;
        if (shown && run.reader) {  // (who kept growing, from what was read of it as it ran)
            HeapTrend trend;
            std::shared_ptr<const HeapNames> named;
            {
                std::lock_guard lock(run.reader->mu);
                trend = run.reader->trend, named = run.reader->named;
            }
            if (named) trend.renamed(heap_file_view(raw, *named), m.view);
            trend.take(&m.view, false);
        }
        bytes += m.view.bytes, blocks += m.view.blocks.size();
        g.ms = std::max(g.ms, m.view.now);
        g.log += (g.log.empty() ? "" : "\n") + heap_kept_log(m.view, kLogHolders);
        const std::string program(path_base(std::string(raw.head.program, ::strnlen(raw.head.program, sizeof raw.head.program))));
        const std::string name = (program.empty() ? "program" : program) + "-" + std::to_string(raw.head.pid) + ".heapmap";
        g.named.emplace_back(static_cast<long>(raw.head.pid), name);
        g.results.push_back({.name = name, .text = heap_kept_text(m)});
    }
    if (more) g.log += "\nThe maps of " + std::to_string(more) + " more processes, which held less, were not kept\n";
    if (g.results.empty()) g.summary = "its heap was never seen";
    else g.summary = size_text(bytes) + " held at the end in " + heap_blocks(blocks) + (g.results.size() > 1 ? ", " + std::to_string(g.results.size() + more) + " processes" : "");
    if (!how.empty()) g.summary = how + kDot + g.summary;
    return g;
}

FeedRun feed_run(const HeapMapRun& run) {
    FeedRun r;
    r.kind = "profile", r.maker = kMaker, r.cmd = run.command, r.dir = run.cwd, r.started = run.started / 1000;
    const std::vector<std::string> words = command_words(run.command);
    r.name = (words.empty() ? run.command.substr(0, 40) : std::string(path_base(words[0]))) + ", heap map";
    r.ask = "{\"v\":1,\"id\":" + json::quoted(run.id) + "}";
    return r;
}

}  // namespace

std::string heap_when(i64 ms) {
    char b[32];
    const std::time_t tt = static_cast<std::time_t>(ms / 1000);
    std::tm tm{};
    ::localtime_r(&tt, &tm);
    return std::string(b, std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm));
}

std::string HeapMapRun::kept_as(long process) const {
    const auto f = std::ranges::find(files, process, &std::pair<long, std::string>::first);
    return f == files.end() ? std::string() : f->second;
}

struct HeapKept::Compared {
    u64 doc = 0;
    HeapSide before, now;
    HeapDiff diff;
    std::vector<i64> rows;  // (each line's holder, -1: none)
    bool all = false;
};

HeapKept::HeapKept(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DebugAccess& debug)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), debug_(debug), began_(static_cast<i64>(std::time(nullptr))) {}

// ---------------------------------------------------------------- a run

std::shared_ptr<HeapMapRun> HeapKept::begin(const std::string& root, const std::string& command, const std::string& cwd, std::string* why) {
    recover(root);
    auto run = std::make_shared<HeapMapRun>();
    run->root = root, run->command = command, run->cwd = cwd.empty() ? root : cwd;
    run->started = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    run->id = std::to_string(::getpid()) + "-" + std::to_string(++runs_) + "-" + std::to_string(run->started / 1000);
    run->dir = project_state(root, "heap") + "/" + run->id;
    if (!fs_mkdirs(run->dir, why)) return nullptr;
    // (What a later blit needs to keep it, should this one end first.)
    const GitHead head = git_head_read(root);
    const std::string facts = "{\"v\":1,\"id\":" + json::quoted(run->id) + ",\"command\":" + json::quoted(command) + ",\"dir\":" + json::quoted(run->cwd) + ",\"started\":" + std::to_string(run->started) + ",\"commit\":" + json::quoted(head.commit) + ",\"branch\":" + json::quoted(head.branch) + "}\n";
    if (!fs_write(run->dir + kFacts, facts, why)) return folder_gone(run->dir), nullptr;
    run->listed = finished_runs().begin(root, feed_run(*run));
    return run;
}

void HeapKept::over(const std::shared_ptr<HeapMapRun>& run, int status) {
    const bool closed = status == TaskRunner::kClosed;
    run->listed->run.status = closed ? -1 : status, run->listed->run.stopped = closed;
    ++busy_;
    tasks_.job([this, run, how = closed ? std::string("its terminal was closed as it ran") : status ? "exit status " + std::to_string(status) : std::string()](std::stop_token stop) -> std::function<void()> {
        auto g = std::make_shared<HeapGathered>(gather(*run, how, stop));
        if (stop.stop_requested()) return [this] { --busy_; };  // (blit is closing: the next one keeps it)
        return [this, run, g] {
            --busy_;
            keep(run, std::move(*g));
            finished_runs().end(run->listed);
        };
    });
}

// What was gathered put in its run, which is then handed to the feed.
void HeapKept::keep(const std::shared_ptr<HeapMapRun>& run, HeapGathered g) {
    RunUnderWay& r = *run->listed;
    r.run.summary = g.summary, r.run.log = g.log, r.results = std::move(g.results);
    ++busy_;
    r.kept = [this, run, named = std::move(g.named)](const std::vector<RunFile>& files) {
        --busy_;
        for (const RunFile& f : files)
            if (const auto n = std::ranges::find(named, f.name, &std::pair<long, std::string>::second); n != named.end() && f.state == RunFile::kKept) run->files.emplace_back(n->first, f.path);
        // (Its run could not be written down: left for the next blit to keep.)
        if (files.empty() && !named.empty() && !throwaway_path(run->root)) return;
        run->saved = true;
        (void)::unlink((run->dir + kFacts).c_str());
        if (run->left) folder_gone(run->dir);
    };
}

void HeapKept::leave(const std::shared_ptr<HeapMapRun>& run) {
    if (!run || std::exchange(run->left, true)) return;
    if (run->saved) folder_gone(run->dir);
}

void HeapKept::tick() {
    std::erase_if(compared_, [&](const auto& c) { return !panels_.tab_open(c->doc); });
    const std::string* const open = workspace_.open_folder();
    std::string now = open ? *open : workspace_.build_root();
    if (now == open_) return;
    open_ = std::move(now);
    recover(open_);
}

// The folders of runs an earlier blit did not keep. Not of a project whose
// state is in its own folder: what is there may be anyone's, and the program
// that names the lines is given the files it says.
void HeapKept::recover(const std::string& root) {
    if (root.empty() || is_remote(root) || !looked_.insert(root).second) return;
    const std::string heap = project_state(root, "heap");
    if (heap.starts_with(root + "/") || fs_kind(heap) != 2) return;
    ++busy_;
    tasks_.job([this, root, heap, began = began_](std::stop_token stop) -> std::function<void()> {
        struct Found {
            std::shared_ptr<HeapMapRun> run;
            HeapGathered g;
        };
        auto found = std::make_shared<std::vector<Found>>();
        std::vector<std::string> dirs;
        std::error_code ec;
        for (std::filesystem::directory_iterator i(heap, ec), end; !ec && i != end; i.increment(ec)) dirs.push_back(i->path().filename().string());
        std::ranges::sort(dirs);
        // (The runs the feed has: a blit that ended as it kept one may not have cleared its folder.)
        std::set<std::string> have;
        if (const std::shared_ptr<StateDb> db = dirs.empty() ? nullptr : project_runs_db(root))
            for (const FeedRun& r : feed_recent(*db, kMostRuns))
                if (json::Doc ask; r.maker == kMaker && r.files && ask.parse(r.ask)) have.emplace(ask.root()["id"].str());
        size_t n = 0;
        for (const std::string& name : dirs) {
            if (stop.stop_requested()) break;
            // (PID-NUMBER-SECONDS: another blit that runs has its own, and so has this one.)
            long long pid = 0, number = 0, seconds = 0;
            if (std::sscanf(name.c_str(), "%lld-%lld-%lld", &pid, &number, &seconds) < 2) continue;
            if (pid == ::getpid() ? seconds >= began : alive(static_cast<long>(pid))) continue;
            std::string dir = heap + "/" + name, text;
            json::Doc doc;
            if (!fs_read(dir + kFacts, &text) || !doc.parse(text) || doc.root()["v"].integer() != 1) {
                folder_gone(dir);  // (it was kept, or never begun)
                continue;
            }
            const std::string id(doc.root()["id"].str());
            if (id.empty() || have.contains(id)) {
                folder_gone(dir);
                continue;
            }
            const std::string own = heap + "/" + std::to_string(::getpid()) + "-" + std::to_string(1'000'000 + ++n) + "-" + std::to_string(began);
            if (::rename(dir.c_str(), own.c_str()) != 0) continue;  // (another blit was first)
            auto run = std::make_shared<HeapMapRun>();
            const json::Value facts = doc.root();
            run->root = root, run->dir = own, run->id = id, run->command = facts["command"].str(), run->cwd = facts["dir"].str(), run->started = facts["started"].integer();
            run->left = true;
            run->listed = std::make_shared<RunUnderWay>();
            HeapGathered g = gather(*run, "blit ended before it was kept", stop);
            if (stop.stop_requested()) break;
            RunUnderWay& r = *run->listed;
            r.dir = root, r.run = feed_run(*run), r.head_read = true;
            r.run.commit = facts["commit"].str(), r.run.branch = facts["branch"].str();
            r.run.status = -1, r.run.stopped = true;
            r.run.seconds = static_cast<double>(g.ms) / 1000, r.run.ended = (run->started + static_cast<i64>(g.ms)) / 1000;
            found->push_back({std::move(run), std::move(g)});
        }
        return [this, found] {
            --busy_;
            for (Found& f : *found) {
                keep(f.run, std::move(f.g));
                finished_runs().over(f.run->listed);
            }
        };
    });
}

// ---------------------------------------------------------------- opened again

namespace {

std::shared_ptr<HeapKeptMap> read_kept(const std::string& path, std::string* why) {
    std::string text;
    auto m = std::make_shared<HeapKeptMap>();
    if (!fs_read(path, &text, kHeapKeptMost)) return *why = "it is not there, or cannot be read", nullptr;
    return heap_kept_read(text, m.get(), why) ? m : nullptr;
}

}  // namespace

void HeapKept::read(const std::string& path, std::function<void(std::shared_ptr<const HeapKeptMap>)> then) {
    ++busy_;
    tasks_.job([this, path, then = std::move(then)](std::stop_token) -> std::function<void()> {
        std::string why;
        std::shared_ptr<const HeapKeptMap> m = read_kept(path, &why);
        return [this, path, then, m, why] {
            --busy_;
            if (!m) return status_.notify("The heap map " + path + " cannot be opened: " + why, 1);
            then(m);
        };
    });
}

void HeapKept::choose(const HeapSide& with, const std::string& path, const std::string& root) {
    const std::string proj = feed_root(root, workspace_.open_folder());
    ++busy_;
    tasks_.job([this, with, path, proj](std::stop_token) -> std::function<void()> {
        std::vector<std::string> items, files, commands, held;
        if (const std::shared_ptr<StateDb> db = project_runs_db(proj))
            for (const FeedRun& r : feed_recent(*db, kMostRuns)) {
                if (r.maker != kMaker || !r.files) continue;
                std::vector<RunFile> of = results_of(*db, r.id);
                std::erase_if(of, [](const RunFile& f) { return f.state != RunFile::kKept; });
                for (const RunFile& f : of) {
                    if (f.path == path) continue;
                    files.push_back(f.path);
                    items.push_back(heap_when(r.started * 1000));
                    commands.push_back(r.cmd);
                    held.push_back(r.summary + (of.size() > 1 ? kDot + f.name : std::string()));
                }
            }
        // (In columns: what follows two spaces or more is drawn at its own column.)
        size_t wide = 0;
        for (const std::string& c : commands) wide = std::max(wide, std::min<size_t>(c.size(), 40));
        for (size_t i = 0; i < items.size(); ++i) items[i] += "  " + commands[i] + std::string(wide - std::min(wide, commands[i].size()), ' ') + "  " + held[i];
        return [this, with, items = std::move(items), files = std::move(files)]() mutable {
            --busy_;
            if (items.empty()) return status_.notify("No other heap map is kept in this project: \"Run the program with a live heap map\xE2\x80\xA6\" keeps one as its program ends");
            status_.choose("Compare with which heap map?", std::move(items), [this, with, files](int i) {
                if (i < 0 || static_cast<size_t>(i) >= files.size()) return;
                read(files[static_cast<size_t>(i)], [this, with](const std::shared_ptr<const HeapKeptMap>& m) {
                    HeapSide other{std::shared_ptr<const HeapView>(m, &m->view), m->command, m->how, m->started};
                    // (The earlier run is what the later one is held against, whichever was in front.)
                    if (other.started > with.started) compare(with, std::move(other));
                    else compare(std::move(other), with);
                });
            });
        };
    });
}

// ---------------------------------------------------------------- compared

void HeapKept::compare(HeapSide before, HeapSide now) {
    ++busy_;
    tasks_.job([this, before = std::move(before), now = std::move(now)](std::stop_token) -> std::function<void()> {
        auto c = std::make_shared<Compared>();
        c->diff = heap_diff(*before.view, *now.view);
        c->before = before, c->now = now;
        return [this, c] {
            --busy_;
            Doc* const d = panels_.view_open(&c->doc, "Heap maps compared");
            if (!d) return;
            d->no_minimap = true;
            compared_.push_back(c);
            fill(*c);
        };
    });
}

HeapKept::Compared* HeapKept::front() {
    for (const std::shared_ptr<Compared>& c : compared_)
        if (panels_.tab_in_front(c->doc)) return c.get();
    return nullptr;
}

void HeapKept::fill(Compared& c) {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    c.rows.clear();
    const auto line = [&](std::string_view s, u8 as = 0, i64 row = -1) {
        if (!c.rows.empty()) text += '\n';
        off.push_back(static_cast<u32>(text.size())), style.push_back(as);
        text += s;
        c.rows.push_back(row);
    };
    const auto side = [](const char* name, const HeapSide& s) {
        return name + heap_when(s.started) + kDot + size_text(s.view->bytes) + " in " + heap_blocks(s.view->blocks.size()) + " after " + time_text(static_cast<double>(s.view->now) * 1e6) + (s.how.empty() ? "" : kDot + s.how) + kDot + s.command;
    };
    line("Heap maps compared", kAccentStyle);
    line(side("Before: ", c.before));
    line(side("Now:    ", c.now));
    line(heap_diff_sum(c.diff));
    line(std::string("Enter the holder's line") + (c.diff.rows.size() > kFewRows ? std::string(kDot) + "a " + (c.all ? "the first holders alone" : "every holder") : ""), kMutedStyle);
    line("");
    line(heap_diff_columns(), kMutedStyle);
    const size_t most = c.all ? c.diff.rows.size() : std::min(c.diff.rows.size(), kFewRows);
    const i64 first = static_cast<i64>(c.rows.size());
    for (size_t i = 0; i < most; ++i) {
        const HeapChange& h = c.diff.rows[i];
        line(heap_diff_words(h), h.verdict == NumberVerdict::kWorse ? kFaultStyle : number_changed(h.verdict) ? 0 : kMutedStyle, static_cast<i64>(i));
    }
    if (most < c.diff.rows.size()) line("  a lists the other " + std::to_string(c.diff.rows.size() - most) + " too", kMutedStyle);
    if (c.diff.rows.empty()) line("  Nothing is held in either", kMutedStyle);
    panels_.view_fill(c.doc, std::move(text), std::move(off), std::move(style), first, 0);
    debug_.view_faults(c.doc);
    status_.redraw();
}

bool HeapKept::key(const SDL_KeyboardEvent& k) {
    Compared* const c = front();
    if (!c || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    if (k.key == SDLK_A && c->diff.rows.size() > kFewRows) return panels_.key_taken(), c->all = !c->all, fill(*c), true;
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    panels_.key_taken();
    const i64 at = panels_.tab_cursor_line(c->doc), row = at >= 0 && static_cast<size_t>(at) < c->rows.size() ? c->rows[static_cast<size_t>(at)] : -1;
    if (row < 0) return true;
    const HeapPlace& p = c->diff.rows[static_cast<size_t>(row)].place;
    if (p.file.empty()) return status_.notify(p.name + ": its source line is not known"), true;
    if (!docs_.open_place(p.file, p.line, 0)) status_.notify("Not here: " + p.file, 1);
    return true;
}

std::string HeapKept::dump() {
    const Compared* const c = front();
    std::string out = c ? panels_.tab_text(c->doc) : std::string();
    std::ranges::replace(out, '\n', '|');
    return out;
}

}  // namespace blit
