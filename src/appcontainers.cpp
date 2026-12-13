// The containers tab (docs/research/blit/native-general.md 7): "Show the
// containers" opens a tab of docker's containers, images and compose
// projects on the machine the file in front is on (this one, or another
// through blit's agent: docker there), each a line. Through the command
// line (`docker ps -a --format '{{json .}}'`, `docker images`, `docker
// compose ls`), as the design has it, never the engine's socket. Keys:
//
//   Enter   a container's logs (docker logs -f, in a terminal tab: search,
//           problems, kept after it ends); a compose project's logs
//   x       a shell in it (docker exec -it ... sh), in a terminal tab
//   o       open it as a folder (docker://NAME/), blit's agent copied in
//   s       start it, or stop it; r restart it
//   D       remove it (a container, an image), asked first
//   i       docker inspect, as a JSON tree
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
#include <mutex>
#include <thread>

#include "app.hpp"
#include "appjson.hpp"
#include "build.hpp"
#include "datafile.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "gitpanel.hpp"
#include "json.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

namespace {

// The engine's program as a shell word: docker (or $BLIT_DOCKER, the tests'
// stand-in), or podman (or $BLIT_PODMAN).
std::string engine_word(const std::string& engine) { return engine == "podman" ? "\"${BLIT_PODMAN:-podman}\"" : "\"${BLIT_DOCKER:-docker}\""; }

// docker (or podman) with these arguments, here or there.
std::vector<std::string> docker_argv(const std::string& engine, std::vector<std::string> args) {
    std::vector<std::string> argv = {"/bin/sh", "-c", "exec " + engine_word(engine) + " \"$@\"", "sh"};
    for (std::string& a : args) argv.push_back(std::move(a));
    return argv;
}

std::string first_line(std::string_view s) { return std::string(s.substr(0, s.find('\n'))); }

bool engine_missing(int code, const std::string& err) {
    // (127, or macOS's sh's exec, which says so with another code)
    return code == 127 || err.find("not found") != std::string::npos || (err.starts_with("sh: ") && err.find("No such file or directory") != std::string::npos);
}

std::string docker_failed(int code, const std::string& err, const std::string& host, const std::string& engine = "docker") {
    if (engine_missing(code, err)) return engine == "docker" ? not_installed("docker", host) + " (nor podman)" : not_installed(engine, host);
    return engine + ": " + first_line(err);
}

// Podman's ports ([{host_ip, container_port, host_port, protocol}]) as docker writes them.
std::string podman_ports(const json::Value& ports) {
    std::string s;
    for (const json::Value p : ports) {
        const std::string ip(p["host_ip"].str());
        s += (s.empty() ? "" : ", ") + (ip.empty() ? std::string("0.0.0.0") : ip) + ":" + std::to_string(static_cast<long long>(p["host_port"].number())) + "->" +
             std::to_string(static_cast<long long>(p["container_port"].number())) + "/" + std::string(p["protocol"].str().empty() ? "tcp" : p["protocol"].str());
    }
    return s;
}

std::string padded(std::string s, size_t n) {
    if (s.size() > n) s = s.substr(0, n - 1) + "\xE2\x80\xA6";
    size_t w = 0;
    for (const char c : s) w += (static_cast<u8>(c) & 0xC0) != 0x80;
    if (w < n) s.append(n - w, ' ');
    return s;
}

}  // namespace

struct ContainersTab {
    std::string host, title;
    std::string engine = "docker";  // or "podman": where docker is not, podman is asked
    bool watching = false;          // (its events and stats asked for)
    struct Row {
        enum Kind : u8 { kNone, kContainer, kImage, kCompose } kind = kNone;
        std::string id, name, image, state, status, ports, created, size, files;
        std::string cpu, mem;
    };
    std::vector<Row> containers, images, compose;
    std::vector<Row> lines;  // (each line's, as drawn)
    std::string why;         // (why it could not be listed)
    bool listed = false;
    bool placed = false;  // (the cursor put on the first container, once they are listed)
    bool listing = false;
    std::shared_ptr<Engine> events;
    // The stats' thread: asks while `on_show`, every 2 s.
    std::atomic<bool> on_show{false};
    std::mutex mu;
    std::condition_variable cv;
    bool stop = false;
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

struct App::ContainersUi {
    struct Came {
        u64 doc = 0;
        enum Kind : u8 { kList, kStats, kEvent, kDone } kind = kList;
        std::vector<ContainersTab::Row> containers, images, compose;
        std::vector<std::pair<std::string, std::pair<std::string, std::string>>> stats;  // (name, cpu, mem)
        std::string why, said, engine;
    };
    std::mutex mu;
    std::vector<Came> came;
    std::vector<std::jthread> workers;
    u32 working = 0;
    std::unordered_map<std::string, u64> tabs;
    void post(Came c) {
        std::lock_guard lock(mu);
        came.push_back(std::move(c));
        post_wake(Wake::kWorkbench);
    }
};

bool App::containers_busy() const { return containers_ui_ && containers_ui_->working; }

// "Show the containers": of the machine the file in front is on.
void App::containers_open() {
    std::string host;
    if (pane_->doc && is_remote(pane_->doc->ed.path)) {
        std::string there;
        split_remote(pane_->doc->ed.path, &host, &there);
    }
    if (!containers_ui_) containers_ui_ = std::make_shared<ContainersUi>();
    u64& id = containers_ui_->tabs[host];
    const bool had = id && find_doc(id);
    Doc* d = debug_tab(id, ("Containers: " + machine_name(host)).c_str());
    if (had && d->containers) return containers_list(*d);
    auto t = std::make_shared<ContainersTab>();
    t->host = host, t->title = "Containers: " + machine_name(host);
    d->containers = t;
    containers_fill(*d);
    containers_list(*d);
}

// docker's (or podman's) events, while the tab is open: the list looked at
// again on each; and each container's CPU and memory, while it is on show.
// (Once the first list has said which engine there is.)
void App::containers_watch(Doc& d) {
    ContainersTab* t = d.containers.get();
    t->watching = true;
    const std::string host = t->host, engine = t->engine;
    std::shared_ptr<ContainersUi> ui = containers_ui_;
    const u64 doc = d.id;
    EngineSpec es;
    es.host = host;
    es.argv = docker_argv(engine, {"events", "--format", engine == "podman" ? "json" : "{{json .}}"});
    es.json = true;
    t->events = Engine::run(
        std::move(es), [](std::string_view, Engine::Stream) {}, [](const EngineExit&) {},
        [ui, doc](const json::Value& v, Engine::Stream) {
            const std::string_view type = v["Type"].str();
            if (type == "container" || type == "image" || type.empty()) {
                ContainersUi::Came c;
                c.doc = doc, c.kind = ContainersUi::Came::kEvent;
                ui->post(std::move(c));
            }
        });
    t->stats = std::thread([ui, doc, host, engine, raw = t] {
        for (;;) {
            {
                std::unique_lock lock(raw->mu);
                raw->cv.wait_for(lock, std::chrono::seconds(2), [&] { return raw->stop; });
                if (raw->stop) return;
            }
            if (!raw->on_show.load()) continue;
            std::string out, err, why;
            int code = 0;
            std::stop_source never;
            if (!engine_capture(host, docker_argv(engine, {"stats", "--no-stream", "--format", engine == "podman" ? "json" : "{{json .}}"}), {}, 15'000, never.get_token(), &out, &err, &code, &why) || code != 0) continue;
            ContainersUi::Came c;
            c.doc = doc, c.kind = ContainersUi::Came::kStats;
            if (engine == "podman") {  // (one array: name, cpu_percent, mem_usage)
                json::Doc j;
                if (j.parse(out))
                    for (const json::Value v : j.root()) c.stats.push_back({std::string(v["name"].str()), {std::string(v["cpu_percent"].str()), std::string(v["mem_usage"].str())}});
            } else
                for (size_t at = 0; at < out.size();) {
                    size_t nl = out.find('\n', at);
                    if (nl == std::string::npos) nl = out.size();
                    json::Doc j;
                    if (j.parse(out.substr(at, nl - at)))
                        c.stats.push_back({std::string(j.root()["Name"].str()), {std::string(j.root()["CPUPerc"].str()), std::string(j.root()["MemUsage"].str())}});
                    at = nl + 1;
                }
            ui->post(std::move(c));
        }
    });
}

// The containers, images and compose projects looked at again.
void App::containers_list(Doc& d) {
    ContainersTab& t = *d.containers;
    if (t.listing) return;
    t.listing = true;
    std::shared_ptr<ContainersUi> ui = containers_ui_;
    ++ui->working;
    const u64 doc = d.id;
    const std::string host = t.host, known = t.listed && t.why.empty() ? t.engine : std::string();
    ui->workers.emplace_back([ui, doc, host, known](std::stop_token stop) {
        ContainersUi::Came c;
        c.doc = doc, c.kind = ContainersUi::Came::kList;
        c.engine = known.empty() ? "docker" : known;
        auto lines = [](const std::string& out, auto&& each) {
            for (size_t at = 0; at < out.size();) {
                size_t nl = out.find('\n', at);
                if (nl == std::string::npos) nl = out.size();
                json::Doc j;
                if (j.parse(out.substr(at, nl - at))) each(j.root());
                at = nl + 1;
            }
        };
        std::string out, err, why;
        int code = 0;
        bool ran = engine_capture(host, docker_argv(c.engine, {"ps", "-a", "--no-trunc", "--format", "{{json .}}"}), {}, 30'000, stop, &out, &err, &code, &why);
        if (ran && known.empty() && engine_missing(code, err)) {  // (no docker: podman, if it is there)
            std::string pout, perr;
            int pcode = 0;
            if (engine_capture(host, docker_argv("podman", {"ps", "-a", "--format", "json"}), {}, 30'000, stop, &pout, &perr, &pcode, &why) && !engine_missing(pcode, perr))
                c.engine = "podman", out = std::move(pout), err = std::move(perr), code = pcode;
        } else if (ran && c.engine == "podman") {
            out.clear(), err.clear();
            ran = engine_capture(host, docker_argv("podman", {"ps", "-a", "--format", "json"}), {}, 30'000, stop, &out, &err, &code, &why);
        }
        if (!ran) c.why = why;
        else if (code != 0) c.why = docker_failed(code, err, host, c.engine);
        else if (c.engine == "podman") {
            // (Podman's: one array; Names a list, Ports objects.)
            json::Doc j;
            if (j.parse(out))
                for (const json::Value v : j.root()) {
                    ContainersTab::Row r;
                    r.kind = ContainersTab::Row::kContainer;
                    r.id = std::string(v["Id"].str()).substr(0, 12), r.image = std::string(v["Image"].str());
                    r.name = v["Names"].is_array() && v["Names"].size() ? std::string(v["Names"].at(0).str()) : r.id;
                    r.state = std::string(v["State"].str()), r.status = std::string(v["Status"].str()), r.ports = podman_ports(v["Ports"]);
                    r.created = std::string(v["CreatedAt"].str());
                    if (r.status.empty()) r.status = r.state;
                    c.containers.push_back(std::move(r));
                }
        } else
            lines(out, [&](const json::Value& v) {
                ContainersTab::Row r;
                r.kind = ContainersTab::Row::kContainer;
                r.id = std::string(v["ID"].str()).substr(0, 12), r.name = std::string(v["Names"].str()), r.image = std::string(v["Image"].str());
                r.state = std::string(v["State"].str()), r.status = std::string(v["Status"].str()), r.ports = std::string(v["Ports"].str());
                r.created = std::string(v["RunningFor"].str());
                if (r.state.empty()) r.state = r.status.starts_with("Up") ? "running" : "exited";
                c.containers.push_back(std::move(r));
            });
        if (c.why.empty() && c.engine == "podman") {
            out.clear(), err.clear();
            json::Doc j;
            if (engine_capture(host, docker_argv("podman", {"images", "--format", "json"}), {}, 30'000, stop, &out, &err, &code, &why) && code == 0 && j.parse(out))
                for (const json::Value v : j.root()) {
                    ContainersTab::Row r;
                    r.kind = ContainersTab::Row::kImage;
                    r.id = std::string(v["Id"].str()), r.created = std::string(v["CreatedSince"].str());
                    r.size = v["Size"].is_number() ? std::format("{:.0f}MB", v["Size"].number() / 1e6) : std::string(v["Size"].str());
                    r.name = v["Names"].is_array() && v["Names"].size() ? std::string(v["Names"].at(0).str()) : "<none>";
                    c.images.push_back(std::move(r));
                }
        } else if (c.why.empty()) {
            out.clear(), err.clear();
            if (engine_capture(host, docker_argv("docker", {"images", "--format", "{{json .}}"}), {}, 30'000, stop, &out, &err, &code, &why) && code == 0)
                lines(out, [&](const json::Value& v) {
                    ContainersTab::Row r;
                    r.kind = ContainersTab::Row::kImage;
                    r.id = std::string(v["ID"].str()), r.size = std::string(v["Size"].str()), r.created = std::string(v["CreatedSince"].str());
                    r.name = std::string(v["Repository"].str()) + ":" + std::string(v["Tag"].str());
                    c.images.push_back(std::move(r));
                });
            out.clear(), err.clear();
            if (engine_capture(host, docker_argv("docker", {"compose", "ls", "-a", "--format", "json"}), {}, 30'000, stop, &out, &err, &code, &why) && code == 0) {
                json::Doc j;
                if (j.parse(out))
                    for (const json::Value v : j.root()) {
                        ContainersTab::Row r;
                        r.kind = ContainersTab::Row::kCompose;
                        r.name = std::string(v["Name"].str()), r.status = std::string(v["Status"].str()), r.files = std::string(v["ConfigFiles"].str());
                        c.compose.push_back(std::move(r));
                    }
            }
        }
        ui->post(std::move(c));
    });
}

void App::containers_done() {
    if (!containers_ui_) return;
    ContainersUi& ui = *containers_ui_;
    std::vector<ContainersUi::Came> came;
    {
        std::lock_guard lock(ui.mu);
        came.swap(ui.came);
    }
    std::vector<u64> relist;
    for (ContainersUi::Came& c : came) {
        if (c.kind == ContainersUi::Came::kList || c.kind == ContainersUi::Came::kDone) ui.working = ui.working ? ui.working - 1 : 0;
        if (c.kind == ContainersUi::Came::kDone) {
            if (!c.why.empty()) notify(c.why, 1);
            else if (!c.said.empty()) notify(c.said);
        }
        Doc* d = find_doc(c.doc);
        if (!d || !d->containers) continue;
        ContainersTab& t = *d->containers;
        switch (c.kind) {
            case ContainersUi::Came::kList: {
                t.listing = false;
                t.listed = true;
                t.why = c.why;
                // (the stats kept for those still there)
                for (ContainersTab::Row& r : c.containers)
                    for (const ContainersTab::Row& o : t.containers)
                        if (o.name == r.name && r.state == "running") r.cpu = o.cpu, r.mem = o.mem;
                t.containers = std::move(c.containers), t.images = std::move(c.images), t.compose = std::move(c.compose);
                if (t.engine != c.engine) t.engine = c.engine, t.title = "Containers: " + machine_name(t.host) + (c.engine == "podman" ? " (Podman)" : "");
                containers_fill(*d);
                if (!t.watching && c.why.empty()) containers_watch(*d);
                break;
            }
            case ContainersUi::Came::kStats: {
                bool changed = false;
                for (const auto& [name, s] : c.stats)
                    for (ContainersTab::Row& r : t.containers)
                        if (r.name == name && (r.cpu != s.first || r.mem != s.second)) r.cpu = s.first, r.mem = s.second, changed = true;
                if (changed) containers_fill(*d);
                break;
            }
            case ContainersUi::Came::kEvent:
            case ContainersUi::Came::kDone:
                if (!std::ranges::contains(relist, c.doc)) relist.push_back(c.doc);
                break;
        }
    }
    for (const u64 id : relist)
        if (Doc* d = find_doc(id); d && d->containers) containers_list(*d);
    std::erase_if(ui.workers, [](std::jthread& th) { return !th.joinable(); });
}

// Its lines made again.
void App::containers_fill(Doc& d) {
    ContainersTab& t = *d.containers;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    // (what the cursor is on, to find again)
    ContainersTab::Row::Kind was_kind = ContainersTab::Row::kNone;
    std::string was_name;
    if (const u64 l = d.ed.buf.line_of(d.ed.cursor()); l < t.lines.size()) was_kind = t.lines[l].kind, was_name = t.lines[l].name;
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
    // (the cursor on the line it was on, by what is on it)
    i64 at = -1;
    for (size_t i = 0; i < t.lines.size(); ++i)
        if (t.placed ? (was_kind != ContainersTab::Row::kNone && t.lines[i].kind == was_kind && t.lines[i].name == was_name) : t.lines[i].kind != ContainersTab::Row::kNone) {
            at = static_cast<i64>(i);
            break;
        }
    if (t.listed) t.placed = true;
    debug_tab_fill(d, std::move(text), std::move(off), std::move(style), at, 0);
}

// What a container's (or project's, or image's) line asks docker, on a worker: then the list again.
void App::containers_act(Doc& d, std::vector<std::string> args, const std::string& said) {
    ContainersTab& t = *d.containers;
    std::shared_ptr<ContainersUi> ui = containers_ui_;
    ++ui->working;
    const u64 doc = d.id;
    const std::string host = t.host, engine = t.engine;
    notify(said + "\xE2\x80\xA6");
    ui->workers.emplace_back([ui, doc, host, engine, args = std::move(args), said](std::stop_token stop) {
        ContainersUi::Came c;
        c.doc = doc, c.kind = ContainersUi::Came::kDone;
        std::string out, err, why;
        int code = 0;
        if (!engine_capture(host, docker_argv(engine, args), {}, 120'000, stop, &out, &err, &code, &why)) c.why = why;
        else if (code != 0) c.why = docker_failed(code, err, host, engine);
        else c.said = said + ": done";
        ui->post(std::move(c));
    });
}

bool App::containers_key(const SDL_KeyboardEvent& k) {
    Doc* d = pane_->doc;
    if (!d || !d->containers || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    ContainersTab& t = *d->containers;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    const ContainersTab::Row row = line < t.lines.size() ? t.lines[line] : ContainersTab::Row{};
    auto took = [&] {
        term_drop_text_ = true;
        dirty_ = true;
        return true;
    };
    const bool enter = (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift;
    const bool mine = enter || (!shift && (k.key == SDLK_X || k.key == SDLK_O || k.key == SDLK_S || k.key == SDLK_R || k.key == SDLK_I)) || (shift && (k.key == SDLK_D || k.key == SDLK_R));
    if (!mine) return false;
    if (shift && k.key == SDLK_R) return containers_list(*d), took();
    // (a terminal for it: here, or in a folder on its machine)
    std::string dir;
    if (!t.host.empty()) {
        const std::string* root = panel_root();
        dir = root && root->starts_with(remote_prefix(t.host)) ? *root : remote_prefix(t.host) + "/";
    }
    const std::string docker = engine_word(t.engine);
    switch (row.kind) {
        case ContainersTab::Row::kNone: return took();
        case ContainersTab::Row::kCompose:
            if (enter) term_open(dir, docker + " compose -p " + sh_word(row.name) + " logs -f --tail 2000", "Logs: " + row.name);
            else if (!shift && k.key == SDLK_S) containers_act(*d, {"compose", "-p", row.name, row.status.starts_with("running") ? "stop" : "start"}, (row.status.starts_with("running") ? "Stopping " : "Starting ") + row.name);
            else if (!shift && k.key == SDLK_R) containers_act(*d, {"compose", "-p", row.name, "restart"}, "Restarting " + row.name);
            return took();
        case ContainersTab::Row::kImage:
            if (shift && k.key == SDLK_D) {
                if (confirm("Remove the image " + row.name + " (" + row.id.substr(0, 12) + ") on " + machine_name(t.host) + "?", "Remove")) containers_act(*d, {"rmi", row.id}, "Removing " + row.name);
            } else if (!shift && k.key == SDLK_I) {
                containers_inspect(*d, row.id, row.name);
            } else if (enter) {
                term_open(dir, docker + " history " + sh_word(row.id), "History: " + row.name);
            }
            return took();
        case ContainersTab::Row::kContainer: break;
    }
    const bool up = row.state == "running";
    if (enter) {
        term_open(dir, docker + " logs -f --timestamps --tail 2000 " + sh_word(row.name), "Logs: " + row.name);
    } else if (k.key == SDLK_X) {
        if (!up) return notify(row.name + " is not running (s starts it)", 1), took();
        term_open(dir, docker + " exec -it " + sh_word(row.name) + " sh -lc 'exec ${SHELL:-sh}'", "Shell: " + row.name);
    } else if (k.key == SDLK_O) {
        if (!up) return notify(row.name + " is not running (s starts it)", 1), took();
        project_open(t.engine + "://" + row.name + (t.host.empty() ? "" : "@" + t.host) + "/");
    } else if (k.key == SDLK_S) {
        containers_act(*d, {up ? "stop" : "start", row.name}, (up ? "Stopping " : "Starting ") + row.name);
    } else if (k.key == SDLK_R) {
        containers_act(*d, {"restart", row.name}, "Restarting " + row.name);
    } else if (shift && k.key == SDLK_D) {
        if (confirm("Remove the container " + row.name + " on " + machine_name(t.host) + (up ? " (it is running: it is stopped first)" : "") + "?", "Remove"))
            containers_act(*d, {"rm", "-f", row.name}, "Removing " + row.name);
    } else if (k.key == SDLK_I) {
        containers_inspect(*d, row.name, row.name);
    }
    return took();
}

// i: docker inspect's answer, as a JSON tree (appjson.cpp).
void App::containers_inspect(Doc& d, const std::string& what, const std::string& name) {
    const std::string host = d.containers->host, engine = d.containers->engine;
    json_trees().open_from(engine + "-inspect:" + host + ":" + what, "inspect " + name, [host, what, engine](std::stop_token stop, std::string* text, std::string* why) {
        std::string err;
        int code = 0;
        if (!engine_capture(host, docker_argv(engine, {"inspect", what}), {}, 30'000, stop, text, &err, &code, why)) return false;
        if (code != 0) return *why = docker_failed(code, err, host, engine), false;
        return true;
    });
}

// (each frame: whether each containers tab is on show, the window too)
void App::containers_shown() {
    if (!containers_ui_) return;
    const bool window = !win_ || !(SDL_GetWindowFlags(win_) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED));
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (d->containers) d->containers->on_show = window && p->doc == d.get();
}

std::string App::containers_dump() {
    Doc* d = pane_->doc;
    if (!d || !d->containers) return "no containers tab";
    const ContainersTab& t = *d->containers;
    std::string out = t.title + (t.why.empty() ? "" : " | " + t.why);
    for (const ContainersTab::Row& r : t.containers) out += " | " + r.name + " " + r.image + " " + r.state + (r.cpu.empty() ? "" : " " + r.cpu + " " + r.mem.substr(0, r.mem.find(" /")));
    for (const ContainersTab::Row& r : t.compose) out += " | compose " + r.name + " " + r.status;
    for (const ContainersTab::Row& r : t.images) out += " | image " + r.name;
    return out;
}

}  // namespace blit
