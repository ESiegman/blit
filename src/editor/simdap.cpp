// blit --sim-dap: RTL and its testbench debugged line by line, as a debug
// adapter (the Debug Adapter Protocol, on its standard input and output),
// for the Debug tab. What is launched is a configuration of .blit/sim.json:
// built so that its simulator can be stopped (simbuild.hpp), started held at
// its beginning, and driven through one interface whichever simulator it
// is (simdrive.hpp):
//
//   setBreakpoints            each on the statement of its line (simprobe.hpp);
//                             conditions, hit counts and log messages are
//                             worked out here, at each hit
//   next, stepIn, stepOut     the same process's next statement; the very next
//                             one of any process, or into a call; out of a
//                             function or a task, else to another process
//   blitStepClock             blit's own request: the next edge of the clock
//   threads                   the design's processes
//   stackTrace                the calls a process is in, the process, then the
//                             instances around it, each at its line
//   scopes, variables         the locals, and the instance's ports, signals,
//                             parameters and instances
//   evaluate                  a signal by its name, or an expression of them
//   blitSimStopped            an event of blit's own before each stop: the
//                             time, the instance, and the waves so far
//                             (or that they are still being made: said again
//                             once they are there)
//
// A simulator that cannot be stopped at a line is refused at launch, its
// reason said.
#include "simdap.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "fsio.hpp"
#include "hdlexpr.hpp"
#include "json.hpp"
#include "process.hpp"
#include "shell.hpp"
#include "simbuild.hpp"
#include "simdrive.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostThreads = 300;

std::string num(i64 n) { return std::to_string(n); }
std::string outer(const std::string& scope) {
    const size_t dot = scope.rfind('.');
    return dot == std::string::npos ? std::string() : scope.substr(0, dot);
}
bool name_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$'; }
// A signal's name, its instances in front and an element's index after: "u.mem[3]".
bool is_name(std::string_view s) {
    int deep = 0;
    for (const char c : s) {
        if (c == '[' || c == '(') ++deep;
        else if (c == ']' || c == ')') --deep;
        else if (deep ? c < '0' || c > '9' : !name_char(c) && c != '.') return false;
    }
    return !s.empty() && !deep && (s[0] < '0' || s[0] > '9');
}

class Adapter {
public:
    int run();

private:
    struct Break {
        i64 id = 0;
        u32 line = 0;
        std::string condition, hits, log;
        i64 site = -1;
        std::string why;
        u64 count = 0;
        bool said = false;  // (that its condition cannot be worked out)
    };
    struct Frame {
        std::string name, scope;
        u32 file = 0, line = 0;
        i64 site = -1;     // the statement it is at (-1: an instance's line)
        bool top = false;  // of what stopped: its locals are known
    };
    struct Ref {
        enum class Kind : u8 { kLocals, kPorts, kSignals, kParameters, kInstances, kInstance, kArray } kind = Kind::kLocals;
        std::string scope;  // an array's: its path
        int size = 0, left = 0, right = 0;
    };

    void send(const std::string& body);
    void respond(const json::Value& req, bool ok, const std::string& body = {}, const std::string& message = {});
    void event(const char* name, const std::string& body = "{}");
    void output(std::string_view text, const char* category = "console");
    void request(const json::Value& req);

    bool launch(const json::Value& args, std::string* why);
    bool build(std::string* why);
    void compile(bool plain);
    void compiled(int status);
    void begin();
    void place(Break* b, const std::string& path) const;
    void breaks_said();
    void resume(SimGo go);
    void go_on();
    void stopped(SimStop stop);
    bool hit(const std::string& path, Break& b);
    void hold(const char* reason, const std::vector<i64>& ids);
    void waves();
    std::string stop_told(const SimStop& at, bool waves, bool making) const;
    void dump();
    void waves_done();
    void finished(int status);
    void end(int status);

    i64 thread_of(const SimPlace& p);
    std::string process_name(const SimPlace& p) const;
    std::vector<Frame> stack(i64 thread);
    std::string instance_of(std::string scope) const;
    const std::vector<SimObject>& listed(const std::string& scope);
    std::string variables(const Ref& r, i64 start, i64 count);
    std::string variable(const std::string& name, const std::string& value, const std::string& type, i64 ref = 0, int indexed = 0, const std::string& path = {}) const;
    std::string shown(const std::string& scope, const SimObject& o) const;
    i64 ref(Ref r);
    std::string local(const SimLocal& l, std::string* type) const;
    bool find(const std::string& scope, const std::string& name, SimObject* out, std::string* in);
    bool number(const std::string& scope, const std::string& name, HdlBits* out);
    bool evaluate(const std::string& text, const std::string& scope, std::string* value, std::string* type, i64* ref, int* indexed, std::string* why);
    bool holds(const std::string& condition, bool* yes, std::string* why);

    std::string in_, heard_, log_;
    i64 seq_ = 0;
    SimDebugAsk ask_;
    SimDebugBuild built_;
    std::unique_ptr<SimDriver> sim_;
    Process compiling_, dumping_;
    enum class Making : u8 { kNo, kStopped, kPlain } making_ = Making::kNo;
    std::string first_log_;  // what the first compile said, should the design not be at fault
    bool dirty_waves_ = false, held_ = false, over_ = false, begun_ = false;
    bool pausing_ = false;
    std::optional<int> ending_;  // (the simulation's status, its waves being made to its end)
    SimStop dumped_;  // where the simulation had stopped, of the waves being made

    std::map<std::string, std::vector<Break>> breaks_;
    i64 next_break_ = 1;
    SimStop stop_;
    SimStep step_;
    SimGo first_ = SimGo::kContinue;  // (its first statement stopped at, or not)
    std::map<std::pair<u32, std::string>, i64> threads_;
    std::vector<SimPlace> thread_places_;  // by id, from 1
    std::vector<Frame> frames_;            // by id, from 1
    std::vector<Ref> refs_;
    std::map<std::string, std::vector<SimObject>> lists_;
};

// ---------------------------------------------------------------- the protocol

void Adapter::send(const std::string& body) {
    const std::string s = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    for (std::string_view left = s; !left.empty();) {
        const ssize_t k = ::write(1, left.data(), left.size());
        if (k > 0) left.remove_prefix(static_cast<size_t>(k));
        else if (k < 0 && errno == EINTR) continue;
        else return;
    }
}

void Adapter::respond(const json::Value& req, bool ok, const std::string& body, const std::string& message) {
    send("{\"seq\":" + num(++seq_) + ",\"type\":\"response\",\"request_seq\":" + num(req["seq"].integer()) + ",\"success\":" + (ok ? "true" : "false") + ",\"command\":" + json::quoted(req["command"].str()) +
         (message.empty() ? std::string() : ",\"message\":" + json::quoted(message)) + (body.empty() ? std::string() : ",\"body\":" + body) + "}");
}

void Adapter::event(const char* name, const std::string& body) { send("{\"seq\":" + num(++seq_) + ",\"type\":\"event\",\"event\":\"" + name + "\",\"body\":" + body + "}"); }

void Adapter::output(std::string_view text, const char* category) {
    if (!text.empty()) event("output", "{\"category\":\"" + std::string(category) + "\",\"output\":" + json::quoted(text) + "}");
}

// ---------------------------------------------------------------- building

FileListIo here() {
    FileListIo io;
    io.read = [](const std::string& p, std::string* t) { return fs_read(p, t, 64u << 20); };
    io.exists = [](const std::string& p, bool dir) { return fs_kind(p) == (dir ? 2 : 1); };
    io.env = [](const std::string& n) {
        const char* v = std::getenv(n.c_str());
        return std::string(v ? v : "");
    };
    return io;
}

bool Adapter::launch(const json::Value& args, std::string* why) {
    const std::string root(args["root"].str());
    std::string text;
    SimConfigs configs;
    if (!fs_read(root + "/.blit/sim.json", &text)) return *why = "no .blit/sim.json in " + root + ": it says how the design is simulated", false;
    if (!sim_configs_read(text, &configs, why)) return *why = ".blit/sim.json: " + *why, false;
    const std::string name(args["config"].str());
    const SimConfig* c = sim_config_find(configs, name);
    if (!c) return *why = name.empty() ? "no configuration in .blit/sim.json" : "no configuration " + name + " in .blit/sim.json", false;
    ask_.config = *c, ask_.root = root;
    ask_.dir = root + "/.blit/sim/" + c->name + "/debug";
    ask_.run.test = args["test"].str(), ask_.run.seed = args["seed"].str();
    if (::chdir(root.c_str()) != 0) return *why = "cannot go to " + root, false;
    return build(why);
}

bool Adapter::build(std::string* why) {
    if (!sim_debug_build(ask_, here(), &built_, why)) return false;
    std::string err;
    for (const char* d : {"", "/src", "/plain"})
        if (!fs_mkdirs(ask_.dir + d, &err)) return *why = "cannot make " + ask_.dir + d + ": " + err, false;
    for (const auto& [path, content] : built_.files)
        if (std::string had; (!fs_read(path, &had, 64u << 20) || had != content) && !fs_write(path, content, &err)) return *why = "cannot write " + path + ": " + err, false;
    for (auto& [path, list] : breaks_)
        for (Break& b : list) place(&b, path);
    return true;
}

void Adapter::compile(bool plain) {
    making_ = plain ? Making::kPlain : Making::kStopped;
    log_.clear();
    ProcessSpec spec;
    spec.argv = {"/bin/sh", "-c", plain ? built_.plain : built_.compile};
    spec.out = Stdio::kPipe, spec.err = Stdio::kOut, spec.group = true;
    if (std::string err; !process_start(spec, &compiling_, &err)) {
        output("blit: cannot run the compiler: " + err + "\n", "stderr");
        end(1);
    }
}

// The compile is over. What it says is the user's to read only where it is
// of their design: the design with blit's stops in it that will not compile
// is compiled as it is, and only where that does are the stops at fault,
// and fewer of them put in the sources the messages name.
void Adapter::compiled(int status) {
    const Making was = std::exchange(making_, Making::kNo);
    if (was == Making::kPlain) {
        if (status != 0) {
            output(log_);
            output("blit: the design does not compile\n", "stderr");
            return end(status > 0 ? status : 1);
        }
        std::vector<std::string> sources;
        for (const std::string& f : built_.design.files) sources.push_back(f);
        std::vector<std::string> blamed = sim_blamed(first_log_, sources);
        std::erase_if(blamed, [&](const std::string& f) { return ask_.less[f] >= 2; });
        if (blamed.empty())
            for (const std::string& f : sources)
                if (ask_.less[f] < 2) blamed.push_back(f);
        std::erase_if(ask_.less, [](const auto& l) { return l.second == 0; });
        std::string why;
        if (blamed.empty()) why = "its simulator would not compile it with blit's stops in it:\n" + first_log_;
        for (const std::string& f : blamed) ++ask_.less[f];
        if (!why.empty() || !build(&why)) {
            output("blit: cannot stop this design: " + why + "\n", "stderr");
            return end(1);
        }
        breaks_said();
        return compile(false);
    }
    if (status != 0) {
        if (!built_.plain.empty()) {
            first_log_ = std::exchange(log_, {});
            return compile(true);
        }
        output(log_);
        output("blit: the design does not compile\n", "stderr");
        return end(status > 0 ? status : 1);
    }
    // (Its warnings alone.)
    std::string kept;
    for (size_t i = 0; i < log_.size();) {
        const size_t e = std::min(log_.find('\n', i), log_.size() - 1) + 1;
        const std::string_view l = std::string_view(log_).substr(i, e - i);
        if (!sim_build_chatter(l)) kept += l;
        i = e;
    }
    output(kept);
    for (const auto& [path, why] : built_.left) output("blit: no stops in " + std::string(path_base(path)) + ": " + why + "\n");
    begin();
}

void Adapter::begin() {
    SimRunning r;
    r.way = built_.way, r.dir = ask_.dir, r.command = built_.run, r.top = built_.top, r.design = &built_.design;
    r.output = [this](std::string_view s) { output(s, "stdout"); };
    sim_ = sim_driver(r);
    if (!built_.waves.empty()) ::unlink(built_.waves.c_str());  // (the last run's)
    std::string why;
    if (!sim_ || !sim_->start(&why)) {
        output("blit: " + why + "\n", "stderr");
        return end(1);
    }
    begun_ = true;
    resume(first_);
}

// ---------------------------------------------------------------- breakpoints

void Adapter::place(Break* b, const std::string& path) const {
    b->why.clear();
    b->site = built_.design.at(path, b->line, &b->why);
    if (b->site < 0)
        for (const auto& [f, why] : built_.left)
            if (f == path) b->why = "the simulation cannot stop in this file: " + why;
}

std::string break_json(i64 id, i64 site, const std::string& why, const ProbeDesign& d) {
    if (site < 0) return "{\"id\":" + num(id) + ",\"verified\":false,\"message\":" + json::quoted(why) + "}";
    return "{\"id\":" + num(id) + ",\"verified\":true,\"line\":" + num(d.sites[static_cast<size_t>(site)].line) + "}";
}

void Adapter::breaks_said() {
    for (const auto& [path, list] : breaks_)
        for (const Break& b : list) event("breakpoint", "{\"reason\":\"changed\",\"breakpoint\":" + break_json(b.id, b.site, b.why, built_.design) + "}");
}

void Adapter::resume(SimGo go) {
    step_ = {};
    if (stop_.at.scope.empty()) step_.go = go, step_.every = go != SimGo::kContinue;  // (from its beginning)
    else step_ = sim_step(built_.design, go, stop_);
    go_on();
}

// On to the breakpoints there are now, and to where the step goes.
void Adapter::go_on() {
    const ProbeDesign& d = built_.design;
    std::vector<bool> armed(d.sites.size(), false);
    for (const auto& [path, list] : breaks_)
        for (const Break& b : list)
            if (b.site >= 0)
                for (const u32 s : d.beside(static_cast<u32>(b.site))) armed[s] = true;
    for (const u32 s : step_.sites) armed[s] = true;
    held_ = false;
    frames_.clear(), refs_.clear(), lists_.clear();
    sim_->go(step_.every, armed);
}

// Held somewhere: for a breakpoint, a step that has got there, or neither (on again).
void Adapter::stopped(SimStop stop) {
    held_ = true;
    stop_ = std::move(stop);
    std::vector<i64> ids;
    for (auto& [path, list] : breaks_)
        for (Break& b : list)
            if (b.site >= 0 && std::ranges::contains(built_.design.beside(static_cast<u32>(b.site)), stop_.at.site) && hit(path, b)) ids.push_back(b.id);
    if (!ids.empty()) return hold("breakpoint", ids);
    if (pausing_) return hold("pause", {});
    const auto level = [&](const std::string& scope, const std::string& signal) {
        HdlBits v;
        return number(scope, signal, &v) ? static_cast<int>(v.low & 1) : -1;
    };
    if (sim_arrived(built_.design, step_, stop_, level)) return hold("step", {});
    go_on();
}

bool Adapter::hit(const std::string& path, Break& b) {
    if (!b.condition.empty()) {
        bool yes = false;
        std::string why;
        if (!holds(b.condition, &yes, &why)) {
            if (!std::exchange(b.said, true)) output("blit: the condition of the breakpoint at " + std::string(path_base(path)) + ":" + num(b.line) + " cannot be worked out: " + why + "\n", "stderr");
            return false;
        }
        if (!yes) return false;
    }
    ++b.count;
    if (!b.hits.empty() && b.count < std::strtoull(b.hits.c_str(), nullptr, 10)) return false;
    if (b.log.empty()) return true;
    std::string said;
    for (size_t i = 0; i < b.log.size();) {  // ("r is {r}")
        const size_t open = std::min(b.log.find('{', i), b.log.size()), shut = b.log.find('}', open);
        said += b.log.substr(i, shut == std::string::npos ? std::string::npos : open - i);
        if (shut == std::string::npos) break;
        std::string v, type, why;
        i64 r = 0;
        int n = 0;
        said += evaluate(b.log.substr(open + 1, shut - open - 1), stop_.at.scope, &v, &type, &r, &n, &why) ? v : "<" + why + ">";
        i = shut + 1;
    }
    output(said + "\n");
    return false;
}

void Adapter::hold(const char* reason, const std::vector<i64>& ids) {
    pausing_ = false;
    const i64 thread = thread_of(stop_.process());
    waves();
    std::string hits;
    for (const i64 id : ids) hits += (hits.empty() ? "" : ",") + num(id);
    event("stopped", "{\"reason\":\"" + std::string(reason) + "\",\"description\":" + json::quoted(std::string(reason) + " at " + sim_time_text(stop_.time, stop_.precision)) + ",\"threadId\":" + num(thread) +
                         ",\"allThreadsStopped\":true" + (hits.empty() ? std::string() : ",\"hitBreakpointIds\":[" + hits + "]") + "}");
}

// ---------------------------------------------------------------- the waves

// Told before each stop: the time, and the dump, written as far as here.
// GHDL's debugger writes none that can be read meanwhile: the same
// simulation is run beside it, as far as here, for its waves.
void Adapter::waves() {
    if (built_.rerun.empty()) sim_->flush();
    const bool there = built_.rerun.empty() && !built_.waves.empty() && fs_kind(built_.waves) == 1;
    const bool make = !built_.rerun.empty() && !built_.waves.empty();
    event("blitSimStopped", stop_told(stop_, there, make));
    if (!make) return;
    dirty_waves_ = true;
    if (dumping_.pid <= 0) dump();
}

// (making: the waves as far as the last stop are still to come, in an event of their own.)
std::string Adapter::stop_told(const SimStop& at, bool waves, bool making) const {
    return "{\"ps\":" + num(static_cast<i64>(sim_time_ps(at.time, at.precision))) + ",\"time\":" + json::quoted(sim_time_text(at.time, at.precision)) +
           ",\"instance\":" + json::quoted(at.at.scope) + ",\"waves\":" + json::quoted(waves ? built_.waves : std::string()) + ",\"making\":" + (making ? "true" : "false") + "}";
}

void Adapter::dump() {
    dirty_waves_ = false;
    dumped_ = stop_;
    std::string line = built_.rerun;
    if (ending_) line.resize(line.find(" --stop-time="));  // (all of it)
    // (To just before the time, whose changes are not all made yet: as the
    // other simulators' dumps are, which get a time's once it is over.)
    const std::pair<std::string_view, std::string> put[] = {{"{file}", sh_word(built_.waves + ".part")}, {"{time}", std::to_string(std::max<u64>(stop_.time, 2) - 1) + "fs"}};
    for (const auto& [what, with] : put)
        if (const size_t at = line.find(what); at != std::string::npos) line.replace(at, what.size(), with);
    ProcessSpec spec;
    spec.argv = {"/bin/sh", "-c", line};
    spec.out = Stdio::kNull, spec.err = Stdio::kNull, spec.group = true;
    if (std::string err; process_start(spec, &dumping_, &err)) return;
    dumping_.pid = -1;
    event("blitSimStopped", stop_told(dumped_, false, false));  // (none will come)
}

void Adapter::waves_done() {
    dumping_.pid = -1;
    const bool made = std::rename((built_.waves + ".part").c_str(), built_.waves.c_str()) == 0;
    event("blitSimStopped", stop_told(dumped_, made, !ending_ && dirty_waves_ && held_));
    if (ending_) return end(*std::exchange(ending_, {}));
    if (dirty_waves_ && held_) dump();
}

// The simulation has come to its end: GHDL's waves are made to there too.
void Adapter::finished(int status) {
    begun_ = false;
    if (built_.rerun.empty() || built_.waves.empty() || stop_.at.scope.empty()) return end(status);
    if (dumping_.pid > 0) {
        process_kill(dumping_, SIGTERM);
        (void)process_wait(dumping_.pid);
    }
    ending_ = status;
    dump();
    if (dumping_.pid <= 0) end(status);
}

void Adapter::end(int status) {
    if (over_) return;
    over_ = true;
    held_ = begun_ = false;
    event("exited", "{\"exitCode\":" + num(status) + "}");
    event("terminated");
}

// ---------------------------------------------------------------- what is shown

std::string Adapter::process_name(const SimPlace& p) const {
    const ProbeDesign& d = built_.design;
    return p.scope + ": " + d.owners[d.sites[p.site].owner].shown;
}

i64 Adapter::thread_of(const SimPlace& p) {
    const auto [it, fresh] = threads_.try_emplace({built_.design.sites[p.site].owner, p.scope}, static_cast<i64>(thread_places_.size()) + 1);
    if (fresh) thread_places_.push_back(p);
    else thread_places_[static_cast<size_t>(it->second) - 1] = p;
    return it->second;
}

// The instance a scope is, or the one a generate's block is in.
std::string Adapter::instance_of(std::string scope) const {
    for (std::string up; !(up = outer(scope)).empty(); scope = up) {
        const ProbeModule* m = built_.design.of(up, built_.top);
        const std::string last = scope.substr(up.size() + 1);
        if (!m || m->instance(last) || m->instance(last.substr(0, last.find_first_of("[(")))) break;
    }
    return scope;
}

std::vector<Adapter::Frame> Adapter::stack(i64 thread) {
    std::vector<Frame> out;
    if (thread < 1 || static_cast<size_t>(thread) > thread_places_.size()) return out;
    const ProbeDesign& d = built_.design;
    auto add = [&](const SimPlace& p) {
        const ProbeSite& s = d.sites[p.site];
        const ProbeOwner& o = d.owners[s.owner];
        out.push_back({o.sub() ? o.name : process_name(p), p.scope, s.file, s.line, p.site, false});
    };
    SimPlace process = thread_places_[static_cast<size_t>(thread) - 1];
    if (thread == thread_of(stop_.process())) {
        process = stop_.process();
        add(stop_.at);
        out.back().top = true;
        for (const SimPlace& p : stop_.from) add(p);
    } else {
        add(process);
    }
    // (The instances around it, each at the line that instances the one below.)
    for (std::string at = instance_of(process.scope), up; !(up = outer(at)).empty(); at = up) {
        u32 line = 0;
        up = instance_of(up);
        const ProbeModule* m = d.of(up, built_.top);
        (void)d.of(at, built_.top, &line);
        if (!m || !line) break;
        out.push_back({up + ": instance " + at.substr(up.size() + 1), up, m->file, line, -1, false});
    }
    return out;
}

const std::vector<SimObject>& Adapter::listed(const std::string& scope) {
    const auto it = lists_.find(scope);
    if (it != lists_.end()) return it->second;
    std::vector<SimObject> l = held_ ? sim_->list(scope) : std::vector<SimObject>();
    // (Those a simulator makes for itself, and blocks inside a process.)
    std::erase_if(l, [](const SimObject& o) { return o.name.starts_with("$ivl") || o.name.starts_with("$unm") || o.name.starts_with("unnamedblk") || o.name.starts_with("__V") || o.type == "vpiNamedBegin" || o.type == "vpiNamedFork"; });
    return lists_[scope] = std::move(l);
}

i64 Adapter::ref(Ref r) {
    refs_.push_back(std::move(r));
    return static_cast<i64>(refs_.size());
}

std::string Adapter::shown(const std::string& scope, const SimObject& o) const {
    std::string_view named;
    std::string type = o.type;
    if (const ProbeModule* m = built_.design.of(scope, built_.top)) {
        if (const auto t = m->types.find(o.name); t != m->types.end()) type = t->second;
        if (u64 v = 0; sim_value_number(o.value, &v)) named = built_.design.named(*m, o.name, v);
    }
    const bool is_signed = sim_signed_type(type) || (o.kind == SimObject::Kind::kParameter && o.size == 32);
    return sim_value_text(o.value, is_signed, named);
}

std::string Adapter::variable(const std::string& name, const std::string& value, const std::string& type, i64 r, int indexed, const std::string& path) const {
    return "{\"name\":" + json::quoted(name) + ",\"value\":" + json::quoted(value) + (type.empty() ? std::string() : ",\"type\":" + json::quoted(type)) +
           (path.empty() ? std::string() : ",\"evaluateName\":" + json::quoted(path)) + (indexed ? ",\"indexedVariables\":" + std::to_string(indexed) : std::string()) + ",\"variablesReference\":" + num(r) + "}";
}

std::string type_name(const SimObject& o) {
    using Kind = SimObject::Kind;
    if (o.kind == Kind::kInstance) return o.type.starts_with("vpi") ? "instance" : o.type;
    if (o.kind == Kind::kBlock) return "generate";
    std::string_view t = o.type;
    if (t.starts_with("vpi")) t.remove_prefix(3);
    if (t.ends_with("Var")) t.remove_suffix(3);
    std::string out;
    for (const char c : t) out += static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    if (out == "net" || out == "reg" || out == "logic") out = "logic";
    if (o.kind == Kind::kArray) return "array [" + std::to_string(o.left) + ":" + std::to_string(o.right) + "]";
    if (o.size > 1 && out == "logic") out += " [" + std::to_string(o.left) + ":" + std::to_string(o.right) + "]";
    return out;
}

std::string Adapter::variables(const Ref& r, i64 start, i64 count) {
    using Kind = SimObject::Kind;
    std::string out;
    auto add = [&](const std::string& v) { out += (out.empty() ? "" : ",") + v; };
    if (r.kind == Ref::Kind::kLocals) {
        for (const SimLocal& l : stop_.locals) {
            std::string type;
            const std::string value = local(l, &type);
            add(variable(l.name, sim_value_text(value, sim_signed_type(type), {}), type, 0, 0, l.name));
        }
        return out;
    }
    if (r.kind == Ref::Kind::kArray) {
        const int step = r.left <= r.right ? 1 : -1;
        const i64 n = std::min<i64>(count > 0 ? count : 100, r.size - start);
        i64 at = start;
        for (const SimObject& o : n > 0 ? sim_->elements(r.scope, static_cast<int>(start), static_cast<int>(n)) : std::vector<SimObject>()) {
            const std::string name = "[" + std::to_string(r.left + step * at++) + "]";
            add(variable(name, sim_value_text(o.value, sim_signed_type(o.type), {}), type_name(o), 0, 0, r.scope + name));
        }
        return out;
    }
    const std::string scope = r.scope;
    const ProbeModule* m = built_.design.of(scope, built_.top);
    const bool module = scope == instance_of(scope);
    auto port = [&](const std::string& n) -> const std::string* {
        if (m && module)
            for (const auto& [name, way] : m->ports)
                if (name == n) return &way;
        return nullptr;
    };
    const std::string in = scope.empty() ? std::string() : scope + ".";
    auto one = [&](const SimObject& o) {
        const std::string* way = port(o.name);
        const std::string type = (way ? *way + " " : std::string()) + (way && type_name(o) == *way ? std::string() : type_name(o));
        if (o.kind == Kind::kArray)
            add(variable(o.name, std::to_string(o.size) + " elements", type, ref({Ref::Kind::kArray, in + o.name, o.size, o.left, o.right}), o.size, in + o.name));
        else if (o.kind == Kind::kInstance || o.kind == Kind::kBlock)
            add(variable(o.name, "", type, ref({Ref::Kind::kInstance, in + o.name})));
        else
            add(variable(o.name, shown(scope, o), type, 0, 0, in + o.name));
    };
    const std::vector<SimObject> all = listed(scope);
    const bool whole = r.kind == Ref::Kind::kInstance;
    if (whole || r.kind == Ref::Kind::kPorts)
        for (const SimObject& o : all)
            if ((o.kind == Kind::kSignal || o.kind == Kind::kArray) && port(o.name)) one(o);
    if (whole || r.kind == Ref::Kind::kSignals)
        for (const SimObject& o : all)
            if ((o.kind == Kind::kSignal || o.kind == Kind::kArray) && !port(o.name)) one(o);
    if (whole || r.kind == Ref::Kind::kParameters)
        for (const SimObject& o : all)
            if (o.kind == Kind::kParameter) one(o);
    if (whole || r.kind == Ref::Kind::kInstances)
        for (const SimObject& o : all)
            if (o.kind == Kind::kInstance || o.kind == Kind::kBlock) one(o);
    return out;
}

// ---------------------------------------------------------------- names and expressions

// A local's value, as SimObject's is, and its type.
std::string Adapter::local(const SimLocal& l, std::string* type) const {
    if (built_.way != SimWay::kVpi && built_.way != SimWay::kDpi) return l.value;
    const std::vector<ProbeLocal>& known = built_.design.sites[stop_.at.site].locals;
    const auto k = std::ranges::find(known, l.name, &ProbeLocal::name);
    if (k != known.end()) *type = k->type;
    return (built_.way == SimWay::kVpi || k == known.end() || k->bits ? "b" : "t") + l.value;
}

// A signal of a scope or of one around it, else by its whole path.
bool Adapter::find(const std::string& scope, const std::string& name, SimObject* out, std::string* in) {
    for (std::string at = scope;; at = outer(at)) {
        const std::string path = at.empty() ? name : at + "." + name;
        if (sim_->value(path, out)) {
            *in = path.substr(0, path.size() - (name.size() - (name.rfind('.') + 1)));
            if (in->ends_with('.')) in->pop_back();
            // (An array is told of as one only in its scope's list.)
            if (!name.ends_with(']'))
                for (const SimObject& o : listed(*in))
                    if (o.name == out->name && o.kind != SimObject::Kind::kInstance) return *out = o, true;
            return true;
        }
        if (at.empty()) return false;
    }
}

// A name's value, with its width (a parameter's: a number, with none) and range.
bool Adapter::number(const std::string& scope, const std::string& name, HdlBits* out) {
    const auto read = [&](std::string_view is) { return is.starts_with('b') && out->read(is.substr(1)); };
    for (const SimLocal& l : stop_.locals)
        if (l.name == name) {
            std::string type;
            return read(local(l, &type));
        }
    SimObject o;
    std::string in;
    if (find(scope, name, &o, &in)) {
        const bool known = read(o.value);
        if (o.kind == SimObject::Kind::kParameter) out->width = 0;
        else if (o.kind == SimObject::Kind::kSignal && o.left != o.right && static_cast<u32>(std::abs(o.left - o.right)) + 1 == out->width) out->ranged = true, out->left = o.left, out->right = o.right;
        return known;
    }
    for (const ProbeModule& m : built_.design.modules)  // (an enumeration's value by its name)
        for (const auto& [type, values] : m.enums)
            for (const auto& [v, n] : values)
                if (n == name) return out->low = v, true;
    return false;
}

bool Adapter::evaluate(const std::string& given, const std::string& scope, std::string* value, std::string* type, i64* r, int* indexed, std::string* why) {
    std::string text = given;
    while (!text.empty() && text.back() == ' ') text.pop_back();
    while (!text.empty() && text.front() == ' ') text.erase(0, 1);
    if (scope == stop_.at.scope)
        for (const SimLocal& l : stop_.locals)
            if (l.name == text) {
                const std::string is = local(l, type);
                return *value = sim_value_text(is, sim_signed_type(*type), {}), true;
            }
    if (is_name(text)) {
        SimObject o;
        std::string in;
        if (find(scope, text, &o, &in)) {
            *type = type_name(o);
            if (o.kind == SimObject::Kind::kArray) *value = std::to_string(o.size) + " elements", *indexed = o.size, *r = ref({Ref::Kind::kArray, (in.empty() ? "" : in + ".") + o.name, o.size, o.left, o.right});
            else *value = shown(in, o);
            return true;
        }
    }
    if (sim_->expression(text, value, why)) return true;
    if (!why->empty()) return false;
    // (Worked out here. An element of an array is a name of its own to it.)
    std::vector<std::string> elements;
    std::string read;
    for (size_t i = 0; i < text.size();) {
        if (!name_char(text[i]) || (i && (name_char(text[i - 1]) || text[i - 1] == '\''))) {
            read += text[i++];
            continue;
        }
        size_t e = i;
        size_t shut = std::string::npos;
        bool inside = false;  // (an instance of an array, a generate's block: lane[1].u.r)
        for (;;) {
            while (e < text.size() && (name_char(text[e]) || text[e] == '.')) ++e;
            shut = e < text.size() && text[e] == '[' ? text.find(']', e) : std::string::npos;
            if (shut == std::string::npos || shut + 1 >= text.size() || text[shut + 1] != '.' || !std::all_of(text.begin() + static_cast<std::ptrdiff_t>(e) + 1, text.begin() + static_cast<std::ptrdiff_t>(shut), [](char c) { return c >= '0' && c <= '9'; })) break;
            e = shut + 1, inside = true;
        }
        SimObject o;
        std::string in;
        if (shut != std::string::npos && is_name(std::string_view(text).substr(i, shut + 1 - i)) && find(scope, text.substr(i, e - i), &o, &in) && o.kind == SimObject::Kind::kArray) {
            read += "blit_element_" + std::to_string(elements.size());
            elements.push_back(text.substr(i, shut + 1 - i));
            i = shut + 1;
        } else if (inside) {
            read += "blit_element_" + std::to_string(elements.size());
            elements.push_back(text.substr(i, e - i));
            i = e;
        } else {
            read += text.substr(i, e - i);
            i = e;
        }
    }
    HdlExpr x;
    if (!x.parse(read, why)) return false;
    std::string unknown;
    const auto lookup = [&](const std::string& n, HdlBits* v) {
        const std::string name = n.starts_with("blit_element_") ? elements[static_cast<size_t>(std::atoi(n.c_str() + 13))] : n;
        if (number(scope, name, v)) return true;
        SimObject o;
        std::string in;
        unknown = find(scope, name, &o, &in) ? name + " is " + shown(in, o) : "there is no " + name + " here";
        return false;
    };
    if (!x.selects_there(lookup, why)) return false;
    HdlBits v;
    if (!x.eval_bits(lookup, &v)) return *why = unknown.empty() ? "it has no value" : unknown, false;
    *value = v.text();
    if (v.more.empty() && v.low > 9) {
        char b[24];
        std::snprintf(b, sizeof b, " (0x%llx)", static_cast<unsigned long long>(v.low));
        *value += b;
    }
    return true;
}

// Whether a breakpoint's condition holds; one of a value with x or z in it does not.
bool Adapter::holds(const std::string& condition, bool* yes, std::string* why) {
    std::string value, type, in;
    *yes = false;
    if (HdlBits v; is_name(condition) && built_.way != SimWay::kGhdl) {
        if (number(stop_.at.scope, condition, &v)) return *yes = v.any(), true;
        if (SimObject o; find(stop_.at.scope, condition, &o, &in)) return true;
        return *why = "there is no " + condition + " here", false;
    }
    i64 r = 0;
    int n = 0;
    if (!evaluate(condition, stop_.at.scope, &value, &type, &r, &n, why)) return why->contains(" is ");
    if (built_.way == SimWay::kGhdl) *yes = value == "true" || value == "'1'";
    else *yes = value != "0";
    return true;
}

// ---------------------------------------------------------------- what is asked

void Adapter::request(const json::Value& req) {
    const std::string cmd(req["command"].str());
    const json::Value args = req["arguments"];
    if (cmd == "initialize") {
        respond(req, true,
                "{\"supportsConfigurationDoneRequest\":true,\"supportsConditionalBreakpoints\":true,\"supportsHitConditionalBreakpoints\":true,\"supportsLogPoints\":true,"
                "\"supportsEvaluateForHovers\":true,\"supportsTerminateRequest\":true}");
    } else if (cmd == "launch") {
        std::string why;
        if (!launch(args, &why)) return respond(req, false, {}, why);
        if (args["stopOnEntry"].boolean()) first_ = SimGo::kIn;
        respond(req, true);
        event("initialized");
    } else if (cmd == "setBreakpoints") {
        const std::string path(args["source"]["path"].str());
        std::vector<Break>& list = breaks_[path];
        const std::vector<Break> had = std::exchange(list, {});
        std::string body;
        for (const json::Value a : args["breakpoints"]) {
            Break b;
            b.id = next_break_++, b.line = static_cast<u32>(a["line"].integer());
            b.condition = a["condition"].str(), b.hits = a["hitCondition"].str(), b.log = a["logMessage"].str();
            place(&b, path);
            if (!b.hits.empty() && (b.hits.size() > 9 || !std::ranges::all_of(b.hits, [](char c) { return c >= '0' && c <= '9'; }))) b.site = -1, b.why = "a hit count is a number: it stops from that hit on";
            for (const Break& h : had)  // (its hits so far)
                if (h.line == b.line && h.hits == b.hits && h.condition == b.condition) b.count = h.count;
            body += (body.empty() ? "" : ",") + break_json(b.id, b.site, b.why, built_.design);
            list.push_back(std::move(b));
        }
        respond(req, true, "{\"breakpoints\":[" + body + "]}");
        if (begun_ && !held_) (void)sim_->pause();  // (held for a moment, to be told of them)
    } else if (cmd == "setExceptionBreakpoints" || cmd == "setFunctionBreakpoints" || cmd == "setInstructionBreakpoints") {
        respond(req, true, "{\"breakpoints\":[]}");
    } else if (cmd == "configurationDone") {
        respond(req, true);
        compile(false);
    } else if (cmd == "threads") {
        std::string body;
        size_t n = 0;
        auto add = [&](i64 id) {
            if (n++ < kMostThreads) body += (body.empty() ? "" : ",") + ("{\"id\":" + num(id) + ",\"name\":" + json::quoted(process_name(thread_places_[static_cast<size_t>(id) - 1])) + "}");
        };
        if (held_) {
            const i64 now = thread_of(stop_.process());
            std::set<i64> ids;
            for (const SimPlace& p : sim_->processes()) ids.insert(thread_of(p));
            (void)thread_of(stop_.process());  // (where it is, not where it began)
            add(now);
            for (const i64 id : ids)
                if (id != now) add(id);
        } else {
            for (size_t i = 0; i < thread_places_.size(); ++i) add(static_cast<i64>(i) + 1);
        }
        respond(req, true, "{\"threads\":[" + body + "]}");
    } else if (cmd == "stackTrace") {
        if (!held_) return respond(req, true, "{\"stackFrames\":[],\"totalFrames\":0}");
        std::string body;
        size_t n = 0;
        for (Frame& f : stack(args["threadId"].integer())) {
            const std::string& path = built_.design.files[f.file];
            body += (n++ ? "," : "") + ("{\"id\":" + num(static_cast<i64>(frames_.size()) + 1) + ",\"name\":" + json::quoted(f.name) + ",\"line\":" + num(f.line) + ",\"column\":" +
                                        num(f.site >= 0 ? built_.design.sites[static_cast<size_t>(f.site)].col : 1) + ",\"source\":{\"name\":" + json::quoted(path_base(path)) + ",\"path\":" + json::quoted(path) + "}}");
            frames_.push_back(std::move(f));
        }
        respond(req, true, "{\"stackFrames\":[" + body + "],\"totalFrames\":" + num(static_cast<i64>(n)) + "}");
    } else if (cmd == "scopes") {
        const i64 id = args["frameId"].integer();
        if (!held_ || id < 1 || static_cast<size_t>(id) > frames_.size()) return respond(req, true, "{\"scopes\":[]}");
        const Frame f = frames_[static_cast<size_t>(id) - 1];
        std::string body;
        auto add = [&](const std::string& name, Ref r, const char* hint = nullptr) {
            const std::string has = variables(r, 0, 0);
            if (has.empty()) return;
            body += (body.empty() ? "" : ",") + ("{\"name\":" + json::quoted(name) + (hint ? ",\"presentationHint\":\"" + std::string(hint) + "\"" : std::string()) + ",\"expensive\":false,\"variablesReference\":" + num(ref(std::move(r))) + "}");
        };
        if (f.top) add("Locals", {}, "locals");
        const std::string in = instance_of(f.scope);
        if (in != f.scope) add("Block " + f.scope.substr(in.size() + 1), {Ref::Kind::kInstance, f.scope});
        add("Ports", {Ref::Kind::kPorts, in});
        add("Signals", {Ref::Kind::kSignals, in}, f.top ? nullptr : "locals");
        add("Parameters", {Ref::Kind::kParameters, in});
        add("Instances", {Ref::Kind::kInstances, in});
        respond(req, true, "{\"scopes\":[" + body + "]}");
    } else if (cmd == "variables") {
        const i64 id = args["variablesReference"].integer();
        if (!held_ || id < 1 || static_cast<size_t>(id) > refs_.size()) return respond(req, true, "{\"variables\":[]}");
        const Ref r = refs_[static_cast<size_t>(id) - 1];
        respond(req, true, "{\"variables\":[" + variables(r, args["start"].integer(), args["count"].integer()) + "]}");
    } else if (cmd == "evaluate") {
        if (!held_) return respond(req, false, {}, "the simulation is not stopped");
        const i64 id = args["frameId"].integer();
        const std::string scope = id >= 1 && static_cast<size_t>(id) <= frames_.size() ? frames_[static_cast<size_t>(id) - 1].scope : stop_.at.scope;
        std::string value, type, why;
        i64 r = 0;
        int indexed = 0;
        if (!evaluate(std::string(args["expression"].str()), scope, &value, &type, &r, &indexed, &why)) return respond(req, false, {}, why);
        respond(req, true, "{\"result\":" + json::quoted(value) + (type.empty() ? std::string() : ",\"type\":" + json::quoted(type)) + (indexed ? ",\"indexedVariables\":" + num(indexed) : std::string()) +
                               ",\"variablesReference\":" + num(r) + "}");
    } else if (cmd == "continue" || cmd == "next" || cmd == "stepIn" || cmd == "stepOut" || cmd == "blitStepClock") {
        if (!held_) return respond(req, false, {}, "the simulation is not stopped");
        const SimGo go = cmd == "continue" ? SimGo::kContinue : cmd == "next" ? SimGo::kNext : cmd == "stepIn" ? SimGo::kIn : cmd == "stepOut" ? SimGo::kOut : SimGo::kClock;
        if (const std::string why = sim_step(built_.design, go, stop_).why; !why.empty()) return respond(req, false, {}, why);
        respond(req, true, cmd == "continue" ? "{\"allThreadsContinued\":true}" : "{}");
        resume(go);
    } else if (cmd == "pause") {
        if (making_ != Making::kNo) {  // (built, not begun yet: held at its first statement)
            first_ = SimGo::kIn, pausing_ = true;
            return respond(req, true);
        }
        if (!begun_ || held_) return respond(req, false, {}, "the simulation is not running");
        if (!sim_->pause()) return respond(req, false, {}, std::string(sim_tool_name(ask_.config.tool)) + " cannot be paused from outside: set a breakpoint instead");
        pausing_ = true;
        respond(req, true);
    } else if (cmd == "disconnect" || cmd == "terminate") {
        if (compiling_.pid > 0) process_kill(compiling_, SIGTERM);
        if (dumping_.pid > 0) process_kill(dumping_, SIGTERM);
        if (sim_) sim_->quit();
        respond(req, true);
        end(0);
        if (cmd == "disconnect") std::exit(0);
    } else {
        respond(req, false, {}, "not supported by the simulation's adapter: " + cmd);
    }
}

int Adapter::run() {
    ::signal(SIGPIPE, SIG_IGN);
    for (;;) {
        std::vector<pollfd> p = {{0, POLLIN, 0}};
        const bool sim = begun_ && !held_ && !over_;
        if (making_ != Making::kNo && compiling_.out >= 0) p.push_back({compiling_.out, POLLIN, 0});
        if (sim)
            for (const int fd : sim_->fds()) p.push_back({fd, POLLIN, 0});
        // (GHDL steps while it is heard: nothing to wait for but what it says.)
        const int n = ::poll(p.data(), static_cast<nfds_t>(p.size()), dumping_.pid > 0 ? 30 : 500);
        if (n < 0 && errno != EINTR) return 1;
        if (p[0].revents & (POLLIN | POLLHUP)) {
            char b[65536];
            const ssize_t k = ::read(0, b, sizeof b);
            if (k <= 0) {
                if (compiling_.pid > 0) process_kill(compiling_, SIGTERM);
                if (dumping_.pid > 0) process_kill(dumping_, SIGTERM);
                if (sim_) sim_->quit();
                return 0;
            }
            in_.append(b, static_cast<size_t>(k));
            for (;;) {
                const size_t head = in_.find("\r\n\r\n"), cl = in_.find("Content-Length:");
                if (head == std::string::npos) break;
                const size_t len = cl == std::string::npos || cl > head ? 0 : std::strtoull(in_.c_str() + cl + 15, nullptr, 10);
                if (in_.size() < head + 4 + len) break;
                json::Doc doc;
                const bool ok = doc.parse(in_.substr(head + 4, len));
                in_.erase(0, head + 4 + len);
                if (ok) request(doc.root());
            }
        }
        if (making_ != Making::kNo && compiling_.out >= 0 && p.size() > 1 && p[1].fd == compiling_.out && p[1].revents) {
            char b[65536];
            const ssize_t k = ::read(compiling_.out, b, sizeof b);
            if (k > 0) {
                log_.append(b, static_cast<size_t>(k));
            } else {
                ::close(compiling_.out);
                compiling_.out = -1;
                const int status = process_wait(compiling_.pid);
                compiling_.pid = -1;
                if (!over_) compiled(status);
            }
        }
        if (dumping_.pid > 0 && process_wait(dumping_.pid, 0) != kProcessRunning) waves_done();
        if (sim && begun_ && !held_ && !over_) {
            SimStop s;
            switch (sim_->hear(&s)) {
                case SimDriver::Heard::kNothing: break;
                case SimDriver::Heard::kStopped: stopped(std::move(s)); break;
                case SimDriver::Heard::kEnded: finished(sim_->status()); break;
            }
        }
    }
}

}  // namespace

int sim_dap_main() {
    Adapter a;
    return a.run();
}

}  // namespace blit
