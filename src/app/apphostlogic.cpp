// The application's logic run here with its hardware calls made on a board
// (apphostlogic.hpp). "Set up logic to run here…" asks for the header that
// declares the hardware's functions, the source with the logic's main and
// the way to the board, and writes .blit/hostlogic.json, the project's to
// change; "Run the logic here…" writes the C that carries the calls, builds
// the logic, reaches the board and runs the logic in a terminal. From then
// on the save of a file it is made from builds what that reaches, and starts
// the program again if it is another one: the link to the board stays open,
// and the board keeps running. A build that fails leaves the logic that runs
// as it is. The link is let go of while something else needs the board
// (devicedesk.hpp); after a flash the logic starts again with the board.
//
// The calls' tab: Enter goes to a function's declaration, f shows one
// function's calls alone, r starts the logic again, k keeps the recording,
// p replays one, s stops. Closing the tab ends it all.
#include "apphostlogic.hpp"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "amount.hpp"
#include "boardcalls.hpp"
#include "boarddebug.hpp"
#include "build.hpp"
#include "buildread.hpp"
#include "config.hpp"
#include "cosim.hpp"
#include "fsio.hpp"
#include "hostlogic.hpp"
#include "hwgate.hpp"
#include "loopback.hpp"
#include "mainqueue.hpp"
#include "portrows.hpp"
#include "probeserver.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "usb.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr const char* kName = "host logic";  // (the desk's)
constexpr const char* kProblems = "Logic run here";
constexpr const char* kNone = "No logic to run here in this project yet: \"Set up logic to run here, its hardware on the board\xE2\x80\xA6\" makes one";
constexpr size_t kMostSources = 4000;
constexpr u64 kMostText = 4u << 20;
constexpr u64 kMostRecording = 1u << 30;
const char* const kDots = "\xE2\x80\xA6";

std::string config_path(const std::string& root) { return root + "/.blit/hostlogic.json"; }
std::string leaf(const std::string& p) { return std::string(path_base(p)); }
std::string from_root(const std::string& root, const std::string& path) { return path.starts_with(root + "/") ? path.substr(root.size() + 1) : path; }
bool is_source(const std::string& path) {
    const std::string e = std::filesystem::path(path).extension().string();
    return e == ".c" || e == ".cpp" || e == ".cc" || e == ".cxx" || e == ".h" || e == ".hpp" || e == ".hh" || e == ".hxx" || e == ".inc" || e == ".def";
}

}  // namespace

struct HostLogicFeature::Ui {
    std::string root, link;  // "ttyACM0, 115200 8N1"
    HostLogic config;
    std::string replayed;  // the recording that answers in the board's place ("": the board)
    std::shared_ptr<const HwGate> gate;
    std::unique_ptr<CallBroker> broker;
    std::optional<DeviceClaim> claim;  // (none: a server the user runs)
    // The build:
    std::stop_source stop;
    bool building = false, again = false;
    std::optional<HostLogicBuild> made;  // the last one that was whole
    std::string bad;                     // why the last one was not
    bool problems = false;               // it left some in the Problems list
    bool board_new = false;              // the board's files were written anew, and it has not answered with them
    // The logic's program:
    u64 term = 0;
    bool alive = false;       // its terminal runs it
    bool want = false;        // it is to be started once the board is ready
    std::string ended;        // how it ended
    // The tab:
    CallBroker::Look look;
    ChipText text;
    i64 only = -1;
};

// What is known of a setup so far.
struct HostLogicFeature::SetUp {
    std::string root;
    HostLogic config;
};

HostLogicFeature::HostLogicFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, TermAccess& terms, DebugAccess& debug, WriteAccess& writes)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), devices_(devices), terms_(terms), debug_(debug), writes_(writes) {
    devices_.devices().holder({
        .name = kName,
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                if (ui_ && ui_->claim && ui_->broker && ui_->broker->board() && ui_->broker->board()->held()) out.push_back(*ui_->claim);
                return out;
            },
        .let_go =
            [this](const DeviceClaim&, std::function<void(std::string)> gone) {
                if (!ui_ || !ui_->broker || !ui_->broker->board()) return gone({});
                ui_->broker->board()->let_go([main = tasks_.main_queue().handle(), gone = std::move(gone)] { main.post([gone] { gone({}); }); });
            },
        .take_back =
            [this](const DeviceClaim&, const DeviceLeft& left) {
                if (!ui_ || !ui_->broker || !ui_->broker->board()) return;
                ui_->broker->board()->open();
                // (The board began anew: so does its logic, which set it up.)
                if (left.how == DeviceAfter::kNewProgram) ui_->want = true;
            },
    });
}

HostLogicFeature::~HostLogicFeature() = default;

// ---------------------------------------------------------------- the project's configurations

std::string HostLogicFeature::local_root() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open the project's folder first", 1), std::string();
    if (is_remote(*root)) return status_.notify("The logic is built and run on this machine: the project is on another", 1), std::string();
    return *root;
}

bool HostLogicFeature::read(HostLogics* all, std::string* root) {
    *root = local_root();
    if (root->empty()) return false;
    std::string text, why;
    if (!fs_read(config_path(*root), &text, 1u << 20)) {
        status_.notify_act(kNone, 1, "Set up", [this] { set_up(); });
        return false;
    }
    if (!hostlogics_read(text, all, &why)) return status_.notify(".blit/hostlogic.json: " + why, 1), false;
    if (all->configs.empty()) return status_.notify(".blit/hostlogic.json has no configuration in it", 1), false;
    return true;
}

bool HostLogicFeature::write(const std::string& root, const HostLogics& all) {
    std::string why;
    if (fs_mkdirs(root + "/.blit", &why) && fs_write(config_path(root), hostlogics_text(all), &why)) return true;
    status_.notify("Could not write .blit/hostlogic.json: " + why, 1);
    return false;
}

void HostLogicFeature::choose() {
    HostLogics all;
    std::string root;
    if (!read(&all, &root)) return;
    std::vector<std::string> rows;
    const HostLogic* const now = hostlogic_find(all);
    for (const HostLogic& c : all.configs) rows.push_back(c.name + "  " + c.link + (&c == now ? "  (chosen)" : ""));
    status_.choose("The logic to run here", std::move(rows), [this, all, root](int i) mutable {
        if (i < 0 || static_cast<size_t>(i) >= all.configs.size()) return;
        all.active = all.configs[static_cast<size_t>(i)].name;
        if (write(root, all)) status_.notify("The logic that runs here: " + all.active);
    });
}

void HostLogicFeature::edit() {
    const std::string root = local_root();
    if (root.empty()) return;
    if (fs_kind(config_path(root)) != 1) return status_.notify_act(kNone, 1, "Set up", [this] { set_up(); });
    docs_.open_file(config_path(root));
}

// The run configuration whose board it is (false: none).
bool HostLogicFeature::board_of(const HostLogic& c, BuildTask* out) {
    if (c.board.empty()) {
        const BuildTask* const t = build_.board_config();
        return t && (*out = *t, true);
    }
    for (BuildTask& t : build_.build_tasks())
        if (t.name == c.board && t.board.set) return *out = std::move(t), true;
    return false;
}

// ---------------------------------------------------------------- a run

void HostLogicFeature::run() {
    if (!status_.hardware_armed("make hardware calls on the board")) return;
    HostLogics all;
    std::string root;
    if (!read(&all, &root)) return;
    build_.when_built([this, all, root] {
        const HostLogic& c = *hostlogic_find(all);
        HostLink l;
        (void)host_link_read(c.link, &l);
        // (The board's own port where its run configuration has none: asked for, and written down.)
        if (l.kind == HostLink::kSerial && l.port.empty())
            if (BuildTask b; !board_of(c, &b) || b.board.port.empty())
                return need_link([this, all, root, name = c.name](const std::string& link) mutable {
                    for (HostLogic& x : all.configs)
                        if (x.name == name) x.link = link;
                    if (write(root, all)) begin(*hostlogic_find(all), root, {});
                });
        begin(c, root, {});
    });
}

void HostLogicFeature::replay() {
    HostLogics all;
    std::string root;
    if (!read(&all, &root)) return;
    const HostLogic c = *hostlogic_find(all);
    ++working_;
    tasks_.job([this, c, root](std::stop_token) -> std::function<void()> {
        // (The last run's and the one's before, then those kept.)
        std::vector<std::string> paths, rows;
        const std::string dir = hostlogic_folder(root, c);
        for (const auto& [name, what] : {std::pair<std::string, std::string>{"last.calls", "The last run"}, {"previous.calls", "The run before it"}}) {
            std::string head;
            if (!fs_read(dir + "/" + name, &head, kMostRecording)) continue;
            CallRecording r;
            std::string why;
            if (!call_recording_read(head, &r, &why) || r.calls.empty()) continue;
            paths.push_back(dir + "/" + name);
            rows.push_back(what + "  \xC2\xB7 " + r.when + "  \xC2\xB7 " + std::to_string(r.calls.size()) + " calls  \xC2\xB7 " + r.link);
        }
        for (const std::string& p : files_under(root, {".calls"}, 8, 200)) paths.push_back(p), rows.push_back(from_root(root, p));
        return [this, c, root, paths, rows] {
            --working_;
            if (paths.empty()) return status_.notify("No recording of hardware calls here yet: each run with the board makes one", 1);
            status_.choose("The recording to answer the logic's hardware calls", rows, [this, c, root, paths](int i) {
                if (i >= 0 && static_cast<size_t>(i) < paths.size()) begin(c, root, paths[static_cast<size_t>(i)]);
            });
        };
    });
}

void HostLogicFeature::begin(const HostLogic& c, const std::string& root, const std::string& replayed) {
    if (!build_.trusted_to_run(root, c.name, hostlogic_runs(c))) return;
    // (A replay of the run before must outlive this one's recording: read before anything is started.)
    end();
    ui_ = std::make_shared<Ui>();
    Ui& u = *ui_;
    u.root = root, u.config = c, u.replayed = replayed;
    u.gate = status_.hardware_gate_here();
    u.want = true;
    u.link = replayed.empty() ? c.link : "a recording";
    show();
    build();
}

// Everything of a run ended: the program, the link.
void HostLogicFeature::end() {
    if (!ui_) return;
    const std::shared_ptr<Ui> u = std::exchange(ui_, nullptr);
    u->stop.request_stop();
    if (u->alive) terms_.term_stop(u->term, true);
    if (u->term) left_ = u->term;
    u->broker.reset();
    devices_.devices().forget(kName);
}

void HostLogicFeature::stop() {
    if (!ui_) return status_.notify("No logic runs here");
    const std::string name = ui_->config.name;
    end();
    if (tab_ && panels_.tab_open(tab_)) docs_.close_tab(tab_);
    tab_ = 0;
    status_.notify(name + " is stopped, and the board let go of");
}

void HostLogicFeature::build() {
    Ui& u = *ui_;
    if (u.building) {
        u.again = true;
        u.stop.request_stop();
        return;
    }
    u.building = true, u.again = false;
    if (!running_jobs().has("host logic"))  // (one row for as long as it goes on, built again at each save)
        running_jobs().begin({.name = "Logic run here: " + u.config.name, .kind = "run", .key = "host logic", .live = [this, w = std::weak_ptr<Ui>(ui_)] { return w.lock() == ui_ && running(); }, .stop = [this] { stop(); }});
    u.stop = {};
    fill();
    tasks_.job([this, w = std::weak_ptr<Ui>(ui_), root = u.root, c = u.config, stop = u.stop.get_token()](std::stop_token closing) -> std::function<void()> {
        std::stop_source either;
        const std::stop_callback a(stop, [&] { either.request_stop(); });
        const std::stop_callback b(closing, [&] { either.request_stop(); });
        auto made = std::make_shared<HostLogicBuild>(hostlogic_build(root, c, either.get_token()));
        return [this, w, made] {
            if (const auto x = w.lock(); x && x == ui_) built(std::move(*made));
        };
    });
}

void HostLogicFeature::built(HostLogicBuild b) {
    Ui& u = *ui_;
    u.building = false;
    // (What it was made from is known even of one that failed: the next save is seen.)
    if (u.made) u.made->reads.insert(b.reads.begin(), b.reads.end());
    u.board_new |= b.board_new;
    if (u.again) return build();
    std::vector<BuildProblem> found;
    std::string kind;
    (void)read_problems(b.output, u.root + "/build.log", {}, &found, &kind);
    // (Said when there are some, or were: not at each save that is right.)
    if (!found.empty() || u.problems) u.problems = !found.empty(), panels_.own_problems(kProblems, "compiler", std::move(found));
    if (!b.ok) {
        u.bad = b.why;
        if (!u.made && !u.alive) status_.notify(u.config.name + ": " + b.why, 1);
        return fill();
    }
    u.bad.clear();
    const bool first = !u.made, another = b.program_new;
    u.made = std::move(b);
    if (!u.broker) connect(*u.made);
    else u.broker->layer(u.made->layer);
    if (another && !first) u.want = true;
    done();
}

// The board reached, or the recording in its place.
void HostLogicFeature::connect(const HostLogicBuild& b) {
    Ui& u = *ui_;
    const HostLogic& c = u.config;
    CallsSpec s;
    s.layer = b.layer, s.name = c.name, s.folder = hostlogic_folder(u.root, c), s.limits = c.limits, s.answer_ms = c.answer_ms;
    s.notify = [] { post_wake(Wake::kHostLogic); };
    if (!u.replayed.empty()) {
        auto r = std::make_shared<CallRecording>();
        std::string text, why;
        if (!fs_read(u.replayed, &text, kMostRecording) || !call_recording_read(text, r.get(), &why)) {
            u.bad = leaf(u.replayed) + ": " + (why.empty() ? "it cannot be read" : why), u.want = false;
            return status_.notify(u.bad, 1);
        }
        u.link = "a recording of " + r->when + " (" + r->link + ")";
        s.link = u.link, s.replay = std::move(r);
        u.broker = std::make_unique<CallBroker>(std::move(s));
        return;
    }
    HostLink l;
    (void)host_link_read(c.link, &l);
    BuildTask task;
    const bool known = board_of(c, &task);
    const Board& board = task.board;
    if (l.kind == HostLink::kSerial) {
        HwLinkSpec port;
        port.kind = HwLinkSpec::kSerial, port.gate = u.gate;
        port.port.path = l.port.empty() ? board.port : l.port;
        port.config.baud = board.baud > 0 && l.speed.empty() ? static_cast<u32>(board.baud) : workspace_.config().serial_baud;
        if (!l.speed.empty() && !serial_parse(l.speed, &port.config)) {
            u.bad = "not a serial port's speed: " + l.speed, u.want = false;
            return status_.notify(c.name + ": " + u.bad, 1);
        }
        port.name = leaf(port.port.path);
        u.link = port.name + ", " + serial_text(port.config);
        DeviceClaim claim;
        claim.device = known && port.port.path == board.port ? board_device(board, {}) : DeviceId{};
        claim.device.ports = {port.port.path};
        claim.part = DevicePart::kPort;
        u.claim = std::move(claim);
        s.board = call_link_serial(std::move(port));
    } else {
        CallProbe p;
        p.server.kind = HwLinkSpec::kProgram, p.server.gate = u.gate;
        p.kind = l.server, p.end = l.end;
        const std::string elf = c.elf.empty() ? task.elf(u.root) : path_in(u.root, c.elf);
        p.box = [elf](CallProbe::Box* box, std::string* why) { return hostlogic_box(elf, &box->at, &box->big, why); };
        if (l.server.empty()) {
            const std::string preset = board_preset(board);
            const ProbeServer server = probe_server(board, preset, loopback_free_port());
            if (!server.why.empty()) {
                u.bad = server.why, u.want = false;
                return status_.notify(c.name + ": " + u.bad, 1);
            }
            p.kind = server.kind, p.end.port = server.port;
            if (!server.command.empty()) p.server.argv = {"sh", "-c", server.command}, p.server.name = server.tool;
            u.link = "the debug probe, by " + (server.tool.empty() ? preset : server.tool);
            u.claim = board_claim(board, u.root, {});
            u.claim->part = DevicePart::kDebug;
        } else {
            u.link = "the " + l.server + " server at " + l.end.text();
        }
        s.board = call_link_probe(std::move(p));
    }
    s.link = u.link;
    u.broker = std::make_unique<CallBroker>(std::move(s));
    if (!u.claim) return u.broker->board()->open();
    u.claim->what = c.name + "'s hardware calls", u.claim->holder = kName;
    devices_.devices().take(*u.claim, [this, w = std::weak_ptr<Ui>(ui_)](const std::string& no) {
        const std::shared_ptr<Ui> x = w.lock();
        if (!x || x != ui_ || !x->broker) return;
        if (no.empty()) x->broker->board()->open();
        else x->broker->board()->close(no);
    });
}

// The program started in a terminal, in place of the one that ran.
void HostLogicFeature::start() {
    Ui& u = *ui_;
    if (u.alive && !docs_.find_doc(u.term)) u.alive = false;  // (its tab was closed)
    if (u.alive) {  // (the board has carried out what it was asked: the program is at no harm between two calls)
        terms_.term_stop(u.term, true);
        return;  // (its end starts the next)
    }
    u.want = false;
    std::string cmd = sh_word(u.made->program);
    for (const std::string& a : u.config.args) cmd += " " + sh_word(a);
    const u64 old = u.term;
    u.term = terms_.term_docked(u.root, cmd, u.config.name);
    for (const u64 t : {old, std::exchange(left_, 0)})
        if (t && docs_.find_doc(t)) docs_.close_tab(t);
    u.alive = u.term != 0;
    u.ended.clear();
    terms_.term_ended(u.term, [this, w = std::weak_ptr<Ui>(ui_), term = u.term](int status) {
        const std::shared_ptr<Ui> x = w.lock();
        if (!x || x != ui_ || x->term != term) return;
        x->alive = false;
        x->ended = status ? "ended with status " + std::to_string(status) : "has ended";
        done();
    });
}

void HostLogicFeature::saved(const std::string& path) {
    if (!ui_) return;
    Ui& u = *ui_;
    if (path == config_path(u.root)) {
        HostLogics all;
        std::string text, why;
        if (!fs_read(path, &text, 1u << 20)) return;
        if (!hostlogics_read(text, &all, &why)) return status_.notify(".blit/hostlogic.json: " + why, 1);
        const HostLogic* const c = hostlogic_find(all, u.config.name);
        if (!c) return;
        // (The link, or what the broker was given: begun again.)
        const bool other = c->link != u.config.link || c->board != u.config.board || c->elf != u.config.elf || c->answer_ms != u.config.answer_ms || c->limits.all_us != u.config.limits.all_us || c->limits.own_us != u.config.limits.own_us;
        if (other && u.replayed.empty() && !status_.hardware_armed("make hardware calls on the board")) return;
        if (other) return begin(*c, u.root, std::string(u.replayed));
        u.want |= c->args != u.config.args;
        u.config = *c;
        return build();
    }
    // (One whose build is the project's own, or that has not been whole yet: any source.)
    const bool any = !u.config.build.empty() || !u.made || !u.bad.empty();
    if ((any && path.starts_with(u.root + "/") && is_source(path)) || (u.made && u.made->reads.contains(path))) build();
}

// What the broker has now; the program started once the board is ready for it.
void HostLogicFeature::done() {
    if (!ui_) return;
    Ui& u = *ui_;
    if (u.broker) {
        u.look = u.broker->look();
        if (u.look.state == CallBroker::kReady) u.board_new = false;
        if (u.want && u.made && !u.building && u.bad.empty() && u.look.state == CallBroker::kReady) start();
    }
    fill();
}

void HostLogicFeature::sync() {
    if (ui_ && tab_ && !panels_.tab_open(tab_)) end(), tab_ = 0;
}

bool HostLogicFeature::busy() const {
    if (working_) return true;
    if (!ui_) return false;
    const Ui& u = *ui_;
    // (A board that has not answered yet may never: not waited for.)
    return u.building || (u.want && u.bad.empty() && (!u.broker || u.look.state == CallBroker::kReady || (u.look.state == CallBroker::kReaching && u.look.why.empty())));
}
// (Its terminal can know of its end before the link of its calls does.)
bool HostLogicFeature::running() const { return ui_ && (ui_->alive || ui_->look.running || (ui_->want && ui_->bad.empty()) || ui_->building); }

// ---------------------------------------------------------------- the calls' tab

void HostLogicFeature::show() {
    if (!ui_) return status_.notify("No logic runs here: \"Run the logic here, its hardware calls on the board\" starts it", 1);
    panels_.view_open(&tab_, ("Hardware calls: " + ui_->config.name).c_str());
    ui_->text = {};
    fill();
}

void HostLogicFeature::fill() {
    if (!ui_ || !panels_.tab_open(tab_)) return;
    Ui& u = *ui_;
    CallsShown s;
    s.title = u.config.name + ": the logic here, its hardware " + (u.replayed.empty() ? "on the board, over " : "answered from ") + u.link;
    const auto note = [&](const std::string& t) { s.notes.push_back(t); };
    const CallBroker::Look& l = u.look;
    if (u.building) note(std::string("Building the logic") + kDots);
    else if (!u.bad.empty()) note(u.bad + (u.alive ? ". The logic built before it still runs." : ""));
    if (u.broker && u.replayed.empty()) {
        if (l.state == CallBroker::kReaching) note("Reaching the board" + (l.why.empty() ? std::string(kDots) : ": " + l.why));
        else if (l.state == CallBroker::kOther) note("Waiting for the board: " + l.why);
        else if (l.state == CallBroker::kGone) note("The board is not there: " + l.why);
        if (u.board_new || (l.state == CallBroker::kReaching && !l.why.empty()))
            note("Its program has the C files in " + u.config.board_files + " and calls blit_board_serve() in its loop (blit_board.h says how).");
        else if (l.measured && l.state == CallBroker::kReady) note("The link takes " + time_text(l.cost.base_us * 1e3) + " for a call, and " + time_text(l.cost.byte_us * 100 * 1e3) + " for each 100 bytes.");
    }
    if (l.running) note("The logic runs (process " + std::to_string(l.pid) + ").");
    else if (l.runs && !u.ended.empty() && !u.want) note("The logic " + u.ended + ".");
    if (!l.failed.empty()) note("The last call was not made: " + l.failed);
    if (!l.unkept.empty()) note("Note: " + l.unkept + ".");
    if (!u.replayed.empty() && l.made) {
        note(std::to_string(l.made - std::min<u64>(l.made, l.apart)) + " calls answered in the recording's order, " + std::to_string(l.apart) + " out of it" + (l.running ? "" : ", " + std::to_string(l.left) + " of it left") +
             ". The times are those of the board then.");
        if (!l.first_apart.empty()) note("The first that differs: " + l.first_apart + ".");
    }
    if (u.made)
        for (const HwFunction& f : u.made->layer.left_out) note("Left out: " + f.name + ", " + f.why + ".");
    note("Enter its declaration   f its calls alone   r start again   k keep the recording   p replay   s stop");
    s.functions = &l.functions, s.tallies = &l.tallies, s.cost = l.cost, s.measured = l.measured && u.replayed.empty(), s.limits = u.config.limits;
    s.calls = &l.calls, s.made = l.made, s.only = u.only;
    ChipText t;
    calls_text(&t, s);
    if (t.text == u.text.text) return;
    const bool begun = u.text.text.empty();
    u.text = t;
    panels_.view_fill(tab_, std::move(t.text), std::move(t.off), std::move(t.style), begun ? 0 : -1, 0);
    debug_.view_faults(tab_);  // (what is over its limit in the colour of an error)
}

std::string HostLogicFeature::dump() const { return ui_ ? ui_->text.text : "no logic runs here"; }

bool HostLogicFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !panels_.tab_in_front(tab_) || !panels_.view_keys() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    Ui& u = *ui_;
    // The function of the cursor's row.
    const auto here = [&]() -> i64 {
        const i64 line = panels_.tab_cursor_line(tab_);
        const i64 f = line >= 0 && static_cast<size_t>(line) < u.text.rows.size() ? u.text.rows[static_cast<size_t>(line)].first : -1;
        return f < static_cast<i64>(u.look.functions.size()) ? f : -1;
    };
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            const i64 f = here();
            if (f < 0) return false;
            panels_.key_taken();
            const HwFunction& fn = u.look.functions[static_cast<size_t>(f)];
            docs_.open_at(fn.file.starts_with('/') ? fn.file : u.root + "/" + fn.file, fn.line ? fn.line - 1 : 0, 0);
            return true;
        }
        case SDLK_F: {
            panels_.key_taken();
            const i64 f = here();
            u.only = f == u.only ? -1 : f;
            fill();
            return true;
        }
        case SDLK_R:
            panels_.key_taken();
            if (u.replayed.empty() && u.broker && u.look.state == CallBroker::kGone) return run(), true;  // (the link too)
            u.want = true;
            build();
            return true;
        case SDLK_K: return panels_.key_taken(), keep(), true;
        case SDLK_P: return panels_.key_taken(), replay(), true;
        case SDLK_S: return panels_.key_taken(), stop(), true;
        default: return false;
    }
}

// The last run's recording copied where it stays.
void HostLogicFeature::keep() {
    HostLogics all;
    std::string root;
    if (!read(&all, &root)) return;
    const HostLogic c = ui_ ? ui_->config : *hostlogic_find(all);
    const std::string from = hostlogic_folder(root, c) + "/last.calls";
    if (fs_kind(from) != 1) return status_.notify("No recording of hardware calls here yet: each run with the board makes one", 1);
    status_.ask("Keep the recording as (from the project's folder)", "recordings/" + c.name + ".calls", [this, root, from](const std::string& typed) -> std::string {
        std::string to(str_trim(typed)), why;
        if (to.empty()) return {};
        if (!to.ends_with(".calls")) to += ".calls";
        if (to[0] != '/') to = root + "/" + to;
        FileWrite w(to, "the recording kept");
        if (!writes_.write_ask(w, &why)) return why;
        if (!fs_mkdirs(parent_of(to), &why) || !fs_copy(from, w.part(), &why, {}) || !w.put_part(&why)) return w.drop_part(), "The recording was not kept: " + why;
        writes_.write_kept(std::move(w));
        status_.notify("Kept as " + from_root(root, to));
        return {};
    });
}

// ---------------------------------------------------------------- a setup

// The way to the board asked for: this machine's serial ports, the board's probe, a server.
void HostLogicFeature::need_link(std::function<void(const std::string&)> then) {
    ++working_;
    const BuildTask* const c = build_.board_config();
    const std::string mine = c ? c->board.port : std::string(), preset = c ? board_preset(c->board) : std::string(), name = c ? c->name : std::string();
    const std::string speed = std::to_string(c && c->board.baud > 0 ? static_cast<u32>(c->board.baud) : workspace_.config().serial_baud);
    tasks_.job([this, then = std::move(then), mine, preset, name, speed](std::stop_token) -> std::function<void()> {
        std::vector<std::string> rows, links;
        if (!mine.empty()) rows.push_back(name + "'s serial port, " + leaf(mine)), links.emplace_back("serial");
        if (!preset.empty()) rows.push_back(name + "'s debug probe, by " + preset), links.emplace_back("probe");
        for (const PortRow& r : port_rows(usb_list(), {}))
            if (r.id.path != mine) rows.push_back(r.text), links.push_back("serial:" + r.id.path + " " + speed);
        return [this, then, rows, links] {
            --working_;
            status_.choose("The way to the board", rows, [then, links](int i) {
                if (i >= 0 && static_cast<size_t>(i) < links.size()) then(links[static_cast<size_t>(i)]);
            });
            status_.choose_typed([then](const std::string& text) -> std::string {
                std::string t(str_trim(text));
                if (t.starts_with("/")) t = "serial:" + t;
                if (HostLink l; !host_link_read(t, &l)) return "Not a way to a board: " + t;
                then(t);
                return {};
            });
            status_.find_ask_footer("Or type one: /dev/ttyACM0 115200, gdb:127.0.0.1:3333, openocd:127.0.0.1:6666");
        };
    });
}

void HostLogicFeature::set_up() {
    auto s = std::make_shared<SetUp>();
    s->root = local_root();
    if (s->root.empty()) return;
    ++working_;
    tasks_.job([this, s](std::stop_token) -> std::function<void()> {
        std::vector<std::string> all = files_under(s->root, {".h", ".hpp", ".hh", ".hxx"}, 10, kMostSources), rows;
        std::ranges::stable_sort(all, {}, [&](const std::string& p) { return hw_header_rank(from_root(s->root, p)); });
        for (const std::string& p : all) rows.push_back(from_root(s->root, p));
        return [this, s, rows] {
            --working_;
            if (rows.empty()) return status_.notify("No C header in this project: the hardware's functions are read from the one that declares them", 1);
            status_.choose("The header that declares the hardware's functions", rows, [this, s, rows](int i) {
                if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
                s->config.headers = {rows[static_cast<size_t>(i)]};
                set_up_logic(s);
            });
        };
    });
}

// Its sources: the one with the main, and those beside it with neither a main nor the hardware's functions.
void HostLogicFeature::set_up_logic(std::shared_ptr<SetUp> s) {
    ++working_;
    tasks_.job([this, s](std::stop_token stop) -> std::function<void()> {
        std::vector<std::string> mains;
        for (const std::string& f : files_under(s->root, {".c", ".cpp", ".cc", ".cxx"}, 10, kMostSources)) {
            std::string text;
            if (stop.stop_requested()) break;
            if (fs_read(f, &text, kMostText) && cosim_has_main(text)) mains.push_back(from_root(s->root, f));
        }
        return [this, s, mains] {
            --working_;
            if (mains.empty()) return status_.notify("No C source with a main in this project: the logic is a program of this machine's, with a main that sets it up and runs it", 1);
            const auto with = [this, s, mains](int i) {
                if (i < 0 || static_cast<size_t>(i) >= mains.size()) return;
                const std::string main = mains[static_cast<size_t>(i)];
                ++working_;
                tasks_.job([this, s, main](std::stop_token) -> std::function<void()> {
                    HostLogic& c = s->config;
                    const std::string dir = parent_of(s->root + "/" + main);
                    c.name = leaf(dir) == "src" || dir == s->root ? leaf(s->root) : leaf(dir);
                    c.sources = {main}, c.incdirs = {dir == s->root ? "." : from_root(s->root, dir)};
                    for (const char* const inc : {"include", "inc"})
                        if (fs_kind(s->root + "/" + inc) == 2) c.incdirs.emplace_back(inc);
                    const HostLogicBuild l = hostlogic_layer(s->root, c);
                    const auto defined = [&](const std::string& text) {
                        std::vector<std::string> out;
                        for (const std::vector<HwFunction>* v : {&l.layer.calls, &l.layer.left_out})
                            for (const HwFunction& f : *v)
                                if (hostlogic_defines(text, f.name)) out.push_back(f.name);
                        return out;
                    };
                    std::string text;
                    for (const std::string& f : files_under(dir, {".c", ".cpp", ".cc", ".cxx"}, 0, 200)) {
                        if (!fs_read(f, &text, kMostText)) continue;
                        const std::string at = from_root(s->root, f);
                        if (at == main)
                            for (const std::string& fn : defined(text)) c.said[fn].here = true;
                        else if (!cosim_has_main(text) && defined(text).empty()) c.sources.push_back(at);
                    }
                    return [this, s, l] {
                        --working_;
                        if (!l.ok) return status_.notify(s->config.headers.front() + ": " + l.why, 1);
                        build_.when_built([this, s] {
                            need_link([this, s](const std::string& link) {
                                s->config.link = link;
                                set_up_done(*s);
                            });
                        });
                    };
                });
            };
            if (mains.size() == 1) return with(0);
            status_.choose("The source with the logic's main", mains, with);
        };
    });
}

void HostLogicFeature::set_up_done(const SetUp& s) {
    HostLogics all;
    std::string text, why;
    if (fs_read(config_path(s.root), &text, 1u << 20) && !hostlogics_read(text, &all, &why)) return status_.notify(".blit/hostlogic.json: " + why, 1);
    HostLogic c = s.config;
    for (int n = 2; hostlogic_find(all, c.name); ++n) c.name = s.config.name + "-" + std::to_string(n);
    all.active = c.name;
    all.configs.push_back(c);
    if (!write(s.root, all)) return;
    // The board's side written at once, for its own build.
    ++working_;
    tasks_.job([this, c, root = s.root](std::stop_token stop) -> std::function<void()> {
        const HostLogicBuild b = hostlogic_build(root, c, stop);
        return [this, c, b] {
            --working_;
            if (!b.ok) return status_.notify_act(c.name + " is set up, and does not build yet: " + b.why, 1, "Edit", [this] { edit(); });
            status_.notify_act(c.name + " is set up. Build the C files in " + c.board_files + " into the board's program, call blit_board_serve() in its loop (blit_board.h says how), and flash it", 0, "Run", [this] { run(); });
        };
    });
}

}  // namespace blit
