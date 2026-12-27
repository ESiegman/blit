// The crash dump a board's firmware kept in its flash (appflashdump.hpp).
// "Read the crash dump from the board" finds the place kept for one in what
// the project says its flash holds (dumpplace.hpp), reads it with the
// board's own tool (an ESP32's with esptool, on its serial port; any other
// chip's as memory, by its probe, while it runs on), keeps the dump in the
// project's state and hands it to the debugger, which finds the ELF it goes
// with or says why none does.
//
// That a connected board holds one is found out in two ways. A chip whose
// flash is read as memory is looked at quietly: a few hundred bytes, when
// the project's build is known, the window comes to the front or a
// debugging session ends, once for each time its probe is plugged in, and
// only while nothing else has it (whoever wants it gets it at once). An
// ESP32 is not, as esptool would reset it: what its firmware prints as it
// starts and as it crashes says it, in the serial monitor.
#include "appflashdump.hpp"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <set>
#include <stop_token>
#include <utility>
#include <vector>

#include <unistd.h>

#include "amount.hpp"
#include "appesp.hpp"
#include "boardcmd.hpp"
#include "boarddebug.hpp"
#include "build.hpp"
#include "config.hpp"
#include "dumpplace.hpp"
#include "flashfind.hpp"
#include "fsimage.hpp"
#include "fsio.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "sizemap.hpp"
#include "strutil.hpp"
#include "usb.hpp"

namespace blit {

namespace {

constexpr u64 kWhole = 64 * 1024;   // a place this small is read whole at once; of a larger one, its start first
constexpr u64 kMost = 64u << 20;
constexpr u64 kQuietEvery = 30'000;  // (ms, between two)
constexpr size_t kKept = 20;

FlashAsk flash_ask(BuildAccess& build, const std::string& root) {
    FlashAsk a;
    a.root = root;
    const BuildTask* c = build.board_config();
    if (!c) c = build.run_config();
    if (c) a.board = c->board, a.elf = c->elf(root);
    return a;
}

// A dump kept: "20261223-141502-7232-1f0c9a3b.dump", when it was read, its
// size and the name of its own (flash_dump_id).
struct Kept {
    std::string id;
    u64 size = 0;
};
std::vector<Kept> kept_in(const std::string& dir) {
    std::vector<Kept> out;
    for (const FsEntry& e : fs_list(dir)) {
        if (e.dir || !e.name.ends_with(".dump")) continue;
        const size_t id = e.name.rfind('-'), size = id == std::string::npos || !id ? std::string::npos : e.name.rfind('-', id - 1);
        if (size == std::string::npos) continue;
        out.push_back({e.name.substr(id + 1, e.name.size() - id - 6), std::strtoull(e.name.c_str() + size + 1, nullptr, 10)});
    }
    return out;
}

// The board's probe among those plugged in: which one, in words that change
// when it is plugged in elsewhere ("" none, or not known which).
std::string plugged_in(Board* b, const std::vector<UsbDevice>& devices) {
    const std::vector<ProbeRow> rows = probe_rows(devices);
    if (board_wants_probe(*b)) {
        const std::vector<ProbeRow> fit = probes_for(*b, rows);
        if (fit.size() != 1) return {};
        board_on(b, fit[0]);
        return fit[0].usb + ":" + fit[0].serial;
    }
    for (const ProbeRow& r : rows)
        if (r.role == ProbeRole::kProbe && (b->probe_usb.empty() || b->probe_usb == r.usb) && (b->probe.empty() || b->probe == r.serial)) return r.usb + ":" + r.serial;
    return {};
}

}  // namespace

struct FlashDumpFeature::Ui {
    int busy = 0;
    std::string typed;  // the address and size last given

    // The quiet look.
    bool wanted = false, again = false;  // (again: a session ended, so the board looked at already may hold a new one)
    u64 looked_at = 0;                   // (when: SDL's ticks)
    std::string root;                    // the folder it was last wanted for
    std::string seen;                    // the probe it was last done through
    bool holding = false;                // the probe is the look's
    DeviceClaim claim;
    std::stop_source stop;
    std::vector<std::function<void(std::string)>> gone;  // those waiting for it

    std::string offered;             // the words that say a dump is there, not read since ("" none)
    std::set<u64> told;              // the sizes a board said it holds, which had been read before
    std::string last_look, last_kept;  // (the tests)
};

// A dump being read off the board.
struct FlashDumpFeature::Reading {
    std::string root, dir;  // the project, and where its dumps are kept
    Board board;
    bool esp = false;
    u64 at = 0, room = 0;
    std::string name;  // the partition's
};

FlashDumpFeature::FlashDumpFeature(EspFeature& esp, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug, DeviceAccess& devices, BoardAccess& board)
    : esp_(esp), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), devices_(devices), board_(board), ui_(std::make_shared<Ui>()) {
    devices_.devices().holder({
        .name = "crash dump look",
        .claims = [u = ui_] { return u->holding ? std::vector<DeviceClaim>{u->claim} : std::vector<DeviceClaim>{}; },
        .let_go =
            [u = ui_](const DeviceClaim&, std::function<void(std::string)> gone) {
                if (!u->holding) return gone({});
                u->gone.push_back(std::move(gone));
                u->stop.request_stop();
            },
        .take_back = [u = ui_](const DeviceClaim&, const DeviceLeft&) { u->wanted = true; },
    });
}

FlashDumpFeature::~FlashDumpFeature() { ui_->stop.request_stop(); }

bool FlashDumpFeature::busy() const { return ui_->busy > 0 || ui_->holding; }

// ---- read off the board ----

void FlashDumpFeature::read_board() {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("Open the firmware's folder first: it says where in the flash the dump is, and has the ELF to read it with", 1);
    if (!build_.built_for(root)) return build_.when_built([this] { read_board(); });
    auto r = std::make_shared<Reading>();
    r->root = root;
    r->dir = project_state(root, "dumps");
    r->esp = esp_.board_of(&r->board);
    if (r->esp) return places(r);
    const BuildTask* const c = build_.board_config();
    if (!c) return status_.notify("Reading the board's crash dump needs a run configuration with a board, or an ESP-IDF project", 1);
    if (board_simulated(board_preset(c->board))) return status_.notify("The run configuration's board is a simulator, whose flash is not kept", 1);
    board_.probe_match(c->board, [this, r](const Board* b) {
        if (!b) return;
        r->board = *b;
        places(r);
    });
}

void FlashDumpFeature::places(const std::shared_ptr<Reading>& r) {
    ++ui_->busy;
    tasks_.job([this, r, ask = flash_ask(build_, r->root)](std::stop_token stop) -> std::function<void()> {
        std::vector<DumpPlace> found = dump_places(flash_layouts(ask, stop), r->esp);
        std::string err;
        const bool made = fs_mkdirs(r->dir, &err);
        if (!r->esp) probe_locate(&r->board, r->root);
        if (r->board.touch && !is_remote(r->root)) r->board.port = board_port_here(r->board);
        return [this, r, found = std::move(found), made, err] {
            --ui_->busy;
            if (!made) return status_.notify("Nowhere to keep the crash dump: " + err, 1);
            if (found.empty()) return ask_place(r);
            if (found.size() == 1) return start(r, found[0]);
            std::vector<std::string> items;
            for (const DumpPlace& p : found) items.push_back(p.name + "  \xC2\xB7 " + size_text(p.size) + (p.why.empty() ? std::string() : "  \xC2\xB7 " + p.why));
            status_.choose("Which partition holds the crash dump", items, [this, r, found](int i) {
                if (i >= 0 && static_cast<size_t>(i) < found.size()) start(r, found[static_cast<size_t>(i)]);
            });
        };
    });
}

// (Nothing says where: asked, as the firmware's own words have it.)
void FlashDumpFeature::ask_place(const std::shared_ptr<Reading>& r) {
    status_.ask("No partition is kept for a crash dump. Where the firmware writes it in flash: its ADDRESS and SIZE", ui_->typed.empty() ? std::string(r->esp ? "0x110000 64K" : "0x080e0000 64K") : ui_->typed, [this, r](const std::string& text) {
        char at[32] = "", size[32] = "";
        if (std::sscanf(text.c_str(), "%31s %31s", at, size) != 2 || !fs_size_of(size)) return status_.notify("Not an address and a size (0x110000 64K): " + text, 1);
        ui_->typed = text;
        start(r, DumpPlace{at, "you", std::strtoull(at, nullptr, 0), fs_size_of(size), {}});
    });
}

void FlashDumpFeature::start(const std::shared_ptr<Reading>& r, const DumpPlace& p) {
    if (!ui_->offered.empty()) status_.unnotify(std::exchange(ui_->offered, {}));  // (being done)
    if (!p.why.empty()) return status_.notify("The crash dump in " + p.name + " cannot be read: " + p.why, 1);
    if (p.size > kMost) return status_.notify("The crash dump's place in " + p.name + " is " + size_text(p.size) + ", more than blit reads", 1);
    r->at = p.at, r->room = p.size & ~u64{3}, r->name = p.name;
    piece(r, r->room <= kWhole ? r->room : kFlashDumpHead, [this, r](std::string bytes) {
        const FlashDumpHead h = flash_dump_look(bytes, r->room);
        if (!h.there) return status_.notify(h.why.empty() ? "No crash dump in the board's flash: " + r->name + " is empty" : "No crash dump blit can read in the board's " + r->name + ": " + h.why, h.why.empty() ? 0 : 1);
        if (bytes.size() >= h.size) return keep(r, std::move(bytes));
        piece(r, std::min(r->room, (h.size + 3) & ~u64{3}), [this, r](std::string all) { keep(r, std::move(all)); });
    });
}

// The first `size` bytes of the place, read in a terminal tab (its tool's
// words are there), the device borrowed for it.
void FlashDumpFeature::piece(const std::shared_ptr<Reading>& r, u64 size, std::function<void(std::string)> then) {
    const std::string file = r->dir + "/reading." + std::to_string(::getpid()), there = path_there(file);
    // (Read as memory is, the program running on; an ESP32's, and one whose
    // tool only reaches its boot ROM (picotool's), saved by that tool.)
    BoardMemory m = r->esp ? BoardMemory{} : board_flash_read(r->board, r->at, size, there);
    const bool saved = m.command.empty();
    if (saved) {
        const std::string why = m.why;
        m = board_flash_save(r->board, r->at, size, there);
        if (m.command.empty() && !why.empty()) m.why = why;
    }
    if (m.command.empty()) return status_.notify("The board's flash cannot be read: " + m.why, 1);
    DeviceClaim claim = board_claim(r->board, r->root, "reading its crash dump");
    if (!saved) claim.part = DevicePart::kDebug;  // (its serial monitor goes on)
    char range[64];
    std::snprintf(range, sizeof range, "%llu bytes at 0x%08llx", static_cast<unsigned long long>(size), static_cast<unsigned long long>(r->at));
    const std::string saying = "echo " + sh_word("Reading " + r->name + ": " + range + ", with " + m.tool) + "; ";  // (most tools' words are the bytes: kept out of the tab)
    ++ui_->busy;
    device_run(devices_, tasks_, status_, claim, r->root, saying + m.command, "Read the crash dump", DeviceAfter::kAsWas, [this, r, size, file, saved, tool = m.tool, then = std::move(then)](int status) {
        if (status == 127) return --ui_->busy, status_.notify(tool + " is not installed" + (is_remote(r->root) ? " there" : "") + ": the board's flash was not read", 1);
        if (status != 0) return --ui_->busy, status_.notify(tool + " could not read the board's flash: its output is in its tab", 1);
        tasks_.job([this, r, size, file, saved, tool, then](std::stop_token stop) -> std::function<void()> {
            std::string bytes, why;
            bool ok = true;
            if (saved) {
                ok = fs_read_whole(file, &bytes, &why, kMost, stop);
                if (ok && bytes.size() < size) ok = false, why = "it gave " + std::to_string(bytes.size()) + " bytes of " + std::to_string(size);
                fs_forget(file);
            } else {
                std::vector<std::string> texts(board_flash_pieces(size));
                for (size_t i = 0; i < texts.size(); ++i) {
                    ok = ok && fs_read_whole(file + "." + std::to_string(i), &texts[i], &why, kMost, stop);
                    fs_forget(file + "." + std::to_string(i));
                }
                if (ok && !board_flash_bytes(texts, r->at, size, &bytes)) ok = false, why = "it did not give all that was asked for";
            }
            return [this, ok, why, tool, then, bytes = std::move(bytes)]() mutable {
                --ui_->busy;
                if (!ok) return status_.notify("What " + tool + " read of the board's flash cannot be used: " + why, 1);
                then(std::move(bytes));
            };
        });
    });
}

// The dump kept (the newest 20 are), and opened.
void FlashDumpFeature::keep(const std::shared_ptr<Reading>& r, std::string bytes) {
    ++ui_->busy;
    tasks_.job([this, r, bytes = std::move(bytes)](std::stop_token) -> std::function<void()> {
        const FlashDumpHead h = flash_dump_look(bytes, r->room);
        const std::string_view all = std::string_view(bytes).substr(0, static_cast<size_t>(h.size));
        const std::string id = flash_dump_id(h, all.substr(std::min<size_t>(static_cast<size_t>(h.mark_at), all.size()), h.mark_size));
        std::string file, err;
        std::vector<std::string> dumps;
        for (const FsEntry& e : fs_list(r->dir))
            if (!e.dir && e.name.ends_with(".dump")) {
                dumps.push_back(e.name);
                if (e.name.ends_with("-" + id + ".dump")) file = r->dir + "/" + e.name;  // (read before: that one)
            }
        if (file.empty()) {
            char when[32] = "";
            const std::time_t t = std::time(nullptr);
            std::tm tm{};
            if (::localtime_r(&t, &tm)) std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm);
            file = r->dir + "/" + when + "-" + std::to_string(h.size) + "-" + id + ".dump";
            if (!fs_write(file, all, &err)) return [this, err] { --ui_->busy, status_.notify("The board's crash dump could not be kept: " + err, 1); };
            std::ranges::sort(dumps, std::ranges::greater{});
            for (size_t i = kKept - 1; i < dumps.size(); ++i) fs_forget(r->dir + "/" + dumps[i]);
        }
        return [this, file, id] {
            --ui_->busy;
            ui_->last_kept = id;
            debug_.debug_core({}, file);
        };
    });
}

// ---- said when there is one ----

void FlashDumpFeature::offer(const std::string& text) {
    if (!ui_->offered.empty()) status_.unnotify(ui_->offered);
    ui_->offered = text;
    status_.notify_act(text, 1, "Read it", [this] { read_board(); });
}

void FlashDumpFeature::said(const FlashDumpSaid& s) {
    if (s.what == FlashDumpSaid::kSaved) return offer("The board crashed and kept a crash dump in its flash");
    if (s.what != FlashDumpSaid::kFound || !ui_->offered.empty()) return;
    std::string root = workspace_.build_root();
    if (root.empty()) root = workspace_.default_workdir();
    ++ui_->busy;
    tasks_.job([this, s, dir = project_state(root, "dumps")](std::stop_token) -> std::function<void()> {
        // (It says no more than its size: one of that size read before is most likely this one, said once.)
        const bool known = std::ranges::any_of(kept_in(dir), [&](const Kept& k) { return k.size == s.size; });
        return [this, s, known] {
            --ui_->busy;
            if (!ui_->offered.empty()) return;
            if (!known) return offer("The board holds a crash dump that has not been read");
            if (ui_->told.insert(s.size).second) status_.notify_act("The board holds a crash dump of the size of one read before", 0, "Read it", [this] { read_board(); });
        };
    });
}

void FlashDumpFeature::look_again(bool session_ended) {
    ui_->wanted = true;
    if (session_ended) ui_->again = true;
}

void FlashDumpFeature::tick() {
    Ui& u = *ui_;
    const std::string root = workspace_.build_root();
    if (root != u.root && !root.empty() && build_.built_for(root)) u.root = root, u.wanted = true, u.seen.clear();
    if (!u.wanted || u.busy || u.holding || root.empty() || !build_.built_for(root)) return;
    if (!u.again && u.looked_at && SDL_GetTicks() - u.looked_at < kQuietEvery) {
        u.wanted = false;
        return;
    }
    u.wanted = false;
    look();
}

void FlashDumpFeature::look() {
    Ui& u = *ui_;
    const std::string root = workspace_.build_root();
    const BuildTask* const c = build_.board_config();
    // (A board plugged into this machine, the project on another: the tools
    // that would read it run there.)
    if (build_.boards_root() != root) return;
    // (Only for a folder that is trusted: its board says which programs run.)
    if (!workspace_.config().flash_dump_look || !c || board_simulated(board_preset(c->board)) || !board_mcu(c->board) || !build_.trusted_for(root, *c) || esp_.here()) return;
    u.looked_at = std::max<u64>(1, SDL_GetTicks());
    ++u.busy;
    tasks_.job([this, root, ask = flash_ask(build_, root), b = c->board, seen = std::exchange(u.again, false) ? std::string() : u.seen](std::stop_token stop) mutable -> std::function<void()> {
        std::vector<DumpPlace> places = dump_places(flash_layouts(ask, stop), false);
        std::erase_if(places, [](const DumpPlace& p) { return !p.why.empty(); });
        std::vector<UsbDevice> devices;
        std::string why, probe;
        if (!places.empty() && usb_list_at(root, &devices, &why)) probe = plugged_in(&b, devices);
        if (!probe.empty()) b.probe_location = probe_location(b, devices);
        const std::vector<Kept> kept = probe.empty() ? std::vector<Kept>() : kept_in(project_state(root, "dumps"));
        return [this, root, places, b, probe, seen, kept] {
            Ui& now = *ui_;
            --now.busy;
            now.last_look = places.empty() ? "no place" : probe.empty() ? "no probe" : probe == seen ? "looked before" : "";
            if (!now.last_look.empty()) {
                if (probe.empty()) now.seen.clear();  // (plugged in again, it is another board, or the same one having run on)
                return;
            }
            DeviceClaim claim = board_claim(b, root, "looking for a crash dump");
            claim.part = DevicePart::kDebug;
            const DumpPlace p = places[0];
            const BoardMemory m = board_memory_read(b, p.at, kFlashDumpGlance / 4, 32);
            if (m.command.empty() || !devices_.devices().in_the_way(claim).empty()) {
                now.last_look = m.command.empty() ? "no tool" : "in use";
                return;
            }
            now.claim = claim, now.holding = true, now.stop = std::stop_source();
            tasks_.job([this, root, p, probe, kept, cmd = m.command, mine = now.stop](std::stop_token closing) -> std::function<void()> {
                std::string out, bytes;
                const std::stop_callback both(closing, [mine]() mutable { mine.request_stop(); });
                const bool ran = fs_run(root, cmd, &out, 10'000, mine.get_token()) && board_flash_bytes({out}, p.at, kFlashDumpGlance, &bytes);
                const FlashDumpHead h = ran ? flash_dump_look(bytes, p.size) : FlashDumpHead{};
                const bool marked = h.there && h.mark_at + h.mark_size <= bytes.size();
                const std::string id = marked ? flash_dump_id(h, std::string_view(bytes).substr(static_cast<size_t>(h.mark_at), h.mark_size)) : std::string();
                const bool known = h.there && std::ranges::any_of(kept, [&](const Kept& k) { return marked ? k.id == id : k.size == h.size; });
                return [this, ran, known, there = h.there, probe] {
                    Ui& then = *ui_;
                    then.holding = false;
                    for (const auto& gone : std::exchange(then.gone, {})) gone({});
                    if (ran) then.seen = probe;
                    then.last_look = !ran ? "not read" : !there ? "none" : known ? "read before" : "unread";
                    if (there && !known) offer("The board holds a crash dump that has not been read");
                };
            });
        };
    });
}

std::string FlashDumpFeature::dump() const { return "look: " + (ui_->last_look.empty() ? std::string("-") : ui_->last_look) + " | kept: " + (ui_->last_kept.empty() ? std::string("-") : ui_->last_kept) + (ui_->offered.empty() ? "" : " | offered"); }

}  // namespace blit
