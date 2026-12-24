#include "appqueues.hpp"

#include <algorithm>
#include <chrono>
#include <shared_mutex>
#include <thread>
#include <utility>

#include "appdiagramview.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "jobqueue.hpp"
#include "mainqueue.hpp"
#include "queuemeasure.hpp"
#include "queuemodel.hpp"
#include "strutil.hpp"
#include "traceview.hpp"
#include "wave.hpp"
#include "wavetabs.hpp"

namespace blit {

// A run to set beside a model: what is read of it, and the lanes it needs
// asked for first.
struct QueuesFeature::Run {
    std::string name;
    std::function<QueueMeasured(const QueueModel&, std::stop_token)> read;
    std::function<void(const QueueModel&)> want;
};

struct QueuesFeature::Shown {
    u64 rev = ~0ull;  // (the text's, as last worked out)
    u64 asked = 0, told = 0;
    std::shared_ptr<const Run> run;
    JobLane lane{"queues"};
};

namespace {

std::string text_in(const Doc& d) { return d.ed.buf.text(0, d.ed.buf.size()); }

QueueMeasured read_waves(const QueueModel& m, const Wave& w, u64 t0, u64 t1, std::stop_token stop) {
    std::vector<u32> lanes;
    {
        std::shared_lock lock(w.mu);
        lanes = queue_wave_lanes(m, w);
    }
    // (Those of another machine's dump: as long as more of them come.)
    const auto absent = [&] {
        std::shared_lock lock(w.mu);
        return std::ranges::count_if(lanes, [&](u32 l) { return l < w.absent.size() && w.absent[l]; });
    };
    auto left = absent();
    for (auto since = std::chrono::steady_clock::now(); left && !stop.stop_requested();) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        if (const auto now = absent(); now != left) left = now, since = std::chrono::steady_clock::now();
        else if (std::chrono::steady_clock::now() - since > std::chrono::seconds(30)) break;
    }
    if (left) {
        QueueMeasured r;
        return r.why = "Its signals did not come from the other machine", r;
    }
    std::shared_lock lock(w.mu);
    return queue_from_waves(m, w, t0, t1);
}

}  // namespace

QueuesFeature::QueuesFeature(DiagramViewFeature& tabs, BufferAccess& docs, PanelHost& panels, Status& status, LayoutAccess& layout, Workspace& workspace, HdlAccess& hdl, PerfAccess& perf, TaskRunner& tasks)
    : tabs_(tabs), docs_(docs), panels_(panels), status_(status), layout_(layout), workspace_(workspace), hdl_(hdl), perf_(perf), tasks_(tasks) {}
QueuesFeature::~QueuesFeature() = default;

// The text a picture is of (null: it is no model of queues, or its file is closed).
const Doc* QueuesFeature::text_of(const Doc& picture) {
    const Doc* const d = docs_.find_doc(tabs_.follows(picture));
    return d && queue_file(d->ed.path) ? d : nullptr;
}

void QueuesFeature::open() {
    const Doc* const front = docs_.front_doc();
    if (front && front->diagram && text_of(*front)) return (void)tabs_.beside();  // (from the picture, back to its text)
    if (front && front->has_own_text() && queue_file(front->ed.path)) return (void)tabs_.beside();
    status_.ask("Model queues in", "model.queues", [this](const std::string& typed) {
        if (typed.empty()) return;
        std::string path = typed;
        if (path[0] == '~') path = full_path(path);
        else if (path[0] != '/') path = workspace_.work_root() + "/" + path;
        if (!queue_file(path)) path += ".queues";
        const bool there = fs_kind(path) != 0;
        if (!docs_.open_file(path)) return;
        // (A new one begins with an example, not saved until it is.)
        if (Doc* const d = docs_.front_doc(); !there && d && d->ed.path == path && d->ed.buf.size() == 0 && !d->read_only) {
            d->ed.replace(0, 0, queue_starter(std::string(path_base(path.substr(0, path.rfind('.'))))));
            d->ed.move_to(0, false);
            if (workspace_.config().modal) docs_.vim_attach();
        }
        (void)tabs_.beside();
    });
}

// The runs there are to choose from, in the tabs open.
std::vector<QueuesFeature::Run> QueuesFeature::runs() {
    std::vector<Run> out;
    for (WaveView* v : hdl_.wave_views(false)) {
        const std::shared_ptr<const Wave> w = WaveTabs::dump(*v);
        if (!w) continue;
        const auto [t0, t1] = WaveTabs::stretch(*v);
        Run r;
        r.name = std::string(path_base(WaveTabs::path(*v)));
        {
            std::shared_lock lock(w->mu);
            r.name += ", " + w->time_text(t0) + " to " + w->time_text(t1);
        }
        r.read = [w, from = t0, to = t1](const QueueModel& m, std::stop_token stop) { return read_waves(m, *w, from, to, std::move(stop)); };
        r.want = [this, w](const QueueModel& m) {
            std::vector<u32> lanes;
            {
                std::shared_lock lock(w->mu);
                lanes = queue_wave_lanes(m, *w);
            }
            for (WaveView* now : hdl_.wave_views(false))
                if (WaveTabs::dump(*now) == w) WaveTabs::want(*now, lanes);
        };
        out.push_back(std::move(r));
    }
    for (const TraceOpen& t : perf_.traces_open()) {
        Run r;
        r.name = std::string(path_base(t.path)) + ", " + trace_time(t.t0) + " to " + trace_time(t.t1);
        r.read = [ix = t.ix, t0 = t.t0, t1 = t.t1](const QueueModel& m, std::stop_token) { return queue_from_trace(m, *ix, t0, t1); };
        out.push_back(std::move(r));
    }
    return out;
}

void QueuesFeature::measure() {
    // The picture in front, or the text's in front; else one that is open.
    u64 tab = 0;
    const Doc* const front = docs_.front_doc();
    if (front && front->diagram && text_of(*front)) tab = front->id;
    else if (front && front->has_own_text() && queue_file(front->ed.path)) tab = tabs_.beside();
    for (const Doc* d : docs_.open_docs())
        if (!tab && d->diagram && text_of(*d)) tab = d->id;
    if (!tab) return status_.notify("Open a queue model (.queues) first, or make one: Open the queue model", 1);
    std::vector<Run> all = runs();
    const bool had = shown_[tab].run != nullptr;
    if (all.empty() && !had) return status_.notify("Open the measured run first: its waves (.vcd, .fst) or a trace", 1);
    auto take = [this, tab, all](size_t k) {
        const auto it = shown_.find(tab);
        if (it == shown_.end()) return;
        it->second.run = k < all.size() ? std::make_shared<const Run>(all[k]) : nullptr;
        it->second.rev = ~0ull;  // (worked out again)
        layout_.tab_to_front(tab);
        status_.redraw();
    };
    if (all.size() == 1 && !had) return take(0);
    std::vector<std::string> names;
    for (const Run& r : all) names.push_back(r.name);
    if (had) names.push_back("None: the model alone");
    status_.choose("Beside the model", std::move(names), [take](int k) {
        if (k >= 0) take(static_cast<size_t>(k));
    });
}

void QueuesFeature::sync() {
    std::erase_if(shown_, [&](const auto& s) { return !panels_.tab_open(s.first); });
    for (const Doc* d : docs_.open_docs()) {
        if (!d->diagram) continue;
        const Doc* const text = text_of(*d);
        if (!text || text->loading) continue;
        Shown& s = shown_[d->id];
        if (s.rev != text->ed.revision()) work_out(d->id, s, *text);
    }
}

// Its answer and its run's numbers worked out on a worker, then drawn; what
// was drawn before stays until then.
void QueuesFeature::work_out(u64 tab, Shown& s, const Doc& text) {
    s.rev = text.ed.revision();
    const u64 n = ++s.asked;
    const std::string words = text_in(text), path = text.ed.path;
    if (s.run && s.run->want) s.run->want(queue_read(words));
    s.lane.post([this, tab, n, words, path, run = s.run, main = tasks_.main_queue().handle()](const CancelToken& token) {
        const QueueModel m = queue_read(words);
        const QueueAnswer a = queue_answer_kept(words, token.stop());
        QueueMeasured q;
        if (run && m.mistakes.empty()) q = run->read(m, token.stop()), q.name = run->name;
        if (token.cancelled()) return;
        main.post([this, tab, n, page = queue_page(std::string(path_base(path)), m, a, path, run ? &q : nullptr)]() mutable {
            const auto it = shown_.find(tab);
            if (it == shown_.end() || it->second.asked != n) return;  // (edited since)
            it->second.told = n;
            tabs_.again(tab, std::move(page));
        });
    });
}

bool QueuesFeature::busy() const {
    return std::ranges::any_of(shown_, [](const auto& s) { return s.second.told != s.second.asked; });
}

bool QueuesFeature::key(const SDL_KeyboardEvent& k) {
    if (k.key != SDLK_M || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT))) return false;
    const Doc* const front = docs_.front_doc();
    if (!front || !front->diagram || !text_of(*front)) return false;
    panels_.key_taken();
    measure();
    return true;
}

}  // namespace blit
