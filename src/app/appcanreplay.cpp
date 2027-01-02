// "Replay a CAN log…": a log (any of those "Open a CAN log…" reads) sent
// onto a bus again (canreplay.hpp): at its own speed or another, or a frame
// at a time. Its tab shows where the replay is, the frames just sent and
// those that are next, and how far from the log's times they went out.

#include "appcanreplay.hpp"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <utility>
#include <vector>

#include "devicelist.hpp"
#include "fsio.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr const char* kWhat = "replay a CAN log onto a bus";
constexpr double kSpeeds[] = {0.01, 0.1, 0.25, 0.5, 1, 2, 5, 10, 100};
constexpr size_t kBehind = 8, kAhead = 16;  // the frames shown around where it is

std::string speed_text(double x) {
    if (x <= 0) return "as fast as the bus takes them";
    if (x == 1) return "at its own speed";
    char b[32];
    std::snprintf(b, sizeof b, "at %g\xC3\x97 its speed", x);
    return b;
}

std::string frames_text(size_t n) { return std::to_string(n) + (n == 1 ? " frame" : " frames"); }

}  // namespace

struct CanReplay::Ui {
    std::string path, name, bus;
    CanLog log;
    std::shared_ptr<const std::vector<CanFrame>> frames;  // those replayed
    bool fd = false;
    std::unique_ptr<CanPlayer> player;
    CanPlayer::Look at;
    bool loading = false, told = false;  // told: its end was said
    u64 tab = 0;
    bool going() const { return player && !at.over(); }
};

CanReplay::CanReplay(PanelHost& panels, TaskRunner& tasks, Status& status, DeviceAccess& devices, PythonAccess& python, Workspace& workspace, std::function<std::string(const CanFrame&)> say)
    : panels_(panels), tasks_(tasks), status_(status), devices_(devices), python_(python), workspace_(workspace), say_(std::move(say)), ui_(std::make_shared<Ui>()) {
    // (A bus others can be on too is nobody's: watched and replayed onto at once.)
    devices_.devices().holder({
        .name = "can replay",
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                if (!ui_->going() || can_bus_shared(ui_->bus)) return out;
                DeviceClaim c = can_bus_claim(ui_->bus);
                c.what = "replaying " + ui_->name + " onto " + ui_->bus, c.busy = "a CAN log is being replayed onto it";
                out.push_back(std::move(c));
                return out;
            },
        .let_go = {},
        .take_back = {},
    });
}

bool CanReplay::going(const char* what) {
    if (ui_->going()) return true;
    status_.notify(std::string("No CAN replay to ") + what + " (Replay a CAN log\xE2\x80\xA6 begins one)");
    return false;
}

void CanReplay::open(const std::string& path, const std::string& bus) {
    if (!status_.hardware_armed(kWhat)) return;
    if (ui_->going() && !panels_.tab_open(ui_->tab)) ui_->player.reset();  // (its tab was closed as it was paused)
    if (ui_->going()) return status_.notify("A replay of " + ui_->name + " is going on (x in its tab stops it)", 1);
    ui_->loading = true;
    tasks_.job([this, path, bus, w = std::weak_ptr<Ui>(ui_)](std::stop_token) -> std::function<void()> {
        auto log = std::make_shared<CanLog>();
        std::string text;
        const bool read = fs_read(path, &text, 256u << 20);
        if (read) *log = can_log_read(text);
        return [this, path, bus, log, read, w] {
            const std::shared_ptr<Ui> u = w.lock();
            if (!u) return;
            u->loading = false;
            if (!read) return status_.notify("Cannot read " + path, 1);
            if (log->frames.empty()) return status_.notify("No CAN frames in " + path + " (candump's, python-can's or an ASC log's)", 1);
            if (u->going()) return;
            u->path = path, u->name = path.substr(path.rfind('/') + 1);
            u->log = std::move(*log);
            if (u->log.buses.size() < 2) {
                u->frames = std::make_shared<const std::vector<CanFrame>>(std::move(u->log.frames));
                return ask_bus(bus.empty() ? u->log.buses.front() : bus);
            }
            // A log of several buses: all of it onto one, or one of them.
            std::vector<std::string> items{"All of them: " + frames_text(u->log.frames.size())};
            for (const std::string& b : u->log.buses)
                items.push_back((b.empty() ? "(no name)" : b) + ": " + frames_text(static_cast<size_t>(std::ranges::count(u->log.frames, b, &CanFrame::iface))));
            status_.choose("Replay which bus of the log", items, [this, bus](int i) {
                if (i < 0 || static_cast<size_t>(i) > ui_->log.buses.size()) return;
                std::vector<CanFrame> frames = std::move(ui_->log.frames);
                std::string from;
                if (i > 0) {
                    from = ui_->log.buses[static_cast<size_t>(i) - 1];
                    std::erase_if(frames, [&](const CanFrame& f) { return f.iface != from; });
                }
                ui_->frames = std::make_shared<const std::vector<CanFrame>>(std::move(frames));
                ask_bus(bus.empty() ? from : bus);
            });
        };
    });
}

void CanReplay::ask_bus(const std::string& bus) {
    status_.ask("Replay onto (can0, vcan0, slcan:/dev/ttyACM0, pcan:PCAN_USBBUS1)", bus.empty() ? "can0" : bus, [this](const std::string& to) {
        if (to.empty()) return;
        ui_->bus = to;
        ask_speed();
    });
}

void CanReplay::ask_speed() {
    const std::string onto = " onto " + ui_->bus;
    std::vector<std::string> items;
    std::vector<std::pair<double, bool>> means;  // speed, stepped
    if (ui_->log.timed) {
        items.push_back("At its own speed" + onto), means.emplace_back(1, false);
    }
    items.push_back("One frame at a time" + onto), means.emplace_back(1, true);
    if (ui_->log.timed)
        for (const double x : {0.1, 0.5, 2.0, 10.0}) {
            std::string s = speed_text(x);
            s[0] = 'A';
            items.push_back(s + onto), means.emplace_back(x, false);
        }
    items.push_back("As fast as the bus takes them" + onto), means.emplace_back(0, false);
    status_.choose("Send " + frames_text(ui_->frames->size()), items, [this, means](int i) {
        if (i >= 0 && static_cast<size_t>(i) < means.size()) start(means[static_cast<size_t>(i)].first, means[static_cast<size_t>(i)].second);
    });
    if (!ui_->log.timed) status_.find_ask_footer("This log has no times: its frames can be sent one at a time, or all at once");
}

void CanReplay::start(double speed, bool stepped) {
    if (!status_.hardware_armed(kWhat)) return;  // (chosen by a script's keys)
    const std::shared_ptr<const HwGate> gate = status_.hardware_gate_here();
    std::string interface, channel;
    const std::string* const root = workspace_.open_folder();
    if (!root || !can_python(ui_->bus, &interface, &channel)) return play(speed, stepped, gate, {});
    ui_->loading = true;
    python_.python_exe_when(*root, [this, speed, stepped, gate](const std::string& python) {
        ui_->loading = false;
        play(speed, stepped, gate, python);
    });
}

void CanReplay::play(double speed, bool stepped, std::shared_ptr<const HwGate> gate, const std::string& python) {
    Ui& u = *ui_;
    if (u.going() || !u.frames || u.frames->empty()) return;
    if (!can_bus_shared(u.bus))
        if (const std::string who = devices_.devices().in_the_way(can_bus_claim(u.bus), {}); !who.empty()) return status_.notify(u.bus + " is in use: " + who, 1);
    u.fd = std::ranges::any_of(*u.frames, &CanFrame::fd);
    CanPlaySpec spec;
    spec.frames = u.frames;
    spec.open = [bus = u.bus, fd = u.fd, python](const std::function<bool()>& stop, std::string* why) { return can_sink(bus, fd, stop, why, python); };
    spec.speed = speed, spec.paused = stepped;
    spec.gate = std::move(gate);
    spec.notify = [] { post_wake(Wake::kCan); };
    u.told = false;
    u.at = {};
    u.at.speed = speed;
    u.player = std::make_unique<CanPlayer>(std::move(spec));
    running_jobs().begin({.name = "CAN replay of " + u.name + " onto " + u.bus, .kind = "replay", .key = "can replay", .progress = [w = std::weak_ptr<Ui>(ui_)] {
        const std::shared_ptr<Ui> r = w.lock();
        return r && r->frames ? std::to_string(r->at.next) + " of " + frames_text(r->frames->size()) + (r->at.state == CanPlayer::kPaused ? ", paused" : "") : std::string();
    }, .live = [w = std::weak_ptr<Ui>(ui_)] {
        const std::shared_ptr<Ui> r = w.lock();
        return r && r->going();
    }, .stop = [this] { stop(); }});
    fill(true);
}

void CanReplay::pause() {
    if (!going("pause") || !status_.hardware_armed(kWhat)) return;
    ui_->player->pause(ui_->at.state != CanPlayer::kPaused);
}

void CanReplay::step() {
    if (!going("step") || !status_.hardware_armed(kWhat)) return;
    ui_->player->step();
}

void CanReplay::faster(int by) {
    if (!going("speed up") || !status_.hardware_armed(kWhat)) return;
    const double now = ui_->at.speed;
    if (!ui_->log.timed || now <= 0) return status_.notify("This replay keeps no times", 0);
    const double* const at = std::ranges::lower_bound(kSpeeds, now);
    const std::ptrdiff_t i = std::clamp<std::ptrdiff_t>(at - std::begin(kSpeeds) + by, 0, std::ssize(kSpeeds) - 1);
    ui_->at.speed = kSpeeds[i];
    ui_->player->speed(kSpeeds[i]);
    fill();
}

void CanReplay::stop() {
    if (going("stop")) ui_->player->stop();
}

void CanReplay::done() {
    Ui& u = *ui_;
    if (!u.player || !u.player->news()) return;
    u.at = u.player->look();
    if (u.going() && !panels_.tab_open(u.tab)) u.player->stop();  // (closed: nothing goes on being sent that is not seen)
    fill();
    if (!u.at.over() || std::exchange(u.told, true)) return;
    if (u.at.state == CanPlayer::kFailed) status_.notify("The replay onto " + u.bus + " stopped after " + frames_text(u.at.next) + ": " + u.at.why, 1);
    else status_.notify((u.at.state == CanPlayer::kDone ? "Replayed " : "Stopped the replay after ") + frames_text(u.at.next) + " onto " + u.bus);
}

// (What settle waits for: not a replay paused, which goes on only once asked to.)
bool CanReplay::busy() const {
    return ui_->loading || (ui_->player && (ui_->player->news() || ui_->at.state == CanPlayer::kOpening || ui_->at.state == CanPlayer::kPlaying));
}

void CanReplay::fill(bool front) {
    Ui& u = *ui_;
    if (!front && !panels_.tab_open(u.tab)) return;
    const std::vector<CanFrame>& frames = *u.frames;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto put = [&](const std::string& l, u8 st) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += l + "\n";
    };
    static constexpr const char* kStates[] = {"opening the bus", "playing", "paused", "done", "stopped", "failed"};
    char b[160];
    put("CAN replay: " + u.name + " onto " + u.bus + "  \xC2\xB7 " + kStates[u.at.state] + (u.at.state == CanPlayer::kFailed ? ": " + u.at.why : std::string()) +
            (u.log.timed ? ", " + speed_text(u.at.speed) : std::string()),
        3);
    const double end = frames.back().time, here = u.at.next ? frames[u.at.next - 1].time : 0;
    std::snprintf(b, sizeof b, "%zu of %zu frames, %.3f of %.3f s", u.at.next, frames.size(), here, end);
    std::string l = b;
    if (u.at.timed) {
        std::snprintf(b, sizeof b, "  \xC2\xB7 late by %.2f ms on average, %.2f ms at most", u.at.late_mean * 1e3, u.at.late_most * 1e3);
        l += b;
    }
    if (u.log.errors) l += "  \xC2\xB7 " + std::to_string(u.log.errors) + (u.log.errors == 1 ? " error frame" : " error frames") + " left out";
    if (u.log.unread) l += "  \xC2\xB7 " + std::to_string(u.log.unread) + (u.log.unread == 1 ? " line" : " lines") + " not frames";
    put(l, 0);
    if (u.going()) put(std::string(u.at.state == CanPlayer::kPaused ? "p go on" : "p pause") + ", n next frame" + (u.log.timed ? ", + faster, - slower" : "") + ", x stop", 4);
    put("", 0);
    const size_t from = u.at.next > kBehind ? u.at.next - kBehind : 0, to = std::min(frames.size(), u.at.next + kAhead);
    i64 next_line = -1;
    for (size_t i = from; i < to; ++i) {
        const CanFrame& f = frames[i];
        if (i == u.at.next) next_line = static_cast<i64>(off.size());
        std::snprintf(b, sizeof b, "%s %12.6f  %-8s  [%zu]", i == u.at.next ? ">" : " ", f.time, can_id_text(f.id, f.extended).c_str(), f.data.size());
        std::string row = b;
        if (f.remote) row += " asked for";
        for (const char c : f.data) std::snprintf(b, sizeof b, " %02X", static_cast<u8>(c)), row += b;
        if (const std::string said = say_(f); !said.empty()) row += "  " + said;
        put(row, i < u.at.next ? 4 : i == u.at.next ? 3 : 0);
    }
    if (front || !panels_.tab_open(u.tab)) panels_.view_open(&u.tab, "CAN replay");
    panels_.view_fill(u.tab, std::move(text), std::move(off), std::move(style), next_line < 0 ? static_cast<i64>(off.size()) - 1 : next_line, 0);
}

bool CanReplay::key(const SDL_KeyboardEvent& k) {
    // (Space is left to the command menu.)
    if (!ui_->going() || !panels_.tab_in_front(ui_->tab) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) || !panels_.view_keys()) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    void (CanReplay::*act)() = nullptr;
    int by = 0;
    if (k.key == SDLK_P && !shift) act = &CanReplay::pause;
    else if (k.key == SDLK_N && !shift) act = &CanReplay::step;
    else if (k.key == SDLK_X && !shift) act = &CanReplay::stop;
    else if (k.key == SDLK_PLUS || k.key == SDLK_EQUALS || k.key == SDLK_KP_PLUS) by = 1;
    else if ((k.key == SDLK_MINUS && !shift) || k.key == SDLK_KP_MINUS) by = -1;
    else return false;
    panels_.key_taken();
    if (act) (this->*act)();
    else faster(by);
    return true;
}

}  // namespace blit
