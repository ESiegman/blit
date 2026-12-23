#include "wavefollow.hpp"

#include <filesystem>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "doc.hpp"
#include "hdlaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "wavetabs.hpp"
#include "waveview.hpp"

namespace blit {

void WaveFollow::fresh(const std::string& path) {
    path_ = path;
    opened_ = first_ = placing_ = asked_ = false;
    ps_ = bytes_ = 0;
}

WaveView* WaveFollow::view() const {
    for (WaveView* w : hdl_tools_.wave_views(false))
        if (WaveTabs::path(*w) == path_) return w;
    return nullptr;
}

void WaveFollow::stopped(u64 ps) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path_, ec);
    ps_ = ps;
    bytes_ = ec ? 0 : static_cast<u64>(size);
    placing_ = ps_ != 0 && bytes_ != 0;
    asked_ = false;
    if (!placing_) return;
    if (!std::exchange(opened_, true)) {
        first_ = true;
        const auto is_it = [&](const Doc& d) { return d.wave && WaveTabs::path(*d.wave) == path_; };
        Pane* in = nullptr;
        size_t at = 0;
        if (layout_.tab_where(is_it, &in, &at) && in == layout_.tab_split(docs_.front_id())) layout_.tab_close_at(in, at, true), in = nullptr;  // (where the source is shown: not over it)
        if (in) {
            const std::vector<Doc*> tabs = layout_.split_tabs(in);
            if (at < tabs.size()) layout_.tab_to_front(tabs[at]->id);
            panels_.waves_changed(path_);
        } else {
            layout_.in_other_split([&] { panels_.open_waves(path_); });
        }
    }
}

bool WaveFollow::read() {
    if (!placing_) return false;
    WaveView* v = view();
    if (!v) return placing_ = false;  // (closed since, or not open yet)
    // (Longer than what has been read of it: read on, once for each stop.)
    const u64 read = WaveTabs::bytes_read(*v);
    const bool longer = read && read < bytes_ && !std::exchange(asked_, true);
    hdl_tools_.wave_read_if_changed(*v, longer);
    double ns = 0;
    if (WaveTabs::bytes_read(*v) < bytes_ || !WaveTabs::unit_ns(*v, &ns) || ns <= 0) return false;  // (more of it is still to be read)
    const u64 at = static_cast<u64>(static_cast<double>(ps_) / 1000.0 / ns + 0.5);
    WaveTabs::set_ran_to(*v, at);
    if (!WaveTabs::set_cursor_time(*v, at)) return false;
    if (std::exchange(first_, false)) WaveTabs::first_stretch(*v, static_cast<double>(at) - before_ns_ / ns, static_cast<double>(at) + before_ns_ / 10 / ns);
    placing_ = false;
    return true;
}

}  // namespace blit
