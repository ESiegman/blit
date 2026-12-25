// System calls on a timeline (systrace.hpp).
#include "systrace.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <map>
#include <unordered_map>

#include "json.hpp"
#include "shell.hpp"

namespace blit {

namespace {

constexpr i64 kDay = 86'400'000'000'000;
constexpr size_t kDetailMost = 512;  // (a call's line kept as its detail, in bytes)

bool digit(char c) { return c >= '0' && c <= '9'; }
bool all_digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, digit); }

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// The next word of `s` (past spaces), `s` left after it.
std::string_view word(std::string_view* s) {
    *s = trim(*s);
    size_t e = 0;
    while (e < s->size() && (*s)[e] != ' ' && (*s)[e] != '\t') ++e;
    const std::string_view w = s->substr(0, e);
    s->remove_prefix(e);
    return w;
}

u64 to_u64(std::string_view s) {
    u64 v = 0;
    for (const char c : s) v = v * 10 + static_cast<u64>(c - '0');
    return v;
}

// "SECONDS.FRACTION" (up to ns) as ns; false if it is not one.
bool seconds_ns(std::string_view s, i64* ns) {
    const size_t dot = s.find('.');
    const std::string_view whole = s.substr(0, dot);
    const std::string_view frac = dot == std::string_view::npos ? std::string_view() : s.substr(dot + 1);
    if (!all_digits(whole) || whole.size() > 11 || (dot != std::string_view::npos && !all_digits(frac))) return false;
    i64 f = 0;
    for (size_t i = 0; i < 9; ++i) f = f * 10 + (i < frac.size() ? frac[i] - '0' : 0);
    *ns = static_cast<i64>(to_u64(whole)) * 1'000'000'000 + f;
    return true;
}

// "HH:MM:SS[.FRACTION]" as ns from midnight.
bool time_of_day(std::string_view s, i64* ns) {
    if (s.size() < 8 || s[2] != ':' || s[5] != ':' || !all_digits(s.substr(0, 2)) || !all_digits(s.substr(3, 2))) return false;
    i64 sec = 0;
    if (!seconds_ns(s.substr(6), &sec) || sec >= 61'000'000'000) return false;
    *ns = (static_cast<i64>(to_u64(s.substr(0, 2))) * 3600 + static_cast<i64>(to_u64(s.substr(3, 2))) * 60) * 1'000'000'000 + sec;
    return true;
}

std::string clip(std::string_view s) {
    if (s.size() <= kDetailMost) return std::string(s);
    size_t n = kDetailMost;
    while (n > 0 && (static_cast<u8>(s[n]) & 0xC0) == 0x80) --n;  // (not inside a character)
    return std::string(s.substr(0, n)) + "\xE2\x80\xA6";
}

std::string base_name(std::string_view path) {
    const size_t slash = path.rfind('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

// A call as strace or fs_usage told it.
struct Call {
    u64 tid = 0;
    i64 t0 = 0, t1 = 0;
    bool timed = false;  // (its length known)
    bool open = false;   // (unfinished, not yet resumed)
    std::string name, text, err, result;
};

// What happened to a thread that was no call: a signal, its end.
struct Mark {
    u64 tid = 0;
    i64 t = 0;
    std::string name;
};

// A line's error, as strace writes it after " = ": "-1 ENOENT (...)", "? ERESTARTSYS (...)".
std::string error_of(std::string_view result) {
    std::string_view r = result;
    const std::string_view first = word(&r);
    const std::string_view second = word(&r);
    if ((first != "-1" && first != "?") || second.size() < 2 || second[0] != 'E') return {};
    for (const char c : second)
        if (!(c >= 'A' && c <= 'Z') && !digit(c)) return {};
    return std::string(second);
}

// A call's text as strace ends it: " = RESULT" and " <SECONDS>" taken off.
void call_end(std::string_view rest, Call* c) {
    rest = trim(rest);
    if (rest.size() > 2 && rest.back() == '>') {
        const size_t lt = rest.rfind('<');
        if (i64 d = 0; lt != std::string_view::npos && seconds_ns(rest.substr(lt + 1, rest.size() - lt - 2), &d)) {
            c->t1 = c->t0 + d, c->timed = true;
            rest = trim(rest.substr(0, lt));
        }
    }
    if (const size_t eq = rest.rfind(" = "); eq != std::string_view::npos) {
        c->result = std::string(trim(rest.substr(eq + 3)));
        c->err = error_of(c->result);
    }
    c->text += std::string(rest);
}

const char* kErrnos[][2] = {
    {"1", "EPERM"},   {"2", "ENOENT"},   {"4", "EINTR"},       {"5", "EIO"},          {"9", "EBADF"},      {"12", "ENOMEM"},
    {"13", "EACCES"}, {"16", "EBUSY"},   {"17", "EEXIST"},     {"20", "ENOTDIR"},     {"21", "EISDIR"},    {"22", "EINVAL"},
    {"24", "EMFILE"}, {"28", "ENOSPC"},  {"32", "EPIPE"},      {"35", "EAGAIN"},      {"36", "EINPROGRESS"}, {"45", "ENOTSUP"},
    {"48", "EADDRINUSE"}, {"54", "ECONNRESET"}, {"57", "ENOTCONN"}, {"60", "ETIMEDOUT"}, {"61", "ECONNREFUSED"}, {"63", "ENAMETOOLONG"},
    {"66", "ENOTEMPTY"}, {"93", "ENOATTR"},
};

// A Mac's errno by number, as its name ("E" and the number for one not known).
std::string mac_errno(std::string_view n) {
    for (const auto& e : kErrnos)
        if (n == e[0]) return e[1];
    return "E" + std::string(n);
}

}  // namespace

i64 sys_time_of_day(i64 tod_ns, const SysClock& clock) {
    const i64 offset = static_cast<i64>(clock.utc_offset_s) * 1'000'000'000;
    const i64 ref_local = clock.ref_ns + offset;
    i64 local = ref_local - (((ref_local % kDay) + kDay) % kDay) + tod_ns;
    if (local > ref_local + 60'000'000'000) local -= kDay;  // (yesterday's, before it turned midnight)
    return local - offset;
}

namespace {

// A strace line's start: "[pid N] " or "N " (-f), then its time; false if it has no time.
bool strace_head(std::string_view* line, u64* tid, i64* t, bool* of_day) {
    std::string_view s = trim(*line);
    if (s.starts_with("[pid ")) {
        s.remove_prefix(5);
        const size_t close = s.find(']');
        if (close == std::string_view::npos || !all_digits(trim(s.substr(0, close)))) return false;
        *tid = to_u64(trim(s.substr(0, close)));
        s.remove_prefix(close + 1);
    } else {
        std::string_view after = s;
        const std::string_view first = word(&after);
        if (all_digits(first) && !after.empty()) *tid = to_u64(first), s = after;
    }
    const std::string_view stamp = word(&s);
    if (seconds_ns(stamp, t) && stamp.find('.') != std::string_view::npos && stamp.size() >= 12) *of_day = false;
    else if (time_of_day(stamp, t)) *of_day = true;
    else return false;
    *line = trim(s);
    return true;
}

bool ident(std::string_view s, size_t* end) {
    size_t e = 0;
    while (e < s.size() && (std::isalnum(static_cast<unsigned char>(s[e])) || s[e] == '_')) ++e;
    *end = e;
    return e > 0;
}

}  // namespace

bool looks_like_strace(std::string_view head) {
    int seen = 0, good = 0;
    for (size_t at = 0; at < head.size() && seen < 8;) {
        size_t nl = head.find('\n', at);
        if (nl == std::string_view::npos) nl = head.size();
        std::string_view line = head.substr(at, nl - at);
        at = nl + 1;
        if (trim(line).empty()) continue;
        if (nl == head.size() && seen > 0) break;  // (a line cut short)
        ++seen;
        u64 tid = 0;
        i64 t = 0;
        bool day = false;
        size_t e = 0;
        if (strace_head(&line, &tid, &t, &day) &&
            (line.starts_with("<... ") || line.starts_with("--- ") || line.starts_with("+++ ") || (ident(line, &e) && e < line.size() && line[e] == '(')))
            ++good;
    }
    return seen > 0 && good * 2 > seen;
}

bool read_strace(std::string_view text, const SysClock& clock, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop) {
    std::vector<Call> calls;
    std::vector<Mark> marks;
    std::unordered_map<u64, size_t> open;  // a thread's unfinished call
    std::vector<u64> order;                // threads by their first line
    u64 bad = 0, lines = 0;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (trim(line).empty()) continue;
        if (++lines % 1024 == 0 && stop.stop_requested()) return *why = "Stopped", false;
        u64 tid = 0;
        i64 t = 0;
        bool day = false;
        if (!strace_head(&line, &tid, &t, &day)) {
            ++bad;
            continue;
        }
        if (day) t = sys_time_of_day(t, clock);
        if (std::ranges::find(order, tid) == order.end()) order.push_back(tid);
        if (line.starts_with("--- ")) {  // a signal: "--- SIGCHLD {...} ---"
            std::string_view s = line.substr(4);
            marks.push_back({tid, t, std::string(word(&s))});
        } else if (line.starts_with("+++ ")) {  // its end: "+++ exited with 0 +++", "+++ killed by SIGKILL +++"
            std::string_view s = line.substr(4);
            if (s.ends_with(" +++")) s.remove_suffix(4);
            marks.push_back({tid, t, std::string(trim(s))});
        } else if (line.starts_with("<... ")) {  // "<... NAME resumed>REST"
            std::string_view s = line.substr(5);
            const size_t r = s.find(" resumed>");
            const auto it = open.find(tid);
            if (r == std::string_view::npos || it == open.end() || calls[it->second].name != s.substr(0, r)) {
                ++bad;
                continue;
            }
            Call& c = calls[it->second];
            c.open = false;
            open.erase(it);
            call_end(s.substr(r + 9), &c);
            if (!c.timed) c.t1 = t, c.timed = true;  // (strace without -T: to the time it was resumed)
        } else {
            size_t e = 0;
            if (!ident(line, &e) || e >= line.size() || line[e] != '(') {
                ++bad;
                continue;
            }
            Call c;
            c.tid = tid, c.t0 = c.t1 = t;
            c.name = std::string(line.substr(0, e));
            if (const size_t u = line.rfind(" <unfinished ...>"); u != std::string_view::npos) {
                c.text = std::string(line.substr(0, u));
                c.open = true;
                if (const auto it = open.find(tid); it != open.end()) calls[it->second].open = false;  // (never resumed)
                open[tid] = calls.size();
            } else {
                call_end(line, &c);
            }
            calls.push_back(std::move(c));
        }
    }
    if (calls.empty() && marks.empty())
        return *why = lines && bad == lines ? "no times in strace's lines: record with strace -f -ttt -T" : "no system calls in it", false;

    // Processes: a thread made by clone with CLONE_THREAD is of its maker's
    // process; anything else made (fork, vfork, clone without it) is a
    // process of its own, named after its maker's until it runs execve.
    std::unordered_map<u64, u64> thread_of, parent_of;  // (a thread's maker, a process's)
    std::unordered_map<u64, std::string> exec_name;     // (the programs a process ran, by execve)
    for (const Call& c : calls) {
        const bool makes = c.name == "clone" || c.name == "clone3" || c.name == "fork" || c.name == "vfork";
        if (makes && all_digits(c.result) && to_u64(c.result) != 0) {
            const u64 child = to_u64(c.result);
            if (c.text.find("CLONE_THREAD") != std::string::npos) thread_of[child] = c.tid;
            else parent_of[child] = c.tid;
            if (std::ranges::find(order, child) == order.end()) order.push_back(child);
        }
    }
    std::function<u64(u64, int)> proc = [&](u64 tid, int depth) -> u64 {
        const auto it = thread_of.find(tid);
        return it == thread_of.end() || depth > 64 ? tid : proc(it->second, depth + 1);
    };
    for (const Call& c : calls)
        if (c.name == "execve" && c.result == "0") {
            const size_t q = c.text.find('"');
            const size_t q2 = q == std::string::npos ? q : c.text.find('"', q + 1);
            if (q2 == std::string::npos) continue;
            std::string& n = exec_name[proc(c.tid, 0)];  // (each program it ran, in turn: "sh → sleep")
            const std::string name = base_name(std::string_view(c.text).substr(q + 1, q2 - q - 1));
            if (n.empty()) n = name;
            else if (n.find(" \xE2\x86\x92 ") == n.rfind(" \xE2\x86\x92 ")) n += " \xE2\x86\x92 " + name;  // (three at most)
        }
    std::function<std::string(u64, int)> name_of = [&](u64 pid, int depth) -> std::string {
        if (const auto it = exec_name.find(pid); it != exec_name.end()) return it->second;
        const auto p = parent_of.find(pid);
        return p == parent_of.end() || depth > 64 ? std::string("process") : name_of(proc(p->second, 0), depth + 1);
    };

    std::unordered_map<u64, u32> groups, tracks;
    u32 nth = 0;
    for (const u64 tid : order) {
        const u64 pid = proc(tid, 0);
        auto g = groups.find(pid);
        // (Without -f strace names no thread: its one is 0, "calls".)
        if (g == groups.end()) g = groups.emplace(pid, out->track(name_of(pid, 0) + (pid ? " " + std::to_string(pid) : std::string()), -1, TraceKind::kGroup, nth++)).first;
        tracks[tid] = out->track(!tid ? std::string("calls") : tid == pid ? std::to_string(tid) : "thread " + std::to_string(tid), static_cast<i32>(g->second), TraceKind::kThread, nth++);
    }
    u64 failed = 0, spans = 0;
    for (const Call& c : calls) {
        const u32 track = tracks[c.tid];
        if (!c.err.empty()) ++failed;
        if (c.open) {
            out->instant(track, static_cast<u64>(c.t0), c.name + " (unfinished)");
        } else if (!c.timed || c.result == "?") {
            out->instant(track, static_cast<u64>(c.t0), c.name);
        } else {
            out->span(track, static_cast<u64>(c.t0), static_cast<u64>(std::max(c.t1, c.t0)), c.err.empty() ? c.name : c.name + " " + c.err, 0, clip(c.text));
            ++spans;
        }
    }
    for (const Mark& m : marks) out->instant(tracks[m.tid], static_cast<u64>(m.t), m.name);
    if (!out->finish(stop)) return *why = "Stopped", false;
    about->kind = "strace";
    about->program = order.empty() ? std::string() : name_of(proc(order[0], 0), 0);
    about->spans = spans;
    about->markers = marks.size();
    about->skipped = bad;
    about->wall_clock = true;
    if (failed) about->kind += ", " + std::to_string(failed) + " failed calls";
    return true;
}

namespace {

// An fs_usage line (-w): "HH:MM:SS.uuuuuu  CALL  ARGS... [PATH]  SECONDS [W] PROCESS.THREAD",
// its time the call's end.
struct FsLine {
    i64 end = 0, length = 0;
    std::string call, detail, err, process;
    u64 thread = 0;
};

bool fs_usage_line(std::string_view line, FsLine* f) {
    line = trim(line);
    std::string_view s = line;
    const std::string_view stamp = word(&s);
    if (!time_of_day(stamp, &f->end)) return false;
    const std::string_view call = word(&s);
    if (call.empty()) return false;
    // From the right: the process (its name may have spaces) after the
    // last word that is a length of time, a W (it waited) between.
    std::vector<std::pair<size_t, size_t>> words;  // (offset in s, length)
    for (size_t i = 0; i < s.size();) {
        while (i < s.size() && s[i] == ' ') ++i;
        size_t e = i;
        while (e < s.size() && s[e] != ' ') ++e;
        if (e > i) words.emplace_back(i, e - i);
        i = e;
    }
    for (size_t k = words.size(); k-- > 0;) {
        const std::string_view w = s.substr(words[k].first, words[k].second);
        const size_t dot = w.find('.');
        if (dot == std::string_view::npos || w.size() - dot != 7 || !seconds_ns(w, &f->length)) continue;
        size_t from = k + 1;
        if (from < words.size() && s.substr(words[from].first, words[from].second) == "W") ++from;
        if (from >= words.size()) return false;
        const std::string_view proc = s.substr(words[from].first);
        const size_t pd = proc.rfind('.');
        if (pd == std::string_view::npos || !all_digits(proc.substr(pd + 1))) return false;
        f->process = std::string(trim(proc.substr(0, pd)));
        f->thread = to_u64(proc.substr(pd + 1));
        f->call = std::string(call);
        std::string_view mid = trim(s.substr(0, words[k].first));
        // The error's number, "[  2]" (three wide: not "[3]/path", a path
        // from a file descriptor); exit's is its status, not an error.
        for (size_t b = mid.find('['); b != std::string_view::npos && call != "exit"; b = mid.find('[', b + 1)) {
            if (b + 4 >= mid.size() || mid[b + 4] != ']' || (b + 5 < mid.size() && mid[b + 5] != ' ')) continue;
            const std::string_view n = trim(mid.substr(b + 1, 3));
            if (all_digits(n)) {
                f->err = mac_errno(n);
                break;
            }
        }
        f->detail = std::string(call) + "  " + std::string(mid);
        return true;
    }
    return false;
}

}  // namespace

bool looks_like_fs_usage(std::string_view head) {
    int seen = 0, good = 0;
    for (size_t at = 0; at < head.size() && seen < 8;) {
        size_t nl = head.find('\n', at);
        if (nl == std::string_view::npos) nl = head.size();
        const std::string_view line = head.substr(at, nl - at);
        at = nl + 1;
        if (trim(line).empty() || (nl == head.size() && seen > 0)) continue;
        ++seen;
        FsLine f;
        if (fs_usage_line(line, &f)) ++good;
    }
    return seen > 0 && good * 2 > seen;
}

bool read_fs_usage(std::string_view text, const SysClock& clock, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop) {
    std::map<std::string, u32> groups;
    std::map<std::pair<std::string, u64>, u32> tracks;
    u64 spans = 0, bad = 0, failed = 0;
    u32 nth = 0;
    std::string first;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (trim(line).empty()) continue;
        if ((spans + bad) % 1024 == 1023 && stop.stop_requested()) return *why = "Stopped", false;
        FsLine f;
        if (!fs_usage_line(line, &f)) {
            ++bad;
            continue;
        }
        auto g = groups.find(f.process);
        if (g == groups.end()) g = groups.emplace(f.process, out->track(f.process, -1, TraceKind::kGroup, nth++)).first;
        auto t = tracks.find({f.process, f.thread});
        if (t == tracks.end()) t = tracks.emplace(std::pair{f.process, f.thread}, out->track("thread " + std::to_string(f.thread), static_cast<i32>(g->second), TraceKind::kThread, nth++)).first;
        const i64 end = sys_time_of_day(f.end, clock);
        if (!f.err.empty()) ++failed;
        out->span(t->second, static_cast<u64>(end - f.length), static_cast<u64>(end), f.err.empty() ? f.call : f.call + " " + f.err, 0, clip(f.detail));
        if (first.empty()) first = f.process;
        ++spans;
    }
    if (!spans) return *why = "no calls in fs_usage's lines (record with fs_usage -w)", false;
    if (!out->finish(stop)) return *why = "Stopped", false;
    about->kind = "fs_usage";
    about->program = first;
    about->spans = spans;
    about->skipped = bad;
    about->wall_clock = true;
    if (failed) about->kind += ", " + std::to_string(failed) + " failed calls";
    return true;
}

std::string strace_command(const std::string& file, const std::string& command) {
    return "strace -f -ttt -T -yy -s 96 -o " + sh_word(file) + " -- sh -c " + sh_quote(command);
}

std::string strace_attach_command(const std::string& file, i64 pid, bool sudo) {
    return std::string(sudo ? "sudo " : "") + "strace -f -ttt -T -yy -s 96 -o " + sh_word(file) + " -p " + std::to_string(pid);
}

namespace {
constexpr std::string_view kFsModes = "-w -f filesys -f network -f exec";
}

std::string fs_usage_command(const std::string& file, const std::string& command) {
    // (sudo asked first, in front: fs_usage then runs as root behind the
    // command, without asking, until a moment after it ends. It is stopped
    // by its own number, the child of the sudo that runs it: that sudo
    // passes on no signal from a process of its command's group, as a
    // second sudo's kill is here, a Mac's sudo 1.9 showed.)
    const std::string f = sh_word(file);
    // (Stopped however the shell ends, Ctrl+C included, which ends the
    // command and this shell but not what it left in the background.)
    return "sudo -v && (sudo -n fs_usage " + std::string(kFsModes) + " " + sh_word(fs_usage_name(command)) + " > " + f + " 2>&1 & p=$!; "
           "trap 'trap \"\" INT TERM HUP; sudo -n pkill -INT -P $p; wait $p' EXIT; trap 'exit 130' INT; trap 'exit 143' TERM; trap 'exit 129' HUP; "
           "sleep 1; sh -c " + sh_quote(command) + "; s=$?; sleep 0.5; exit $s)";
}

std::string fs_usage_attach_command(const std::string& file, i64 pid) {
    return "sudo fs_usage " + std::string(kFsModes) + " " + std::to_string(pid) + " > " + sh_word(file);
}

namespace {

// A program that runs the one after its options, and those of its options
// that take the word after them. (`words`: how many words of its own come
// before the program, timeout's 10s.)
struct Runner {
    std::string_view name, valued;
    int words = 0;
};
constexpr Runner kRunners[] = {
    {"env", " -u --unset -C --chdir "},
    {"nice", " -n --adjustment "},
    {"nohup", ""},
    {"time", " -f -o --format --output "},
    {"caffeinate", " -t -w "},
    {"arch", " -arch -e -d "},
    {"exec", " -a "},
    {"command", ""},
    {"builtin", ""},
    {"sudo", " -u -g -h -p -C -T -U -D -R -r -t --user --group --host --prompt --chdir "},
    {"doas", " -u -C "},
    {"timeout", " -s -k --signal --kill-after ", 1},
    {"gtimeout", " -s -k --signal --kill-after ", 1},
    {"stdbuf", " -i -o -e "},
    {"setsid", ""},
    // (sh's own words before a command)
    {"if", ""}, {"then", ""}, {"elif", ""}, {"else", ""}, {"while", ""}, {"until", ""}, {"do", ""}, {"!", ""}, {"{", ""},
};
// What sh does itself: no program is started.
constexpr std::string_view kShellsOwn[] = {"cd", "pushd", "popd", "export", "unset", "set", "ulimit", "umask", "alias", "source", ".", ":", "true", "false", "test", "[", "[[", "echo", "printf", "wait", "trap", "for", "case", "function", "fi", "done", "esac", "}"};

// NAME=value, whatever is in the value.
bool is_setting(std::string_view w) {
    const size_t eq = w.find('=');
    if (eq == std::string_view::npos || eq == 0 || (w[0] >= '0' && w[0] <= '9')) return false;
    return std::ranges::all_of(w.substr(0, eq), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

// The program one simple command starts ("" if sh does it itself).
std::string program_of(const std::vector<std::string>& words) {
    const Runner* by = nullptr;
    int own = 0;
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        if (w.empty() || is_setting(w)) continue;
        if (w.starts_with('-') && w.size() > 1) {
            if (by && by->valued.find(" " + w + " ") != std::string_view::npos) ++i;
            continue;
        }
        if (own > 0) {
            --own;
            continue;
        }
        if (const size_t to = w.find_first_not_of("0123456789&"); to != std::string::npos && (w[to] == '<' || w[to] == '>')) {  // (">log ./app", "2> log ./app")
            i += w.find_first_not_of("<>", to) == std::string::npos;
            continue;
        }
        const std::string base = base_name(w);
        if (const auto* r = std::ranges::find(kRunners, std::string_view(base), &Runner::name); r != std::end(kRunners)) {
            by = r, own = r->words;
            continue;
        }
        if (std::ranges::find(kShellsOwn, std::string_view(w)) != std::end(kShellsOwn)) return {};
        return base;
    }
    return {};
}

}  // namespace

std::string fs_usage_name(std::string_view command) {
    // (Its commands one by one, as sh parts them at ; & | and parentheses
    // outside quotes: "cd build && ./app" is ./app's.)
    std::string one;
    char quote = 0;
    int inside = 0;  // (in a $(...): a word's, left out of it)
    for (size_t i = 0; i <= command.size(); ++i) {
        const char c = i < command.size() ? command[i] : ';', before = i ? command[i - 1] : ' ';
        if (i < command.size()) {
            bool ends = false;
            if (!inside) one += c;
            if (c == '\\' && quote != '\'') {
                if (++i < command.size() && !inside) one += command[i];
            } else if (quote) {
                if (c == quote) quote = 0;
            } else if (c == '\'' || c == '"' || c == '`') {
                quote = c;
            } else if (c == '(' && (inside || before == '$')) {
                ++inside;
            } else if (inside) {
                if (c == ')' && --inside == 0) one += c;
            } else if (c == '&') {  // (2>&1 and &>log are one command's)
                ends = before != '>' && before != '<' && (i + 1 >= command.size() || command[i + 1] != '>');
            } else {
                ends = std::string_view(";|()\n").find(c) != std::string_view::npos;
            }
            if (!ends) continue;
            one.pop_back();
        }
        if (std::string name = program_of(sh_split(one)); !name.empty()) return name;
        one.clear();
    }
    return {};
}

namespace {

// A name for a plot: bpftrace's @ left off ("@" alone: "map").
std::string bpf_name(std::string_view n) {
    if (n.starts_with('@')) n.remove_prefix(1);
    return n.empty() ? std::string("map") : std::string(n);
}

bool bpf_number(json::Value v, double* out) {
    if (v.is_number()) return *out = v.number(), true;
    if (v.is_string()) {  // (an integer too big for a double is written as a string)
        const std::string s(v.str());
        char* end = nullptr;
        *out = std::strtod(s.c_str(), &end);
        return !s.empty() && end && *end == '\0';
    }
    return false;
}

}  // namespace

bool bpftrace_line(std::string_view line, BpfLine* out) {
    *out = BpfLine{};
    line = trim(line);
    if (!line.starts_with('{')) return false;
    json::Doc doc;
    if (!doc.parse(std::string(line))) return false;
    const json::Value root = doc.root();
    const std::string_view type = root["type"].str();
    if (type.empty()) return false;
    const json::Value data = root["data"];
    if (type == "printf") {
        const std::string_view s = data.str();
        for (size_t at = 0; at < s.size();) {
            size_t nl = s.find('\n', at);
            if (nl == std::string_view::npos) nl = s.size();
            if (nl > at) out->text.emplace_back(s.substr(at, nl - at));
            at = nl + 1;
        }
    } else if (type == "map" || type == "stats") {
        for (const json::Value m : data) {
            const std::string name = bpf_name(m.key());
            double v = 0;
            if (bpf_number(m, &v)) {
                out->values.emplace_back(name, v);
            } else if (m.is_object()) {
                for (const json::Value k : m)
                    if (bpf_number(k, &v)) out->values.emplace_back(name + "_" + std::string(k.key()), v);
            }
        }
    } else if (type == "value") {
        if (double v = 0; bpf_number(data, &v)) out->values.emplace_back("value", v);
    } else if (type == "hist" || type == "lhist" || type == "tseries") {
        out->said = "A histogram is not plotted: print a count, a sum or an average instead (@x = avg(...); interval:s:1 { print(@x); clear(@x); })";
    } else if (type == "attached_probes") {
        const i64 n = data["probes"].integer();
        out->said = "Attached " + std::to_string(n) + (n == 1 ? " probe" : " probes");
    } else if (type == "lost_events") {
        out->said = "bpftrace lost " + std::to_string(data["events"].integer()) + " events";
    } else if (type == "errorf" || type == "runtime_error" || type == "helper_error" || type == "warnf") {
        out->said = std::string(root["msg"].str());
        out->error = type != "warnf";
    }
    return true;
}

std::string bpftrace_command(const std::string& file, const std::string& program, bool is_file) {
    return "sudo bpftrace -f json -o " + sh_word(file) + (is_file ? " " + sh_word(program) : " -e " + sh_quote(program));
}

}  // namespace blit
