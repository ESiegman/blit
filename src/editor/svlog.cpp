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
// UVVM's alerts, "UVVM: ***  ERROR #1  ***".
LogSev vhdl_severity(std::string_view l) {
    std::string_view word;
    if (l.starts_with("%%")) {
        const size_t a = l.find(" Alert ");
        if (a == std::string_view::npos || l.find(" Log ") < a) return LogSev::kNone;
        word = l.substr(l.find_first_not_of(' ', a + 7) == std::string_view::npos ? l.size() : l.find_first_not_of(' ', a + 7));
    } else if (const size_t s = l.find("***  "); s != std::string_view::npos && l.find(" #", s) != std::string_view::npos && l.ends_with("***")) {
        word = l.substr(s + 5);
        if (word.starts_with("TB_")) word.remove_prefix(3);
    } else if (const size_t g = l.find(":("); g != std::string_view::npos && l.find('@') < g) {
        const size_t close = l.find("):", g);
        if (close == std::string_view::npos) return LogSev::kNone;
        const std::string_view in = l.substr(g + 2, close - g - 2);
        return in.ends_with(" failure") ? LogSev::kFatal : in.ends_with(" error") ? LogSev::kError : in.ends_with(" warning") ? LogSev::kWarning : LogSev::kNone;
    }
    return word.starts_with("FAILURE") ? LogSev::kFatal : word.starts_with("ERROR") ? LogSev::kError : word.starts_with("WARNING") ? LogSev::kWarning : LogSev::kNone;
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
        }
        if (found && n > 0) {
            *file = std::string(s.substr(b, e - b));
            *at = n;
            return true;
        }
    }
    return false;
}

LogLine log_line(std::string_view raw) {
    LogLine o;
    std::string_view l = strip_prefix(raw);
    if (l.starts_with("xmsim: ") || l.starts_with("ncsim: ")) l.remove_prefix(7);
    static constexpr std::pair<std::string_view, LogSev> kUvm[] = {
        {"UVM_INFO", LogSev::kInfo}, {"UVM_WARNING", LogSev::kWarning}, {"UVM_ERROR", LogSev::kError}, {"UVM_FATAL", LogSev::kFatal}};
    for (const auto& [word, sev] : kUvm) {
        if (!l.starts_with(word) || l.size() == word.size() || l[word.size()] != ' ') continue;
        std::string_view r = l.substr(word.size());
        while (!r.empty() && r[0] == ' ') r.remove_prefix(1);
        if (r.starts_with(":")) {  // (the summary: "UVM_ERROR :    2", a severity only where there were some)
            u32 n = 0;
            size_t k = 1;
            while (k < r.size() && r[k] == ' ') ++k;
            if (digits_at(r, k, &n) && n > 0) o.sev = sev;
            return o;
        }
        o.sev = sev, o.uvm = true;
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
    struct Word {
        std::string_view w;
        LogSev sev;
        bool anywhere;
    };
    static constexpr Word kWords[] = {
        {"** Fatal", LogSev::kFatal, false}, {"%Fatal", LogSev::kFatal, false}, {"*F,", LogSev::kFatal, true}, {"FATAL:", LogSev::kFatal, false}, {"Fatal:", LogSev::kFatal, false},
        {"** Error", LogSev::kError, false}, {"%Error", LogSev::kError, false}, {"*E,", LogSev::kError, true}, {"Error-[", LogSev::kError, false}, {"ERROR:", LogSev::kError, false},
        {"Error:", LogSev::kError, false}, {"** Warning", LogSev::kWarning, false}, {"%Warning", LogSev::kWarning, false}, {"*W,", LogSev::kWarning, true},
        {"Warning-[", LogSev::kWarning, false}, {"WARNING:", LogSev::kWarning, false}, {"Warning:", LogSev::kWarning, false}, {"** Note", LogSev::kInfo, false},
        {"*N,", LogSev::kInfo, true}, {"Note-[", LogSev::kInfo, false}, {"%Info", LogSev::kInfo, false},
    };
    for (const Word& w : kWords)
        if (w.anywhere ? l.find(w.w) != std::string_view::npos && l.find(w.w) < 24 : l.starts_with(w.w)) {
            o.sev = w.sev;
            break;
        }
    if (o.sev == LogSev::kNone) o.sev = vhdl_severity(l);
    if (o.sev == LogSev::kNone && (l.find("Assertion failed") != std::string_view::npos || l.find("TEST FAILED") != std::string_view::npos)) o.sev = LogSev::kError;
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
