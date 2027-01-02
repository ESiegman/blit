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
#include <utility>

#include "fsio.hpp"
#include "picture.h"
#include "picturestore.hpp"
#include "render.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

void InspectTiles::drop(Renderer& gpu) {
    for (Tile& t : tiles)
        if (t.image) gpu.image_drop(t.image);
    tiles.clear();
    for (Tile& t : bars) {
        if (t.image) gpu.image_drop(t.image);
        t = Tile{};
    }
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
    thread_start([r = read, path] {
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

Inspect::Inspect(std::string overview, InspectRemote remote) : path_(std::move(overview)), remote_(std::make_shared<InspectRemote>(std::move(remote))) {
    state_ = kReading;
    a_.path = path_;
    a_.read = start_read(path_);
}

void Inspect::start() {
    state_ = kReading;
    stamp_ = static_cast<u64>(file_stamp(path_));
    a_.path = path_;
    a_.read = start_read(path_);
}

void Inspect::reread() {
    if (state_ != kReading && !comparing() && !remote_) start();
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

void Inspect::beside() {
    if (comparing()) show_ = kSide, changed();
}

void Inspect::failed(std::string why) {
    error_ = std::move(why);
    if (!a_.data) state_ = kFailed;
    a_.read.reset(), b_.read.reset();
    compared_ = true;
    changed();
}

void Inspect::alone(std::string path) {
    path_ = std::move(path);
    a_ = Side{};
    start();
    changed();
}

bool Inspect::sync() {
    bool any = false;
    if (a_.read && a_.take()) {
        any = true;
        if (a_.data && remote_)  // (the range: the whole array's, every channel's)
            for (int c = 0; c < 4; ++c) a_.lo[c] = remote_->lo, a_.hi[c] = remote_->hi;
        if (a_.data) {
            if (state_ != kReady) view_.srgb = !a_.data->encoded;  // (a PNG's values are already for display)
            if (view_.channel >= a_.data->channels) view_.channel = -1;
            state_ = kReady;
            if (!comparing()) error_.clear();
        } else {
            error_ = (comparing() ? name_a_ + ": " : std::string()) + a_.read->why;
            state_ = a_.data ? kReady : kFailed;
            compared_ = true;  // (nothing more to wait for)
        }
        a_.read.reset();
    }
    if (part_.read && part_.take()) {
        any = true;
        if (part_.data) part_x_ = asked_x_, part_y_ = asked_y_, part_step_ = asked_step_, part_new_ = true, ++parts_;
        else error_ = "its part on show: " + part_.read->why, part_failed_ = true;
        part_.read.reset();
        asked_ = false;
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
    return std::exchange(range_moved_, false) || any;
}

// B − A, each value (0 where they are the same, NaN or Inf included; NaN
// where only one is a number), and the figures: the mean of the squared
// differences, the PSNR over A's range (1 for a PNG's or a JPEG's values),
// the largest, how many pixels differ in any channel.
void Inspect::diff() {
    diff_ = std::make_shared<Diff>();
    thread_start([d = diff_, a = a_.data, b = b_.data, na = name_a_, nb = name_b_] {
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
        case SDLK_B:  // side by side (beside)
            if (!both) return false;
            show_ = show_ == kSide ? kA : kSide;
            break;
        default: return false;
    }
    changed();
    return true;
}

const TextureData* Inspect::shown_data(int which) const {
    if (which == 1) return b_.data.get();
    if (which == 2) return diff_ && compared_ && diff_->why.empty() ? &diff_->d : nullptr;
    if (which == 4) return part_.data.get();
    return a_.data.get();
}

void Inspect::set_threshold(float t) {
    if (!can_threshold() || !std::isfinite(t)) return;
    threshold_ = t;
    const TextureData& d = diff_->d;
    const size_t n = static_cast<size_t>(d.channels);
    past_ = 0;
    for (size_t i = 0; i < d.px.size(); i += n) {
        bool past = false;
        for (size_t c = 0; c < n && !past; ++c) past = !(std::fabs(d.px[i + c]) <= t);  // (NaN: past)
        past_ += past;
    }
    show_ = kThreshold;
    changed();
}

void Inspect::unset_threshold() {
    if (show_ == kThreshold) show_ = kA, changed();
}

namespace {

int side_gap(int w) { return std::max(2, w / 40); }

}  // namespace

int Inspect::height() const {
    if (remote_) return remote_->h;
    if (!a_.data) return 0;
    return show_ == kSide && b_.data ? std::max(a_.data->h, b_.data->h) : a_.data->h;
}

int Inspect::width() const {
    if (remote_) return remote_->w;
    if (!a_.data) return 0;
    return show_ == kSide && b_.data ? a_.data->w + side_gap(a_.data->w) + b_.data->w : a_.data->w;
}

void Inspect::hover_at(int x, int y) {
    hover_side_ = 0;
    if (x >= 0 && show_ == kSide && b_.data && a_.data && x >= a_.data->w) {
        x -= a_.data->w + side_gap(a_.data->w);
        hover_side_ = 1;
        if (x < 0 || x >= b_.data->w || y >= b_.data->h) x = y = -1;
    }
    hover_x = x, hover_y = y;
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

// A remote kernel's array zoomed in past its overview: the part on show
// (and an eighth of it more each way, for a little moving about) asked for
// at the step it is drawn at, unless the part fetched has it. One at a time.
void Inspect::want_part(double scale, double left, double top, const int clip[4]) {
    if (!remote_ || !remote_->fetch || asked_ || part_failed_) return;
    const InspectRemote& r = *remote_;
    int want = 1;
    while (want * 2 <= r.step && scale * want * 2 <= 1.0 + 1e-9) want *= 2;
    if (want >= r.step) return;
    const int x0 = std::clamp(static_cast<int>(std::floor((clip[0] - left) / scale)), 0, r.w), x1 = std::clamp(static_cast<int>(std::ceil((clip[2] - left) / scale)), 0, r.w);
    const int y0 = std::clamp(static_cast<int>(std::floor((clip[1] - top) / scale)), 0, r.h), y1 = std::clamp(static_cast<int>(std::ceil((clip[3] - top) / scale)), 0, r.h);
    if (x0 >= x1 || y0 >= y1) return;
    if (part_.data && part_step_ == want && part_x_ <= x0 && part_y_ <= y0 && std::min(r.w, part_x_ + part_.data->w * want) >= x1 &&
        std::min(r.h, part_y_ + part_.data->h * want) >= y1)
        return;
    const int mx = (x1 - x0) / 8, my = (y1 - y0) / 8;
    const int ax = std::max(0, x0 - mx) / want * want, ay = std::max(0, y0 - my) / want * want;
    const int bx = std::min(r.w, x1 + mx), by = std::min(r.h, y1 + my);
    asked_ = true, asked_x_ = ax, asked_y_ = ay, asked_step_ = want;
    std::weak_ptr<Inspect> self = weak_from_this();
    r.fetch(ay, by, ax, bx, want, [self](const std::string& path, const std::string& why) {
        const std::shared_ptr<Inspect> in = self.lock();
        if (!in) return;
        if (path.empty()) {
            in->error_ = "its part on show: " + why, in->part_failed_ = true, in->asked_ = false;
            in->changed();
            return;
        }
        in->part_.path = path;
        in->part_.read = start_read(path);
    });
}

namespace {

// A part of a picture as it is drawn: through the view, its colours
// multiplied by alpha where it has some; and with a difference given, the
// pixels past the threshold marked red, the rest dimmed.
void pixels_of(const TextureData& t, const TextureView& tv, bool alpha, const TextureData* diff, float threshold, int x0, int y0, int w, int h, int step, std::vector<u8>* out) {
    texture_transform(t, tv, x0, y0, w, h, step, out);
    const int tw = (w + step - 1) / step, th = (h + step - 1) / step;
    if (diff) {
        const TextureData& d = *diff;
        const size_t n = static_cast<size_t>(d.channels);
        for (int oy = 0; oy < th; ++oy)
            for (int ox = 0; ox < tw; ++ox) {
                const float* v = &d.px[(static_cast<size_t>(y0 + oy * step) * static_cast<size_t>(d.w) + static_cast<size_t>(x0 + ox * step)) * n];
                bool past = false;
                for (size_t c = 0; c < n && !past; ++c) past = !(std::fabs(v[c]) <= threshold);
                u8* o = &(*out)[(static_cast<size_t>(oy) * static_cast<size_t>(tw) + static_cast<size_t>(ox)) * 4];
                if (past) o[0] = 255, o[1] = 40, o[2] = 40, o[3] = 255;
                else
                    for (int c = 0; c < 3; ++c) o[c] = static_cast<u8>(o[c] * 35 / 100);
            }
    }
    if (alpha)  // (the renderer's pictures have their colours multiplied by alpha)
        for (size_t i = 0; i < out->size(); i += 4)
            for (size_t c = 0; c < 3; ++c) (*out)[i + c] = static_cast<u8>(((*out)[i + c] * (*out)[i + 3] + 127) / 255);
}

}  // namespace

int Inspect::first_shown() const {
    return show_ == kB && b_.data ? 1 : (show_ == kAbsolute || show_ == kSigned) && shown_data(2) ? 2 : show_ == kThreshold && can_threshold() ? 3 : 0;
}

// The channel shown of a picture: the one chosen, where it has it (B may
// have fewer than A), its only one, or -1 for the colour ones together.
int Inspect::channel_of(const TextureData& t) const { return t.channels == 1 ? 0 : view_.channel < t.channels ? view_.channel : -1; }

// One channel over its range; the colour ones as they are (scaled by the
// exposure), or over the range on show; a difference over its own (0 to the
// largest, or that each way).
TextureView Inspect::view_of(int which) const {
    TextureView tv = view_;
    tv.channel = channel_of(*shown_data(which));
    const float* lo = which == 1 ? b_.lo : a_.lo;
    const float* hi = which == 1 ? b_.hi : a_.hi;
    if (which == 2) {
        const float most = std::max(diff_->most, 1e-30f);
        tv.absolute = show_ == kAbsolute;
        tv.auto_range = false;
        tv.lo = range_ == kShownRange ? shown_lo_ : show_ == kAbsolute ? 0 : -most;
        tv.hi = range_ == kShownRange ? shown_hi_ : most;
    } else if (tv.channel >= 0) {
        tv.auto_range = false;
        tv.lo = range_ == kShownRange ? shown_lo_ : lo[tv.channel];
        tv.hi = range_ == kShownRange ? shown_hi_ : hi[tv.channel];
    } else {
        tv.auto_range = range_ == kDataRange;
        tv.lo = shown_lo_, tv.hi = shown_hi_;
    }
    return tv;
}

std::function<void(std::vector<u8>*, int*, int*)> Inspect::whole() const {
    if (!a_.data) return {};
    struct Part {
        std::shared_ptr<const TextureData> t;
        TextureView view;
        bool marked = false;
        int from = 0, to = 0, at = 0;  // its columns, and where the first goes
    };
    std::vector<Part> parts;
    const int first = first_shown();
    const auto part = [&](int which) {
        Part p;
        p.t = which == 1 ? b_.data : which == 2 ? std::shared_ptr<const TextureData>(diff_, &diff_->d) : a_.data;
        p.view = view_of(which == 3 ? 0 : which), p.marked = which == 3, p.to = p.t->w;
        return p;
    };
    parts.push_back(part(first));
    int w = parts[0].t->w, h = parts[0].t->h;
    if (show_ == kSwipe && b_.data) {
        const int at = std::clamp(hover_x >= 0 ? hover_x : w / 2, 0, w);
        Part b = part(1);
        parts[0].to = at, b.from = std::min(at, b.t->w), b.at = at;
        w = std::max(w, b.t->w), h = std::max(h, b.t->h);
        parts.push_back(std::move(b));
    } else if (show_ == kSide && b_.data) {
        Part b = part(1);
        b.at = w + side_gap(w);
        w = b.at + b.t->w, h = std::max(h, b.t->h);
        parts.push_back(std::move(b));
    }
    return [parts = std::move(parts), diff = diff_, threshold = threshold_, w, h](std::vector<u8>* rgba, int* rw, int* rh) {
        *rw = w, *rh = h;
        rgba->assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0);
        std::vector<u8> px;
        for (const Part& p : parts) {
            const int wide = p.to - p.from;
            if (wide <= 0) continue;
            pixels_of(*p.t, p.view, p.view.channel < 0 && p.t->channels == 4, p.marked ? &diff->d : nullptr, threshold, p.from, 0, wide, p.t->h, 1, &px);
            for (int y = 0; y < p.t->h; ++y)
                std::copy_n(px.data() + static_cast<size_t>(y) * static_cast<size_t>(wide) * 4, static_cast<size_t>(wide) * 4, rgba->data() + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(p.at)) * 4);
        }
    };
}

void Inspect::draw(Renderer& gpu, FrameDesc& fd, double scale, double left, double top, const int clip[4], u32 after, u64 frame) {
    if (!a_.data || scale <= 0) return;
    want_part(scale, left, top, clip);
    // What is drawn: one picture, or (a swipe) A left of the mouse and B right of it.
    // (3: A dimmed, the pixels past the threshold marked; side by side, B
    // to the right of A beyond a gap, the two moved and zoomed together)
    // (A remote kernel's array: its overview, each texel step × step
    // pixels, and the part fetched over it.)
    struct Layer {
        int which;
        int clip[4];
        double left, top, scale;  // where its first texel is, and how wide each is
    };
    Layer layers[3];
    int nlayers = 1;
    layers[0] = {first_shown(), {clip[0], clip[1], clip[2], clip[3]}, left, top, remote_ ? scale * remote_->step : scale};
    if (show_ == kSwipe && b_.data) {
        const double at = hover_x >= 0 ? hover_x : a_.data->w / 2.0;
        const int div = std::clamp(static_cast<int>(std::lround(left + at * scale)), clip[0], clip[2]);
        layers[0].clip[2] = div;
        layers[1] = {1, {div, clip[1], clip[2], clip[3]}, left, top, scale};
        nlayers = 2;
    } else if (show_ == kSide && b_.data) {
        const double left_b = left + (a_.data->w + side_gap(a_.data->w)) * scale;
        layers[1] = {1, {std::clamp(static_cast<int>(std::floor(left_b)), clip[0], clip[2]), clip[1], clip[2], clip[3]}, left_b, top, scale};
        nlayers = 2;
    }
    if (remote_ && part_.data) layers[nlayers++] = {4, {clip[0], clip[1], clip[2], clip[3]}, left + part_x_ * scale, top + part_y_ * scale, scale * part_step_};
    // (only the whole picture: an overview's last texels may stand for pixels past its edge)
    const int right = static_cast<int>(std::ceil(left + width() * scale)), bottom = static_cast<int>(std::ceil(top + height() * scale));
    const TextureData& first = *shown_data(layers[0].which == 3 ? 0 : layers[0].which);
    // The step: as coarse as keeps a texel at least a pixel wide.
    auto step_of = [](double s) {
        int step = 1;
        while (step < (1 << 14) && s * step * 2 <= 1.0 + 1e-9) step *= 2;
        return step;
    };
    step_ = step_of(layers[nlayers - 1].scale);
    const int shown = channel_of(first), ch0 = std::max(0, shown), ch1 = shown >= 0 ? shown + 1 : std::min(3, first.channels);

    // The range of what is on show (for `r`): every step'th pixel of it, the
    // channel shown (or the colour ones), no more than about a million.
    if (range_ == kShownRange) {
        const Span sp = shown_span(first, layers[0].scale, left, top, clip);
        int s = step_of(layers[0].scale);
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
        if (lo != shown_lo_ || hi != shown_hi_) shown_lo_ = lo, shown_hi_ = hi, changed(), range_moved_ = true, post_wake(Wake::kPicture);
    }
    InspectTiles& ts = *tiles_;
    if (ts.device_gen != gpu.device_generation()) {  // (the GPU's device made again: the tiles made again on it)
        ts.device_gen = gpu.device_generation();
        ts.drop(gpu);
    }
    if (part_new_) {  // (a part fetched: the last one's tiles let go of)
        for (InspectTiles::Tile& tl : ts.tiles)
            if (tl.which == 4 && tl.image) gpu.image_drop(tl.image), tl.image = 0;
        std::erase_if(ts.tiles, [](const InspectTiles::Tile& tl) { return tl.which == 4; });
        part_new_ = false;
    }
    timing_ = {};
    for (int li = 0; li < nlayers; ++li) {
        const Layer& L = layers[li];
        const TextureData& t = *shown_data(L.which == 3 ? 0 : L.which);
        const TextureView tv = view_of(L.which == 3 || L.which == 4 ? 0 : L.which);
        const bool alpha = tv.channel < 0 && t.channels == 4;
        const double lx = L.left, ly = L.top, ls = L.scale;
        const int step = step_of(ls), span = InspectTiles::kTile * step;
        const Span sp = shown_span(t, ls, lx, ly, L.clip);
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
                    ts.tiles.push_back(nt);
                }
                // (Its size as the picture is now: one read again may be
                // another size, and a tile of the old one's is no use.)
                InspectTiles::Tile& tl = ts.tiles[at];
                const int w = (std::min(span, t.w - tx * span) + step - 1) / step, h = (std::min(span, t.h - ty * span) + step - 1) / step;
                if (w != tl.w || h != tl.h) {
                    if (tl.image) gpu.image_drop(tl.image), tl.image = 0;
                    tl.w = w, tl.h = h;
                }
                tl.drawn = frame;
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
                pixels_of(t, tv, alpha, L.which == 3 ? &diff_->d : nullptr, threshold_, x0, y0, std::min(span, t.w - x0), std::min(span, t.h - y0), step, &made[j]);
            }
        };
        const size_t threads = std::min<size_t>(jobs.size(), std::clamp<size_t>(std::thread::hardware_concurrency(), 1, 16));
        const u64 t0 = now_ns();
        if (threads > 1) {
            std::vector<std::thread> pool;
            for (size_t i = 1; i < threads; ++i) pool.push_back(thread_start(work, i, threads));
            work(0, threads);
            for (std::thread& th : pool) th.join();
        } else {
            work(0, 1);
        }
        const u64 t1 = now_ns();
        for (size_t j = 0; j < jobs.size(); ++j) {
            InspectTiles::Tile& tl = ts.tiles[jobs[j]];
            timing_.texels += static_cast<u64>(tl.w) * static_cast<u64>(tl.h);
            if (tl.image && gpu.image_update(tl.image, 0, 0, tl.w, tl.h, made[j].data())) {
                ++ts.updated;
            } else {
                if (tl.image) gpu.image_drop(tl.image);
                tl.image = gpu.image_add(made[j].data(), tl.w, tl.h, false);
                ++ts.made;
            }
            tl.gen = gen_;
        }
        timing_.tiles += static_cast<u32>(jobs.size());
        timing_.transform_ms += static_cast<double>(t1 - t0) * 1e-6;
        timing_.upload_ms += static_cast<double>(now_ns() - t1) * 1e-6;
        for (const size_t i : on_show) {
            const InspectTiles::Tile& tl = ts.tiles[i];
            if (!tl.image || fd.picture_count >= std::size(fd.pictures)) continue;
            PictureDraw& d = fd.pictures[fd.picture_count++];
            d = PictureDraw{};
            d.image = tl.image;
            const double x0 = lx + tl.tx * span * ls, y0 = ly + tl.ty * span * ls;
            d.rect[0] = static_cast<float>(x0), d.rect[1] = static_cast<float>(y0);
            d.rect[2] = static_cast<float>(x0 + tl.w * step * ls), d.rect[3] = static_cast<float>(y0 + tl.h * step * ls);
            // (only the picture: its last texels may reach past its edge)
            d.clip[0] = L.clip[0], d.clip[1] = L.clip[1];
            d.clip[2] = std::min({L.clip[2], static_cast<int>(std::ceil(lx + t.w * ls)), L.which == 1 ? L.clip[2] : right});
            d.clip[3] = std::min({L.clip[3], static_cast<int>(std::ceil(ly + t.h * ls)), bottom});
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

std::vector<Inspect::Scale> Inspect::scales() const {
    std::vector<Scale> out;
    if (!a_.data) return out;
    const int first = first_shown();
    if (first == 3) return out;  // (A dimmed, and marked)
    auto add = [&](int which) {
        const TextureData* const t = shown_data(which);
        if (!t || channel_of(*t) < 0) return;
        const TextureView tv = view_of(which);
        if (out.empty() || out[0].lo != tv.lo || out[0].hi != tv.hi) out.push_back({which, tv.lo, tv.hi});
    };
    add(first);
    if ((show_ == kSwipe || show_ == kSide) && b_.data) add(1);
    return out;
}

void Inspect::draw_scale(Renderer& gpu, FrameDesc& fd, const Scale& scale, size_t at, const int rect[4], u32 after) {
    InspectTiles::Tile& bar = tiles_->bars[std::min<size_t>(at, 1)];
    if (!bar.image || bar.gen != gen_ || bar.which != scale.which) {
        // (The range from its most down to its least, through the view the picture is drawn by.)
        constexpr int kSteps = 256;
        TextureData ramp;
        ramp.w = 1, ramp.h = kSteps, ramp.channels = 1;
        for (int i = 0; i < kSteps; ++i) {
            const float down = static_cast<float>(i) / (kSteps - 1);
            ramp.px.push_back(scale.hi * (1 - down) + scale.lo * down);
        }
        TextureView tv = view_of(scale.which);
        tv.channel = 0, tv.absolute = tv.auto_range = false;
        tv.lo = scale.lo, tv.hi = scale.hi;
        std::vector<u8> px;
        texture_transform(ramp, tv, 0, 0, 1, kSteps, 1, &px);
        if (!bar.image || !gpu.image_update(bar.image, 0, 0, 1, kSteps, px.data())) {
            if (bar.image) gpu.image_drop(bar.image);
            bar.image = gpu.image_add(px.data(), 1, kSteps, false);
        }
        bar.gen = gen_, bar.which = scale.which;
    }
    if (!bar.image || fd.picture_count >= std::size(fd.pictures)) return;
    PictureDraw& d = fd.pictures[fd.picture_count++];
    d = PictureDraw{};
    d.image = bar.image;
    for (size_t i = 0; i < 4; ++i) d.rect[i] = static_cast<float>(rect[i]), d.clip[i] = rect[i];
    d.after = after;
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
    if (remote_) {  // (a remote kernel's: the value of the part fetched there, else the overview's, of the pixel it is)
        const bool in_part = part_.data && hover_x >= part_x_ && hover_y >= part_y_ && (hover_x - part_x_) / part_step_ < part_.data->w && (hover_y - part_y_) / part_step_ < part_.data->h;
        const TextureData& t = in_part ? *part_.data : *a_.data;
        const int u = in_part ? part_step_ : remote_->step, ox = in_part ? part_x_ : 0, oy = in_part ? part_y_ : 0;
        const int i = (hover_x - ox) / u, j = (hover_y - oy) / u;
        const std::string v = texture_value(t, i, j);
        if (v.empty()) return {};
        return std::to_string(ox + i * u) + "," + std::to_string(oy + j * u) + v.substr(std::min(v.size(), v.find("  ")));
    }
    // Which picture is shown there: compared, named.
    int w = show_ == kB && b_.data ? 1 : (show_ == kAbsolute || show_ == kSigned || show_ == kThreshold) && shown_data(2) ? 2 : 0;
    if (show_ == kSide && b_.data) w = hover_side_;
    if (show_ == kSwipe && b_.data && hover_x >= 0) w = 0;  // (the divider is at the mouse: A's value, B's beside it)
    const TextureData* t = shown_data(w);
    if (!t || hover_x >= t->w || hover_y >= t->h) return {};
    std::string v = texture_value(*t, hover_x, hover_y);
    if (!comparing()) return v;
    const size_t gap = v.find("  ");  // ("x,y  R 0.5  G 1  B 0")
    const std::string at = v.substr(0, gap), vals = gap == std::string::npos ? std::string() : v.substr(gap + 2);
    const std::string name = w == 1 ? name_b_ : w == 2 ? name_b_ + " − " + name_a_ : name_a_;
    std::string out = at + "   " + name + ": " + vals;
    if (show_ == kSwipe && b_.data && hover_x < b_.data->w && hover_y < b_.data->h) {
        const std::string bv = texture_value(*b_.data, hover_x, hover_y);
        out += "   " + name_b_ + ": " + bv.substr(std::min(bv.size(), bv.find("  ") + 2));
    }
    return out;
}

std::string Inspect::status() const {
    if (!a_.data) return {};
    const int first = first_shown();
    const TextureData& t = *shown_data(first == 3 ? 0 : first);
    static constexpr const char* kNames[4] = {"R", "G", "B", "A"};
    const int channel = channel_of(t);
    const bool one = channel >= 0;
    std::string s;
    if (comparing()) {
        s = show_ == kB ? name_b_ : show_ == kAbsolute ? "|" + name_b_ + " − " + name_a_ + "|" : show_ == kSigned ? name_b_ + " − " + name_a_ : show_ == kSwipe ? name_a_ + " | " + name_b_ : show_ == kSide ? name_a_ + " ‖ " + name_b_ : show_ == kThreshold ? name_a_ + ", past " + num(threshold_) + " marked" : name_a_;
        s += "   ";
    }
    s += !one ? (t.channels == 2 ? "grey" : "RGB") : t.channels == 1 || (t.grey_alpha && channel == 0) ? "grey" : t.grey_alpha ? "A" : kNames[channel];
    if (view_.exposure != 0) s += std::string("   exposure ") + (view_.exposure > 0 ? "+" : "") + num(view_.exposure);
    const bool diffs = (show_ == kAbsolute || show_ == kSigned) && shown_data(2);
    if (one || range_ == kShownRange || diffs) {
        const int c = std::max(0, channel);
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
    char b[240];
    std::snprintf(b, sizeof b, "MSE %.3g   PSNR %s dB   largest %.4g   %llu of %llu pixels differ", d.mse, std::isfinite(d.psnr) ? num(d.psnr).c_str() : "∞", static_cast<double>(d.most),
                  static_cast<unsigned long long>(d.differ), static_cast<unsigned long long>(d.pixels));
    std::string out = b;
    if (show_ == kThreshold) out += "   " + std::to_string(past_) + " past " + num(threshold_);
    return out;
}

std::string Inspect::dump() const {
    if (state_ == kReading && !a_.data) return "reading";
    if (state_ == kFailed) return "failed (" + error_ + ")";
    const TextureData& t = *a_.data;
    char b[256];
    std::snprintf(b, sizeof b, "ready %s %dx%dx%d step %d tiles %zu made %llu updated %llu", t.format.c_str(), width(), height(), t.channels, step_, tiles_->tiles.size(),
                  static_cast<unsigned long long>(tiles_->made), static_cast<unsigned long long>(tiles_->updated));
    std::string out = b;
    if (remote_) {
        std::snprintf(b, sizeof b, " remote overview %dx%d at step %d parts %u", t.w, t.h, remote_->step, parts_);
        out += b;
        if (part_.data) {
            std::snprintf(b, sizeof b, " part %d,%d %dx%d at step %d", part_x_, part_y_, part_.data->w, part_.data->h, part_step_);
            out += b;
        }
    }
    out += " view " + status();
    if (const std::string f = figures(); !f.empty()) out += " figures " + f;
    if (!error_.empty()) out += " error " + error_;
    if (hover_x >= 0) out += " under " + under();
    return out;
}

}  // namespace blit
