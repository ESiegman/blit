// The containers tab (docs/research/blit/native-general.md 7): "Show the
// containers" opens a tab of docker's containers, images and compose
// projects on the machine the file in front is on (this one, or another
// through blit's agent: docker there), each a line. Through the command
// line (`docker ps -a --format '{{json .}}'`, `docker images`, `docker
// compose ls`), as the design has it, never the engine's socket. Beside
// them, the machine's other Linux environments, each kind under its name:
// Distrobox's, Lima's, OrbStack's, and the Nix shells the folder open brings
// (localenvs.hpp), listed by their own tools, each on a worker of its own.
// Keys:
//
//   Enter   a container's logs (docker logs -f, in a terminal tab: search,
//           problems, kept after it ends); a compose project's logs
//   x       a shell in it (docker exec -it ... sh), in a terminal tab
//   o       open it as a folder (docker://NAME/), blit's agent copied in; an
//           environment on the folder open here, where it has it too
//   s       start it, or stop it; r restart it
//   D       remove it (a container, an image), asked first
//   i       docker inspect, as a JSON tree
//           (an environment: Enter is a shell too, and its own tool does the rest)
//   R       look again
//
// While the tab is open, docker's events come (docker events), and the list
// is looked at again when one does; while it is on show (and the window
// is), each container's CPU and memory are asked every 2 s (docker stats
// --no-stream). Nothing is asked while it is not on show.
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "appcontainers.hpp"
#include "appjson.hpp"
#include "build.hpp"
#include "containers.hpp"
#include "datafile.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "gitpanel.hpp"
#include "json.hpp"
#include "localenvs.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "throwaway.hpp"
#include "wake.hpp"

namespace blit {

namespace {

std::string first_line(std::string_view s) { return std::string(s.substr(0, s.find('\n'))); }

std::string padded(std::string s, size_t n) {
    if (s.size() > n) s = s.substr(0, n - 1) + "\xE2\x80\xA6";
    size_t w = 0;
    for (const char c : s) w += (static_cast<u8>(c) & 0xC0) != 0x80;
    if (w < n) s.append(n - w, ' ');
    return s;
}

// (What tells a line from the others of its kind: two Nix shells may be called the same.)
std::string line_key(const ContainerRow& r) { return r.scheme.empty() ? r.name : r.scheme + ":" + r.id; }

}  // namespace

struct ContainersTab {
    std::string host, title;
    std::string engine = "docker";  // or "podman": where docker is not, podman is asked
    // Its events asked for, since when; once they end (the engine restarted,
    // the connection went) the list is looked at again and, when that works,
    // they are: after `wait_s`, longer each time they end at once.
    bool watching = false;
    std::chrono::steady_clock::time_point since;
    int wait_s = 0;
    using Row = ContainerRow;  // (containers.hpp)
    std::vector<Row> containers, images, compose;
    std::map<std::string, LocalEnvs, std::less<>> envs;  // (by scheme: those that have answered)
    size_t envs_asked = 0;                               // (and how many have not)
    std::vector<Row> lines;  // (each line's, as drawn)
    std::string why;         // (why it could not be listed)
    bool listed = false;
    bool placed = false;  // (the cursor put on the first line there is, once all are listed the first time)
    std::string placed_on;  // (until then: what it was put on, by line_key; elsewhere: moved by the person)
    bool listing = false;
    bool again = false;  // (asked for as it was being listed: listed again after)
    std::shared_ptr<Engine> events;
    // The stats' thread: asks while `on_show`, every 2 s (and has the list
    // looked at again once it is time to).
    std::atomic<bool> on_show{false};
    std::mutex mu;
    std::condition_variable cv;
    bool stop = false;                                     // (mu)
    std::string stats_of;                                  // (mu) the engine
    std::chrono::steady_clock::time_point look_again{};    // (mu) when (none: not)
    std::thread stats;
    ~ContainersTab() {
        {
            std::lock_guard lock(mu);
            stop = true;
        }
        cv.notify_all();
        if (stats.joinable()) stats.join();
        if (events) events->cancel();
    }
};

struct ContainersFeature::ContainersUi {
    struct Came {
        u64 doc = 0;
        enum Kind : u8 { kList, kStats, kEvent, kEnded, kDone, kEnvs, kPlace } kind = kList;
        std::string scheme, place, over;  // (kEnvs: which; kPlace: the folder to open, and what was said meanwhile)
        LocalEnvs envs;
        std::vector<ContainersTab::Row> containers, images, compose;
        std::vector<std::pair<std::string, std::pair<std::string, std::string>>> stats;  // (name, cpu, mem)
        std::string why, said, engine;
    };
    std::mutex mu;
    std::vector<Came> came;
    struct Worker {
        std::shared_ptr<std::atomic<bool>> ended;
        std::jthread thread;
    };
    std::vector<Worker> workers;
    u32 working = 0;
    std::unordered_map<std::string, u64> tabs;
    ~ContainersUi() {  // (one of its own threads may hold it last, for a moment: then that one is let go)
        for (Worker& w : workers)
            if (w.thread.get_id() == std::this_thread::get_id()) w.thread.detach();
    }
    // `f` on a thread of its own (those that have ended let go of first).
    void work(std::function<void(std::stop_token)> f) {
        std::erase_if(workers, [](const Worker& w) { return w.ended->load(); });
        auto ended = std::make_shared<std::atomic<bool>>(false);
        workers.push_back({ended, std::jthread([ended, f = std::move(f)](std::stop_token stop) {
                               f(stop);
                               ended->store(true);
                           })});
        ++working;
    }
    void post(Came c) {
        std::lock_guard lock(mu);
        came.push_back(std::move(c));
        post_wake(Wake::kWorkbench);
    }
};

bool ContainersFeature::busy() const { return ui_ && ui_->working; }

// "Show the containers": of the machine the file in front is on (or, with
// no file in front, the folder).
void ContainersFeature::open() {
    std::string host, there, at;
    if (const Doc* d = docs_.front_doc()) at = d->ed.path;
    if (const std::string* root = workspace_.open_folder(); at.empty() && root) at = *root;
    if (!split_remote(at, &host, &there)) host.clear();
    if (!ui_) ui_ = std::make_shared<ContainersUi>();
    u64& id = ui_->tabs[host];
    const bool had = id && docs_.find_doc(id);
    Doc* d = panels_.view_open(&id, ("Containers: " + machine_name(host)).c_str());
    if (had && d->containers) return list(*d);
    auto t = std::make_shared<ContainersTab>();
    t->host = host, t->title = "Containers: " + machine_name(host);
    d->containers = t;
    fill(*d);
    list(*d);
}

// docker's (or podman's) events, while the tab is open: the list looked at
// again on each, and as they end; and each container's CPU and memory, while
// it is on show. (Once a list has said which engine there is.)
void ContainersFeature::watch(Doc& d) {
    ContainersTab* t = d.containers.get();
    t->watching = true, t->since = std::chrono::steady_clock::now();
    const std::string host = t->host, engine = t->engine;
    std::shared_ptr<ContainersUi> ui = ui_;
    const u64 doc = d.id;
    EngineSpec es;
    es.host = host;
    es.argv = engine_argv(engine, {"events", "--format", engine == "podman" ? "json" : "{{json .}}"});
    es.json = true;
    t->events = Engine::run(
        std::move(es), [](std::string_view, Engine::Stream) {},
        [ui, doc](const EngineExit&) {
            ContainersUi::Came c;
            c.doc = doc, c.kind = ContainersUi::Came::kEnded;
            ui->post(std::move(c));
        },
        [ui, doc](const json::Value& v, Engine::Stream) {
            const std::string_view type = v["Type"].str();
            if (type == "container" || type == "image" || type.empty()) {
                ContainersUi::Came c;
                c.doc = doc, c.kind = ContainersUi::Came::kEvent;
                ui->post(std::move(c));
            }
        });
    {
        std::lock_guard lock(t->mu);
        t->stats_of = engine;
    }
    if (t->stats.joinable()) return;
    t->stats = std::thread([ui, doc, host, raw = t] {
        for (;;) {
            std::string of;
            bool look = false;
            {
                std::unique_lock lock(raw->mu);
                raw->cv.wait_for(lock, std::chrono::seconds(2), [&] { return raw->stop; });
                if (raw->stop) return;
                if (!raw->on_show.load()) continue;
                of = raw->stats_of;
                if (raw->look_again != std::chrono::steady_clock::time_point{} && raw->look_again <= std::chrono::steady_clock::now()) raw->look_again = {}, look = true;
            }
            if (look) {
                ContainersUi::Came c;
                c.doc = doc, c.kind = ContainersUi::Came::kEvent;
                ui->post(std::move(c));
                continue;
            }
            std::string out, err, why;
            int code = 0;
            std::stop_source never;
            if (!engine_capture(host, engine_argv(of, {"stats", "--no-stream", "--format", of == "podman" ? "json" : "{{json .}}"}), {}, 15'000, never.get_token(), &out, &err, &code, &why) || code != 0) continue;
            ContainersUi::Came c;
            c.doc = doc, c.kind = ContainersUi::Came::kStats;
            for (ContainerStats& s : container_stats_read(out, of == "podman")) c.stats.push_back({std::move(s.name), {std::move(s.cpu), std::move(s.mem)}});
            ui->post(std::move(c));
        }
    });
}

// The list looked at again in a while, for events that have ended: 1 s, then
// twice as long each time, a minute at most. (By the stats' thread, so while
// it is on show; a machine that never had any is looked at when asked, R.)
void ContainersFeature::look_later(ContainersTab& t) {
    if (!t.stats.joinable()) return;
    t.wait_s = std::clamp(t.wait_s * 2, 1, 60);
    std::lock_guard lock(t.mu);
    t.look_again = std::chrono::steady_clock::now() + std::chrono::seconds(t.wait_s);
}

// The containers, images and compose projects looked at again.
void ContainersFeature::list(Doc& d) {
    ContainersTab& t = *d.containers;
    if (t.listing) return void(t.again = true);
    t.listing = true;
    list_envs(d);
    std::shared_ptr<ContainersUi> ui = ui_;
    const u64 doc = d.id;
    const std::string host = t.host, known = t.listed && t.why.empty() ? t.engine : std::string();
    ui->work([ui, doc, host, known](std::stop_token stop) {
        ContainersUi::Came c;
        c.doc = doc, c.kind = ContainersUi::Came::kList;
        c.engine = known.empty() ? "docker" : known;
        std::string out, err, why;
        int code = 0;
        bool ran = engine_capture(host, engine_argv(c.engine, {"ps", "-a", "--no-trunc", "--format", "{{json .}}"}), {}, 30'000, stop, &out, &err, &code, &why);
        if (ran && known.empty() && engine_missing(code, err)) {  // (no docker: podman, if it is there)
            std::string pout, perr;
            int pcode = 0;
            if (engine_capture(host, engine_argv("podman", {"ps", "-a", "--format", "json"}), {}, 30'000, stop, &pout, &perr, &pcode, &why) && !engine_missing(pcode, perr))
                c.engine = "podman", out = std::move(pout), err = std::move(perr), code = pcode;
        } else if (ran && c.engine == "podman") {
            out.clear(), err.clear();
            ran = engine_capture(host, engine_argv("podman", {"ps", "-a", "--format", "json"}), {}, 30'000, stop, &out, &err, &code, &why);
        }
        if (!ran) c.why = why;
        else if (code != 0) c.why = engine_failed(code, err, host, c.engine);
        else c.containers = containers_read(out, c.engine == "podman");
        if (c.why.empty() && c.engine == "podman") {
            out.clear(), err.clear();
            if (engine_capture(host, engine_argv("podman", {"images", "--format", "json"}), {}, 30'000, stop, &out, &err, &code, &why) && code == 0)
                c.images = container_images_read(out, true);
        } else if (c.why.empty()) {
            out.clear(), err.clear();
            if (engine_capture(host, engine_argv("docker", {"images", "--format", "{{json .}}"}), {}, 30'000, stop, &out, &err, &code, &why) && code == 0)
                c.images = container_images_read(out, false);
            out.clear(), err.clear();
            if (engine_capture(host, engine_argv("docker", {"compose", "ls", "-a", "--format", "json"}), {}, 30'000, stop, &out, &err, &code, &why) && code == 0)
                c.compose = compose_read(out);
        }
        ui->post(std::move(c));
    });
}

// The local environments (localenvs.hpp), each kind asked on a worker of
// its own: a flake's shells may take a while to be known.
void ContainersFeature::list_envs(Doc& d) {
    ContainersTab& t = *d.containers;
    if (t.envs_asked) return;
    const std::string* const root = workspace_.open_folder();
    std::string on, folder;
    if (root && !split_remote(*root, &on, &folder)) folder = *root;
    if (!root || on != t.host) folder.clear();
    for (const LocalEnvKind& kind : local_env_kinds()) {
        ++t.envs_asked,        ui_->work([ui = ui_, doc = d.id, host = t.host, folder, &kind](std::stop_token stop) {
            ContainersUi::Came c;
            c.doc = doc, c.kind = ContainersUi::Came::kEnvs, c.scheme = std::string(kind.scheme);
            std::string out, err, why;
            int code = 0;
            if (engine_capture(host, local_env_list(kind, folder), {}, 120'000, stop, &out, &err, &code, &why)) c.envs = local_envs_read(kind, code, out, err);
            else c.envs.why = why;
            ui->post(std::move(c));
        });
    }
}

// An environment opened as a folder: the one open here, where it is there at
// the same path, else its home (asked in it; the first time, being let in
// may take minutes).
void ContainersFeature::open_env(Doc& d, const ContainerRow& row) {
    const std::string* const root = workspace_.open_folder();
    const std::string on = d.containers->host, host = row.scheme + ":" + row.id + (on.empty() ? "" : "@" + on);
    std::string from, folder;
    if (root && !split_remote(*root, &from, &folder)) folder = *root;
    if (from != on) folder.clear();
    const std::string opening = "Opening " + row.name + "\xE2\x80\xA6";
    status_.notify(opening);
    ui_->work([ui = ui_, doc = d.id, on, host, folder, opening, name = row.name](std::stop_token stop) {
        ContainersUi::Came c;
        c.doc = doc, c.kind = ContainersUi::Came::kPlace, c.over = opening;
        std::string out, err, why;
        int code = 0;
        if (!engine_capture(on, hop_exec(host, {}, local_env_place(folder), !on.empty()), {}, 30 * 60'000, stop, &out, &err, &code, &why)) {
            c.why = why;
        } else if (const std::string at = local_env_place_read(out); at.empty()) {
            while (!err.empty() && err.back() == '\n') err.pop_back();
            c.why = name + " could not be opened: " + (err.empty() ? "it ended with " + std::to_string(code) : err.substr(err.rfind('\n') + 1));
        } else {
            c.place = remote_path(host, at);
            if (!folder.empty() && at != folder) c.said = folder + " is not in " + name + ": its home folder is open";
        }
        ui->post(std::move(c));
    });
}

void ContainersFeature::done() {
    if (!ui_) return;
    ContainersUi& ui = *ui_;
    std::vector<ContainersUi::Came> came;
    {
        std::lock_guard lock(ui.mu);
        came.swap(ui.came);
    }
    std::vector<u64> relist;
    for (ContainersUi::Came& c : came) {
        if (c.kind == ContainersUi::Came::kList || c.kind == ContainersUi::Came::kDone || c.kind == ContainersUi::Came::kEnvs || c.kind == ContainersUi::Came::kPlace) ui.working = ui.working ? ui.working - 1 : 0;
        if (c.kind == ContainersUi::Came::kPlace) status_.unnotify(c.over);
        if (c.kind == ContainersUi::Came::kPlace && !c.place.empty()) session_.open_project(c.place);
        if (c.kind == ContainersUi::Came::kDone || c.kind == ContainersUi::Came::kPlace) {
            if (!c.why.empty()) status_.notify(c.why, 1);
            else if (!c.said.empty()) status_.notify(c.said);
        }
        Doc* d = docs_.find_doc(c.doc);
        if (!d || !d->containers) continue;
        ContainersTab& t = *d->containers;
        switch (c.kind) {
            case ContainersUi::Came::kList: {
                t.listing = false;
                t.listed = true;
                if (std::exchange(t.again, false) && !std::ranges::contains(relist, c.doc)) relist.push_back(c.doc);
                t.why = c.why;
                // (the stats kept for those still there)
                for (ContainersTab::Row& r : c.containers)
                    for (const ContainersTab::Row& o : t.containers)
                        if (o.name == r.name && r.state == "running") r.cpu = o.cpu, r.mem = o.mem;
                t.containers = std::move(c.containers), t.images = std::move(c.images), t.compose = std::move(c.compose);
                if (t.engine != c.engine) t.engine = c.engine, t.title = "Containers: " + machine_name(t.host) + (c.engine == "podman" ? " (Podman)" : "");
                fill(*d);
                if (!t.watching && c.why.empty()) watch(*d);
                else if (!t.watching) look_later(t);
                break;
            }
            case ContainersUi::Came::kStats: {
                bool changed = false;
                for (const auto& [name, s] : c.stats)
                    for (ContainersTab::Row& r : t.containers)
                        if (r.name == name && (r.cpu != s.first || r.mem != s.second)) r.cpu = s.first, r.mem = s.second, changed = true;
                if (changed) fill(*d);
                break;
            }
            case ContainersUi::Came::kEnvs:
                if (t.envs_asked) --t.envs_asked;
                t.envs.insert_or_assign(c.scheme, std::move(c.envs));
                fill(*d);
                break;
            case ContainersUi::Came::kPlace: break;
            case ContainersUi::Came::kEnded:
                t.watching = false;
                if (std::chrono::steady_clock::now() - t.since > std::chrono::seconds(10)) t.wait_s = 0;
                look_later(t);
                break;
            case ContainersUi::Came::kEvent:
            case ContainersUi::Came::kDone:
                if (!std::ranges::contains(relist, c.doc)) relist.push_back(c.doc);
                break;
        }
    }
    for (const u64 id : relist)
        if (Doc* d = docs_.find_doc(id); d && d->containers) list(*d);
    std::erase_if(ui.workers, [](const ContainersUi::Worker& w) { return w.ended->load(); });
}

// Its lines made again.
void ContainersFeature::fill(Doc& d) {
    ContainersTab& t = *d.containers;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    // (what the cursor is on, to find again)
    ContainersTab::Row::Kind was_kind = ContainersTab::Row::kNone;
    std::string was_name;
    if (const u64 l = d.ed.buf.line_of(d.ed.cursor()); l < t.lines.size()) was_kind = t.lines[l].kind, was_name = line_key(t.lines[l]);
    t.lines.clear();
    auto put = [&](const std::string& line, u8 st, ContainersTab::Row row) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += line + "\n";
        t.lines.push_back(std::move(row));
    };
    const size_t running = static_cast<size_t>(std::ranges::count(t.containers, std::string("running"), &ContainersTab::Row::state));
    put(t.title + "  \xC2\xB7 " + (!t.listed ? std::string("looking\xE2\x80\xA6") : std::to_string(t.containers.size()) + " containers, " + std::to_string(running) + " running"), 4, {});
    put("Enter logs \xC2\xB7 x shell \xC2\xB7 o open \xC2\xB7 s start/stop \xC2\xB7 r restart \xC2\xB7 D remove \xC2\xB7 i inspect \xC2\xB7 R again", 4, {});
    if (!t.why.empty()) {
        put("", 0, {});
        put(t.why, 3, {});
    }
    if (!t.containers.empty()) {
        put("", 0, {});
        size_t nw = 8, iw = 8;
        for (const ContainersTab::Row& r : t.containers) nw = std::max(nw, std::min<size_t>(r.name.size(), 30)), iw = std::max(iw, std::min<size_t>(r.image.size(), 36));
        for (const ContainersTab::Row& r : t.containers) {
            const bool up = r.state == "running";
            std::string line = std::string(up ? "\xE2\x97\x8F " : "\xE2\x97\x8B ") + padded(r.name, nw) + "  " + padded(r.image, iw) + "  " + padded(r.status, 22);
            if (!r.cpu.empty()) line += "  " + padded(r.cpu, 7) + "  " + padded(r.mem.substr(0, r.mem.find(" /")), 10);
            if (!r.ports.empty()) line += "  " + r.ports;
            while (!line.empty() && line.back() == ' ') line.pop_back();
            put(line, up ? 0 : 4, r);
        }
    } else if (t.listed && t.why.empty()) {
        put("", 0, {});
        put("No containers", 4, {});
    }
    std::string lacking;
    for (const LocalEnvKind& kind : local_env_kinds()) {
        const auto e = t.envs.find(kind.scheme);
        if (e == t.envs.end()) continue;
        if (e->second.missing) lacking += (lacking.empty() ? "" : ", ") + std::string(kind.tool);
        if (e->second.missing || (e->second.rows.empty() && e->second.why.empty())) continue;
        put("", 0, {});
        put(kind.title, 3, {});
        if (!e->second.why.empty()) put("  " + e->second.why, 4, {});
        size_t nw = 8, iw = 8;
        for (const ContainersTab::Row& r : e->second.rows) nw = std::max(nw, std::min<size_t>(r.name.size(), 30)), iw = std::max(iw, std::min<size_t>(r.image.size(), 48));
        for (const ContainersTab::Row& r : e->second.rows) {
            const bool up = r.state == "running" || r.state.empty();  // (a Nix shell is always there)
            std::string line = std::string(r.state == "running" ? "\xE2\x97\x8F " : r.state.empty() ? "  " : "\xE2\x97\x8B ") + padded(r.name, nw) + "  " + padded(r.image, iw);
            for (const std::string* s : {&r.status, &r.size, &r.files})
                if (!s->empty()) line += "  " + *s;
            while (!line.empty() && line.back() == ' ') line.pop_back();
            put(line, up ? 0 : 4, r);
        }
    }
    if (!t.compose.empty()) {
        put("", 0, {});
        put("Compose projects", 3, {});
        for (const ContainersTab::Row& r : t.compose) put("  " + padded(r.name, 24) + "  " + padded(r.status, 16) + "  " + r.files, 0, r);
    }
    if (!t.images.empty()) {
        put("", 0, {});
        put("Images", 3, {});
        size_t nw = 10;
        for (const ContainersTab::Row& r : t.images) nw = std::max(nw, std::min<size_t>(r.name.size(), 48));
        for (const ContainersTab::Row& r : t.images) put("  " + padded(r.name, nw) + "  " + padded(r.id.substr(0, 12), 12) + "  " + padded(r.size, 9) + "  " + r.created, 0, r);
    }
    if (!lacking.empty() && !t.envs_asked) {
        put("", 0, {});
        put("Not installed on " + machine_name(t.host) + ": " + lacking, 4, {});
    }
    // (the cursor on the line it was on, by what is on it)
    i64 at = -1;
    if (!t.placed && was_kind != ContainersTab::Row::kNone && was_name != t.placed_on) t.placed = true;
    for (size_t i = 0; i < t.lines.size(); ++i)
        if (t.placed ? (was_kind != ContainersTab::Row::kNone && t.lines[i].kind == was_kind && line_key(t.lines[i]) == was_name) : t.lines[i].kind != ContainersTab::Row::kNone) {
            at = static_cast<i64>(i);
            break;
        }
    if (at >= 0 && !t.placed) t.placed_on = line_key(t.lines[static_cast<size_t>(at)]), t.placed = t.listed && t.envs_asked == 0;
    panels_.view_fill(d.id, std::move(text), std::move(off), std::move(style), at, 0);
}

// A key on an environment's line: its own tool's words for it.
void ContainersFeature::env_key(Doc& d, const ContainerRow& row, const SDL_KeyboardEvent& k, bool enter, const std::string& dir) {
    const LocalEnvKind* const kind = local_env_kind(row.scheme);
    const HopKind* const hop = hop_kind(row.scheme + ":" + row.id);
    if (!kind || !hop) return;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0, up = row.state == "running";
    const std::string tool = hop_program(*hop), where = machine_name(d.containers->host);
    auto run = [&](std::vector<LocalEnvKind::Words> all, const std::string& said) {
        std::string sh;
        for (const LocalEnvKind::Words& w : all) sh += (sh.empty() ? "" : " && ") + tool + " " + sh_join(w);
        act_sh(d, sh, said, kind->tool);
    };
    if (enter || k.key == SDLK_X || k.key == SDLK_O) {
        if (!up && !kind->enters_stopped) return status_.notify(row.name + " is not running (s starts it)", 1);
        if (k.key == SDLK_O) return open_env(d, row);
        const std::string* const root = workspace_.open_folder();  // (in the folder open, which most of these have too)
        terms_.term_open(dir.empty() && root && !is_remote(*root) ? *root : dir, tool + " " + sh_join(kind->shell(row.id)), "Shell: " + row.name);
    } else if (shift && k.key == SDLK_D) {
        if (!kind->remove) return status_.notify("A Nix shell is the folder's: there is nothing to remove");
        if (status_.confirm("Remove " + row.name + " (" + kind->tool + ") on " + where + ", with what is in it?", "Remove")) run({kind->remove(row.id)}, "Removing " + row.name);
    } else if (k.key == SDLK_S || k.key == SDLK_R) {
        if (!kind->start) return status_.notify("A Nix shell is neither started nor stopped: Enter or x is a shell in it, o opens it");
        if (k.key == SDLK_R && up) run({kind->stop(row.id), kind->start(row.id)}, "Restarting " + row.name);
        else if (up) run({kind->stop(row.id)}, "Stopping " + row.name);
        else run({kind->start(row.id)}, "Starting " + row.name);
    } else if (k.key == SDLK_I) {
        if (!kind->inspect) return status_.notify(std::string(kind->tool) + " has nothing more to say of " + row.name);
        views_.json_tree_from(row.scheme + "-inspect:" + d.containers->host + ":" + row.id, "inspect " + row.name,
                              [host = d.containers->host, line = "exec " + tool + " " + sh_join(kind->inspect(row.id)), name = std::string(kind->tool)](std::stop_token stop, std::string* text, std::string* why) {
                                  std::string err;
                                  int code = 0;
                                  if (!engine_capture(host, {"/bin/sh", "-c", line}, {}, 30'000, stop, text, &err, &code, why)) return false;
                                  if (code != 0) return *why = name + ": " + first_line(err), false;
                                  return true;
                              });
    }
}

// What a container's (or project's, or image's) line asks docker, on a worker: then the list again.
void ContainersFeature::act(Doc& d, std::vector<std::string> args, const std::string& said) {
    ContainersTab& t = *d.containers;
    std::shared_ptr<ContainersUi> ui = ui_;
    const u64 doc = d.id;
    const std::string host = t.host, engine = t.engine;
    status_.notify(said + "\xE2\x80\xA6");
    ui->work([ui, doc, host, engine, args = std::move(args), said](std::stop_token stop) {
        ContainersUi::Came c;
        c.doc = doc, c.kind = ContainersUi::Came::kDone;
        std::string out, err, why;
        int code = 0;
        if (!engine_capture(host, engine_argv(engine, args), {}, 120'000, stop, &out, &err, &code, &why)) c.why = why;
        else if (code != 0) c.why = engine_failed(code, err, host, engine);
        else c.said = said + ": done";
        ui->post(std::move(c));
    });
}

// The same of an environment's tool, as a line of sh's (a virtual machine
// may take minutes to start).
void ContainersFeature::act_sh(Doc& d, const std::string& line, const std::string& said, const std::string& tool) {
    status_.notify(said + "\xE2\x80\xA6");
    ui_->work([ui = ui_, doc = d.id, host = d.containers->host, line, said, tool](std::stop_token stop) {
        ContainersUi::Came c;
        c.doc = doc, c.kind = ContainersUi::Came::kDone;
        std::string out, err, why;
        int code = 0;
        if (!engine_capture(host, {"/bin/sh", "-c", line}, {}, 30 * 60'000, stop, &out, &err, &code, &why)) {
            c.why = why;
        } else if (code != 0) {
            while (!err.empty() && err.back() == '\n') err.pop_back();
            c.why = tool + ": " + (err.empty() ? "it ended with " + std::to_string(code) : err.substr(err.rfind('\n') + 1));
        } else {
            c.said = said + ": done";
        }
        ui->post(std::move(c));
    });
}

bool ContainersFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->containers || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    ContainersTab& t = *d->containers;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    const ContainersTab::Row row = line < t.lines.size() ? t.lines[line] : ContainersTab::Row{};
    auto took = [&] {
        panels_.key_taken();
        status_.redraw();
        return true;
    };
    const bool enter = (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift;
    const bool mine = enter || (!shift && (k.key == SDLK_X || k.key == SDLK_O || k.key == SDLK_S || k.key == SDLK_R || k.key == SDLK_I)) || (shift && (k.key == SDLK_D || k.key == SDLK_R));
    if (!mine) return false;
    if (shift && k.key == SDLK_R) return list(*d), took();
    // (a terminal for it: here, or in a folder on its machine)
    std::string dir;
    if (!t.host.empty()) {
        const std::string* root = workspace_.open_folder();
        dir = root && root->starts_with(remote_prefix(t.host)) ? *root : remote_prefix(t.host) + "/";
    }
    const std::string docker = container_engine_word(t.engine);
    switch (row.kind) {
        case ContainersTab::Row::kNone: return took();
        case ContainersTab::Row::kCompose:
            if (enter) terms_.term_open(dir, docker + " compose -p " + sh_word(row.name) + " logs -f --tail 2000", "Logs: " + row.name);
            else if (!shift && k.key == SDLK_S) act(*d, {"compose", "-p", row.name, row.status.starts_with("running") ? "stop" : "start"}, (row.status.starts_with("running") ? "Stopping " : "Starting ") + row.name);
            else if (!shift && k.key == SDLK_R) act(*d, {"compose", "-p", row.name, "restart"}, "Restarting " + row.name);
            return took();
        case ContainersTab::Row::kImage:
            if (shift && k.key == SDLK_D) {
                if (status_.confirm("Remove the image " + row.name + " (" + row.id.substr(0, 12) + ") on " + machine_name(t.host) + "?", "Remove")) act(*d, {"rmi", row.id}, "Removing " + row.name);
            } else if (!shift && k.key == SDLK_I) {
                inspect(*d, row.id, row.name);
            } else if (enter) {
                terms_.term_open(dir, docker + " history " + sh_word(row.id), "History: " + row.name);
            }
            return took();
        case ContainersTab::Row::kEnv: return env_key(*d, row, k, enter, dir), took();
        case ContainersTab::Row::kContainer: break;
    }
    const bool up = row.state == "running";
    if (enter) {
        terms_.term_open(dir, docker + " logs -f --timestamps --tail 2000 " + sh_word(row.name), "Logs: " + row.name);
    } else if (k.key == SDLK_X) {
        if (!up) return status_.notify(row.name + " is not running (s starts it)", 1), took();
        terms_.term_open(dir, docker + " exec -it " + sh_word(row.name) + " sh -lc 'exec ${SHELL:-sh}'", "Shell: " + row.name);
    } else if (k.key == SDLK_O) {
        if (!up) return status_.notify(row.name + " is not running (s starts it)", 1), took();
        session_.open_project(t.engine + "://" + row.name + (t.host.empty() ? "" : "@" + t.host) + "/");
    } else if (k.key == SDLK_S) {
        act(*d, {up ? "stop" : "start", row.name}, (up ? "Stopping " : "Starting ") + row.name);
    } else if (k.key == SDLK_R) {
        act(*d, {"restart", row.name}, "Restarting " + row.name);
    } else if (shift && k.key == SDLK_D) {
        if (status_.confirm("Remove the container " + row.name + " on " + machine_name(t.host) + (up ? " (it is running: it is stopped first)" : "") + "?", "Remove"))
            act(*d, {"rm", "-f", row.name}, "Removing " + row.name);
    } else if (k.key == SDLK_I) {
        inspect(*d, row.name, row.name);
    }
    return took();
}

// i: docker inspect's answer, as a JSON tree (appjson.cpp).
void ContainersFeature::inspect(Doc& d, const std::string& what, const std::string& name) {
    const std::string host = d.containers->host, engine = d.containers->engine;
    views_.json_tree_from(engine + "-inspect:" + host + ":" + what, "inspect " + name, [host, what, engine](std::stop_token stop, std::string* text, std::string* why) {
        std::string err;
        int code = 0;
        if (!engine_capture(host, engine_argv(engine, {"inspect", what}), {}, 30'000, stop, text, &err, &code, why)) return false;
        if (code != 0) return *why = engine_failed(code, err, host, engine), false;
        return true;
    });
}

// (each frame: whether each containers tab is on show, the window too)
void ContainersFeature::shown() {
    if (!ui_) return;
    const bool window = session_.window_shown();
    for (Doc* d : docs_.open_docs())
        if (d->containers) d->containers->on_show = window && panels_.on_show(d->id);
}

std::string ContainersFeature::dump() {
    Doc* d = docs_.front_doc();
    if (!d || !d->containers) return "no containers tab";
    const ContainersTab& t = *d->containers;
    std::string out = t.title + (t.why.empty() ? "" : " | " + t.why);
    for (const ContainersTab::Row& r : t.containers) out += " | " + r.name + " " + r.image + " " + r.state + (r.cpu.empty() ? "" : " " + r.cpu + " " + r.mem.substr(0, r.mem.find(" /")));
    for (const auto& [scheme, e] : t.envs) {
        if (!e.why.empty()) out += " | " + scheme + ": " + e.why;
        for (const ContainersTab::Row& r : e.rows) out += " | " + scheme + " " + r.name + (r.state.empty() ? "" : " " + r.state);
    }
    for (const ContainersTab::Row& r : t.compose) out += " | compose " + r.name + " " + r.status;
    for (const ContainersTab::Row& r : t.images) out += " | image " + r.name;
    return out;
}

}  // namespace blit
