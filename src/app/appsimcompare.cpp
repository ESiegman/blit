// The program on a simulator and on its board compared (appsimcompare.hpp).
// "Compare the simulator with the board" runs the program of the run
// configuration on both, stopped at the points .blit/simcompare.json names,
// or at the debugger's breakpoints, and lists where their registers and
// interrupts differ. The probe is borrowed for it (devicedesk.hpp): a debug
// session or a monitor lets go of the board, and has it back after.
//
// The tab: x leaves out the value under the cursor, or puts it back, X at its
// point alone, l lists what is left out, a every difference at each point,
// Enter goes to the point's source, r runs both again, b the simulator alone,
// k keeps the board's record, s stops. Closing the tab stops a run.
#include "appsimcompare.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <stop_token>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "boarddebug.hpp"
#include "boardsvd.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "probeserver.hpp"
#include "remote.hpp"
#include "simcomparerun.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr const char* kTitle = "Simulator and board";
constexpr u8 kPlain = 0, kAccent = 3, kQuiet = 4;  // (PanelHost::view_open's styles)

std::string config_path(const std::string& root) { return root + "/" + kCompareConfig; }

}  // namespace

struct SimCompareFeature::Ui {
    std::string root;
    CompareConfig config;
    bool running = false;
    std::atomic<bool> stop{false};
    std::vector<std::string> said;  // what a run has said so far
    std::string failed;             // why the last one came to nothing
    CompareRan ran;                 // the records looked at (ok: there are)
    CompareResult result;
    CompareView view{.keys = true};
    ChipText text;
};

SimCompareFeature::SimCompareFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, DebugAccess& debug, BoardAccess& board)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), devices_(devices), debug_(debug), board_(board) {}

SimCompareFeature::~SimCompareFeature() {
    if (ui_) ui_->stop = true;
}

std::string SimCompareFeature::local_root() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open the project's folder first", 1), std::string();
    if (is_remote(*root)) return status_.notify("The simulator and the board are compared on this machine: the project is on another", 1), std::string();
    return *root;
}

// (false: it is there, and says something it cannot; said)
bool SimCompareFeature::read(const std::string& root, CompareConfig* out) {
    std::string text, why;
    if (!fs_read(config_path(root), &text, 1u << 20) || compare_config_read(text, out, &why)) return true;
    status_.notify_act(std::string(kCompareConfig) + ": " + why, 1, "Edit", [this] { edit(); });
    return false;
}

// The run configuration's board and program, the debugger's breakpoints, the chip's own SVD.
void SimCompareFeature::ask_of(const std::string& root, const CompareConfig& c, CompareAsk* out) {
    out->root = root, out->config = c;
    out->points = debug_.breakpoints_on();
    const auto take = [&](const BuildTask& t) { out->board = t.board, out->elf = t.elf(root); };
    if (!c.board_name.empty()) {
        for (const BuildTask& t : build_.build_tasks())
            if (t.name == c.board_name) take(t);
    } else if (const BuildTask* const t = build_.board_config()) {
        take(*t);
    } else if (const BuildTask* const r = build_.run_config()) {
        out->elf = r->program;
    }
    if (c.svd.empty() && out->board.svd.empty()) out->svd = pack_svd(out->board.chip);
}

// ---------------------------------------------------------------- a run

void SimCompareFeature::run(bool board_kept) {
    const std::string root = local_root();
    CompareConfig c;
    if (root.empty() || !read(root, &c)) return;
    if (ui_ && ui_->running) return status_.notify("The two are being compared: s in their tab stops it", 1);
    if (board_kept) {
        c.board = compare_record_path(root, true);
        if (fs_kind(c.board) != 1) return status_.notify("The board has not been looked at yet: \"Compare the simulator with the board\" keeps what it had", 1);
    }
    // (A gdb server that runs already may well be a board's.)
    if ((compare_uses_probe(c) || c.board.starts_with("gdb:") || c.simulator.starts_with("gdb:")) && !status_.hardware_armed("run the program on the board")) return;
    build_.when_built([this, root, c] {
        CompareAsk ask;
        ask_of(root, c, &ask);
        if (c.points.empty() && ask.points.empty()) return status_.notify_act("Where are the two to be compared? Set a breakpoint, or name points in " + std::string(kCompareConfig), 1, "Name points", [this] { edit(); });
        if (!compare_uses_probe(c)) return start(ask, 0);
        if (!ask.board.set) return status_.notify_act("No run configuration with a board: its probe is what the board is reached by. A board can be named another way in " + std::string(kCompareConfig), 1, "Edit", [this] { edit(); });
        ++working_;
        devices_.devices().borrow(board_claim(ask.board, root, "comparing it with a simulator"), [this, ask](u64 loan, const std::string& why) {
            --working_;
            if (!loan) return status_.notify("The board was not compared: " + why, 1);
            start(ask, loan);
        });
    });
}

void SimCompareFeature::start(const CompareAsk& ask, u64 loan) {
    const auto u = std::make_shared<Ui>();
    if (ui_) u->view = ui_->view;
    u->root = ask.root, u->config = ask.config, u->running = true;
    ui_ = u;
    panels_.view_open(&tab_, kTitle);
    fill(true);
    ++working_;
    tasks_.job([this, u, ask, loan, main = tasks_.main_queue().handle()](std::stop_token stop) -> std::function<void()> {
        const std::stop_callback ends(stop, [&] { u->stop = true; });
        auto ran = std::make_shared<CompareRan>(compare_run(ask, &u->stop, [&](const std::string& s) {
            main.post([this, w = std::weak_ptr<Ui>(u), s] {
                const std::shared_ptr<Ui> x = w.lock();
                if (!x || x != ui_ || !x->running) return;
                x->said.push_back(s);
                fill(false);
            });
        }));
        return [this, u, ask, loan, ran] {
            --working_;
            // (Reset and run on: what had the board finds it as after a flash of the same program.)
            if (loan) devices_.devices().give_back(loan, ask.config.reset == "-" ? DeviceLeft(DeviceAfter::kAsWas) : DeviceLeft(DeviceAfter::kNewProgram, ask.config.program.empty() ? ask.elf : ask.config.program));
            if (u == ui_) done(std::move(*ran));
        };
    });
}

void SimCompareFeature::done(CompareRan ran) {
    Ui& u = *ui_;
    u.running = false;
    // (What it is compared by may have been changed while it ran.)
    if (CompareConfig now; read(u.root, &now)) u.config.leave_out = std::move(now.leave_out);
    if (!ran.ok) {
        u.failed = ran.why;
        if (ran.other_program && u.config.board_name.empty() && u.config.program.empty())
            status_.notify_act(ran.why, 1, "Flash and compare", [this] {
                board_.flash_board([this](bool ok) {
                    if (ok) run(false);
                });
            });
        else if (!u.stop) status_.notify("The simulator and the board were not compared: " + ran.why, 1);
        return fill(false);
    }
    u.ran = std::move(ran);
    look();
    fill(true);
}

void SimCompareFeature::look() { ui_->result = compare_records(ui_->ran.a, ui_->ran.b, ui_->config.leave_out, ui_->ran.svd.get()); }

void SimCompareFeature::sync() {
    if (ui_ && tab_ && !panels_.tab_open(tab_)) ui_->stop = true, ui_.reset(), tab_ = 0;
}
bool SimCompareFeature::busy() const { return working_ > 0; }
std::string SimCompareFeature::dump() const { return ui_ ? ui_->text.text : "nothing is compared"; }

// ---------------------------------------------------------------- the tab

void SimCompareFeature::show() {
    if (ui_ && panels_.tab_open(tab_)) return (void)panels_.view_open(&tab_, kTitle);
    const std::string root = local_root();
    CompareConfig c;
    if (root.empty() || !read(root, &c)) return;
    build_.when_built([this, root, c] {
        auto ask = std::make_shared<CompareAsk>();
        ask_of(root, c, ask.get());
        ++working_;
        tasks_.job([this, ask](std::stop_token) -> std::function<void()> {
            auto ran = std::make_shared<CompareRan>(compare_kept(*ask));
            return [this, ask, ran] {
                --working_;
                if (ui_ && ui_->running) return;
                if (!ran->ok) return status_.notify(ran->why, 1);
                ui_ = std::make_shared<Ui>();
                ui_->root = ask->root, ui_->config = ask->config;
                panels_.view_open(&tab_, kTitle);
                done(std::move(*ran));
            };
        });
    });
}

void SimCompareFeature::edit() {
    const std::string root = local_root();
    if (root.empty()) return;
    const std::string at = config_path(root);
    std::string why;
    if (fs_kind(at) == 0 && (!fs_mkdirs(parent_of(at), &why) || !fs_write(at, compare_config_text({}), &why))) return status_.notify(std::string(kCompareConfig) + ": " + why, 1);
    docs_.open_file(at);
}

void SimCompareFeature::saved(const std::string& path) {
    if (!ui_ || path != config_path(ui_->root)) return;
    CompareConfig now;
    if (!read(ui_->root, &now)) return;
    ui_->config.leave_out = std::move(now.leave_out);
    if (ui_->ran.ok) look(), fill(false);
}

void SimCompareFeature::fill(bool from_top) {
    if (!ui_ || !panels_.tab_open(tab_)) return;
    Ui& u = *ui_;
    ChipText t;
    if (u.running || !u.ran.ok) {
        const auto line = [&](const std::string& s, u8 style) { t.put(s, style), t.end({-1, 0}); };
        line(u.running ? "The program runs on both\xE2\x80\xA6" : "Not compared: " + u.failed, kAccent);
        for (const std::string& s : u.said) line(s, kPlain);
        line("", kPlain);
        line(u.running ? "s stops it" : "r runs both again", kQuiet);
    } else {
        compare_text(&t, u.result, u.view);
    }
    u.text = t;
    panels_.view_fill(tab_, std::move(t.text), std::move(t.off), std::move(t.style), from_top ? 0 : -1, 0);
    debug_.view_faults(tab_);  // (what differs in the colour of an error)
}

// The value under the cursor left out of the comparison, or put back.
void SimCompareFeature::leave_out(bool at_point) {
    Ui& u = *ui_;
    const i64 line = panels_.tab_cursor_line(tab_);
    const auto [p, r] = line >= 0 && static_cast<size_t>(line) < u.text.rows.size() ? u.text.rows[static_cast<size_t>(line)] : std::pair<i64, i64>{-1, 0};
    CompareConfig c;  // (the file as it is now: what else it says stays)
    std::string name, said, why;
    if (p == -2 && static_cast<size_t>(r) < u.result.silent.size()) name = u.result.silent[static_cast<size_t>(r)].peripheral + ".*";
    else if (p < 0 || r < 0 || static_cast<size_t>(p) >= u.result.at.size() || static_cast<size_t>(r) >= u.result.at[static_cast<size_t>(p)].rows.size()) return status_.notify("Put the cursor on a value that differs first");
    if (!read(u.root, &c)) return;
    if (p >= 0) {
        const CompareAt& at = u.result.at[static_cast<size_t>(p)];
        const CompareRow& w = at.rows[static_cast<size_t>(r)];
        name = w.a.full();
        if (!w.differ) {
            const std::vector<std::string> was = c.leave_out;
            if (!compare_put_back(&c.leave_out, w.a, at.point, u.ran.svd.get())) return;
            for (const std::string& s : was)
                if (std::ranges::find(c.leave_out, s) == c.leave_out.end()) said += (said.empty() ? "" : ", ") + s;
            said = "Compared again: " + said;
        } else if (at_point) {
            name += " at " + at.point;
        }
    }
    if (said.empty()) c.leave_out.push_back(name), said = "Left out from now on: " + name;
    const std::string to = config_path(u.root);
    if (!fs_mkdirs(parent_of(to), &why) || !fs_write(to, compare_config_text(c), &why)) return status_.notify(std::string(kCompareConfig) + ": " + why, 1);
    u.config.leave_out = c.leave_out;
    look();
    fill(false);
    status_.notify(said);
}

// What the board had kept where it stays, to be compared with later.
void SimCompareFeature::keep() {
    const std::string root = ui_->root;
    if (!ui_->ran.ok) return;
    status_.ask("Keep the board's record as (from the project's folder)", "recordings/board.record", [this, root, text = compare_record_text(ui_->ran.b)](const std::string& typed) -> std::string {
        std::string to(str_trim(typed)), why;
        if (to.empty()) return {};
        if (!to.ends_with(".record")) to += ".record";
        const std::string at = to[0] == '/' ? to : root + "/" + to;
        if (fs_kind(at) != 0 && !status_.confirm(to + " is there already", "Replace")) return {};
        if (!fs_mkdirs(parent_of(at), &why) || !fs_write(at, text, &why)) return "The record was not kept: " + why;
        status_.notify("Kept as " + to + ". With \"board\": \"" + to + "\" in " + kCompareConfig + " the simulator is compared with it, and no board is needed");
        return {};
    });
}

bool SimCompareFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !panels_.tab_in_front(tab_) || !panels_.view_keys() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    Ui& u = *ui_;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0, there = u.ran.ok && !u.running;
    if (shift && k.key != SDLK_X) return false;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            const i64 line = panels_.tab_cursor_line(tab_);
            const i64 p = there && line >= 0 && static_cast<size_t>(line) < u.text.rows.size() ? u.text.rows[static_cast<size_t>(line)].first : -1;
            if (p < 0 || static_cast<size_t>(p) >= u.result.at.size()) return false;
            const std::string& at = u.result.at[static_cast<size_t>(p)].place;
            const size_t colon = at.rfind(':');
            if (colon == std::string::npos) return false;
            panels_.key_taken();
            const u64 to = std::strtoull(at.c_str() + colon + 1, nullptr, 10);
            docs_.open_at(at[0] == '/' ? at.substr(0, colon) : u.root + "/" + at.substr(0, colon), to ? to - 1 : 0, 0);
            return true;
        }
        case SDLK_X:
            if (!there) return false;
            return panels_.key_taken(), leave_out(shift), true;
        case SDLK_L:
        case SDLK_A: {
            if (!there) return false;
            panels_.key_taken();
            bool& on = k.key == SDLK_L ? u.view.left : u.view.whole;
            on = !on;
            fill(false);
            return true;
        }
        case SDLK_R: return panels_.key_taken(), run(false), true;
        case SDLK_B: return panels_.key_taken(), run(true), true;
        case SDLK_K:
            if (!there) return false;
            return panels_.key_taken(), keep(), true;
        case SDLK_S:
            if (!u.running) return false;
            return panels_.key_taken(), u.stop = true, true;
        default: return false;
    }
}

}  // namespace blit
