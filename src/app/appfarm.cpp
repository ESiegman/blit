// The Board farm tab: farm.hpp's boards, farm by farm, and what the keys do
// to the one the cursor is on. What says one line (a reservation, the
// power) runs unseen and is said; what is typed in or watched (a console,
// a wait in line, firmware written) has a terminal tab.
#include "appfarm.hpp"

#include <algorithm>
#include <ctime>
#include <optional>

#include "config.hpp"
#include "devicedesk.hpp"
#include "farm.hpp"
#include "missing.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kAgainNs = 20'000'000'000;  // (the farms asked again, while the tab is on show)

// The last line a program said: Python's say what went wrong there.
std::string last_words(const std::string& out, const std::string& err) {
    for (const std::string* s : {&err, &out}) {
        const std::string_view t = str_trim(*s);
        if (!t.empty()) return std::string(str_trim(t.substr(t.rfind('\n') + 1)));
    }
    return {};
}

DeviceClaim claim_of(const FarmKind& kind, const FarmBoard& b, std::string what) {
    DeviceClaim c;
    c.device.address = std::string(kind.id) + ":" + b.name;
    c.what = std::move(what);
    return c;
}

}  // namespace

struct FarmFeature::FarmUi {
    u64 tab = 0;
    std::vector<FarmSeen> farms;
    std::vector<FarmPage::Row> rows;
    std::string text;
    size_t looking = 0, doing = 0;  // (farms being asked; things being done)
    bool by_hand = false, again = false;
    std::vector<std::function<void()>> then;
    u64 due_ns = 0;
    i64 placed = -1;    // the line the cursor was put on last
    bool fresh = true;  // a farm has yet to answer for the first time
};

FarmFeature::FarmFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, InputAccess& input, DeviceAccess& devices)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), input_(input), devices_(devices), ui_(std::make_shared<FarmUi>()) {}
FarmFeature::~FarmFeature() = default;

FarmSettings FarmFeature::settings() const { return {workspace_.config().farm_coordinator, workspace_.config().farm_lease_minutes}; }

// Where the farm's program runs: the project's folder here, whose environment
// may say which farm (LG_COORDINATOR in its .env).
std::string FarmFeature::dir() const {
    const std::string root = workspace_.build_root();
    return root.empty() || is_remote(root) ? std::string() : root;
}

void FarmFeature::open() {
    input_.keys_to_main(false);
    panels_.view_open(&ui_->tab, "Board farm");
    look(true);
    fill();
}

bool FarmFeature::busy() const { return (ui_->looking && ui_->by_hand) || ui_->doing; }
std::string FarmFeature::dump() const {
    std::string out = ui_->tab ? panels_.tab_text(ui_->tab) : std::string();
    std::ranges::replace(out, '\n', '|');
    return out;
}

void FarmFeature::look(bool by_hand, std::function<void()> then) {
    FarmUi& u = *ui_;
    u.by_hand |= by_hand;
    if (then) u.then.push_back(std::move(then));
    if (u.looking) {  // (what changed since it was asked: asked once more)
        u.again |= by_hand;
        return;
    }
    if (u.farms.empty())
        for (const FarmKind& k : farm_kinds()) u.farms.push_back({&k, true, false, false, {}, {}});
    const std::string env = dir().empty() ? std::string() : project_env_exports(project_env(dir(), 0).vars);
    u.looking = u.farms.size();
    for (size_t i = 0; i < u.farms.size(); ++i) {
        const FarmKind& kind = *u.farms[i].kind;
        u.farms[i].looking = true;
        const std::string script = env + "command -v " + kind.program + " >/dev/null 2>&1 || exit 127; " + kind.list(settings());
        tasks_.host_run({}, {"/bin/sh", "-c", script}, dir(), [this, i, ui = ui_](int code, const std::string& out, const std::string& err) {
            FarmSeen& f = ui->farms[i];
            f.looking = false, f.heard = true, f.there = code != 127;
            f.boards.clear(), f.why.clear();
            if (f.there && !f.kind->read(out, &f.boards, &f.why)) {
                if (const std::string said = last_words({}, err); !said.empty()) f.why = said;
            }
            if (--ui->looking) return fill();
            ui->due_ns = now_ns() + kAgainNs;
            fill();
            if (std::exchange(ui->again, false)) return look(true);
            // (Opened, and no farm's client is here: each offered.)
            if (ui->by_hand && std::ranges::none_of(ui->farms, &FarmSeen::there))
                for (const FarmSeen& seen : ui->farms) missing_note(seen.kind->program, {});
            ui->by_hand = false;
            for (const auto& t : std::exchange(ui->then, {})) t();
        });
    }
}

void FarmFeature::fill() {
    FarmUi& u = *ui_;
    if (!u.tab || !panels_.tab_open(u.tab)) return;
    // (The cursor stays on its board as others come and go above it.)
    const i64 at = panels_.tab_cursor_line(u.tab);
    std::string on;
    if (at >= 0 && static_cast<size_t>(at) < u.rows.size() && u.rows[static_cast<size_t>(at)].board >= 0) on = panels_.tab_cursor_text(u.tab);
    on = on.substr(0, on.find("  ", 2));
    // (But on the first, as long as nobody moved it and a farm has yet to answer for the first time.)
    if (u.fresh && at == u.placed) on.clear();
    u.fresh = std::ranges::any_of(u.farms, [](const FarmSeen& f) { return !f.heard; });
    FarmPage p = farm_page(u.farms, std::time(nullptr));
    i64 line = -1;
    for (size_t i = 0; i < p.rows.size() && (line < 0 || !on.empty()); ++i) {
        if (p.rows[i].board < 0) continue;
        if (line < 0) line = static_cast<i64>(i);  // (else the first)
        size_t b = 0;
        for (size_t k = 0; k < i; ++k) b = p.text.find('\n', b) + 1;
        if (!on.empty() && p.text.compare(b, on.size() + 2, on + "  ") == 0) {
            line = static_cast<i64>(i);
            break;
        }
    }
    u.rows = std::move(p.rows);
    if (p.text == u.text && !panels_.tab_text(u.tab).empty()) return;
    u.text = p.text, u.placed = line;
    panels_.view_fill(u.tab, std::move(p.text), std::move(p.off), std::move(p.style), line, 0);
    status_.redraw();
}

int FarmFeature::wait_ms() const {
    if (!ui_->tab || ui_->looking || !panels_.on_show(ui_->tab)) return -1;
    const u64 now = now_ns();
    return ui_->due_ns <= now ? 0 : static_cast<int>((ui_->due_ns - now) / 1'000'000 + 1);
}

void FarmFeature::tick() {
    if (ui_->tab && !ui_->looking && now_ns() >= ui_->due_ns && panels_.on_show(ui_->tab)) look(false);
}

// ---------------------------------------------------------------- keys

bool FarmFeature::row(const FarmKind** kind, FarmBoard* b) const {
    const i64 at = panels_.tab_cursor_line(ui_->tab);
    if (at < 0 || static_cast<size_t>(at) >= ui_->rows.size()) return false;
    const FarmPage::Row r = ui_->rows[static_cast<size_t>(at)];
    if (r.board < 0) return false;
    const FarmSeen& f = ui_->farms[static_cast<size_t>(r.farm)];
    if (static_cast<size_t>(r.board) >= f.boards.size()) return false;
    *kind = f.kind, *b = f.boards[static_cast<size_t>(r.board)];
    return true;
}

bool FarmFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_->tab || !panels_.tab_in_front(ui_->tab) || !panels_.view_keys()) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) return false;
    const FarmKind* kind = nullptr;
    FarmBoard b;
    const bool on = row(&kind, &b);
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (on) act();
            break;
        case SDLK_R:
            look(true);
            fill();
            break;
        case SDLK_S:
            if (on) ask(*kind, b, b.hold == FarmBoard::kMine ? FarmDo::kRelease : b.hold == FarmBoard::kFree ? FarmDo::kReserve : b.queued.empty() ? FarmDo::kWait : FarmDo::kUnwait);
            break;
        case SDLK_C:
            if (on) ask(*kind, b, FarmDo::kConsole);
            break;
        case SDLK_P:
            if (on) ask(*kind, b, FarmDo::kPowerCycle);
            break;
        default: return false;
    }
    panels_.key_taken();
    return true;
}

void FarmFeature::act() {
    const FarmKind* kind = nullptr;
    FarmBoard b;
    if (!row(&kind, &b)) return;
    const std::vector<FarmDo> does = farm_does(*kind, b, settings());
    std::vector<std::string> items;
    for (const FarmDo d : does) items.emplace_back(farm_do_title(d));
    std::string prompt = b.name;
    for (size_t i = 0; i < b.parts.size(); ++i) prompt += (i ? ", " : ": ") + b.parts[i];
    status_.choose(prompt, std::move(items), [this, kind, b, does](int i) {
        if (i >= 0 && static_cast<size_t>(i) < does.size()) ask(*kind, b, does[static_cast<size_t>(i)]);
    });
}

void FarmFeature::act_on_mine(bool console) {
    const FarmDo what = console ? FarmDo::kConsole : FarmDo::kPowerCycle;
    // (Asked now: once the farm has answered, nothing says that a script began it.)
    if (!console && !status_.hardware_armed("switch the power of your farm board")) return;
    look(true, [this, what] {
        struct Mine {
            const FarmKind* kind;
            FarmBoard b;
        };
        std::vector<Mine> mine;
        std::vector<std::string> names;
        for (const FarmSeen& f : ui_->farms)
            for (const FarmBoard& b : f.boards)
                if (b.hold == FarmBoard::kMine) mine.push_back({f.kind, b}), names.push_back(b.name);
        if (mine.empty()) return status_.notify("You have no board of a farm reserved: \"Show the board farm\" lists them", 1);
        if (mine.size() == 1) return ask(*mine[0].kind, mine[0].b, what);
        status_.choose(farm_do_title(what), std::move(names), [this, mine, what](int i) {
            if (i >= 0 && static_cast<size_t>(i) < mine.size()) ask(*mine[static_cast<size_t>(i)].kind, mine[static_cast<size_t>(i)].b, what);
        });
    });
}

// One thing done to a board, if it is one that can be as it is.
void FarmFeature::ask(const FarmKind& kind, const FarmBoard& b, FarmDo what) {
    const std::vector<FarmDo> does = farm_does(kind, b, settings());
    if (std::ranges::find(does, what) == does.end()) {
        if (b.hold == FarmBoard::kOther) return status_.notify(b.who + " has " + b.name + ": s waits in line for it", 1);
        if (b.hold == FarmBoard::kKept) return status_.notify(b.name + " is kept for " + b.who + ": s waits in line for it", 1);
        return status_.notify(b.name + " is not reserved: s reserves it", 1);
    }
    if (farm_do_writes(what) && !status_.hardware_armed(what == FarmDo::kWrite ? "write firmware to " + b.name : "switch the power of " + b.name)) return;
    if (what == FarmDo::kWrite) return write(kind, b);
    const DeviceClaim claim = claim_of(kind, b, farm_do_title(what));
    if (farm_do_writes(what) || what == FarmDo::kRelease)  // (not while firmware is written to it)
        if (const std::string by = devices_.devices().in_the_way(claim); !by.empty()) return status_.notify(b.name + " is in use: " + by, 1);
    const std::string env = dir().empty() ? std::string() : project_env_exports(project_env(dir(), 0).vars);
    const std::string cmd = kind.command(b, what, settings(), {}, {});
    if (farm_do_terminal(what)) {
        const std::string title = b.name + (what == FarmDo::kConsole ? " console" : what == FarmDo::kShell ? " shell" : " (waiting in line)");
        return tasks_.run_command(dir(), cmd, title, [this, what, name = b.name](int st) {
            if (what != FarmDo::kWait) return;
            if (st == 0) status_.notify(name + " is yours");
            look(true);
        });
    }
    ++ui_->doing;
    tasks_.host_run({}, {"/bin/sh", "-c", env + cmd}, dir(), [this, what, name = b.name, minutes = settings().minutes, ui = ui_](int code, const std::string& out, const std::string& err) {
        --ui->doing;
        if (code != 0) {
            const std::string said = last_words(out, err);
            status_.notify(name + ": " + (said.empty() ? "it could not be done (exit " + std::to_string(code) + ")" : said), 2);
        } else {
            status_.notify(what == FarmDo::kReserve      ? name + " is yours"
                           : what == FarmDo::kRelease    ? name + " is released"
                           : what == FarmDo::kUnwait     ? "You are no longer in line for " + name
                           : what == FarmDo::kPowerOn    ? name + "'s power is on"
                           : what == FarmDo::kPowerOff   ? name + "'s power is off"
                                                         : name + "'s power was off and is on again");
        }
        look(true);
    });
}

// ---------------------------------------------------------------- firmware

void FarmFeature::write(const FarmKind& kind, const FarmBoard& b) {
    if (!kind.parts) return write_file(kind, b, {});
    ++ui_->doing;
    const std::string env = dir().empty() ? std::string() : project_env_exports(project_env(dir(), 0).vars);
    tasks_.host_run({}, {"/bin/sh", "-c", env + kind.parts(b, settings())}, dir(), [this, &kind, b, ui = ui_](int code, const std::string& out, const std::string& err) {
        --ui->doing;
        const std::vector<std::string> parts = kind.parts_read(out);
        if (code != 0) return status_.notify(b.name + ": " + last_words(out, err), 2);
        if (parts.empty()) return status_.notify(b.name + " has nothing that writes firmware", 1);
        if (parts.size() == 1) return write_file(kind, b, parts[0]);
        status_.choose("Write it with", parts, [this, &kind, b, parts](int i) {
            if (i >= 0 && static_cast<size_t>(i) < parts.size()) write_file(kind, b, parts[static_cast<size_t>(i)]);
        });
    });
}

void FarmFeature::write_file(const FarmKind& kind, const FarmBoard& b, const std::string& part) {
    status_.ask_file("Firmware for " + b.name, dir() + "/", [this, &kind, b, part](const std::string& file) -> std::string {
        if (file.empty() || !status_.hardware_armed("write firmware to " + b.name)) return {};
        if (is_remote(file)) return "The firmware must be a file on this machine";
        device_run(devices_, tasks_, status_, claim_of(kind, b, "writing " + file.substr(file.rfind('/') + 1)), dir(), kind.command(b, FarmDo::kWrite, settings(), part, file), "Write " + b.name, DeviceAfter::kNewProgram);
        return {};
    });
}

}  // namespace blit
