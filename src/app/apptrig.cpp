// Trigger sequences (docs/fpga.md, "One event after another"): each a text
// file in the project's .blit/triggers (trigseq.hpp), shown in a tab as rows
// and edited there, a row at a time, the file written at each change. It is
// tried on a dump, on a worker, after each: the samples taken from it
// (trigsamples.hpp), the sequence run over them, and each analyser's own form
// of it too (trigwrite.hpp). Armed, it goes to the hardware: Vivado's ILA
// through the ILA tab's session, LiteScope by the script written for it.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "apptrig.hpp"
#include "busbridge.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "regspace.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "simrun.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "trigsamples.hpp"
#include "trigseq.hpp"
#include "trigwrite.hpp"
#include "vim.hpp"
#include "wave.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

constexpr std::string_view kEnding = ".trig";
constexpr u64 kMostDump = 2048ull << 20;   // of memory, for the dump it is tried on
constexpr u64 kMostFetch = 512ull << 20;   // of a dump on another machine
constexpr size_t kMostSteps = 12;          // of a run, listed

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

std::string there_of(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

// The project's newest file of that name.
std::string newest(const std::string& root, const char* name) {
    std::vector<SimDump> found;
    if (is_remote(root)) {
        std::string out;
        if (fs_run(root, files_written_command(-1, {name}), &out, 20'000)) found = sim_find_read(out, -1);
    } else {
        found = files_written_here(root, 0, [](std::string_view n) { return n == "analyzer.csv" || n == "csr.csv"; });
        std::erase_if(found, [&](const SimDump& d) { return path_base(d.path) != name; });
    }
    return found.empty() ? std::string() : root + "/" + found.front().path;
}

// A dump read whole, on a worker.
std::shared_ptr<const Wave> read_dump(const std::string& path, std::stop_token stop, std::string* why) {
    auto w = std::make_shared<Wave>();
    if (is_remote(path)) {
        const auto fetch = [&](std::stop_token s, std::string* bytes, std::string* no) { return fs_read_whole(path, bytes, no, kMostFetch, s); };
        WaveLoad load(w, fetch, project_state(parent_of(path), "waves"), kMostDump);
        load.wait();
    } else {
        std::string head;
        if (!fs_read_range(path, 0, kDumpHead, kDumpHead, &head, why, stop)) return nullptr;
        if (dump_kind(head) == DumpKind::kFst) {
            read_fst(w.get(), path, kMostDump, stop);
        } else {
            WaveLoad::ReadAt read;
            u64 size = 0;
            if (!WaveLoad::local_file(path, &read, &size, why)) return nullptr;
            WaveLoad load(w, read, size, kMostDump);
            load.wait();
        }
    }
    if (!w->error.empty()) return *why = w->error, nullptr;
    if (w->vars.empty()) return *why = "no signals in it", nullptr;
    return w;
}

std::string cannot(const TrigAnalyser& a, std::string why) {
    if (!why.empty() && why[0] >= 'a' && why[0] <= 'z') why[0] = static_cast<char>(why[0] - 'a' + 'A');
    return std::string(a.title) + " cannot take it. " + why;
}

std::vector<TrigSignal> signals_of(const std::vector<std::pair<std::string, u32>>& probes) {
    std::vector<TrigSignal> out;
    for (const auto& [name, width] : probes) out.push_back({name, width});
    return out;
}

}  // namespace

// What a try came to: the sequence's run, and each analyser's.
struct TrigFeature::Tried {
    struct Its {
        bool takes = false;
        std::string why, uses;  // why it cannot take it; what of it it uses
        std::vector<std::string> notes;
        bool ran = false;
        TrigRun run;
    };
    std::string error;  // why it could not be tried
    bool ran = false;
    TrigRun run;
    std::string what;
    std::vector<TrigSignal> signals;  // of the dump
    u64 count = 0;
    std::vector<u64> step_times;
    std::vector<std::string> step_texts;  // each step's time, as it is said
    u64 time = 0;
    std::string time_text;
    bool samples = false;  // (its times are its samples' numbers)
    std::vector<Its> its;
};

struct TrigFeature::TrigUi {
    u64 doc = 0;
    std::string root, path;  // the project; the sequence's file
    std::string text;        // as last read or written
    TrigSequence seq;
    std::vector<std::string> undo, redo;
    std::string on;  // the dump it is tried on
    std::shared_ptr<const Wave> wave;
    std::string wave_of;
    i64 wave_stamp = 0;
    Tried tried;
    u64 turn = 0;  // (each try's number: an older one's answer is dropped)
    int trying = 0;
    bool armed = false;  // LiteScope's script runs
    u32 minutes = 1;
    std::string said;
    bool said_error = false;
    // A place in the waves to go to, once they are read that far.
    std::string go;
    u64 go_time = 0, go_until = 0;
    // What each line is.
    struct Line {
        enum Kind : u8 { kNone, kRow, kElse, kClock, kOn, kWait, kStep, kFires, kAnalyser } kind = kNone;
        size_t state = 0, row = 0;
        bool operator==(const Line&) const = default;
    };
    std::vector<Line> lines;
};

TrigFeature::TrigFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), ui_(std::make_unique<TrigUi>()) {}
TrigFeature::~TrigFeature() = default;

void TrigFeature::show() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open the project's folder first", 1);
    TrigUi& u = *ui_;
    if (u.root != *root) {
        const u64 doc = u.doc;
        u = TrigUi{};
        u.doc = doc, u.root = *root;
    }
    std::vector<std::string> names;
    for (const FsEntry& e : fs_list(u.root + "/.blit/triggers"))
        if (!e.dir && e.name.ends_with(kEnding)) names.push_back(e.name.substr(0, e.name.size() - kEnding.size()));
    const auto fresh = [this] {
        status_.ask("The sequence's name", {}, [this](const std::string& v) { make(std::string(str_trim(v))); });
    };
    if (names.empty()) return fresh();
    std::vector<std::string> items = names;
    items.push_back("A new sequence\xE2\x80\xA6");
    status_.choose("Trigger sequence", std::move(items), [this, names, fresh](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) == names.size()) return fresh();
        open(ui_->root + "/.blit/triggers/" + names[static_cast<size_t>(i)] + std::string(kEnding));
    });
}

void TrigFeature::make(const std::string& name) {
    if (!trig_name_ok(name)) return status_.notify("A sequence's name is letters, digits and _: " + name, 1);
    const std::string dir = ui_->root + "/.blit/triggers", path = dir + "/" + name + std::string(kEnding);
    std::string why;
    if (fs_kind(path) != 1) {
        TrigSequence s;
        s.states.push_back({{}, "start", {}});
        if (!fs_mkdirs(dir, &why) || !fs_write(path, trig_text(s), &why)) return status_.notify(why, 2);
    }
    open(path);
}

void TrigFeature::open(const std::string& path) {
    TrigUi& u = *ui_;
    std::string text, why;
    TrigSequence s;
    if (!fs_read(path, &text)) return status_.notify("Cannot read " + leaf(path), 2);
    if (!trig_read(text, &s, &why)) {
        // (Its own text says best what to put right.)
        docs_.open_file(path);
        return status_.notify(leaf(path) + ", " + why, 2);
    }
    if (u.path != path) u.undo.clear(), u.redo.clear();
    u.path = path, u.text = std::move(text), u.seq = std::move(s);
    u.said.clear();
    // (What to try it on, to begin with: the waves open, else the last capture.)
    if (u.on.empty()) {
        u64 doc = 0;
        if (WaveView* v = hdl_tools_.wave_in_use(&doc)) u.on = WaveTabs::path(*v);
        for (const char* kind : {"ila", "litescope"}) {
            if (!u.on.empty()) break;
            const std::string dir = project_state(u.root, kind);
            std::string last;
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir && e.name.starts_with("capture-")) last = std::max(last, e.name);
            if (!last.empty()) u.on = dir + "/" + last;
        }
    }
    Doc* d = panels_.view_open(&u.doc, "Trigger");
    d->no_numbers = true;
    u.lines.clear();
    fill(-1);
    for (size_t i = 0; i < u.lines.size(); ++i)
        if (u.lines[i].kind == TrigUi::Line::kRow || u.lines[i].kind == TrigUi::Line::kElse) {
            fill(static_cast<i64>(i));
            break;
        }
    try_on();
}

// ---------------------------------------------------------------- its rows changed

bool TrigFeature::written(const std::string& text) {
    TrigUi& u = *ui_;
    std::string now, why;
    // (Changed meanwhile, by hand or by another program: that stands.)
    if (!fs_read(u.path, &now) || now != u.text) {
        const std::string path = u.path;
        open(path);
        return status_.notify(leaf(path) + " had changed: it is read again, and your last change left out", 1), false;
    }
    if (!fs_write(u.path, text, &why)) return status_.notify(why, 2), false;
    TrigSequence s;
    if (!trig_read(text, &s, &why)) return status_.notify(why, 2), false;
    u.text = text, u.seq = std::move(s);
    return true;
}

bool TrigFeature::change(const std::function<void(TrigSequence&)>& by, i64 state, i64 row) {
    TrigUi& u = *ui_;
    TrigSequence s = u.seq;
    by(s);
    const std::string was = u.text, text = trig_text(s);
    if (text == was) return true;
    if (!written(text)) return false;
    u.undo.push_back(was), u.redo.clear();
    fill(-1);
    // (The cursor with the row.)
    if (state >= 0)
        for (size_t i = 0; i < u.lines.size(); ++i)
            if (const TrigUi::Line& l = u.lines[i]; (l.kind == TrigUi::Line::kRow || l.kind == TrigUi::Line::kElse) && l.state == static_cast<size_t>(state) && static_cast<i64>(l.row) >= row) {
                fill(static_cast<i64>(i));
                break;
            }
    try_on();
    return true;
}

bool TrigFeature::step(std::vector<std::string>* from, std::vector<std::string>* to, const char* none) {
    if (from->empty()) return status_.notify(none), false;
    const std::string text = from->back(), was = ui_->text;
    if (!written(text)) return false;
    from->pop_back(), to->push_back(was);
    fill(-1);
    try_on();
    return true;
}

void TrigFeature::edit_row(size_t state, size_t row, bool add, const std::string& typed) {
    const TrigUi& u = *ui_;
    if (state >= u.seq.states.size()) return;
    status_.ask(u.seq.states[state].name + ": if \xE2\x80\xA6 then \xE2\x80\xA6, or else \xE2\x80\xA6", typed, [this, state, row, add, path = u.path](const std::string& v) {
        if (ui_->path != path || state >= ui_->seq.states.size()) return;
        TrigRow r;
        std::string why;
        if (!trig_row_read(v, &r, &why)) {
            status_.notify("Not a row: " + why, 1);
            return edit_row(state, row, add, v);
        }
        (void)change(
            [&](TrigSequence& s) {
                std::vector<TrigRow>& rows = s.states[state].rows;
                if (!add && row < rows.size()) {
                    r.note = rows[row].note;
                    rows[row] = r;
                } else {
                    rows.insert(rows.begin() + static_cast<i64>(std::min(row, rows.size())), r);
                }
                // (A state it goes to that is not there yet is made, after this one.)
                if (r.then == TrigRow::kGoto && s.state(r.to) < 0) s.states.insert(s.states.begin() + static_cast<i64>(state) + 1, TrigState{{}, r.to, {}});
            },
            static_cast<i64>(state), static_cast<i64>(row));
    });
}

void TrigFeature::ask_state(i64 rename, const std::string& typed) {
    const TrigUi& u = *ui_;
    const u64 line = docs_.front_cursor_line();
    const size_t after = line < u.lines.size() && u.lines[line].kind != TrigUi::Line::kNone && u.lines[line].kind <= TrigUi::Line::kElse ? u.lines[line].state + 1 : u.seq.states.size();
    status_.ask(rename >= 0 ? "Rename " + u.seq.states[static_cast<size_t>(rename)].name : std::string("The new state's name"), typed, [this, rename, after, path = u.path](const std::string& v) {
        const TrigUi& now = *ui_;
        if (now.path != path || rename >= static_cast<i64>(now.seq.states.size()) || after > now.seq.states.size()) return;
        const std::string name(str_trim(v));
        if (!trig_name_ok(name)) return status_.notify("A state's name is letters, digits and _: " + name, 1);
        if (const int is = now.seq.state(name); is >= 0 && is != rename) return status_.notify("There is a state " + name + " already", 1);
        (void)change(
            [&](TrigSequence& s) {
                if (rename < 0) return void(s.states.insert(s.states.begin() + static_cast<i64>(after), TrigState{{}, name, {}}));
                const std::string was = std::exchange(s.states[static_cast<size_t>(rename)].name, name);
                for (TrigState& st : s.states)
                    for (TrigRow& r : st.rows)
                        if (r.then == TrigRow::kGoto && r.to == was) r.to = name;
            },
            rename < 0 ? static_cast<i64>(after) : rename, 0);
    });
}

// ---------------------------------------------------------------- tried

void TrigFeature::choose_dump() {
    TrigUi& u = *ui_;
    std::vector<std::string> paths, items;
    const auto add = [&](const std::string& path, const std::string& what) {
        if (std::ranges::find(paths, path) != paths.end()) return;
        paths.push_back(path), items.push_back(leaf(path) + "  " + what);
    };
    for (WaveView* v : hdl_tools_.wave_views(false)) add(WaveTabs::path(*v), "open in a tab");
    for (const auto& [kind, what] : {std::pair{"ila", "captured by the ILA"}, {"litescope", "captured by LiteScope"}}) {
        const std::string dir = project_state(u.root, kind);
        std::vector<FsEntry> had = fs_list(dir);
        std::ranges::reverse(had);
        for (const FsEntry& e : had)
            if (!e.dir && e.name.starts_with("capture-")) add(dir + "/" + e.name, what);
    }
    std::vector<SimDump> dumps;
    if (is_remote(u.root)) {
        std::string out;
        if (fs_run(u.root, sim_find_command(-1), &out, 20'000)) dumps = sim_find_read(out, -1);
    } else {
        dumps = sim_find_here(u.root, 0);
    }
    for (const SimDump& d : dumps) add(u.root + "/" + d.path, d.path);
    items.push_back("Another file\xE2\x80\xA6");
    const auto take = [this](const std::string& path) {
        ui_->on = path, ui_->wave = nullptr;
        fill(-1);
        try_on();
    };
    status_.choose("Try it on", std::move(items), [this, paths, take](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) < paths.size()) return take(paths[static_cast<size_t>(i)]);
        status_.ask_file("A capture or a dump", ui_->root, take);
    });
}

void TrigFeature::try_on() {
    TrigUi& u = *ui_;
    const u64 turn = ++u.turn;
    ++u.trying;
    const i64 stamp = is_remote(u.on) ? 0 : stamp_of(u.on);
    if (u.wave && (u.wave_of != u.on || u.wave_stamp != stamp)) u.wave = nullptr;
    fill(-1);
    tasks_.job([this, turn, stamp, on = u.on, seq = u.seq, wave = u.wave, name = leaf(u.path), root = u.root, own = signals_of(hdl_tools_.ila_probes())](std::stop_token stop) -> std::function<void()> {
        std::shared_ptr<const Wave> w = wave;
        Tried t;
        TrigTaken taken;
        if (on.empty()) t.error = "nothing yet: t chooses a capture or a simulation's waves";
        else if (!w && !(w = read_dump(on, stop, &t.error))) t.error = "cannot be read: " + t.error;
        std::vector<TrigSignal> probes;
        if (w) {
            const std::shared_lock lock(w->mu);
            t.signals = trig_signals(*w);
            t.samples = w->samples;
            if (trig_take(*w, seq.probes(), seq.clock, &taken, &t.error) && trig_run(seq, taken.samples, &t.run, &t.error)) {
                t.ran = true, t.what = taken.what, t.count = taken.samples.count;
                const auto time = [&](u64 sample) { return taken.times[std::min<u64>(sample, taken.times.size() - 1)]; };
                for (const TrigStep& s : t.run.steps) t.step_times.push_back(time(s.sample)), t.step_texts.push_back(w->time_text(time(s.sample)));
                t.time = time(t.run.at), t.time_text = w->time_text(t.time);
                for (const TrigSamples::Signal& g : taken.samples.signals) probes.push_back(g.is);
            }
        }
        for (const TrigAnalyser& a : trig_analysers()) {
            Tried::Its& its = t.its.emplace_back();
            TrigForm form;
            // (With nothing to try it on, for the analyser's own probes.)
            std::vector<TrigSignal> of = probes;
            const bool mine = !t.ran;
            if (mine) {
                if (a.key == "vivado") of = own;
                else if (std::string csv; a.key == "litescope" && fs_read(newest(root, "analyzer.csv"), &csv)) of = litescope_probes(csv, nullptr);
                if (of.empty()) continue;
            }
            its.takes = a.write(seq, name.substr(0, name.size() - kEnding.size()), of, mine, &form, &its.why);
            its.uses = form.uses, its.notes = form.notes;
            std::string why;
            if (its.takes && t.ran) its.ran = a.run(seq, form, taken.samples, &its.run, &why);
        }
        return [this, turn, stamp, on, w, t = std::move(t)]() mutable {
            TrigUi& v = *ui_;
            --v.trying;
            if (turn != v.turn) return;
            v.wave = w, v.wave_of = on, v.wave_stamp = stamp;
            v.tried = std::move(t);
            fill(-1);
            status_.redraw();
        };
    });
}

// ---------------------------------------------------------------- to an analyser

void TrigFeature::write_out(const TrigAnalyser& a) {
    TrigUi& u = *ui_;
    std::vector<TrigSignal> own;
    if (a.key == "vivado") own = signals_of(hdl_tools_.ila_probes());
    else if (std::string csv; fs_read(newest(u.root, "analyzer.csv"), &csv)) own = litescope_probes(csv, nullptr);
    std::vector<TrigSignal> probes = own.empty() ? u.tried.signals : own;
    if (probes.empty()) return status_.notify("Its probes' widths are not known: try it on a capture first (t)", 1);
    TrigForm form;
    std::string why;
    const std::string name = leaf(u.path).substr(0, leaf(u.path).size() - kEnding.size());
    const std::string path = parent_of(u.path) + "/" + name + std::string(a.ending);
    if (!a.write(u.seq, name, probes, !own.empty(), &form, &why)) return status_.notify(cannot(a, why), 1);
    if (!fs_write(path, form.text, &why)) return status_.notify(why, 2);
    docs_.open_file(path);
    status_.notify("Written for " + std::string(a.title) + ": " + leaf(path));
}

void TrigFeature::arm(const TrigAnalyser* a) {
    TrigUi& u = *ui_;
    if (u.armed) return status_.notify("LiteScope waits for its trigger", 1);
    if (!a) {
        std::vector<const TrigAnalyser*> can;
        std::vector<std::string> items;
        for (size_t i = 0; i < trig_analysers().size(); ++i)
            if (i >= u.tried.its.size() || u.tried.its[i].takes || u.tried.its[i].why.empty()) can.push_back(&trig_analysers()[i]), items.emplace_back(trig_analysers()[i].title);
        if (can.empty()) return status_.notify("No analyser can take it: the lines under the rows say why", 1);
        return status_.choose("Arm", std::move(items), [this, can](int i) {
            if (i >= 0) arm(can[static_cast<size_t>(i)]);
        });
    }
    if (const std::vector<std::string> faults = trig_faults(u.seq); !faults.empty()) return status_.notify(faults[0], 1);
    if (a->key == "litescope") return arm_litescope();
    const std::string name = leaf(u.path).substr(0, leaf(u.path).size() - kEnding.size());
    hdl_tools_.ila_run_program(name, u.minutes, [a, name, seq = u.seq](const std::vector<std::pair<std::string, u32>>& probes, std::string* text, std::string* why) {
        TrigForm form;
        if (!a->write(seq, name, signals_of(probes), true, &form, why)) return false;
        *text = std::move(form.text);
        return true;
    });
}

// The script written for LiteScope, run where the project is, by litex_server
// (its address the bus bridge's, where the project has one: regspace.hpp).
void TrigFeature::arm_litescope() {
    if (!status_.hardware_armed("arm LiteScope on the FPGA")) return;
    TrigUi& u = *ui_;
    const std::string name = leaf(u.path).substr(0, leaf(u.path).size() - kEnding.size());
    const std::string csv = newest(u.root, "analyzer.csv"), regs = newest(u.root, "csr.csv");
    std::string text, why;
    if (csv.empty() || !fs_read(csv, &text)) return status_.notify("No analyzer.csv in the project: LiteScope's build writes it (csr_csv=\"analyzer.csv\")", 1);
    if (regs.empty()) return status_.notify("No csr.csv in the project: LiteX's build writes it (--csr-csv csr.csv)", 1);
    TrigForm form;
    const TrigAnalyser& a = *trig_analyser("litescope");
    if (!a.write(u.seq, name, litescope_probes(text, nullptr), true, &form, &why)) return status_.notify(cannot(a, why), 1);
    const std::string dir = project_state(u.root, "litescope"), script = dir + "/" + name + "_litescope.py";
    if (!fs_mkdirs(dir, &why) || !fs_write(script, form.text, &why)) return status_.notify(why, 2);
    u32 n = 1;
    for (const FsEntry& e : fs_list(dir))
        if (e.name.starts_with("capture-")) n = std::max<u32>(n, static_cast<u32>(std::strtoul(e.name.c_str() + 8, nullptr, 10)) + 1);
    char file[32];
    std::snprintf(file, sizeof file, "capture-%03u.vcd", n);
    const std::string out = dir + "/" + file;
    RegConfig config;
    std::string json;
    if (fs_read(u.root + "/.blit/registers.json", &json, 1u << 20)) (void)reg_config_read(json, &config, &why);
    const BridgeKind* k = bridge_kind("litex");
    const bool set = config.bridge.kind == "litex";
    const std::string server = set && !config.bridge.host.empty() ? config.bridge.host : "localhost";
    const int port = set && config.bridge.port ? config.bridge.port : k ? k->port : 1234;
    std::string host, there;
    if (!split_remote(u.root, &host, &there)) host.clear(), there = u.root;
    u.armed = true;
    u.said = "Armed: LiteScope waits for its trigger, " + std::to_string(u.minutes) + " min at most", u.said_error = false;
    fill(-1);
    tasks_.host_run(host, {"python3", there_of(script), there_of(out), "--host", server, "--port", std::to_string(port), "--csr-csv", there_of(regs), "--csv", there_of(csv), "--wait", std::to_string(u.minutes * 60)}, there,
                    [this, out, root = u.root](int status, const std::string&, const std::string& err) {
                        TrigUi& v = *ui_;
                        if (v.root != root) return;
                        v.armed = false;
                        v.said_error = status != 0;
                        if (status) {
                            // (Python's last line says what is wrong.)
                            std::string_view e = str_trim(err);
                            if (const size_t nl = e.rfind('\n'); nl != std::string_view::npos) e = str_trim(e.substr(nl + 1));
                            v.said = "LiteScope: " + (e.empty() ? "python3 ended with status " + std::to_string(status) : std::string(e));
                            return fill(-1);
                        }
                        v.said = "Captured: " + leaf(out);
                        v.on = out;
                        panels_.show_waves(out, true, true);
                        try_on();
                    });
}

// ---------------------------------------------------------------- the tab

void TrigFeature::fill(i64 line) {
    TrigUi& u = *ui_;
    Doc* d = u.doc ? docs_.find_doc(u.doc) : nullptr;
    if (!d) return;
    using Line = TrigUi::Line;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    const auto add = [&](std::string_view s, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += s;
    };
    // (What the cursor is on kept under it.)
    const u64 was = static_cast<u64>(std::max<i64>(0, panels_.tab_cursor_line(u.doc)));
    const Line on = was < u.lines.size() ? u.lines[was] : Line{};
    u.lines.clear();
    const auto nl = [&](Line l = {}) {
        add("\n", 0);
        if (line < 0 && on.kind != Line::kNone && l == on) line = static_cast<i64>(u.lines.size());
        u.lines.push_back(l);
    };
    const auto pad = [](std::string s, size_t w) {
        if (const size_t cells = width_of(s); cells < w) s += std::string(w - cells, ' ');
        return s + "  ";
    };
    const std::string name = leaf(u.path).substr(0, leaf(u.path).size() - kEnding.size());
    d->title = "Trigger: " + name;
    add(name, 3);
    add(" \xC2\xB7 .blit/triggers/" + leaf(u.path), 4);
    nl();
    add("Enter edits a row, \xE2\x86\x90 \xE2\x86\x92 where it goes, o adds one, d deletes, J K move", 4);
    nl();
    add("n adds a state, e renames one, u undoes, U does it again", 4);
    nl();
    add("t what to try it on, c its clock, w writes it out, r arms the analyser", 4);
    nl();
    add(u.said.empty() ? std::string(" ") : u.said, u.said_error ? 2 : 0);
    nl();
    // Its rows.
    size_t states = 5, whens = 9;
    for (const TrigState& s : u.seq.states) {
        states = std::max(states, s.name.size());
        for (const TrigRow& r : s.rows) whens = std::max(whens, static_cast<size_t>(width_of(r.when)));
    }
    whens = std::min<size_t>(whens, 70);
    add(pad("State", states) + pad("When", whens) + "Then", 4);
    nl();
    for (size_t i = 0; i < u.seq.states.size(); ++i) {
        const TrigState& s = u.seq.states[i];
        const auto head = [&](size_t row) { add(pad(row ? std::string() : s.name, states), 3); };
        bool ends = false;
        for (size_t k = 0; k < s.rows.size(); ++k) {
            const TrigRow& r = s.rows[k];
            head(k);
            add(pad(r.any.empty() ? "otherwise" : r.when, whens), r.any.empty() ? 4 : 0);
            const std::string does = trig_does_text(r);
            add(does + (does.empty() ? "" : ", "), 0);
            const bool bad = r.then == TrigRow::kGoto && u.seq.state(r.to) < 0;
            add(r.then == TrigRow::kTrigger ? std::string("trigger") : r.then == TrigRow::kGoto ? "\xE2\x86\x92 " + r.to : std::string("stay"), bad ? 2 : r.then == TrigRow::kStay ? 4 : 3);
            nl({Line::kRow, i, k});
            ends = r.any.empty();
        }
        if (!ends) {
            head(s.rows.size());
            add(pad("otherwise", whens) + "stay", 4);
            nl({Line::kElse, i, s.rows.size()});
        }
    }
    for (const std::string& f : trig_faults(u.seq)) {
        add(f, 2);
        nl();
    }
    nl();
    // What it is tried on, and what came of it.
    const Tried& t = u.tried;
    const size_t wide = 12;
    add(pad("Tried on", wide), 0);
    if (u.on.empty()) add(u.trying ? "" : t.error, 4);
    else add(leaf(u.on), 3), add(t.ran ? " \xC2\xB7 " + std::to_string(t.count) + " " + t.what : std::string(), 4);
    nl({Line::kOn, 0, 0});
    if (!t.samples || !u.seq.clock.empty()) {
        add(pad("Clock", wide), 0);
        add(u.seq.clock.empty() ? std::string("the dump's own") : u.seq.clock, u.seq.clock.empty() ? 4 : 3);
        nl({Line::kClock, 0, 0});
    }
    add(pad("Wait (min)", wide), 0);
    add(std::to_string(u.minutes), 3);
    nl({Line::kWait, 0, 0});
    nl();
    const auto fired = [&](const TrigRun& r) { return r.fired ? "at sample " + std::to_string(r.at) : std::string("never"); };
    if (u.trying) {
        add("Trying it\xE2\x80\xA6", 4);
        nl();
    } else if (!t.ran) {
        if (!u.on.empty()) add("Not tried: " + t.error, 2), nl();
    } else {
        const TrigRun& r = t.run;
        if (r.fired) {
            add("It fires at sample " + std::to_string(r.at) + (t.samples ? std::string() : ", " + t.time_text), 3);
            if (r.again) add(", and " + std::to_string(r.again) + (r.again == 1 ? " more time" : " more times") + " armed again", 4);
        } else {
            add("It never fires: it ends in " + u.seq.states[std::min<size_t>(r.steps.empty() ? 0 : r.steps.back().state, u.seq.states.size() - 1)].name, 2);
        }
        std::string counters;
        for (const auto& [n, v] : r.counters) counters += "  $" + n + " " + std::to_string(v);
        add(counters, 4);
        nl({Line::kFires, 0, 0});
        const size_t from = r.steps.size() > kMostSteps ? r.steps.size() - kMostSteps : 0;
        if (from + r.dropped) add("  " + std::to_string(from + r.dropped) + " steps before these", 4), nl();
        for (size_t i = from; i < r.steps.size(); ++i) {
            add("  " + pad(u.seq.states[std::min<size_t>(r.steps[i].state, u.seq.states.size() - 1)].name, std::max(states, wide - 2)), 0);
            add("from sample " + std::to_string(r.steps[i].sample) + (t.samples ? std::string() : ", " + t.step_texts[i]), 4);
            nl({Line::kStep, i, 0});
        }
    }
    nl();
    size_t titles = 0;
    for (const TrigAnalyser& a : trig_analysers()) titles = std::max(titles, a.title.size());
    for (size_t i = 0; i < trig_analysers().size(); ++i) {
        const TrigAnalyser& a = trig_analysers()[i];
        add(pad(std::string(a.title), titles), 0);
        const Tried::Its none;
        const Tried::Its& its = i < t.its.size() ? t.its[i] : none;
        if (u.trying) add("\xE2\x80\xA6", 4);
        else if (its.takes) {
            add(its.uses, 0);
            // (Where what it is given fires, if that is somewhere else.)
            if (its.ran) {
                const bool same = its.run.fired == t.run.fired && its.run.at == t.run.at;
                add(same ? ", the same there" : ", but there " + (its.run.fired ? "it fires " : std::string("it ")) + fired(its.run) + (its.run.fired ? "" : " fires"), same ? 4 : 2);
            }
        } else if (its.why.empty()) add("not known until it is tried", 4);
        else add(cannot(a, its.why).substr(a.title.size() + 1), 2);
        nl({Line::kAnalyser, i, 0});
        if (u.trying) continue;
        for (const std::string& n : its.notes) add(pad({}, titles) + n, 4), nl();
    }
    if (!t.signals.empty() && !u.trying) {
        // (Without the scope that all of them are in.)
        std::string_view in = std::string_view(t.signals[0].name).substr(0, t.signals[0].name.rfind('.') + 1);
        for (const TrigSignal& s : t.signals)
            while (!in.empty() && !s.name.starts_with(in)) in = in.substr(0, in.substr(0, in.size() - 1).rfind('.') + 1);
        std::string some;
        size_t n = 0;
        for (; n < t.signals.size() && n < 12; ++n) some += (n ? ", " : "") + std::string(trig_bare(t.signals[n].name).substr(in.size())) + (t.signals[n].width > 1 ? " (" + std::to_string(t.signals[n].width) + ")" : "");
        if (n < t.signals.size()) some += " and " + std::to_string(t.signals.size() - n) + " more";
        nl();
        add("Signals there: " + some, 4);
        nl();
    }
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), line, 0);
}

bool TrigFeature::key(const SDL_KeyboardEvent& k) {
    TrigUi& u = *ui_;
    if (!u.doc || docs_.front_id() != u.doc || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) || !panels_.view_keys() || u.path.empty()) return false;
    using Line = TrigUi::Line;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const u64 at = docs_.front_cursor_line();
    const Line l = at < u.lines.size() ? u.lines[at] : Line{};
    const bool row = l.kind == Line::kRow, rows = row || l.kind == Line::kElse;
    const auto goes = [&](u64 time) {
        u.go = u.on, u.go_time = time, u.go_until = now_ns() + 30'000'000'000ull;
        panels_.show_waves(u.on, true, false);
    };
    const auto took = [&] { return panels_.key_taken(), true; };
    if (shift) {
        if ((k.key == SDLK_J || k.key == SDLK_K) && row) {
            took();
            const size_t n = u.seq.states[l.state].rows.size(), to = k.key == SDLK_J ? l.row + 1 : l.row - 1;
            if (to < n) (void)change([&](TrigSequence& s) { std::swap(s.states[l.state].rows[l.row], s.states[l.state].rows[to]); }, static_cast<i64>(l.state), static_cast<i64>(to));
            return true;
        }
        if (k.key == SDLK_U) return took(), step(&u.redo, &u.undo, "Nothing to redo"), true;
        return false;
    }
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            switch (l.kind) {
                case Line::kRow: return took(), edit_row(l.state, l.row, false, trig_row_text(u.seq.states[l.state].rows[l.row])), true;
                case Line::kElse: return took(), edit_row(l.state, l.row, true, u.seq.states[l.state].rows.empty() ? "if " : "else "), true;
                case Line::kOn: return took(), choose_dump(), true;
                case Line::kClock: break;
                case Line::kWait:
                    took();
                    status_.ask("Minutes to wait for the trigger", std::to_string(u.minutes), [this](const std::string& v) {
                        char* end = nullptr;
                        const unsigned long n = std::strtoul(v.c_str(), &end, 10);
                        if (v.empty() || *end || !n || n > 10'000) return status_.notify("Not a number of minutes: " + v, 1);
                        ui_->minutes = static_cast<u32>(n);
                        fill(-1);
                    });
                    return true;
                case Line::kFires:
                    if (!u.tried.run.fired) return false;
                    return took(), goes(u.tried.time), true;
                case Line::kStep:
                    if (l.state >= u.tried.step_times.size()) return false;
                    return took(), goes(u.tried.step_times[l.state]), true;
                case Line::kAnalyser: return took(), write_out(trig_analysers()[l.state]), true;
                default: return false;
            }
            [[fallthrough]];
        case SDLK_C:
            took();
            status_.ask("The clock whose rising edges are the samples (empty: the dump's own)", u.seq.clock, [this](const std::string& v) {
                (void)change([&](TrigSequence& s) { s.clock = std::string(str_trim(v)); });
            });
            return true;
        case SDLK_LEFT:
        case SDLK_RIGHT:
        case SDLK_H:
        case SDLK_L: {
            if (!row) return false;
            took();
            // Stay, each state, trigger: round and round.
            const int by = k.key == SDLK_LEFT || k.key == SDLK_H ? -1 : 1;
            (void)change(
                [&](TrigSequence& s) {
                    TrigRow& r = s.states[l.state].rows[l.row];
                    const int n = static_cast<int>(s.states.size()) + 2;
                    const int now = r.then == TrigRow::kStay ? 0 : r.then == TrigRow::kTrigger ? n - 1 : s.state(r.to) + 1;
                    int to = (now + by + n) % n;
                    if (to == static_cast<int>(l.state) + 1) to = (to + by + n) % n;  // (itself: a stay)
                    r.then = to == 0 ? TrigRow::kStay : to == n - 1 ? TrigRow::kTrigger : TrigRow::kGoto;
                    r.to = r.then == TrigRow::kGoto ? s.states[static_cast<size_t>(to) - 1].name : std::string();
                },
                static_cast<i64>(l.state), static_cast<i64>(l.row));
            return true;
        }
        case SDLK_O:
            if (!rows) return false;
            // (Before an else, which is the last.)
            return took(), edit_row(l.state, row && !u.seq.states[l.state].rows[l.row].any.empty() ? l.row + 1 : l.row, true, "if "), true;
        case SDLK_N: return took(), ask_state(-1, {}), true;
        case SDLK_E:
            if (!rows) return false;
            return took(), ask_state(static_cast<i64>(l.state), u.seq.states[l.state].name), true;
        case SDLK_D:
            if (!rows) return false;
            took();
            if (!row && !u.seq.states[l.state].rows.empty()) return true;  // (what is not written is not deleted)
            if (!row && u.seq.states.size() == 1) return status_.notify("A sequence has a state at least", 1), true;
            (void)change(
                [&](TrigSequence& s) {
                    if (row) s.states[l.state].rows.erase(s.states[l.state].rows.begin() + static_cast<i64>(l.row));
                    else s.states.erase(s.states.begin() + static_cast<i64>(l.state));
                },
                static_cast<i64>(l.state) - (row || l.state + 1 < u.seq.states.size() ? 0 : 1), static_cast<i64>(l.row));
            return true;
        case SDLK_U: return took(), step(&u.undo, &u.redo, "Nothing to undo"), true;
        case SDLK_T: return took(), choose_dump(), true;
        case SDLK_W: {
            took();
            if (l.kind == Line::kAnalyser) return write_out(trig_analysers()[l.state]), true;
            std::vector<std::string> items;
            for (const TrigAnalyser& a : trig_analysers()) items.emplace_back(a.title);
            status_.choose("Write it out for", std::move(items), [this](int i) {
                if (i >= 0) write_out(trig_analysers()[static_cast<size_t>(i)]);
            });
            return true;
        }
        case SDLK_R: return took(), arm(l.kind == Line::kAnalyser ? &trig_analysers()[l.state] : nullptr), true;
        default: return false;
    }
}

// A place in the waves, gone to once their tab has read them.
void TrigFeature::tick() {
    TrigUi& u = *ui_;
    if (u.go.empty()) return;
    if (now_ns() > u.go_until) return u.go.clear();
    for (WaveView* v : hdl_tools_.wave_views(false))
        if (WaveTabs::path(*v) == u.go && WaveTabs::shown(*v) && WaveTabs::set_cursor_time(*v, u.go_time)) {
            u.go.clear();
            return status_.redraw();
        }
}

bool TrigFeature::busy() const { return ui_->trying || ui_->armed || !ui_->go.empty(); }

std::string TrigFeature::dump() const {
    if (!ui_->doc || !docs_.find_doc(ui_->doc)) return "no tab";
    std::string t = panels_.tab_text(ui_->doc);
    for (size_t at = 0; (at = t.find('\n', at)) != std::string::npos;) t.replace(at, 1, " | ");
    return t;
}

}  // namespace blit
