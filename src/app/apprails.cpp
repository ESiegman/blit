// The supply rails' tab (apprails.hpp). One thread speaks to every supply of
// the table, in the order asked, so that a step on one comes after the step
// on another before it; the log's readings and the table's waits go on in
// between. "All off" goes before whatever else is waiting, and ends the
// table's run.
//
// Each supply is taken from the desk (devicedesk.hpp) while the tab is open:
// an instrument's tab on it is closed for that long, and connected again
// after.
#include "apprails.hpp"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "devicelist.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "instrument.hpp"
#include "mainqueue.hpp"
#include "scpi.hpp"
#include "supplyrails.hpp"
#include "threadstart.hpp"
#include "trust.hpp"

namespace blit {

namespace {

std::string pad(std::string s, size_t n) {
    size_t shown = 0;
    for (const char c : s) shown += (static_cast<u8>(c) & 0xC0) != 0x80;
    if (shown < n) s.append(n - shown, ' ');
    return s;
}
std::string value(const std::optional<double>& v, const char* unit, int digits) {
    if (!v) return "\xE2\x80\x93";
    char b[48];
    std::snprintf(b, sizeof b, "%.*f %s", digits, *v, unit);
    return b;
}
std::string file_of(const std::string& root) { return root + "/.blit/rails.csv"; }

}  // namespace

struct RailsFeature::Op {
    enum Kind : u8 { kLook, kSet, kOn, kOff, kAllOff, kRun, kClose } kind = kLook;
    size_t rail = 0;  // (kClose: the supply)
    std::optional<double> volts = {}, amps = {};
    std::shared_ptr<const HwGate> gate = {};
};

struct RailsFeature::Ui {
    struct Supplier {
        std::string address;
        ScpiAddress at;
        std::atomic<bool> ours{false};  // (had from the desk by the main thread, let go of by the other)
        std::string why;    // it is not to be had
        std::string model;
        std::vector<std::function<void(std::string)>> gone;
        // (the thread's)
        std::unique_ptr<Supply> supply;
    };
    RailsFeature* feature = nullptr;
    std::string root;
    std::shared_ptr<const HwGate> gate;  // of whoever opened it
    bool trusted = false;
    MainQueue::Handle main;
    // Set by the thread before it posts `loaded`, the same from then on:
    RailTable table;
    std::vector<size_t> supply_of;  // each rail's
    std::vector<InstrumentDesc> known;
    std::string csv;  // the table as it was read
    std::string bad;  // what is wrong with it
    // The main thread's:
    std::vector<std::shared_ptr<Supplier>> suppliers;
    std::vector<RailNow> now;
    std::vector<std::string> whys;
    std::vector<int> rail_of_line;
    bool ready = false;
    size_t taking = 0;                       // supplies asked of the desk, not answered yet
    std::shared_ptr<const HwGate> then_off;  // every rail to be turned off once they have been
    std::string log_path, log_said;
    u64 logged = 0;
    std::string said;  // the last thing that happened
    // Between the two:
    mutable std::mutex mu;
    std::condition_variable cv;
    std::deque<Op> ops;
    bool working = false, running = false, posted = false;
    bool cancel = false;  // the table's run to end
    size_t step = 0;
    double log_every = 0;  // seconds (0: not logging)
    u64 log_began = 0;
    std::shared_ptr<const HwGate> log_gate;
    struct News {
        std::vector<std::pair<size_t, RailNow>> now;
        std::vector<std::pair<size_t, std::string>> whys;
        std::vector<std::pair<std::string, int>> said;
        std::vector<size_t> closed;
        std::vector<std::pair<size_t, std::string>> models;
        std::string log;
        u64 logged = 0;
    } fresh;
    std::atomic<bool> quit{false};
    std::thread th;
};

RailsFeature::RailsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DeviceAccess& devices, PythonAccess& python)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), devices_(devices), python_(python) {
    devices_.devices().holder({
        .name = "rails",
        .claims =
            [this] {
                if (ui_ && !panels_.tab_open(tab_)) end();
                std::vector<DeviceClaim> out;
                if (!ui_) return out;
                bool running;
                {
                    std::lock_guard l(ui_->mu);
                    running = ui_->running;
                }
                for (size_t i = 0; i < ui_->suppliers.size(); ++i) {
                    const Ui::Supplier& s = *ui_->suppliers[i];
                    if (!s.ours) continue;
                    DeviceClaim& c = out.emplace_back();
                    c.device = scpi_device(s.at);
                    c.part = s.at.kind == ScpiAddress::kSerial ? DevicePart::kPort : DevicePart::kWhole;
                    c.key = i + 1;
                    c.what = ui_->log_path.empty() ? "the supply rails" : "logging the supply rails";
                    if (running) c.busy = "their table is being run";
                    else if (!ui_->log_path.empty()) c.busy = "they are being logged";
                }
                return out;
            },
        .let_go =
            [this](const DeviceClaim& c, std::function<void(std::string)> gone) {
                if (!ui_ || c.key == 0 || c.key > ui_->suppliers.size()) return gone({});
                log_stop();
                {
                    std::lock_guard l(ui_->mu);
                    ui_->cancel = true;
                }
                ui_->suppliers[c.key - 1]->gone.push_back(std::move(gone));
                push({.kind = Op::kClose, .rail = c.key - 1});
            },
        .take_back =
            [this](const DeviceClaim& c, const DeviceLeft&) {
                if (ui_ && c.key && c.key <= ui_->suppliers.size()) take(c.key - 1);
            },
    });
}

RailsFeature::~RailsFeature() { end(); }

// Its links closed, its thread over (which waits for no answer once told).
void RailsFeature::end() {
    if (!ui_) return;
    const std::shared_ptr<Ui> u = std::exchange(ui_, nullptr);
    {
        std::lock_guard l(u->mu);
        u->quit = true;
    }
    u->cv.notify_all();
    if (u->th.joinable()) u->th.join();
    for (const auto& s : u->suppliers)
        for (const auto& gone : s->gone) gone({});
}

bool RailsFeature::busy() const {
    if (!ui_) return false;
    if (ui_->taking) return true;  // (whoever has a supply is letting go of it)
    std::lock_guard l(ui_->mu);
    return !ui_->ready || !ui_->ops.empty() || ui_->working || ui_->running || ui_->posted;
}

u64 RailsFeature::readings() const { return ui_ ? ui_->logged : 0; }

// The tab opened, or read again: the table and the descriptions read, then
// each supply taken and asked how it is. False: there is no table.
bool RailsFeature::open(const std::string& what) {
    if (!status_.hardware_armed(what)) return false;
    const std::string root = workspace_.work_root();
    if (root.empty()) return status_.notify("Open the project's folder first: its supply rails are in .blit/rails.csv", 1), false;
    if (ui_ && ui_->root == root && panels_.tab_open(tab_)) {
        bool same;
        {
            std::lock_guard l(ui_->mu);
            same = ui_->running || !ui_->log_path.empty();  // (not taken from under them)
        }
        if (same) return panels_.view_open(&tab_, "Supply rails"), fill(), true;
    }
    end();
    auto u = std::make_shared<Ui>();
    ui_ = u;
    u->feature = this;
    u->root = root;
    u->gate = status_.hardware_gate_here();
    u->trusted = !folder_held_back(root);
    u->main = tasks_.main_queue().handle();
    u->said = "Reading .blit/rails.csv\xE2\x80\xA6";
    panels_.view_open(&tab_, "Supply rails");
    fill();
    u->th = thread_start([this, u] {
        std::string no;
        std::string& csv = u->csv;
        const std::string path = file_of(u->root);
        if (!fs_read(path, &csv)) u->bad = "none";
        else if (!rails_read(csv, &u->table, &no)) u->bad = no;
        u->known = instruments_of(u->trusted ? u->root : std::string(), &no);
        for (const Rail& r : u->table.rails) {
            size_t i = 0;
            while (i < u->suppliers.size() && u->suppliers[i]->address != r.address) ++i;
            if (i == u->suppliers.size()) {
                auto s = std::make_shared<Ui::Supplier>();
                s->address = r.address;
                std::string wrong;
                s->at = scpi_address(r.address, &wrong);
                if (s->at.kind == ScpiAddress::kNone && u->bad.empty()) u->bad = r.name + "'s instrument: " + wrong;
                u->suppliers.push_back(std::move(s));
            }
            u->supply_of.push_back(i);
        }
        if (u->bad.empty() && !no.empty()) {
            std::lock_guard l(u->mu);
            u->fresh.said.emplace_back("An instrument's description is not used: " + no, 1);
        }
        u->main.post([this, w = std::weak_ptr<Ui>(u)] {
            if (const auto x = w.lock(); x && x == ui_) loaded();
        });
        if (u->bad.empty()) work(u);
    });
    return true;
}

void RailsFeature::loaded() {
    Ui& u = *ui_;
    u.ready = true;
    if (!u.bad.empty()) {
        if (u.bad == "none") {
            u.said = "The project has no .blit/rails.csv";
            status_.notify_act("The project has no .blit/rails.csv, the table its supply rails are in", 0, "Make it", [this, root = u.root, made = for_.empty() ? std::string(kRailsExample) : rails_example(for_)] {
                std::string no;
                if (fs_kind(file_of(root)) != 1 && (!fs_mkdirs(root + "/.blit", &no) || !fs_write(file_of(root), made, &no))) return status_.notify("Cannot write .blit/rails.csv: " + no, 1);
                docs_.open_at(file_of(root), 0, 0);
            });
            for_.clear();
        } else {
            u.said = ".blit/rails.csv: " + u.bad;
            status_.notify(u.said, 1);
            offer();
        }
        return fill();
    }
    u.said.clear();
    u.now.resize(u.table.rails.size());
    u.whys.resize(u.table.rails.size());
    u.taking = u.suppliers.size();
    if (std::ranges::none_of(u.suppliers, [](const auto& s) { return s->at.kind == ScpiAddress::kVisa; })) {
        for (size_t i = 0; i < u.suppliers.size(); ++i) take(i);
    } else {  // (PyVISA is the project's Python's, where that one has it)
        python_.python_exe_when(u.root, [this, w = std::weak_ptr<Ui>(ui_)](const std::string& python) {
            const auto x = w.lock();
            if (!x || x != ui_) return;
            for (const auto& s : x->suppliers) s->at.python = python;
            for (size_t i = 0; i < x->suppliers.size(); ++i) take(i);
        });
    }
    offer();
    fill();
}

// The instrument the tab was opened for (show_for), on no rail of the table:
// a row for it offered, a comment until the user gives it its rail and volts.
void RailsFeature::offer() {
    const std::string address = std::exchange(for_, {});
    if (address.empty() || ui_->csv.find(address) != std::string::npos) return;
    std::string why;
    const DeviceId want = scpi_device(scpi_address(address, &why));
    if (std::ranges::any_of(ui_->suppliers, [&](const std::shared_ptr<Ui::Supplier>& s) { return same_device(scpi_device(s->at), want); })) return;
    status_.notify_act("No rail of .blit/rails.csv is on " + address, 0, "Add a row", [this, address, file = file_of(ui_->root)] {
        // (Typed in, in a tab of its own, and not saved: the row goes there, for the user to save with the rest.)
        for (const Doc* d : docs_.open_docs()) {
            if (!d->title.empty() || !d->ed.modified() || full_path(d->ed.path) != full_path(file)) continue;
            docs_.show_doc(d->id);  // (the text, where its table is open too)
            const std::string now = docs_.front_text();
            u64 line = 0;
            if (now.find(address) == std::string::npos) docs_.front_changes({{now.size(), now.size(), rails_with(now, address, &line).substr(now.size())}}, {now.size()});
            return;
        }
        std::string now, no = "it cannot be read";
        u64 line = 0;
        if (!fs_read(file, &now)) return status_.notify("No row was added to .blit/rails.csv: " + no, 1);
        if (now.find(address) == std::string::npos && !fs_write(file, rails_with(now, address, &line), &no)) return status_.notify("No row was added to .blit/rails.csv: " + no, 1);
        docs_.open_at(file, line, 0);
    });
}

void RailsFeature::take(size_t supply) {
    Ui::Supplier& s = *ui_->suppliers[supply];
    if (s.ours) return;
    DeviceClaim want;
    want.device = scpi_device(s.at);
    want.part = s.at.kind == ScpiAddress::kSerial ? DevicePart::kPort : DevicePart::kWhole;
    want.what = "the supply rails";
    want.holder = "rails";
    devices_.devices().take(want, [this, supply, w = std::weak_ptr<Ui>(ui_)](const std::string& why) {
        const auto u = w.lock();
        if (!u || u != ui_) return;
        u->suppliers[supply]->ours = why.empty();
        u->suppliers[supply]->why = why;
        for (size_t r = 0; r < u->supply_of.size(); ++r) {
            if (u->supply_of[r] != supply) continue;
            if (why.empty()) push({.kind = Op::kLook, .rail = r, .gate = u->gate});
            else u->whys[r] = why;
        }
        if (u->taking && --u->taking == 0 && u->then_off) push({.kind = Op::kAllOff, .gate = std::exchange(u->then_off, nullptr)});
        fill();
    });
}

void RailsFeature::push(Op op) {
    if (!ui_) return;
    {
        std::lock_guard l(ui_->mu);
        if (op.kind == Op::kAllOff) {
            // (Nothing asked before it is done after it, but a supply let go of.)
            std::erase_if(ui_->ops, [](const Op& o) { return o.kind != Op::kClose; });
            ui_->cancel = true;
            ui_->ops.push_front(std::move(op));
        } else {
            if (op.kind == Op::kRun) ui_->cancel = false;
            ui_->ops.push_back(std::move(op));
        }
    }
    ui_->cv.notify_all();
}

void RailsFeature::work(const std::shared_ptr<Ui>& u) {
    using clock = std::chrono::steady_clock;
    const RailTable& table = u->table;
    std::shared_ptr<const HwGate> run_gate;
    clock::time_point step_due{}, log_due{};
    u64 log_of = 0;
    const auto tell = [&](const auto& put) {
        bool post;
        {
            std::lock_guard l(u->mu);
            put(u->fresh);
            post = !std::exchange(u->posted, true);
        }
        if (post)
            u->main.post([feature = u->feature, w = std::weak_ptr<Ui>(u)] {
                if (const auto x = w.lock(); x && x == feature->ui_) feature->news();
            });
    };
    // A rail's supply, its link opened if it is not (null, and why).
    const auto supply = [&](size_t rail, const std::shared_ptr<const HwGate>& gate, std::string* why) -> Supply* {
        Ui::Supplier& s = *u->suppliers[u->supply_of[rail]];
        if (!s.ours) return *why = "its supply is in use by something else", nullptr;
        if (s.supply && s.supply->lost()) s.supply.reset();
        if (s.supply) return s.supply.get();
        if (gate && !gate->open()) return *why = "hardware is not armed for scripts", nullptr;
        std::unique_ptr<ScpiLink> link = scpi_open(s.at, 3000, why, &u->quit);
        if (link) s.supply = Supply::meet(std::move(link), u->known, why);
        if (s.supply) tell([&](Ui::News& n) { n.models.emplace_back(u->supply_of[rail], s.supply->model()); });
        return s.supply.get();
    };
    const auto look = [&](size_t rail, const std::shared_ptr<const HwGate>& gate) {
        std::string why;
        RailNow now;
        Supply* const s = supply(rail, gate, &why);
        const bool ok = s && s->look(table.rails[rail].channel, &now, &why);
        tell([&](Ui::News& n) {
            if (ok) n.now.emplace_back(rail, now);
            n.whys.emplace_back(rail, ok ? std::string() : why);
        });
        return ok;
    };
    // Something done to a rail, and how it is after.
    const auto act = [&](size_t rail, const std::shared_ptr<const HwGate>& gate, const std::string& words, const auto& what) {
        std::string why;
        Supply* const s = supply(rail, gate, &why);
        const bool ok = s && what(*s, table.rails[rail].channel, &why);
        if (ok) look(rail, gate);
        tell([&](Ui::News& n) {
            if (ok) return n.said.emplace_back(table.rails[rail].name + " " + words, -1), void();
            n.whys.emplace_back(rail, why);
            n.said.emplace_back(table.rails[rail].name + " is not " + words + ": " + why, 1);
        });
        return ok;
    };
    for (;;) {
        std::optional<Op> op;
        std::optional<size_t> step;
        bool log = false;
        u64 log_began = 0;
        std::shared_ptr<const HwGate> log_gate;
        {
            std::unique_lock l(u->mu);
            u->working = false;
            for (;;) {
                if (u->quit) return;
                if (u->running && u->cancel) {
                    u->running = false;
                    l.unlock();
                    tell([&](Ui::News& n) { n.said.emplace_back("The table's run was ended at step " + std::to_string(u->step + 1) + " of " + std::to_string(table.steps.size()), 0); });
                    l.lock();
                }
                if (u->log_every > 0 && log_of != u->log_began) log_of = u->log_began, log_due = clock::now();
                const clock::time_point t = clock::now();
                if (!u->ops.empty()) {
                    op = std::move(u->ops.front());
                    u->ops.pop_front();
                } else if (u->running && t >= step_due) {
                    step = u->step;
                } else if (u->log_every > 0 && t >= log_due) {
                    log = true, log_began = u->log_began, log_gate = u->log_gate;
                    const auto every = std::chrono::nanoseconds(static_cast<i64>(u->log_every * 1e9));
                    log_due = std::max(log_due + every, t);
                } else {
                    clock::time_point until = t + std::chrono::hours(1);
                    if (u->running) until = std::min(until, step_due);
                    if (u->log_every > 0) until = std::min(until, log_due);
                    u->cv.wait_until(l, until);
                    continue;
                }
                u->working = true;
                break;
            }
        }
        if (op) {
            switch (op->kind) {
                case Op::kLook: look(op->rail, op->gate); break;
                case Op::kSet:
                    act(op->rail, op->gate, op->volts ? "set to " + instrument_number_text(*op->volts) + " V" : "limited to " + instrument_number_text(op->amps.value_or(0)) + " A",
                        [&](Supply& s, const std::string& ch, std::string* why) { return s.set(ch, op->volts, op->amps, op->gate, why); });
                    break;
                case Op::kOn:
                case Op::kOff:
                    act(op->rail, op->gate, op->kind == Op::kOn ? "on" : "off", [&](Supply& s, const std::string& ch, std::string* why) { return s.output(ch, op->kind == Op::kOn, op->gate, why); });
                    break;
                case Op::kAllOff: {
                    // (The last to come up first; one that cannot be reached holds none of the others up for good.)
                    size_t off = 0;
                    for (size_t i = table.rails.size(); i-- > 0;)
                        off += act(i, op->gate, "off", [&](Supply& s, const std::string& ch, std::string* why) { return s.output(ch, false, op->gate, why); });
                    tell([&](Ui::News& n) {
                        n.said.emplace_back(off == table.rails.size() ? "Every supply rail is off" : std::to_string(table.rails.size() - off) + " of " + std::to_string(table.rails.size()) + " supply rails could NOT be turned off", off == table.rails.size() ? 0 : 2);
                    });
                    break;
                }
                case Op::kRun: {
                    std::lock_guard l(u->mu);
                    if (u->cancel) break;
                    run_gate = op->gate;
                    u->running = true, u->step = 0;
                    step_due = clock::now() + std::chrono::milliseconds(table.steps.front().wait_ms);
                    break;
                }
                case Op::kClose:
                    u->suppliers[op->rail]->supply.reset();
                    u->suppliers[op->rail]->ours = false;
                    tell([&](Ui::News& n) { n.closed.push_back(op->rail); });
                    break;
            }
        } else if (step) {
            const RailStep& s = table.steps[*step];
            const std::string words = s.off ? "off" : "on at " + instrument_number_text(s.volts) + " V";
            const bool ok = act(s.rail, run_gate, words, [&](Supply& x, const std::string& ch, std::string* why) {
                return s.off ? x.output(ch, false, run_gate, why) : x.set(ch, s.volts, s.amps, run_gate, why) && x.output(ch, true, run_gate, why);
            });
            std::unique_lock l(u->mu);
            if (!ok) u->running = false;
            else if (++u->step >= table.steps.size()) u->running = false;
            else step_due = clock::now() + std::chrono::milliseconds(table.steps[u->step].wait_ms);
            const bool over = !u->running;
            l.unlock();
            if (over)
                tell([&](Ui::News& n) {
                    n.said.emplace_back(ok ? "The table has been run: " + std::to_string(table.steps.size()) + (table.steps.size() == 1 ? " step" : " steps")
                                           : "The table's run ended at its line " + std::to_string(s.line) + ": the rails before it are as they were set (0 turns every rail off)", ok ? 0 : 2);
                });
        } else if (log) {
            for (size_t i = 0; i < table.rails.size() && !u->quit; ++i) {
                {
                    std::lock_guard l(u->mu);
                    if (u->log_began != log_began || u->log_every <= 0) break;
                    if (!u->ops.empty() && u->ops.front().kind == Op::kAllOff) break;
                }
                std::string why;
                RailNow now;
                Supply* const s = log_gate->open() ? supply(i, log_gate, &why) : (why = "hardware is not armed for scripts", nullptr);
                const u64 from = now_ns();
                const bool ok = s && s->measure(table.rails[i].channel, &now, &why);
                const u64 at = from + (now_ns() - from) / 2;
                tell([&](Ui::News& n) {
                    n.whys.emplace_back(i, ok ? std::string() : why);
                    if (!ok || u->log_began != log_began || u->log_every <= 0) return;
                    n.now.emplace_back(i, now);
                    n.log += rails_vcd_reading(i, at > log_began ? (at - log_began) / 1000 : 0, *now.volts, *now.amps);
                    ++n.logged;
                });
            }
        }
    }
}

// What the thread has said, taken in.
void RailsFeature::news() {
    Ui& u = *ui_;
    Ui::News n;
    {
        std::lock_guard l(u.mu);
        n = std::exchange(u.fresh, {});
        u.posted = false;
    }
    if (!panels_.tab_open(tab_)) return end();
    for (const auto& [r, why] : n.whys) u.whys[r] = why;
    for (const auto& [r, now] : n.now) {
        // (A log's reading says nothing of how it is set.)
        u.now[r].volts = now.volts, u.now[r].amps = now.amps;
        if (now.set_volts) u.now[r].set_volts = now.set_volts;
        if (now.set_amps) u.now[r].set_amps = now.set_amps;
        if (now.on) u.now[r].on = now.on;
    }
    for (const auto& [s, model] : n.models) u.suppliers[s]->model = model;
    for (const auto& [text, level] : n.said) {
        u.said = text;
        if (level >= 0) status_.notify(text, level);  // (-1: the tab says it)
    }
    if (!n.log.empty() && !u.log_path.empty()) {
        if (FILE* f = std::fopen(u.log_path.c_str(), "ab")) {
            std::fwrite(n.log.data(), 1, n.log.size(), f);
            std::fclose(f);
        }
        u.logged += n.logged;
        panels_.waves_changed(u.log_path);
    }
    for (const size_t s : n.closed) {
        for (size_t r = 0; r < u.supply_of.size(); ++r)
            if (u.supply_of[r] == s) u.now[r] = {}, u.whys[r] = "lent to something else, and taken back after";
        for (const auto& gone : std::exchange(u.suppliers[s]->gone, {})) gone({});
    }
    fill();
}

void RailsFeature::fill() {
    if (!ui_ || !panels_.tab_open(tab_)) return;
    Ui& u = *ui_;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    u.rail_of_line.clear();
    const auto put = [&](const std::string& l, u8 st, int rail = -1) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        u.rail_of_line.push_back(rail);
        text += l + "\n";
    };
    bool running;
    size_t step;
    {
        std::lock_guard l(u.mu);
        running = u.running, step = u.step;
    }
    put("Supply rails  \xC2\xB7 .blit/rails.csv", 3);
    put("On the rail's line:  o on or off   v volts   a amps", 4);
    put("Every rail:  t runs the table  0 turns all off  l logs  m measures  e edits", 4);
    put("", 0);
    if (!u.table.rails.empty() && u.ready && u.bad.empty()) {
        size_t wide = 4;
        for (const Rail& r : u.table.rails) wide = std::max(wide, r.name.size());
        put(pad("Rail", wide) + "  " + pad("Set to", 8) + "  " + pad("At most", 7) + "  " + pad("Output", 6) + "  " + pad("Volts", 9) + "  " + pad("Amps", 8) + "  " + pad("Watts", 8) + "  Supply", 4);
        for (size_t i = 0; i < u.table.rails.size(); ++i) {
            const Rail& r = u.table.rails[i];
            const RailNow& n = u.now[i];
            const Ui::Supplier& s = *u.suppliers[u.supply_of[i]];
            std::optional<double> watts;
            if (n.volts && n.amps) watts = *n.volts * *n.amps;
            put(pad(r.name, wide) + "  " + pad(value(n.set_volts, "V", 3), 8) + "  " + pad(value(n.set_amps, "A", 3), 7) + "  " + pad(!n.on ? "\xE2\x80\x93" : *n.on ? "on" : "off", 6) + "  " +
                    pad(value(n.volts, "V", 4), 9) + "  " + pad(value(n.amps, "A", 4), 8) + "  " + pad(value(watts, "W", 4), 8) + "  " + (s.model.empty() ? r.address : s.model + " at " + r.address) + ", channel " + r.channel,
                n.on.value_or(false) ? 3 : 0, static_cast<int>(i));
            if (!u.whys[i].empty()) put(pad("", wide) + "  " + u.whys[i], 4, static_cast<int>(i));
        }
        put("", 0);
    }
    if (running) put("Running the table: step " + std::to_string(step + 1) + " of " + std::to_string(u.table.steps.size()) + " (x ends it)", 4);
    if (!u.log_path.empty()) put("Logging " + u.log_said + ": " + std::to_string(u.logged) + (u.logged == 1 ? " reading" : " readings") + " (x stops)", 4);
    if (!u.said.empty()) put(u.said, 0);
    panels_.view_fill(tab_, std::move(text), std::move(off), std::move(style), -1, 0);
}

void RailsFeature::show() {
    for_.clear();
    open("reach the supply rails");
}

void RailsFeature::show_for(const std::string& address) {
    for_ = address;
    if (!open("reach the supply rails")) for_.clear();
    else if (ui_->ready) offer();  // (being run or logged: not read again)
}

void RailsFeature::all_off() {
    if (!status_.hardware_armed("turn the supply rails off")) return;
    const std::string root = workspace_.work_root();
    if (ui_ && ui_->root == root && ui_->ready && ui_->bad.empty() && !ui_->taking && panels_.tab_open(tab_)) return push({.kind = Op::kAllOff, .gate = status_.hardware_gate_here()});
    if ((ui_ && ui_->root == root && (!ui_->ready || ui_->taking)) || open("turn the supply rails off")) ui_->then_off = status_.hardware_gate_here();
}

void RailsFeature::run_table() {
    if (!ui_ || !ui_->ready || !ui_->bad.empty() || !panels_.tab_open(tab_)) return;
    if (!may("run the supply rails' table")) return;
    {
        std::lock_guard l(ui_->mu);
        if (ui_->running) return status_.notify("The table is being run already (x ends it)");
    }
    for (const auto& s : ui_->suppliers)
        if (!s->ours) return status_.notify("The table was not run: " + s->address + " is not to be had" + (s->why.empty() ? std::string() : ". " + s->why), 1);
    push({.kind = Op::kRun, .gate = status_.hardware_gate_here()});
}

bool RailsFeature::may(const std::string& what) { return status_.hardware_armed(what); }

// The rail on the line the cursor is on (-1, and the user told, if there is none).
int RailsFeature::here() {
    const i64 l = panels_.tab_cursor_line(tab_);
    const int r = l >= 0 && static_cast<size_t>(l) < ui_->rail_of_line.size() ? ui_->rail_of_line[static_cast<size_t>(l)] : -1;
    if (r < 0) status_.notify("Put the cursor on a rail's line first");
    else if (!ui_->suppliers[ui_->supply_of[static_cast<size_t>(r)]]->ours) return status_.notify(ui_->table.rails[static_cast<size_t>(r)].name + "'s supply is in use by something else", 1), -1;
    return r;
}

void RailsFeature::ask_value(bool volts) {
    const int r = here();
    if (r < 0) return;
    const Rail rail = ui_->table.rails[static_cast<size_t>(r)];
    const RailNow& n = ui_->now[static_cast<size_t>(r)];
    const std::optional<double> is = volts ? n.set_volts : n.set_amps;
    status_.ask(rail.name + (volts ? ": volts" : ": the most amps"), is ? instrument_number_text(*is) : std::string(), [this, r, rail, volts, w = std::weak_ptr<Ui>(ui_)](const std::string& typed) -> std::string {
        const auto u = w.lock();
        if (typed.empty() || !u || u != ui_) return {};
        double v = 0;
        if (!rail_value(typed, volts ? 'V' : 'A', &v) || (!volts && v < 0)) return "Not " + std::string(volts ? "volts" : "amps") + ": " + typed;
        if (!may("set the supply rail " + rail.name)) return {};
        Op op{.kind = Op::kSet, .rail = static_cast<size_t>(r), .gate = status_.hardware_gate_here()};
        (volts ? op.volts : op.amps) = v;
        push(std::move(op));
        return {};
    });
}

void RailsFeature::log_ask() {
    if (!ui_->log_path.empty()) return status_.notify("The rails are being logged already (x stops)");
    status_.ask("Log the rails every how many seconds", "0.5", [this, w = std::weak_ptr<Ui>(ui_)](const std::string& typed) -> std::string {
        const auto u = w.lock();
        if (typed.empty() || !u || u != ui_ || !u->log_path.empty()) return {};
        const double every = std::atof(typed.c_str());
        if (!(every >= 0.01 && every <= 86400)) return "How often is a number of seconds, 0.01 or more: " + typed;
        if (!may("log the supply rails")) return {};
        std::string why;
        const std::string dir = cache_dir() + "/numbers";
        if (cache_dir().empty() || !fs_mkdirs(dir, &why)) return status_.notify("Nowhere to keep the readings", 1), std::string();
        static u32 made = 0;
        const std::string path = dir + "/rails-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
        std::vector<std::string> names;
        for (const Rail& r : u->table.rails) names.push_back(r.name);
        const i64 wall = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        const u64 began = now_ns();
        if (!fs_write(path, rails_vcd_head(names, wall), &why)) return status_.notify("Cannot write " + path + ": " + why, 1), std::string();
        u->log_path = path, u->logged = 0;
        u->log_said = "every " + instrument_number_text(every) + " s";
        running_jobs().begin({.name = "Logging the supply rails", .kind = "recording", .key = "rails log", .live = [this] { return ui_ && !ui_->log_path.empty(); }, .stop = [this] { log_stop(); }});
        {
            std::lock_guard l(u->mu);
            u->fresh.log.clear(), u->fresh.logged = 0;
            u->log_every = every, u->log_began = began, u->log_gate = status_.hardware_gate_here();
        }
        u->cv.notify_all();
        panels_.show_waves(path, false, false);
        panels_.view_open(&tab_, "Supply rails");
        fill();
        return {};
    });
}

void RailsFeature::log_stop() {
    if (!ui_ || ui_->log_path.empty()) return;
    {
        std::lock_guard l(ui_->mu);
        ui_->log_every = 0;
    }
    news();  // (what was read before the stop is kept too)
    if (!ui_) return;
    ui_->said = "Logged " + std::to_string(ui_->logged) + (ui_->logged == 1 ? " reading" : " readings") + ", " + ui_->log_said;
    ui_->log_path.clear();
    fill();
}

bool RailsFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !panels_.tab_in_front(tab_) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    if (k.key == SDLK_E) {
        panels_.key_taken();
        docs_.open_at(file_of(ui_->root), 0, 0);
        return true;
    }
    if (!ui_->ready) return false;
    if (k.key == SDLK_M) return panels_.key_taken(), !ui_->bad.empty() ? show() : [&] {
        if (!may("measure the supply rails")) return;
        for (size_t r = 0; r < ui_->supply_of.size(); ++r)
            if (ui_->suppliers[ui_->supply_of[r]]->ours) push({.kind = Op::kLook, .rail = r, .gate = status_.hardware_gate_here()});
    }(), true;
    if (!ui_->bad.empty()) return false;
    switch (k.key) {
        case SDLK_O: {
            panels_.key_taken();
            const int r = here();
            if (r < 0) return true;
            const RailNow& n = ui_->now[static_cast<size_t>(r)];
            const std::string& name = ui_->table.rails[static_cast<size_t>(r)].name;
            if (!n.on) return status_.notify("How " + name + " is now is not known: m measures again", 1), true;
            if (may("switch the supply rail " + name)) push({.kind = *n.on ? Op::kOff : Op::kOn, .rail = static_cast<size_t>(r), .gate = status_.hardware_gate_here()});
            return true;
        }
        case SDLK_V: return panels_.key_taken(), ask_value(true), true;
        case SDLK_A: return panels_.key_taken(), ask_value(false), true;
        case SDLK_T: return panels_.key_taken(), run_table(), true;
        case SDLK_0: return panels_.key_taken(), all_off(), true;
        case SDLK_L: return panels_.key_taken(), log_ask(), true;
        case SDLK_X: {
            bool running;
            {
                std::lock_guard l(ui_->mu);
                running = ui_->running;
                if (running) ui_->cancel = true;
            }
            if (!running && ui_->log_path.empty()) return false;
            panels_.key_taken();
            ui_->cv.notify_all();
            if (!running) log_stop();
            return true;
        }
        default: return false;
    }
}

}  // namespace blit
