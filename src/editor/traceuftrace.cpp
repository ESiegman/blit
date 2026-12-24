// A uftrace recording into a TraceIndex (tracecpu.hpp). Its folder has:
// - info: a header of 40 bytes ("Ftrace!", the version, the byte order, the
//   size of an address, which features) and lines of what ran and where;
// - task.txt: a line for each session (a program started: its id), task
//   (a thread), fork and library loaded later (dlopen);
// - sid-ID.map: a session's /proc/PID/maps; NAME.sym: a module's symbols,
//   by their distance from where it is loaded; NAME.dbg, where it was
//   recorded with --srcline or -a: functions' lines, and how their
//   arguments were kept;
// - TID.dat: a thread's records, 16 bytes each: the time (ns), then the
//   type (2 bits: entry, exit, lost, event), whether data follows, 5 (3
//   bits), the depth (10 bits) and the address (48 bits);
// - perf-cpuN.dat: the kernel's perf records of when each thread was
//   switched out and in, and what it is called.
// What follows a record (arguments, a result) has no length of its own: it
// is as long as the function's description says, which is checked against
// the record after it, and where that does not fit, the next record is
// looked for. Checked on uftrace 0.19's recordings.
#include <fnmatch.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>

#include "addrsrc.hpp"
#include "match.hpp"
#include "tracecpu.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kRecord = 16;
constexpr u64 kNever = ~0ull;

// Calls fn(line) for each line of a text.
void each_line(std::string_view text, auto&& fn) {
    while (!text.empty()) {
        const size_t n = text.find('\n');
        fn(text.substr(0, n));
        if (n == std::string_view::npos) break;
        text.remove_prefix(n + 1);
    }
}

u64 number(std::string_view s, int base = 10) {
    u64 v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v, base);
    return v;
}

// What follows `key` in a line, to the next blank ("": it is not there).
std::string_view field(std::string_view line, std::string_view key) {
    const size_t at = line.find(key);
    if (at == std::string_view::npos) return {};
    line.remove_prefix(at + key.size());
    return line.substr(0, line.find(' '));
}

std::string_view quoted(std::string_view line, std::string_view key) {
    const size_t at = line.find(key), end = line.rfind('"');
    if (at == std::string_view::npos || end == std::string_view::npos || end < at + key.size()) return {};
    return line.substr(at + key.size(), end - at - key.size());
}

u64 time_of(std::string_view line) {  // timestamp=SECONDS.NANOSECONDS
    const std::string_view t = field(line, "timestamp=");
    const size_t dot = t.find('.');
    return number(t.substr(0, dot)) * 1'000'000'000 + (dot == std::string_view::npos ? 0 : number(t.substr(dot + 1)));
}

std::string_view leaf_of(std::string_view path) { return path.substr(path.find_last_of('/') + 1); }

template <class T>
T load(std::string_view b, size_t at) {
    T v{};
    if (at + sizeof v <= b.size()) std::memcpy(&v, b.data() + at, sizeof v);
    return v;
}

// A function's name as uftrace says it: without its arguments and its
// templates' ("std::vector::push_back").
std::string plain_name(std::string_view shown) {
    std::string out;
    int deep = 0;
    for (const char c : shown) {
        if (c == '(' && !deep) break;
        if (c == '<') ++deep;
        else if (c == '>' && deep) --deep;
        else if (!deep) out += c;
    }
    return out.substr(out.rfind(' ') + 1);
}

// How one argument, or a result, was kept.
struct ArgSpec {
    char how = 'd';  // d i u x o s c f S p e t, as uftrace's words have them
    u32 size = 8;
    bool result = false;
};

// "@arg1/s,arg2/i32,fparg1,retval/p%rax"
std::vector<ArgSpec> arg_specs(std::string_view text, u32 word) {
    std::vector<ArgSpec> out;
    if (text.starts_with('@')) text.remove_prefix(1);
    while (!text.empty()) {
        const size_t comma = text.find(',');
        std::string_view one = text.substr(0, comma);
        text = comma == std::string_view::npos ? std::string_view() : text.substr(comma + 1);
        ArgSpec a;
        a.size = word;
        if (one.starts_with("retval")) a.result = true;
        else if (one.starts_with("fparg")) a.how = 'f', a.size = 8;
        else if (!one.starts_with("arg")) continue;  // (another of a trigger's words)
        const size_t slash = one.find('/');
        if (slash != std::string_view::npos && slash + 1 < one.size()) {
            std::string_view f = one.substr(slash + 1);
            if (f[0] >= '0' && f[0] <= '9') {
                a.size = static_cast<u32>(number(f)) / 8;
            } else {
                a.how = f[0];
                f.remove_prefix(1);
                if (a.how == 'c') a.size = 1;
                if (a.how == 'f') a.size = 8;
                if (a.how == 't') a.size = static_cast<u32>(number(f));
                else if (!f.empty() && f[0] >= '0' && f[0] <= '9') a.size = static_cast<u32>(number(f)) / 8;
            }
        }
        out.push_back(a);
    }
    return out;
}

// One value of them read from `b` at *at, as words; none: it is cut short.
std::optional<std::string> arg_value(const ArgSpec& a, std::string_view b, size_t* at) {
    const auto up = [](size_t n) { return (n + 3) & ~size_t{3}; };
    if (!a.size) return a.how == 't' ? "{}" : "";
    if (a.how == 's' || a.how == 'S') {
        const u32 n = load<u16>(b, *at);
        if (*at + 2 + n > b.size()) return std::nullopt;
        std::string_view s = b.substr(*at + 2, n);
        *at = up(*at + 2 + n);
        if (s == "\xff\xff\xff\xff") return "NULL";
        s = s.substr(0, s.find('\0'));
        std::string out = "\"";
        // (A pointer to what is no string yet is read as one too: bytes that are no text are dots.)
        size_t i = 0;
        for (Decoded d; i < s.size() && i < 80; i += d.len) {
            d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
            if (d.cp == '\n' || d.cp == '\t') out += d.cp == '\n' ? "\\n" : "\\t";
            else if (d.cp < 0x20 || d.cp == 0x7f || (d.cp == 0xFFFD && d.len == 1)) out += '.';
            else out += s.substr(i, d.len);
        }
        return out + (i < s.size() ? "\xE2\x80\xA6\"" : "\"");
    }
    if (*at + a.size > b.size()) return std::nullopt;
    const std::string_view v = b.substr(*at, a.size);
    *at = up(*at + a.size);
    char text[64];
    if (a.how == 't') return "{\xE2\x80\xA6}";
    if (a.how == 'f') {
        if (a.size != 4 && a.size != 8) return "?";
        std::snprintf(text, sizeof text, "%g", a.size == 4 ? static_cast<double>(load<float>(v, 0)) : load<double>(v, 0));
        return text;
    }
    u64 n = 0;
    std::memcpy(&n, v.data(), std::min<size_t>(v.size(), 8));
    const u32 spare = a.size < 8 ? 64 - a.size * 8 : 0;
    const i64 with_sign = static_cast<i64>(n << spare) >> spare;
    switch (a.how) {
        case 'c':
            if (n >= 0x20 && n < 0x7f) return std::string("'") + static_cast<char>(n) + "'";
            std::snprintf(text, sizeof text, "'\\x%02llx'", static_cast<unsigned long long>(n));
            return text;
        case 'u': return std::to_string(n);
        case 'i': return std::to_string(with_sign);
        case 'o': std::snprintf(text, sizeof text, "0%llo", static_cast<unsigned long long>(n)); return text;
        case 'x':
        case 'p': break;
        default:  // (as uftrace has it: a large one is more likely an address)
            if (with_sign >= -100'000 && with_sign <= 100'000) return std::to_string(with_sign);
    }
    if (!n) return "0";
    std::snprintf(text, sizeof text, "0x%llx", static_cast<unsigned long long>(n));
    return text;
}

struct Symbol {
    u64 addr = 0, size = 0;
    bool plt = false;  // a call out to another module's
    std::string_view name;
};

struct DebugLine {
    std::string_view file, args, results;
    u64 line = 0;
};

struct Module {
    std::string path, id;
    std::vector<Symbol> symbols;  // by address
    std::map<u64, DebugLine> debug;
    std::unordered_map<std::string_view, const Symbol*> by_name;  // (its own functions, made when one is asked for)
    const Symbol* at(u64 rel) const {
        auto it = std::ranges::partition_point(symbols, [&](const Symbol& s) { return s.addr <= rel; });
        while (it != symbols.begin()) {
            --it;
            if (rel - it->addr < std::max<u64>(1, it->size)) return &*it;
            if (it->size) break;
        }
        return nullptr;
    }
    const Symbol* named(std::string_view name) {
        if (by_name.empty())
            for (const Symbol& s : symbols)
                if (!s.plt) by_name.try_emplace(s.name, &s);
        const auto it = by_name.find(name);
        return it == by_name.end() ? nullptr : it->second;
    }
};

struct Function {
    u32 name = 0, cat = 0, place = 0;
    std::vector<std::vector<ArgSpec>> specs;  // what may say how its arguments were kept, the likeliest first
};

struct Session {
    std::string program;
    u64 start = 0;
    u64 pid = 0;
    struct Loaded {
        u64 base = 0;
        Module* module = nullptr;
    };
    std::vector<Loaded> loaded;  // by base
    std::unordered_map<u64, u32> functions;  // by address: which of Reader's
};

struct Task {
    u64 tid = 0, pid = 0, start = 0;
};

class Uftrace {
public:
    Uftrace(const UftraceFiles& files, FunctionSources* sources, const TraceReading& reading, TraceIndex* out, TraceAbout* about) : files_(files), sources_(sources), reading_(reading), out_(*out), about_(*about) {}

    bool read(std::string* why) {
        const std::string_view info = files_.bytes("info");
        if (!looks_like_uftrace(info) || info.size() < 40) return *why = "not a uftrace recording (it has no info file of uftrace's)", false;
        const u32 version = load<u32>(info, 8);
        if (version < 3 || version > 4) return *why = "a uftrace recording of version " + std::to_string(version) + ", which blit doesn't read (3 and 4)", false;
        if (static_cast<u8>(info[14]) != 1) return *why = "a uftrace recording from a big-endian machine, which blit doesn't read", false;
        word_ = info[15] == 1 ? 4 : 8;
        relative_ = load<u64>(info, 16) & (1u << 5);  // (SYM_REL_ADDR)
        read_info(info.substr(std::min<size_t>(info.size(), std::max<u32>(40, load<u16>(info, 12)))));
        index_modules();
        read_tasks();
        read_switches();
        about_.kind = "uftrace";
        about_.no_source = "its program or library isn't here with debug information (-g), and it was recorded without --srcline";
        u64 total = 0;
        for (const Task& t : tasks_) total += files_.bytes(std::to_string(t.tid) + ".dat").size();
        if (!total) return *why = "no calls recorded in it", false;
        out_.reserve(total / (2 * kRecord) + 64);
        std::map<u64, u32> processes;
        u64 done = 0;
        u32 order = 0;
        for (const Task& t : tasks_) {
            const std::string_view b = files_.bytes(std::to_string(t.tid) + ".dat");
            if (b.empty()) continue;
            auto p = processes.find(t.pid);
            if (p == processes.end()) {
                const Session* s = session_of(t, kNever);
                const std::string name = s ? std::string(leaf_of(s->program)) : std::string("Process");
                p = processes.emplace(t.pid, out_.track(name + " " + std::to_string(t.pid), -1, TraceKind::kGroup, static_cast<u32>(processes.size()))).first;
            }
            const auto called = called_.find(t.tid);
            const std::string name = t.tid == t.pid ? "Main thread" : called != called_.end() && called->second != called_[t.pid] ? called->second : "Thread";
            if (!read_task(t, out_.track(name + " " + std::to_string(t.tid), static_cast<i32>(p->second), TraceKind::kThread, order++), b, done, total)) return false;
            done += b.size();
        }
        about_.spans = spans_;
        if (!spans_) return *why = "no calls recorded in it", false;
        if (std::ranges::any_of(files_.names, [](const std::string& n) { return n.starts_with("kernel-cpu"); })) about_.said = "the kernel's functions (-k) not shown";
        if (lost_) about_.said += (about_.said.empty() ? "" : " \xC2\xB7 ") + std::to_string(lost_) + (lost_ == 1 ? " record lost" : " records lost") + " as it was recorded (uftrace record -b makes room for more)";
        reading_.at(1);
        out_.finish();
        return true;
    }

private:
    void read_info(std::string_view text) {
        each_line(text, [&](std::string_view l) {
            const auto is = [&](std::string_view key) {
                if (!l.starts_with(key)) return false;
                l.remove_prefix(key.size());
                return true;
            };
            if (is("exename:")) about_.program = l;
            else if (is("osinfo:hostname=")) about_.host = l;
            else if (is("pattern_type:")) glob_ = l == "glob";
            else if (is("argspec:lines=")) return;
            else if (is("argspec:") || is("retspec:")) by_pattern(l);
            else if (is("argauto:") || is("retauto:")) by_name(l);
        });
    }

    // "name@arg1,arg2;name@retval": what was asked for (a name, or a pattern),
    // and what uftrace knows of the C library's.
    void each_spec(std::string_view l, auto&& fn) {
        while (!l.empty()) {
            const size_t semi = l.find(';');
            const std::string_view one = l.substr(0, semi);
            if (const size_t at = one.find('@'); at != std::string_view::npos) fn(one.substr(0, at), arg_specs(one.substr(at), word_));
            l = semi == std::string_view::npos ? std::string_view() : l.substr(semi + 1);
        }
    }
    void by_pattern(std::string_view l) {
        each_spec(l, [&](std::string_view name, std::vector<ArgSpec> s) { asked_.emplace_back(std::string(name), std::move(s)); });
    }
    void by_name(std::string_view l) {
        each_spec(l, [&](std::string_view name, const std::vector<ArgSpec>& s) {
            auto& had = known_[std::string(name)];
            had.insert(had.end(), s.begin(), s.end());
        });
    }

    // Every .sym file by the path of the module it is of (its header has it;
    // an old recording's only its name), its .dbg beside it.
    void index_modules() {
        for (const std::string& n : files_.names) {
            if (!n.ends_with(".sym")) continue;
            std::string path = n.substr(0, n.size() - 4), id;
            each_line(files_.bytes(n).substr(0, 8192), [&](std::string_view l) {
                if (l.starts_with("# path name: ")) path = l.substr(13);
                else if (l.starts_with("# build-id: ")) id = l.substr(12);
            });
            symbol_files_[path].emplace_back(id, n);
        }
    }

    Module* module_of(const std::string& path, const std::string& id) {
        std::unique_ptr<Module>& m = modules_[path + "\n" + id];
        if (m) return m.get();
        m = std::make_unique<Module>();
        m->path = path, m->id = id;
        auto it = symbol_files_.find(path);
        if (it == symbol_files_.end()) it = symbol_files_.find(std::string(leaf_of(path)));
        if (it == symbol_files_.end()) return m.get();
        const std::string* file = &it->second.front().second;
        for (const auto& [its, name] : it->second)
            if (!id.empty() && its == id) file = &name;
        each_line(files_.bytes(*file), [&](std::string_view l) {  // ADDRESS [SIZE] TYPE NAME
            if (l.empty() || l[0] == '#') return;
            Symbol s;
            const size_t a = l.find(' ');
            if (a == std::string_view::npos) return;
            s.addr = number(l.substr(0, a), 16);
            l.remove_prefix(a + 1);
            if (const size_t b = l.find(' '); b != std::string_view::npos && b > 1) s.size = number(l.substr(0, b), 16), l.remove_prefix(b + 1);
            if (l.size() < 3 || l[1] != ' ' || std::string_view("dDrRbB?").find(l[0]) != std::string_view::npos) return;
            s.plt = l[0] == 'P';
            s.name = l.substr(2);
            m->symbols.push_back(s);
        });
        std::ranges::stable_sort(m->symbols, {}, &Symbol::addr);
        for (size_t i = 0; i + 1 < m->symbols.size(); ++i)  // (an old recording's have no sizes)
            if (!m->symbols[i].size) m->symbols[i].size = m->symbols[i + 1].addr - m->symbols[i].addr;
        u64 at = 0;
        each_line(files_.bytes(file->substr(0, file->size() - 4) + ".dbg"), [&](std::string_view l) {
            if (l.size() < 4 || l[1] != ':') return;
            const std::string_view rest = l.substr(3);
            if (l[0] == 'F') at = number(rest.substr(0, rest.find(' ')), 16);
            else if (l[0] == 'A') m->debug[at].args = rest;
            else if (l[0] == 'R') m->debug[at].results = rest;
            else if (l[0] == 'L') m->debug[at].line = number(rest.substr(0, rest.find(' '))), m->debug[at].file = rest.substr(std::min(rest.size(), rest.find(' ') + 1));
        });
        return m.get();
    }

    void read_tasks() {
        std::map<std::string, size_t> by_id;
        each_line(files_.bytes("task.txt"), [&](std::string_view l) {
            const u64 t = time_of(l);
            if (l.starts_with("SESS")) {
                Session s;
                s.start = t, s.pid = number(field(l, " pid=")), s.program = quoted(l, "exename=\"");
                const std::string id(field(l, "sid="));
                each_line(files_.bytes("sid-" + id + ".map"), [&](std::string_view m) {  // START-END PERMS OFFSET DEVICE INODE PATH [build-id:ID]
                    const size_t slash = m.find('/');
                    if (slash == std::string_view::npos) return;
                    std::string_view path = m.substr(slash), build;
                    if (const size_t b = path.find(" build-id:"); b != std::string_view::npos) build = path.substr(b + 10), path = path.substr(0, b);
                    if (!s.loaded.empty() && s.loaded.back().module->path == path) return;  // (more of the one before)
                    s.loaded.push_back({number(m.substr(0, m.find('-')), 16), module_of(std::string(path), std::string(build))});
                });
                std::ranges::stable_sort(s.loaded, {}, &Session::Loaded::base);
                by_id[id] = sessions_.size();
                sessions_.push_back(std::move(s));
            } else if (l.starts_with("DLOP")) {
                const auto at = by_id.find(std::string(field(l, "sid=")));
                if (at == by_id.end()) return;
                auto& loaded = sessions_[at->second].loaded;
                loaded.push_back({number(field(l, "base="), 16), module_of(std::string(quoted(l, "libname=\"")), {})});
                std::ranges::stable_sort(loaded, {}, &Session::Loaded::base);
            } else if (l.starts_with("TASK") || l.starts_with("FORK")) {
                Task k;
                k.start = t, k.pid = number(field(l, " pid=")), k.tid = l.starts_with("FORK") ? k.pid : number(field(l, "tid="));
                if (l.starts_with("FORK")) parents_[k.pid] = number(field(l, "ppid="));
                if (std::ranges::find(tasks_, k.tid, &Task::tid) == tasks_.end()) tasks_.push_back(k);
            }
        });
        for (const std::string& n : files_.names)  // (a thread task.txt has no word of)
            if (n.ends_with(".dat") && n[0] >= '0' && n[0] <= '9')
                if (const u64 tid = number(n); std::ranges::find(tasks_, tid, &Task::tid) == tasks_.end()) tasks_.push_back({tid, tid, 0});
    }

    // The program a task was at a time: the last its process started, else
    // its parent's (a fork's child goes on in it).
    Session* session_of(const Task& t, u64 when) {
        u64 pid = t.pid;
        for (int up = 0; up < 64; ++up) {
            Session* found = nullptr;
            for (Session& s : sessions_)
                if (s.pid == pid && (s.start <= when || !found)) found = &s;
            if (found) return found;
            const auto p = parents_.find(pid);
            if (p == parents_.end()) break;
            pid = p->second;
        }
        return sessions_.empty() ? nullptr : &sessions_.front();
    }

    // When each thread was not running, and what each is called.
    void read_switches() {
        for (const std::string& n : files_.names) {
            if (!n.starts_with("perf-cpu")) continue;
            const std::string_view b = files_.bytes(n);
            for (size_t at = 0; at + 8 <= b.size();) {
                const u32 type = load<u32>(b, at);
                const u16 misc = load<u16>(b, at + 4), size = load<u16>(b, at + 6);
                if (size < 8 || at + size > b.size()) break;
                if (type == 14 && size >= 24) switches_[load<u32>(b, at + 12)].push_back({load<u64>(b, at + 16), (misc & 0x2000) != 0});  // (PERF_RECORD_SWITCH: a pid, a tid, the time)
                if (type == 3 && size > 32) {  // (PERF_RECORD_COMM: a pid, a tid, the name, then as above)
                    const std::string_view name = b.substr(at + 16, size - 32u);
                    called_[load<u32>(b, at + 12)] = name.substr(0, name.find('\0'));
                }
                at += size;
            }
        }
        for (auto& [tid, list] : switches_) std::ranges::stable_sort(list, {}, &Switch::t);
    }

    u32 function_of(Session& s, u64 addr) {
        const auto [it, fresh] = s.functions.try_emplace(addr, 0);
        if (!fresh) return it->second;
        Function f;
        const auto in = std::ranges::partition_point(s.loaded, [&](const Session::Loaded& l) { return l.base <= addr; });
        Module* m = in == s.loaded.begin() ? nullptr : std::prev(in)->module;
        const u64 rel = !m ? addr : relative_ ? addr - std::prev(in)->base : addr;
        const Symbol* y = m ? m->at(rel) : nullptr;
        if (!y) {
            char text[32];
            std::snprintf(text, sizeof text, "0x%llx", static_cast<unsigned long long>(addr));
            f.name = out_.name(text);
            if (m) f.cat = out_.name(leaf_of(m->path));
        } else {
            const std::string shown = demangled(y->name);
            f.name = out_.name(shown);
            const auto debug = m->debug.find(y->addr);
            if (debug != m->debug.end()) {
                std::vector<ArgSpec> own = arg_specs(debug->second.args, word_), result = arg_specs(debug->second.results, word_);
                own.insert(own.end(), result.begin(), result.end());
                if (!own.empty()) f.specs.push_back(std::move(own));
            }
            const std::string plain = plain_name(shown);
            std::vector<ArgSpec> asked;
            for (const auto& [name, specs] : asked_)
                if (matches(name, y->name) || matches(name, plain)) asked.insert(asked.end(), specs.begin(), specs.end());
            if (!asked.empty()) f.specs.push_back(std::move(asked));
            if (const auto k = known_.find(std::string(y->name)); k != known_.end()) f.specs.push_back(k->second);
            // (A call out, through the linkage table: the module that has the function.)
            if (y->plt)
                for (const Session::Loaded& l : s.loaded)
                    if (const Symbol* there = l.module == m ? nullptr : l.module->named(y->name)) {
                        m = l.module, y = there;
                        break;
                    }
            f.cat = out_.name(leaf_of(m->path));
            f.place = out_.name(place_of(*m, *y));
        }
        functions_.push_back(std::move(f));
        return it->second = static_cast<u32>(functions_.size() - 1);
    }

    std::string place_of(const Module& m, const Symbol& y) {
        if (y.plt) return {};
        if (sources_)
            if (std::string p = sources_->at(m.path, m.id, y.addr, std::string(y.name)); !p.empty()) return p;
        const auto d = m.debug.find(y.addr);
        if (d == m.debug.end() || d->second.file.empty()) return {};
        const std::string file(d->second.file);
        return (sources_ && !file.starts_with('/') ? sources_->whole(file) : file) + ":" + std::to_string(std::max<u64>(1, d->second.line));
    }

    bool matches(const std::string& pattern, std::string_view name) {
        if (pattern == name) return true;
        if (pattern.find_first_of(".?*+-^$|()[]{}") == std::string::npos) return false;
        if (glob_) return ::fnmatch(pattern.c_str(), std::string(name).c_str(), 0) == 0;
        const auto it = patterns_.try_emplace(pattern, pattern).first;
        return it->second.search(name);
    }

    // A record at `at` of a thread's file, or its end: one that could follow
    // one of time t (0: any).
    static bool follows(std::string_view b, size_t at, u64 t) {
        if (at >= b.size()) return at == b.size();
        if (b.size() - at < kRecord) return false;
        const u64 next = load<u64>(b, at), rest = load<u64>(b, at + 8);
        return ((rest >> 3) & 7) == 5 && next >= t && (!t || next - t < 86'400'000'000'000) && (rest >> 16);
    }

    // What follows a call's record or a return's, as words, *at moved past it.
    std::string values(const Function& f, bool result, std::string_view b, size_t* at, u64 t) {
        for (const std::vector<ArgSpec>& specs : f.specs) {
            const std::string_view rest = b.substr(*at);
            size_t used = 0;
            std::string text;
            bool all = true, any = false;
            for (const ArgSpec& a : specs) {
                if (a.result != result) continue;
                const std::optional<std::string> v = arg_value(a, rest, &used);
                if (!v) {
                    all = false;
                    break;
                }
                text += (any ? ", " : "") + *v;
                any = true;
            }
            if (!all || !any || !follows(b, *at + ((used + 7) & ~size_t{7}), t)) continue;
            *at += (used + 7) & ~size_t{7};
            return result ? "= " + text : "(" + text + ")";
        }
        do *at += 8;
        while (*at < b.size() && !follows(b, *at, t));
        return {};
    }

    std::string event_name(u64 id) {
        static const std::map<u64, const char*> kKnown{{100001, "read:proc/statm"}, {100002, "read:page-fault"}, {100003, "diff:proc/statm"}, {100004, "diff:page-fault"}, {100005, "read:pmu-cycle"}, {100006, "diff:pmu-cycle"},
                                                       {100007, "read:pmu-cache"}, {100008, "diff:pmu-cache"}, {100009, "read:pmu-branch"}, {100010, "diff:pmu-branch"}, {100011, "watch:cpu"}, {100012, "watch:var"}};
        if (const auto k = known_events_.find(id); k != known_events_.end()) return k->second;
        std::string name = "event " + std::to_string(id);
        if (const auto k = kKnown.find(id); k != kKnown.end()) name = k->second;
        each_line(files_.bytes("events.txt"), [&](std::string_view l) {  // EVENT: ID PROVIDER:NAME
            if (l.starts_with("EVENT: ") && number(l.substr(7)) == id && l.find(' ', 7) != std::string_view::npos) name = l.substr(l.find(' ', 7) + 1);
        });
        return known_events_[id] = name;
    }

    struct Open {
        u32 depth = 0, span = 0;
        bool before = false;  // (it had begun when the recording did: named when it ends)
    };
    struct Switch {
        u64 t = 0;
        bool out = false;
    };

    bool read_task(const Task& task, u32 track, std::string_view b, u64 done, u64 total) {
        std::vector<Open> open;
        const u32 idle = out_.name("not running (switched out)"), early = out_.name("(called before the recording)"), unknown = out_.name("(called while records were lost)");
        const std::vector<Switch>& away = switches_[task.tid];
        size_t next_away = 0;
        bool fresh = true, lost = false;  // (the first record, or the first after some were lost: what it is inside of is not known)
        u64 last = 0, step = 0;
        Session* session = nullptr;
        u64 session_until = 0;
        const auto close = [&](u64 t) { out_.end(open.back().span, t), open.pop_back(); };
        const auto cut_off = [&](const char* why, u64 t) {
            const std::string& had = out_.detail_of(out_.span_detail(open.back().span));
            out_.set_detail(open.back().span, out_.detail(had + (had.empty() ? "" : " \xC2\xB7 ") + why));
            close(t);
        };
        for (size_t at = 0; at + kRecord <= b.size();) {
            if ((++step & 0xfffff) == 0) {
                if (reading_.stop.stop_requested()) return false;
                reading_.at(static_cast<double>(done + at) / static_cast<double>(total) * 0.9);
            }
            const u64 t = load<u64>(b, at), rest = load<u64>(b, at + 8);
            const u32 type = rest & 3, depth = static_cast<u32>((rest >> 6) & 0x3ff);
            const bool more = rest & 4;
            const u64 addr = rest >> 16;
            if (((rest >> 3) & 7) != 5) {  // (not a record: the next one)
                ++about_.skipped;
                do at += 8;
                while (at < b.size() && !follows(b, at, last));
                continue;
            }
            at += kRecord;
            last = std::max(last, t);
            if (!session || t >= session_until) {
                session = session_of(task, t);
                session_until = kNever;
                for (const Session& s : sessions_)
                    if (s.start > t) session_until = std::min(session_until, s.start);
                if (!session) sessions_.emplace_back(), session = &sessions_.back();
            }
            for (; next_away < away.size() && away[next_away].t <= t; ++next_away) {
                if (!away[next_away].out || open.empty() || next_away + 1 >= away.size()) continue;
                const u32 s = out_.begin(track, away[next_away].t, idle);
                out_.end(s, std::min(away[next_away + 1].t, t));
            }
            if (type == 2) {  // (lost: how many)
                out_.instant(track, t, std::to_string(addr) + (addr == 1 ? " record lost" : " records lost"));
                while (!open.empty()) cut_off("records were lost while it ran", t);
                fresh = lost = true;
                lost_ += addr;
                continue;
            }
            if (type == 3) {
                if (addr != 100013) out_.instant(track, t, event_name(addr));  // (not each call's own place, which --callsite adds)
                if (more) {
                    const size_t end = at + ((2u + load<u16>(b, at) + 7u) & ~7u);
                    if (follows(b, end, t)) {
                        at = end;
                    } else {
                        do at += 8;
                        while (at < b.size() && !follows(b, at, t));
                    }
                }
                continue;
            }
            const u32 fn = function_of(*session, addr);
            if (fresh) {
                fresh = false;
                for (u32 d = 0; d < depth + (type == 1 ? 1 : 0); ++d) open.push_back({d, out_.begin(track, t, lost ? unknown : early), true}), ++spans_;
            }
            const Function& f = functions_[fn];
            if (type == 0) {
                while (!open.empty() && open.back().depth >= depth) close(t);  // (their returns were not recorded)
                open.push_back({depth, out_.begin(track, t, f.name, f.cat, f.place), false});
                ++spans_;
                if (more)
                    if (std::string text = values(f, false, b, &at, t); !text.empty()) out_.set_detail(open.back().span, out_.detail(std::move(text)));
                continue;
            }
            std::string result = more ? values(f, true, b, &at, t) : std::string();
            while (!open.empty() && open.back().depth > depth) close(t);
            if (open.empty() || open.back().depth != depth) {
                ++about_.skipped;  // (a return from nothing known)
                continue;
            }
            const u32 span = open.back().span;
            if (open.back().before) out_.set_name(span, f.name, f.cat, f.place);
            if (!result.empty()) {
                const std::string& had = out_.detail_of(out_.span_detail(span));
                out_.set_detail(span, out_.detail(had.empty() ? result : had + " " + result));
            }
            close(t);
        }
        if (!open.empty()) last = std::max(last, out_.spans()[open.back().span].t0 + 1);  // (one just begun: inside those it is in)
        while (!open.empty()) cut_off("did not return in the recording", last);  // (it ended inside them: exit(), or the recording did)
        return !reading_.stop.stop_requested();
    }

    const UftraceFiles& files_;
    FunctionSources* sources_;
    const TraceReading& reading_;
    TraceIndex& out_;
    TraceAbout& about_;
    u32 word_ = 8;
    bool relative_ = true, glob_ = false;
    std::vector<std::pair<std::string, std::vector<ArgSpec>>> asked_;
    std::unordered_map<std::string, std::vector<ArgSpec>> known_;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> symbol_files_;  // (a module's path: the build ids and files)
    std::map<std::string, std::unique_ptr<Module>> modules_;
    std::map<std::string, Regex> patterns_;
    std::vector<Session> sessions_;
    std::vector<Task> tasks_;
    std::map<u64, u64> parents_;
    std::map<u64, std::vector<Switch>> switches_;
    std::map<u64, std::string> called_, known_events_;
    std::vector<Function> functions_;
    u64 spans_ = 0, lost_ = 0;
};

}  // namespace

bool looks_like_uftrace(std::string_view info) { return info.starts_with(std::string_view("Ftrace!\0", 8)); }

bool read_uftrace(const UftraceFiles& files, FunctionSources* sources, const TraceReading& reading, TraceIndex* out, TraceAbout* about, std::string* why) { return Uftrace(files, sources, reading, out, about).read(why); }

}  // namespace blit
