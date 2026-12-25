// The RP2040's and RP2350's PIO (pio.hpp):
//   - "Show the PIO state machines": the PIO tab, read at each stop of a
//     board's session: each block's machines, the instruction each is on
//     (disassembled from its INSTR), its FIFOs, divider, wrap and what
//     FDEBUG says went wrong, and the program it runs, found among the
//     project's assembled programs (pioasm's .pio.h headers; a .pio with
//     none assembled here by pioasm), with its line in the .pio; Enter goes
//     there, r reads again. The blocks' addresses are the chip's (RP2040:
//     PIO0 and PIO1; RP2350: and PIO2), or the board's SVD's PIO0 to PIO2.
//   - A .pio file checked by pioasm as it is opened and saved: its errors
//     under "PIO (pioasm)" in the Problems tab.
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#include "apppio.hpp"
#include "strutil.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "datafile.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "pio.hpp"
#include "remote.hpp"
#include "svd.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

struct PioFeature::PioUi {
    u64 doc = 0;
    u64 gen = 0;
    bool reading = false, read_once = false;
    std::vector<PioBlock> blocks;
    std::vector<PioProgram> programs;
    bool rp2350 = false;
    std::string why, note;
    std::vector<PioLine> lines;
    // The project's programs, found on a worker (a walk of its folders,
    // pioasm run on a .pio with no header) and kept: found again after a
    // build, a .pio saved, the folder changed, or r, never at each stop.
    std::string programs_root;
    bool programs_known = false, finding = false;
    u64 finding_gen = 0;
    // pioasm's check of a .pio, on a worker
    u64 heading = 0;
    std::mutex mu;
    bool busy = false, ended = false;
    std::string again, check_why;
    std::vector<BuildProblem> found;
    std::jthread worker;
};

namespace {

std::string base_of(const std::string& p) { return std::string(path_base(p)); }

// pioasm on the folder's machine: on the PATH; else built by the Pico
// SDK's CMake in the build folder; else where the Pico extension for VS
// Code (~/.pico-sdk/tools/VERSION/pioasm) or Arduino's RP2040 core for
// PlatformIO put it. "" if none.
std::string pioasm_find(const std::string& root) {
    std::string host, there;
    const bool far = split_remote(root, &host, &there);
    if (!Engine::which(host, "pioasm").empty()) return "pioasm";
    const std::string at = far ? remote_prefix(host) : std::string();
    const std::string dir = far ? there : root;
    for (const char* rel : {"/build/pioasm/pioasm", "/build/pioasm-install/pioasm/pioasm", "/build/_deps/pioasm-build/pioasm"})
        if (fs_kind(at + dir + rel) == 1) return dir + rel;
    std::string home;
    if (far) {
        if (const std::shared_ptr<Remote> c = Remote::get(host); c && c->wait_ready(kRemoteWaitMs)) home = c->home();
    } else if (const char* h = std::getenv("HOME")) {
        home = h;
    }
    if (home.empty()) return {};
    std::vector<std::string> versions;
    for (const FsEntry& e : fs_list(at + home + "/.pico-sdk/tools"))
        if (e.dir && fs_kind(at + home + "/.pico-sdk/tools/" + e.name + "/pioasm/pioasm") == 1) versions.push_back(e.name);
    std::ranges::sort(versions);
    if (!versions.empty()) return home + "/.pico-sdk/tools/" + versions.back() + "/pioasm/pioasm";
    const std::string pio = home + "/.platformio/packages/tool-pioasm-rp2040-earlephilhower/pioasm";
    if (fs_kind(at + pio) == 1) return pio;
    return {};
}

// The project's .pio files and pioasm's headers (.pio.h), through its
// folders (not .git's, nor a virtual environment's or node's).
void pio_files(const std::string& dir, int depth, size_t* seen, std::vector<std::string>* pio, std::vector<std::string>* headers) {
    if (depth > 8) return;
    for (const FsEntry& e : fs_list(dir)) {
        if (++*seen > 20000) return;
        if (e.dir) {
            if (e.name == ".git" || e.name == "node_modules" || e.name == ".venv" || e.name == "venv" || e.name == "__pycache__" || e.name == "CMakeFiles" ||
                e.name == ".cache")
                continue;
            pio_files(dir + "/" + e.name, depth + 1, seen, pio, headers);
        } else if (e.name.ends_with(".pio.h")) {
            headers->push_back(dir + "/" + e.name);
        } else if (e.name.ends_with(".pio")) {
            pio->push_back(dir + "/" + e.name);
        }
    }
}

// pioasm's lines: bison's location, then the message
// (file:LINE.COL[-COL|-LINE.COL]: message).
std::vector<BuildProblem> pioasm_problems(const std::string& err, const std::string& path) {
    std::vector<BuildProblem> out;
    size_t at = 0;
    const std::string name = base_of(path);
    while (at < err.size()) {
        const size_t nl = std::min(err.find('\n', at), err.size());
        std::string_view l(err.data() + at, nl - at);
        at = nl + 1;
        const size_t sep = l.find(": ");
        if (sep == std::string_view::npos) continue;
        std::string_view loc = l.substr(0, sep);
        // (The file as pioasm was given it: its full path.)
        const size_t colon = loc.rfind(':');
        if (colon == std::string_view::npos || colon + 1 >= loc.size() || !std::isdigit(static_cast<u8>(loc[colon + 1]))) continue;
        const std::string_view file = loc.substr(0, colon);
        if (file != path && !file.ends_with("/" + name) && file != name) continue;
        BuildProblem p;
        p.path = path;
        p.line = static_cast<u32>(std::atoi(std::string(loc.substr(colon + 1)).c_str()));
        const size_t dot = loc.find('.', colon);
        if (dot != std::string_view::npos) p.col = static_cast<u32>(std::atoi(std::string(loc.substr(dot + 1)).c_str()));
        std::string_view msg = l.substr(sep + 2);
        if (msg.starts_with("warning, ")) p.severity = 2, msg.remove_prefix(9);
        p.message = std::string(msg);
        if (p.line > 0) out.push_back(std::move(p));
    }
    return out;
}

}  // namespace

void PioFeature::show() {
    if (!ui_) ui_ = std::make_shared<PioUi>();
    panels_.view_open(&ui_->doc, "PIO");
    if (debug_.board_stopped()) read();
    else fill(-1);
}

void PioFeature::stopped(bool stopped) {
    if (!ui_ || !ui_->doc || !panels_.tab_open(ui_->doc)) return;
    if (stopped) return read();
    if (ui_->reading) ++ui_->gen, ui_->reading = false, fill(-1);
}

void PioFeature::read() {
    PioUi& ui = *ui_;
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.board_config();
    const std::string chip = c ? c->board.chip : std::string();
    std::vector<u64> bases = pio_bases(chip);
    ui.rp2350 = bases.size() == 3;
    // (The SVD's PIO0 to PIO2 where it names them: a chip blit does not know by name.)
    if (const Svd* svd = debug_.svd()) {
        std::vector<u64> named;
        for (const char* n : {"PIO0", "PIO1", "PIO2"})
            if (const SvdPeripheral* p = svd->peripheral(n)) named.push_back(p->base);
        if (!named.empty()) bases = named, ui.rp2350 = named.size() == 3;
    }
    ui.why.clear();
    if (bases.empty()) {
        ui.why = chip.empty() ? "The board's chip is not known (its run configuration's chip): the PIO blocks are the RP2040's and RP2350's"
                              : chip + " has no PIO: the PIO blocks are the RP2040's and RP2350's (or an SVD's PIO0)";
        ui.read_once = true, ui.reading = false;
        return fill(-1);
    }
    // The project's programs: found once, on a worker (pio_programs_find).
    if (const std::string root = workspace_.build_root(); !ui.programs_known || ui.programs_root != root) {
        if (!ui.finding || ui.programs_root != root) programs_find(root);
    }

    // The registers: each block's CTRL to FLEVEL, IRQ, the pads, and the
    // machines' (never its RX FIFOs, which a read pops).
    const u64 gen = ++ui.gen;
    ui.reading = true;
    ui.blocks.assign(bases.size(), {});
    for (size_t i = 0; i < bases.size(); ++i) ui.blocks[i].index = static_cast<int>(i), ui.blocks[i].base = bases[i];
    fill(-1);
    debug_.debugger_line("set mem inaccessible-by-default off", [](bool, std::string) {});
    struct Parts {
        std::string head, irq, pads, sms;
        int left = 4;
    };
    auto pending = std::make_shared<size_t>(bases.size());
    for (size_t i = 0; i < bases.size(); ++i) {
        auto parts = std::make_shared<Parts>();
        auto one = [this, gen, i, parts, pending](std::string Parts::* which, std::string bytes) {
            if (!ui_ || ui_->gen != gen) return;
            (*parts).*which = std::move(bytes);
            if (--parts->left) return;
            PioBlock& b = ui_->blocks[i];
            pio_block_take(parts->head, parts->irq, parts->pads, parts->sms, &b);
            if (--*pending == 0) ui_->reading = false, ui_->read_once = true;
            fill(-1);
        };
        const u64 base = bases[i];
        debug_.read_memory(base, 16, [one](std::string b, u64) { one(&Parts::head, std::move(b)); });
        debug_.read_memory(base + 0x30, 4, [one](std::string b, u64) { one(&Parts::irq, std::move(b)); });
        debug_.read_memory(base + 0x3C, 8, [one](std::string b, u64) { one(&Parts::pads, std::move(b)); });
        debug_.read_memory(base + 0xC8, 0x60, [one](std::string b, u64) { one(&Parts::sms, std::move(b)); });
    }
}

// The project's programs, on a worker: pioasm's headers, and a .pio with
// none assembled here (pioasm's C output on its standard output), each
// with its lines in its .pio. Put in the PIO tab when they are found.
void PioFeature::programs_find(const std::string& root) {
    PioUi& ui = *ui_;
    ui.programs_root = root;
    ui.finding = true;
    const u64 gen = ++ui.finding_gen;
    tasks_.job([this, root, gen](std::stop_token stop) -> std::function<void()> {
        std::vector<PioProgram> programs;
        std::string note;
        std::vector<std::string> pios, headers;
        size_t seen = 0;
        if (!root.empty()) pio_files(root, 0, &seen, &pios, &headers);
        std::map<std::string, std::string> source_by_name;  // ("ws2812.pio" → its path)
        for (const std::string& p : pios) source_by_name.emplace(base_of(p), p);
        std::set<std::string> assembled;
        for (const std::string& h : headers) {
            if (stop.stop_requested()) return {};
            std::string text;
            if (!fs_read(h, &text, 1u << 20)) continue;
            std::vector<PioProgram> got = pio_header_programs(text, h);
            const std::string src = base_of(h).substr(0, base_of(h).size() - 2);  // (ws2812.pio.h → ws2812.pio)
            for (PioProgram& p : got)
                if (const auto it = source_by_name.find(src); it != source_by_name.end()) p.source = it->second;
            if (!got.empty()) assembled.insert(src);
            for (PioProgram& p : got) programs.push_back(std::move(p));
        }
        std::string pioasm;
        for (const std::string& p : pios) {
            if (assembled.contains(base_of(p)) || is_remote(p)) continue;
            if (stop.stop_requested()) return {};
            if (pioasm.empty()) pioasm = pioasm_find(root);
            if (pioasm.empty()) {
                note = base_of(p) + " has no header here (.pio.h) and pioasm is not installed: its machines' programs are not named";
                break;
            }
            std::string out, err, why;
            int code = 0;
            if (!engine_capture("", {pioasm, "-o", "c-sdk", p}, "", 10'000, stop, &out, &err, &code, &why) || code != 0) continue;
            for (PioProgram& prog : pio_header_programs(out, p)) {
                prog.source = p;
                programs.push_back(std::move(prog));
            }
        }
        // Each program's lines in its .pio.
        std::map<std::string, std::vector<std::pair<std::string, std::vector<i64>>>> lines_of;
        for (PioProgram& p : programs) {
            if (p.source.empty()) continue;
            if (!lines_of.contains(p.source)) {
                std::string text;
                fs_read(p.source, &text, 1u << 20);
                lines_of[p.source] = pio_source_lines(text);
            }
            for (const auto& [name, lines] : lines_of[p.source])
                if (name == p.name && lines.size() == p.words.size()) p.lines = lines;
        }
        return [this, gen, programs = std::move(programs), note = std::move(note)] mutable {
            if (!ui_ || ui_->finding_gen != gen) return;  // (asked again since)
            PioUi& u = *ui_;
            u.finding = false, u.programs_known = true;
            u.programs = std::move(programs), u.note = std::move(note);
            fill(-1);
        };
    });
}

// Found again when next wanted: after a build (its headers made anew), a
// .pio saved, or r.
void PioFeature::programs_forget() {
    if (ui_) ui_->programs_known = false;
}

void PioFeature::fill(i64 at) {
    PioUi& ui = *ui_;
    if (!panels_.tab_open(ui.doc)) return;
    if (at < 0) at = panels_.tab_cursor_line(ui.doc);
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    ui.lines.clear();
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    auto line = [&](std::string s, u8 st = 0, i64 prog = -1, i64 idx = -1) {
        add(s, st), add("\n", 0);
        ui.lines.push_back({std::move(s), st, prog, idx});
    };
    if (!ui.why.empty()) {
        line(ui.why);
    } else if (!ui.read_once && !ui.reading) {
        line("No board is stopped: the PIO's state machines are read at each stop (F5 starts a session)", 4);
    } else {
        std::string head = std::string("PIO state machines") + (ui.reading   ? " (reading\xE2\x80\xA6)"
                                                               : ui.finding ? " (finding the project's programs\xE2\x80\xA6)"
                                                                            : " at the last stop");
        head += " \xC2\xB7 " + std::to_string(ui.programs.size()) + (ui.programs.size() == 1 ? " program known" : " programs known");
        line(head, 0);
        line("Enter goes to a machine's instruction in its .pio \xC2\xB7 r reads again", 4);
        for (const PioBlock& b : ui.blocks) {
            if (!b.read && ui.reading) continue;
            for (PioLine& l : pio_lines(b, ui.programs, ui.rp2350)) line(std::move(l.text), l.style, l.program, l.index);
        }
        if (!ui.note.empty()) line(ui.note, 4);
    }
    if (!text.empty() && text.back() == '\n') text.pop_back(), ui.lines.pop_back();
    panels_.view_fill(ui.doc, std::move(text), std::move(off), std::move(style), std::min<i64>(at, static_cast<i64>(ui.lines.size()) - 1), 0);
}

bool PioFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->doc || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (!panels_.view_keys()) return false;
    PioUi& ui = *ui_;
    if (k.key == SDLK_R) {
        panels_.key_taken();
        if (!debug_.board_stopped()) return status_.notify("The PIO's state machines are read while a board's session is stopped", 1), true;
        ui.programs_known = false;  // (and the project's programs found again)
        read();
        return true;
    }
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    panels_.key_taken();
    const u64 at = docs_.front_cursor_line();
    if (at >= ui.lines.size()) return true;
    const PioLine& l = ui.lines[at];
    if (l.program < 0 || static_cast<size_t>(l.program) >= ui.programs.size()) return status_.notify("No program of the project's is known to be on this machine (its .pio.h, or a .pio pioasm assembles)"), true;
    const PioProgram& p = ui.programs[static_cast<size_t>(l.program)];
    const i64 src = static_cast<size_t>(l.index) < p.lines.size() ? p.lines[static_cast<size_t>(l.index)] : -1;
    if (!p.source.empty() && src >= 0) return docs_.go_to(p.source, static_cast<u32>(src + 1), 0), true;
    // (No .pio found for its header: the header's line of that word.)
    std::string text;
    if (fs_read(p.header, &text, 1u << 20)) {
        const std::string want = "// " + std::string(l.index < 10 ? " " : "") + std::to_string(l.index) + ":";
        u32 n = 1;
        bool in = false;
        for (size_t s = 0; s < text.size();) {
            const size_t nl = std::min(text.find('\n', s), text.size());
            const std::string_view ln(text.data() + s, nl - s);
            if (ln.find(p.name + "_program_instructions[]") != std::string_view::npos) in = true;
            if (in && ln.find(want) != std::string_view::npos) return docs_.go_to(p.header, n, 0), true;
            s = nl + 1, ++n;
        }
    }
    status_.notify(p.name + "'s .pio was not found in the project");
    return true;
}

std::string PioFeature::dump() {
    if (!ui_ || !ui_->doc) return "no pio tab";
    if (!panels_.tab_open(ui_->doc)) return "no pio tab";
    std::string out = panels_.tab_text(ui_->doc);
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

// ---------------------------------------------------------------- pioasm's check

void PioFeature::source_check(const std::string& path) {
    if (!ui_) ui_ = std::make_shared<PioUi>();
    PioUi& u = *ui_;
    const std::string full = full_path(path);
    u.programs_known = false;  // (its program, as the PIO tab knows it, found again next time)
    if (is_remote(full)) return;  // (another machine's: its build checks it)
    {
        std::lock_guard l(u.mu);
        if (u.busy) {
            u.again = full;
            return;
        }
        u.busy = true, u.ended = false;
    }
    if (u.worker.joinable()) u.worker.join();
    const std::string root = workspace_.build_root().empty() ? parent_of(full) : workspace_.build_root();
    u.worker = std::jthread([&u, full, root](std::stop_token stop) {
        const std::string pioasm = pioasm_find(root);
        std::vector<BuildProblem> found;
        std::string why;
        if (!pioasm.empty()) {
            std::string out, err;
            int code = 0;
            if (engine_capture("", {pioasm, "-o", "c-sdk", full, "/dev/null"}, "", 20'000, stop, &out, &err, &code, &why)) {
                found = pioasm_problems(err, full);
                if (code != 0 && found.empty()) why = err.empty() ? "it ended with " + std::to_string(code) : err.substr(0, err.find('\n'));
            }
        }
        std::lock_guard l(u.mu);
        u.found = std::move(found), u.check_why = why;
        u.ended = true;
        post_wake(Wake::kHdlLint);
    });
}

void PioFeature::check_done() {
    if (!ui_) return;
    PioUi& u = *ui_;
    std::vector<BuildProblem> found;
    std::string again, why;
    {
        std::lock_guard l(u.mu);
        if (!u.ended) return;
        u.ended = false, u.busy = false;
        found = std::move(u.found);
        again = std::exchange(u.again, {});
        why = std::exchange(u.check_why, {});
    }
    if (u.worker.joinable()) u.worker.join();
    // (A check that did not run to its end says nothing of the file: the
    // problems found before stay.)
    if (!why.empty()) status_.notify("pioasm did not check the file: " + why, 1);
    else if (u.heading) build_.forget_problems(u.heading);
    if (!found.empty()) panels_.problems(&u.heading, "PIO (pioasm)", std::move(found));
    if (!again.empty()) source_check(again);
    status_.redraw();
}


}  // namespace blit
