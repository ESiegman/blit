// An oscilloscope's traces as a wave tab (apposcilloscope.hpp). The scope is
// borrowed from whoever has it (an instrument's tab: devicedesk.hpp), read
// on a thread of its own, and given back; each capture is a dump of its own,
// so that two can be compared.
#include "apposcilloscope.hpp"

#include <unistd.h>

#include <atomic>
#include <mutex>

#include "amount.hpp"
#include "devicelist.hpp"
#include "fsio.hpp"
#include "instrument.hpp"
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
    // The worker's, until it has ended:
    ScopeTrace trace;
    std::string path, why;
};

OscilloscopeFeature::OscilloscopeFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DeviceAccess& devices, PythonAccess& python)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), devices_(devices), python_(python) {}

OscilloscopeFeature::~OscilloscopeFeature() = default;

bool OscilloscopeFeature::busy() const { return job_ != nullptr; }

void OscilloscopeFeature::capture(const std::string& address) {
    if (!status_.hardware_armed("capture an oscilloscope's traces")) return;
    if (job_) return status_.notify_act("The oscilloscope is being read" + (job_->ask.single ? std::string(" (its trigger is waited for)") : std::string()), 0, "Stop", [this] { stop(); });
    // (What was last asked of that one, if it was the last.)
    const std::string from = address.empty() || last_ == address || last_.starts_with(address + " ") ? last_ : address;
    status_.ask("Oscilloscope (its address, then what is wanted: single, channels 1,3, points=50000)", from, [this](const std::string& typed) { start(typed); });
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
    if (!scope_ask_read(typed, &j->ask, &why)) return status_.refuse("Not captured: " + why);
    j->address = scpi_address(j->ask.address, &why);
    if (j->address.kind == ScpiAddress::kNone) return status_.refuse("Not an instrument's address: " + why);
    if (cache_dir().empty() || !fs_mkdirs(cache_dir() + "/numbers", &why)) return status_.notify("Nowhere to keep the traces", 1);
    static u32 made = 0;
    j->path = cache_dir() + "/numbers/scope-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
    last_ = typed;
    j->gate = status_.hardware_gate_here();
    if (const std::string root = workspace_.work_root(); !root.empty() && !folder_held_back(root)) j->root = root;
    job_ = j;
    if (j->address.kind != ScpiAddress::kVisa) return begin(j);
    // (PyVISA is the project's Python's, where that one has it.)
    const std::string* const root = workspace_.open_folder();
    python_.python_exe_when(root ? *root : std::string(), [this, w = std::weak_ptr<Job>(j)](const std::string& python) {
        const std::shared_ptr<Job> x = w.lock();
        if (!x || x != job_) return;
        x->address.python = python;
        begin(x);
    });
}

void OscilloscopeFeature::begin(const std::shared_ptr<Job>& j) {
    DeviceClaim want;
    want.device = scpi_device(j->address);
    want.what = "capturing its traces";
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
        tasks_.job(JobFacts{.name = j->ask.single ? "Oscilloscope capture, at its trigger" : "Oscilloscope capture", .kind = "capture", .note = j->note, .key = "oscilloscope", .stop = [this] { stop(); }, .waits = {"instruments"}}, [this, j](std::stop_token closing) -> std::function<void()> {
            const std::stop_callback leave(closing, [&] { j->stop = j->quit = true; });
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
            return [this, j] { ended(j); };
        });
    });
}

void OscilloscopeFeature::ended(const std::shared_ptr<Job>& j) {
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
