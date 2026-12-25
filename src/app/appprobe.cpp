// The probe and port picker: "Choose the probe…" lists the debug probes,
// FPGA programmers, boot ROMs and serial ports plugged in (probes.cpp names
// them from what usb.cpp reads), a probe and its serial port as one row;
// Enter writes the one chosen into the `board` object of the run
// configuration the Run button runs (else the folder's first), in
// .blit/run.json, which is made if the folder has none. The Boards view's
// rows are among them: the FPGA boards and cables openFPGALoader sees
// (boards.cpp), each after its USB device's. On a project on another
// machine the devices are that machine's (blit-agent --usb, and
// openFPGALoader run there). The
// devices are read, and the file written, on a thread of the picker's own:
// IOKit, sysfs, the agent and a file on another machine all take a while.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <utility>

#include "appprobe.hpp"
#include "boarddebug.hpp"
#include "boards.hpp"
#include "build.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "probes.hpp"
#include "project.hpp"
#include "remote.hpp"
#include "wake.hpp"

#include <sys/stat.h>

namespace blit {

namespace {

struct Found {
    std::string root;  // the folder it was asked for
    std::vector<ProbeRow> rows;
    std::string why;  // (the devices could not be listed)
    std::string missing;  // (openFPGALoader is not there to name an FPGA's board: said, with the rows)
    bool fpga = true;     // (the board may be an FPGA's: else the FPGA cables listed last)
};

// What match looked for: the board, and the rows that go with it.
struct Matched {
    std::string root;
    Board board;
    std::vector<ProbeRow> rows;
    std::function<void(const Board*)> go;
};

struct Wrote {
    std::string said;  // what was written, or why it could not be
    bool ok = false;
};

}  // namespace

struct ProbesFeature::ProbeUi {
    std::mutex mu;
    std::optional<Found> found;  // (mu)
    std::optional<Wrote> wrote;  // (mu)
    std::optional<Matched> matched;  // (mu)
    std::unordered_map<std::string, std::pair<std::string, std::string>> picked;  // by folder: the probe chosen of several (its ids and serial number)
    bool busy = false;           // listing, or writing
    bool matching = false;       // that listing is match's
    bool choosing_next = false;  // the picker was asked for meanwhile, with what it is for
    std::function<void()> choose_next;
    std::function<void()> after; // what the board was chosen for (Flash with none): done once it is written
    std::vector<ProbeRow> rows;  // the last listing's, for the tests
    // Last, so that it is joined first, while all it uses is still there.
    std::jthread worker;
};

namespace {

void wake() {
    post_wake(Wake::kProbes);
}

// The devices on the machine `root` is on, as rows (a worker's call: on
// another machine the agent there is asked, which waits for its connection).
Found list_for(const std::string& root, bool fpga) {
    Found f;
    f.root = root;
    f.fpga = fpga;
    std::string host, there;
    if (!split_remote(root, &host, &there)) {
        f.rows = probe_rows(usb_list());
        if (fpga) f.rows = ofl_merge(f.rows, fpga_boards({}, f.rows, 15'000, &f.missing));  // (the Boards view: what openFPGALoader sees, where it is installed)
        return f;
    }
    const std::shared_ptr<Remote> r = remote_for(root, &there, kRemoteWaitMs);
    const std::string agent = r ? r->agent_path() : std::string();
    if (agent.empty()) {
        f.why = "No connection to " + host;
        return f;
    }
    std::string out;
    std::vector<UsbDevice> devices;
    if (!fs_run(root, sh_word(agent) + " --usb", &out, 20'000) || !usb_parse(out, &devices)) {
        f.why = "Cannot list the USB devices on " + host;
        return f;
    }
    f.rows = probe_rows(devices, host);
    if (fpga) f.rows = ofl_merge(f.rows, fpga_boards(host, f.rows, 15'000, &f.missing));
    return f;
}

// The boards with the project's part first (one chip on two boards, a
// Basys 3's and an Arty's: the one with its package); one with another
// package said so.
void rank_by_part(Found& f, const std::string& part) {
    if (part.empty()) return;
    // (The part without its speed grade, nor the "i" of an industrial one's
    // temperature: xc7a35ticsg324-1L's board is an xc7a35tcsg324's.)
    auto plain = [](const std::string& p) {
        std::string t = p.substr(0, p.find('-'));
        if (const size_t i = t.find("ti"); i != std::string::npos && i + 2 < t.size() && std::isalpha(static_cast<unsigned char>(t[i + 2]))) t.erase(i + 1, 1);
        return t;
    };
    const std::string want = plain(part);
    auto mine = [&](const ProbeRow& r) { return !r.part.empty() && plain(r.part) == want; };
    if (std::ranges::none_of(f.rows, mine)) return;
    std::ranges::stable_partition(f.rows, mine);
    for (ProbeRow& r : f.rows)
        if (!r.part.empty() && !mine(r)) r.text += "  (" + plain(r.part) + ", not the project's " + want + ")";
}

// The row written into the board of the configuration named `config` (else
// the file's first; else one made for the folder, as "Edit the run
// configurations" makes it, its program the one the build made, `program`,
// where there is one: relative to the folder). A worker's call.
Wrote write_board(const std::string& root, std::string config, const ProbeRow& row, std::string program, const std::string& part) {
    const std::string path = root + "/" + kRunConfigs;
    std::string text, why, bitstream;
    const bool fpga = !row.fpga_board.empty() || !row.fpga_cable.empty() || row.kind == "ftdi";
    if (fs_kind(path) == 1) {
        if (!fs_read(path, &text)) return {"Cannot read " + path};
        if (config.empty()) {
            std::string problem;
            const std::vector<BuildTask> configs = read_run_configs(root, &problem);
            if (configs.empty()) return {std::string(kRunConfigs) + " has no configuration to give the board to"};
            config = configs.front().name;
        }
    } else {
        config = root.substr(root.find_last_of('/') + 1);
        // (None for this machine: firmware, the newest .elf a build folder
        // has; an FPGA's board is not given one.)
        if (program.empty() && !is_remote(root) && !fpga) {
            i64 newest = 0;
            for (const FsEntry& e : fs_list(root))
                if (e.dir && (e.name.starts_with("build") || e.name.starts_with("cmake-build") || e.name == "out"))
                    for (const std::string& elf : files_under(root + "/" + e.name, {".elf"}, 3, 200))
                        if (struct stat st {}; ::stat(elf.c_str(), &st) == 0 && static_cast<i64>(st.st_mtime) >= newest) newest = st.st_mtime, program = elf;
        }
        if (fpga && !program.ends_with(".bit")) program.clear();  // (the build's program: a testbench's, not what the board is given)
        // (An FPGA's: its bitstream, the newest a build made, else the one
        // its Tcl script writes, else the project template's.)
        if (fpga && program.empty() && !is_remote(root)) {
            i64 newest = 0;
            for (const std::string& bit : files_under(root, {".bit"}, 4, 200))
                if (struct stat st {}; ::stat(bit.c_str(), &st) == 0 && static_cast<i64>(st.st_mtime) >= newest) newest = st.st_mtime, program = bit;
            for (const std::string& tcl : files_under(root, {".tcl"}, 2, 32)) {
                std::string t;
                if (!program.empty() || !fs_read(tcl, &t, 1u << 20)) continue;
                if (const size_t at = t.find("write_bitstream"); at != std::string::npos) {
                    const std::string line = t.substr(at, t.find('\n', at) - at);
                    const size_t sp = line.find_last_of(" \t");
                    if (sp != std::string::npos && line.ends_with(".bit")) program = line.substr(sp + 1);
                }
            }
            if (program.empty()) program = "build/top.bit";
        }
        if (program.starts_with(root + "/")) program = program.substr(root.size() + 1);
        if (program.empty()) program = "build/" + config;
        bitstream = fpga && program.ends_with(".bit") ? program : std::string();
        std::string name, prog;
        json::quote(name, config);
        json::quote(prog, program);
        text = "{\n  \"configurations\": [\n    {\n      \"name\": " + name + ",\n      \"program\": " + prog + "\n    }\n  ]\n}\n";
        if (!fs_mkdirs(root + "/.blit", &why)) return {"Cannot write " + path + ": " + why};
    }
    if (!board_set_probe(text, config, row, &why)) return {"Cannot give " + config + " the board: " + std::string(kRunConfigs) + ": " + why};
    // (A new configuration for an FPGA: its bitstream and the part, as the project template writes them.)
    if (!bitstream.empty() && !board_set_text(text, config, "bitstream", bitstream, &why)) return {"Cannot give " + config + " the board: " + why};
    if (!bitstream.empty() && !part.empty() && !board_set_text(text, config, "chip", part, &why)) return {"Cannot give " + config + " the board: " + why};
    if (!fs_write(path, text, &why)) return {"Cannot write " + path + ": " + why};
    return {config + "'s board: " + row.name + (row.serial.empty() ? "" : " " + row.serial) + (row.port.empty() ? "" : ", " + row.port), true};
}

}  // namespace

void ProbesFeature::choose(std::function<void()> after) {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("Open a folder first");
    if (!probeui_) probeui_ = std::make_shared<ProbeUi>();
    ProbeUi& u = *probeui_;
    if (u.busy) {
        if (u.matching) u.choose_next = std::move(after), u.choosing_next = true;  // (the picker's place, once the probes are listed)
        return;
    }
    u.after = std::move(after);
    if (u.worker.joinable()) u.worker.join();
    u.busy = true;
    // (openFPGALoader asked what is on each FTDI cable only where the board
    // may be an FPGA: never for a microcontroller's, whose choosing would
    // talk JTAG to a cable another tool (Vivado's hw_server) may hold.)
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.run_config();
    const Board* b = c && c->board.set ? &c->board : nullptr;
    const bool mcu = b && board_mcu(*b);
    // (Listed where the boards are plugged in; written into the project.)
    u.worker = std::jthread([&u, root, at = build_.boards_root(), fpga = !mcu] {
        Found f = list_for(at, fpga);
        f.root = root;
        if (fpga) rank_by_part(f, fpga_project_part(root));
        {
            std::lock_guard lock(u.mu);
            u.found = std::move(f);
        }
        wake();
    });
}

void ProbesFeature::match(const Board& board, std::function<void(const Board*)> go) {
    if (!board_wants_probe(board)) return go(&board);
    if (!probeui_) probeui_ = std::make_shared<ProbeUi>();
    ProbeUi& u = *probeui_;
    if (u.busy) return go(nullptr);
    if (u.worker.joinable()) u.worker.join();
    u.busy = u.matching = true;
    u.worker = std::jthread([&u, root = workspace_.build_root(), at = build_.boards_root(), board, go = std::move(go)]() mutable {
        Matched m{root, std::move(board), {}, std::move(go)};
        std::vector<UsbDevice> devices;
        std::string why, there, host;
        split_remote(at, &host, &there);
        if (usb_list_at(at, &devices, &why)) m.rows = probes_for(m.board, probe_rows(devices, host));
        {
            std::lock_guard lock(u.mu);
            u.matched = std::move(m);
        }
        wake();
    });
}

void ProbesFeature::use(const ProbeRow& row) {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("Open a folder first");
    if (!probeui_) probeui_ = std::make_shared<ProbeUi>();
    probeui_->after = {};
    take(root, row);
}

void ProbesFeature::sync() {
    if (!probeui_) return;
    ProbeUi& u = *probeui_;
    std::optional<Found> f;
    std::optional<Wrote> w;
    std::optional<Matched> m;
    {
        std::lock_guard lock(u.mu);
        m.swap(u.matched);
        f.swap(u.found);
        w.swap(u.wrote);
    }
    if (m) {
        u.busy = u.matching = false;
        if (std::exchange(u.choosing_next, false)) {  // (the user would rather choose)
            m->go(nullptr);
            return choose(std::exchange(u.choose_next, {}));
        }
        if (m->root != workspace_.build_root()) return m->go(nullptr);
        auto with = [m = *m](const ProbeRow& r) {
            Board b = m.board;
            board_on(&b, r);
            m.go(&b);
        };
        const auto was = u.picked.find(m->root);
        for (const ProbeRow& r : m->rows)
            if (m->rows.size() > 1 && was != u.picked.end() && was->second == std::pair(r.usb, r.serial)) return with(r);
        if (m->rows.empty()) {
            // (west's runner looks for itself, and says what it does not find.)
            if (!flash_tool_for(m->board).empty()) return m->go(&m->board);
            status_.notify("No debug probe for " + m->board.chip + " is plugged in" + (is_remote(build_.boards_root()) ? " there" : ""), 1);
            return m->go(nullptr);
        }
        if (m->rows.size() == 1) {
            const ProbeRow r = m->rows.front();
            status_.notify("Using the " + r.name + (r.serial.empty() ? "" : " " + r.serial) + (m->board.chip.empty() ? "" : " for " + m->board.chip));
            return with(r);
        }
        std::vector<std::string> items;
        for (const ProbeRow& r : m->rows) items.push_back(r.text);
        status_.choose("Which probe is the board's?", std::move(items), [this, rows = m->rows, root = m->root, with, go = m->go](int i) {
            if (i < 0 || static_cast<size_t>(i) >= rows.size()) return go(nullptr);
            const ProbeRow& r = rows[static_cast<size_t>(i)];
            probeui_->picked[root] = {r.usb, r.serial};
            with(r);
        });
        return status_.choose_dropped([go = m->go] { go(nullptr); });
    }
    if (w) {
        u.busy = false;
        if (w->ok) build_.build_changed();  // (the run configurations read again: the board is theirs)
        status_.notify(w->said, w->ok ? 0 : 1);
        if (std::function<void()> after = std::exchange(u.after, {}); w->ok && after) build_.when_built(std::move(after));
    }
    if (!f) return;
    u.busy = false;
    u.rows = f->rows;
    if (!f->why.empty()) return status_.notify(f->why, 1);
    if (f->rows.empty()) return status_.notify("No USB devices are plugged in");
    if (!f->missing.empty()) status_.notify(f->missing, 1);
    if (!f->fpga)  // (a microcontroller's board: its probes and boot ROMs first, not an FPGA's cable)
        std::ranges::stable_partition(f->rows, [](const ProbeRow& r) { return r.role != ProbeRole::kFpga; });
    std::vector<std::string> items;
    for (const ProbeRow& r : f->rows) items.push_back(r.text);
    status_.choose("Probe", std::move(items), [this, rows = std::move(f->rows), root = f->root](int i) {
        if (i >= 0 && static_cast<size_t>(i) < rows.size()) take(root, rows[static_cast<size_t>(i)]);
        else probeui_->after = {};
    });
    status_.choose_dropped([this] { probeui_->after = {}; });
}

void ProbesFeature::take(const std::string& root, const ProbeRow& row) {
    ProbeUi& u = *probeui_;
    if (u.busy) return;
    // (The Run button's, when it is a run configuration of run.json's in
    // this folder. A new one runs the program the build made: a CMake Run
    // task's, else the newest the build folder has.)
    std::string config, program;
    if (const BuildTask* c = build_.run_config(); c && workspace_.build_root() == root) {
        if (c->system == "Run") config = c->name;
        else program = c->program;
    }
    if (program.empty() && workspace_.build_root() == root) program = build_.build_program();
    if (u.worker.joinable()) u.worker.join();
    u.busy = true;
    u.worker = std::jthread([&u, root, config, row, program] {
        Wrote w = write_board(root, config, row, program, fpga_project_part(root));
        {
            std::lock_guard lock(u.mu);
            u.wrote = std::move(w);
        }
        wake();
    });
}

void ProbesFeature::settle() {
    if (probeui_) tasks_.settle_until([&] { return !probeui_->busy; }, 60'000);
}

std::string ProbesFeature::dump() {
    settle();
    if (!probeui_) return "none";
    static const char* const kRole[] = {"probe", "fpga", "boot", "serial", "other"};
    std::string out;
    for (const ProbeRow& r : probeui_->rows)
        out += (out.empty() ? "" : " | ") + std::string(kRole[static_cast<int>(r.role)]) + " " + r.kind + " " + r.usb + ": " + r.text;
    return out.empty() ? "none" : out;
}

bool ProbesFeature::busy() const { return probeui_ && probeui_->busy; }

}  // namespace blit
