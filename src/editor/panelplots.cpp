// The plots in plugins' panels, made pictures on a worker (panelplots.hpp).
#include "panelplots.hpp"

#include <algorithm>
#include <cstring>

#include "render.hpp"
#include "wake.hpp"

namespace blit {

namespace {
bool same(const ChartLooks& a, const ChartLooks& b) {
    return a.density == b.density && a.size == b.size && a.font_index == b.font_index && a.font_path == b.font_path && std::memcmp(&a.pal, &b.pal, sizeof a.pal) == 0;
}
}  // namespace

PanelPlots::Shown PanelPlots::at(Renderer& gpu, const std::string& panel, u32 row, const std::shared_ptr<const NumPlot>& what, int w, int h, const ChartLooks& looks) {
    if (!what || w <= 0 || h <= 0) return {};
    const Place place{panel, row};
    Pic& p = pics_[place];
    if (p.shown.image && p.device != gpu.device_generation()) p.shown = {}, p.what = nullptr;  // (a device made again: its pictures went with the old one)
    if (p.what != what || p.w != w || p.h != h || !same(p.looks, looks)) {
        p.what = what, p.w = w, p.h = h, p.looks = looks;
        p.asked = ++serial_;
        std::lock_guard lock(mu_);
        asks_[place] = {p.asked, what, w, h, looks};
        lane_.post([this](const CancelToken& t) { work(t); }, {.supersede = false});
    }
    return p.shown;
}

// The next one asked for, made. (Each post makes one; a place asked about
// twice before its turn is made once, as it was asked last.)
void PanelPlots::work(const CancelToken& t) {
    std::pair<Place, Ask> next;
    {
        std::lock_guard lock(mu_);
        if (asks_.empty() || t.cancelled()) return;
        next = {asks_.begin()->first, std::move(asks_.begin()->second)};
        asks_.erase(asks_.begin());
        working_ = true;
    }
    const Ask& a = next.second;
    Done d;
    d.serial = a.serial, d.w = a.w, d.h = a.h;
    ChartFrame frame;
    const bool made = chart_picture(num_chart(*a.what), a.looks, a.w, a.h, t.stop(), &frame, &d.rgba, &d.why);
    if (!made) d.rgba.clear();
    {
        std::lock_guard lock(mu_);
        working_ = false;
        if (!t.cancelled()) done_.emplace_back(std::move(next.first), std::move(d));
    }
    post_wake(Wake::kPanelPlots);
}

void PanelPlots::take(Renderer& gpu) {
    std::vector<std::pair<Place, Done>> done;
    {
        std::lock_guard lock(mu_);
        done.swap(done_);
    }
    for (auto& [place, d] : done) {
        const auto it = pics_.find(place);
        if (it == pics_.end() || it->second.asked != d.serial) continue;  // (gone, or asked for again since)
        Pic& p = it->second;
        if (p.shown.image) gpu.image_drop(p.shown.image);
        p.shown = {};
        p.device = gpu.device_generation();
        if (d.rgba.empty()) p.shown.why = d.why.empty() ? "Not plotted" : d.why;
        else p.shown = {gpu.image_add(d.rgba.data(), d.w, d.h, false), d.w, d.h, {}};
    }
}

void PanelPlots::sweep(Renderer& gpu, const std::function<bool(const std::string& panel, u32 row)>& has) {
    std::erase_if(pics_, [&](auto& e) {
        if (has(e.first.first, e.first.second)) return false;
        if (e.second.shown.image && e.second.device == gpu.device_generation()) gpu.image_drop(e.second.shown.image);
        return true;
    });
}

std::string PanelPlots::why(const std::string& panel, u32 row) const {
    const auto it = pics_.find({panel, row});
    return it == pics_.end() ? std::string() : it->second.shown.why;
}

bool PanelPlots::made(const std::string& panel, u32 row) const {
    const auto it = pics_.find({panel, row});
    return it != pics_.end() && it->second.shown.image;
}

bool PanelPlots::busy() {
    std::lock_guard lock(mu_);
    return working_ || !asks_.empty() || !done_.empty();
}

}  // namespace blit
