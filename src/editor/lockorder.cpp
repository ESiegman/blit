#include "lockorder.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr LockFunction kFunctions[] = {
    {"pthread_mutex_lock", LockOp::kLock, 0},
    {"pthread_mutex_trylock", LockOp::kTry, 0},
    {"pthread_mutex_timedlock", LockOp::kTimed, 0},
    {"pthread_mutex_clocklock", LockOp::kTimed, 0},
    {"pthread_mutex_unlock", LockOp::kUnlock, 0},
    {"pthread_mutex_destroy", LockOp::kDestroy, 0},
    {"pthread_cond_wait", LockOp::kWait, 1},
    {"pthread_cond_timedwait", LockOp::kWait, 1},
    {"pthread_cond_clockwait", LockOp::kWait, 1},
    {"pthread_rwlock_rdlock", LockOp::kShared, 0},
    {"pthread_rwlock_tryrdlock", LockOp::kTryShared, 0},
    {"pthread_rwlock_wrlock", LockOp::kLock, 0},
    {"pthread_rwlock_trywrlock", LockOp::kTry, 0},
    {"pthread_rwlock_unlock", LockOp::kUnlock, 0},
    {"pthread_rwlock_destroy", LockOp::kDestroy, 0},
    {"pthread_spin_lock", LockOp::kLock, 0},
    {"pthread_spin_trylock", LockOp::kTry, 0},
    {"pthread_spin_unlock", LockOp::kUnlock, 0},
    {"os_unfair_lock_lock", LockOp::kLock, 0},
    {"os_unfair_lock_trylock", LockOp::kTry, 0},
    {"os_unfair_lock_unlock", LockOp::kUnlock, 0},
};

// gdb's names for where the first two arguments are, by how its name for the
// architecture starts (the longer first).
struct Arguments {
    const char *arch, *first, *second;
};
constexpr Arguments kArguments[] = {
    {"i386:x86-64", "$rdi", "$rsi"},
    {"i386", "*(unsigned int *)($esp + 4)", "*(unsigned int *)($esp + 8)"},
    {"aarch64", "$x0", "$x1"},
    {"arm", "$r0", "$r1"},
    {"riscv", "$a0", "$a1"},
    {"powerpc", "$r3", "$r4"},
    {"rs6000", "$r3", "$r4"},
    {"mips", "$a0", "$a1"},
    {"Loongarch", "$a0", "$a1"},
    {"s390", "$r2", "$r3"},
};

constexpr int kFrames = 8;  // callers said of each

// lldb's: a frame's line, its file in full, and which thread's it is.
constexpr std::string_view kThreadWord = ", thread ";
constexpr std::string_view kLldbFrames = "thread backtrace -c 9";
constexpr std::string_view kLldbFirst = "register read arg1", kLldbSecond = "register read arg2";
constexpr std::string_view kEcho = "(lldb) ";
constexpr std::string_view kLldbEnable = "breakpoint enable blitlocks", kLldbEnabled = " breakpoints enabled.";

const LockFunction* function_named(std::string_view name) {
    // (A system's own spelling of the same function, "__pthread_mutex_unlock": glibc's other name for its address.)
    while (name.starts_with('_')) name.remove_prefix(1);
    name = name.substr(0, name.find('@'));
    for (const LockFunction& f : kFunctions)
        if (name == f.name) return &f;
    return nullptr;
}

// Frames between the lock's function and the code that locks: the C++ library's.
bool wrapper(const LockFrame& f) {
    std::string_view n = f.name;
    while (n.starts_with('_')) n.remove_prefix(1);
    return n.starts_with("std::") || n.starts_with("void std::") || n.starts_with("gthread_") || n.starts_with("pthread_") || n.starts_with("os_unfair_");
}
bool system_source(std::string_view p) {
    return p.starts_with("/usr/include/") || p.starts_with("/usr/lib/") || p.find("/c++/") != std::string_view::npos || p.starts_with("/Library/Developer/") || p.starts_with("/Applications/Xcode");
}

std::string where(const LockFrame& f, const std::string& root) {
    const std::string shown = !root.empty() && f.path.starts_with(root + "/") ? f.path.substr(root.size() + 1) : f.path.substr(f.path.rfind('/') + 1);
    return "[" + shown + ":" + std::to_string(f.line) + "](" + f.path + "#L" + std::to_string(f.line) + ")";
}

std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i == 0 ? "" : i + 1 == v.size() ? " and " : ", ") + v[i];
    return s;
}

std::string plural(u64 n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

}  // namespace

std::span<const LockFunction> lock_functions() { return kFunctions; }

// ---------------------------------------------------------------- what the debuggers are told

std::string lock_enable_command() { return std::string(kLldbEnable); }

std::vector<std::string> lock_start_commands(bool gdb, bool launched) {
    std::vector<std::string> out;
    if (!gdb) {
        // (Its own names for the first arguments' registers, on any processor;
        // `register read` says what is at the address too: the lock's name.)
        out.push_back("settings set frame-format 'frame #${frame.index}: ${frame.pc}{ ${module.file.basename}{`${function.name}}}{ at ${line.file.fullpath}:${line.number}}" +
                      std::string(kThreadWord) + "${thread.index}\\n'");
        for (int arg : {0, 1}) {
            std::string c = "breakpoint set --auto-continue true --breakpoint-name blitlocks" + std::string(launched ? " --disable" : "");
            for (const LockFunction& f : kFunctions)
                if (f.arg == arg) c += " -n " + std::string(f.name);
            out.push_back(c + " -C \"" + std::string(arg ? kLldbSecond : kLldbFirst) + "\" -C \"" + std::string(kLldbFrames) + "\"");
        }
        if (launched) out.push_back("breakpoint set --one-shot true --auto-continue true --breakpoint-name blitlocks -n main -C \"" + std::string(kLldbEnable) + "\"");
        return out;
    }
    std::string table, arguments;
    for (const LockFunction& f : kFunctions) table += "('" + std::string(f.name) + "'," + std::to_string(static_cast<int>(f.op)) + "," + std::to_string(f.arg) + "),";
    for (const Arguments& a : kArguments) arguments += "('" + std::string(a.arch) + "','" + a.first + "','" + a.second + "'),";
    // (Each stack's frames, and each lock's symbol, are looked up and said
    // once: that is what takes the time.)
    const std::string code =
        "import gdb\n"
        "from gdb.dap.server import send_event as _blit_say\n"
        "gdb.execute('set breakpoint pending on', to_string=True)\n"
        "_blit_args = [" + arguments + "]\n"
        "class _BlitLock(gdb.Breakpoint):\n"
        "    stacks = {}\n"
        "    names = {}\n"
        "    def __init__(self, name, op, arg):\n"
        "        super().__init__(name, internal=True)\n"
        "        self.silent = True\n"
        "        self.op = op\n"
        "        self.arg = arg\n"
        "    def stop(self):\n"
        "        try:\n"
        "            self.said()\n"
        "        except Exception as x:\n"
        "            _blit_say('" + std::string(kLockEvent) + "', {'why': str(x)})\n"
        "        return False\n"
        "    def said(self):\n"
        "        f = gdb.newest_frame()\n"
        "        arch = f.architecture().name()\n"
        "        at = [a[1 + self.arg] for a in _blit_args if arch.startswith(a[0])]\n"
        "        if not at:\n"
        "            raise ValueError('which register has the lock is not known for ' + arch)\n"
        "        lock = int(gdb.parse_and_eval(at[0])) & 0xffffffffffffffff\n"
        "        say = {'thread': gdb.selected_thread().num, 'op': self.op, 'lock': str(lock)}\n"
        "        if lock not in self.names:\n"
        "            self.names[lock] = True\n"
        "            say['symbol'] = gdb.execute('info symbol ' + str(lock), to_string=True)\n"
        "        gs = []\n"
        "        g = f.older()\n"
        "        while g is not None and len(gs) < " + std::to_string(kFrames) + ":\n"
        "            gs.append(g)\n"
        "            g = g.older()\n"
        "        pcs = tuple((g.pc(), g.name()) for g in gs)\n"
        "        if pcs not in self.stacks:\n"
        "            self.stacks[pcs] = len(self.stacks) + 1\n"
        "            fs = []\n"
        "            for g in gs:\n"
        "                s = g.find_sal()\n"
        "                fs.append([g.name() or hex(g.pc()), s.symtab.fullname() if s.symtab else '', s.line if s.symtab else 0])\n"
        "            say['frames'] = fs\n"
        "        say['stack'] = self.stacks[pcs]\n"
        "        _blit_say('" + std::string(kLockEvent) + "', say)\n"
        "_blit_locks = [_BlitLock(*x) for x in [" + table + "]]\n";
    out.push_back("python exec(" + json::quoted(code) + ")");
    return out;
}

std::vector<std::string> lock_stop_commands(bool gdb) {
    if (gdb) return {"python [b.delete() for b in _blit_locks]"};
    return {"breakpoint delete blitlocks", "settings clear frame-format"};
}

// ---------------------------------------------------------------- what they say

bool LockFeed::take_event(const json::Value& b, LockEvent* out, std::string* why) {
    if (b["why"].exists()) {
        *why = std::string(b["why"].str());
        return false;
    }
    const i64 stack = b["stack"].integer();
    if (b["frames"].is_array()) {
        std::vector<LockFrame>& fs = stacks_[stack];
        fs.clear();
        for (const json::Value f : b["frames"]) fs.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), static_cast<u32>(f.at(2).integer())});
    }
    const std::string number(b["lock"].str());
    *out = {b["thread"].integer(), static_cast<LockOp>(b["op"].integer()), std::strtoull(number.c_str(), nullptr, 10), {}, stacks_[stack]};
    if (const std::string_view s = b["symbol"].str(); !s.empty() && !s.starts_with("No symbol")) {
        const size_t in = s.find(" in section ");  // ("accounts in section .bss of /home/...")
        symbols_[out->lock] = std::string(str_trim(s.substr(0, in)));
    }
    out->symbol = symbols_[out->lock];
    return true;
}

std::optional<LockEvent> LockFeed::last() {
    std::optional<LockEvent> e;
    if (next_ == kFrames && !open_->frames.empty()) {
        e = std::move(open_);
        e->frames.erase(e->frames.begin());  // (the lock's own function)
        open_.reset(), next_ = kAny;
    }
    return e;
}

// A line of lldb's console: whether it is one of ours.
bool LockFeed::line(std::string_view l, std::vector<LockEvent>* out) {
    if (l.starts_with(kEcho)) {
        const std::string_view command = str_trim(l.substr(kEcho.size()));
        if (command == kLldbFirst || command == kLldbSecond) {
            if (auto e = last()) out->push_back(std::move(*e));
            open_.emplace(), next_ = kRegister;
            return true;
        }
        if (command == kLldbFrames && open_) return next_ = kThread, true;
        if (command == kLldbEnable) {
            if (auto e = last()) out->push_back(std::move(*e));
            return next_ = kEnabled, true;
        }
        return false;
    }
    if (next_ == kEnabled) return next_ = kAny, l.ends_with(kLldbEnabled);
    if (next_ == kRegister) {  // "     rdi = 0x0000555555558040  locks`accounts"
        const size_t eq = l.find(" = ");
        if (eq == std::string_view::npos) return false;
        const std::string_view rest = str_trim(l.substr(eq + 3));
        const size_t sp = rest.find(' ');
        open_->lock = std::strtoull(std::string(rest.substr(0, sp)).c_str(), nullptr, 16);
        std::string_view name = sp == std::string_view::npos ? std::string_view() : str_trim(rest.substr(sp));
        if (const size_t tick = name.find('`'); tick != std::string_view::npos) name.remove_prefix(tick + 1);
        // (A string there, or an instruction's place, is no lock's name.)
        if (name.find('"') == std::string_view::npos && name.find(" at ") == std::string_view::npos) open_->symbol = std::string(name);
        next_ = kAny;
        return true;
    }
    if (next_ == kThread) {  // "* thread #2, name = 'locks', stop reason = breakpoint 1.1"
        if (l.find("thread #") == std::string_view::npos) return false;
        next_ = kFrames;
        return true;
    }
    const size_t at = l.find("frame #"), of = l.rfind(kThreadWord);
    const bool frame = at <= 6 && of != std::string_view::npos;
    if (next_ != kFrames) return frame;  // (one come after the stop it was asked at: its lock is kept without it)
    if (!frame) {
        if (str_trim(l).empty() && open_->frames.empty()) return true;
        if (auto e = last()) out->push_back(std::move(*e));
        return false;
    }
    open_->thread = std::atoll(std::string(l.substr(of + kThreadWord.size())).c_str());
    std::string_view f = l.substr(at, of - at);
    LockFrame fr;
    if (const size_t src = f.rfind(" at "); src != std::string_view::npos) {
        const std::string_view place = f.substr(src + 4);
        const size_t colon = place.rfind(':');
        fr.path = std::string(place.substr(0, colon));
        if (colon != std::string_view::npos) fr.line = static_cast<u32>(std::atoi(std::string(place.substr(colon + 1)).c_str()));
        f = f.substr(0, src);
    }
    if (const size_t tick = f.find('`'); tick != std::string_view::npos) fr.name = std::string(f.substr(tick + 1));
    else fr.name = std::string(f.substr(f.rfind(' ') + 1));
    if (open_->frames.empty()) {
        const LockFunction* fn = function_named(fr.name);
        if (!fn) return open_.reset(), next_ = kAny, true;
        open_->op = fn->op;
    }
    open_->frames.push_back(std::move(fr));
    return true;
}

std::vector<LockEvent> LockFeed::take_console(std::string* text) {
    std::vector<LockEvent> out;
    std::string kept, all = std::exchange(partial_, {}) + *text;
    for (size_t p = 0; p < all.size();) {
        const size_t nl = all.find('\n', p);
        const std::string_view l = std::string_view(all).substr(p, nl == std::string::npos ? nl : nl - p);
        if (nl == std::string::npos) {
            // (Kept until its end comes, where it may be ours.)
            if (next_ != kAny || l.starts_with(kEcho) || kEcho.starts_with(l)) partial_ = std::string(l);
            else kept += l;
            break;
        }
        if (!line(l.ends_with('\r') ? l.substr(0, l.size() - 1) : l, &out)) kept += all.substr(p, nl + 1 - p);
        p = nl + 1;
    }
    *text = std::move(kept);
    return out;
}

// ---------------------------------------------------------------- the record

void LockRecord::add(const LockEvent& e) {
    if (full()) return;
    auto at = at_.find(e.lock);
    if (at == at_.end()) {
        u32 again = 0;
        for (const Lock& l : locks_) again += l.address == e.lock;
        at = at_.emplace(e.lock, static_cast<u32>(locks_.size())).first;
        locks_.push_back({e.lock, e.symbol, again});
    }
    Lock& lock = locks_[at->second];
    if (lock.symbol.empty()) lock.symbol = e.symbol;
    std::string key;
    for (const LockFrame& f : e.frames) key += f.name + "\n" + f.path + "\n" + std::to_string(f.line) + "\n";
    const auto [s, fresh] = stack_of_.emplace(std::move(key), static_cast<u32>(stacks_.size()));
    if (fresh) stacks_.push_back(e.frames);
    events_.push_back({e.thread, e.op, at->second, s->second});
    if (e.op == LockOp::kDestroy) at_.erase(at);
}

int lock_place(const std::vector<LockFrame>& stack) {
    for (size_t i = 0; i < stack.size(); ++i)
        if (!stack[i].path.empty() && !system_source(stack[i].path) && !wrapper(stack[i])) return static_cast<int>(i);
    return -1;
}

// ---------------------------------------------------------------- the order

LockOrder lock_order(const LockRecord& r) {
    LockOrder o;
    const std::vector<LockRecord::Event>& ev = r.events();
    o.uses.resize(r.locks().size());
    // Whether a try, or a wait with an end, got the lock: it did if the next
    // that thread does with that lock is to let go of it (or to wait on a
    // condition with it).
    std::vector<bool> got(ev.size());
    std::map<std::pair<i64, u32>, LockOp> next;
    for (size_t i = ev.size(); i-- > 0;) {
        const auto key = std::pair(ev[i].thread, ev[i].lock);
        const auto n = next.find(key);
        got[i] = n != next.end() && (n->second == LockOp::kUnlock || n->second == LockOp::kWait);
        next[key] = ev[i].op;
    }
    struct Held {
        u32 lock, stack;
        bool shared;
        u32 depth = 1;  // (taken again by the thread that has it: a recursive lock)
    };
    std::map<i64, std::vector<Held>> held;
    std::map<i64, size_t> last;  // (each thread's last event)
    std::map<std::pair<i64, std::vector<u32>>, size_t> chain_at;
    std::map<std::pair<std::pair<u32, u32>, std::pair<i64, std::vector<std::pair<u32, bool>>>>, size_t> edge_at;
    for (size_t i = 0; i < ev.size(); ++i) {
        const LockRecord::Event& e = ev[i];
        last[e.thread] = i;
        std::vector<Held>& h = held[e.thread];
        const auto mine = std::ranges::find_if(h, [&](const Held& x) { return x.lock == e.lock; });
        if (e.op == LockOp::kUnlock || e.op == LockOp::kDestroy) {
            if (mine != h.end() && (e.op == LockOp::kDestroy || --mine->depth == 0)) h.erase(mine);
            continue;
        }
        if (e.op != LockOp::kWait && mine != h.end()) {
            if (e.op == LockOp::kLock || e.op == LockOp::kShared || got[i]) ++mine->depth;
            continue;
        }
        if (e.op == LockOp::kWait && mine != h.end()) h.erase(mine);  // (let go of as it waits, taken again after)
        const bool shared = e.op == LockOp::kShared || e.op == LockOp::kTryShared;
        const bool waits = e.op != LockOp::kTry && e.op != LockOp::kTryShared;
        const bool has = e.op == LockOp::kLock || e.op == LockOp::kShared || e.op == LockOp::kWait || got[i];
        LockOrder::Use& use = o.uses[e.lock];
        if (has) {
            if (!use.taken++) use.stack = e.stack, use.library = true;
            if (std::ranges::find(use.threads, e.thread) == use.threads.end()) use.threads.push_back(e.thread);
            const std::vector<LockFrame>& st = r.stacks()[e.stack];
            const int place = lock_place(st);
            // (Its own if nothing but the C++ library is between.)
            if (place >= 0 && std::ranges::all_of(st.begin(), st.begin() + place, [](const LockFrame& f) { return wrapper(f) || !f.path.empty(); })) {
                if (std::exchange(use.library, false)) use.stack = e.stack;
            }
        }
        if (waits && !h.empty()) {
            std::vector<std::pair<u32, bool>> all;
            for (const Held& x : h) all.emplace_back(x.lock, x.shared);
            std::ranges::sort(all);
            for (const Held& x : h) {
                const auto [at, fresh] = edge_at.emplace(std::pair(std::pair(x.lock, e.lock), std::pair(e.thread, all)), o.edges.size());
                if (fresh) o.edges.push_back({x.lock, e.lock, e.thread, x.shared, shared, all, x.stack, e.stack, 0, 0});
                LockOrder::Edge& edge = o.edges[at->second];
                ++edge.count, edge.last = i;
                edge.from_shared = edge.from_shared && x.shared, edge.to_shared = edge.to_shared && shared;
            }
        }
        if (!has) continue;
        h.push_back({e.lock, e.stack, shared});
        std::vector<u32> locks;
        for (const Held& x : h) locks.push_back(x.lock);
        const auto [c, fresh] = chain_at.emplace(std::pair(e.thread, std::move(locks)), o.chains.size());
        if (fresh) o.chains.push_back({e.thread, c->first.second, e.stack, 0});
        ++o.chains[c->second].count;
    }
    // (A chain that another of the thread's goes on from is said by that one.)
    std::map<std::pair<i64, std::vector<u32>>, u64> went_on;
    for (const LockOrder::Chain& c : o.chains) went_on[{c.thread, {c.locks.begin(), c.locks.end() - 1}}] += c.count;
    std::erase_if(o.chains, [&](const LockOrder::Chain& c) {
        const auto on = went_on.find({c.thread, c.locks});
        return on != went_on.end() && on->second >= c.count;
    });

    // Cycles: each of its steps another thread's, no lock held in common by
    // two of them (which would let only one of them in at a time), and each
    // lock wanted by one and held by the next in ways that shut each other out.
    std::vector<std::vector<size_t>> from(r.locks().size());
    for (size_t i = 0; i < o.edges.size(); ++i) from[o.edges[i].from].push_back(i);
    std::set<std::vector<std::string>> said;
    std::vector<size_t> path;
    size_t steps = 0;
    const auto fits = [&](const LockOrder::Edge& e) {
        return std::ranges::all_of(path, [&](size_t p) {
            const LockOrder::Edge& k = o.edges[p];
            if (k.thread == e.thread) return false;
            for (const auto& [a, as] : k.held)
                for (const auto& [b, bs] : e.held)
                    if (a == b && !(as && bs)) return false;
            return true;
        });
    };
    std::function<void(u32, u32)> walk = [&](u32 start, u32 at) {
        for (const size_t i : from[at]) {
            if (++steps > 200'000 || o.cycles.size() >= 50) return;
            const LockOrder::Edge& e = o.edges[i];
            if (e.to < start || !fits(e)) continue;
            if (!path.empty() && o.edges[path.back()].to_shared && e.from_shared) continue;
            if (e.to != start) {
                if (path.size() >= 5 || std::ranges::any_of(path, [&](size_t p) { return o.edges[p].from == e.to; })) continue;
                path.push_back(i);
                walk(start, e.to);
                path.pop_back();
                continue;
            }
            if (path.empty() || (e.to_shared && o.edges[path.front()].from_shared)) continue;
            path.push_back(i);
            const bool now = std::ranges::all_of(path, [&](size_t p) { return last[o.edges[p].thread] == o.edges[p].last; });
            // (The same places by other threads: once, the one they are in now if there is one.)
            std::vector<std::string> key;
            for (const size_t p : path) key.push_back(std::to_string(o.edges[p].from) + ">" + std::to_string(o.edges[p].to) + "@" + std::to_string(o.edges[p].to_stack));
            if (now) std::erase_if(o.cycles, [&](const LockOrder::Cycle& c) {
                return !c.now && std::ranges::equal(c.edges, path, [&](size_t a, size_t b) { return o.edges[a].from == o.edges[b].from && o.edges[a].to_stack == o.edges[b].to_stack; });
            });
            if (said.insert(std::move(key)).second || now) o.cycles.push_back({path, now});
            path.pop_back();
        }
    };
    for (u32 l = 0; l < from.size(); ++l) walk(l, l);
    std::ranges::stable_sort(o.cycles, [](const LockOrder::Cycle& a, const LockOrder::Cycle& b) { return a.now > b.now; });
    return o;
}

std::string lock_markdown(const LockRecord& r, const LockOrder& o, const std::string& root, const std::string& state) {
    const auto name = [&](u32 l) {
        const LockRecord::Lock& k = r.locks()[l];
        char at[24];
        std::snprintf(at, sizeof at, "0x%llx", static_cast<unsigned long long>(k.address));
        return (k.symbol.empty() ? std::string(at) : k.symbol) + (k.again ? " (" + std::to_string(k.again + 1) + ")" : "");
    };
    const auto place = [&](u32 stack) {
        const std::vector<LockFrame>& s = r.stacks()[stack];
        const int p = lock_place(s);
        if (p >= 0) return "at " + where(s[static_cast<size_t>(p)], root);
        for (const LockFrame& f : s)
            if (!wrapper(f)) return "in `" + f.name + "`";
        return std::string("somewhere without a source");
    };
    std::set<i64> threads;
    u64 taken = 0;
    size_t locks = 0;
    for (const LockOrder::Use& u : o.uses) {
        threads.insert(u.threads.begin(), u.threads.end());
        taken += u.taken, locks += u.taken > 0;
    }
    std::string md = "# Lock order\n\n";
    if (!state.empty()) md += state + "\n\n";
    if (!r.size()) return md + "No lock has been taken yet.\n";
    md += plural(threads.size(), "thread") + " took " + plural(locks, "lock") + ", " + (taken == 1 ? std::string("once") : std::to_string(taken) + " times") + " in all.";
    if (r.full()) md += " More than are kept: the first " + std::to_string(LockRecord::kMost) + " calls are what is said here.";
    md += "\n\n";
    std::set<std::pair<u32, u32>> bad;
    if (o.cycles.empty()) {
        md += "**No deadlock is possible** in the orders they were taken in so far. (Code that has not run is not known.)\n\n";
    } else {
        md += "## Possible deadlocks\n\n";
        for (size_t i = 0; i < o.cycles.size(); ++i) {
            const LockOrder::Cycle& c = o.cycles[i];
            std::vector<std::string> names;
            for (const size_t e : c.edges) names.push_back("`" + name(o.edges[e].from) + "`"), bad.emplace(o.edges[e].from, o.edges[e].to);
            md += "**" + std::to_string(i + 1) + ". " + join(names) + "**" + (c.now ? ": **deadlocked now**, each waits for what the next holds" : "") + "\n\n";
            for (const size_t e : c.edges) {
                const LockOrder::Edge& d = o.edges[e];
                md += "- Thread " + std::to_string(d.thread) + (c.now ? " waits for `" : " took `") + name(d.to) + "` " + place(d.to_stack) + (c.now ? ", holding `" : " while it held `") + name(d.from) + "`, taken " + place(d.from_stack) + "\n";
            }
            md += "\n";
        }
        md += "Taken in one order everywhere, or together (`std::scoped_lock`), they cannot wait for each other.\n\n";
    }
    // The order drawn: who was held as who was taken, those of a possible deadlock in red.
    std::map<std::pair<u32, u32>, std::set<i64>> drawn;
    for (const LockOrder::Edge& e : o.edges) drawn[{e.from, e.to}].insert(e.thread);
    // (Past what can be read as a drawing: those of the possible deadlocks alone.)
    const size_t all = drawn.size();
    if (all > 60) std::erase_if(drawn, [&](const auto& e) { return !bad.contains(e.first); });
    if (all) md += "## The order\n\n";
    if (drawn.size() < all) md += std::to_string(all) + " pairs of locks were taken one while the other was held, too many to draw" + (drawn.empty() || drawn.size() > 60 ? "" : ": here are those of the possible deadlocks") + ".\n\n";
    if (!drawn.empty() && drawn.size() <= 60) {
        md += "An arrow goes from a lock that was held to one taken then" + std::string(bad.empty() ? "" : "; in red, those of a possible deadlock") + ".\n\n```mermaid\nflowchart LR\n";
        std::set<u32> nodes;
        for (const auto& [e, _] : drawn) nodes.insert(e.first), nodes.insert(e.second);
        for (const u32 n : nodes) {
            std::string label = name(n);
            std::ranges::replace(label, '"', '\'');
            md += "  l" + std::to_string(n) + "[\"" + label + "\"]\n";
        }
        size_t k = 0;
        std::string red;
        for (const auto& [e, by] : drawn) {
            std::string who = by.size() == 1 ? "thread " : "threads ";
            size_t n = 0;
            for (const i64 t : by) {
                if (n == 4) {
                    who += "\xE2\x80\xA6";
                    break;
                }
                who += (n++ ? ", " : "") + std::to_string(t);
            }
            md += "  l" + std::to_string(e.first) + " -->|" + who + "| l" + std::to_string(e.second) + "\n";
            if (bad.contains(e)) red += (red.empty() ? "" : ",") + std::to_string(k);
            ++k;
        }
        if (!red.empty()) md += "  linkStyle " + red + " stroke:#e5484d,color:#e5484d\n";
        md += "```\n\n";
    }
    md += "## Each thread\n\nWhat it took while it held what is before it.\n\n";
    std::map<i64, std::vector<const LockOrder::Chain*>> by;
    for (const LockOrder::Chain& c : o.chains) by[c.thread].push_back(&c);
    for (const auto& [t, chains] : by) {
        md += "- Thread " + std::to_string(t) + "\n";
        for (size_t i = 0; i < chains.size(); ++i) {
            if (i == 20) {
                md += "  - \xE2\x80\xA6 " + std::to_string(chains.size() - i) + " more\n";
                break;
            }
            std::string line;
            for (const u32 l : chains[i]->locks) line += (line.empty() ? "`" : ", then `") + name(l) + "`";
            md += "  - " + line + " " + place(chains[i]->stack) + (chains[i]->count > 1 ? ", " + std::to_string(chains[i]->count) + " times" : "") + "\n";
        }
    }
    md += "\n## Locks\n\n| Lock | Taken | Threads | First taken |\n|---|---|---|---|\n";
    std::vector<u32> order;
    for (u32 l = 0; l < o.uses.size(); ++l)
        if (o.uses[l].taken) order.push_back(l);
    std::ranges::stable_sort(order, [&](u32 a, u32 b) { return o.uses[a].library < o.uses[b].library; });
    for (size_t i = 0; i < order.size() && i < 200; ++i) {
        const LockOrder::Use& u = o.uses[order[i]];
        md += "| `" + name(order[i]) + "` | " + std::to_string(u.taken) + " | " + std::to_string(u.threads.size()) + " | " + place(u.stack) + (u.library ? " (a library's own)" : "") + " |\n";
    }
    return md;
}

}  // namespace blit
