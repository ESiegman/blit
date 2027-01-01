// The ILA tab (native-fpga.md 4, ila.hpp): an ILA in the FPGA on the
// board, through Vivado's Tcl session (started if none is running). Its
// probes (the project's newest .ltx as the probes file), a row each with
// its trigger condition: Left and Right (h, l) step the operator, Enter
// types the value; the samples, windows, trigger position and how long to
// wait, Enter to type each. r arms it and waits for the trigger, t
// captures at once, p programs the FPGA with the .bit beside the probes
// file, R reads it all again. Each capture is written in Vivado's CSV form
// in the ila folder blit keeps for the project (project_state) and opened in a wave tab (the cursor
// at the trigger); the captures are listed under the form, Enter opening
// one. Every change is sent to Vivado as it is made, and what Vivado has
// is shown: the form is the ILA's own.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>

#include "appila.hpp"
#include "doc.hpp"
#include "grid.hpp"
#include "strutil.hpp"
#include "fsio.hpp"
#include "ila.hpp"
#include "remote.hpp"
#include "simrun.hpp"
#include "tclsession.hpp"
#include "vim.hpp"

namespace blit {

namespace {

bool is_ltx(std::string_view name) { return name.ends_with(".ltx"); }
bool is_bit(std::string_view name) { return name.ends_with(".bit"); }

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

// A path as Vivado on its machine names it (without ssh://host).
std::string there_of(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

// When a capture was made: the time, and before today its date first.
std::string when_text(std::time_t at) {
    const std::time_t now = std::time(nullptr);
    std::tm t{}, today{};
    localtime_r(&at, &t);
    localtime_r(&now, &today);
    char b[32];
    const bool same = t.tm_year == today.tm_year && t.tm_yday == today.tm_yday;
    std::strftime(b, sizeof b, same ? "%H:%M:%S" : "%Y-%m-%d %H:%M:%S", &t);
    return b;
}

}  // namespace

struct IlaFeature::IlaUi {
    u64 doc = 0;
    std::string root, ltx, bit;  // the project, and its probes file and bitstream
    IlaState st;
    bool have = false;
    enum Busy : u8 { kIdle, kReading, kSetting, kWaiting, kProgramming, kLent } busy = kIdle;
    bool connected = false;  // Vivado has the cable open for it
    bool reached = false;    // (and the FPGA answered on it)
    u64 since_ns = 0;  // (when the wait for the trigger started)
    i64 shown_s = -1;
    u32 wait_minutes = 1;
    std::string said;  // the last outcome: a capture written, or Vivado's error
    bool said_error = false;
    std::vector<std::pair<std::string, std::string>> captures;  // (path, when), newest first
    // The tab's lines.
    u64 first_probe = 0, first_setting = 0, first_capture = 0, status_line = 0, first_vio = 0;
    bool placed = false;  // (the cursor put on the first probe, once there were probes)
    bool to_vio = false;  // (shown for its VIO: the cursor put on the first VIO probe)
};

namespace {
constexpr const char* kSettings[] = {"Samples", "Windows", "Trigger at", "Wait (min)"};
}

// Vivado's hardware session holds the FPGA's cable from its first read on:
// whatever programs the FPGA has it closed (once the trigger waited for has
// come, or its time is up: Vivado takes one command at a time), and opened
// again after.
IlaFeature::IlaFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, HdlAccess& hdl_tools, DeviceAccess& devices)
    : docs_(docs), panels_(panels), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), devices_(devices) {
    devices_.devices().holder({
        .name = "ila",
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                if (ui_ && ui_->connected && hdl_tools_.tcl_vivado_there()) out.push_back(claim());
                return out;
            },
        .let_go = [this](const DeviceClaim&, std::function<void(std::string)> gone) { let_go(std::move(gone)); },
        .take_back =
            [this](const DeviceClaim&, const DeviceLeft&) {
                if (!ui_ || ui_->busy != IlaUi::kLent) return;
                ui_->busy = IlaUi::kIdle;
                if (hdl_tools_.tcl_vivado_there()) read(true);
                else fill(-1);
            },
    });
}

DeviceClaim IlaFeature::claim() const {
    DeviceClaim c;
    c.device.host = device_host(ui_->root);
    c.device.kind = "ftdi";  // (as probes.cpp's table has a Digilent or an FPGA board's cable)
    c.device.serial = ila_target_serial(ui_->st.target);
    c.part = DevicePart::kDebug;
    c.what = "the ILA in Vivado";
    return c;
}

void IlaFeature::let_go(std::function<void(std::string why)> gone) {
    if (!ui_ || !ui_->connected) return gone({});
    IlaUi& u = *ui_;
    if (u.busy == IlaUi::kWaiting)
        status_.notify("The cable is needed: Vivado lets go of it once the ILA's trigger comes, or after its " + std::to_string(u.wait_minutes) + " min");
    u.connected = false;
    u.busy = IlaUi::kLent;
    fill(-1);
    // (No answer but that it has: a session that has ended has let go too.)
    hdl_tools_.tcl_send(ila_release_tcl(), [this, gone](const TclEvent&) {
        if (ui_) ui_->busy = IlaUi::kLent, fill(-1);  // (a capture's end, meanwhile, said it was idle)
        gone({});
    });
}

bool IlaFeature::taken() {
    if (ui_->busy == IlaUi::kWaiting) return status_.notify("Waiting for the trigger", 1), true;
    if (ui_->busy == IlaUi::kLent) return status_.notify("The cable is in use: the ILA is read again after that", 1), true;
    return false;
}

// "Show the ILA": the tab, the session, and the ILA read.
void IlaFeature::show(bool vio, std::function<void(bool ok)> then) {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open a folder first", 1);
    project(*root);
    IlaUi& u = *ui_;
    if (vio) u.to_vio = true, u.placed = false;
    // (The captures kept in the project.)
    u.captures.clear();
    const std::string ila = project_state(u.root, "ila");
    std::vector<FsEntry> kept = fs_list(ila);
    std::ranges::sort(kept, [](const FsEntry& a, const FsEntry& b) { return a.name > b.name; });
    for (const FsEntry& e : kept)
        if (!e.dir && e.name.ends_with(".csv")) {
            const i64 at = file_stamp(ila + "/" + e.name);
            u.captures.emplace_back(ila + "/" + e.name, at > 0 ? when_text(static_cast<std::time_t>(at / 1'000'000'000)) : std::string());
        }
    Doc* d = panels_.view_open(&u.doc, "ILA");
    d->no_numbers = true;
    fill(-1);
    if (!hdl_tools_.tcl_vivado()) return;
    docs_.show_doc(u.doc);  // (the ILA tab in front again, with the keyboard)
    read(true, std::move(then));
}

std::vector<TrigSignal> IlaFeature::probes() const {
    std::vector<TrigSignal> out;
    const std::string* root = workspace_.open_folder();
    if (ui_ && ui_->have && root && *root == ui_->root)
        for (const IlaProbe& p : ui_->st.probes)
            if (!p.compare.empty()) out.push_back({p.name, p.width, p.comparators});
    return out;
}

void IlaFeature::run_program(const std::string& name, u32 minutes, Program make, std::function<void(const std::string& capture)> done) {
    if (!status_.hardware_armed("set the ILA's trigger on the FPGA")) return;
    if (ui_ && taken()) return;
    show(false, [this, name, minutes, make = std::move(make), done = std::move(done)](bool ok) {
        if (!ok || !ui_) return;
        IlaUi& u = *ui_;
        if (u.st.ila.empty()) return;  // (said: there is none in the design)
        std::string text, why;
        const std::string dir = project_state(u.root, "ila"), path = dir + "/" + name + ".tsm";
        if (!make(probes(), &text, &why) || !fs_mkdirs(dir, &why) || !fs_write(path, text, &why)) {
            u.said = name + ": " + why, u.said_error = true;
            return fill(-1);
        }
        u.wait_minutes = std::max(1u, minutes);
        capture(false, path, done);
    });
}

// The project it is for, and its probes file and bitstream as they are now.
void IlaFeature::project(const std::string& root) {
    if (!ui_) ui_ = std::make_shared<IlaUi>();
    IlaUi& u = *ui_;
    if (u.root != root) {
        const u64 doc = u.doc;
        u = IlaUi{};
        u.doc = doc;
        u.root = root;
    }
    // (The newest probes file under the project, and the bitstream beside it.)
    std::vector<SimDump> ltx, bits;
    std::string host, there;
    if (split_remote(u.root, &host, &there)) {
        std::string out;
        if (fs_run(u.root, files_written_command(-1, {"*.ltx"}), &out, 20'000)) ltx = sim_find_read(out, -1);
        if (fs_run(u.root, files_written_command(-1, {"*.bit"}), &out, 20'000)) bits = sim_find_read(out, -1);
    } else {
        ltx = files_written_here(u.root, 0, is_ltx);
        bits = files_written_here(u.root, 0, is_bit);
    }
    u.ltx = ltx.empty() ? std::string() : u.root + "/" + ltx.front().path;
    u.bit.clear();
    if (!ltx.empty()) {
        const std::string want = ltx.front().path.substr(0, ltx.front().path.size() - 4) + ".bit";
        for (const SimDump& b : bits)
            if (b.path == want) u.bit = u.root + "/" + b.path;
    }
    if (u.bit.empty() && !bits.empty()) u.bit = u.root + "/" + bits.front().path;
}

void IlaFeature::hw_tcl(const std::string& tcl, std::function<void(bool ok, const std::string& text)> then) {
    const std::string* root = workspace_.open_folder();
    if (!root) return then(false, "Open a folder first");
    if (!ui_ || ui_->root != *root) project(*root);
    if (ui_->busy == IlaUi::kWaiting) return then(false, "Vivado waits for the ILA's trigger");
    if (ui_->busy == IlaUi::kLent) return then(false, "The cable is in use by another tool");
    const bool there = hdl_tools_.tcl_vivado_there();
    if (!there && !hdl_tools_.tcl_vivado()) return then(false, "No Vivado to reach the FPGA with");
    const auto send = [this, tcl, then] {
        hdl_tools_.tcl_send(tcl, [then](const TclEvent& e) { then(e.ok, e.ok ? e.result : "Vivado: " + e.result); });
    };
    if (there && ui_->connected && ui_->reached) return send();
    read(true, [this, send, then](bool ok) { ok ? send() : then(false, ui_ ? ui_->said : std::string()); });
}

// The ILA's state asked of Vivado (connected first: the server, the
// target, the FPGA, the probes file).
void IlaFeature::read(bool connect, std::function<void(bool ok)> then, bool failed) {
    IlaUi& u = *ui_;
    if (u.busy == IlaUi::kLent) return;
    if (connect) {
        if (const std::string who = devices_.devices().in_the_way(claim(), "ila"); !who.empty()) {
            u.said = "The cable is in use: " + who, u.said_error = true;
            fill(-1);
            return then ? then(false) : void();
        }
        u.connected = true, u.reached = false;
    }
    u.busy = IlaUi::kReading;
    fill(-1);
    hdl_tools_.tcl_send(ila_state_tcl(there_of(u.ltx), connect), [this, connect, failed, then = std::move(then)](const TclEvent& e) {
        if (!ui_) return;
        IlaUi& v = *ui_;
        if (connect) v.reached = e.ok;
        if (v.busy != IlaUi::kLent) v.busy = IlaUi::kIdle;
        std::string why;
        const bool have = e.ok && ila_read_state(e.result, &v.st, &why);
        if (have) v.have = true;
        if (failed) {  // (what is said is why the change before it failed)
        } else if (!e.ok) {
            v.said = "Vivado: " + e.result, v.said_error = true;
        } else if (!have) {
            v.said = why, v.said_error = true;
        } else {
            if (v.st.ila.empty() && v.st.vio.empty()) v.said = "No ILA or VIO in the design the FPGA has" + std::string(v.bit.empty() ? "" : " (p programs it with " + leaf(v.bit) + ")"), v.said_error = true;
            else if (v.said_error) v.said.clear(), v.said_error = false;
        }
        fill(-1);
        if (then) then(e.ok);
    });
}

// A change sent to Vivado (a probe's condition, a setting), then the state read again.
void IlaFeature::send_set(const std::string& tcl) {
    if (!status_.hardware_armed("set the ILA's trigger on the FPGA")) return;
    IlaUi& u = *ui_;
    if (taken()) return;
    u.busy = IlaUi::kSetting;
    hdl_tools_.tcl_send("set ::blit_i [lindex [get_hw_ilas -quiet -of_objects [current_hw_device]] 0]; " + tcl, [this](const TclEvent& e) {
        if (!ui_) return;
        if (ui_->busy != IlaUi::kLent) ui_->busy = IlaUi::kIdle;
        if (!e.ok) ui_->said = "Vivado: " + e.result, ui_->said_error = true;
        read(false, {}, !e.ok);
    });
}

// Armed (r), or captured at once (t): the capture written and opened.
void IlaFeature::capture(bool now, const std::string& program, std::function<void(const std::string& capture)> done) {
    IlaUi& u = *ui_;
    if (taken()) return;
    if (!u.have || u.st.ila.empty()) return status_.notify("No ILA to capture with", 1);
    u32 n = 1;
    for (const auto& [path, when] : u.captures) {
        const std::string l = leaf(path);
        if (l.starts_with("capture-")) n = std::max<u32>(n, static_cast<u32>(std::strtoul(l.c_str() + 8, nullptr, 10)) + 1);
    }
    char name[32];
    std::snprintf(name, sizeof name, "capture-%03u.csv", n);
    const std::string path = project_state(u.root, "ila") + "/" + name;
    std::string err;
    if (!fs_mkdirs(project_state(u.root, "ila"), &err)) return status_.notify(err, 1);
    u.busy = IlaUi::kWaiting;
    u.since_ns = now_ns();
    u.shown_s = 0;
    u.said.clear(), u.said_error = false;
    fill(-1);
    // (Its basic trigger, the tab's own, unless a program is what it waits with.)
    const std::string mode =
        program.empty()
            ? "if {![catch {get_property CONTROL.TRIGGER_MODE $::blit_i} ::blit_m] && $::blit_m eq \"ADVANCED_ONLY\"} {set_property CONTROL.TRIGGER_MODE BASIC_ONLY $::blit_i}; "
            : "if {![catch {get_property STATIC.IS_ADVANCED_TRIGGER_MODE_SUPPORTED $::blit_i} ::blit_m] && !$::blit_m} {error {this ILA has no trigger state machine: build it with C_ADV_TRIGGER true (the IP's Advanced Trigger)}}; "
              "set_property CONTROL.TRIGGER_MODE ADVANCED_ONLY $::blit_i; set_property CONTROL.TSM_FILE " + tcl_quote(there_of(program)) + " $::blit_i; ";
    const std::string cmd = "set ::blit_i [lindex [get_hw_ilas -quiet -of_objects [current_hw_device]] 0]; " + mode + "run_hw_ila " + std::string(now ? "-trigger_now " : "") +
                            "$::blit_i; if {[catch {wait_on_hw_ila -timeout " + std::to_string(u.wait_minutes) + " $::blit_i} ::blit_e]} {error \"no trigger: $::blit_e\"}; "
                            "set ::blit_d [upload_hw_ila_data $::blit_i]; write_hw_ila_data -force -csv_file " +
                            tcl_quote(there_of(path)) + " $::blit_d; set ::blit_d";
    hdl_tools_.tcl_send(cmd, [this, path, done = std::move(done)](const TclEvent& e) {
        if (!ui_) return;
        IlaUi& v = *ui_;
        if (v.busy != IlaUi::kLent) v.busy = IlaUi::kIdle;
        if (!e.ok) {
            v.said = "Vivado: " + e.result, v.said_error = true;
            fill(-1);
            return;
        }
        v.captures.insert(v.captures.begin(), {path, when_text(std::time(nullptr))});
        v.said = "Captured: " + leaf(path), v.said_error = false;
        fill(-1);
        panels_.show_waves(path, true, true);  // (an ILA capture's cursor goes to its trigger)
        if (done) done(path);
    });
}

// p: the FPGA programmed with the bitstream beside the probes file (its
// configuration memory: a power cycle brings back what the board's flash has).
void IlaFeature::program() {
    if (!status_.hardware_armed("program the FPGA")) return;
    IlaUi& u = *ui_;
    if (taken()) return;
    if (u.bit.empty()) return status_.notify("No bitstream (.bit) in the project", 1);
    u.busy = IlaUi::kProgramming;
    fill(-1);
    hdl_tools_.tcl_send("set ::blit_v [current_hw_device]; if {$::blit_v eq \"\"} {error {no FPGA: R connects to the board}}; set_property PROGRAM.FILE " + tcl_quote(there_of(u.bit)) + " $::blit_v; program_hw_devices $::blit_v; refresh_hw_device -quiet $::blit_v",
             [this](const TclEvent& e) {
                 if (!ui_) return;
                 IlaUi& v = *ui_;
                 if (v.busy != IlaUi::kLent) v.busy = IlaUi::kIdle;
                 if (!e.ok) v.said = "Vivado: " + e.result, v.said_error = true;
                 else v.said = "Programmed with " + leaf(v.bit), v.said_error = false;
                 read(false, {}, !e.ok);
             });
}

void IlaFeature::fill(i64 line) {
    IlaUi& u = *ui_;
    Doc* d = docs_.find_doc(u.doc);
    if (!d) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    u64 lines = 0;
    auto add = [&](std::string_view s, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += s;
    };
    auto nl = [&] {
        add("\n", 0);
        ++lines;
    };
    auto pad = [](std::string s, size_t w) {
        if (s.size() < w) s += std::string(w - s.size(), ' ');
        return s + "  ";
    };
    const IlaState& s = u.st;
    d->title = s.ila.empty() ? std::string("ILA") : "ILA: " + s.ila;
    add(s.ila.empty() ? std::string("ILA") : s.ila, 3);
    if (!s.device.empty()) add(" \xC2\xB7 " + s.device + (s.part.empty() ? std::string() : " (" + s.part + ")"), 4);
    if (!s.status.empty()) add(" \xC2\xB7 " + s.status, 4);
    nl();
    const std::string ltx = !s.ltx.empty() ? s.ltx : u.ltx;
    add(ltx.empty() ? std::string("No probes file (.ltx)") : "Probes " + leaf(ltx) + (u.bit.empty() ? std::string() : " \xC2\xB7 bitstream " + leaf(u.bit)), 4);
    nl();
    nl();
    size_t wide = 5;
    for (const IlaProbe& p : s.probes) wide = std::max(wide, p.name.size());
    add(pad("Probe", wide) + pad("Bits", 4) + "Trigger", 4);
    nl();
    u.first_probe = lines;
    for (const IlaProbe& p : s.probes) {
        add(pad(p.name, wide) + pad(std::to_string(p.width), 4), 0);
        if (p.compare.empty()) add("data", 4);
        else {
            const IlaCompare c = ila_compare_parse(p.compare, p.width);
            add(ila_compare_shown(c), c.op == IlaOp::kAny ? 4 : 3);
        }
        nl();
    }
    nl();
    u.first_setting = lines;
    const u32 values[] = {s.depth, s.windows, s.position, u.wait_minutes};
    for (size_t i = 0; i < std::size(kSettings); ++i) {
        add(pad(kSettings[i], wide + 6), 0);
        add(i < 3 && !u.have ? std::string("-") : std::to_string(values[i]), 3);
        if (i == 0 && s.windows > 1) add(" (" + std::to_string(s.depth / std::max(1u, s.windows)) + " a window)", 4);
        nl();
    }
    nl();
    // (Each VIO: its inputs as last read, its outputs as set.)
    u.first_vio = lines;
    if (!s.vio.empty()) {
        std::string at;
        for (const VioProbe& p : s.vio) {
            if (p.vio != at) {
                if (!at.empty()) nl();
                at = p.vio;
                add("VIO " + p.vio, 4);
                nl();
                if (&p == &s.vio.front()) u.first_vio = lines;
            }
            add(pad(p.name, wide) + pad(std::to_string(p.width), 4) + pad(p.output ? "out" : "in", 3), 0);
            add(vio_shown(p), p.output ? 3 : 0);
            nl();
        }
        nl();
    }
    u.status_line = lines;
    switch (u.busy) {
        case IlaUi::kReading: add("Reading the ILA\xE2\x80\xA6", 4); break;
        case IlaUi::kSetting: add("Setting\xE2\x80\xA6", 4); break;
        case IlaUi::kProgramming: add("Programming the FPGA\xE2\x80\xA6", 4); break;
        case IlaUi::kWaiting: {
            const u64 secs = (now_ns() - u.since_ns) / 1'000'000'000ull;
            add("Waiting for the trigger \xC2\xB7 " + std::to_string(secs) + " s of " + std::to_string(u.wait_minutes) + " min", 3);
            break;
        }
        case IlaUi::kLent: add("The cable is lent to another tool: read again after it", 4); break;
        case IlaUi::kIdle: add(u.said.empty() ? std::string(" ") : u.said, u.said_error ? 2 : 4); break;
    }
    nl();
    nl();
    add("Captures", 4);
    nl();
    u.first_capture = lines;
    for (const auto& [path, when] : u.captures) {
        add(pad(leaf(path), 18), 0);
        add(when, 4);
        nl();
    }
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    // (A first fill: the cursor on the first probe.)
    if (line < 0 && !u.placed && u.to_vio && !s.vio.empty()) line = static_cast<i64>(u.first_vio), u.placed = true, u.to_vio = false;
    if (line < 0 && !u.placed && !u.to_vio && !s.probes.empty()) line = static_cast<i64>(u.first_probe), u.placed = true;
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), line, 0);
    u.shown_s = u.busy == IlaUi::kWaiting ? static_cast<i64>((now_ns() - u.since_ns) / 1'000'000'000ull) : -1;
}

bool IlaFeature::doc(const Doc& d) const { return ui_ && ui_->doc && d.id == ui_->doc; }

// While it waits for the trigger: the next second, to show it.
int IlaFeature::wait_ms() const {
    if (!ui_ || ui_->busy != IlaUi::kWaiting) return -1;
    const u64 ran = now_ns() - ui_->since_ns;
    if (static_cast<i64>(ran / 1'000'000'000ull) != ui_->shown_s) return 0;
    return static_cast<int>((1'000'000'000ull - ran % 1'000'000'000ull) / 1'000'000ull) + 1;
}

void IlaFeature::tick() {
    if (wait_ms() != 0) return;
    fill(-1);
    status_.redraw();
}

// Keys in the tab: on a probe Left, Right (h, l) and Enter; on a setting
// Enter; on a capture Enter; anywhere r, t, p and R.
bool IlaFeature::key(const SDL_KeyboardEvent& k) {
    if (!docs_.front_doc() || !doc(*docs_.front_doc()) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    if (!panels_.view_keys()) return false;
    IlaUi& u = *ui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const u64 line = docs_.front_cursor_line();
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    const IlaState& s = u.st;
    if (shift) {
        if (k.key != SDLK_R) return false;
        panels_.key_taken();
        if (!taken()) read(true);
        return true;
    }
    if (line >= u.first_probe && line < u.first_probe + s.probes.size()) {
        const IlaProbe& p = s.probes[line - u.first_probe];
        const int by = k.key == SDLK_LEFT || k.key == SDLK_H ? -1 : k.key == SDLK_RIGHT || k.key == SDLK_L ? 1 : 0;
        if ((by || enter) && p.compare.empty()) {
            panels_.key_taken();
            status_.notify(p.name + " is a probe for data only, not the trigger", 1);
            return true;
        }
        const std::string set = "set_property TRIGGER_COMPARE_VALUE ";
        const std::string of = " [get_hw_probes " + tcl_quote(p.name) + " -of_objects $::blit_i]";
        if (by) {
            panels_.key_taken();
            IlaCompare c = ila_compare_parse(p.compare, p.width);
            const bool was_value = c.op <= IlaOp::kGtEq;
            c.op = ila_op_step(c.op, p.width, by);
            if (c.op <= IlaOp::kGtEq && !was_value) c.radix = 'h', c.value = "0";
            send_set(set + ila_compare_text(c) + of);
            return true;
        }
        if (enter) {
            panels_.key_taken();
            const IlaCompare c = ila_compare_parse(p.compare, p.width);
            status_.ask(p.name + (c.op <= IlaOp::kGtEq ? " " + ila_compare_shown(c).substr(0, ila_compare_shown(c).find(' ')) : std::string(" ==")), {},
                        [this, name = p.name, compare = p.compare, width = p.width, set, of](const std::string& v) -> std::string {
                            if (!ui_) return {};
                            IlaCompare typed = ila_compare_parse(compare, width);
                            std::string why;
                            if (!ila_value_typed(v, &typed, &why)) return why;
                            send_set(set + ila_compare_text(typed) + of);
                            return {};
                        });
            return true;
        }
    }
    if (enter && line >= u.first_setting && line < u.first_setting + std::size(kSettings)) {
        panels_.key_taken();
        const size_t i = line - u.first_setting;
        const u32 now[] = {s.depth, s.windows, s.position, u.wait_minutes};
        status_.ask(kSettings[i] + std::string(" (") + std::to_string(now[i]) + ")", {}, [this, i](const std::string& v) -> std::string {
            if (!ui_) return {};
            char* end = nullptr;
            const unsigned long n = std::strtoul(v.c_str(), &end, 10);
            if (v.empty() || (end && *end)) return "Not a number: " + v;
            if (i == 3) {
                ui_->wait_minutes = static_cast<u32>(std::max(1ul, n));
                return fill(-1), std::string();
            }
            static constexpr const char* kProps[] = {"CONTROL.DATA_DEPTH", "CONTROL.WINDOW_COUNT", "CONTROL.TRIGGER_POSITION"};
            send_set("set_property " + std::string(kProps[i]) + " " + std::to_string(n) + " $::blit_i");
            return {};
        });
        return true;
    }
    // (A VIO's line: Enter on an output types its value, a one-bit one
    // flipped; on an input, the inputs read again.)
    if (enter && !s.vio.empty() && line >= u.first_vio) {
        size_t row = u.first_vio, i = 0;
        for (; i < s.vio.size(); ++i, ++row) {
            if (i > 0 && s.vio[i].vio != s.vio[i - 1].vio) row += 2;  // (a blank line, the next VIO's heading)
            if (row == line) break;
        }
        if (i < s.vio.size()) {
            panels_.key_taken();
            const VioProbe& p = s.vio[i];
            if (!p.output) {
                read(false);
                return true;
            }
            std::string why;
            if (p.width == 1) {
                const bool on = p.value == "1";
                const std::string tcl = vio_set_tcl(p, on ? "0b0" : "0b1", &why);
                if (tcl.empty()) return status_.notify(why, 1), true;
                send_set(tcl);
                return true;
            }
            status_.ask(p.name + " = (now " + vio_shown(p) + ")", {}, [this, p](const std::string& v) -> std::string {
                if (!ui_) return {};
                std::string bad;
                const std::string tcl = vio_set_tcl(p, v, &bad);
                if (tcl.empty()) return bad;
                send_set(tcl);
                return {};
            });
            return true;
        }
    }
    if (enter && line >= u.first_capture && line < u.first_capture + u.captures.size()) {
        panels_.key_taken();
        panels_.show_waves(u.captures[line - u.first_capture].first, true, false);
        return true;
    }
    switch (k.key) {
        case SDLK_R: panels_.key_taken(); capture(false); return true;
        case SDLK_T: panels_.key_taken(); capture(true); return true;
        case SDLK_P: panels_.key_taken(); program(); return true;
        default: return false;
    }
}

bool IlaFeature::busy() const { return ui_ && ui_->busy != IlaUi::kIdle && ui_->busy != IlaUi::kLent; }

std::string IlaFeature::dump() {
    if (!ui_) return "no ILA";
    const Doc* d = docs_.find_doc(ui_->doc);
    if (!d) return "no tab";
    std::string t = d->title + " | " + d->ed.buf.text(0, d->ed.buf.size());
    for (size_t at = 0; (at = t.find('\n', at)) != std::string::npos;) t.replace(at, 1, " | ");
    return t;
}

}  // namespace blit
