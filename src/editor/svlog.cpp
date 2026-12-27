#include "svlog.hpp"

#include <algorithm>
#include <cctype>
#include <map>

#include "strutil.hpp"

namespace blit {

namespace {

std::string_view strip_prefix(std::string_view l) {
    while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
    if (l.starts_with("# ")) l.remove_prefix(2);
    else if (l == "#") l = {};
    while (!l.empty() && (l[0] == ' ' || l[0] == '\t')) l.remove_prefix(1);
    return l;
}

bool path_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '/' || c == '_' || c == '-' || c == '~' || c == '$'; }

bool digits_at(std::string_view s, size_t i, u32* n, size_t* end = nullptr) {
    size_t e = i;
    while (e < s.size() && std::isdigit(static_cast<unsigned char>(s[e]))) ++e;
    if (e == i || e - i > 9) return false;
    *n = static_cast<u32>(std::stoul(std::string(s.substr(i, e - i))));
    if (end) *end = e;
    return true;
}

bool unit_at(std::string_view s, size_t i, size_t* end) {
    static constexpr std::string_view kUnits[] = {"fs", "ps", "ns", "us", "ms", "s"};
    size_t e = i;
    while (e < s.size() && std::isalpha(static_cast<unsigned char>(s[e]))) ++e;
    std::string w(s.substr(i, e - i));
    for (char& c : w) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const std::string_view u : kUnits)
        if (w == u) {
            *end = e;
            return true;
        }
    return false;
}

// A time as written from i: digits (a point and more), a unit after them or not.
std::string time_at(std::string_view s, size_t i) {
    while (i < s.size() && s[i] == ' ') ++i;
    size_t e = i;
    while (e < s.size() && (std::isdigit(static_cast<unsigned char>(s[e])) || s[e] == '.')) ++e;
    if (e == i) return {};
    size_t u = e;
    while (u < s.size() && s[u] == ' ') ++u;
    size_t ue;
    if (unit_at(s, u, &ue)) return std::string(s.substr(i, e - i)) + " " + std::string(s.substr(u, ue - u));
    return std::string(s.substr(i, e - i));
}

std::string after(std::string_view s, std::string_view key) {
    const size_t at = s.find(key);
    if (at == std::string_view::npos) return {};
    size_t i = at + key.size();
    while (i < s.size() && s[i] == ' ') ++i;
    size_t e = i;
    while (e < s.size() && s[e] != ' ') ++e;
    return std::string(s.substr(i, e - i));
}

std::string last_part(std::string_view path) {
    const size_t dot = path.find_last_of("./");
    return std::string(dot == std::string_view::npos ? path : path.substr(dot + 1));
}

// What a line of a VHDL testbench's is: GHDL's "tb.vhd:12:5:@50ns:(assertion
// error): ...", OSVVM's "%%  20 ns  Alert  ERROR  in ..." and the heading of
// UVVM's alerts, "***  ERROR #1  ***"; and what either library says of the
// test at its end.
LogMark vhdl_mark(std::string_view l) {
    std::string_view word;
    if (l.starts_with(">> Simulation SUCCESS")) return {LogSev::kNone, LogMark::kPassed};
    if (l.starts_with(">> Simulation FAILED")) return {LogSev::kError, LogMark::kFailed};
    if (l.starts_with("%%")) {
        if (l.find(" DONE ") != std::string_view::npos) {
            if (l.find(" PASSED ") != std::string_view::npos) return {LogSev::kNone, LogMark::kPassed};
            if (l.find(" FAILED ") != std::string_view::npos) return {LogSev::kError, LogMark::kFailed};
        }
        const size_t a = l.find(" Alert ");
        if (a == std::string_view::npos || l.find(" Log ") < a) return {};
        word = str_trim_left(l.substr(a + 7));
    } else if (l.starts_with("***  ") && l.find(" #") != std::string_view::npos && l.ends_with("***")) {
        word = l.substr(5);
        if (word.starts_with("TB_")) word.remove_prefix(3);
    } else if (const size_t at = l.find(":@"), g = l.find(":(", at); at != std::string_view::npos && g != std::string_view::npos) {
        const size_t close = l.find("):", g);
        if (close == std::string_view::npos) return {};
        const std::string_view in = l.substr(g + 2, close - g - 2);
        return {in.ends_with(" failure") ? LogSev::kFatal : in.ends_with(" error") ? LogSev::kError : in.ends_with(" warning") ? LogSev::kWarning : LogSev::kNone};
    }
    const LogSev sev = word.starts_with("FAILURE") ? LogSev::kFatal : word.starts_with("ERROR") ? LogSev::kError : word.starts_with("WARNING") ? LogSev::kWarning : LogSev::kNone;
    return {sev, sev == LogSev::kNone ? LogMark::kLine : LogMark::kAlert};
}

// "test failed", in any case.
bool says_test_failed(std::string_view l) {
    static constexpr std::string_view kSaid = "test failed";
    return std::ranges::search(l, kSaid, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; }).begin() != l.end();
}

// What a line says by its own mark: UVM's, a simulator's, or VHDL's (above).
LogMark own_mark(std::string_view l) {
    static constexpr std::pair<std::string_view, LogSev> kUvm[] = {
        {"UVM_INFO", LogSev::kInfo}, {"UVM_WARNING", LogSev::kWarning}, {"UVM_ERROR", LogSev::kError}, {"UVM_FATAL", LogSev::kFatal}};
    for (const auto& [word, sev] : kUvm) {
        if (!l.starts_with(word)) continue;
        const std::string_view after = l.substr(word.size());
        if (!after.empty() && (std::isalnum(static_cast<unsigned char>(after[0])) || after[0] == '_')) continue;  // (UVM_ERRORS)
        const std::string_view r = str_trim_left(after);
        if (!r.starts_with(':')) return {sev};
        // (the summary: "UVM_ERROR :    2", a severity only where there were some)
        const std::string_view count = str_trim_left(r.substr(1));
        if (count.empty() || !std::isdigit(static_cast<unsigned char>(count[0]))) return {after.starts_with(':') ? sev : LogSev::kNone};
        return {count.find_first_not_of('0') < count.find_first_not_of("0123456789") ? sev : LogSev::kNone, LogMark::kCount};
    }
    // (Verilator's are after their time: "[50] %Error: ...")
    if (const size_t e = l.find("] "); l.starts_with('[') && e != std::string_view::npos && (l.substr(e + 2).starts_with('%') || l.substr(e + 2).starts_with("-Info"))) l.remove_prefix(e + 2);
    static constexpr std::pair<std::string_view, LogSev> kStarts[] = {
        {"** Fatal", LogSev::kFatal}, {"%Fatal", LogSev::kFatal}, {"FATAL:", LogSev::kFatal}, {"Fatal:", LogSev::kFatal},
        {"** Error", LogSev::kError}, {"%Error", LogSev::kError}, {"Error-[", LogSev::kError}, {"ERROR:", LogSev::kError}, {"Error:", LogSev::kError},
        {"** Warning", LogSev::kWarning}, {"%Warning", LogSev::kWarning}, {"Warning-[", LogSev::kWarning}, {"WARNING:", LogSev::kWarning}, {"Warning:", LogSev::kWarning},
        {"** Note", LogSev::kInfo}, {"Note-[", LogSev::kInfo}, {"%Info", LogSev::kInfo}, {"-Info", LogSev::kInfo},
    };
    for (const auto& [word, sev] : kStarts)
        if (l.starts_with(word)) return {sev};
    // (Cadence's, after its tool's name: "xmsim: *E,ASRTST")
    static constexpr std::pair<std::string_view, LogSev> kCadence[] = {{": *F,", LogSev::kFatal}, {": *E,", LogSev::kError}, {": *W,", LogSev::kWarning}, {": *N,", LogSev::kInfo}};
    for (const auto& [word, sev] : kCadence)
        if (l.starts_with(word.substr(2)) || l.find(word) != std::string_view::npos) return {sev};
    return vhdl_mark(l);
}

}  // namespace

std::string_view log_sev_name(LogSev s) {
    switch (s) {
        case LogSev::kInfo: return "info";
        case LogSev::kWarning: return "warning";
        case LogSev::kError: return "error";
        case LogSev::kFatal: return "fatal";
        default: return "";
    }
}

bool log_place(std::string_view s, std::string* file, u32* at) {
    static constexpr std::string_view kExts[] = {".svh", ".sv", ".vhdl", ".vhd", ".vh", ".v", ".cpp", ".cc", ".c", ".h"};
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '.') continue;
        std::string_view ext;
        for (const std::string_view e : kExts)
            if (s.substr(i).starts_with(e) && (i + e.size() == s.size() || !std::isalnum(static_cast<unsigned char>(s[i + e.size()])))) {
                ext = e;
                break;
            }
        if (ext.empty()) continue;
        size_t b = i;
        while (b > 0 && path_char(s[b - 1])) --b;
        if (b == i) continue;  // (".sv" alone)
        const size_t e = i + ext.size();
        u32 n = 0;
        bool found = false;
        if (e < s.size() && (s[e] == '(' || s[e] == ':' || s[e] == ',')) found = digits_at(s, e + 1, &n);
        else if (e + 1 < s.size() && s[e] == '"' && s[e + 1] == ',') {
            size_t k = e + 2;
            while (k < s.size() && s[k] == ' ') ++k;
            found = digits_at(s, k, &n);
        } else if (s.substr(e).starts_with(" Line:")) {  // (Questa's "File: tb.sv Line: 12", Vivado's "Line:12")
            size_t k = e + 6;
            while (k < s.size() && s[k] == ' ') ++k;
            found = digits_at(s, k, &n);
        }
        if (found && n > 0) {
            *file = std::string(s.substr(b, e - b));
            *at = n;
            return true;
        }
    }
    return false;
}

LogMark log_mark(std::string_view raw) {
    std::string_view l = strip_prefix(raw);
    if (l.starts_with("UVVM:")) l = strip_prefix(l.substr(5));
    // (Vivado's simulator's, of a testbench's $dumpfile: blit's run line has a
    // VCD open already, with every signal under the top, and the run goes on.)
    if (l.starts_with("ERROR: Could not open vcd file ") && l.ends_with("Only one VCD file is allowed to be open.")) return {LogSev::kInfo};
    LogMark m = own_mark(l);
    if (m.kind != LogMark::kLine) return m;
    // (A test's own word that it failed holds, whatever it was printed with;
    // an assertion's, only where the line has no severity: $warning's is one.)
    if (m.sev < LogSev::kError && (says_test_failed(l) || l.find("*** FAILED") != std::string_view::npos)) m = {LogSev::kError, LogMark::kLine, true};
    else if (m.sev == LogSev::kNone && l.find("Assertion failed") != std::string_view::npos) m.sev = LogSev::kError;
    return m;
}

LogLine log_line(std::string_view raw) {
    LogLine o;
    std::string_view l = strip_prefix(raw);
    if (l.starts_with("xmsim: ") || l.starts_with("ncsim: ")) l.remove_prefix(7);
    const LogMark mark = log_mark(l);
    o.sev = mark.sev;
    if (mark.kind == LogMark::kCount) return o;
    for (const std::string_view word : {"UVM_INFO", "UVM_WARNING", "UVM_ERROR", "UVM_FATAL"}) {
        if (!l.starts_with(word) || l.size() == word.size() || l[word.size()] != ' ') continue;
        std::string_view r = l.substr(word.size());
        while (!r.empty() && r[0] == ' ') r.remove_prefix(1);
        if (r.starts_with(":")) return o;
        o.uvm = true;
        if (!r.starts_with("@")) {  // (its place: file(line))
            const size_t sp = r.find(' ');
            const std::string_view place = r.substr(0, sp);
            const size_t open = place.rfind('(');
            u32 n = 0;
            if (open != std::string_view::npos && place.ends_with(")") && digits_at(place, open + 1, &n)) o.file = std::string(place.substr(0, open)), o.line = n;
            r = sp == std::string_view::npos ? std::string_view() : r.substr(sp + 1);
            while (!r.empty() && r[0] == ' ') r.remove_prefix(1);
        }
        if (r.starts_with("@")) {
            const size_t colon = r.find(':');
            o.time = colon == std::string_view::npos ? std::string() : std::string(r.substr(1, colon - 1));
            while (!o.time.empty() && o.time[0] == ' ') o.time.erase(0, 1);
            while (!o.time.empty() && o.time.back() == ' ') o.time.pop_back();
            r = colon == std::string_view::npos ? std::string_view() : r.substr(colon + 1);
            while (!r.empty() && r[0] == ' ') r.remove_prefix(1);
        }
        const size_t open = r.find(" [");
        const size_t close = open == std::string_view::npos ? open : r.find(']', open);
        if (close != std::string_view::npos) {
            o.component = std::string(r.substr(0, open));
            o.id = std::string(r.substr(open + 2, close - open - 2));
        }
        return o;
    }
    log_place(l, &o.file, &o.line);
    if (const size_t t = l.find("Time: "); t != std::string_view::npos) o.time = time_at(l, t + 6);
    else if (l.starts_with("[")) o.time = time_at(l, 1);  // (Verilator's "[50] %Error: ...")
    return o;
}

// Past a date (2026-12-07, 07-12-2026), a clock (12:34, 0:00:01.5), or both,
// that starts at i; i where there is none: "Item 1:", "top.sv:40:12".
static size_t clock_end(std::string_view l, size_t i) {
    const auto digits = [&](size_t at) {
        size_t n = 0;
        while (at + n < l.size() && std::isdigit(static_cast<unsigned char>(l[at + n]))) ++n;
        return n;
    };
    const auto is = [&](size_t at, char c) { return at < l.size() && l[at] == c; };
    size_t end = i, from = i;
    if (const size_t n = digits(i); (n == 4 || n == 2) && is(i + n, '-') && digits(i + n + 1) == 2 && is(i + n + 3, '-') && digits(i + n + 4) == 6 - n) {
        end = i + 10;
        from = is(end, 'T') || is(end, ' ') || is(end, '-') || is(end, ':') || is(end, '_') ? end + 1 : l.size();
    }
    const size_t h = digits(from), m = from + h + 1;
    if (!h || h > 4 || !is(m - 1, ':') || digits(m) != 2 || l[m] > '5') return end;
    if (is(m + 2, ':') && digits(m + 3) == 2 && l[m + 3] <= '5') {
        end = m + 5;
        if (is(end, '.') && digits(end + 1)) end += 1 + digits(end + 1);
        return end;
    }
    // (hours and minutes alone: not a file's line and column)
    const bool hours = h == 1 || (h == 2 && l.substr(from, 2) < "24");
    return hours && (from == 0 || l[from - 1] != ':' || from > i) ? m + 2 : end;
}

std::string log_masked(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        std::string low(l);
        for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        // (a simulator's report of its own run: every number in it)
        const bool stats = low.find("cpu time") != std::string::npos || low.find("cpu usage") != std::string::npos || low.find("elapsed") != std::string::npos ||
                           low.find("memory") != std::string::npos || low.find("wall clock") != std::string::npos || low.find("start time") != std::string::npos ||
                           low.find("end time") != std::string::npos || low.find("date:") != std::string::npos;
        std::string o;
        for (size_t i = 0; i < l.size();) {
            const char c = l[i];
            const bool start = i == 0 || !(std::isalnum(static_cast<unsigned char>(l[i - 1])) || l[i - 1] == '_');
            if (c == '@') {  // (@ 100, @100ns)
                size_t k = i + 1;
                while (k < l.size() && l[k] == ' ') ++k;
                const std::string t = time_at(l, k);
                if (!t.empty()) {
                    o += "@ <time>";
                    size_t e = k;
                    while (e < l.size() && (std::isdigit(static_cast<unsigned char>(l[e])) || l[e] == '.')) ++e;
                    size_t u = e, ue;
                    while (u < l.size() && l[u] == ' ') ++u;
                    i = unit_at(l, u, &ue) ? ue : e;
                    continue;
                }
            }
            if (start && std::isdigit(static_cast<unsigned char>(c))) {
                if (const size_t e = clock_end(l, i); e > i) {
                    o += "<clock>";
                    i = e;
                    continue;
                }
                size_t d = i;
                while (d < l.size() && (std::isdigit(static_cast<unsigned char>(l[d])) || l[d] == '.')) ++d;
                size_t u = d, ue;
                while (u < l.size() && l[u] == ' ') ++u;
                if (unit_at(l, u, &ue)) {
                    o += "<time>";
                    i = ue;
                    continue;
                }
                // (a seed: a number after a word with "seed" in it)
                const size_t s = low.rfind("seed", i);
                bool seed = false;
                if (s != std::string::npos) {
                    seed = true;
                    for (size_t k = s + 4; k < i && seed; ++k) seed = l[k] == ' ' || l[k] == '=' || l[k] == ':' || l[k] == '+' || l[k] == '_' || std::isalpha(static_cast<unsigned char>(l[k]));
                }
                const bool after_time = low.substr(0, i).ends_with("time: ") || low.substr(0, i).ends_with("time ") || low.substr(0, i).ends_with("time=");
                if (seed || stats || after_time) {
                    o += seed ? "<seed>" : after_time ? "<time>" : "<n>";
                    i = d;
                    continue;
                }
                o.append(l.substr(i, d - i));
                i = d;
                continue;
            }
            o += c;
            ++i;
        }
        out += o;
        out += '\n';
    }
    return out;
}

std::vector<AssertRow> assert_rows(std::string_view output) {
    std::vector<AssertRow> rows;
    std::map<std::string, size_t> at;
    auto row = [&](const std::string& path, const std::string& name, const std::string& file, u32 line) -> AssertRow& {
        const std::string key = !path.empty() ? path : name + "@" + file + ":" + std::to_string(line);
        const auto [it, fresh] = at.try_emplace(key, rows.size());
        if (fresh) {
            AssertRow r;
            r.path = path, r.name = name.empty() ? last_part(path) : name, r.file = file, r.line = line;
            rows.push_back(std::move(r));
        }
        AssertRow& r = rows[it->second];
        if (r.file.empty() && !file.empty()) r.file = file, r.line = line;
        return r;
    };
    u32 number = 0;  // (the line being read, from 1)
    auto fail = [&](AssertRow& r, const std::string& time, const std::string& message) {
        if (r.fails == 0) r.message = message, r.at = number;
        ++r.fails;
        if (r.times.size() < 10000) r.times.push_back(time);
    };
    std::vector<std::string_view> lines;
    for (size_t p = 0; p < output.size();) {
        size_t nl = output.find('\n', p);
        if (nl == std::string_view::npos) nl = output.size();
        lines.push_back(output.substr(p, nl - p));
        p = nl + 1;
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view l = strip_prefix(lines[i]);
        number = static_cast<u32>(i + 1);
        std::string file;
        u32 line = 0;
        // Verilator: "[50] %Error: tb.sv:12: Assertion failed in TOP.tb.a_valid: msg"
        if (const size_t a = l.find("Assertion failed in "); a != std::string_view::npos && (l.find("%Error") != std::string_view::npos || l.find("%Warning") != std::string_view::npos)) {
            std::string_view rest = l.substr(a + 20);
            const size_t colon = rest.find(':');
            std::string path(rest.substr(0, colon));
            if (path.starts_with("TOP.")) path.erase(0, 4);
            const std::string msg = colon == std::string_view::npos ? std::string() : std::string(rest.substr(colon + 1));
            log_place(l, &file, &line);
            const std::string t = l.starts_with("[") ? time_at(l, 1) : std::string();
            fail(row(path, {}, file, line), t, msg.empty() ? "Assertion failed" : msg.substr(msg.find_first_not_of(' ') == std::string::npos ? 0 : msg.find_first_not_of(' ')));
            continue;
        }
        // Xcelium: "xmsim: *E,ASRTST (./tb.sv,12): (time 50 NS) Assertion tb.a_valid has failed (2 cycles, starting 30 NS)"
        if (l.find(",ASRTST") != std::string_view::npos) {
            log_place(l, &file, &line);
            const size_t ta = l.find("(time ");
            const std::string t = ta == std::string_view::npos ? std::string() : time_at(l, ta + 6);
            const size_t as = l.find("Assertion ");
            std::string path;
            if (as != std::string_view::npos) {
                const std::string_view r = l.substr(as + 10);
                path = std::string(r.substr(0, r.find(' ')));
            }
            AssertRow& r = row(path, {}, file, line);
            if (l.find("has failed") != std::string_view::npos || l.find("*E,") != std::string_view::npos) fail(r, t, std::string(as == std::string_view::npos ? l : l.substr(as)));
            continue;
        }
        // VCS: "\"tb.sv\", 12: tb.a_valid: started at 30ns failed at 50ns"
        if (l.starts_with("\"") && (l.find(" failed at ") != std::string_view::npos || l.find(" succeeded at ") != std::string_view::npos) && l.find(": started at") != std::string_view::npos) {
            log_place(l, &file, &line);
            const size_t c1 = l.find(": ");
            const size_t c2 = c1 == std::string_view::npos ? c1 : l.find(':', c1 + 2);
            const std::string path = c2 == std::string_view::npos ? std::string() : std::string(l.substr(c1 + 2, c2 - c1 - 2));
            AssertRow& r = row(path, {}, file, line);
            if (const size_t f = l.find(" failed at "); f != std::string_view::npos) {
                std::string msg = "failed";
                if (i + 1 < lines.size() && strip_prefix(lines[i + 1]).starts_with("Offending")) msg = std::string(strip_prefix(lines[i + 1]));
                fail(r, time_at(l, f + 11), msg);
            } else {
                ++r.passes, r.counted = true;
            }
            continue;
        }
        // GHDL: "tb.vhd:12:5:@50ns:(psl assertion error): msg", "...:(assertion error): msg" (a report's is "(report error)")
        if (const size_t a = l.find("assertion "); a != std::string_view::npos && l.find(":@") < a) {
            const size_t open = l.rfind('(', a), close = l.find("):", a), when = l.find(":@");
            if (open != std::string_view::npos && close != std::string_view::npos && open > when) {
                const std::string_view what = l.substr(a + 10, close - a - 10);
                const bool bad = what == "error" || what == "failure", warning = what == "warning";
                if (!bad && !warning) continue;
                log_place(l, &file, &line);
                AssertRow& r = row({}, std::string(path_base(file)) + ":" + std::to_string(line), file, line);
                const std::string_view msg = l.substr(close + 2);
                if (bad) fail(r, std::string(l.substr(when + 2, open - when - 3)), std::string(msg.substr(std::min(msg.size(), msg.find_first_not_of(' ')))));
                else ++r.warns;
                continue;
            }
        }
        // Vivado's simulator's: "ERROR: Assertion failed." over "Time: 25 ns
        // Started: 15 ns Scope: /tb File: /p/tb.sv Line:11", which has no name
        // but its place; with a message of its own, that line before "Error:
        // msg" (more lines of it) and "Time: 25 ns  Iteration: 0  Process: ...".
        // An immediate one's is that second kind alone, its label ending the scope.
        if (const bool plain = l.starts_with("ERROR: Assertion failed."), said = l.starts_with("Error: ") || l.starts_with("Fatal: "), first = l.starts_with("Time: ") && l.contains(" Started: "); plain || said || first) {
            const size_t from = first ? i : i + 1;
            std::string msg = plain ? "Assertion failed" : said ? std::string(str_trim(l.substr(7))) : std::string();
            size_t k = from;
            while (k < lines.size() && k < from + 9 && !strip_prefix(lines[k]).starts_with("Time: ")) {
                if (const std::string_view more = str_trim(strip_prefix(lines[k])); !more.empty()) msg += " " + std::string(more);
                ++k;
            }
            const std::string_view when = k < lines.size() ? strip_prefix(lines[k]) : std::string_view();
            const bool concurrent = when.contains(" Started: "), xsim = when.starts_with("Time: ") && (concurrent || when.contains(" Iteration: ")) && when.contains(" File: ");
            if (xsim && (concurrent || said)) {
                (void)log_place(when, &file, &line);
                std::string path;
                if (first) {  // (its message, where the next is the same place's)
                    size_t m = i + 1;
                    msg.clear();
                    while (m < lines.size() && m < i + 10 && !strip_prefix(lines[m]).starts_with("Time: ")) {
                        const std::string_view more = str_trim(strip_prefix(lines[m]));
                        const bool head = msg.empty() && (more.starts_with("Error: ") || more.starts_with("Fatal: ") || more.starts_with("Warning: "));
                        if (msg.empty() && !head) break;
                        msg += (head ? "" : " ") + std::string(head ? more.substr(more.find(": ") + 2) : more);
                        ++m;
                    }
                    std::string other;
                    u32 at_line = 0;
                    if (!msg.empty() && m < lines.size() && log_place(strip_prefix(lines[m]), &other, &at_line) && other == file && at_line == line) k = m;
                    else msg = "Assertion failed";
                } else if (!concurrent) {  // "Process: /tb/Initial16_6  Scope: tb.Block16_7.a_imm": the label, in its instance
                    std::string in = after(when, "Process: "), scope = after(when, "Scope: ");
                    in = in.substr(0, in.rfind('/'));
                    if (in.starts_with('/')) in.erase(0, 1);
                    std::ranges::replace(in, '/', '.');
                    const std::string label = scope.substr(scope.rfind('.') + 1);
                    if (scope.starts_with(in + ".") && !label.starts_with("Block")) path = in + "." + label;
                    else if (msg != "Assertion violation") continue;  // ($error)
                }
                fail(row(path, path.empty() ? (line ? std::string(path_base(file)) + ":" + std::to_string(line) : msg) : std::string(), file, line), time_at(when, 6), msg);
                i = k;
                continue;
            }
        }
        // Questa's (and Icarus's) $error: "** Error: msg" / "ERROR: tb.sv:12: msg", then
        // "Time: 50 ns Started: 40 ns  Scope: tb.a_valid File: tb.sv Line: 12".
        const bool questa = l.starts_with("** Error") || l.starts_with("** Fatal") || l.starts_with("** Warning");
        const bool icarus = l.starts_with("ERROR: ") || l.starts_with("FATAL: ") || l.starts_with("WARNING: ");
        if ((questa || icarus) && i + 1 < lines.size()) {
            const std::string_view next = strip_prefix(lines[i + 1]);
            if (!next.starts_with("Time:")) continue;
            const std::string scope = after(next, "Scope: ");
            std::string f = after(next, "File: ");
            u32 n = 0;
            if (const size_t k = next.find("Line: "); k != std::string_view::npos) digits_at(next, k + 6, &n);
            if (f.empty()) log_place(l, &f, &n);
            const bool sva = next.find("Started:") != std::string_view::npos || l.find("ssertion") != std::string_view::npos;
            if (!sva && scope.empty()) continue;
            size_t m = l.find(": ");
            std::string msg = m == std::string_view::npos ? std::string(l) : std::string(l.substr(m + 2));
            if (icarus) {  // ("tb.sv:12: msg": the place left off)
                std::string pf;
                u32 pl = 0;
                if (log_place(msg, &pf, &pl) && msg.starts_with(pf)) {
                    const size_t c = msg.find(": ");
                    msg = c == std::string::npos ? msg : msg.substr(c + 2);
                }
            }
            AssertRow& r = row(scope, scope.empty() ? f + ":" + std::to_string(n) : std::string(), f, n);
            if (!l.starts_with("** Warning") && !l.starts_with("WARNING")) fail(r, time_at(next, 5), msg);
            else ++r.warns;
            ++i;
            continue;
        }
    }
    // (in the order each first failed: by the time of its first failure, as written in the output)
    std::vector<AssertRow> failed, never;
    for (AssertRow& r : rows) (r.fails ? failed : never).push_back(std::move(r));
    failed.insert(failed.end(), std::make_move_iterator(never.begin()), std::make_move_iterator(never.end()));
    return failed;
}

}  // namespace blit
