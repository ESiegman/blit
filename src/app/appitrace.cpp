// What a board's chip ran, instruction by instruction, recorded by the
// chip's own trace unit into its RAM (itraceunit.hpp says how each is set
// going): "Record an instruction trace" sets it going at a stop and lets
// the program run on; at the next stop the buffer is read, kept as a file
// and decoded (itrace.hpp). Shown as the lines that ran, in order, with
// where a wrapped or broken buffer lost its place; on the Trace tab, its
// functions along the instructions; and as coverage in the gutter.
#include "appitrace.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <optional>

#include "../core/addrsrc.hpp"
#include "../core/elf.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "itrace.hpp"
#include "itraceunit.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "strutil.hpp"
#include "svd.hpp"
#include "tests.hpp"

namespace blit {

namespace {

constexpr size_t kKept = 50;  // (recordings of a project's)
const char* const kRecord = "\"Record an instruction trace (or end it)\"";

// A recording decoded, with all that is shown of it.
struct TraceShown {
    std::string path, why;  // (why: it could not be read)
    ItRecording recording;
    ItTrace trace;
    ItSteps steps;
    std::vector<ItCovered> covered;
    std::string summary;
    bool rebuilt = false;  // (the program is another than was recorded)
};

std::shared_ptr<TraceShown> trace_read(const std::string& path) {
    auto d = std::make_shared<TraceShown>();
    d->path = path;
    std::string text;
    if (!fs_read(path, &text, 512u << 20)) return d->why = "Cannot read " + path, d;
    if (!it_read(text, &d->recording, &d->why)) return d;
    std::shared_ptr<const Elf> elf = Elf::read_file(d->recording.program, &d->why);
    ItImage image;
    if (!elf || !image.take(elf, &d->why)) return d->why = "The trace's program " + d->recording.program + " can't be read: " + d->why, d;
    d->why.clear();
    d->rebuilt = d->recording.code && image.sum() != d->recording.code;
    d->trace = it_decode(d->recording, image);
    if (!d->trace.why.empty()) return d->why = d->trace.why, d;
    const AddrSource source(elf);
    d->steps = it_steps(d->trace, image, source);
    d->covered = it_coverage(d->steps, source, image);
    d->summary = it_summary(d->trace, d->steps);
    return d;
}

}  // namespace

struct ItraceFeature::ItraceUi {
    // The recording under way.
    enum State : u8 { kIdle, kStarting, kRunning, kTaking } state = kIdle;
    u64 gen = 0;  // (what is answered for one before is dropped)
    ItUnit unit;
    std::string program, said;  // (said: that it records, until it has)
    u64 code = 0;
    Names names;
    ItSequence sequence;
    std::function<void(std::string why, Names names)> then;
    // The one shown.
    u64 doc = 0, load_gen = 0;
    bool loading = false;
    std::shared_ptr<TraceShown> shown;
    ItList list;
    std::map<std::string, std::string> mapped;  // (its sources' paths, where they are here)
};

ItraceFeature::ItraceFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug, TestAccess& tests)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), tests_(tests), ui_(std::make_unique<ItraceUi>()) {}
ItraceFeature::~ItraceFeature() = default;

// ---------------------------------------------------------------- recording

void ItraceFeature::record() {
    ItraceUi& ui = *ui_;
    if (ui.state == ItraceUi::kRunning) return debug_.debug_command("pause");  // (its stop ends it)
    if (ui.state != ItraceUi::kIdle) return status_.notify("An instruction trace is being recorded already");
    if (!debug_.board_stopped()) return status_.notify("An instruction trace starts at a stop of a board's session (F5): stop where it is to begin", 1);
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.board_config();
    if (!c) return status_.notify("No run configuration says which board this is (its \"chip\"): .blit/run.json", 1);
    const std::string root = workspace_.build_root(), chip = c->board.chip;
    std::string elf = !c->board.elf.empty() ? c->board.elf : c->program;
    if (!elf.empty() && elf[0] != '/' && !is_remote(elf)) elf = root + "/" + elf;
    if (elf.empty() || is_remote(elf)) return status_.notify("The program's ELF must be on this machine: a trace is decoded by its code", 1);

    // The chip's unit: the project's own first, then those blit knows.
    std::vector<ItUnit> units;
    std::string text, wrong;
    if (!root.empty() && fs_read(root + "/.blit/chip.json", &text)) units = it_units(text, it_built_in(), &wrong);
    if (!wrong.empty()) status_.notify(".blit/chip.json: " + wrong, 1);
    units.insert(units.end(), it_built_in().begin(), it_built_in().end());
    std::vector<std::string> chips{chip};
    std::map<std::string, u64> peripherals;
    if (const std::shared_ptr<const Svd> svd = debug_.board_svd(nullptr)) {
        chips.push_back(svd->device);
        for (const SvdPeripheral& p : svd->peripherals) peripherals[p.name] = p.base;
    }
    Names names;
    const ItUnit* unit = it_unit_of(units, chips, peripherals, &names);
    if (!unit)
        return status_.notify((chip.empty() ? std::string("The board's chip is not known (\"chip\" in its run configuration)") : "blit knows of no trace unit in " + chip) +
                              ": one can be described in .blit/chip.json (docs/embedded.md, \"An instruction trace from the chip\")", 1);
    ui.unit = *unit, ui.program = elf, ui.state = ItraceUi::kStarting;
    const u64 gen = ++ui.gen;
    tasks_.job([this, gen, elf, u = *unit, names](std::stop_token) mutable -> std::function<void()> {
        std::string why;
        u64 code = 0;
        if (const std::shared_ptr<const Elf> e = Elf::read_file(elf, &why)) {
            ItImage image;
            if (image.take(e, &why) && it_buffer(u, *e, &names, &why)) code = image.sum();
        }
        return [this, gen, code, why, names] {
            if (ui_->gen != gen) return;
            if (!code) return failed(why);
            ui_->code = code;
            // (gdb's memory map leaves the units' registers out: they are let in.)
            debug_.debugger_line("set mem inaccessible-by-default off", [](bool, std::string) {});
            steps(ui_->unit.start, names, [this](std::string bad, Names left) {
                if (!bad.empty()) return failed(bad);
                ui_->names = std::move(left);
                ui_->state = ItraceUi::kRunning;
                debug_.debug_command("continue");
                ui_->said = "Recording what " + base_name(ui_->program) + " runs (" + ui_->unit.name + "): the next stop ends it, or " + kRecord;
                status_.notify(ui_->said);
            });
        };
    });
}

void ItraceFeature::failed(const std::string& why) {
    ui_->state = ItraceUi::kIdle, ++ui_->gen, ui_->then = {};
    status_.unnotify(ui_->said);
    status_.notify("No instruction trace: " + why, 1);
}

// Steps run on the stopped board, one read or write after the other.
void ItraceFeature::steps(std::vector<std::string> steps, Names names, std::function<void(std::string why, Names names)> then) {
    ui_->sequence = ItSequence(std::move(steps), std::move(names));
    ui_->then = std::move(then);
    step();
}

void ItraceFeature::step() {
    const ItSequence::Act a = ui_->sequence.ask();
    const u64 gen = ui_->gen;
    if (a.kind == ItSequence::Act::kDone || a.kind == ItSequence::Act::kFailed) {
        const auto then = std::exchange(ui_->then, {});
        return then(a.why, ui_->sequence.names());
    }
    const std::string at = it_hex(a.addr);
    if (a.kind == ItSequence::Act::kRead)
        return debug_.read_memory(a.addr, 4, [this, gen, at](std::string b, u64) {
            if (ui_->gen != gen) return;
            if (b.size() < 4) return failed("the register at " + at + " could not be read");
            u32 v = 0;
            for (int i = 3; i >= 0; --i) v = v << 8 | static_cast<u8>(b[static_cast<size_t>(i)]);
            ui_->sequence.told(v);
            step();
        });
    // (In C, whatever language the frame is in.)
    debug_.debugger_line("with language c -- set var *(unsigned int*)" + at + " = " + std::to_string(a.value) + "U", [this, gen, at](bool ok, std::string out) {
        if (ui_->gen != gen) return;
        if (!ok) return failed("the register at " + at + " could not be written: " + out.substr(0, out.find('\n')));
        step();
    });
}

void ItraceFeature::stopped(bool stopped) {
    ItraceUi& ui = *ui_;
    if (!stopped) {
        if (ui.state != ItraceUi::kIdle) failed("the session ended before it was read");
        return;
    }
    if (ui.state == ItraceUi::kRunning) take();
}

// At the stop: the unit stopped, its buffer read.
void ItraceFeature::take() {
    ItraceUi& ui = *ui_;
    ui.state = ItraceUi::kTaking;
    status_.unnotify(ui.said);
    const u64 gen = ui.gen;
    debug_.debugger_line("p/x $pc", [this, gen](bool ok, std::string out) {
        if (ui_->gen != gen) return;
        // (Where it stopped: the last lines ran up to there.)
        if (const size_t eq = out.find("= 0x"); ok && eq != std::string::npos) ui_->names["with stop"] = std::strtoull(out.c_str() + eq + 2, nullptr, 16);
        steps(ui_->unit.stop, ui_->names, [this, gen](std::string bad, Names names) {
            if (!bad.empty()) return failed(bad);
            const u64 size = names.contains("size") ? names["size"] : 0;
            if (ui_->unit.fifo.empty())
                return debug_.read_memory(names["base"], size, [this, gen, size, names](std::string bytes, u64) {
                    if (ui_->gen != gen) return;
                    if (bytes.size() < size) return failed("only " + std::to_string(bytes.size()) + " of the buffer's " + std::to_string(size) + " bytes could be read");
                    keep(names, std::move(bytes));
                });
            // A register that gives the next word each time it is read: by
            // gdb's Python, as one command (gdb's DAP is run by it too).
            std::string why;
            std::optional<u64> need;
            const std::optional<u64> from = it_sum(ui_->unit.fifo, names, {}, &need, &why);
            if (!from) return failed("where its buffer is read: " + why);
            debug_.debugger_line("python print('words:' + ''.join(gdb.selected_inferior().read_memory(" + std::to_string(*from) + ", 4).tobytes().hex() for _ in range(" + std::to_string(size / 4) + ")))",
                                 [this, gen, names](bool read, std::string said) {
                                     if (ui_->gen != gen) return;
                                     const size_t w = said.find("words:");
                                     if (!read || w == std::string::npos) return failed("its buffer could not be read: " + said.substr(0, said.find('\n')));
                                     std::string bytes;
                                     auto digit = [](char d) { return d >= '0' && d <= '9' ? d - '0' : d >= 'a' && d <= 'f' ? d - 'a' + 10 : -1; };
                                     for (size_t i = w + 6; i + 1 < said.size() && digit(said[i]) >= 0 && digit(said[i + 1]) >= 0; i += 2)
                                         bytes += static_cast<char>(digit(said[i]) << 4 | digit(said[i + 1]));
                                     keep(names, std::move(bytes));
                                 });
        });
    });
}

// The recording kept as a file of the project's, and shown.
void ItraceFeature::keep(Names names, std::string memory) {
    ItraceUi& ui = *ui_;
    ItRecording r = it_recorded(ui.unit, names, std::move(memory));
    ui.state = ItraceUi::kIdle, ++ui.gen;
    r.program = ui.program, r.code = ui.code;
    if (r.bytes.empty()) return status_.notify("The trace unit wrote nothing: " + ui.unit.name + " was set going, and its buffer is empty", 1);
    const std::string dir = project_state(workspace_.build_root(), "traces");
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", std::localtime(&now));
    std::string name = base_name(ui.program), err;
    name = when + ("-" + name.substr(0, name.find_last_of('.')));
    std::string path = dir + "/" + name + ".itrace";
    for (int i = 2; fs_kind(path); ++i) path = dir + "/" + name + "-" + std::to_string(i) + ".itrace";
    if (!fs_mkdirs(dir, &err) || !fs_write(path, it_write(r), &err)) return status_.notify("The instruction trace could not be kept: " + err, 2);
    if (!is_remote(dir)) {  // (the oldest go)
        std::vector<std::string> kept;
        for (const FsEntry& e : fs_list(dir))
            if (!e.dir && e.name.ends_with(".itrace")) kept.push_back(e.name);
        std::ranges::sort(kept);
        for (size_t i = 0; i + kKept < kept.size(); ++i) ::unlink((dir + "/" + kept[i]).c_str());
    }
    open(path);
}

// ---------------------------------------------------------------- shown

bool ItraceFeature::open(const std::string& path) {
    load(path, [this] { fill(); });
    return true;
}

// A recording decoded, off the main thread, then its lines' text made of
// its sources; `then` once they are ui_'s.
void ItraceFeature::load(const std::string& path, std::function<void()> then) {
    const u64 gen = ++ui_->load_gen;
    ui_->loading = true;
    tasks_.job([this, gen, path, then](std::stop_token) -> std::function<void()> {
        std::shared_ptr<TraceShown> d = trace_read(path);
        return [this, gen, d, then] {
            if (ui_->load_gen != gen) return;
            if (!d->why.empty()) return ui_->loading = false, status_.notify("The instruction trace can't be shown: " + d->why, 1);
            std::map<std::string, std::string> mapped;
            for (const ItCovered& c : d->covered) {
                const std::string here = debug_.path_mapped(c.path);
                mapped[c.path] = here.empty() ? c.path : here;
            }
            tasks_.job([this, gen, d, mapped, then](std::stop_token) -> std::function<void()> {
                std::vector<std::string> head{d->summary + " \xC2\xB7 " + (d->recording.chip.empty() ? it_format(d->recording.format)->name : d->recording.chip) + ", " + base_name(d->recording.program)};
                if (d->rebuilt) head.emplace_back("The program has been built again since: these lines may not be the ones that ran");
                if (d->recording.wrapped) head.emplace_back("The buffer was full and older instructions were written over: these are the last that ran");
                head.emplace_back("Enter goes to the line \xC2\xB7 n to where the place was lost \xC2\xB7 t the timeline \xC2\xB7 c the coverage");
                head.emplace_back();
                std::map<u32, std::vector<std::string>> files;
                const auto line_of = [&](u32 file, u32 line) {
                    const auto [i, fresh] = files.try_emplace(file);
                    std::string text;
                    const auto at = mapped.find(d->steps.names[file]);
                    if (fresh && at != mapped.end() && !is_remote(at->second) && fs_read(at->second, &text)) i->second = split_lines(text);
                    return line && line <= i->second.size() ? i->second[line - 1] : std::string();
                };
                auto list = std::make_shared<ItList>(it_list(d->recording, d->trace, d->steps, line_of, head));
                return [this, gen, d, mapped, list, then] {
                    if (ui_->load_gen != gen) return;
                    ui_->loading = false;
                    ui_->shown = d, ui_->list = std::move(*list), ui_->mapped = mapped;
                    then();
                };
            });
        };
    });
}

void ItraceFeature::fill() {
    ItraceUi& ui = *ui_;
    panels_.view_open(&ui.doc, "Instruction trace");
    panels_.view_fill(ui.doc, ui.list.text, ui.list.off, ui.list.style, 0, 0);
    debug_.view_faults(ui.doc);
}

// `then` with a recording read: the last one shown or, with none, the
// project's newest, else one asked for.
void ItraceFeature::with_trace(std::function<void()> then) {
    if (ui_->shown) return then();
    const std::string root = workspace_.build_root();
    const std::string dir = root.empty() ? std::string() : project_state(root, "traces");
    std::string newest;
    if (!dir.empty() && !is_remote(dir))
        for (const FsEntry& e : fs_list(dir))
            if (!e.dir && e.name.ends_with(".itrace")) newest = std::max(newest, e.name);
    if (!newest.empty()) return load(dir + "/" + newest, std::move(then));
    status_.ask_file("Open an instruction trace (.itrace; " + std::string(kRecord) + " makes one)", root.empty() ? std::string() : root + "/", [this, then](const std::string& path) {
        if (!path.empty()) load(full_path(path), then);
    });
}

void ItraceFeature::show() {
    with_trace([this] { fill(); });
}

void ItraceFeature::timeline() {
    with_trace([this] { panels_.open_trace(ui_->shown->path); });
}

void ItraceFeature::coverage() {
    with_trace([this] {
        std::vector<std::pair<std::string, FileCoverage>> files;
        size_t ran = 0, all = 0;
        for (const ItCovered& c : ui_->shown->covered) {
            FileCoverage f;
            f.hit = c.hit, f.missed = c.missed;
            f.percent = 100.0 * static_cast<double>(c.hit.size()) / static_cast<double>(std::max<size_t>(1, c.hit.size() + c.missed.size()));
            ran += c.hit.size(), all += c.hit.size() + c.missed.size();
            files.emplace_back(ui_->mapped[c.path], std::move(f));
        }
        const size_t n = tests_.test_take_coverage(std::move(files), workspace_.build_root());
        if (!n) return status_.notify("None of the files it ran in are in the folder open here", 1);
        status_.notify("The trace ran " + std::to_string(ran) + " of " + std::to_string(all) + " lines in " + std::to_string(n) + (n == 1 ? " file" : " files") + ", marked in the gutter");
    });
}

bool ItraceFeature::key(const SDL_KeyboardEvent& k) {
    ItraceUi& ui = *ui_;
    if (!ui.doc || !ui.shown || !panels_.tab_in_front(ui.doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) || !panels_.view_keys()) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const i64 at = panels_.tab_cursor_line(ui.doc);
    if ((k.key == SDLK_T || k.key == SDLK_C) && !shift) {
        panels_.key_taken();
        return k.key == SDLK_T ? timeline() : coverage(), true;
    }
    if (k.key == SDLK_N) {  // (round from the last to the first; N: the one before)
        panels_.key_taken();
        const std::vector<u32>& rows = ui.list.lost;
        if (rows.empty()) return status_.notify("Its place was never lost"), true;
        i64 to = shift ? rows.back() : rows.front();
        for (const u32 r : rows) {
            if (shift && r < at) to = r;
            if (!shift && r > at) {
                to = r;
                break;
            }
        }
        panels_.view_fill(ui.doc, ui.list.text, ui.list.off, ui.list.style, to, 0);
        debug_.view_faults(ui.doc);
        return true;
    }
    if (shift || (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER)) return false;
    panels_.key_taken();
    const i64 step = at >= 0 && static_cast<size_t>(at) < ui.list.steps.size() ? ui.list.steps[static_cast<size_t>(at)] : -1;
    if (step < 0) return true;
    const ItStep& s = ui.shown->steps.steps[static_cast<size_t>(step)];
    if (!s.line) return status_.notify("No line of source is known there"), true;
    docs_.go_to(ui.mapped[ui.shown->steps.names[s.path]], s.line, 0);
    return true;
}

std::string ItraceFeature::dump() {
    if (ui_->state != ItraceUi::kIdle) return ui_->state == ItraceUi::kRunning ? "recording" : "at the trace unit";
    if (ui_->loading) return "decoding";
    if (!ui_->doc || !panels_.tab_open(ui_->doc)) return "no instruction trace tab";
    std::string out = panels_.tab_text(ui_->doc);
    std::ranges::replace(out, '\n', '|');
    return out;
}

}  // namespace blit
