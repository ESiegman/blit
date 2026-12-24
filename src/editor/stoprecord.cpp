#include "stoprecord.hpp"

#include <algorithm>
#include <deque>
#include <memory>
#include <utility>

#include "debugger.hpp"
#include "json.hpp"

namespace blit {

namespace {

// How much is asked for: enough to see what happened, not every element of
// every table, over a slow probe.
constexpr size_t kThreads = 64, kFrames = 64, kFramesOther = 16;
constexpr size_t kFramesRead = 16, kFramesReadOther = 3;  // (whose variables are read)
constexpr int kDeep = 4, kDeepOther = 2;
constexpr size_t kMembers = 200, kValues = 6000, kFrameValues = 1200;
constexpr u64 kLongestNs = 30'000'000'000;

// One question at a time, each one's answer saying what is asked next.
class Recorder : public std::enable_shared_from_this<Recorder> {
public:
    Recorder(Debugger& dbg, StopRecord start, std::function<void(StopRecord)> then) : dbg_(dbg), out_(std::move(start)), then_(std::move(then)) {}

    // (No answer came and none will, the session ended: with what there is.)
    ~Recorder() {
        if (then_) out_.cut = true, then_(std::move(out_));
    }
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    void go() {
        until_ = now_ns() + kLongestNs;
        stops_ = dbg_.debug_stops();
        ask("threads", "{}", [this](bool ok, const json::Value& b) {
            if (ok)
                for (const json::Value t : b["threads"]) out_.threads.push_back({t["id"].integer(), std::string(t["name"].str()), {}, false});
            if (out_.threads.empty()) out_.threads.push_back({out_.thread, {}, {}, false});
            std::ranges::stable_partition(out_.threads, [this](const StopThread& t) { return t.id == out_.thread; });
            if (out_.threads.size() > kThreads) out_.threads.resize(kThreads), out_.cut = true;
            for (size_t i = 0; i < out_.threads.size(); ++i) todo_.push_back([this, i] { stack(i); });
        });
    }

private:
    void ask(const std::string& command, const std::string& args, std::function<void(bool, const json::Value&)> got) {
        dbg_.debug_request(command, args, [self = shared_from_this(), got = std::move(got)](bool ok, const json::Value& body) {
            got(ok, body);
            self->next();
        });
    }
    void next() {
        if (dbg_.debug_stops() != stops_ || !dbg_.debug_stopped() || now_ns() > until_) out_.cut |= !todo_.empty(), todo_.clear();
        if (todo_.empty()) {
            if (then_) std::exchange(then_, {})(std::move(out_));
            return;
        }
        const std::function<void()> f = std::move(todo_.front());
        todo_.pop_front();
        f();
    }
    // What comes of an answer is asked before what was waiting: a frame whole, then the next.
    void first(std::vector<std::function<void()>> more) { todo_.insert(todo_.begin(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end())); }

    void stack(size_t i) {
        const size_t levels = i == 0 ? kFrames : kFramesOther;
        ask("stackTrace", "{\"threadId\":" + std::to_string(out_.threads[i].id) + ",\"startFrame\":0,\"levels\":" + std::to_string(levels) + "}", [this, i, levels](bool ok, const json::Value& b) {
            if (!ok) return;
            StopThread& t = out_.threads[i];
            std::vector<std::function<void()>> more;
            for (const json::Value f : b["stackFrames"]) {
                if (t.frames.size() >= levels) break;
                const size_t at = t.frames.size();
                t.frames.push_back({std::string(f["name"].str()), std::string(f["source"]["path"].str()), {}, static_cast<u32>(f["line"].integer()),
                                    std::strtoull(std::string(f["instructionPointerReference"].str()).c_str(), nullptr, 0), {}});
                if (at < (i == 0 ? kFramesRead : kFramesReadOther)) more.push_back([this, i, at, id = f["id"].integer()] { scopes(i, at, id); });
            }
            t.more = b["totalFrames"].integer() > static_cast<i64>(t.frames.size()) || t.frames.size() >= levels;
            first(std::move(more));
        });
    }

    void scopes(size_t i, size_t at, i64 id) {
        frame_values_ = 0;
        ask("scopes", "{\"frameId\":" + std::to_string(id) + "}", [this, i, at](bool ok, const json::Value& b) {
            if (!ok) return;
            std::vector<std::function<void()>> more;
            for (const json::Value s : b["scopes"]) {
                StopScope sc{std::string(s["name"].str()), std::string(s["presentationHint"].str()), {}};
                const bool regs = sc.hint == "registers" || sc.name.find("Register") != std::string::npos;
                if (regs) sc.hint = "registers";
                if (regs && at > 0) continue;  // (the top frame's alone: the others' are the debugger's reckoning)
                // (The program's globals, once, and shallow.)
                const bool globals = !regs && sc.name.find("lobal") != std::string::npos;
                if (globals && (i > 0 || at > 0)) continue;
                const size_t n = frame(i, at).scopes.size();
                frame(i, at).scopes.push_back(std::move(sc));
                const int deep = regs || globals ? 2 : i == 0 ? kDeep : kDeepOther;
                more.push_back([this, i, at, n, deep, ref = s["variablesReference"].integer(), named = s["namedVariables"].integer(), indexed = s["indexedVariables"].integer()] {
                    members([this, i, at, n]() -> std::vector<StopVar>& { return frame(i, at).scopes[n].vars; }, [] {}, ref, named, indexed, -1, 0, deep);
                });
            }
            first(std::move(more));
        });
    }

    StopFrame& frame(size_t i, size_t at) { return out_.threads[i].frames[at]; }

    // A reference's members put in `to()` (said anew each time: the vectors
    // they are in move as they grow), theirs asked for after.
    void members(const std::function<std::vector<StopVar>&()>& to, const std::function<void()>& none, i64 ref, i64 named, i64 indexed, i64 start, i64 count, int deep) {
        if (ref <= 0) return next();
        if (values_ >= kValues || frame_values_ >= kFrameValues) return out_.cut = true, none(), next();
        dbg_.debug_variables(
            ref, named,
            [this, self = shared_from_this(), to, deep](std::vector<DebugVar> vars) {
                std::vector<StopVar>& in = to();
                std::vector<std::function<void()>> more;
                for (const DebugVar& v : vars) {
                    if (in.size() >= kMembers) {
                        out_.cut = true;
                        break;
                    }
                    ++values_, ++frame_values_;
                    const size_t k = in.size();
                    in.push_back({v.name, v.value, v.type, v.expr.empty() ? v.name : v.expr, 0, {}});
                    const bool row = v.chunk >= 0;  // (a row of an array's elements: the first alone is read)
                    if (v.ref <= 0) continue;
                    if (deep <= 1 || (row && v.chunk > 0)) {
                        in.back().more = row ? v.chunk_count : v.named + v.indexed ? v.named + v.indexed : -1;
                        continue;
                    }
                    const std::function<StopVar&()> var = [to, k]() -> StopVar& { return to()[k]; };
                    more.push_back([this, var, v, row, deep] {
                        members([var]() -> std::vector<StopVar>& { return var().in; }, [var] { var().more = -1; }, v.ref, row ? 0 : v.named, row ? 0 : v.indexed, row ? v.chunk : -1, row ? v.chunk_count : 0,
                                deep - 1);
                    });
                }
                first(std::move(more));
                next();
            },
            indexed, start, count);
        // (No session any more: nothing will answer.)
        if (!dbg_.debug_stopped()) out_.cut = true, todo_.clear(), next();
    }

    Debugger& dbg_;
    StopRecord out_;
    std::function<void(StopRecord)> then_;
    std::deque<std::function<void()>> todo_;
    size_t values_ = 0, frame_values_ = 0;
    u64 until_ = 0, stops_ = 0;
};

}  // namespace

void stop_record(Debugger& dbg, StopRecord start, std::function<void(StopRecord)> then) {
    std::make_shared<Recorder>(dbg, std::move(start), std::move(then))->go();
}

}  // namespace blit
