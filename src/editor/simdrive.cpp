#include "simdrive.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <tuple>

#include "fsio.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kAnswerMs = 20'000;

bool readable(int fd, int ms) {
    pollfd p{fd, POLLIN, 0};
    int n;
    while ((n = ::poll(&p, 1, ms)) < 0 && errno == EINTR) {}
    return n > 0;
}

// What there is to read taken; false at its end.
bool take(int fd, std::string* into) {
    char b[65536];
    ssize_t k;
    while ((k = ::read(fd, b, sizeof b)) < 0 && errno == EINTR) {}
    if (k > 0) into->append(b, static_cast<size_t>(k));
    return k > 0 || (k < 0 && errno == EAGAIN);
}

void write_all(int fd, std::string_view s) {
    while (!s.empty()) {
        const ssize_t k = ::write(fd, s.data(), s.size());
        if (k > 0) s.remove_prefix(static_cast<size_t>(k));
        else if (k < 0 && (errno == EINTR || (errno == EAGAIN && ::usleep(1000) == 0))) continue;
        else return;  // (it has ended: heard as such)
    }
}

// ---- blit's calls in the sources, answered by blit_simdbg.c over two pipes

class ProbeDriver : public SimDriver {
public:
    explicit ProbeDriver(SimRunning r) : r_(std::move(r)) {}
    ~ProbeDriver() override {
        quit();
        for (const int fd : {ask_, told_})
            if (fd >= 0) ::close(fd);
        if (flag_) ::munmap(flag_, 1);
        for (const char* n : {"/ask", "/told", "/flag"}) ::unlink((r_.dir + n).c_str());
    }

    bool start(std::string* why) override {
        std::string err;
        if (!fs_write(r_.dir + "/sites", simdbg_sites(*r_.design), &err) || !fs_write(r_.dir + "/flag", std::string_view("\0", 1), &err)) return *why = "cannot write in " + r_.dir + ": " + err, false;
        for (const char* n : {"/ask", "/told"}) {
            const std::string f = r_.dir + n;
            ::unlink(f.c_str());
            if (::mkfifo(f.c_str(), 0600) != 0) return *why = "cannot make " + f, false;
        }
        told_ = ::open((r_.dir + "/told").c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        ask_ = ::open((r_.dir + "/ask").c_str(), O_RDWR | O_CLOEXEC);
        const int f = ::open((r_.dir + "/flag").c_str(), O_RDWR | O_CLOEXEC);
        void* p = f < 0 ? MAP_FAILED : ::mmap(nullptr, 1, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0);
        if (f >= 0) ::close(f);
        if (told_ < 0 || ask_ < 0 || p == MAP_FAILED) return *why = "cannot open the debugger's pipes in " + r_.dir, false;
        flag_ = static_cast<unsigned char*>(p);
        ::setenv("BLIT_SIM_DIR", r_.dir.c_str(), 1);
        set_.assign(r_.design->sites.size(), false);
        return launch(r_, false, why);
    }

    std::vector<int> fds() const override {
        std::vector<int> v;
        if (p_.out >= 0) v.push_back(p_.out);
        if (!held_ && told_ >= 0) v.push_back(told_);
        return v;
    }

    Heard hear(SimStop* stop) override {
        // (The pipe last written first: what the design printed is before the stop it is said with.)
        if (!held_ && told_ >= 0 && readable(told_, 0)) (void)take(told_, &heard_);
        while (p_.out >= 0 && readable(p_.out, 0)) {
            std::string s;
            if (!take(p_.out, &s)) {
                ::close(p_.out);
                p_.out = -1;
            }
            r_.output(s);
        }
        std::string line;
        while (!held_ && next_line(&line)) {
            if (!simdbg_stop(line, &coming_)) continue;
            held_ = true;
            *stop = std::exchange(coming_, {});
            if (first_) {  // (it always holds at its first statement, to be told where to)
                first_ = false;
                if (!every_ && !armed_[stop->at.site] && !paused_) {
                    tell();
                    continue;
                }
            }
            __atomic_store_n(flag_, 0, __ATOMIC_RELAXED), paused_ = false;
            return Heard::kStopped;
        }
        if (p_.out >= 0) return Heard::kNothing;
        reap();
        return Heard::kEnded;
    }

    void go(bool every, const std::vector<bool>& armed) override {
        every_ = every, armed_ = armed;
        if (held_) tell();
    }

    bool pause() override { return __atomic_store_n(flag_, 1, __ATOMIC_RELAXED), paused_ = true; }

    std::vector<SimObject> list(const std::string& scope) override {
        std::vector<SimObject> out;
        std::set<std::pair<SimObject::Kind, std::string>> had;  // (Verilator says its parameters twice)
        for (const std::string& l : ask("l" + scope))
            if (SimObject o; simdbg_object(l, &o) && had.insert({o.kind, o.name}).second) out.push_back(std::move(o));
        return out;
    }

    bool value(const std::string& path, SimObject* out) override {
        const std::vector<std::string> l = ask("v" + path);
        if (!l.empty()) return simdbg_object(l.front(), out);
        // (An array's element, where the simulator finds none by that name.)
        const size_t open = path.rfind('[');
        if (open == std::string::npos || !path.ends_with(']')) return false;
        SimObject a;
        const std::vector<std::string> whole = ask("v" + path.substr(0, open));
        if (whole.empty() || !simdbg_object(whole.front(), &a) || (!a.type.contains("rray") && !a.type.contains("Memory"))) return false;
        const int n = std::atoi(path.c_str() + open + 1), at = a.left <= a.right ? n - a.left : a.left - n;
        std::vector<SimObject> e = elements(path.substr(0, open), std::max(0, at), 1);
        if (at < 0 || e.empty()) return false;
        return *out = std::move(e.front()), true;
    }

    std::vector<SimObject> elements(const std::string& path, int from, int count) override {
        std::vector<SimObject> out;
        for (const std::string& l : ask("m" + std::to_string(from) + " " + std::to_string(count) + " " + path))
            if (SimObject o; simdbg_object(l, &o)) out.push_back(std::move(o));
        return out;
    }

    std::vector<SimPlace> processes() override {
        std::vector<SimPlace> out;
        for (const std::string& l : ask("p")) {
            SimStop s;  // ("P\tSITE\tSCOPE": read as a stop's)
            if (l.starts_with("P\t") && simdbg_stop("stop" + l.substr(1), &s) && s.at.site < set_.size()) out.push_back(s.at);
        }
        return out;
    }

    void flush() override { (void)ask("w"); }

private:
    bool next_line(std::string* line) {
        const size_t nl = heard_.find('\n');
        if (nl == std::string::npos) return false;
        *line = heard_.substr(0, nl);
        heard_.erase(0, nl + 1);
        return true;
    }

    void tell() {
        std::string s = every_ ? "e1\n" : "e0\n";
        for (size_t i = 0; i < set_.size(); ++i)
            if (armed_[i] != set_[i]) s += (armed_[i] ? "+" : "-") + std::to_string(i) + "\n";
        set_ = armed_;
        held_ = false;
        write_all(ask_, s + "g\n");
    }

    std::vector<std::string> ask(const std::string& what) {
        std::vector<std::string> out;
        if (!held_ || what.contains('\n')) return out;
        write_all(ask_, what + "\n");
        for (const i64 until = process_now_ms() + kAnswerMs;;) {
            std::string l;
            if (next_line(&l)) {
                if (l == ".") return out;
                out.push_back(std::move(l));
                continue;
            }
            const i64 left = until - process_now_ms();
            if (left <= 0 || !readable(told_, static_cast<int>(left)) || !take(told_, &heard_)) return out;
        }
    }

    SimRunning r_;
    int ask_ = -1, told_ = -1;
    unsigned char* flag_ = nullptr;  // (one byte the simulator looks at before each statement)
    std::string heard_;
    SimStop coming_;
    std::vector<bool> armed_, set_;  // (what is wanted, what it has been told)
    bool every_ = false, held_ = false, first_ = true, paused_ = false;
};

// ---- a debugger at a prompt

class PromptDriver : public SimDriver {
protected:
    explicit PromptDriver(SimRunning r) : r_(std::move(r)) {}
    std::vector<int> fds() const override { return p_.out >= 0 ? std::vector<int>{p_.out} : std::vector<int>{}; }
    virtual bool prompted(std::string* said) = 0;  // whether its answer is whole, what ends it taken off

    // Said until its prompt; false if it has ended, or (ms) not in time.
    bool until_prompt(std::string* said, int ms) {
        for (const i64 until = process_now_ms() + ms;;) {
            if (prompted(&heard_)) return *said = std::exchange(heard_, {}), true;
            const i64 left = until - process_now_ms();
            if (left < 0 || p_.out < 0 || !readable(p_.out, static_cast<int>(left))) return false;
            if (!take(p_.out, &heard_)) {
                ::close(p_.out);
                p_.out = -1;
            }
        }
    }
    std::string ask(const std::string& what) {
        std::string said;
        if (what.contains('\n') || p_.in < 0) return said;
        write_all(p_.in, what + "\n");
        (void)until_prompt(&said, kAnswerMs);  // (ended: heard as such next)
        return said;
    }
    Heard ended() {
        r_.output(std::exchange(heard_, {}));
        reap();
        return Heard::kEnded;
    }

    SimRunning r_;
    std::string heard_;
    std::vector<bool> armed_;
    bool every_ = false, pause_ = false;
};

// ---- GHDL's interpreter's debugger: every statement stepped, those wanted held at

class GhdlDriver final : public PromptDriver {
public:
    explicit GhdlDriver(SimRunning r) : PromptDriver(std::move(r)) {
        const ProbeDesign& d = *r_.design;
        for (u32 i = 0; i < d.sites.size(); ++i) at_[{std::string(path_base(d.files[d.sites[i].file])), d.sites[i].line, d.sites[i].col}].push_back(i);
        last_.assign(d.owners.size(), ~0u);
        callers_.assign(d.owners.size(), ~0u);
        waits_.resize(d.owners.size());
    }
    ~GhdlDriver() override { quit(); }

    bool start(std::string* why) override {
        if (!launch(r_, true, why)) return false;
        std::string said;
        if (!until_prompt(&said, kAnswerMs)) {
            r_.output(heard_);
            heard_.clear();
            *why = "GHDL did not start its debugger. It is its interpreter's (--interp), which a GHDL built with the mcode or the LLVM JIT back end has";
            return false;
        }
        r_.output(said);
        return true;
    }

    void go(bool every, const std::vector<bool>& armed) override {
        every_ = every, armed_ = armed;
        write_all(p_.in, "s\n");
    }

    bool pause() override { return pause_ = true; }

    Heard hear(SimStop* stop) override {
        // (Many steps at once, though not so many that blit is not heard meanwhile.)
        for (const i64 until = process_now_ms() + 20; process_now_ms() < until;) {
            std::string said, output, file;
            if (!until_prompt(&said, 10)) {
                if (p_.out < 0) return ended();
                continue;
            }
            u32 line = 0, col = 0;
            const bool stopped = ghdl_stopped(said, &output, &file, &line, &col);
            if (!output.empty()) r_.output(output);
            if (stopped)
                if (const u32 n = site(file, line, col); n != ~0u && reached(n, a_wait(said, col))) {
                    stop->at = {n, scope_};
                    stop->from.clear();
                    for (u32 o = owner(n); r_.design->owners[o].sub() && callers_[o] != ~0u && stop->from.size() < 64; o = owner(callers_[o])) stop->from.push_back({callers_[o], scope_});
                    stop->locals.clear();
                    // (A subprogram's parameters are not asked for: `info params` ends GHDL 6 where one is a signal.)
                    for (SimLocal& l : ghdl_locals(ask("info locals"))) {
                        std::string why;
                        if (!ghdl_value(ask("print " + l.name), &l.value, &why)) l.value = why;
                        l.value.insert(0, "t");
                        stop->locals.push_back(std::move(l));
                    }
                    stop->precision = -15;
                    if (!ghdl_time(ask("info time"), &stop->time)) stop->time = 0;
                    signals_.clear();
                    pause_ = false;
                    return Heard::kStopped;
                }
            write_all(p_.in, "s\n");
        }
        return Heard::kNothing;
    }

    std::vector<SimObject> list(const std::string& scope) override {
        std::vector<SimObject> out;
        if (scope.empty()) {
            SimObject top;
            top.kind = SimObject::Kind::kInstance, top.name = r_.top;
            return {top};
        }
        read_signals();
        std::set<std::string> below;
        const std::string in = scope + ".";
        for (const GhdlSignal& s : signals_) {
            if (s.scope == scope) {
                SimObject o;
                o.name = s.name, o.type = s.way == "sig" ? "signal" : s.way, o.value = "t" + s.value;
                out.push_back(std::move(o));
            } else if (s.scope.starts_with(in)) {
                below.insert(s.scope.substr(in.size(), s.scope.find('.', in.size()) - in.size()));
            }
        }
        const ProbeModule* m = r_.design->of(scope, r_.top);
        if (m && scope == scope_)
            for (const std::string& g : m->parameters) {
                SimObject o;
                std::string why;
                o.kind = SimObject::Kind::kParameter, o.name = g, o.type = "generic";
                if (std::string v; ghdl_value(ask("print " + g), &v, &why)) o.value = "t" + v, out.push_back(std::move(o));
            }
        if (m)
            for (const ProbeModule::Instance& i : m->instances)
                if (r_.design->of(scope + "." + i.name, r_.top) != m && std::ranges::none_of(below, [&](const std::string& b) { return b.ends_with(')'); })) below.insert(i.name);
        for (const std::string& b : below) {
            SimObject o;
            o.name = b;
            o.kind = m && m->instance(b) ? SimObject::Kind::kInstance : SimObject::Kind::kBlock;
            out.push_back(std::move(o));
        }
        return out;
    }

    bool value(const std::string& path, SimObject* out) override {
        read_signals();
        std::string low = path;
        for (char& c : low) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
        for (const GhdlSignal& s : signals_)
            if (low.size() == s.scope.size() + 1 + s.name.size() && low.starts_with(s.scope) && low.ends_with("." + s.name)) return *out = {}, out->name = s.name, out->type = s.way, out->value = "t" + s.value, true;
        return false;
    }

    std::vector<SimPlace> processes() override {
        std::vector<SimPlace> out;
        for (const GhdlProcess& p : ghdl_processes(ask("ps"))) {
            // (It says where each begins: its owner is the one there, or whose first statement is next.)
            const ProbeDesign& d = *r_.design;
            for (u32 o = 0; o < d.owners.size(); ++o) {
                const ProbeOwner& w = d.owners[o];
                if (w.sub() || w.line != p.line || path_base(d.files[w.file]) != path_base(p.file)) continue;
                const std::string scope = w.kind == ProbeOwner::Kind::kProcess && p.path.contains('.') ? p.path.substr(0, p.path.rfind('.')) : p.path;
                out.push_back({scope == scope_ && last_[o] != ~0u ? last_[o] : w.first, scope});
                break;
            }
        }
        return out;
    }

    bool expression(const std::string& text, std::string* value, std::string* why) override { return ghdl_value(ask("print " + text), value, why); }

private:
    bool prompted(std::string* said) override { return ghdl_prompt(said); }
    u32 owner(u32 site) const { return r_.design->sites[site].owner; }

    u32 site(const std::string& file, u32 line, u32 col) const {
        const auto it = at_.find({std::string(path_base(file)), line, col});
        if (it == at_.end()) return ~0u;
        for (const u32 i : it->second)  // (two files of one name)
            if (r_.design->files[r_.design->sites[i].file].ends_with(file)) return i;
        return it->second.front();
    }

    // The next statement is `n`: who called it kept, and whether to hold there.
    bool reached(u32 n, bool wait) {
        const u32 o = owner(n);
        const ProbeOwner& w = r_.design->owners[o];
        if (wait && still_waits(n) && !pause_) return false;
        if (auto& all = waits_[o]; !wait && !all.empty()) {
            if (all.size() > 1 && !w.sub()) where(n);
            if (all.size() == 1) all.clear();
            else all.erase(scope_);
        }
        if (w.sub() && w.first == n && before_ != ~0u) {
            u32 from = before_;
            for (int deep = 0; deep < 64 && !std::ranges::contains(r_.design->sites[from].calls, o) && r_.design->owners[owner(from)].sub() && callers_[owner(from)] != ~0u; ++deep) from = callers_[owner(from)];
            if (owner(from) != o) callers_[o] = from;
        }
        if (!w.sub()) last_[o] = n;
        before_ = n;
        const bool hold = every_ || pause_ || armed_[n];
        if (hold || !r_.design->sites[n].calls.empty()) where(n);
        return hold;
    }

    // GHDL stops at a wait statement again each time its process is woken, if
    // only to go on waiting: that is not the program getting to it. (It is
    // where the last stop there was at this same moment: a loop's next round.)
    bool still_waits(u32 n) {
        where(n);
        std::string now = ask("info time");
        now.resize(std::min(now.find("next time"), now.size()));
        auto& [site, when] = waits_[owner(n)].try_emplace(scope_, ~0u, std::string()).first->second;
        const bool still = site == n && when != now;
        site = n, when = std::move(now);
        return still;
    }
    static bool a_wait(std::string_view said, u32 col) {  // (the source's line, after the one that says where)
        const size_t at = said.rfind("stopped at: "), nl = at == std::string_view::npos ? at : said.find('\n', at);
        if (nl == std::string_view::npos || nl + col >= said.size()) return false;
        std::string word(said.substr(nl + col, 4));
        for (char& c : word) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
        return word == "wait";
    }

    // The instance it is in (asked of a process only: GHDL 6 ends if asked
    // inside a subprogram, whose caller's was asked for as it was called).
    void where(u32 n) {
        const ProbeOwner& w = r_.design->owners[owner(n)];
        if (w.sub()) return;
        std::string p = ask("pwh");
        while (!p.empty() && p.back() <= ' ') p.pop_back();
        scope_ = ghdl_path(p);
        if (w.kind == ProbeOwner::Kind::kProcess && scope_.contains('.')) scope_.resize(scope_.rfind('.'));
    }

    void read_signals() {
        if (signals_.empty()) signals_ = ghdl_signals(ask("info sig"));
    }

    std::map<std::tuple<std::string, u32, u32>, std::vector<u32>> at_;
    std::vector<u32> last_, callers_;  // by owner: its last statement, the one that called it
    u32 before_ = ~0u;
    std::vector<std::map<std::string, std::pair<u32, std::string>>> waits_;  // by owner and instance: the wait it is at, and since when
    std::string scope_;
    std::vector<GhdlSignal> signals_;
};

// ---- Vivado's simulator at its Tcl prompt

constexpr std::string_view kXsimEnd = "blit-answered";

class XsimDriver final : public PromptDriver {
public:
    explicit XsimDriver(SimRunning r) : PromptDriver(std::move(r)) {}
    ~XsimDriver() override { quit(); }

    bool start(std::string* why) override {
        if (!launch(r_, true, why)) return false;
        const std::string said = ask("puts {}");
        if (p_.out < 0) {
            r_.output(said + std::exchange(heard_, {}));
            return *why = "Vivado's simulator ended before it could be asked anything", false;
        }
        r_.output(said);
        (void)ask("catch {open_vcd {" + r_.dir + "/waves.vcd}; if {[catch {log_vcd {/" + r_.top + "/*}}]} {log_vcd /*}}");
        return true;
    }

    void go(bool every, const std::vector<bool>& armed) override {
        if (armed != armed_) {
            (void)ask("catch {remove_bps -all}");
            std::set<std::pair<u32, u32>> lines;
            for (size_t i = 0; i < armed.size(); ++i)
                if (armed[i]) lines.insert({r_.design->sites[i].file, r_.design->sites[i].line});
            for (const auto& [f, l] : lines)  // (a function's lines are not the simulator's to stop at: it takes them into what calls it)
                if (ask("if {[catch {add_bp {" + r_.design->files[f] + "} " + std::to_string(l) + "}]} {puts blit-none}").contains("blit-none") && refused_.insert({f, l}).second)
                    r_.output("Vivado's simulator cannot stop at " + std::string(path_base(r_.design->files[f])) + ":" + std::to_string(l) + "\n");
        }
        every_ = every, armed_ = armed;
        send(every ? "step" : "run -all");
    }

    bool pause() override { return false; }

    Heard hear(SimStop* stop) override {
        std::string said, file;
        if (!until_prompt(&said, 10)) return p_.out < 0 ? ended() : Heard::kNothing;
        u32 line = 0;
        const bool stopped = xsim_stopped(said, &file, &line);
        r_.output(stopped ? said.substr(0, said.rfind("Stopped at time")) : said);
        if (!stopped) {  // ($finish, or nothing left to do)
            write_all(p_.in, "quit\n");
            (void)until_prompt(&said, kAnswerMs);
            return ended();
        }
        std::string scope = ask("puts [current_scope]");
        while (!scope.empty() && scope.back() <= ' ') scope.pop_back();
        scope = ghdl_path(scope.substr(scope.rfind('\n') + 1));
        const u32 n = site(file, line);
        if (n == ~0u) {  // (a line blit's reader knows nothing on)
            send(every_ ? "step" : "run -all");
            return Heard::kNothing;
        }
        // (The current scope is the process's own, in its instance.)
        const std::string& module = r_.design->owners[r_.design->sites[n].owner].module;
        while (scope.contains('.')) {
            const ProbeModule* m = r_.design->of(scope, r_.top);
            const std::string outer = scope.substr(0, scope.rfind('.'));
            if (m && m->name == module && r_.design->of(outer, r_.top) != m) break;
            if (m && m->name != module) break;
            scope = outer;
        }
        *stop = {};
        stop->at = {n, scope};
        for (const SimObject& o : objects("-local")) stop->locals.push_back({o.name, o.value});
        if (!xsim_time(ask("puts [current_time]"), &stop->time)) stop->time = 0;
        stop->precision = -12;
        return Heard::kStopped;
    }

    std::vector<SimObject> list(const std::string& scope) override {
        std::vector<SimObject> out;
        if (scope.empty()) {
            SimObject top;
            top.kind = SimObject::Kind::kInstance, top.name = r_.top;
            return {top};
        }
        // What a generate block has is its instance's, its name before the
        // name: "/tb/lane[0].u" an instance, "/tb/\\lane[0].q " a signal.
        std::string block;
        const std::string in = slashed(scope, &block);
        const ProbeModule* here = r_.design->of(scope, r_.top);
        std::set<std::string> known;
        const auto inner = [&](const std::string& name) {  // (a block in this one)
            SimObject o;
            o.kind = SimObject::Kind::kBlock, o.name = name;
            if (known.insert(name).second) out.push_back(std::move(o));
        };
        for (SimObject& o : objects(in + "/*")) {
            if (!o.name.starts_with(block)) continue;
            o.name.erase(0, block.size());
            if (const size_t dot = o.name.find('.'); dot != std::string::npos) inner(o.name.substr(0, dot));
            else if (o.name.ends_with(']') && known.contains(o.name.substr(0, o.name.find('[')))) continue;  // (a vector's bits, after it)
            else if (known.insert(o.name).second) out.push_back(std::move(o));
        }
        // (Its processes, functions, tasks and loops are scopes too: Always19_1, next, Block36_2.)
        const std::string said = ask("catch {foreach s [get_scopes -quiet {" + in + "/*}] {puts \"blit-scope\\t$s\"}}");
        for (size_t i = 0; (i = said.find("blit-scope\t", i)) != std::string::npos;) {
            i += 11;
            std::string name = said.substr(i, said.find('\n', i) - i);
            while (name.ends_with('\r') || name.ends_with('/')) name.pop_back();
            name.erase(0, name.rfind('/') + 1);
            if (!name.starts_with(block)) continue;
            name.erase(0, block.size());
            const std::string leaf = name.substr(name.rfind('.') + 1);
            if (xsim_process(leaf) || (here && !instance(*here, leaf))) continue;
            if (const size_t dot = name.find('.'); dot != std::string::npos) {
                inner(name.substr(0, dot));
                continue;
            }
            SimObject o;
            o.kind = SimObject::Kind::kInstance, o.name = name;
            if (const ProbeModule* m = r_.design->of(scope + "." + name, r_.top); m && m != here) o.type = m->name;
            if (known.insert(name).second) out.push_back(std::move(o));
        }
        return out;
    }

    bool value(const std::string& path, SimObject* out) override {
        const size_t dot = path.rfind('.');
        if (dot == std::string::npos) return false;
        std::string block;
        const std::string in = slashed(path.substr(0, dot), &block), name = path.substr(dot + 1);
        const std::string at = in + "/" + (block.empty() ? name : "\\" + block + name + " ");
        std::vector<SimObject> o = read(ask("catch {puts \"blit-object\\tit\\t[get_value -radix bin {" + at + "}]\"}"));
        if (o.size() != 1) return false;
        o.front().name = name;
        return *out = std::move(o.front()), true;
    }

    std::vector<SimPlace> processes() override { return {}; }
    void flush() override { (void)ask("catch {flush_vcd}"); }

private:
    bool prompted(std::string* said) override {
        const size_t at = said->find(kXsimEnd);
        if (at == std::string::npos) return false;
        said->resize(at);
        for (size_t i; (i = said->find("xsim% ")) != std::string::npos;) said->erase(i, 6);
        return true;
    }
    void send(const std::string& what) { write_all(p_.in, what + "\nputs " + std::string(kXsimEnd) + "; flush stdout\n"); }
    std::string ask(const std::string& what) {
        heard_.clear();  // (the end of the line its last answer ended with, its prompt)
        return PromptDriver::ask(what + "; puts " + std::string(kXsimEnd) + "; flush stdout");
    }
    static const ProbeModule::Instance* instance(const ProbeModule& m, const std::string& name) {
        const ProbeModule::Instance* i = m.instance(name);
        return i || !name.ends_with(']') ? i : m.instance(std::string_view(name).substr(0, name.find('[')));  // (one of an array)
    }
    // An instance's path as the simulator has it, and the generate blocks in
    // it that the path goes on into: "tb.dut.lane[0]" is "/tb/dut" and "lane[0].".
    std::string slashed(const std::string& path, std::string* block) const {
        std::string out, at;
        block->clear();
        for (size_t from = 0; from <= path.size();) {
            const size_t dot = std::min(path.find('.', from), path.size());
            const std::string name = path.substr(from, dot - from);
            const ProbeModule* m = at.empty() ? nullptr : r_.design->of(at, r_.top);
            if (at.empty() || !m || instance(*m, name)) out += "/" + *block + name, block->clear();
            else *block += name + ".";
            at += (at.empty() ? "" : ".") + name;
            from = dot + 1;
        }
        return out;
    }
    std::vector<SimObject> objects(const std::string& which) {
        const std::string pattern = which == "-local" ? which : "{" + which + "}";
        return read(ask("catch {foreach o [get_objects -quiet " + pattern + "] {puts \"blit-object\\t$o\\t[get_value -radix bin $o]\"}}"));
    }
    static std::vector<SimObject> read(const std::string& said) {
        std::vector<SimObject> out;
        for (size_t i = 0; (i = said.find("blit-object\t", i)) != std::string::npos;) {
            i += 12;
            const size_t tab = said.find('\t', i), nl = said.find('\n', i);
            if (tab == std::string::npos || nl == std::string::npos || tab > nl) break;
            SimObject o;
            o.name = said.substr(i, tab - i);
            o.name.erase(0, o.name.rfind('/') + 1);
            if (o.name.starts_with('\\')) o.name = str_trim(std::string_view(o.name).substr(1));  // ("\lane[0].q ")
            o.value = xsim_value(std::string_view(said).substr(tab + 1, nl - tab - 1));
            o.size = o.value.starts_with('b') ? static_cast<int>(o.value.size()) - 1 : 0;
            out.push_back(std::move(o));
            i = nl;
        }
        return out;
    }
    u32 site(const std::string& file, u32 line) const {
        std::string why;
        for (const std::string& f : r_.design->files)
            if (f == file || path_base(f) == path_base(file))
                if (const i64 n = r_.design->at(f, line, &why); n >= 0 && r_.design->sites[static_cast<size_t>(n)].line == line) return static_cast<u32>(n);
        return ~0u;
    }

    std::set<std::pair<u32, u32>> refused_;  // (the lines it took no stop at, said once)
};

}  // namespace

SimDriver::~SimDriver() { quit(); }

std::vector<SimObject> SimDriver::elements(const std::string&, int, int) { return {}; }

bool SimDriver::expression(const std::string&, std::string*, std::string* why) { return why->clear(), false; }

bool SimDriver::launch(const SimRunning& r, bool talks, std::string* why) {
    ProcessSpec spec;
    spec.argv = {"/bin/sh", "-c", r.command};
    spec.in = talks ? Stdio::kPipe : Stdio::kNull, spec.out = Stdio::kPipe, spec.err = Stdio::kOut;
    spec.group = true;
    std::string err;
    if (process_start(spec, &p_, &err)) return true;
    return *why = "cannot start the simulator: " + err, false;
}

void SimDriver::reap() {
    if (p_.pid <= 0) return;
    status_ = process_end(p_, 0, 5000);
    p_.pid = -1;
}

void SimDriver::quit() {
    if (p_.pid > 0) (void)process_end(p_, 2000);
    p_.pid = -1;
    for (int* fd : {&p_.in, &p_.out}) {
        if (*fd >= 0) ::close(*fd);
        *fd = -1;
    }
}

std::unique_ptr<SimDriver> sim_driver(const SimRunning& r) {
    switch (r.way) {
        case SimWay::kNone: break;
        case SimWay::kVpi:
        case SimWay::kDpi: return std::make_unique<ProbeDriver>(r);
        case SimWay::kGhdl: return std::make_unique<GhdlDriver>(r);
        case SimWay::kVivado: return std::make_unique<XsimDriver>(r);
    }
    return nullptr;
}

}  // namespace blit
