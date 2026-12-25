// An oscilloscope's traces as a wave tab (apposcilloscope.hpp). The scope is
// borrowed from whoever has it (an instrument's tab: devicedesk.hpp), read
// on a thread of its own, and given back; each capture is a dump of its own,
// so that two can be compared.
#include "apposcilloscope.hpp"

#include <unistd.h>

#include <atomic>
#include <mutex>
#include <thread>

#include "amount.hpp"
#include "devicelist.hpp"
#include "fsio.hpp"
#include "instrument.hpp"
#include "mainqueue.hpp"
#include "scopetrace.hpp"
#include "scpi.hpp"
#include "timebus.hpp"
#include "trust.hpp"

namespace blit {

struct OscilloscopeFeature::Job {
    ScopeAsk ask;
    ScpiAddress address;
    std::string root;  // the project whose descriptions are read ("" none)
    std::shared_ptr<const HwGate> gate;
    u64 loan = 0;
    std::string note;  // what is said of it while it runs
    std::atomic<bool> stop{false}, quit{false};
    // The thread's, until it has posted its end:
    ScopeTrace trace;
    std::string path, why;
    std::thread th;
};

OscilloscopeFeature::OscilloscopeFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DeviceAccess& devices)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), devices_(devices) {}

OscilloscopeFeature::~OscilloscopeFeature() {
    if (!job_) return;
    job_->stop = job_->quit = true;
    if (job_->th.joinable()) job_->th.join();
}

bool OscilloscopeFeature::busy() const { return job_ != nullptr; }

void OscilloscopeFeature::capture() {
    if (!status_.hardware_armed("capture an oscilloscope's traces")) return;
    if (job_) return status_.notify_act("The oscilloscope is being read" + (job_->ask.single ? std::string(" (its trigger is waited for)") : std::string()), 0, "Stop", [this] { stop(); });
    status_.ask("Oscilloscope (its address, then what is wanted: single, channels 1,3, points=50000)", last_, [this](const std::string& typed) { start(typed); });
}

void OscilloscopeFeature::stop() {
    if (!job_) return status_.notify("No oscilloscope is being read");
    job_->stop = true;
}

void OscilloscopeFeature::start(const std::string& typed) {
    if (typed.empty() || job_) return;
    if (!status_.hardware_armed("capture an oscilloscope's traces")) return;
    auto j = std::make_shared<Job>();
    std::string why;
    if (!scope_ask_read(typed, &j->ask, &why)) return status_.notify("Not captured: " + why, 1);
    j->address = scpi_address(j->ask.address, &why);
    if (j->address.kind == ScpiAddress::kNone) return status_.notify("Not an instrument's address: " + why, 1);
    if (cache_dir().empty() || !fs_mkdirs(cache_dir() + "/numbers", &why)) return status_.notify("Nowhere to keep the traces", 1);
    static u32 made = 0;
    j->path = cache_dir() + "/numbers/scope-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
    last_ = typed;
    j->gate = status_.hardware_gate_here();
    if (const std::string root = workspace_.work_root(); !root.empty() && !folder_held_back(root)) j->root = root;
    DeviceClaim want;
    want.device = scpi_device(j->address);
    want.what = "capturing its traces";
    job_ = j;
    devices_.devices().borrow(want, [this, j](u64 loan, const std::string& no) {
        if (!loan) {
            job_.reset();
            return status_.notify("The oscilloscope was not read: " + no, 1);
        }
        j->loan = loan;
        j->note = j->ask.single ? "Waiting for the oscilloscope's trigger\xE2\x80\xA6" : "Reading the oscilloscope\xE2\x80\xA6";
        status_.notify_act(j->note, 0, "Stop", [this, w = std::weak_ptr<Job>(j)] {
            if (const auto x = w.lock(); x && x == job_) stop();
        });
        j->th = std::thread([this, j, main = tasks_.main_queue().handle()] {
            const auto run = [&] {
                std::string idn, bad;
                if (!j->gate->open()) return j->why = "hardware is not armed for scripts", void();
                const std::unique_ptr<ScpiLink> link = scpi_open(j->address, 5000, &j->why, &j->quit);
                if (!link || !link->send("*IDN?", &idn, &j->why)) return;
                const std::vector<InstrumentDesc> all = instruments_of(j->root, &bad);
                const InstrumentDesc* d = instrument_match(all, InstrumentDesc::kScope, idn);
                if (!d) return j->why = "blit has no description of this oscilloscope (\"" + idn + "\"): one goes in .blit/instruments" + (bad.empty() ? "" : ". " + bad), void();
                if (!scope_capture(*link, *d, idn, j->ask, j->gate, j->stop, &j->trace, &j->why)) return;
                if (std::string wrong; !fs_write(j->path, scope_vcd(j->trace), &wrong)) j->why = "cannot write " + j->path + ": " + wrong;
            };
            run();
            main.post([this, j] { ended(j); });
        });
    });
}

void OscilloscopeFeature::ended(const std::shared_ptr<Job>& j) {
    if (j->th.joinable()) j->th.join();
    if (job_ == j) job_.reset();
    devices_.devices().give_back(j->loan, DeviceAfter::kAsWas);
    status_.unnotify(j->note);
    if (!j->why.empty()) return status_.notify(j->stop ? std::string("The oscilloscope's capture was stopped") : "The oscilloscope was not read: " + j->why, j->stop ? 0 : 1);
    panels_.show_waves(j->path, true, false);
    status_.notify(j->trace.model + ": " + scope_words(j->trace) +
                   (j->trace.placed ? ". On the shared time cursor, give or take " + moment_text(j->trace.within_ns)
                                    : ". It had stopped before, so when is not known: \"Align this tab's time with the shared cursor\" says it"));
}

}  // namespace blit
