// Serial monitors: "Open a serial port…" lists the ports of the USB
// devices plugged in here (named as the probe picker names them, probes.cpp;
// on Linux each with its /dev/serial/by-id name, which the tab opens it
// by), and on a project on another machine that machine's first (listed by
// blit's agent there, blit-agent --usb, and opened by it: pump.hpp), or
// takes a path typed (on the project's machine; ssh://host/dev/... names one); "Open the board's serial monitor" opens the
// port of the board of the run configuration the Run button runs, at its
// speed, in one step. The tab is a terminal whose program is the device
// (appterm.cpp, serialtab.hpp). The commands here act on the serial tab in
// front, else the one on show, else the only one open. Flashing lets go of
// the board's port while its tool runs, and gives it back after
// (release and reclaim, called by appflash.cpp). Crash dumps
// in what a port sends are decoded in place, with its board's ELF
// (open; appterm.cpp's SerialCrash), and are problems.
#include <SDL3/SDL.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <ctime>

#include "amount.hpp"
#include "appserial.hpp"
#include "build.hpp"
#include "crashscan.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "linepace.hpp"
#include "linktab.hpp"
#include "paintnote.hpp"
#include "plotcsv.hpp"
#include "portrows.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "seqtrace.hpp"
#include "serialtab.hpp"
#include "streamplot.hpp"
#include "strutil.hpp"
#include "termtabs.hpp"
#include "uipaint.hpp"
#include "usb.hpp"

namespace blit {

namespace {

std::string base_name(const std::string& path) { return std::string(path_base(path)); }

// The speeds a find box offers (typed values are taken too): the common
// ones, ESP8266's boot ROM's 74880, and the fast ones bridges reach.
constexpr u32 kSpeeds[] = {300, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 74880, 115200, 230400, 250000, 460800, 500000, 921600, 1000000, 1500000, 2000000, 3000000};
constexpr const char* kFramings[] = {"8N1", "8E1", "8O1", "8N2", "7E1", "7O1", "7N1"};
constexpr const char* kFlows[] = {"No flow control", "RTS/CTS flow control", "XON/XOFF flow control"};

}  // namespace

struct SerialFeature::SerialUi {
    bool busy = false;
    std::vector<PortRow> rows;  // the last listing's, for the tests
    // The docked picker (the Serial button with no board's port to open):
    // the ports listed for it, the one chosen, the speed, and where its
    // parts were drawn.
    bool dock = false, for_dock = false;
    std::vector<PortRow> dock_rows;
    int dock_sel = 0;
    u32 dock_baud = 0;
    struct Spot {
        int x0, y0, x1, y1;
        int kind;  // 0 a port (arg), 1 a speed (arg), 2 Open, 3 Rescan, 4 hide, 5 a path typed
        int arg;
    };
    std::vector<Spot> spots;
    // The part under the mouse, by what it is (spots are listed again at each
    // frame, in which it is drawn lit), and the one last drawn so.
    struct Part {
        int kind = -1, arg = 0;
        bool operator==(const Part&) const = default;
    };
    Part hover, lit;
};

namespace {

// A tab's serial port, its stream (a serial port's or a board stream's),
// its board stream (null: it is none).
std::shared_ptr<SerialTab> serial_of(const Doc& d) { return d.term ? TermTabs::serial(*d.term) : nullptr; }
std::shared_ptr<StreamTab> stream_of(const Doc& d) { return d.term ? TermTabs::stream(*d.term) : nullptr; }
std::shared_ptr<LinkTab> link_of(const Doc& d) { return d.term ? TermTabs::link(*d.term) : nullptr; }

}  // namespace

// An open one's tab shown, with the keyboard; one that let go of its port
// (the Devices tab's x) has it back, at once or when it is free.
void SerialFeature::show(u64 doc) {
    terms_.tab_show_docked(doc, true);
    const std::shared_ptr<SerialTab> s = tab_of(doc);
    if (!s || !s->released()) return;
    DeviceClaim c = claim_of(s->id(), s->device());
    c.holder = "serial";
    c.key = doc;
    devices_.devices().forget("serial", doc);
    devices_.devices().wait(std::move(c));
}

// ---------------------------------------------------------------- opening one

void SerialFeature::pick() {
    if (!serialui_) serialui_ = std::make_shared<SerialUi>();
    SerialUi& u = *serialui_;
    if (u.busy) return;
    u.busy = true;
    tasks_.job([this, root = workspace_.build_root()](std::stop_token) -> std::function<void()> {
        std::vector<PortRow> rows;
        std::string why, host, there;
        if (split_remote(root, &host, &there)) {  // (the project's machine's first: its agent lists them, as the probe picker's)
            std::vector<UsbDevice> devices;
            if (usb_list_at(root, &devices, &why)) rows = port_rows(devices, host);
        }
        std::vector<PortRow> here = port_rows(usb_list(), {});
        rows.insert(rows.end(), std::make_move_iterator(here.begin()), std::make_move_iterator(here.end()));
        return [this, rows = std::move(rows), why] { listed(rows, why); };
    });
}

namespace {

// The serial tab on that port, if one is open.
Doc* open_on(const std::vector<std::pair<Doc*, std::shared_ptr<SerialTab>>>& tabs, const SerialPortId& id) {
    for (const auto& [d, s] : tabs)
        if (s->is(id.serial, id.path, id.host, id.iface)) return d;
    return nullptr;
}

}  // namespace

// The ports there are (why: another machine's could not be listed): one of them chosen.
void SerialFeature::listed(const std::vector<PortRow>& ports, const std::string& why) {
    SerialUi& u = *serialui_;
    u.busy = false;
    u.rows = ports;
    if (u.for_dock) {  // (the docked picker's: listed there, no box)
        u.for_dock = false;
        u.dock_rows = ports;
        u.dock_sel = std::clamp(u.dock_sel, 0, std::max(0, static_cast<int>(u.dock_rows.size()) - 1));
        status_.redraw();
        return;
    }
    const auto tabs = board_.serial_tabs();
    std::vector<std::string> items;
    for (const PortRow& r : ports) items.push_back(r.text + (open_on(tabs, r.id) ? "  (open)" : ""));
    status_.choose("Serial port", std::move(items), [this, rows = ports](int i) {
        if (i >= 0 && static_cast<size_t>(i) < rows.size()) monitor(rows[static_cast<size_t>(i)].id);
    });
    status_.choose_typed([this](const std::string& typed) {  // (a port that is on no USB device: /dev/ttyAMA0, a path typed)
        std::string path = typed;
        while (!path.empty() && path.back() == ' ') path.pop_back();
        if (path.empty()) return;
        monitor(port_at(path));
    });
    if (!why.empty()) status_.find_ask_footer(why, true);
    else if (ports.empty()) status_.find_ask_footer("No USB serial ports are plugged in; a port's path may be typed", true);
}

void SerialFeature::monitor(const SerialPortId& id) {
    if (Doc* d = open_on(board_.serial_tabs(), id)) return show(d->id);  // (open already: its tab)
    SerialConfig cfg;
    cfg.baud = workspace_.config().serial_baud;
    SerialReturn ret = SerialReturn::kCR;
    serial_return_parse(workspace_.config().serial_line_end, &ret);
    open(id, cfg, ret, nullptr);
}

// A port's path as typed (the picker's, the tests'): ssh://host/dev/ttyACM0
// is one there; a bare path is on the project's machine.
SerialPortId SerialFeature::port_at(const std::string& path) {
    SerialPortId id;
    std::string host, there;
    if (split_remote(path, &host, &there) || split_remote(workspace_.build_root(), &host, &there)) id.host = host;
    if (!split_remote(path, &host, &there)) there = path;
    id.path = there;
    return id;
}

void SerialFeature::settle() {
    if (serialui_) tasks_.settle_until([&] { return !serialui_->busy; }, 30'000);
}

// The board's port (the run configuration's board: its serial.port, else
// the port of the device with its probe's serial number), at its speed.
void SerialFeature::board() {
    if (!workspace_.build_root().empty() && !build_.built_for(workspace_.build_root())) return build_.when_built([this] { board(); });
    const BuildTask* c = build_.board_config();
    if (!c) return dock_show(true);  // (no board's port to open: the docked picker, a port and a speed chosen there)
    if (!c->action.empty()) return board_.firmware_monitor(*c);  // (an ESP-IDF or PlatformIO project's own board: appfirmware.cpp)
    const Board& b = c->board;
    std::string host, there;
    split_remote(workspace_.build_root(), &host, &there);  // (a board on another machine: its port opened there, by blit's agent)
    if (b.port.empty() && b.probe.empty()) return board_.firmware_monitor(*c);  // (the port a board of its chip is on, looked for: appfirmware.cpp)
    // (A boot ROM's serial number names no port: an STM32's DFU ROM has none,
    // and is not there once the board runs what was flashed.)
    if (b.port.empty() && board_boot_rom(b))
        return status_.notify(c->name + "'s board has no serial port (its probe is a boot ROM): Open a serial port… chooses one, and \"serial\": {\"port\": …} in its board keeps it", 1);
    SerialPortId id;
    id.path = b.port;
    id.host = host;
    if (b.port.empty()) id.serial = b.probe;  // (found by the probe's serial number: its first port)
    if (Doc* d = open_on(board_.serial_tabs(), id)) {
        show(d->id);
        return;
    }
    SerialConfig cfg;
    cfg.baud = b.baud > 0 ? static_cast<u32>(b.baud) : workspace_.config().serial_baud;
    SerialReturn ret = SerialReturn::kCR;
    serial_return_parse(workspace_.config().serial_line_end, &ret);
    open(id, cfg, ret, c);
}

// A port chosen from the picker, or typed, is decoded with the board's of
// the run configuration whose port it is, if one is (by its serial.port, or
// its probe's serial number); else with the newest ELF the build made, and
// no patterns of a configuration's.
void SerialFeature::open(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const BuildTask* board) {
    if (!board) board = board_.board_config_on(id);
    // (Its port in use, by a flash or another of blit's tools: the tab waits
    // for it, and opens it once it is free.)
    DeviceClaim c = claim_of(id, {});
    c.holder = "serial";
    const std::string who = devices_.devices().in_the_way(c, "serial");
    c.key = board_.serial_tab_open(id, cfg, ret, board_.crash_options(board), !who.empty());
    if (who.empty() || !c.key) return;
    status_.notify(base_name(id.path.empty() ? id.serial : id.path) + " is in use (" + who + "): it opens once it is free");
    devices_.devices().wait(std::move(c));
}

// ---------------------------------------------------------------- the tab's commands

std::shared_ptr<SerialTab> SerialFeature::here(Doc** doc, bool say) {
    std::shared_ptr<SerialTab> s;
    Doc* at = nullptr;
    if (Doc* front = docs_.front_doc(); front && (s = serial_of(*front))) at = front;
    for (Doc* d : layout_.front_docs())
        if (!s && (s = serial_of(*d))) at = d;
    if (!s) {
        const auto all = board_.serial_tabs();
        if (all.size() == 1) at = all.front().first, s = all.front().second;
    }
    if (!s && say) status_.notify("No serial tab is open");
    if (doc) *doc = at;
    return s;
}

// The stream tab in front (a serial port's or a board stream's), else the
// one on show, else the only one open.
std::shared_ptr<StreamTab> SerialFeature::stream_here(Doc** doc, bool say) {
    std::shared_ptr<StreamTab> s;
    Doc* at = nullptr;
    if (Doc* front = docs_.front_doc(); front && (s = stream_of(*front))) at = front;
    for (Doc* d : layout_.front_docs())
        if (!s && (s = stream_of(*d))) at = d;
    if (!s) {
        const auto serials = board_.serial_tabs();
        const auto links = terms_.term_links();
        if (serials.size() + links.size() == 1) {
            if (!serials.empty()) at = serials.front().first, s = serials.front().second;
            else at = links.front().first, s = links.front().second;
        }
    }
    if (!s && say) status_.notify("No serial or RTT tab is open");
    if (doc) *doc = at;
    return s;
}

void SerialFeature::speed_pick() {
    const std::shared_ptr<SerialTab> s = here();
    if (!s) return;
    const SerialConfig now = s->config();
    std::vector<std::string> items;
    items.push_back(serial_text(now) + "  (now)");  // (first: Enter as it opens changes nothing)
    for (const u32 b : kSpeeds) items.push_back(std::to_string(b));
    for (const char* f : kFramings) items.push_back(f);
    for (const char* f : kFlows) items.push_back(f);
    std::weak_ptr<SerialTab> w = s;
    auto apply = [this, w](const std::string& text) {
        const std::shared_ptr<SerialTab> t = w.lock();
        if (!t) return;
        SerialConfig c = t->config();
        std::string words = text.substr(0, text.find("  ("));
        if (words.ends_with(" flow control")) words.resize(words.size() - 13);
        if (!serial_parse(words, &c)) return status_.refuse("Not a speed or a framing: " + text);
        t->set_config(c);
        terms_.term_sync();
    };
    status_.choose("Speed and framing", items, [items, apply](int i) {
        if (i >= 0 && static_cast<size_t>(i) < items.size()) apply(items[static_cast<size_t>(i)]);
    });
    status_.choose_typed(apply);
}

void SerialFeature::return_pick() {
    const std::shared_ptr<StreamTab> s = stream_here();  // (an RTT channel's too: apprtt.cpp)
    if (!s) return;
    const SerialReturn now = s->return_mode();
    static constexpr SerialReturn kAll[] = {SerialReturn::kCR, SerialReturn::kLF, SerialReturn::kCRLF};
    std::vector<std::string> items;
    for (const SerialReturn r : kAll) items.push_back(std::string(serial_return_name(r)) + (r == now ? "  (now)" : ""));
    std::weak_ptr<StreamTab> w = s;
    status_.choose("Return sends", std::move(items), [this, w](int i) {
        const std::shared_ptr<StreamTab> t = w.lock();
        if (!t || i < 0 || i > 2) return;
        t->set_return(kAll[i]);
        status_.notify(std::string("Return sends ") + serial_return_name(kAll[i]));
    });
}

void SerialFeature::stamps() {
    if (const std::shared_ptr<StreamTab> s = stream_here()) s->set_stamps(!s->stamps());
    status_.redraw();
}

void SerialFeature::sequence() {
    const std::shared_ptr<SerialTab> s = here(nullptr, false);
    if (!s) return status_.notify("Not a serial monitor: open a serial port first", 1);
    const std::vector<SeqBytes> chunks = s->exchange();
    if (chunks.empty()) return status_.notify("Nothing has gone either way on " + s->name() + " yet", 1);
    const std::string name = s->name();
    panels_.open_diagram(seq_page("Serial: sequence",
                               name + " as a sequence diagram",
                               seq_mermaid({"blit", name}, seq_from_bytes(chunks, "blit", name))));
}

void SerialFeature::hex() {
    if (const std::shared_ptr<StreamTab> s = stream_here()) s->set_hex(!s->hex());
    status_.redraw();
}

void SerialFeature::log_pick(bool raw) {
    Doc* sd = nullptr;
    const std::shared_ptr<StreamTab> s = stream_here(&sd);
    if (!s) return;
    // A name of its own beside the project: the port's, and when.
    const time_t now = std::time(nullptr);
    tm t{};
    ::localtime_r(&now, &t);
    char when[32];
    std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", &t);
    std::string dir = workspace_.build_root();
    if (dir.empty() || is_remote(dir)) dir = workspace_.default_workdir();
    std::string name = s->name();
    for (char& c : name)
        if (c == ' ' || c == ':' || c == '/') c = '-';
    const std::string start = dir + (sd && link_of(*sd) ? "/rtt-" : "/serial-") + name + "-" + when + (raw ? ".bin" : ".log");
    std::weak_ptr<StreamTab> w = s;
    status_.ask(raw ? "Log the raw bytes to" : "Log to", start, [this, w, raw](const std::string& typed) -> std::string {
        const std::shared_ptr<StreamTab> tab = w.lock();
        if (!tab || typed.empty()) return {};
        std::string why;
        const std::string path = full_path(typed);
        if (!tab->log_to(path, &why, raw)) return why;
        status_.notify((raw ? "Logging the raw bytes to " : "Logging to ") + path);
        return {};
    });
}

void SerialFeature::log_stop() {
    const std::shared_ptr<StreamTab> s = stream_here();
    if (!s) return;
    const std::string was = s->log_path();
    if (was.empty()) return status_.notify("The tab is not being logged");
    s->log_stop();
    status_.notify("Logged to " + was);
}

// A pattern asked for: the tab's lines that match it lit, and said as they come.
void SerialFeature::watch_pick() {
    const std::shared_ptr<StreamTab> s = stream_here();
    if (!s) return;
    std::weak_ptr<StreamTab> w = s;
    status_.ask("Watch " + s->name() + " for (a text or a pattern)", "", [this, w](const std::string& typed) -> std::string {
        const std::shared_ptr<StreamTab> tab = w.lock();
        if (!tab || typed.empty()) return {};
        std::string why;
        if (!tab->watch(typed, &why)) return why;
        status_.notify("Watching " + tab->name() + " for " + typed);
        status_.redraw();
        return {};
    });
}

void SerialFeature::watch_stop() {
    const std::shared_ptr<StreamTab> s = stream_here();
    if (!s) return;
    const std::vector<std::string> all = s->watched();
    if (all.empty()) return status_.notify("The tab watches for no pattern");
    std::weak_ptr<StreamTab> w = s;
    const auto stop = [this, w](const std::string& pattern) {
        const std::shared_ptr<StreamTab> tab = w.lock();
        if (!tab) return;
        tab->watch_stop(pattern);
        status_.notify("No longer watching for " + pattern);
        status_.redraw();
    };
    if (all.size() == 1) return stop(all.front());
    status_.choose("Stop watching for", all, [all, stop](int i) {
        if (i >= 0 && static_cast<size_t>(i) < all.size()) stop(all[static_cast<size_t>(i)]);
    });
}

// ---------------------------------------------------------------- plots of the numbers in its lines

// The numbers in the lines of the stream tab here plotted: written to a VCD
// in blit's cache as they come, which a wave tab beside it follows (the
// tab shown again if it is plotted already).
void SerialFeature::plot() {
    const std::shared_ptr<StreamTab> s = stream_here();
    if (!s) return;
    if (const std::shared_ptr<StreamPlot> p = s->plot()) return panels_.show_waves(p->path(), false, false);
    std::string dir = cache_dir();
    if (dir.empty()) return status_.notify("No folder to keep the plot in (no HOME)", 1);
    dir += "/numbers";  // (not plots/: the Plots tab's, appplots.cpp)
    std::string why;
    if (!fs_mkdirs(dir, &why)) return status_.notify("Cannot make " + dir + ": " + why, 1);
    std::string name = s->name();
    for (char& c : name)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') c = '-';
    static u32 made = 0;
    // (Its tab titled by its file: "ttyACM9 plot.vcd", one of another plot's or blit's taken, numbered.)
    std::string path = dir + "/" + name + " plot.vcd";
    if (fs_kind(path) != 0) path = dir + "/" + name + " plot " + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
    auto plot = std::make_shared<StreamPlot>(path, name);
    if (!plot->error().empty()) return status_.notify(plot->error(), 1);
    s->set_plot(plot);
    panels_.show_waves(path, false, false);
    status_.notify("Plotting the numbers in the lines of " + s->name());
}

void SerialFeature::plot_stop() {
    const std::shared_ptr<StreamTab> s = stream_here();
    if (!s) return;
    if (!s->plot()) return status_.notify("The tab's numbers are not being plotted");
    s->set_plot(nullptr);
    status_.notify("No longer plotting " + s->name() + " (the plot stays as it is)");
}

void SerialFeature::plot_save() {
    const std::shared_ptr<StreamTab> s = stream_here();
    if (!s) return;
    const std::shared_ptr<StreamPlot> p = s->plot();
    if (!p) return status_.notify("The tab's numbers are not being plotted", 1);
    plot_csv_ask(workspace_, status_, writes_, s->name(), p);
}

// A plot written to since: the wave tab following it told (read on when it is on show).
void SerialFeature::plot_news(const Doc& d) {
    const std::shared_ptr<StreamTab> s = stream_of(d);
    const std::shared_ptr<StreamPlot> p = s ? s->plot() : nullptr;
    if (p && p->take_written()) panels_.waves_changed(p->path());
}

// A file chosen and read whole, given to `send` with the port's tab: "Send a
// file to the serial port…", and the same a line at a time.
void SerialFeature::file_pick(const std::string& what, std::function<void(Doc& to, const std::string& path, std::string bytes)> send) {
    if (!status_.hardware_armed("send a file to the serial port")) return;
    Doc* d = nullptr;
    const std::shared_ptr<SerialTab> s = here(&d);
    if (!s || !d) return;
    std::string start = workspace_.build_root();
    if (start.empty() || is_remote(start)) start = workspace_.default_workdir();
    status_.ask_file(what, start + "/", [this, doc = d->id, send = std::move(send)](const std::string& path) -> std::string {
        Doc* const to = port_doc(doc);
        const std::shared_ptr<SerialTab> port = to ? serial_of(*to) : nullptr;
        if (!port || path.empty()) return {};
        if (is_remote(path)) return "Only a file here can be sent to the port";
        std::string bytes;
        std::string why;
        // (Whole or not at all: the start of a firmware image is worse than none.)
        if (!fs_read_whole(path, &bytes, &why, 64u << 20, {})) return "Cannot send " + path + ": " + why;
        if (!port->is_open()) return status_.notify(base_name(port->id().path) + " is not open", 1), std::string();
        send(*to, path, std::move(bytes));
        return {};
    });
}

// A serial tab's document by its number, one in the hidden terminals' split too.
Doc* SerialFeature::port_doc(u64 doc) {
    if (Doc* d = docs_.find_doc(doc)) return d;
    for (const auto& [d, tab] : board_.serial_tabs())
        if (d->id == doc) return d;
    return nullptr;
}

void SerialFeature::send_pick() {
    file_pick("Send to the port", [this](Doc& to, const std::string& path, const std::string& bytes) {
        terms_.term_send_file(to, bytes);
        status_.notify("Sending " + base_name(path) + " (" + size_text(bytes.size()) + ") to " + base_name(serial_of(to)->device()));
    });
}

// "Send a file to the serial port a line at a time…": each line ended as
// Return is, then the wait typed, or until the prompt typed comes back.
void SerialFeature::send_paced_pick() {
    file_pick("Send to the port, a line at a time", [this](const Doc& to, const std::string& path, const std::string& bytes) {
        if (bytes.find('\0') != std::string::npos) return status_.notify(base_name(path) + " is not a text file: \"Send a file to the serial port\u2026\" sends its bytes as they are", 1);
        if (bytes.empty()) return status_.notify(base_name(path) + " is empty", 1);
        status_.ask("Line wait: ms or prompt", line_wait_, [this, doc = to.id, name = base_name(path), bytes](const std::string& typed) -> std::string {
            LineWait wait;
            if (typed.empty()) return {};
            if (!line_wait_parse(typed, &wait)) return "Not a wait of up to a minute, nor a prompt: " + typed;
            Doc* const at = port_doc(doc);
            const std::shared_ptr<SerialTab> port = at ? serial_of(*at) : nullptr;
            if (!port) return {};
            if (!port->is_open()) return status_.notify(base_name(port->id().path) + " is not open", 1), std::string();
            line_wait_ = typed;
            if (!terms_.term_send_paced(*at, name, bytes, wait)) return status_.notify("A file is being sent to the port already (\"Stop sending the file to the serial port\" ends it)", 1), std::string();
            status_.notify("Sending " + name + " to " + base_name(port->device()) + " a line at a time, each ended with " + serial_return_name(port->return_mode()));
            return {};
        });
    });
}

// The editor's lines to the port, as typed there: each ended as Return is
// (its last too), to the tab "Change what Return sends" and the like act on.
void SerialFeature::send_lines() {
    if (const Doc* front = docs_.front_doc(); !front || front->term || !front->has_own_text())
        return status_.notify("Sending lines is a file's: the tab in front has no text of its own");
    Doc* to = nullptr;
    std::shared_ptr<StreamTab> s = stream_here(&to, false);
    if (!s) s = here(&to, false);
    if (!s || !to) {
        const size_t open = board_.serial_tabs().size() + terms_.term_links().size();
        return status_.notify(open ? "Several serial and RTT tabs are open: show the one to send to in a split" : "No serial or RTT tab is open", 1);
    }
    if (const std::shared_ptr<SerialTab> port = serial_of(*to); port && !port->is_open()) return status_.notify(base_name(port->id().path) + " is not open", 1);
    if (!status_.hardware_armed("send lines to " + s->name())) return;
    std::string text = docs_.front_selection(true);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    if (text.empty()) return status_.notify("Nothing to send: the line is blank");
    const std::string ret = s->return_bytes();
    terms_.term_send(*to, stream_lines(text, ret) + ret);
    if (u64 lo = 0, hi = 0; input_.vim_selected(&lo, &hi)) input_.vim_visual_end();
    const auto lines = std::ranges::count(text, '\n') + 1;
    status_.notify("Sent " + std::to_string(lines) + (lines == 1 ? " line to " : " lines to ") + s->name());
}

void SerialFeature::send_stop() {
    Doc* d = nullptr;
    if (!here(&d) || !d) return;
    const size_t left = terms_.term_file_stop(*d);
    status_.notify(left ? "Stopped sending the file: " + std::to_string(left) + (left == 1 ? " byte" : " bytes") + " of it not sent" : "No file is being sent to the port");
}

void SerialFeature::line(bool dtr) {
    if (!status_.hardware_armed("change the serial port's DTR or RTS line")) return;
    const std::shared_ptr<SerialTab> s = here();
    if (!s) return;
    bool d = true, r = true;
    s->lines(&d, &r);
    if (dtr) s->set_lines(d ? 0 : 1, -1);
    else s->set_lines(-1, r ? 0 : 1);
    terms_.term_sync();
}

void SerialFeature::reset(bool esp) {
    if (!status_.hardware_armed("reset the board through its serial port")) return;
    const std::shared_ptr<SerialTab> s = here();
    if (!s) return;
    if (esp) s->reset_esp();
    else s->reset_arduino();
    terms_.term_sync();
}

void SerialFeature::send_break() {
    if (!status_.hardware_armed("send a break on the serial port")) return;
    if (const std::shared_ptr<SerialTab> s = here()) s->send_break();
    terms_.term_sync();
}

// ---------------------------------------------------------------- its ports, shared (devicedesk.hpp)

// Each serial tab holds its port: a flash of the board on it, or anything
// else that takes the port, has it let go of (once its reader has closed
// it, a second at most) and given back.
SerialFeature::SerialFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                             BoardAccess& board, TermAccess& terms, FrameAccess& frame, LayoutAccess& layout, DeviceAccess& devices, InputAccess& input, WriteAccess& writes)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), board_(board), terms_(terms),
      frame_(frame), layout_(layout), devices_(devices), input_(input), writes_(writes) {
    devices_.devices().holder({
        .name = "serial",
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                for (const auto& [d, s] : board_.serial_tabs()) {
                    if (s->released()) continue;
                    out.push_back(claim_of(s->id(), s->device()));
                    out.back().key = d->id;
                }
                return out;
            },
        .let_go =
            [this](const DeviceClaim& c, const std::function<void(std::string)>& gone) {
                if (const std::shared_ptr<SerialTab> s = tab_of(c.key)) s->release();
                terms_.term_sync();
                gone({});
            },
        .take_back = [this](const DeviceClaim& c, const DeviceLeft&) { if (const std::shared_ptr<SerialTab> s = tab_of(c.key)) s->reclaim(); },
    });
}

DeviceClaim SerialFeature::claim_of(const SerialPortId& id, const std::string& device) {
    DeviceClaim c;
    c.part = DevicePart::kPort;
    c.device.host = id.host;
    c.device.serial = id.serial;
    auto add = [&](const std::string& p) {
        if (!p.empty() && std::ranges::find(c.device.ports, p) == c.device.ports.end()) c.device.ports.push_back(p);
    };
    add(id.path), add(device);
    if (id.host.empty()) add(serial_device(id.path)), add(serial_device(device));
    c.what = "the serial monitor on " + base_name(!device.empty() ? device : !id.path.empty() ? id.path : id.serial);
    return c;
}

std::shared_ptr<SerialTab> SerialFeature::tab_of(u64 doc) {
    for (const auto& [d, s] : board_.serial_tabs())
        if (d->id == doc) return s;
    return nullptr;
}

// ---------------------------------------------------------------- for the tests

std::string SerialFeature::dump() {
    std::string out;
    Doc* d = nullptr;
    if (const std::shared_ptr<SerialTab> s = here(&d, false); s && d) {
        terms_.term_sync();
        out = d->title + ": " + s->dump();
    }
    if (serialui_ && !serialui_->rows.empty()) {
        std::string rows;
        for (const PortRow& r : serialui_->rows) rows += (rows.empty() ? "" : " | ") + r.text;
        out += (out.empty() ? "" : " || ") + rows;
    }
    return out.empty() ? "no serial tab" : out;
}

bool SerialFeature::busy() const { return serialui_ && serialui_->busy; }


// ---------------------------------------------------------------- the docked picker

// The Serial button with no run configuration's board to open: a panel
// docked along the bottom (where the serial tab will be) with the USB
// serial ports plugged in, the speeds, and Open; a path may be typed
// instead ("Open a port by path", the picker's box).
void SerialFeature::dock_show(bool on) {
    if (!serialui_) serialui_ = std::make_shared<SerialUi>();
    SerialUi& u = *serialui_;
    u.dock = on;
    u.hover = u.lit = {};
    if (on) {
        if (!u.dock_baud) u.dock_baud = workspace_.config().serial_baud;
        dock_rescan();
    }
    status_.redraw();
}

bool SerialFeature::dock_on() const { return serialui_ && serialui_->dock; }

void SerialFeature::dock_rescan() {
    SerialUi& u = *serialui_;
    if (u.busy) return;
    pick();
    u.for_dock = true;
}

int SerialFeature::dock_px() { return dock_on() && frame_.frame_drawn() ? frame_.pt(196) : 0; }

void SerialFeature::dock_open() {
    SerialUi& u = *serialui_;
    if (u.dock_sel < 0 || static_cast<size_t>(u.dock_sel) >= u.dock_rows.size()) return;
    const SerialPortId id = u.dock_rows[static_cast<size_t>(u.dock_sel)].id;
    SerialConfig cfg;
    cfg.baud = u.dock_baud ? u.dock_baud : workspace_.config().serial_baud;
    SerialReturn ret = SerialReturn::kCR;
    serial_return_parse(workspace_.config().serial_line_end, &ret);
    dock_show(false);
    open(id, cfg, ret, nullptr);
}

void SerialFeature::dock_layout(int w, int h, FrameDesc& fd) {
    const int ph = dock_px();
    UiPaint* const paint = frame_.painter();
    if (!ph || !paint || !paint->ok() || fd.popup_count + 1 >= std::size(fd.popups)) return;
    SerialUi& u = *serialui_;
    UiPaint& ui = *paint;
    const UiChrome c = frame_.chrome();
    auto pt = [this](float points) { return frame_.pt(points); };
    const SplitBox room = frame_.bottom_room(w, h);
    const int x0 = room.x0, x1 = std::max(x0 + 1, room.x1);
    const int y1 = room.y1, y0 = y1 - ph;
    static constexpr u32 kNone = 0;
    Popup& p = fd.popups[fd.popup_count++];
    p = Popup{};
    p.x = x0, p.y = y0, p.w = x1 - x0, p.h = ph;
    p.cols = p.rows = 1;
    p.cells = &kNone;
    p.pad_x = p.w;
    p.border_px = 0;
    ui.over_popups();
    ui.unclip();
    ui.rect(x0, y0, x1 - x0, ph, c.chrome);
    ui.rect(x0, y0, x1 - x0, std::max(1, pt(1)), c.line);
    u.spots.clear();
    u.lit = {};
    paint_ground(fd, PaintPart::kSerialDock, {x0, y0, x1, y1}, "serial picker");
    auto hot = [&](int kind, int arg) { return u.hover == SerialUi::Part{kind, arg} && (u.lit = u.hover, true); };
    // The header: what it is, and its buttons (look again, hide).
    const int hh = frame_.head_px();
    ui.icon(UiIcon::kPlug, x0 + pt(14), y0 + (hh - pt(14)) / 2, pt(14), c.accent);
    const int tw = ui.text(x0 + pt(36), y0, hh, "Serial", 12.5f, c.text, true);
    ui.text(x0 + pt(36) + tw + pt(8), y0, hh, "No run configuration has a board: choose a port and a speed", 11.5f, c.muted, false, x1 - x0 - tw - pt(140));
    {
        const int bs = pt(22), by = y0 + (hh - bs) / 2;
        int bx = x1 - pt(10) - bs;
        if (hot(4, 0)) ui.rect(bx, by, bs, bs, c.hover, static_cast<float>(pt(3)));
        ui.icon(UiIcon::kMinus, bx + pt(4), by + pt(4), bs - pt(8), c.muted);
        u.spots.push_back({bx, by, bx + bs, by + bs, 4, 0});
        paint_hit(fd, PaintPart::kSerialDock, {bx, by, bx + bs, by + bs}, "button", "Hide");
        bx -= bs + pt(4);
        if (hot(3, 0)) ui.rect(bx, by, bs, bs, c.hover, static_cast<float>(pt(3)));
        ui.icon(UiIcon::kRefresh, bx + pt(4), by + pt(4), bs - pt(8), u.busy ? c.accent : c.muted);
        u.spots.push_back({bx, by, bx + bs, by + bs, 3, 0});
        paint_hit(fd, PaintPart::kSerialDock, {bx, by, bx + bs, by + bs}, "button", "Look again");
    }
    ui.rect(x0, y0 + hh, x1 - x0, 1, c.line);
    // The ports, on the left.
    const int side = std::min(pt(330), (x1 - x0) / 2);
    const int lx0 = x0 + pt(8), lx1 = x1 - side - pt(8), ly0 = y0 + hh + pt(6), ly1 = y1 - pt(6);
    const int rh = pt(24);
    ui.clip(lx0, ly0, lx1, ly1);
    if (u.dock_rows.empty()) {
        ui.text(lx0 + pt(8), ly0, rh, u.busy ? "Looking for serial ports\xE2\x80\xA6" : "No USB serial ports are plugged in", 12, c.text);
        if (!u.busy) ui.text(lx0 + pt(8), ly0 + rh, rh, "Plug a board in and look again, or open a port by its path", 11.5f, c.muted);
    }
    for (size_t i = 0; i < u.dock_rows.size(); ++i) {
        const int y = ly0 + static_cast<int>(i) * rh;
        if (y + rh > ly1) break;
        const bool chosen = static_cast<int>(i) == u.dock_sel;
        if (chosen) {
            ui.rect(lx0, y, lx1 - lx0, rh, c.sel, static_cast<float>(pt(3)));
            ui.rect(lx0, y + pt(4), pt(2), rh - pt(8), c.accent);
        } else if (hot(0, static_cast<int>(i))) {
            ui.rect(lx0, y, lx1 - lx0, rh, c.hover, static_cast<float>(pt(3)));
        }
        u.spots.push_back({lx0, y, lx1, y + rh, 0, static_cast<int>(i)});
        paint_hit(fd, PaintPart::kSerialDock, {lx0, y, lx1, y + rh}, "button", "port");
        const PortRow& r = u.dock_rows[i];
        ui.rect(lx0 + pt(10), y + (rh - pt(7)) / 2, pt(7), pt(7), c.green);
        const std::string port = base_name(r.id.path);
        const int pw = ui.text(lx0 + pt(24), y, rh, port, 12, c.text, chosen, (lx1 - lx0) / 2);
        std::string about = r.id.name;
        if (!r.id.serial.empty()) about += " \xC2\xB7 " + r.id.serial;
        if (!r.id.host.empty()) about += " \xC2\xB7 on " + r.id.host;
        ui.text(lx0 + pt(24) + pw + pt(10), y, rh, about, 11.5f, c.muted, false, lx1 - lx0 - pw - pt(40));
    }
    ui.unclip();
    // The speed and Open, on the right.
    const int sx0 = x1 - side, sx1 = x1 - pt(14);
    ui.rect(sx0 - pt(1), y0 + hh, 1, ph - hh, c.line);
    int y = ly0;
    ui.text(sx0 + pt(12), y, pt(18), "Speed", 11, c.muted, true);
    y += pt(22);
    static constexpr u32 kChips[] = {9600, 19200, 57600, 115200, 230400, 460800, 921600, 1000000};
    int x = sx0 + pt(12);
    for (u32 b : kChips) {
        const std::string t = std::to_string(b);
        const int cw = ui.text_w(t, 11.5f) + pt(16), chh = pt(22);
        if (x + cw > sx1) x = sx0 + pt(12), y += chh + pt(6);
        const bool on = u.dock_baud == b;
        if (on) ui.rect(x, y, cw, chh, c.wash, static_cast<float>(pt(3)));
        ui.frame(x, y, cw, chh, on ? c.accent : hot(1, static_cast<int>(b)) ? c.muted : c.line, on ? c.wash : c.chrome, static_cast<float>(pt(3)), std::max(1, pt(1)));
        ui.text_mid(x + cw / 2, y, chh, t, 11.5f, on ? c.accent : c.text, on);
        u.spots.push_back({x, y, x + cw, y + chh, 1, static_cast<int>(b)});
        paint_hit(fd, PaintPart::kSerialDock, {x, y, x + cw, y + chh}, "button", "speed");
        x += cw + pt(6);
    }
    y += pt(22) + pt(14);
    {
        const bool can = !u.dock_rows.empty();
        const int bw = pt(96), bh = pt(26);
        ui.rect(sx0 + pt(12), y, bw, bh, can ? c.accent : c.field, static_cast<float>(pt(3)));
        ui.text_mid(sx0 + pt(12) + bw / 2, y, bh, "Open", 12, can ? c.on_accent : c.muted, true);
        if (can) u.spots.push_back({sx0 + pt(12), y, sx0 + pt(12) + bw, y + bh, 2, 0});
        if (can) paint_hit(fd, PaintPart::kSerialDock, {sx0 + pt(12), y, sx0 + pt(12) + bw, y + bh}, "button", "Open");
        const int lx = sx0 + pt(12) + bw + pt(14);
        const int lw = ui.text(lx, y, bh, "Open a port by path\xE2\x80\xA6", 11.5f, hot(5, 0) ? c.accent : c.muted);
        u.spots.push_back({lx, y, lx + lw, y + bh, 5, 0});
        paint_hit(fd, PaintPart::kSerialDock, {lx, y, lx + lw, y + bh}, "button", "Open a port by path");
    }
}

bool SerialFeature::dock_in(int px, int py) {
    const int ph = dock_px();
    if (!ph) return false;
    const SplitBox room = frame_.bottom_room(0, 0);
    return px >= room.x0 && px < room.x1 && py >= room.y1 - ph && py < room.y1;
}

bool SerialFeature::dock_hover(int px, int py) {
    if (!dock_on()) return false;
    SerialUi& u = *serialui_;
    SerialUi::Part hit;
    if (dock_in(px, py))
        for (const SerialUi::Spot& s : u.spots)
            if (px >= s.x0 && px < s.x1 && py >= s.y0 && py < s.y1) hit = {s.kind, s.arg};
    if (hit == u.hover) return false;
    u.hover = hit;
    status_.redraw();
    return true;
}

bool SerialFeature::dock_mouse_down(int px, int py, int clicks) {
    if (!dock_in(px, py)) return false;
    SerialUi& u = *serialui_;
    for (const SerialUi::Spot& s : u.spots)
        if (px >= s.x0 && px < s.x1 && py >= s.y0 && py < s.y1) {
            dock_act(s.kind, s.arg, clicks);
            break;
        }
    status_.redraw();
    return true;
}

void SerialFeature::dock_act(int kind, int arg, int clicks) {
    SerialUi& u = *serialui_;
    switch (kind) {
        case 0:
            u.dock_sel = arg;
            if (clicks >= 2) dock_open();
            break;
        case 1: u.dock_baud = static_cast<u32>(arg); break;
        case 2: dock_open(); break;
        case 3: dock_rescan(); break;
        case 4: dock_show(false); break;
        case 5:
            dock_show(false);
            pick();
            break;
        default: break;
    }
    status_.redraw();
}

std::string SerialFeature::dock_dump() {
    if (!dock_on()) return "serial dock: closed";
    const SerialUi& u = *serialui_;
    std::string out = "serial dock: " + std::to_string(u.dock_rows.size()) + " ports, " + std::to_string(u.dock_baud);
    if (u.busy) out += ", looking";
    if (u.lit.kind >= 0) {
        static constexpr const char* kParts[] = {"port", "speed", "open", "look again", "hide", "a path"};
        out += std::string(", lit: ") + kParts[u.lit.kind] + (u.lit.kind == 1 ? " " + std::to_string(u.lit.arg) : "");
    }
    return out;
}

}  // namespace blit
