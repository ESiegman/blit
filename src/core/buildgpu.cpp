// Part of the build's output read for problems (buildscan.hpp): NVIDIA's compute-sanitizer's reports (memcheck, racecheck, initcheck, synccheck), as problems at the kernel's line.
//
// Each of its lines begins with nine "=" and a space; the first of a run is
// "========= COMPUTE-SANITIZER". What is wrong, and under it, further in,
// where, by which thread, at what address, and the frames above it:
//
//   ========= Invalid __global__ write of size 4 bytes
//   =========     at out_of_bounds_function()+0xb0 in memcheck_demo.cu:39
//   =========     by thread (0,0,0) in block (0,0,0)
//   =========     Address 0x87654320 is out of bounds
//   =========         Device Frame: out_of_bounds_kernel()+0x30 in memcheck_demo.cu:44
//   =========     Saved host backtrace up to driver entry point at kernel launch time
//   =========         Host Frame: main [0xae66] in memcheck_demo
//   =========
//
// The problem is at the kernel's line; else (a leak, a call of the API that
// failed) at the innermost frame that has one; built with no line numbers
// (nvcc's -lineinfo) it has no place, and is a problem all the same. The
// same error in another thread is the row it made, counted. (AMD's GPUs' reports are
// AddressSanitizer's own: sanitizer_line, buildscan.cpp.)
#include "buildscan.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <utility>

namespace blit {

namespace {

constexpr std::string_view kRuler = "=========";

bool digit(char c) { return c >= '0' && c <= '9'; }

std::string_view trim(std::string_view s) { return str_trim(s, " \t"); }

// Where a line says it is: the last " in FILE:LINE" of it, up to its end, a
// space and "[4 hazards]" or an address. *said: the line without it, nor
// the offset in the function ("write_kernel()+0x100", ":0x160" before CUDA 12).
bool place_in(std::string_view text, std::string* path, u32* line, std::string* said) {
    *said = std::string(text);
    for (size_t at = text.rfind(" in "); at != std::string_view::npos; at = at ? text.rfind(" in ", at - 1) : std::string_view::npos) {
        std::string_view where = text.substr(at + 4);
        where = where.substr(0, where.find(" ["));
        size_t d = where.size();
        while (d > 0 && digit(where[d - 1])) --d;
        if (d == where.size() || d < 2 || where[d - 1] != ':' || where.starts_with("block ") || where.starts_with('(')) continue;
        u64 n = 0;
        for (const char c : where.substr(d)) n = std::min<u64>(n * 10 + static_cast<u64>(c - '0'), 0xFFFFFFFFu);
        if (!n) continue;
        *path = std::string(where.substr(0, d - 1));
        *line = static_cast<u32>(n);
        std::string_view before = text.substr(0, at);
        size_t x = before.size();
        while (x > 0 && (digit(before[x - 1]) || (before[x - 1] >= 'a' && before[x - 1] <= 'f'))) --x;
        if (x > 3 && before.substr(x - 2, 2) == "0x" && (before[x - 3] == '+' || before[x - 3] == ':')) before = before.substr(0, x - 3);
        *said = std::string(before) + std::string(text.substr(at + 4 + where.size()));
        return true;
    }
    return false;
}

// (Not the program's own: CUDA's headers, the system's.)
bool system_file(std::string_view path) {
    return std::ranges::any_of(std::initializer_list<std::string_view>{"/usr/", "/lib", "/opt/", "<"}, [&](std::string_view s) { return path.starts_with(s); });
}

}  // namespace

bool BuildScan::gpu_line(std::string_view text) {
    std::string_view t = trim(text);
    if (!t.starts_with(kRuler) || (t.size() > kRuler.size() && t[kRuler.size()] != ' ')) return false;
    t.remove_prefix(kRuler.size());
    if (t == " COMPUTE-SANITIZER") {
        gpu_end();
        gpu_on_ = true;
        return true;
    }
    if (!gpu_on_ || t.ends_with("===")) return false;  // (another tool's ruler: pytest's, "========= 1 failed =========")
    const size_t in = std::min(t.find_first_not_of(' '), t.size());
    t.remove_prefix(in);
    if (t.empty()) {
        gpu_end();
        return true;
    }
    std::string path, said;
    u32 line = 0;
    if (in < 5) {  // what is wrong
        gpu_end();
        if (const size_t sum = t.find("ERROR SUMMARY: "); sum == 0) {
            const std::string_view n = t.substr(15);
            outcome_.gpu = std::string(n.substr(0, n.find(' '))) + " GPU " + std::string(n.substr(std::min(n.find(' ') + 1, n.size())));
            outcome_changed();
            return true;
        }
        if (t.find("SUMMARY: ") != std::string_view::npos || t.starts_with("Target application returned")) return true;
        gpu_ = 1;
        gpu_problem_ = {};
        gpu_problem_.severity = 1;
        for (const auto& [word, severity] : std::initializer_list<std::pair<std::string_view, u8>>{{"ERROR: ", 1}, {"Error: ", 1}, {"WARNING: ", 2}, {"Warning: ", 2}, {"INFO: ", 2}, {"Info: ", 2}})
            if (t.starts_with(word)) {
                t.remove_prefix(word.size());
                gpu_problem_.severity = severity;
            }
        if (place_in(t, &path, &line, &said)) gpu_problem_.path = path, gpu_problem_.line = line, gpu_ = 4;
        std::string_view what = said;
        if (what.ends_with(" :")) what.remove_suffix(2);
        if (const size_t a = what.find(" bytes at 0x"); what.starts_with("Leaked ") && a != std::string_view::npos) {  // (each leak's address its own)
            const std::string_view after = what.substr(std::min(what.find(' ', a + 10), what.size()));
            gpu_problem_.notes.push_back({{}, 0, 0, std::string(what)});
            said = std::string(what.substr(0, a + 6)) + std::string(after);
            what = said;
        }
        gpu_problem_.message = std::string(what.substr(0, kMaxLine));
        return true;
    }
    if (!gpu_) return true;
    // Further in: its place, the thread, the address, a frame.
    const bool placed = place_in(t, &path, &line, &said);
    const u8 rank = !placed ? 0 : t.starts_with("at ") || t.starts_with("Write Thread ") || t.starts_with("Read Thread ") ? 4 : t.starts_with("Device Frame:") ? 3 : t.starts_with("Host Frame:") ? 2 : 0;
    // (One in CUDA's own header gives way to the frame that called it.)
    if (const u8 as = rank && system_file(path) ? 1 : rank; as > gpu_ || (as && gpu_problem_.path.empty())) gpu_ = std::max<u8>(as, 1), gpu_problem_.path = path, gpu_problem_.line = line;
    if (t.starts_with("Address 0x"))
        if (const size_t is = t.find(" is "); is != std::string_view::npos && !gpu_said_) {
            gpu_problem_.message += ": " + std::string(t.substr(is + 4));
            gpu_said_ = true;
        }
    if (gpu_problem_.notes.size() < kMaxNotes) gpu_problem_.notes.push_back({placed ? resolve(path) : std::string(), placed ? line : 0, 0, std::move(said)});
    return true;
}

void BuildScan::gpu_end() {
    gpu_said_ = false;
    if (!std::exchange(gpu_, 0)) return;
    BuildProblem p = std::move(gpu_problem_);
    gpu_problem_ = {};
    std::string key = "gpu" + std::to_string(p.severity) + p.path + ":" + std::to_string(p.line) + ":" + p.message;
    add_counted(std::move(p), std::move(key));  // (every thread's that made it: one row)
}

}  // namespace blit
