// "Read the flash back and compare" (milestone 18, the embedded design's
// E12): what the board's flash holds where its image goes, read through the
// board's session while it is stopped, else through OpenOCD (dump_image),
// and set against the image in the binary inspector's Compare tab
// (bininspect.hpp).
#include "appfwimage.hpp"

#include <unistd.h>

#include <functional>

#include "amount.hpp"
#include "appbinary.hpp"
#include "bininspect.hpp"
#include "build.hpp"
#include "elf.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "fwimage.hpp"
#include "job.hpp"
#include "mainqueue.hpp"
#include "probes.hpp"
#include "remote.hpp"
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

}  // namespace

FwImageFeature::FwImageFeature(BinaryFeature& binary, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug,
                               DeviceAccess& devices)
    : binary_(binary), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), devices_(devices) {}
FwImageFeature::~FwImageFeature() = default;

// The board's firmware.
std::string FwImageFeature::board_image() {
    const BuildTask* c = build_.board_config();
    if (!c) return {};
    const std::string root = workspace_.build_root();
    std::string p = !c->board.elf.empty() ? c->board.elf : c->program;
    if (!p.empty() && p[0] != '/' && !is_remote(p)) p = root + "/" + p;
    return p;
}

// "Read the flash back and compare": the board's image read, then what is
// where it goes read from the board: through its session while it is
// stopped (readMemory), else through OpenOCD (dump_image, the board
// running on); the two compared in a tab.
void FwImageFeature::readback() {
    const std::string path = board_image();
    if (path.empty()) return status_.notify("No run configuration has a board", 1);
    if (is_remote(path)) return status_.notify("Reading back another machine's board is not had yet", 1);
    std::string why;
    std::shared_ptr<FwImage> img;
    if (!read_image(path, &img, &why)) return status_.notify(why, 1);
    std::shared_ptr<const FwImage> want = img;
    // (Called on any thread; the image in its inspector, set against what was read.)
    auto compare = [this, path](std::shared_ptr<FwImage> got, std::string failed) {
        tasks_.main_queue().post([this, path, got = std::move(got), failed = std::move(failed)] {
            --busy_;
            if (!failed.empty()) return status_.notify(failed, 1);
            const std::shared_ptr<const BinFile> flash = bin_of_image(std::move(*got));
            binary_.open(path, [flash](BinView& v) {
                if (BinTab* const t = v.tab("Compare")) static_cast<BinCompareTab*>(t)->put("the flash", flash);
                v.show("Compare");
            });
        });
    };
    if (debug_.board_stopped()) {
        status_.notify("Reading back " + size_text(want->total()) + " from the board\xE2\x80\xA6");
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
        spec.argv.insert(spec.argv.end(), {"-c", "dump_image " + files.back() + " " + bin_hex(r.addr) + " " + std::to_string(r.bytes.size())});
    }
    spec.argv.insert(spec.argv.end(), {"-c", "shutdown"});
    if (!jobs_) jobs_ = std::make_unique<Jobs>();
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
            std::string said = e.err;
            while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) said.pop_back();
            if (const size_t nl = said.rfind('\n'); nl != std::string::npos) said = said.substr(nl + 1);
            return compare(nullptr, e.code == -1 ? std::string("OpenOCD is not installed (it reads the flash back)") : "OpenOCD could not read the flash back" + (said.empty() ? std::string() : ": " + said));
        }
        compare(std::move(got), {});
    };
    // (Whoever has the probe, a session that runs, lets go of it meanwhile.)
    DeviceDesk& desk = devices_.devices();
    desk.borrow(board_claim(b, workspace_.build_root(), "reading its flash back"), [this, &desk, want, spec = std::move(spec)](u64 loan, const std::string& no) mutable {
        if (!loan) return status_.notify("The flash was not read back: " + no, 1);
        status_.notify("Reading back " + size_text(want->total()) + " through OpenOCD\xE2\x80\xA6");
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
