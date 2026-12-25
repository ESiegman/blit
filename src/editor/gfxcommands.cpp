#include "gfxcommands.hpp"

#include <algorithm>
#include <map>
#include <tuple>

namespace blit {

namespace {

constexpr const char* kArrow = " \xE2\x86\x92 ";
constexpr size_t kNodesMost = 4000;  // (each keeps which of the others are before it, a bit each)

// The kinds of work that a barrier tells apart.
enum : u32 { kGraphics = 1, kCompute = 2, kTransfer = 4, kRays = 8, kBuild = 16, kCpu = 32, kAll = 63 };

// A call that says what comes after what.
enum class Sync : u8 {
    kBarrier,    // what is before it of some kinds of work, before what is after it of others
    kSetEvent,   // an event signalled after some work
    kWaitEvent,  // and work that waits for it
    kSubmit,     // command buffers to a queue: the semaphores they wait for and signal
    kSignal,     // a queue signals a fence, a value
    kWait,       // and waits for it
    kIdle,       // the CPU waits for a queue, or all of them
    kTargets,    // draws go into other images from here
    kPop,        // a group's end
    kPassEnd,
};
struct SyncRule {
    std::string_view api, call;  // ("*" at its end: anything after)
    Sync what;
};
constexpr SyncRule kSyncs[] = {
    {"Vulkan", "vkCmdPipelineBarrier*", Sync::kBarrier},
    {"Vulkan", "vkCmdSetEvent*", Sync::kSetEvent},
    {"Vulkan", "vkCmdWaitEvents*", Sync::kWaitEvent},
    {"Vulkan", "vkQueueSubmit*", Sync::kSubmit},
    {"Vulkan", "vkQueueWaitIdle", Sync::kIdle},
    {"Vulkan", "vkDeviceWaitIdle", Sync::kIdle},
    {"Vulkan", "vkCmdEndDebugUtilsLabelEXT", Sync::kPop},
    {"Vulkan", "vkCmdDebugMarkerEndEXT", Sync::kPop},
    {"Vulkan", "vkCmdEndRender*", Sync::kPassEnd},
    {"D3D12", "ResourceBarrier", Sync::kBarrier},
    {"D3D12", "Barrier", Sync::kBarrier},
    {"D3D12", "ExecuteCommandLists", Sync::kSubmit},
    {"D3D12", "Signal", Sync::kSignal},
    {"D3D12", "Wait", Sync::kWait},
    {"D3D12", "OMSetRenderTargets", Sync::kTargets},
    {"D3D12", "PopMarker", Sync::kPop},
    {"D3D12", "EndEvent", Sync::kPop},
    {"D3D12", "EndRenderPass", Sync::kPassEnd},
};

// The kinds of work a stage's or a state's word is of. The first that is
// in it counts; `before`: as what is waited for, `after`: as what waits
// (the start of the pipe waited for is nothing, its end waiting neither).
struct StageWord {
    std::string_view word;
    u32 before, after;
};
constexpr StageWord kStages[] = {
    // Vulkan's stages.
    {"TOP_OF_PIPE", 0, kAll},
    {"BOTTOM_OF_PIPE", kAll, 0},
    {"ALL_GRAPHICS", kGraphics, kGraphics},
    {"ALL_COMMANDS", kAll, kAll},
    {"ALL_TRANSFER", kTransfer, kTransfer},
    {"PRE_RASTERIZATION", kGraphics, kGraphics},
    {"DRAW_INDIRECT", kGraphics | kCompute | kRays, kGraphics | kCompute | kRays},
    {"RAY_TRACING", kRays, kRays},
    {"ACCELERATION_STRUCTURE", kBuild, kBuild},
    {"COMPUTE", kCompute, kCompute},
    {"TRANSFER", kTransfer, kTransfer},
    {"HOST", kCpu, kCpu},
    // D3D12's states, and its enhanced barriers' stages.
    {"RAYTRACING_ACCELERATION", kBuild | kRays, kBuild | kRays},
    {"RAYTRACING", kRays, kRays},
    {"UNORDERED_ACCESS", kGraphics | kCompute | kRays, kGraphics | kCompute | kRays},
    {"NON_PIXEL_SHADER", kGraphics | kCompute | kRays, kGraphics | kCompute | kRays},
    {"PIXEL_SHADER", kGraphics, kGraphics},
    {"ALL_SHADER", kGraphics | kCompute | kRays, kGraphics | kCompute | kRays},
    {"NON_PIXEL_SHADING", kGraphics | kCompute | kRays, kGraphics | kCompute | kRays},
    {"PIXEL_SHADING", kGraphics, kGraphics},
    {"ALL_SHADING", kGraphics | kCompute | kRays, kGraphics | kCompute | kRays},
    {"INDIRECT", kGraphics | kCompute | kRays, kGraphics | kCompute | kRays},
    {"RESOLVE", kGraphics | kTransfer, kGraphics | kTransfer},
    {"COPY", kTransfer, kTransfer},
    {"BLIT", kTransfer, kTransfer},
    {"CLEAR", kTransfer, kTransfer},
    {"GENERIC_READ", kGraphics | kCompute | kRays | kTransfer, kGraphics | kCompute | kRays | kTransfer},
    {"RENDER_TARGET", kGraphics, kGraphics},
    {"DEPTH", kGraphics, kGraphics},
    {"COLOR_ATTACHMENT", kGraphics, kGraphics},
    {"FRAGMENT", kGraphics, kGraphics},
    {"VERTEX", kGraphics, kGraphics},
    {"INDEX", kGraphics, kGraphics},
    {"TESSELLATION", kGraphics, kGraphics},
    {"GEOMETRY", kGraphics, kGraphics},
    {"MESH", kGraphics, kGraphics},
    {"TASK", kGraphics, kGraphics},
    {"STREAM_OUT", kGraphics, kGraphics},
    {"TRANSFORM_FEEDBACK", kGraphics, kGraphics},
    {"DRAW", kGraphics, kGraphics},
};
u32 stages(std::string_view words, bool before) {
    u32 all = 0;
    for (size_t at = 0; at < words.size();) {
        const size_t end = std::min(words.find(" | ", at), words.size());
        const std::string_view w = words.substr(at, end - at);
        at = end + 3;
        if (w == "0" || w.ends_with("(0)") || w.ends_with("_NONE") || w.ends_with("_NONE_KHR")) continue;
        const auto* s = std::ranges::find_if(kStages, [&](const StageWord& k) { return w.find(k.word) != std::string_view::npos; });
        all |= s == std::end(kStages) ? kAll : before ? s->before : s->after;  // (one not known here: as if it were all)
    }
    return all;
}

// "colour attachment output" of VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, for people.
std::string plain(std::string_view words) {
    std::string out;
    for (size_t at = 0; at < words.size();) {
        const size_t end = std::min(words.find(" | ", at), words.size());
        std::string_view w = words.substr(at, end - at);
        at = end + 3;
        for (const std::string_view p : {"VK_PIPELINE_STAGE_2_", "VK_PIPELINE_STAGE_", "VK_IMAGE_LAYOUT_", "D3D12_RESOURCE_STATE_", "D3D12_BARRIER_SYNC_", "D3D12_BARRIER_LAYOUT_"})
            if (w.starts_with(p)) {
                w.remove_prefix(p.size());
                break;
            }
        for (const std::string_view e : {"_KHR", "_EXT", "_BIT", "_OPTIMAL"})
            if (w.ends_with(e)) w.remove_suffix(e.size());
        if (!out.empty()) out += ", ";
        for (const char c : w) out += c == '_' ? ' ' : c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    return out;
}

std::string_view bare(std::string_view name) {  // (without its class)
    const size_t c = name.rfind("::");
    return c == std::string_view::npos ? name : name.substr(c + 2);
}
const SyncRule* sync_of(std::string_view api, std::string_view call) {
    call = bare(call);
    for (const SyncRule& r : kSyncs)
        if (api == r.api && (r.call.ends_with('*') ? call.starts_with(r.call.substr(0, r.call.size() - 1)) : call == r.call)) return &r;
    return nullptr;
}

const GfxValue* any(const GfxValue& v, std::initializer_list<std::string_view> names) {
    for (const std::string_view n : names)
        if (const GfxValue* k = v.kid(n)) return k;
    return nullptr;
}

struct Maker {
    const GfxFrame& f;
    GpuGraph& g;

    // A node as its queue sees it: the work it does, the work it waits for
    // and the work that waits for it (a barrier's two sides; a pass can have them too).
    struct Entry {
        u32 node = 0;
        u32 does = 0, waits = 0, opens = 0;
    };
    std::map<u64, std::vector<Entry>> queues{};
    std::map<u64, int> queue_frames{};
    std::vector<std::vector<u64>> before{};  // of each node: those it is after, a bit each
    struct Commands {
        std::vector<int> frames;  // (its own, and the groups open in it)
    };
    std::vector<Commands> open{};
    u64 queue = 0;
    std::map<u64, std::vector<std::pair<u64, u32>>> signals{};  // a semaphore's or a fence's: the value, the node
    std::map<u64, u32> events_set{};
    std::vector<std::tuple<u32, u64, u64>> later{};  // (waits met before their signal: node, what, value)
    std::map<u64, std::string> pipelines{};                     // (by queue: the compute pipeline bound, if it has a name)
    int run = -1;                                             // (the node that draws outside a pass are put in)
    bool full = false;

    int frame() const { return open.empty() ? -1 : open.back().frames.back(); }

    bool after(u32 a, u32 b) const { return b / 64 < before[a].size() && (before[a][b / 64] >> (b % 64) & 1); }
    void edge(u32 from, u32 to) {
        if (from == to || after(to, from)) return;
        g.edges.push_back({from, to, {}});
        std::vector<u64>& own = before[to];
        const std::vector<u64>& theirs = before[from];
        own.resize(std::max({own.size(), theirs.size(), size_t{from} / 64 + 1}));
        for (size_t i = 0; i < theirs.size(); ++i) own[i] |= theirs[i];
        own[from / 64] |= u64{1} << (from % 64);
    }

    // A node put at its queue's end, after all there that it must wait for,
    // and after `these`.
    int add(GpuGraphNode n, u32 does, u32 waits, u32 opens, const std::vector<u32>& these = {}) {
        run = -1;
        if (g.nodes.size() >= kNodesMost) return full = true, -1;
        if (n.frame < 0) n.frame = frame();
        const u32 at = static_cast<u32>(g.nodes.size());
        g.nodes.push_back(std::move(n));
        before.emplace_back();
        for (const u32 t : these) edge(t, at);
        std::vector<Entry>& q = queues[queue];
        for (size_t k = q.size(); k-- > 0;) {
            const Entry& e = q[k];
            if ((e.opens & (does | waits)) || (e.does & waits)) edge(e.node, at);
        }
        q.push_back({at, does, waits, opens});
        return static_cast<int>(at);
    }

    // Each barrier in a call: its two sides' words, what it is on.
    void sides(const GfxValue& v, std::string* from, std::string* to, std::vector<std::pair<std::string, std::string>>* on) {
        const GfxValue* a = any(v, {"srcStageMask", "SyncBefore"});
        const GfxValue* b = any(v, {"dstStageMask", "destStageMask", "SyncAfter"});
        const GfxValue *x = any(v, {"StateBefore"}), *y = any(v, {"StateAfter"});
        auto join = [](std::string* s, std::string_view w) {
            for (size_t at = 0; at < w.size();) {
                const size_t end = std::min(w.find(" | ", at), w.size());
                const std::string one(w.substr(at, end - at));
                if ((" | " + *s + " | ").find(" | " + one + " | ") == std::string::npos) *s += (s->empty() ? "" : " | ") + one;
                at = end + 3;
            }
        };
        auto word = [](const GfxValue& k) { return k.text.empty() ? k.line() : k.text; };
        if (a && b) join(from, word(*a)), join(to, word(*b));
        if (x && y) join(from, word(*x)), join(to, word(*y));
        if (const GfxValue* t = v.kid("Type"); t && t->text.find("BARRIER_TYPE_UAV") != std::string::npos) join(from, "D3D12_RESOURCE_STATE_UNORDERED_ACCESS"), join(to, "D3D12_RESOURCE_STATE_UNORDERED_ACCESS");
        if (const GfxValue* r = any(v, {"image", "buffer", "pResource"}); r && r->u) {
            std::string said;
            const GfxValue *p = any(v, {"oldLayout", "LayoutBefore", "StateBefore"}), *n = any(v, {"newLayout", "LayoutAfter", "StateAfter"});
            if (p && n && p->text != n->text) said = plain(p->text) + kArrow + plain(n->text);
            on->push_back({f.name_of(r->u), said});
        }
        for (const GfxValue& k : v.kids) sides(k, from, to, on);
    }

    void barrier(const GfxValue& v, const char* name, GpuGraphNode n, const std::vector<u32>& after_these) {
        std::string from, to;
        std::vector<std::pair<std::string, std::string>> on;
        sides(v, &from, &to, &on);
        n.op = GpuOp::kWait;
        n.name = name;
        n.what = plain(from) + kArrow + plain(to);
        for (size_t k = 0; k < on.size() && k < 4; ++k) n.fields.push_back(on[k]);
        if (on.size() > 4) n.fields.push_back({"and", std::to_string(on.size() - 4) + " more"});
        const u32 waits = stages(from, true), opens = stages(to, false);
        // Barriers one after another are one, to the GPU too.
        std::vector<Entry>& q = queues[queue];
        if (after_these.empty() && !q.empty() && q.back().waits == waits && q.back().opens == opens && !q.back().does && g.nodes[q.back().node].name == name && g.nodes[q.back().node].frame == frame()) {
            GpuGraphNode& had = g.nodes[q.back().node];
            had.fields.insert(had.fields.end(), n.fields.begin(), n.fields.end());
            return;
        }
        add(std::move(n), 0, after_these.empty() ? waits : 0, opens, after_these);
    }

    void signal(u64 what, u64 value) {
        GpuGraphNode n;
        n.op = GpuOp::kWait;
        n.name = "Signal " + f.name_of(what);
        if (value) n.what = "value " + std::to_string(value);
        if (const int at = add(std::move(n), 0, kAll, 0); at >= 0) signals[what].push_back({value, static_cast<u32>(at)});
    }
    // What a wait is for: a semaphore's last signal, a value's first that reaches it.
    std::vector<u32> signal_of(u64 what, u64 value) const {
        const auto had = signals.find(what);
        if (had == signals.end()) return {};
        const auto s = value ? std::ranges::find_if(had->second, [&](const auto& x) { return x.first >= value; }) : had->second.end() - 1;
        return s == had->second.end() ? std::vector<u32>{} : std::vector<u32>{s->second};
    }
    void wait(u64 what, u64 value, const std::string& stage) {
        GpuGraphNode n;
        n.op = GpuOp::kWait;
        n.name = "Wait for " + f.name_of(what);
        if (value) n.what = "value " + std::to_string(value);
        if (!stage.empty()) n.what += (n.what.empty() ? "before " : ", before ") + plain(stage);
        const std::vector<u32> by = signal_of(what, value);
        const int at = add(std::move(n), 0, 0, stage.empty() ? u32{kAll} : stages(stage, false), by);
        if (at >= 0 && by.empty()) later.push_back({static_cast<u32>(at), what, value});
    }

    static std::string stage_word(const GfxValue* v) { return !v ? std::string() : v->text.empty() ? v->line() : v->text; }

    void submit(const GfxValue& v, bool signals_now) {
        // (vkQueueSubmit's pSubmits, vkQueueSubmit2's: each its semaphores.)
        const GfxValue* all = v.kid("pSubmits");
        if (!all) return;
        for (const GfxValue& s : all->kids) {
            if (const GfxValue* w = s.kid(signals_now ? "pSignalSemaphores" : "pWaitSemaphores"))
                for (size_t k = 0; k < w->kids.size(); ++k) {
                    const GfxValue* mask = s.at("pWaitDstStageMask." + std::to_string(k));
                    if (signals_now) signal(w->kids[k].u, 0);
                    else wait(w->kids[k].u, 0, stage_word(mask));
                }
            if (const GfxValue* w = s.kid(signals_now ? "pSignalSemaphoreInfos" : "pWaitSemaphoreInfos"))
                for (const GfxValue& i : w->kids) {
                    if (signals_now) signal(i.num("semaphore"), i.num("value"));
                    else wait(i.num("semaphore"), i.num("value"), stage_word(i.kid("stageMask")));
                }
        }
    }

    // A render pass's own dependencies on what is outside it.
    void pass_sides(u32 call, u32* waits, u32* opens) const {
        GfxValue begin, made;
        std::string why;
        if (!f.of->read(f.order[call], &begin, &why)) return;
        const auto r = f.resources.find(begin.num("RenderPassBegin.renderPass"));
        if (r == f.resources.end() || r->second.made == ~0u || !f.of->read(r->second.made, &made, &why)) return;
        const GfxValue* deps = made.at("CreateInfo.pDependencies");
        if (!deps) return;
        for (const GfxValue& d : deps->kids) {
            const u64 outside = 0xFFFFFFFF;
            if (d.num("srcSubpass") == outside) *waits |= stages(stage_word(d.kid("srcStageMask")), true);
            if (d.num("dstSubpass") == outside) *opens |= stages(stage_word(any(d, {"dstStageMask", "destStageMask"})), false);
        }
    }

    // Draws outside a pass, into the same images with nothing between them,
    // are one node; so are the clears of those images.
    struct Run {
        size_t draws = 0, clears = 0;
        std::string first;
    } drawn{};
    void draw(const GfxEvent& e, u32 event) {
        if (run < 0) {
            GpuGraphNode n;
            n.op = GpuOp::kDraw;
            n.event = event;
            drawn = {};
            run = add(std::move(n), kGraphics, 0, 0);
            if (run < 0) return;
        }
        ++(e.what == GfxWhat::kClear ? drawn.clears : drawn.draws);
        if (e.what != GfxWhat::kClear && drawn.draws == 1) drawn.first = e.about, g.nodes[static_cast<size_t>(run)].event = event;
        GpuGraphNode& n = g.nodes[static_cast<size_t>(run)];
        n.name = !drawn.draws ? "Clear" : drawn.draws == 1 ? "Draw" : "Draws";
        n.what = drawn.draws == 1 ? drawn.first : drawn.draws ? std::to_string(drawn.draws) + " draws" : drawn.clears == 1 ? e.about : std::to_string(drawn.clears) + " clears";
        if (drawn.clears && drawn.draws) n.what += (n.what.empty() ? "" : ", ") + fold_counted(drawn.clears, "clear", "clears");
    }

    // A pass: one node, whatever is in it.
    int pass_groups = -1;  // (in a pass: the groups opened in it; -1: in none)
    void event(u32 which, u32 i) {
        const GfxEvent& e = f.events[which];
        if (e.what == GfxWhat::kGroup) {
            if (pass_groups >= 0) {
                ++pass_groups;
            } else {
                g.frames.push_back({e.name, frame()});
                if (!open.empty()) open.back().frames.push_back(static_cast<int>(g.frames.size()) - 1);
                run = -1;
            }
            return;
        }
        if (pass_groups >= 0 || e.what == GfxWhat::kMarker || e.what == GfxWhat::kCommands) return;
        GpuGraphNode n;
        n.name = std::string(bare(e.name)), n.what = e.about, n.event = which;
        const std::string_view call = bare(f.of->calls[f.order[i]].name);
        const bool d3d = f.of->api.starts_with("D3D");
        switch (e.what) {
            case GfxWhat::kPass: {
                u32 waits = 0, opens = 0;
                pass_sides(i, &waits, &opens);
                n.op = GpuOp::kDraw;
                add(std::move(n), kGraphics, waits, opens);
                pass_groups = 0;
                return;
            }
            case GfxWhat::kDraw: return draw(e, which);
            case GfxWhat::kDispatch: {
                n.op = GpuOp::kKernel;
                const bool rays = call.find("Ray") != std::string_view::npos && call.find("Accel") == std::string_view::npos, builds = call.find("Accel") != std::string_view::npos;
                if (!rays && !builds) {
                    const auto p = pipelines.find(queue);
                    n.name = p != pipelines.end() && !p->second.empty() ? p->second : "Dispatch";
                }
                add(std::move(n), rays ? kRays : builds ? kBuild : kCompute, 0, 0);
                return;
            }
            case GfxWhat::kClear: {
                if (d3d && (call == "ClearRenderTargetView" || call == "ClearDepthStencilView")) return draw(e, which);
                n.op = GpuOp::kFill;
                add(std::move(n), d3d ? kCompute : kTransfer, 0, 0);
                return;
            }
            case GfxWhat::kCopy:
                n.op = GpuOp::kCopy;
                add(std::move(n), kTransfer, 0, 0);
                return;
            case GfxWhat::kPresent: {
                n.op = GpuOp::kOther;
                n.name = "Present";
                GfxValue v;
                std::string why;
                f.of->read(f.order[i], &v, &why);
                if (const u64 q = v.num("queue")) on_queue(q);
                std::vector<u32> after_these;
                if (const GfxValue* w = v.at("PresentInfo.pWaitSemaphores"))
                    for (const GfxValue& k : w->kids)
                        if (const auto had = signals.find(k.u); had != signals.end()) after_these.push_back(had->second.back().second);
                add(std::move(n), kAll, after_these.empty() ? u32{kAll} : 0, 0, after_these);
                return;
            }
            default: return;
        }
    }

    // What is given to a queue from here on, but for what is in a command buffer, is in the queue's own frame.
    void on_queue(u64 q) {
        if (q == queue && !open.empty()) return;
        queue = q;
        run = -1;
        const auto [it, fresh] = queue_frames.try_emplace(q, static_cast<int>(g.frames.size()));
        if (fresh) g.frames.push_back({q ? f.name_of(q) : "Queue", -1});
        open = {{{it->second}}};
    }

    void sync(const SyncRule& r, u32 i) {
        if (r.what == Sync::kPassEnd) return pass_groups = -1, void();
        if (r.what == Sync::kPop) {
            if (pass_groups > 0) --pass_groups;
            else if (pass_groups < 0 && !open.empty() && open.back().frames.size() > 1) open.back().frames.pop_back(), run = -1;
            return;
        }
        if (r.what == Sync::kTargets) return run = -1, void();
        if (pass_groups >= 0) return;  // (a barrier in a pass is between its own draws)
        GfxValue v;
        std::string why;
        f.of->read(f.order[i], &v, &why);
        if (const GfxValue* q = any(v, {"queue", "pQueue"}); q && r.what != Sync::kSubmit) on_queue(q->u);
        switch (r.what) {
            case Sync::kBarrier: return barrier(v, "Barrier", {}, {});
            case Sync::kSetEvent: {
                GpuGraphNode n;
                n.op = GpuOp::kWait;
                n.name = "Set " + f.name_of(v.num("event"));
                std::string from, to;
                std::vector<std::pair<std::string, std::string>> on;
                sides(v, &from, &to, &on);
                if (from.empty()) from = stage_word(v.kid("stageMask"));
                n.what = "after " + plain(from);
                if (const int at = add(std::move(n), 0, stages(from, true), 0); at >= 0) events_set[v.num("event")] = static_cast<u32>(at);
                return;
            }
            case Sync::kWaitEvent: {
                std::vector<u32> set;
                if (const GfxValue* all = v.kid("pEvents"))
                    for (const GfxValue& e : all->kids)
                        if (const auto had = events_set.find(e.u); had != events_set.end()) set.push_back(had->second);
                return barrier(v, "Wait for events", {}, set);
            }
            case Sync::kSignal: return signal(v.num("pFence"), v.num("Value"));
            case Sync::kWait: return wait(v.num("pFence"), v.num("Value"), {});
            case Sync::kIdle: {
                const bool all = !v.kid("queue");
                if (all ? std::ranges::all_of(queues, [](const auto& q) { return q.second.empty(); }) : queues[queue].empty()) return;
                GpuGraphNode n;
                n.op = GpuOp::kHost;
                n.name = all ? "The CPU waits for the GPU" : "The CPU waits for the queue";
                const int at = add(std::move(n), 0, kAll, kAll);
                if (at < 0 || !all) return;
                for (auto& [id, q] : queues) {
                    if (id == queue) continue;
                    for (size_t k = q.size(); k-- > 0;) edge(q[k].node, static_cast<u32>(at));
                    q.push_back({static_cast<u32>(at), 0, kAll, kAll});
                }
                return;
            }
            default: return;
        }
    }

    size_t ev = 0;  // (the next event)
    // The calls of one list from `i` on, and of those done in it: up to the call after its last.
    u32 list(u32 i, u32 scope, u32 own) {
        while (i < f.order.size() && !full) {
            if (f.scope[i] != scope) {
                const bool starts = f.scope[i] == i && ev < f.events.size() && f.events[ev].at == i && f.events[ev].what == GfxWhat::kCommands;
                if (!starts || (own != ~0u && f.events[ev].parent < static_cast<i32>(own))) return i;
                i = commands(i);
                continue;
            }
            for (; ev < f.events.size() && f.events[ev].at == i; ++ev) event(static_cast<u32>(ev), i);
            const std::string_view name = f.of->calls[f.order[i]].name;
            const SyncRule* r = sync_of(f.of->api, name);
            if (own != ~0u && bare(name) == (f.of->api == "Vulkan" ? "vkCmdBindPipeline" : "SetPipelineState")) {
                GfxValue v;
                std::string why;
                f.of->read(f.order[i], &v, &why);
                const u64 p = any(v, {"pipeline", "pPipelineState", "pInitialState"}) ? any(v, {"pipeline", "pPipelineState", "pInitialState"})->u : 0;
                const auto named = f.resources.find(p);
                if (v.word("pipelineBindPoint").find("GRAPHICS") == std::string::npos) pipelines[queue] = named == f.resources.end() ? std::string() : named->second.name;
            }
            if (!r || r->what != Sync::kSubmit) {
                if (r) sync(*r, i);
                ++i;
                continue;
            }
            // Command buffers given to a queue: what they wait for, themselves, what they signal.
            GfxValue v;
            std::string why;
            f.of->read(f.order[i], &v, &why);
            const GfxValue* q = any(v, {"queue", "pQueue"});
            on_queue(q ? q->u : 0);
            submit(v, false);
            ++i;
            while (i < f.order.size() && !full && f.scope[i] == i && ev < f.events.size() && f.events[ev].at == i && f.events[ev].what == GfxWhat::kCommands) i = commands(i);
            submit(v, true);
        }
        return i;
    }
    u32 commands(u32 i) {
        const u32 own = static_cast<u32>(ev++);
        const bool in_pass = pass_groups >= 0;
        if (!in_pass) {
            run = -1;
            g.frames.push_back({f.events[own].name, frame()});
            open.push_back({{static_cast<int>(g.frames.size()) - 1}});
        }
        i = list(i, i, own);
        if (!in_pass) open.pop_back(), run = -1, pass_groups = -1;
        return i;
    }

    void make() {
        list(0, 0, ~0u);
        // What was waited for before it was signalled, or signalled elsewhere.
        for (const auto& [node, what, value] : later)
            if (const std::vector<u32> by = signal_of(what, value); !by.empty()) edge(by[0], node);
            else g.nodes[node].fields.push_back({"signalled", "outside the frame"});
        // One queue needs no frame of its own.
        if (queue_frames.size() == 1) {
            const int q = queue_frames.begin()->second;
            for (FoldFrame& x : g.frames)
                if (x.parent == q) x.parent = -1;
            for (GpuGraphNode& n : g.nodes)
                if (n.frame == q) n.frame = -1;
        }
        if (full) g.note = "Only the first " + std::to_string(kNodesMost) + " operations of the frame are drawn.";
    }
};

}  // namespace

bool gfx_command_graph(const GfxFrame& f, GpuGraph* out, std::string* why) {
    *out = {};
    if (f.of->api != "Vulkan" && f.of->api != "D3D12") return *why = (f.of->api.empty() ? std::string("This API") : f.of->api == "D3D11" ? std::string("Direct3D 11") : f.of->api) + " has no command buffers: the driver decides what waits for what.", false;
    if (!f.of->described()) return *why = "This capture's calls cannot be read without RenderDoc: export it as XML (renderdoccmd convert -c zip.xml).", false;
    out->api = f.of->api == "D3D12" ? "Direct3D 12" : f.of->api;
    out->kind = "command buffers";
    out->parts.push_back({"The frame's command buffers"});
    Maker m{f, *out};
    m.make();
    if (out->nodes.empty()) return *why = "No command buffer was given to the GPU in this frame.", false;
    return true;
}

}  // namespace blit
