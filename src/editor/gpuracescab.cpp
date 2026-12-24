// The report LLNL's Scabbard writes as a program ends (gpurace.hpp), its
// rtl/src/ReportWriter.cpp's: on a terminal each line after a mark
// ("[scab.rtl:REPORT]"), an item in braces for each race, with what it is,
// and the two events.
#include <map>

#include "gpurace.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// A line without its mark and indentation. (In a file it has no mark, and
// for its indentation 32 characters whose code is how deep it is, line ends
// among them.)
std::string_view plain(std::string_view line) {
    if (line.starts_with("[scab"))
        if (const size_t end = line.find(']'); end != std::string_view::npos) line.remove_prefix(end + 1);
    while (!line.empty() && static_cast<unsigned char>(line.front()) <= ' ') line.remove_prefix(1);
    return str_trim(line);
}

bool after(std::string_view line, std::string_view key, std::string_view* rest) {
    if (!line.starts_with(key)) return false;
    *rest = str_trim(line.substr(key.size()));
    return true;
}

u64 number(std::string_view s, unsigned base = 10) {
    u64 n = 0;
    for (const char c : s) {
        const unsigned d = c >= '0' && c <= '9' ? static_cast<unsigned>(c - '0') : c >= 'a' && c <= 'f' ? static_cast<unsigned>(c - 'a') + 10 : 99;
        if (d >= base) break;
        n = n * base + d;
    }
    return n;
}

// [`saxpy(float*)()`:12,7]("dir/a.hip":12,7)
GpuRacePlace source(std::string_view s) {
    GpuRacePlace p;
    const size_t name = s.find('`'), end = s.find("()`:"), file = s.find("](\""), close = s.rfind("\":");
    if (name != std::string_view::npos && end != std::string_view::npos && end > name) p.function = s.substr(name + 1, end - name - 1);
    if (file == std::string_view::npos || close == std::string_view::npos || close < file + 3) return p;
    p.file = s.substr(file + 3, close - file - 3);
    const std::string_view at = s.substr(close + 2);
    p.line = static_cast<u32>(number(at));
    if (const size_t comma = at.find(','); comma != std::string_view::npos) p.col = static_cast<u32>(number(at.substr(comma + 1)));
    return p;
}

}  // namespace

bool gpurace_is_scabbard(std::string_view text) { return text.substr(0, 1u << 16).contains("DEFAULT STREAM BEHAVIOR:"); }

GpuRaceReport gpurace_read_scabbard(std::string_view text) {
    GpuRaceReport r;
    struct Event {
        bool there = false;
        GpuRaceAccess a;
        u64 at = 0, end = 0;
    };
    Event event[2];
    std::string result;
    u64 times = 1;
    int on = -1;
    std::map<u64, i64> streams;  // (their addresses, numbered as they come; 0 is the default one)
    const auto finish = [&] {
        const bool race = result == "DATA RACE FOUND";
        if ((race || result.starts_with("POSSIBLE") || result.starts_with("Unprotected")) && event[0].there) {
            GpuRacePair p;
            p.certain = race, p.times = times;
            Event &x = event[0], &y = event[1];
            if (!y.there) {
                // (Only the CPU's side: a kernel holds the memory, it does not say which.)
                p.second = x.a;
                p.first.gpu = true, p.first.known = false, p.first.write = !x.a.write;
            } else {
                // The events come by their times in this run, where the CPU may
                // have been first by luck; it is the GPU it should wait for.
                const bool turned = !x.a.gpu && y.a.gpu;
                p.first = turned ? y.a : x.a, p.second = turned ? x.a : y.a;
            }
            r.pairs.push_back(std::move(p));
        }
        event[0] = event[1] = {}, result.clear(), times = 1, on = -1;
    };
    for (const std::string_view line : str_split(text, '\n')) {
        const std::string_view l = plain(line);
        std::string_view rest;
        if (l == "- {") finish();
        else if (after(l, "RESULT:", &rest)) result = rest;
        else if (after(l, "OCCURRENCE COUNT:", &rest)) times = std::max<u64>(1, number(rest));
        else if (after(l, "EVENT 1:", &rest)) on = 0, event[0].there = rest != "null";
        else if (after(l, "EVENT 2:", &rest)) on = 1, event[1].there = rest != "null";
        else if (on < 0) continue;
        else if (after(l, "device:", &rest)) event[on].a.gpu = rest.starts_with("DEVICE");
        else if (after(l, "srcLoc:", &rest)) {
            GpuRaceAccess& a = event[on].a;
            a.at = source(rest);
            if (a.gpu) a.kernel = a.at.function;
        } else if (after(l, "metadata:", &rest)) {
            event[on].a.write = rest.find("WRITE") != std::string_view::npos;
            event[on].a.atomic = rest.find("ATOMIC") != std::string_view::npos;
        } else if (after(l, "threadID: 0x", &rest)) {
            event[on].a.thread = 0;  // (an address: which thread it was is not known)
        } else if (after(l, "job: {stream: 0x", &rest)) {
            const u64 s = number(rest, 16);
            event[on].a.stream = s ? streams.try_emplace(s, static_cast<i64>(streams.size()) + 1).first->second : 0;
        }
    }
    finish();
    return r;
}

}  // namespace blit
