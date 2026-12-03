// The inspector (inspect.hpp): a picture read as data, its tiles made
// through the display transform and kept on the GPU, made again in place as
// the view changes; and two pictures compared.
#include "inspect.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stop_token>
#include <thread>

#include "fsio.hpp"
#include "picture.h"
#include "picturestore.hpp"
#include "render.hpp"
#include "wake.hpp"

namespace blit {

void InspectTiles::drop(Renderer& gpu) {
    for (Tile& t : tiles)
        if (t.image) gpu.image_drop(t.image);
    tiles.clear();
}

bool inspect_read(const std::string& path, TextureData* out, std::string* why) {
    std::string bytes;
    if (!fs_read_whole(path, &bytes, why, u64{2} << 30, std::stop_token{})) return false;
    if (texture_path(path) || bytes.starts_with("\x89PNG")) return texture_read(texture_path(path) ? path : path + ".png", bytes, out, why);
    // Another picture (a JPEG, a WebP...): as the system reads it, 8 bits a
    // channel, its colours divided by alpha again, each in [0, 1].
    BlitPicture p{};
    char err[256] = "";
    if (!blit_picture_read(bytes.data(), bytes.size(), 1 << 15, &p, err, sizeof err)) return *why = err[0] ? err : "not a picture this system can read", false;
    out->w = p.w, out->h = p.h, out->channels = 4;
    out->px.resize(static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4);
    for (size_t i = 0; i < out->px.size(); i += 4) {
        const float a = p.rgba[i + 3] / 255.0f;
        for (size_t c = 0; c < 3; ++c) out->px[i + c] = a > 0 ? std::min(1.0f, p.rgba[i + c] / 255.0f / a) : 0.0f;
        out->px[i + 3] = a;
    }
    out->format = std::string(p.kind) + " RGBA 8-bit";
    out->encoded = true;
    blit_picture_free(&p);
    texture_stats(out);
    return true;
}

// On a thread of its own (a large EXR takes a while): the file read, its
// values, and each channel's range (for one channel shown alone).
std::shared_ptr<Inspect::Read> Inspect::start_read(const std::string& path) {
    auto read = std::make_shared<Read>();
    std::thread([r = read, path] {
        if (inspect_read(path, &r->t, &r->why)) {
            r->ok = true;
            const int n = r->t.channels;
            for (int c = 0; c < n; ++c) r->lo[c] = std::numeric_limits<float>::max(), r->hi[c] = std::numeric_limits<float>::lowest();
            for (size_t i = 0; i < r->t.px.size(); ++i) {
                const float v = r->t.px[i];
                const int c = static_cast<int>(i % static_cast<size_t>(n));
                if (std::isfinite(v)) r->lo[c] = std::min(r->lo[c], v), r->hi[c] = std::max(r->hi[c], v);
            }
            for (int c = 0; c < n; ++c)
                if (r->lo[c] > r->hi[c]) r->lo[c] = r->hi[c] = 0;
        }
        r->done.store(true, std::memory_order_release);
        post_wake(Wake::kPicture);
    }).detach();
    return read;
}

bool Inspect::Side::take() {
    if (!read || !read->done.load(std::memory_order_acquire)) return false;
    if (read->ok) {
        data = std::make_shared<const TextureData>(std::move(read->t));
        std::copy(read->lo, read->lo + 4, lo);
        std::copy(read->hi, read->hi + 4, hi);
    }
    return true;
}

Inspect::Inspect(std::string path) : path_(std::move(path)) {
    if (!path_.empty()) start();
}

void Inspect::start() {
    state_ = kReading;
    stamp_ = static_cast<u64>(PictureStore::file_stamp(path_));
    a_.path = path_;
    a_.read = start_read(path_);
}

void Inspect::reread() {
    if (state_ != kReading && !comparing()) start();
}

void Inspect::compare(std::string a, std::string b, std::string name_a, std::string name_b) {
    name_a_ = std::move(name_a), name_b_ = std::move(name_b);
    if (a != a_.path || !a_.data) {
        if (path_.empty()) path_ = a;
        a_ = Side{};
        a_.path = std::move(a);
        a_.read = start_read(a_.path);
        state_ = kReading;
    }
    b_path_ = b;
    b_ = Side{};
    b_.path = std::move(b);
    b_.read = start_read(b_.path);
    diff_.reset();
    compared_ = false;
    show_ = kA;
    changed();
}

void Inspect::failed(std::string why) {
    error_ = std::move(why);
    if (!a_.data) state_ = kFailed;
    a_.read.reset(), b_.read.reset();
    compared_ = true;
    changed();
}

bool Inspect::sync() {
    bool any = false;
    if (a_.read && a_.take()) {
        any = true;
        if (a_.data) {
            if (state_ != kReady) view_.srgb = !a_.data->encoded;  // (a PNG's values are already for display)
            if (view_.channel >= a_.data->channels) view_.channel = -1;
            state_ = kReady;
            if (!comparing()) error_.clear();
        } else {
            error_ = (comparing() ? name_a_ + ": " : std::string()) + a_.read->why;
            state_ = a_.data ? kReady : kFailed;
        }
        a_.read.reset();
    }
    if (b_.read && b_.take()) {
        any = true;
        if (!b_.data) error_ = name_b_ + ": " + b_.read->why, compared_ = true;
        b_.read.reset();
    }
    if (comparing() && a_.data && b_.data && !diff_ && !compared_) diff();
    if (diff_ && !compared_ && diff_->done.load(std::memory_order_acquire)) {
        compared_ = true, any = true;
        if (!diff_->why.empty()) error_ = diff_->why;
    }
    if (any) changed();
    return any;
}

// B − A, each value (0 where they are the same, NaN or Inf included; NaN
// where only one is a number), and the figures: the mean of the squared
// differences, the PSNR over A's range (1 for a PNG's or a JPEG's values),
// the largest, how many pixels differ in any channel.
void Inspect::diff() {
    diff_ = std::make_shared<Diff>();
    std::thread([d = diff_, a = a_.data, b = b_.data, na = name_a_, nb = name_b_] {
        if (a->w != b->w || a->h != b->h || a->channels != b->channels) {
            auto size = [](const TextureData& t) { return std::to_string(t.w) + " × " + std::to_string(t.h) + " × " + std::to_string(t.channels); };
            d->why = na + " is " + size(*a) + " and " + nb + " " + size(*b) + ": not compared";
        } else {
            d->d.w = a->w, d->d.h = a->h, d->d.channels = a->channels;
            d->d.format = "difference";
            d->d.px.resize(a->px.size());
            double sum = 0;
            u64 finite = 0;
            const size_t n = static_cast<size_t>(a->channels);
            for (size_t i = 0; i < a->px.size(); i += n) {
                bool differs = false;
                for (size_t c = 0; c < n; ++c) {
                    const float x = a->px[i + c], y = b->px[i + c];
                    const float v = (x == y || (std::isnan(x) && std::isnan(y))) ? 0.0f : (std::isfinite(x) && std::isfinite(y)) ? y - x : std::numeric_limits<float>::quiet_NaN();
                    d->d.px[i + c] = v;
                    if (v != 0) differs = true;
                    if (std::isfinite(v)) sum += static_cast<double>(v) * v, ++finite, d->most = std::max(d->most, std::fabs(v));
                }
                d->differ += differs;
            }
            d->pixels = static_cast<u64>(a->w) * static_cast<u64>(a->h);
            d->mse = finite ? sum / static_cast<double>(finite) : 0;
            const double peak = a->encoded ? 1.0 : std::max(1e-30, static_cast<double>(a->hi) - static_cast<double>(a->lo));
            d->psnr = d->mse > 0 ? 10 * std::log10(peak * peak / d->mse) : std::numeric_limits<double>::infinity();
            texture_stats(&d->d);
        }
        d->done.store(true, std::memory_order_release);
        post_wake(Wake::kPicture);
    }).detach();
}

bool Inspect::key(SDL_Keycode k, bool shift) {
    if (state_ != kReady) return false;
    const bool both = comparing() && b_.data, differ = compared_ && diff_ && diff_->why.empty();
    switch (k) {
        case SDLK_C:  // the channel: all, then each alone
            view_.channel = view_.channel + 1 >= a_.data->channels ? -1 : view_.channel + 1;
            if (a_.data->channels == 1) view_.channel = -1;
            break;
        case SDLK_E: view_.exposure += shift ? -0.5f : 0.5f; break;
        case SDLK_R: range_ = range_ == kDataRange ? kShownRange : kDataRange; break;
        case SDLK_M: view_.colour_map = !view_.colour_map; break;
        case SDLK_S: view_.srgb = !view_.srgb; break;
        case SDLK_N: view_.mark_nan = !view_.mark_nan; break;
        case SDLK_F:
        case SDLK_SPACE:  // compared: A, B, A...
            if (!both) return false;
            show_ = show_ == kA ? kB : kA;
            break;
        case SDLK_D:  // their difference, signed, and back to A
            if (!differ) return false;
            show_ = show_ == kAbsolute ? kSigned : show_ == kSigned ? kA : kAbsolute;
            break;
        case SDLK_W:  // a swipe between them at the mouse
            if (!both) return false;
            show_ = show_ == kSwipe ? kA : kSwipe;
            break;
        default: return false;
    }
    changed();
    return true;
}

const TextureData* Inspect::shown_data(int which) const {
    if (which == 1) return b_.data.get();
    if (which == 2) return diff_ && compared_ && diff_->why.empty() ? &diff_->d : nullptr;
    return a_.data.get();
}

namespace {

// The rectangle of the picture inside the window's clip, in its pixels.
struct Span {
    int x0, y0, x1, y1;
};
Span shown_span(const TextureData& t, double scale, double left, double top, const int clip[4]) {
    Span s;
    s.x0 = std::clamp(static_cast<int>(std::floor((clip[0] - left) / scale)), 0, t.w);
    s.y0 = std::clamp(static_cast<int>(std::floor((clip[1] - top) / scale)), 0, t.h);
    s.x1 = std::clamp(static_cast<int>(std::ceil((clip[2] - left) / scale)), 0, t.w);
    s.y1 = std::clamp(static_cast<int>(std::ceil((clip[3] - top) / scale)), 0, t.h);
    return s;
}

}  // namespace

void Inspect::draw(Renderer& gpu, FrameDesc& fd, double scale, double left, double top, const int clip[4], u32 after, u64 frame) {
    if (!a_.data || scale <= 0) return;
    // What is drawn: one picture, or (a swipe) A left of the mouse and B right of it.
    struct Layer {
        int which;
        int clip[4];
    };
    Layer layers[2];
    int nlayers = 1;
    const int which = show_ == kB && b_.data ? 1 : (show_ == kAbsolute || show_ == kSigned) && shown_data(2) ? 2 : 0;
    layers[0] = {which, {clip[0], clip[1], clip[2], clip[3]}};
    if (show_ == kSwipe && b_.data) {
        const double at = hover_x >= 0 ? hover_x : a_.data->w / 2.0;
        const int div = std::clamp(static_cast<int>(std::lround(left + at * scale)), clip[0], clip[2]);
        layers[0].clip[2] = div;
        layers[1] = {1, {div, clip[1], clip[2], clip[3]}};
        nlayers = 2;
    }
    const TextureData& first = *shown_data(layers[0].which);
    // The step: as coarse as keeps a texel at least a pixel wide.
    int step = 1;
    while (step < (1 << 14) && scale * step * 2 <= 1.0 + 1e-9) step *= 2;
    step_ = step;
    const bool diffs = layers[0].which == 2;
    const bool one = view_.channel >= 0 || first.channels == 1;
    const int ch0 = one ? std::max(0, view_.channel) : 0, ch1 = one ? ch0 + 1 : std::min(3, first.channels);

    // The range of what is on show (for `r`): every step'th pixel of it, the
    // channel shown (or the colour ones), no more than about a million.
    if (range_ == kShownRange) {
        const Span sp = shown_span(first, scale, left, top, clip);
        int s = step;
        while (static_cast<u64>((sp.x1 - sp.x0) / s + 1) * static_cast<u64>((sp.y1 - sp.y0) / s + 1) > (u64{1} << 20)) s *= 2;
        float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
        for (int y = sp.y0; y < sp.y1; y += s)
            for (int x = sp.x0; x < sp.x1; x += s)
                for (int c = ch0; c < ch1; ++c)
                    if (float v = first.at(x, y, c); std::isfinite(v)) {
                        if (show_ == kAbsolute) v = std::fabs(v);
                        lo = std::min(lo, v), hi = std::max(hi, v);
                    }
        if (lo > hi) lo = hi = 0;
        if (lo != shown_lo_ || hi != shown_hi_) shown_lo_ = lo, shown_hi_ = hi, changed();
    }
    // The view as the transform has it: one channel over its range; the
    // colour ones as they are (scaled by the exposure), or over the range on
    // show; a difference over its own (0 to the largest, or that each way).
    auto view_of = [&](int w) {
        TextureView tv = view_;
        const float* lo = w == 1 ? b_.lo : a_.lo;
        const float* hi = w == 1 ? b_.hi : a_.hi;
        if (w == 2) {
            const float most = std::max(diff_->most, 1e-30f);
            tv.absolute = show_ == kAbsolute;
            tv.auto_range = false;
            tv.lo = range_ == kShownRange ? shown_lo_ : show_ == kAbsolute ? 0 : -most;
            tv.hi = range_ == kShownRange ? shown_hi_ : most;
        } else if (one) {
            tv.auto_range = false;
            tv.lo = range_ == kShownRange ? shown_lo_ : lo[ch0];
            tv.hi = range_ == kShownRange ? shown_hi_ : hi[ch0];
        } else {
            tv.auto_range = range_ == kDataRange;
            tv.lo = shown_lo_, tv.hi = shown_hi_;
        }
        return tv;
    };
    (void)diffs;

    InspectTiles& ts = *tiles_;
    const int span = InspectTiles::kTile * step;
    for (int li = 0; li < nlayers; ++li) {
        const Layer& L = layers[li];
        const TextureData& t = *shown_data(L.which);
        const TextureView tv = view_of(L.which);
        const bool alpha = !one && t.channels == 4;
        const Span sp = shown_span(t, scale, left, top, L.clip);
        if (sp.x0 >= sp.x1 || sp.y0 >= sp.y1) continue;
        // The tiles on show: found, or made; those made for another view made again.
        std::vector<size_t> on_show, jobs;
        for (int ty = sp.y0 / span; ty <= (sp.y1 - 1) / span; ++ty)
            for (int tx = sp.x0 / span; tx <= (sp.x1 - 1) / span; ++tx) {
                size_t at = ts.tiles.size();
                for (size_t i = 0; i < ts.tiles.size(); ++i)
                    if (ts.tiles[i].which == L.which && ts.tiles[i].step == step && ts.tiles[i].tx == tx && ts.tiles[i].ty == ty) at = i;
                if (at == ts.tiles.size()) {
                    InspectTiles::Tile nt;
                    nt.which = L.which, nt.step = step, nt.tx = tx, nt.ty = ty;
                    nt.w = (std::min(span, t.w - tx * span) + step - 1) / step;
                    nt.h = (std::min(span, t.h - ty * span) + step - 1) / step;
                    ts.tiles.push_back(nt);
                }
                ts.tiles[at].drawn = frame;
                on_show.push_back(at);
                if (ts.tiles[at].gen != gen_ || !ts.tiles[at].image) jobs.push_back(at);
            }
        // Made on threads, a tile each at a time (a 4K window's are a few
        // dozen), and waited for: the frame shows the view as it is now.
        std::vector<std::vector<u8>> made(jobs.size());
        auto work = [&](size_t first_job, size_t every) {
            for (size_t j = first_job; j < jobs.size(); j += every) {
                const InspectTiles::Tile& tl = ts.tiles[jobs[j]];
                const int x0 = tl.tx * span, y0 = tl.ty * span;
                texture_transform(t, tv, x0, y0, std::min(span, t.w - x0), std::min(span, t.h - y0), step, &made[j]);
                if (alpha)  // (the renderer's pictures have their colours multiplied by alpha)
                    for (size_t i = 0; i < made[j].size(); i += 4)
                        for (size_t c = 0; c < 3; ++c) made[j][i + c] = static_cast<u8>((made[j][i + c] * made[j][i + 3] + 127) / 255);
            }
        };
        const size_t threads = std::min<size_t>(jobs.size(), std::clamp<size_t>(std::thread::hardware_concurrency(), 1, 8));
        if (threads > 1) {
            std::vector<std::thread> pool;
            for (size_t i = 1; i < threads; ++i) pool.emplace_back(work, i, threads);
            work(0, threads);
            for (std::thread& th : pool) th.join();
        } else {
            work(0, 1);
        }
        for (size_t j = 0; j < jobs.size(); ++j) {
            InspectTiles::Tile& tl = ts.tiles[jobs[j]];
            if (tl.image && gpu.image_update(tl.image, 0, 0, tl.w, tl.h, made[j].data())) {
                ++ts.updated;
            } else {
                if (tl.image) gpu.image_drop(tl.image);
                tl.image = gpu.image_add(made[j].data(), tl.w, tl.h, false);
                ++ts.made;
            }
            tl.gen = gen_;
        }
        for (const size_t i : on_show) {
            const InspectTiles::Tile& tl = ts.tiles[i];
            if (!tl.image || fd.picture_count >= std::size(fd.pictures)) continue;
            PictureDraw& d = fd.pictures[fd.picture_count++];
            d = PictureDraw{};
            d.image = tl.image;
            const double x0 = left + tl.tx * span * scale, y0 = top + tl.ty * span * scale;
            d.rect[0] = static_cast<float>(x0), d.rect[1] = static_cast<float>(y0);
            d.rect[2] = static_cast<float>(x0 + tl.w * step * scale), d.rect[3] = static_cast<float>(y0 + tl.h * step * scale);
            // (only the picture: its last texels may reach past its edge)
            d.clip[0] = L.clip[0], d.clip[1] = L.clip[1];
            d.clip[2] = std::min(L.clip[2], static_cast<int>(std::ceil(left + t.w * scale)));
            d.clip[3] = std::min(L.clip[3], static_cast<int>(std::ceil(top + t.h * scale)));
            d.after = after;
            d.sharp = true;  // (each texel a square: the values, not a blend of them)
            d.clear = alpha;
        }
    }
    // No more than kKeep tiles kept: those not drawn for longest let go of.
    constexpr size_t kKeep = 48;
    if (ts.tiles.size() > kKeep) {
        std::stable_sort(ts.tiles.begin(), ts.tiles.end(), [](const InspectTiles::Tile& a, const InspectTiles::Tile& b) { return a.drawn > b.drawn; });
        for (size_t i = kKeep; i < ts.tiles.size(); ++i)
            if (ts.tiles[i].drawn != frame && ts.tiles[i].image) gpu.image_drop(ts.tiles[i].image), ts.tiles[i].image = 0;
        std::erase_if(ts.tiles, [&](const InspectTiles::Tile& tl) { return !tl.image && tl.drawn != frame; });
    }
}

namespace {

std::string num(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

}  // namespace

std::string Inspect::under() const {
    if (!a_.data || hover_x < 0) return {};
    // Which picture is shown there: compared, named.
    int w = show_ == kB && b_.data ? 1 : (show_ == kAbsolute || show_ == kSigned) && shown_data(2) ? 2 : 0;
    if (show_ == kSwipe && b_.data && hover_x >= 0) w = 0;  // (the divider is at the mouse: A's value, B's beside it)
    const TextureData* t = shown_data(w);
    if (!t || hover_x >= t->w || hover_y >= t->h) return {};
    std::string v = texture_value(*t, hover_x, hover_y);
    if (!comparing()) return v;
    const size_t gap = v.find("   ");
    const std::string at = v.substr(0, gap), vals = gap == std::string::npos ? std::string() : v.substr(gap + 3);
    const std::string name = w == 1 ? name_b_ : w == 2 ? name_b_ + " − " + name_a_ : name_a_;
    std::string out = at + "   " + name + ": " + vals;
    if (show_ == kSwipe && b_.data && hover_x < b_.data->w && hover_y < b_.data->h) {
        const std::string bv = texture_value(*b_.data, hover_x, hover_y);
        out += "   " + name_b_ + ": " + bv.substr(std::min(bv.size(), bv.find("   ") + 3));
    }
    return out;
}

std::string Inspect::status() const {
    if (!a_.data) return {};
    const TextureData& t = *a_.data;
    static constexpr const char* kNames[4] = {"R", "G", "B", "A"};
    const bool one = view_.channel >= 0 || t.channels == 1;
    std::string s;
    if (comparing()) {
        s = show_ == kB ? name_b_ : show_ == kAbsolute ? "|" + name_b_ + " − " + name_a_ + "|" : show_ == kSigned ? name_b_ + " − " + name_a_ : show_ == kSwipe ? name_a_ + " | " + name_b_ : name_a_;
        s += "   ";
    }
    s += view_.channel >= 0 ? kNames[view_.channel] : t.channels == 1 ? "grey" : "RGB";
    if (view_.exposure != 0) s += std::string("   exposure ") + (view_.exposure > 0 ? "+" : "") + num(view_.exposure);
    const bool diffs = (show_ == kAbsolute || show_ == kSigned) && shown_data(2);
    if (one || range_ == kShownRange || diffs) {
        const int c = std::max(0, view_.channel);
        const float* lo = show_ == kB && b_.data ? b_.lo : a_.lo;
        const float* hi = show_ == kB && b_.data ? b_.hi : a_.hi;
        float l = lo[c], h = hi[c];
        if (diffs) l = show_ == kAbsolute ? 0 : -diff_->most, h = diff_->most;
        if (range_ == kShownRange) l = shown_lo_, h = shown_hi_;
        s += "   " + num(l) + " … " + num(h) + (range_ == kShownRange ? " on show" : "");
    }
    if (one) s += view_.colour_map ? "   viridis" : "   grey";
    if (!view_.srgb) s += "   linear";
    if (!view_.mark_nan) s += "   NaN unmarked";
    return s;
}

std::string Inspect::figures() const {
    if (!compared_ || !diff_ || !diff_->why.empty() || !diff_->done.load(std::memory_order_acquire)) return {};
    const Diff& d = *diff_;
    if (d.differ == 0) return "the same: no pixel differs";
    char b[200];
    std::snprintf(b, sizeof b, "MSE %.3g   PSNR %s dB   largest %.4g   %llu of %llu pixels differ", d.mse, std::isfinite(d.psnr) ? num(d.psnr).c_str() : "∞", static_cast<double>(d.most),
                  static_cast<unsigned long long>(d.differ), static_cast<unsigned long long>(d.pixels));
    return b;
}

std::string Inspect::dump() const {
    if (state_ == kReading && !a_.data) return "reading";
    if (state_ == kFailed) return "failed (" + error_ + ")";
    const TextureData& t = *a_.data;
    char b[256];
    std::snprintf(b, sizeof b, "ready %s %dx%dx%d step %d tiles %zu made %llu updated %llu", t.format.c_str(), t.w, t.h, t.channels, step_, tiles_->tiles.size(),
                  static_cast<unsigned long long>(tiles_->made), static_cast<unsigned long long>(tiles_->updated));
    std::string out = b;
    out += " view " + status();
    if (const std::string f = figures(); !f.empty()) out += " figures " + f;
    if (!error_.empty()) out += " error " + error_;
    if (hover_x >= 0) out += " under " + under();
    return out;
}

}  // namespace blit
