// A Nordic PPK2's power trace (M18): the board's current (and the PPK2's
// eight logic inputs) recorded by blit's helper, blit_ppk2.py, and drawn
// in a wave tab that follows it as it comes, the current a plot.
//
// The helper talks to the PPK2 through ppk2-api (IRNAS, GPL-2.0), which
// blit never links nor ships: the helper runs in a process of its own,
// with a Python of blit's own venv (~/.local/share/blit/venvs/blit-ppk2)
// that has ppk2-api and pyserial, installed only once they are asked for
// (install.cpp's "blit-ppk2:python": what, from where and how big said
// before anything is fetched). blit writes the helper and its
// requirements.txt to ~/.local/share/blit/ppk2/ each time it starts it.
//
// The helper writes a VCD of blit's plots (streamplot.hpp's "blit plot"
// version): the current in microamps, averaged to `rate` samples a second
// from the PPK2's 100,000 (each at its last sample's time), its lowest and
// highest in each too, and D0 to D7 at each change. It prints a line now and then as it writes; each
// tells the wave tab to read on (once it is on show).
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>

#include "appppk2.hpp"
#include "build.hpp"
#include "energy.hpp"
#include "fsio.hpp"
#include "job.hpp"
#include "missing.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr const char* kHelper = R"PY(# blit_ppk2: a Nordic PPK2's current, and its eight logic inputs, written
# as a VCD that grows as they come (blit's appppk2.cpp starts it, and
# reads the file as it is written). Run with a Python that has ppk2-api.
#
#   blit_ppk2.py --out FILE.vcd [--port PORT] [--mode ampere|source]
#                [--mv MILLIVOLTS] [--rate SAMPLES_A_SECOND] [--seconds N]
#
# Exit status: 0 stopped (SIGTERM, SIGINT, or --seconds done); 2 no PPK2;
# 3 ppk2-api is not there; 1 anything else (said on stderr).
import argparse
import signal
import sys
import time

KHZ = 100  # (the PPK2 samples at 100 kHz)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--port", default="")
    ap.add_argument("--mode", choices=["ampere", "source"], default="ampere")
    ap.add_argument("--mv", type=int, default=3300)
    ap.add_argument("--rate", type=int, default=10000)
    ap.add_argument("--seconds", type=float, default=0)
    a = ap.parse_args()
    try:
        from ppk2_api.ppk2_api import PPK2_API
    except ImportError as e:
        print("ppk2-api is not installed for this Python (%s)" % e, file=sys.stderr)
        return 3
    port = a.port
    if not port:
        found = PPK2_API.list_devices()
        if not found:
            print("No PPK2 is plugged in", file=sys.stderr)
            return 2
        port = found[0]
        if isinstance(port, (tuple, list)):
            port = port[0]
    stop = []
    signal.signal(signal.SIGTERM, lambda *_: stop.append(1))
    signal.signal(signal.SIGINT, lambda *_: stop.append(1))
    ppk = PPK2_API(port, timeout=1, write_timeout=1, exclusive=True)
    ppk.get_modifiers()
    if a.mode == "source":
        ppk.use_source_meter()
        ppk.set_source_voltage(a.mv)
        ppk.toggle_DUT_power("ON")
    else:
        ppk.use_ampere_meter()
        ppk.set_source_voltage(a.mv)  # (the board's own voltage: what the PPK2's calibration takes)
    per = max(1, KHZ * 1000 // max(1, a.rate))  # samples a bin
    us_per = 1000 // KHZ  # us a sample
    out = open(a.out, "w")
    ppk.start_measuring()
    # (When its first sample was by the wall clock: blit's time bus lines the
    # recording up with the serial and RTT logs by it, timebus.hpp.)
    origin = time.time_ns()
    out.write("$version blit plot $end\n$comment blit ppk2 mode=%s mv=%d $end\n$comment blit time origin unix_ns=%d $end\n$timescale 1us $end\n$scope module ppk2 $end\n" % (a.mode, a.mv, origin))
    out.write("$var real 64 a current_uA $end\n$var real 64 b lowest_uA $end\n$var real 64 c highest_uA $end\n")
    for k in range(8):
        out.write("$var wire 1 %s D%d $end\n" % (chr(ord("d") + k), k))
    out.write("$upscope $end\n$enddefinitions $end\n")
    out.flush()
    print("recording %s, %s at %d mV" % (port, "source meter" if a.mode == "source" else "ampere meter", a.mv), flush=True)
    n = 0  # samples so far
    acc, lo, hi, count = 0.0, None, None, 0
    bits_was = None
    started = time.monotonic()
    told = started
    try:
        while not stop and not (a.seconds and time.monotonic() - started >= a.seconds):
            data = ppk.get_data()
            if not data:
                time.sleep(0.005)
                continue
            samples, raw = ppk.get_samples(data)
            lines = []
            for i, v in enumerate(samples):
                t = n * us_per
                if raw and i < len(raw) and raw[i] != bits_was:
                    b = raw[i]
                    lines.append("#%d" % t)
                    for k in range(8):
                        if bits_was is None or ((b >> k) & 1) != ((bits_was >> k) & 1):
                            lines.append("%d%s" % ((b >> k) & 1, chr(ord("d") + k)))
                    bits_was = b
                acc += v
                lo = v if lo is None or v < lo else lo
                hi = v if hi is None or v > hi else hi
                count += 1
                n += 1
                if count == per:
                    lines.append("#%d" % ((n - 1) * us_per))  # (at its last sample: after any logic change in it)
                    lines.append("r%r a" % (acc / count))
                    lines.append("r%r b" % lo)
                    lines.append("r%r c" % hi)
                    acc, lo, hi, count = 0.0, None, None, 0
            if lines:
                out.write("\n".join(lines) + "\n")
                out.flush()
            now = time.monotonic()
            if now - told >= 0.2:
                told = now
                print("%.1f s" % (n / (KHZ * 1000.0)), flush=True)
    finally:
        try:
            ppk.stop_measuring()
            if a.mode == "source":
                ppk.toggle_DUT_power("OFF")
        except Exception:
            pass
        out.close()
    print("stopped after %.1f s" % (n / (KHZ * 1000.0)), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
)PY";

constexpr const char* kRequirements = "ppk2-api==0.9.2\npyserial==3.5\n";

std::string helper_dir() {
    const char* home = std::getenv("HOME");
    return home && *home ? std::string(home) + "/.local/share/blit/ppk2" : std::string();
}

// The Python with ppk2-api: blit's venv's (BLIT_PPK2_PYTHON, for the tests: another).
std::string helper_python() {
    if (const char* p = std::getenv("BLIT_PPK2_PYTHON"); p && *p) return p;
    const char* home = std::getenv("HOME");
    return home && *home ? std::string(home) + "/.local/share/blit/venvs/blit-ppk2/bin/python3" : std::string();
}

}  // namespace

// What a recording has to say, from the job's thread.
struct Ppk2Feature::Ppk2Ui {
    std::unique_ptr<Jobs> jobs;
    u64 job = 0;
    bool running = false;
    std::atomic<bool> starting{false};  // (started, and neither recording yet nor ended: what settle waits for)
    std::atomic<bool> stopping{false};  // (told to stop, and not yet ended: what settle waits for too, its file written to its end by then)
    std::string path;
    std::mutex mu;  // (the rest)
    bool wrote = false;
    std::vector<std::pair<std::string, int>> said;
    bool ended = false;
    int code = 0;
    std::string err;
    std::string port;  // (as the helper said it; the main thread's)
    std::vector<std::function<void(std::string)>> gone;  // (told once it has ended: devicedesk.hpp)
};

// A recording holds the PPK2: not asked to stop for something else (it would
// be cut short), but stopped from the Devices tab.
Ppk2Feature::Ppk2Feature(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices)
    : panels_(panels), status_(status), workspace_(workspace), build_(build), devices_(devices) {
    devices_.devices().holder({
        .name = "ppk2",
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                if (ui_ && ui_->running) out.push_back(claim());
                return out;
            },
        .let_go =
            [this](const DeviceClaim&, std::function<void(std::string)> gone) {
                if (!ui_ || !ui_->running) return gone({});
                ui_->gone.push_back(std::move(gone));
                stop();
            },
        .take_back = {},
    });
}

DeviceClaim Ppk2Feature::claim() const {
    DeviceClaim c;
    c.device.kind = "ppk2";
    if (ui_ && !ui_->port.empty()) c.device.ports.push_back(ui_->port);
    c.what = "recording the board's current";
    c.busy = "it is recording";
    return c;
}

void Ppk2Feature::record() {
    if (!status_.hardware_armed("record with the PPK2 (it can power the board)")) return;
    if (ui_ && ui_->running) return status_.notify("The PPK2 is recording already (\"Stop recording the PPK2\" stops it)");
    std::vector<std::string> items = {
        "Ampere meter: the board powered on its own, at 3.3 V",
        "Ampere meter: the board powered on its own, at 1.8 V",
        "Source meter: the PPK2 powers the board at 3.3 V",
        "Source meter: the PPK2 powers the board at 1.8 V",
    };
    auto go = [this](const std::string& text) {
        // "ampere 3000", "source 1800", or one of the items.
        const bool source = text.find("ource") != std::string::npos;
        int mv = 0;
        if (const size_t v = text.find(" V"); v != std::string::npos) {
            size_t b = v;
            while (b > 0 && (std::isdigit(static_cast<unsigned char>(text[b - 1])) || text[b - 1] == '.')) --b;
            mv = static_cast<int>(std::lround(std::atof(text.substr(b, v - b).c_str()) * 1000));
        } else {
            for (size_t i = 0; i < text.size(); ++i)
                if (std::isdigit(static_cast<unsigned char>(text[i]))) {
                    mv = std::atoi(text.c_str() + i);
                    break;
                }
        }
        if (mv < 800 || mv > 5000) return status_.notify("The PPK2's voltage is 0.8 V to 5 V (in millivolts: source 3300, ampere 1800)", 1);
        start(source, mv);
    };
    status_.choose("PPK2", items, [items, go](int i) {
        if (i >= 0 && static_cast<size_t>(i) < items.size()) go(items[static_cast<size_t>(i)]);
    });
    status_.choose_typed(go);
}

void Ppk2Feature::start(bool source, int mv) {
    if (!status_.hardware_armed("start the PPK2 (it can power the board)")) return;
    const std::string dir = helper_dir(), python = helper_python();
    if (dir.empty() || cache_dir().empty()) return status_.notify("No HOME: nowhere to keep the PPK2's helper", 1);
    std::string why;
    if (!fs_mkdirs(dir, &why) || !fs_write(dir + "/blit_ppk2.py", kHelper, &why) || !fs_write(dir + "/requirements.txt", kRequirements, &why))
        return status_.notify("Cannot write the PPK2's helper: " + why, 1);
    if (::access(python.c_str(), X_OK) != 0) {
        missing_note("blit-ppk2:python", "");
        return status_.notify("The PPK2 helper's Python packages are not installed (ppk2-api, pyserial: blit offers to install them)", 1);
    }
    const std::string out_dir = cache_dir() + "/numbers";
    if (!fs_mkdirs(out_dir, &why)) return status_.notify("Cannot make " + out_dir + ": " + why, 1);
    static u32 made = 0;
    const std::string path = out_dir + "/ppk2-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
    if (!fs_write(path, "", &why)) return status_.notify("Cannot write " + path + ": " + why, 1);  // (empty: the tab waits for its header)
    if (!ui_) ui_ = std::make_shared<Ppk2Ui>();
    Ppk2Ui& u = *ui_;
    u.port.clear();
    if (const std::string who = devices_.devices().in_the_way(claim(), "ppk2"); !who.empty()) return status_.notify("The PPK2 is in use: " + who, 1);
    if (!u.jobs) u.jobs = std::make_unique<Jobs>();
    {
        std::lock_guard lock(u.mu);
        u.said.clear(), u.ended = false, u.wrote = false, u.err.clear(), u.code = 0;
    }
    u.path = path;
    u.starting = true;
    u.stopping = false;
    JobSpec spec;
    spec.argv = {python, dir + "/blit_ppk2.py", "--out", path, "--mode", source ? "source" : "ampere", "--mv", std::to_string(mv)};
    if (const char* port = std::getenv("BLIT_PPK2_PORT"); port && *port) spec.argv.insert(spec.argv.end(), {"--port", port});
    spec.stream_out = spec.stream_err = true;
    std::weak_ptr<Ppk2Ui> w = ui_;
    spec.sink = [w](JobEvent&& e) {
        const std::shared_ptr<Ppk2Ui> ui = w.lock();
        if (!ui) return;
        {
            std::lock_guard lock(ui->mu);
            if (e.kind == JobEvent::kOut) {
                ui->wrote = true;
                // (Its first line, and its last, said; the others are its ticks.)
                for (size_t at = 0; at < e.out.size();) {
                    size_t nl = e.out.find('\n', at);
                    if (nl == std::string::npos) nl = e.out.size();
                    const std::string line = e.out.substr(at, nl - at);
                    if (line.starts_with("recording ") || line.starts_with("stopped ")) ui->said.emplace_back("PPK2: " + line, 0), ui->starting = false;
                    at = nl + 1;
                }
            } else if (e.kind == JobEvent::kErr) {
                ui->err += e.out + e.err;
            } else {
                ui->ended = true, ui->starting = false, ui->stopping = false;
                ui->code = e.code;
                ui->err += e.err;
                ui->wrote = true;
            }
        }
        post_wake(Wake::kPower);
    };
    u.job = u.jobs->start(std::move(spec));
    u.running = true;
    panels_.show_waves(path, false, false);
    status_.notify(std::string("Recording the PPK2's current (") + (source ? "source meter, " : "ampere meter, ") + std::to_string(mv) + " mV)\xE2\x80\xA6");
}

void Ppk2Feature::stop() {
    if (!ui_ || !ui_->running) return status_.notify("The PPK2 is not recording");
    ui_->stopping = true;
    ui_->jobs->stop(ui_->job);
}

// What the helper said: the wave tab told to read on, its lines and its end said.
void Ppk2Feature::done() {
    if (!ui_) return;
    Ppk2Ui& u = *ui_;
    bool wrote = false, ended = false;
    int code = 0;
    std::string err;
    std::vector<std::pair<std::string, int>> said;
    {
        std::lock_guard lock(u.mu);
        std::swap(wrote, u.wrote);
        said.swap(u.said);
        if (u.ended) ended = true, u.ended = false, code = u.code, err = u.err;
    }
    if (wrote) panels_.waves_changed(u.path);
    for (auto& [text, level] : said) {
        if (constexpr std::string_view kStart = "PPK2: recording "; text.starts_with(kStart)) u.port = text.substr(kStart.size(), text.find(',') - kStart.size());
        status_.notify(text, level);
    }
    if (!ended) return;
    u.running = false;
    for (const auto& gone : std::exchange(u.gone, {})) gone({});
    while (!err.empty() && (err.back() == '\n' || err.back() == '\r')) err.pop_back();
    if (const size_t nl = err.rfind('\n'); nl != std::string::npos) err = err.substr(nl + 1);
    if (code == 3) {
        missing_note("blit-ppk2:python", "");
        status_.notify("The PPK2 helper's Python packages are not installed (" + (err.empty() ? std::string("ppk2-api, pyserial") : err) + "): blit offers to install them", 1);
    } else if (code == -1) {
        status_.notify("The PPK2's helper could not start (its Python: " + helper_python() + ")", 1);
    } else if (code != 0 && code != 128 + 15) {
        status_.notify("The PPK2 stopped" + (err.empty() ? std::string(" (status ") + std::to_string(code) + ")" : ": " + err), 1);
    }
}

// "Show the energy per region": the last PPK2 recording (this session's,
// else the newest in blit's cache) joined with its logic inputs, the run
// configuration's board naming them.
void Ppk2Feature::energy() {
    if (!workspace_.build_root().empty() && !build_.built_for(workspace_.build_root())) return build_.when_built([this] { energy(); });  // (the board's names for its inputs read first)
    std::string path = ui_ ? ui_->path : std::string();
    if (path.empty()) {
        std::error_code ec;
        std::filesystem::file_time_type newest{};
        for (const auto& e : std::filesystem::directory_iterator(cache_dir() + "/numbers", ec)) {
            const std::string n = e.path().filename().string();
            std::error_code e2;
            if (n.starts_with("ppk2-") && n.ends_with(".vcd") && e.last_write_time(e2) > newest) newest = e.last_write_time(e2), path = e.path().string();
        }
    }
    if (path.empty()) return status_.notify("No PPK2 recording yet: \"Record the board's current with a PPK2\u2026\" makes one");
    std::string text, why;
    if (!fs_read(path, &text, 1ull << 30)) return status_.notify("Cannot read " + path, 1);
    std::array<std::string, 8> names;
    if (const BuildTask* c = build_.run_config(); c && c->board.set) names = c->board.ppk2_inputs;
    const EnergyReport r = energy_regions(text, 3300, names);
    const std::string md = energy_markdown(r, std::string("From `") + path.substr(path.rfind('/') + 1) + "`" + (ui_ && ui_->running ? " (still recording: to now)" : "") + ".");
    const std::string out = cache_dir() + "/numbers/energy.md";
    if (!fs_write(out, md, &why)) return status_.notify("Could not write " + out + ": " + why, 1);
    if (!panels_.open_report(out, nullptr)) return;
}

bool Ppk2Feature::busy() const { return ui_ && ui_->jobs && (ui_->starting || ui_->stopping || ui_->jobs->waiting()); }

}  // namespace blit
