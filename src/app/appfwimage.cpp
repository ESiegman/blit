// "Read the flash back and compare" (milestone 18, the embedded design's
// E12): what the board's flash holds where its image goes, read through the
// board's session while it is stopped, else through OpenOCD (dump_image),
// and set against the image in the binary inspector's Compare tab
// (bininspect.hpp). An ESP32's program is read with esptool: its flash is
// in the chip's address space only as its cache maps it, and half the
// program's own addresses are RAM, which it changes as it runs.
#include "appfwimage.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <functional>

#include "amount.hpp"
#include "appbinary.hpp"
#include "bininspect.hpp"
#include "boardcmd.hpp"
#include "build.hpp"
#include "elf.hpp"
#include "esptools.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "fwimage.hpp"
#include "job.hpp"
#include "mainqueue.hpp"
#include "missing.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// A file read whole and as an image.
bool read_image(const std::string& path, std::shared_ptr<FwImage>* out, std::string* why) {
    const std::string name(path_base(path));
    std::string bytes;
    if (!fs_read_whole(path, &bytes, why, Elf::kMaxFile, {})) return false;
    const std::string kind = fw_kind(name, std::string_view(bytes).substr(0, 64));
    if (kind.empty()) return *why = name + " is not an image blit reads (an ELF, Intel HEX, S-records, UF2, an ESP image or a .bin)", false;
    auto img = std::make_shared<FwImage>();
    if (!fw_read(std::move(bytes), kind, img.get(), why)) return *why = name + ": " + *why, false;
    *out = std::move(img);
    return true;
}

// What a tool said of why it failed: its last "Error: ..." line (after
// which OpenOCD's Tcl says where in its own scripts it was), else its last.
std::string tool_error(std::string_view said) {
    std::string last, error;
    for (size_t at = 0; at < said.size();) {
        const size_t nl = std::min(said.find_first_of("\r\n", at), said.size());
        if (const std::string_view line = str_trim(said.substr(at, nl - at), " \t"); !line.empty()) {
            last = line;
            if (line.starts_with("Error: ")) error = line.substr(7);
        }
        at = nl + 1;
    }
    return error.empty() ? last : error;
}

// The program among the files an ESP32's build flashes (its bootloader is
// an image too, and first), and where in the flash it goes.
bool esp_app(const std::string& elf, FlashImage* img, std::string* app, u64* at) {
    std::string name, why;
    const std::string dir = parent_of(elf);
    if (!esp_build_image(dir, dir, img, &name, &why)) return false;
    *at = 0;
    for (const FlashImage::Part& p : img->parts) {
        std::string head;
        const u64 to = std::strtoull(p.address.c_str(), nullptr, 0);
        if (to > *at && to >= 0x9000 && fs_read(p.path, &head, 64) && fw_kind(p.path, head) == "esp") *app = p.path, *at = to;
    }
    return *at != 0;
}

}  // namespace

FwImageFeature::FwImageFeature(BinaryFeature& binary, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug,
                               DeviceAccess& devices, TermAccess& terms)
    : binary_(binary), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), devices_(devices), terms_(terms) {}
FwImageFeature::~FwImageFeature() = default;

// The board's firmware.
std::string FwImageFeature::board_image() {
    const BuildTask* c = build_.board_config();
    if (!c) return {};
    std::string elf = c->elf(workspace_.build_root());
    if (fs_kind(elf) != 1 && fs_kind(elf + ".elf") == 1) elf += ".elf";  // (a program named as its target is, as a flash takes it)
    return elf;
}

namespace {

// An image's ranges read off a board by the tool it is flashed with: a file
// for each stretch, those close together in one (picotool restarts the board
// for each).
struct FlashReadBack {
    struct Piece {
        u64 at = 0, size = 0;
        std::string file;
    };
    std::vector<Piece> pieces;
    std::string command, tool;  // ("": the tool reads none)
};

FlashReadBack flash_read_back(const Board& b, const FwImage& want, const std::string& file) {
    constexpr u64 kApart = 64 * 1024;
    FlashReadBack r;
    std::vector<std::pair<u64, u64>> spans;
    for (const FwRange& w : want.ranges)
        if (!w.bytes.empty()) spans.emplace_back(w.addr, w.addr + w.bytes.size());
    std::ranges::sort(spans);
    for (const auto& [from, to] : spans) {
        if (!r.pieces.empty() && from <= r.pieces.back().at + r.pieces.back().size + kApart) r.pieces.back().size = std::max(r.pieces.back().size, to - r.pieces.back().at);
        else r.pieces.push_back({from, to - from, file + "-" + std::to_string(r.pieces.size()) + ".bin"});
    }
    for (const FlashReadBack::Piece& p : r.pieces) {
        const BoardMemory m = board_flash_save(b, p.at, p.size, p.file);
        if (m.command.empty()) return {};
        r.command += (r.command.empty() ? "( " : " && ( ") + m.command + " )";
        r.tool = m.tool;
    }
    return r;
}

// What was read, as the image's own ranges.
bool flash_read_back_ranges(const FlashReadBack& r, const FwImage& want, FwImage* got) {
    std::vector<std::string> bytes(r.pieces.size());
    for (size_t i = 0; i < bytes.size(); ++i)
        if (!fs_read(r.pieces[i].file, &bytes[i], r.pieces[i].size) || bytes[i].size() != r.pieces[i].size) return false;
    for (const FwRange& w : want.ranges)
        for (size_t i = 0; i < bytes.size(); ++i)
            if (!w.bytes.empty() && w.addr >= r.pieces[i].at && w.addr + w.bytes.size() <= r.pieces[i].at + r.pieces[i].size)
                got->ranges.push_back({w.addr, bytes[i].substr(static_cast<size_t>(w.addr - r.pieces[i].at), w.bytes.size()), {}});
    return !got->ranges.empty();
}

}  // namespace

// "Read the flash back and compare": the board's image read, then what is
// where it goes read from the board: through its session while it is
// stopped (readMemory), else through OpenOCD (dump_image, the board
// running on), else saved by the tool it is flashed with (picotool, its
// program restarted); the two compared in a tab.
void FwImageFeature::readback() {
    std::string path = board_image();
    if (path.empty()) return status_.notify("No run configuration has a board", 1);
    if (is_remote(path)) return status_.notify("Reading back another machine's board is not had yet", 1);
    std::string why;
    std::shared_ptr<FwImage> img;
    FlashImage esp;
    u64 esp_at = 0;
    const bool with_esptool = esp_app(path, &esp, &path, &esp_at);
    if (!read_image(path, &img, &why)) return status_.notify(why, 1);
    std::shared_ptr<const FwImage> want = img;
    // (Called on any thread; the image in its inspector, set against what was read.)
    auto compare = [this, path](std::shared_ptr<FwImage> got, std::string failed) {
        tasks_.main_queue().post([this, path, got = std::move(got), failed = std::move(failed)] {
            --busy_;
            status_.unnotify(saying_);
            if (!failed.empty()) return status_.notify(failed, 1);
            const std::shared_ptr<const BinFile> flash = bin_of_image(std::move(*got));
            binary_.open(path, [flash](BinView& v) {
                if (BinTab* const t = v.tab("Compare")) static_cast<BinCompareTab*>(t)->put("the flash", flash);
                v.show("Compare");
            });
        });
    };
    if (!with_esptool && debug_.board_stopped()) {
        status_.notify(saying_ = "Reading back " + size_text(want->total()) + " from the board\xE2\x80\xA6");
        ++busy_;
        auto got = std::make_shared<FwImage>();
        got->format = "read back";
        auto next = std::make_shared<std::function<void(size_t)>>();
        *next = [this, want, got, compare, self = std::weak_ptr<std::function<void(size_t)>>(next)](size_t i) {
            if (i >= want->ranges.size()) return compare(got, {});
            const FwRange& r = want->ranges[i];
            debug_.read_memory(r.addr, r.bytes.size(), [got, i, r_addr = r.addr, r_len = r.bytes.size(), compare, more = self.lock()](std::string bytes, u64 read) {
                // (Any range: what was not read is not known to be missing there.)
                if (read < r_len) return compare(nullptr, "The board's memory at " + bin_hex(r_addr + read) + " could not be read");
                if (!bytes.empty()) got->ranges.push_back({r_addr, std::move(bytes), {}});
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
    const std::vector<std::string> board = with_esptool ? std::vector<std::string>() : openocd_words(b);
    const std::string dir = cache_dir() + "/readback";
    if (board.empty() && !with_esptool) {
        if (b.touch) b.port = board_port_here(b);
        const FlashReadBack r = flash_read_back(b, *want, dir + "/" + std::to_string(::getpid()));
        if (r.command.empty())
            return status_.notify("Reading the flash back needs the board stopped in a session (F5, then F6), a flash tool that reads it (picotool, pyOCD, J-Link), or OpenOCD's interface and target for it (flash.interface, flash.target)", 1);
        (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
        JobSpec spec;
        spec.argv = {"sh", "-c", "{ " + r.command + "; } >&2"};
        spec.sink = [want, r, compare](JobEvent&& e) {
            if (e.kind != JobEvent::kExit) return;
            auto got = std::make_shared<FwImage>();
            got->format = "read back";
            const bool whole = flash_read_back_ranges(r, *want, got.get());
            for (const FlashReadBack::Piece& p : r.pieces) ::remove(p.file.c_str());
            if (e.code == 0 && whole) return compare(std::move(got), {});
            const std::string said = tool_error(e.err);
            compare(nullptr, e.code == 127 ? not_installed(r.tool, "") + " (it reads the flash back)" : r.tool + " could not read the flash back" + (said.empty() ? std::string() : ": " + said));
        };
        return readback_run(b, std::move(spec), size_text(want->total()), r.tool);
    }
    (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
    JobSpec spec;
    if (with_esptool) {
        std::error_code e_size;
        const u64 size = std::filesystem::file_size(path, e_size);
        if (e_size) return status_.notify(path + ": " + e_size.message(), 1);
        const std::string port = esp_port_here(esp.chip, b.port), file = dir + "/" + std::to_string(::getpid()) + "-app.bin";
        if (!port.empty()) b.port = port;
        // (All it says to one place: v5 writes its errors to stderr, v4 to stdout.)
        spec.argv = {"sh", "-c", esptool_sh(esp.chip, port) + " read_flash " + hex_u64(esp_at) + " " + std::to_string(size) + " " + sh_word(file) + " >&2"};
        spec.sink = [compare, file, size, esp_at](JobEvent&& e) {
            if (e.kind != JobEvent::kExit) return;
            auto got = std::make_shared<FwImage>();
            std::string bytes, no;
            const bool whole = e.code == 0 && fs_read(file, &bytes, size) && bytes.size() == size;
            ::remove(file.c_str());
            if (!whole) {
                const std::string said = tool_error(e.err);
                return compare(nullptr, e.code == 127 ? not_installed("esptool", "") + " (it reads an ESP32's flash back)" : "esptool could not read the flash back" + (said.empty() ? std::string() : ": " + said));
            }
            if (!fw_read(std::move(bytes), "esp", got.get(), &no)) return compare(nullptr, "The flash has no program at " + hex_u64(esp_at) + ": " + no);
            compare(std::move(got), {});
        };
        return readback_run(b, std::move(spec), size_text(size), "esptool");
    }
    spec.argv = {"openocd", "-c", "gdb_port disabled", "-c", "tcl_port disabled", "-c", "telnet_port disabled"};
    spec.argv.insert(spec.argv.end(), board.begin(), board.end());
    spec.argv.insert(spec.argv.end(), {"-c", "init"});
    std::vector<std::string> files;
    for (size_t i = 0; i < want->ranges.size(); ++i) {
        const FwRange& r = want->ranges[i];
        files.push_back(dir + "/" + std::to_string(::getpid()) + "-" + std::to_string(i) + ".bin");
        spec.argv.insert(spec.argv.end(), {"-c", "dump_image " + files.back() + " " + bin_hex(r.addr) + " " + std::to_string(r.bytes.size())});
    }
    spec.argv.insert(spec.argv.end(), {"-c", "shutdown"});
    spec.sink = [want, files, compare](JobEvent&& e) {
        if (e.kind != JobEvent::kExit) return;
        auto got = std::make_shared<FwImage>();
        got->format = "read back";
        bool whole = !files.empty();
        for (size_t i = 0; i < files.size() && i < want->ranges.size(); ++i) {
            std::string bytes;
            const size_t len = want->ranges[i].bytes.size();
            whole &= fs_read(files[i], &bytes, len) && bytes.size() == len;
            got->ranges.push_back({want->ranges[i].addr, std::move(bytes), {}});
            ::remove(files[i].c_str());
        }
        if (e.code != 0 || !whole) {
            const std::string said = tool_error(e.err);
            return compare(nullptr, e.code == -1 ? not_installed("openocd", "") + " (it reads the flash back)" : "OpenOCD could not read the flash back" + (said.empty() ? std::string() : ": " + said));
        }
        compare(std::move(got), {});
    };
    readback_run(b, std::move(spec), size_text(want->total()), "OpenOCD");
}

// The tool run, whoever has the board (a session that runs) letting go of
// it meanwhile.
void FwImageFeature::readback_run(const Board& b, JobSpec spec, const std::string& size, const std::string& tool) {
    if (!jobs_) jobs_ = std::make_unique<Jobs>();
    DeviceDesk& desk = devices_.devices();
    desk.borrow(board_claim(b, workspace_.build_root(), "reading its flash back"), [this, &desk, size, tool, spec = std::move(spec)](u64 loan, const std::string& no) mutable {
        if (!loan) return status_.notify("The flash was not read back: " + no, 1);
        status_.notify(saying_ = "Reading back " + size + " through " + tool + "\xE2\x80\xA6");
        ++busy_;
        spec.sink = [this, &desk, loan, done = std::move(spec.sink)](JobEvent&& e) {
            const bool over = e.kind == JobEvent::kExit;
            done(std::move(e));
            if (over) tasks_.main_queue().post([&desk, loan] { desk.give_back(loan, DeviceAfter::kAsWas); });  // (the sink's thread is the job's)
        };
        jobs_->start(std::move(spec));
    });
}

}  // namespace blit
