// Firmware images opened as what they are (milestone 18, the embedded
// design's E12; fwimage.hpp reads them): an ELF, Intel HEX, S-records, UF2,
// an ESP32's app image or a raw .bin in a tab of its ranges (an ELF's
// segments, sections and symbols too); Enter on one shows its bytes.
// "Compare with another image..." lists where two differ; "Read the flash
// back and compare" reads what the board's flash holds where its image
// goes, through the board's session while it is stopped, else through
// OpenOCD (dump_image), and compares the two.
#include <memory>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <format>
#include <mutex>
#include <thread>

#include "doc.hpp"
#include "addrsrc.hpp"
#include "build.hpp"
#include "strutil.hpp"
#include "appfwimage.hpp"
#include "debugger.hpp"
#include "elf.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "fwimage.hpp"
#include "job.hpp"
#include "mainqueue.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

struct FwImageFeature::FwUi {
    struct Line {
        u64 addr = 0, len = 0;
        std::string name;
        std::string bytes;  // (an ELF section's own: shown where it runs, not where it is stored)
        bool has_bytes = false;
        bool open = false;  // (it has bytes to show)
        bool symbol = false, function = false;  // (a symbol's line: Enter goes to its source, d disassembles a function)
    };
    struct View {
        std::string name, other_name, path;
        std::shared_ptr<const FwImage> img, other;  // (other: a comparison's second image)
        std::vector<FwDiff> diffs;
        std::vector<Line> lines;
        bool by_addr = false, compare = false;
        std::shared_ptr<AddrSource> src;  // (its addresses to source, made when first asked)
    };
    struct Done {
        u64 doc = 0;
        std::string why;
        std::shared_ptr<FwImage> img, other;
        std::string name, other_name, path;  // (path: the first image's file, where it has one)
        bool compare = false;
    };
    std::map<u64, View> views;
    std::mutex mu;
    std::vector<Done> done;
    std::vector<std::jthread> threads;
    int busy = 0;
    std::unique_ptr<Jobs> jobs;
    u64 readback_doc = 0;
};

namespace {

std::string base_of(const std::string& p) { return std::string(path_base(p)); }

std::string size_text(u64 b) {
    char out[32];
    if (b < 1024) std::snprintf(out, sizeof out, "%llu B", static_cast<unsigned long long>(b));
    else if (b < 1024 * 1024) std::snprintf(out, sizeof out, "%.1f KB", static_cast<double>(b) / 1024);
    else std::snprintf(out, sizeof out, "%.2f MB", static_cast<double>(b) / (1024 * 1024));
    return out;
}

std::string hex32(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%08llx", static_cast<unsigned long long>(v));
    return b;
}

std::string span(u64 a, u64 len) { return len <= 1 ? hex32(a) : hex32(a) + "\xE2\x80\x93" + hex32(a + len - 1); }

// A file read whole and as an image, on a worker.
bool read_image(const std::string& path, std::shared_ptr<FwImage>* out, std::string* why, std::stop_token stop) {
    std::string bytes;
    if (!fs_read_whole(path, &bytes, why, Elf::kMaxFile, stop)) return false;
    const std::string kind = fw_kind(base_of(path), std::string_view(bytes).substr(0, 64));
    if (kind.empty()) return *why = base_of(path) + " is not an image blit reads (an ELF, Intel HEX, S-records, UF2, an ESP image or a .bin)", false;
    auto img = std::make_shared<FwImage>();
    if (!fw_read(std::move(bytes), kind, img.get(), why)) return *why = base_of(path) + ": " + *why, false;
    *out = std::move(img);
    return true;
}

}  // namespace

bool FwImageFeature::path(const std::string& path) {
    const std::string name = base_of(path);
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = name.substr(dot);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    static const char* kExts[] = {".elf", ".axf", ".hex", ".ihex", ".ihx", ".srec", ".s19", ".s28", ".s37", ".mot", ".uf2", ".bin"};
    if (std::ranges::none_of(kExts, [&](const char* e) { return ext == e; })) return false;
    std::string head;
    if (!fs_read(path, &head, 64)) return false;
    return !fw_kind(name, head).empty();
}

// A tab for the image, read on a worker.
bool FwImageFeature::open(const std::string& path) {
    if (!fwui_) fwui_ = std::make_shared<FwUi>();
    Doc* d = docs_.new_doc();
    d->title = base_of(path);
    d->read_only = true;
    d->no_numbers = true;
    d->ed.path.clear();
    const u64 id = d->id;
    fwui_->views[id].name = base_of(path);
    fwui_->views[id].path = path;
    docs_.show_doc(d->id);
    panels_.view_fill(d->id, "Reading " + base_of(path) + "\xE2\x80\xA6", {0}, {4}, 0, 0);
    std::shared_ptr<FwUi> keep = fwui_;
    ++keep->busy;
    keep->threads.emplace_back([keep, id, path](std::stop_token stop) {
        FwUi::Done r;
        r.doc = id, r.name = base_of(path);
        read_image(path, &r.img, &r.why, stop);
        std::lock_guard l(keep->mu);
        keep->done.push_back(std::move(r));
        post_wake(Wake::kImage);
    });
    return true;
}

// The image tab's lines: its kind, size and entry; what its header says;
// its ranges; an ELF's segments, sections and symbols.
void FwImageFeature::fill(u64 id, i64 at) {
    Doc* d = docs_.find_doc(id);
    if (!d || !fwui_ || !fwui_->views.contains(id)) return;
    FwUi::View& v = fwui_->views[id];
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    v.lines.clear();
    auto line = [&](std::string s, u8 st, FwUi::Line l = {}) {
        add(s + "\n", st);
        v.lines.push_back(std::move(l));
    };
    if (v.compare) {
        const FwImage& a = *v.img;
        const FwImage& b = *v.other;
        if (v.diffs.empty()) {
            line(v.name + " \xE2\x87\x84 " + v.other_name + ": the same (" + size_text(a.total()) + " in " + std::to_string(a.ranges.size()) + (a.ranges.size() == 1 ? " range)" : " ranges)"), 3);
        } else {
            line(v.name + " \xE2\x87\x84 " + v.other_name + ": " + std::to_string(v.diffs.size()) + (v.diffs.size() == 1 ? " difference" : " differences"), 3);
        }
        line(v.name + ": " + a.format + ", " + size_text(a.total()) + " \xC2\xB7 " + v.other_name + ": " + b.format + ", " + size_text(b.total()), 4);
        for (const FwDiff& f : v.diffs) {
            FwUi::Line l;
            l.addr = f.addr, l.len = f.len, l.open = true;
            l.name = span(f.addr, f.len);
            const std::string what = f.kind == 0 ? "differ" : f.kind == 1 ? "only in " + v.name : "only in " + v.other_name;
            line("  " + span(f.addr, f.len) + "  " + size_text(f.len) + "  " + what, 0, std::move(l));
        }
        panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), at, 0);
        return;
    }
    const FwImage& img = *v.img;
    std::string head = v.name + " \xC2\xB7 " + img.format + " \xC2\xB7 " + size_text(img.total()) + " in " + std::to_string(img.ranges.size()) + (img.ranges.size() == 1 ? " range" : " ranges");
    if (img.has_entry) head += " \xC2\xB7 entry " + hex32(img.entry);
    line(head, 3);
    if (!img.facts.empty()) {
        std::string f;
        for (const std::string& s : img.facts) f += (f.empty() ? "" : " \xC2\xB7 ") + s;
        line(f, 4);
    }
    line("Ranges", 4);
    for (const FwRange& r : img.ranges) {
        FwUi::Line l;
        l.addr = r.addr, l.len = r.bytes.size(), l.open = true, l.name = span(r.addr, r.bytes.size());
        line("  " + span(r.addr, r.bytes.size()) + "  " + size_text(r.bytes.size()) + (r.from.empty() ? "" : "  " + r.from), 0, std::move(l));
    }
    if (const Elf* e = img.elf.get()) {
        line("Segments", 4);
        for (const ElfSegment& s : e->segments()) {
            if (s.type != 1) continue;
            const std::string flags = std::string(s.flags & 4 ? "R" : "") + (s.flags & 2 ? "W" : "") + (s.flags & 1 ? "X" : "");
            line("  LOAD  " + hex32(s.vaddr) + (s.paddr != s.vaddr ? " (stored at " + hex32(s.paddr) + ")" : "") + "  file " + size_text(s.filesz) + "  memory " + size_text(s.memsz) + "  " + flags, 0);
        }
        line("Sections", 4);
        for (const ElfSection& s : e->sections()) {
            if (!(s.flags & 2) || !s.size) continue;  // (SHF_ALLOC: those in memory)
            const char* kind = s.type == 8 ? "zeroed" : s.flags & 4 ? "code" : s.flags & 1 ? "data" : "read-only";
            FwUi::Line l;
            l.addr = s.addr, l.len = s.size, l.name = std::string(s.name);
            if (s.type != 8) l.bytes = std::string(e->data(s)), l.has_bytes = l.open = true;
            line("  " + std::string(s.name) + "  " + hex32(s.addr) + "  " + size_text(s.size) + "  " + kind, 0, std::move(l));
        }
        std::vector<const ElfSymbol*> syms;
        for (const ElfSymbol& s : e->symbols())
            if (s.size && (s.type == 1 || s.type == 2)) syms.push_back(&s);
        if (v.by_addr) std::ranges::stable_sort(syms, [](const ElfSymbol* a, const ElfSymbol* b) { return a->value < b->value; });
        else std::ranges::stable_sort(syms, [](const ElfSymbol* a, const ElfSymbol* b) { return a->size > b->size; });
        line(std::string("Symbols, ") + (v.by_addr ? "by address" : "biggest first") + " (s sorts)" + (syms.size() > 500 ? ", the first 500 of " + std::to_string(syms.size()) : ""), 4);
        for (size_t i = 0; i < syms.size() && i < 500; ++i) {
            const ElfSymbol& s = *syms[i];
            FwUi::Line l;
            l.addr = s.value, l.len = s.size, l.name = std::string(s.name);
            l.symbol = true, l.function = s.type == 2;
            for (const ElfSection& sec : e->sections())
                if (sec.type != 8 && (sec.flags & 2) && s.value >= sec.addr && s.value + s.size <= sec.addr + sec.size) {
                    l.bytes = std::string(e->data(sec).substr(static_cast<size_t>(s.value - sec.addr), static_cast<size_t>(s.size)));
                    l.has_bytes = l.open = true;
                }
            line("  " + std::string(s.name) + "  " + hex32(s.value) + "  " + size_text(s.size) + "  " + (s.type == 2 ? "function" : "object"), 0, std::move(l));
        }
    }
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), at, 0);
}

void FwImageFeature::done() {
    if (!fwui_) return;
    FwUi& ui = *fwui_;
    std::vector<FwUi::Done> done;
    {
        std::lock_guard l(ui.mu);
        done.swap(ui.done);
    }
    for (FwUi::Done& r : done) {
        --ui.busy;
        u64 id = r.doc;
        if (r.compare) {  // (a comparison: its own tab)
            if (!r.why.empty()) {
                status_.notify(r.why, 1);
                continue;
            }
            Doc* d = docs_.new_doc();
            d->title = r.name + " \xE2\x87\x84 " + r.other_name;
            d->read_only = true;
            d->no_numbers = true;
            id = d->id;
            FwUi::View& v = ui.views[id];
            v.compare = true;
            v.name = r.name, v.other_name = r.other_name, v.path = r.path;
            v.diffs = fw_compare(*r.img, *r.other);
            v.img = std::move(r.img), v.other = std::move(r.other);
            docs_.show_doc(d->id);
            fill(id, 0);
            continue;
        }
        Doc* d = docs_.find_doc(id);
        if (!d) {
            ui.views.erase(id);
            continue;
        }
        if (!r.why.empty()) {
            panels_.view_fill(d->id, r.why, {0}, {4}, 0, 0);
            continue;
        }
        ui.views[id].img = std::move(r.img);
        fill(id, 0);
    }
    status_.redraw();
}

bool FwImageFeature::busy() const { return fwui_ && fwui_->busy > 0; }

// The tab's keys: Enter on a range, a section or a difference shows its
// bytes (a difference's: both images' there), on a symbol goes to its
// source (by the ELF's debug information); x shows a symbol's bytes, d
// disassembles a function; s sorts the symbols by size or by address.
bool FwImageFeature::key(const SDL_KeyboardEvent& k) {
    if (!fwui_ || !docs_.front_doc() || !fwui_->views.contains(docs_.front_doc()->id)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (!panels_.view_keys()) return false;
    const u64 id = docs_.front_doc()->id;
    FwUi::View& v = fwui_->views[id];
    if (!v.img) return false;
    const u64 line = docs_.front_cursor_line();
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    if (k.key == SDLK_S && !shift && !v.compare) {
        panels_.key_taken();
        v.by_addr = !v.by_addr;
        fill(id, static_cast<i64>(line));
        return true;
    }
    const bool enter = (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift;
    if (!enter && !((k.key == SDLK_X || k.key == SDLK_D) && !shift && !v.compare)) return false;
    panels_.key_taken();
    if (line >= v.lines.size()) return true;
    const FwUi::Line l = v.lines[line];
    if (k.key == SDLK_D) {  // (a function's instructions, by the toolchain's objdump)
        if (!l.function || v.path.empty() || is_remote(v.path)) return status_.notify(l.function ? "Its file is on another machine: not disassembled here" : "d disassembles a function: on a function's line", 1), true;
        disassemble(v.path, v.img->elf ? v.img->elf->machine() : 0, l.name, l.addr, l.len);
        return true;
    }
    if (enter && l.symbol && v.img->elf) {  // (its source, where the debug information has it)
        if (!v.src) v.src = std::make_shared<AddrSource>(v.img->elf);
        std::string path;
        u32 at = 0;
        const std::vector<SourceFrame> frames = v.src->lookup(l.addr);
        for (auto f = frames.rbegin(); f != frames.rend() && path.empty(); ++f)
            if (!f->path.empty() && f->line) path = f->path, at = f->line;
        if (!path.empty()) {
            // (A path as the build had it, moved since or mapped: the file of
            // that name beside the ELF, else in the folder.)
            if (fs_kind(path) != 1 && !v.path.empty()) {
                const std::string base = path.substr(path.rfind('/') + 1), dir = v.path.substr(0, v.path.rfind('/'));
                if (fs_kind(dir + "/" + base) == 1) path = dir + "/" + base;
                else if (const std::vector<std::string> found = workspace_.build_root().empty() || is_remote(workspace_.build_root()) ? std::vector<std::string>() : files_under(workspace_.build_root(), {"/" + base}, 5, 1); !found.empty()) path = found.front();
            }
            if (fs_kind(path) == 1 || is_remote(path)) {
                docs_.open_place(path, at, 0);
                return true;
            }
            status_.notify(l.name + " is at " + path + ":" + std::to_string(at) + ", not found here: its bytes (x)", 1);
            return true;
        }
        status_.notify((v.src->has_debug() ? "The debug information does not place " + l.name : "No debug information in " + v.name + " (built without -g?)") + ": x shows its bytes, d its instructions", 1);
        return true;
    }
    if (!l.open) return true;
    constexpr u64 kMost = 1u << 20;  // (a megabyte shown at most)
    const u64 len = std::min(l.len, kMost);
    std::string text;
    if (v.compare) {  // (both images there, 64 bytes about the difference)
        const u64 from = l.addr > 16 ? (l.addr - 16) & ~u64{15} : 0, n = std::min<u64>(std::max<u64>(l.len + 32, 64), kMost);
        text = v.name + "\n" + fw_hex(*v.img, from, n) + "\n" + v.other_name + "\n" + fw_hex(*v.other, from, n);
    } else if (l.has_bytes) {
        FwImage one;
        one.ranges.push_back({l.addr, l.bytes.substr(0, static_cast<size_t>(len)), {}});
        text = fw_hex(one, l.addr, len);
    } else {
        text = fw_hex(*v.img, l.addr, len);
    }
    if (l.len > kMost) text += "(the first " + size_text(kMost) + " of " + size_text(l.len) + ")\n";
    const std::string title = v.name + ": " + l.name;
    Doc* d = docs_.new_doc();
    d->title = title;
    d->read_only = true;
    d->no_numbers = true;
    docs_.show_doc(d->id);
    panels_.view_fill(d->id, std::move(text), {}, {}, 0, 0);
    return true;
}

// A function of an ELF here disassembled with its source lines: by its
// machine's cross objdump (Arm's, RISC-V's, Xtensa's), else llvm-objdump
// (every machine's), else the system's; in a tab of its own.
void FwImageFeature::disassemble(const std::string& elf, u16 machine, const std::string& name, u64 addr, u64 len) {
    const std::string cross = machine == 40    ? "arm-none-eabi-objdump"
                              : machine == 243 ? "riscv64-unknown-elf-objdump riscv32-esp-elf-objdump riscv64-elf-objdump"
                              : machine == 94  ? "xtensa-esp32-elf-objdump xtensa-esp32s3-elf-objdump xtensa-esp-elf-objdump"
                                               : "";
    const std::string cmd = "for o in " + cross + " llvm-objdump objdump; do command -v \"$o\" >/dev/null 2>&1 && exec \"$o\" -d -l -C " +
                            std::format("--start-address=0x{:x} --stop-address=0x{:x} ", addr, addr + std::max<u64>(len, 2)) + sh_word(elf) +
                            "; done; echo 'no objdump' >&2; exit 127";
    const std::string dir = elf.substr(0, elf.rfind('/')), title = elf.substr(elf.rfind('/') + 1) + ": " + name + " (instructions)";
    tasks_.job([=, this](std::stop_token) -> std::function<void()> {
        std::string out;
        const bool ok = fs_run(dir, cmd, &out, 60'000);
        // (objdump's own header, down to the function's label, left out.)
        if (const size_t at = out.find(">:\n"); at != std::string::npos) out = out.substr(out.rfind('\n', at) + 1);
        if (!ok || out.find(">:") == std::string::npos)
            return [this, name, machine] { status_.notify("Could not disassemble " + name + (machine == 40 ? ": arm-none-eabi-objdump or llvm-objdump installed?" : ": an objdump for its machine installed?"), 1); };
        return [this, title, out = std::move(out)] mutable {
            Doc* d = docs_.new_doc();
            d->title = title;
            d->read_only = true;
            d->no_numbers = true;
            docs_.show_doc(d->id);
            panels_.view_fill(d->id, std::move(out), {}, {}, 0, 0);
        };
    });
}

// The image "Compare with another image..." and the read-back start from:
// the image tab in front, else the board's firmware.
std::string FwImageFeature::board_image() {
    const BuildTask* c = build_.board_config();
    if (!c) return {};
    const std::string root = workspace_.build_root();
    std::string p = !c->board.elf.empty() ? c->board.elf : c->program;
    if (!p.empty() && p[0] != '/' && !is_remote(p)) p = root + "/" + p;
    return p;
}

void FwImageFeature::compare_ask() {
    std::string a;
    if (fwui_ && docs_.front_doc() && fwui_->views.contains(docs_.front_doc()->id)) a = fwui_->views[docs_.front_doc()->id].path;
    if (a.empty()) a = board_image();
    if (a.empty()) return status_.notify("Open an image first, or give a run configuration a board", 1);
    status_.ask_file("Compare " + base_of(a) + " with", {}, [this, a](const std::string& typed) {
        if (typed.empty()) return;
        const std::string b = typed[0] == '/' ? typed : workspace_.build_root() + "/" + typed;
        if (!fwui_) fwui_ = std::make_shared<FwUi>();
        std::shared_ptr<FwUi> keep = fwui_;
        ++keep->busy;
        keep->threads.emplace_back([keep, a, b](std::stop_token stop) {
            FwUi::Done r;
            r.compare = true, r.name = base_of(a), r.other_name = base_of(b), r.path = a;
            if (read_image(a, &r.img, &r.why, stop)) read_image(b, &r.other, &r.why, stop);
            std::lock_guard l(keep->mu);
            keep->done.push_back(std::move(r));
            post_wake(Wake::kImage);
        });
    });
}

// "Read the flash back and compare": the board's image read, then what is
// where it goes read from the board: through its session while it is
// stopped (readMemory), else through OpenOCD (dump_image, the board
// running on); the two compared in a tab.
void FwImageFeature::readback() {
    const std::string path = board_image();
    if (path.empty()) return status_.notify("No run configuration has a board", 1);
    if (is_remote(path)) return status_.notify("Reading back another machine's board is not had yet", 1);
    if (!fwui_) fwui_ = std::make_shared<FwUi>();
    std::shared_ptr<FwUi> keep = fwui_;
    std::string why;
    std::shared_ptr<FwImage> img;
    if (!read_image(path, &img, &why, {})) return status_.notify(why, 1);
    std::shared_ptr<const FwImage> want = img;
    auto compare = [keep, want, path, name = base_of(path)](std::shared_ptr<FwImage> got, std::string failed) {
        FwUi::Done r;
        r.compare = true, r.name = name, r.other_name = "the flash", r.path = path;
        r.img = std::const_pointer_cast<FwImage>(want), r.other = std::move(got), r.why = std::move(failed);
        {
            std::lock_guard l(keep->mu);
            keep->done.push_back(std::move(r));
        }
        post_wake(Wake::kImage);
    };
    if (debug_.board_stopped()) {
        status_.notify("Reading back " + size_text(want->total()) + " from the board\xE2\x80\xA6");
        ++keep->busy;
        auto got = std::make_shared<FwImage>();
        got->format = "read back";
        auto next = std::make_shared<std::function<void(size_t)>>();
        *next = [this, want, got, compare, self = std::weak_ptr<std::function<void(size_t)>>(next)](size_t i) {
            if (i >= want->ranges.size()) return compare(got, {});
            const FwRange& r = want->ranges[i];
            debug_.read_memory(r.addr, r.bytes.size(), [got, i, r_addr = r.addr, r_len = r.bytes.size(), compare, more = self.lock()](std::string bytes, u64 read) {
                if (!bytes.empty()) got->ranges.push_back({r_addr, std::move(bytes), {}});
                if (read < r_len && got->ranges.empty()) return compare(nullptr, "The board's memory at " + hex32(r_addr + read) + " could not be read");
                if (more) (*more)(i + 1);
            });
        };
        (*next)(0);
        return;
    }
    // (No session stopped: OpenOCD, as its flash tool would reach the board.)
    const BuildTask* c = build_.board_config();
    Board b = c->board;
    probe_locate(&b, workspace_.build_root());
    const std::string iface = openocd_interface(b), tgt = openocd_target(b);
    if (iface.empty() || tgt.empty())
        return status_.notify("Reading the flash back needs the board stopped in a session (F5, then F6), or OpenOCD's interface and target for it (flash.interface, flash.target)", 1);
    const std::string dir = cache_dir() + "/readback";
    (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
    JobSpec spec;
    spec.argv = {"openocd", "-c", "gdb_port disabled", "-c", "tcl_port disabled", "-c", "telnet_port disabled", "-f", iface};
    if (!openocd_adapter(b).empty()) spec.argv.insert(spec.argv.end(), {"-c", openocd_adapter(b)});
    spec.argv.insert(spec.argv.end(), {"-f", tgt, "-c", "init"});
    std::vector<std::string> files;
    for (size_t i = 0; i < want->ranges.size(); ++i) {
        const FwRange& r = want->ranges[i];
        files.push_back(dir + "/" + std::to_string(::getpid()) + "-" + std::to_string(i) + ".bin");
        spec.argv.insert(spec.argv.end(), {"-c", "dump_image " + files.back() + " " + hex32(r.addr) + " " + std::to_string(r.bytes.size())});
    }
    spec.argv.insert(spec.argv.end(), {"-c", "shutdown"});
    if (!keep->jobs) keep->jobs = std::make_unique<Jobs>();
    spec.sink = [want, files, compare](JobEvent&& e) {
        if (e.kind != JobEvent::kExit) return;
        auto got = std::make_shared<FwImage>();
        got->format = "read back";
        for (size_t i = 0; i < files.size() && i < want->ranges.size(); ++i) {
            std::string bytes;
            if (fs_read(files[i], &bytes, 64u << 20)) got->ranges.push_back({want->ranges[i].addr, std::move(bytes), {}});
            ::remove(files[i].c_str());
        }
        if (e.code != 0 || got->ranges.empty()) {
            std::string said = e.err;
            while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) said.pop_back();
            if (const size_t nl = said.rfind('\n'); nl != std::string::npos) said = said.substr(nl + 1);
            return compare(nullptr, e.code == -1 ? std::string("OpenOCD is not installed (it reads the flash back)") : "OpenOCD could not read the flash back" + (said.empty() ? std::string() : ": " + said));
        }
        compare(std::move(got), {});
    };
    // (Whoever has the probe, a session that runs, lets go of it meanwhile.)
    DeviceDesk& desk = devices_.devices();
    desk.borrow(board_claim(b, workspace_.build_root(), "reading its flash back"), [this, &desk, keep, want, spec = std::move(spec)](u64 loan, const std::string& no) mutable {
        if (!loan) return status_.notify("The flash was not read back: " + no, 1);
        status_.notify("Reading back " + size_text(want->total()) + " through OpenOCD\xE2\x80\xA6");
        ++keep->busy;
        spec.sink = [this, &desk, loan, done = std::move(spec.sink)](JobEvent&& e) {
            const bool over = e.kind == JobEvent::kExit;
            done(std::move(e));
            if (over) tasks_.main_queue().post([&desk, loan] { desk.give_back(loan, DeviceAfter::kAsWas); });  // (the sink's thread is the job's)
        };
        keep->jobs->start(std::move(spec));
    });
}

std::string FwImageFeature::dump() {
    if (!docs_.front_doc()) return "no tab";
    std::string out = docs_.front_doc()->ed.buf.text(0, docs_.front_doc()->ed.buf.size());
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

}  // namespace blit
