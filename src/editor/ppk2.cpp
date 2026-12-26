// The PPK2's helper, and its samples read (ppk2.hpp).
#include "ppk2.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "fsio.hpp"
#include "paths.hpp"

namespace blit {

namespace {

constexpr const char* kHelper = R"PY(# blit_ppk2: a Nordic PPK2's current, and its eight logic inputs, written
# as a VCD that grows as they come (blit's appppk2.cpp starts it, and
# reads the file as it is written). Run with a Python that has ppk2-api.
#
#   blit_ppk2.py --out FILE.vcd|- [--port PORT] [--mode ampere|source]
#                [--mv MILLIVOLTS] [--rate SAMPLES_A_SECOND] [--seconds N]
#
# --out -: the VCD on its standard output, and what it says on stderr.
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
    # (Whatever goes wrong from here on, a file that cannot be written or the
    # PPK2 itself: it stops measuring, and powering the board.)
    n = [0]  # samples so far
    say = sys.stderr if a.out == "-" else sys.stdout
    try:
        if a.mode == "source":
            ppk.use_source_meter()
            ppk.set_source_voltage(a.mv)
            ppk.toggle_DUT_power("ON")
        else:
            ppk.use_ampere_meter()
            ppk.set_source_voltage(a.mv)  # (the board's own voltage: what the PPK2's calibration takes)
        record(ppk, a, port, stop, say, n)
    finally:
        try:
            ppk.stop_measuring()
        except Exception as e:
            print("the PPK2 was not told to stop: %s" % e, file=sys.stderr, flush=True)
        if a.mode == "source":
            try:
                ppk.toggle_DUT_power("OFF")
            except Exception as e:
                print("the PPK2 may still power the board: %s" % e, file=sys.stderr, flush=True)
    print("stopped after %.1f s" % (n[0] / (KHZ * 1000.0)), file=say, flush=True)
    return 0


def record(ppk, a, port, stop, say, taken):
    per = max(1, KHZ * 1000 // max(1, a.rate))  # samples a bin
    us_per = 1000 // KHZ  # us a sample
    out = sys.stdout if a.out == "-" else open(a.out, "w")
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
    print("recording %s, %s at %d mV" % (port, "source meter" if a.mode == "source" else "ampere meter", a.mv), file=say, flush=True)
    n = 0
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
            taken[0] = n
            if lines:
                out.write("\n".join(lines) + "\n")
                out.flush()
            now = time.monotonic()
            if now - told >= 0.2:
                told = now
                print("%.1f s" % (n / (KHZ * 1000.0)), file=say, flush=True)
    finally:
        if out is not sys.stdout:
            out.close()


if __name__ == "__main__":
    sys.exit(main())
)PY";

constexpr const char* kRequirements = "ppk2-api==0.9.2\npyserial==3.5\n";

}  // namespace

bool ppk2_command(const Ppk2Ask& ask, std::vector<std::string>* argv, std::string* why, bool* missing) {
    *missing = false;
    const char* home = std::getenv("HOME");
    if (!home || !*home) {
        *why = "No HOME: nowhere to keep the PPK2's helper";
        return false;
    }
    const std::string dir = std::string(home) + "/.local/share/blit/ppk2";
    // (The Python with ppk2-api: blit's venv's; BLIT_PPK2_PYTHON, for the tests: another.)
    std::string python = std::string(home) + "/.local/share/blit/venvs/blit-ppk2/bin/python3";
    if (const char* p = std::getenv("BLIT_PPK2_PYTHON"); p && *p) python = p;
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/blit_ppk2.py", kHelper, &err) || !fs_write(dir + "/requirements.txt", kRequirements, &err)) {
        *why = "Cannot write the PPK2's helper: " + err;
        return false;
    }
    if (!is_program(python)) {
        *missing = true;
        *why = "The PPK2 helper's Python packages are not installed (ppk2-api, pyserial: blit offers to install them)";
        return false;
    }
    *argv = {python, dir + "/blit_ppk2.py", "--out", ask.out, "--mode", ask.source ? "source" : "ampere", "--mv", std::to_string(ask.mv)};
    if (ask.rate > 0) argv->insert(argv->end(), {"--rate", std::to_string(ask.rate)});
    std::string port = ask.port;
    if (const char* p = std::getenv("BLIT_PPK2_PORT"); port.empty() && p && *p) port = p;
    if (!port.empty()) argv->insert(argv->end(), {"--port", port});
    return true;
}

void Ppk2Reader::feed(std::string_view vcd, double now) {
    part_ += vcd;
    size_t at = 0;
    for (size_t nl; (nl = part_.find('\n', at)) != std::string::npos; at = nl + 1) {
        const std::string_view l = std::string_view(part_).substr(at, nl - at);
        if (head_) {
            head_ = !l.starts_with("$enddefinitions");
            continue;
        }
        if (l.size() < 2) continue;
        if (l[0] == '#') {
            t_ = std::strtod(std::string(l.substr(1)).c_str(), nullptr) * 1e-6;
        } else if (l[0] == 'r' && l.size() > 3 && l[l.size() - 2] == ' ') {
            const double v = std::strtod(std::string(l.substr(1, l.size() - 3)).c_str(), nullptr);
            if (l.back() == 'a') {
                a_ = v;
            } else if (l.back() == 'b') {
                b_ = v;
            } else if (l.back() == 'c') {  // (the last of its three)
                const double lag = now - t_;
                if (!begun_ || lag < lag_) lag_ = lag;
                begun_ = true;
                came_ = now;
                if (from_ >= 0) {
                    // (By the clock that asked: the least a sample has taken to come is how far the two are apart.)
                    const double taken = t_ + lag_;
                    if (taken > from_ && (to_ < 0 || taken <= to_)) {
                        const double before = last_ >= 0 ? std::max(last_, from_ - lag_) : t_;
                        if (!w_.samples) w_.from = before, w_.lowest = b_, w_.highest = v;
                        w_.lowest = std::min(w_.lowest, b_), w_.highest = std::max(w_.highest, v);
                        w_.charge += a_ * std::max(0.0, t_ - before);
                        w_.to = t_;
                        if (++w_.samples <= PowerWindow::kMostKept) {
                            const double x = t_ - w_.from;
                            const float y = static_cast<float>(a_);
                            w_.times.append(reinterpret_cast<const char*>(&x), sizeof x);
                            w_.currents.append(reinterpret_cast<const char*>(&y), sizeof y);
                        } else {
                            w_.cut = true;
                        }
                    }
                }
                last_ = t_;
            }
        }
    }
    part_.erase(0, at);
}

void Ppk2Reader::begin(double now) {
    w_ = {};
    from_ = now, to_ = -1;
    came_ = now;
}

void Ppk2Reader::end(double now) { to_ = now; }

bool Ppk2Reader::done(double now) const {
    if (from_ < 0 || to_ < 0) return false;
    return (begun_ && last_ + lag_ >= to_) || now - std::max(came_, to_) > 1.0;
}

PowerWindow Ppk2Reader::take() {
    from_ = to_ = -1;
    return std::exchange(w_, {});
}

}  // namespace blit
