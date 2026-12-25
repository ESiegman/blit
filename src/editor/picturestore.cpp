// The pictures (picturestore.hpp): image files read on threads of their own
// (picture.h: the system's reader) and put on the GPU (Renderer::image_add),
// for an image file's tab, the Markdown preview and notebooks. A picture not
// drawn for a minute is let go; one whose file changes is read again.
// An animation's frames are read together, and go up to the GPU as each is
// first shown; a timer wakes the main loop when the next frame is due, and
// only while one is on show (the frame drawn then is the only one drawn).
// A picture drawn from shapes (SVG) is drawn again at the size it is shown.
// Pictures on the web (the Markdown preview's, when markdown.web_pictures
// is on) are fetched by a reader of their own and kept in blit's cache.
#include "picturestore.hpp"
#include "netlog.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

#include "fsio.hpp"
#include "picture.h"
#include "remote.hpp"
#include "render.hpp"
#include "wake.hpp"

#if !defined(__APPLE__) && !defined(__linux__)
// (No reader on other systems yet: picture_mac.m on a Mac, picture_linux.cpp on Linux.)
extern "C" int blit_picture_read(const void*, size_t, int, BlitPicture* out, char* err, size_t err_size) {
    *out = BlitPicture{};
    if (err && err_size) std::snprintf(err, err_size, "pictures are not read on this system yet");
    return 0;
}
extern "C" int blit_picture_draw(const void*, size_t, int, int, BlitPicture* out, char* err, size_t err_size) { return blit_picture_read(nullptr, 0, 0, out, err, err_size); }
extern "C" void blit_picture_free(BlitPicture* p) {
    if (p) std::free(p->rgba), p->rgba = nullptr;
}
extern "C" const char* blit_picture_readers(void) { return ""; }
extern "C" int blit_frames_read(const void*, size_t, int, size_t, BlitFrames* out) {
    *out = BlitFrames{};
    return 0;
}
extern "C" void blit_frames_free(BlitFrames* f) {
    if (f) std::free(f->rgba), std::free(f->ms), f->rgba = nullptr, f->ms = nullptr;
}
extern "C" int blit_fetch(const char*, int, size_t, char** data, size_t* size, char* err, size_t err_size) {
    *data = nullptr, *size = 0;
    if (err && err_size) std::snprintf(err, err_size, "the web is not read on this system yet");
    return 0;
}
extern "C" BlitPdf* blit_pdf_open(const void*, size_t, char* err, size_t err_size) {
    if (err && err_size) std::snprintf(err, err_size, "PDFs are not read on this system yet");
    return nullptr;
}
extern "C" void blit_pdf_close(BlitPdf*) {}
extern "C" void blit_pdf_stop_when(BlitPdf*, int (*)(void*), void*) {}
extern "C" int blit_pdf_locked(const BlitPdf*) { return 0; }
extern "C" int blit_pdf_unlock(BlitPdf*, const char*) { return 0; }
extern "C" int blit_pdf_pages(const BlitPdf*) { return 0; }
extern "C" void blit_pdf_page_size(const BlitPdf*, int, double* w, double* h) { *w = 612, *h = 792; }
extern "C" int blit_pdf_render(const BlitPdf*, int, double, int, int, int, int, BlitPicture*) { return 0; }
extern "C" int blit_pdf_text(BlitPdf*, int, int, BlitPdfText* out) {
    *out = BlitPdfText{};
    return 0;
}
extern "C" void blit_pdf_text_free(BlitPdfText*) {}
extern "C" int blit_pdf_links(BlitPdf*, int, BlitPdfLink** out) {
    *out = nullptr;
    return 0;
}
extern "C" void blit_pdf_links_free(BlitPdfLink*, int) {}
extern "C" int blit_pdf_outline(BlitPdf*, BlitPdfHeading** out) {
    *out = nullptr;
    return 0;
}
extern "C" void blit_pdf_outline_free(BlitPdfHeading*, int) {}
#endif

namespace blit {

namespace {

constexpr u64 kMostBytes = 256ull << 20;    // a file larger than this is not read
constexpr int kMostSide = 4096;             // a picture larger than this is read smaller
constexpr u64 kMostFrameBytes = 128ull << 20;  // an animation's frames, all together: one larger is read smaller
constexpr u64 kForgetNs = 60'000'000'000ull;  // a picture not drawn for this long is let go
// An animation's frame drawn this long after it was due (not on show
// meanwhile, or a machine too busy to wake blit on time): the next frame,
// and its time from now, rather than catching up. (Not the same frame
// again: a timer always that late, as on GitHub's busy runner, 2026-12-04,
// held it on its first frame for good.)
constexpr u64 kLateNs = 250'000'000ull;
constexpr int kWebMs = 20000;           // a picture on the web: how long it may take to come
constexpr i64 kWebKeepNs = 86'400'000'000'000ll;  // and how long it is kept before it is fetched again

void wake() {
    post_wake(Wake::kPicture);
}

// The animation timer that has fired, by its number (0: none). Its
// callback runs on SDL's timer thread, and only says so.
std::atomic<u64> g_frame_fired{0};

Uint64 SDLCALL frame_due(void* number, SDL_TimerID, Uint64) {
    g_frame_fired.store(reinterpret_cast<uintptr_t>(number));
    wake();
    return 0;
}

i64 stamp_of(const std::string& path) {
    SDL_PathInfo info;
    return !is_remote(path) && SDL_GetPathInfo(path.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0;
}

bool is_web(std::string_view path) { return path.starts_with("http://") || path.starts_with("https://"); }

}  // namespace

// A picture on the web: the copy in blit's cache, if it was fetched in the
// last day; else fetched (by the system) and kept there. One that cannot
// be fetched now is shown from an older copy, if there is one.
bool picture_web_read(const std::string& url, std::string* bytes, std::string* why, std::stop_token st) {
    u64 h = 1469598103934665603ull;
    for (const char c : url) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    char name[40];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(h));
    const std::string dir = cache_dir(), kept = dir.empty() ? std::string() : dir + "/pictures/" + name;
    SDL_PathInfo info;
    const bool have = !kept.empty() && SDL_GetPathInfo(kept.c_str(), &info) && info.type == SDL_PATHTYPE_FILE;
    SDL_Time now = 0;
    SDL_GetCurrentTime(&now);
    if (have && now - info.modify_time < kWebKeepNs && fs_read_whole(kept, bytes, why, kMostBytes, st)) return true;
    char* data = nullptr;
    size_t size = 0;
    char err[200] = "";
    net_log("picture (markdown.web_pictures)", url);
    if (blit_fetch(url.c_str(), kWebMs, kMostBytes, &data, &size, err, sizeof err)) {
        bytes->assign(data, size);
        std::free(data);
        std::string ignored;
        if (!kept.empty() && fs_mkdirs(dir + "/pictures", &ignored)) (void)fs_write(kept, *bytes, &ignored);  // (a cache)
        return true;
    }
    if (have && fs_read_whole(kept, bytes, why, kMostBytes, st)) return true;
    *why = err;
    return false;
}

bool PictureStore::read_file(const std::string& path, std::string* bytes, std::string* why, std::stop_token stop) {
    return is_web(path) ? picture_web_read(path, bytes, why, std::move(stop)) : fs_read_whole(path, bytes, why, kMostBytes, std::move(stop));
}

struct PictureStore::Impl {
    Renderer& gpu;
    u64 gen = 0;  // counts up whenever a picture has been read (or could not be)
    u32 device_gen = gpu.device_generation();  // (the device the ids are of: Renderer::recover)
    std::map<std::string, PictureInfo, std::less<>> known;
    // What a reader is asked to do: read a picture's file, or draw a
    // picture made from shapes again at another size.
    struct Job {
        std::string path;
        int w = 0, h = 0;  // the size to draw it at (0: read the file)
        std::shared_ptr<const std::string> source = {};
        bool check = false;  // (another machine's: read again only if its time there is not `known`)
        i64 known = 0;
    };
    struct Done {
        std::string path;
        BlitPicture pic{};
        BlitFrames frames{};  // an animation's
        std::shared_ptr<const std::string> source;  // a picture drawn from shapes: its file
        std::string error;
        u64 bytes = 0;
        i64 stamp = 0;
        bool clear = false;
        bool redraw = false;  // drawn again at another size
        bool same = false;    // (a check: not changed there, or not to be asked now)
    };
    std::mutex mu;
    std::condition_variable_any cv;
    // Three readers: files here, files on other machines (which may wait
    // for a connection), and pictures on the web (which may wait for a
    // server): neither of the slow ones holds up the others.
    std::deque<Job> todo[3];
    std::vector<Done> done;
    u64 tidied_ns = 0;
    // The timer for the next frame of an animation on show (one at a time:
    // the soonest), and its number.
    SDL_TimerID timer = 0;
    u64 timer_due = 0, timer_number = 0;
    u64 shown_in = ~0ull;  // the frame an animation was last drawn in (when it fires, the frame after that is drawn only if one was on show)
    std::jthread workers[3];

    explicit Impl(Renderer& g) : gpu(g) {
        for (int k = 0; k < 3; ++k) workers[k] = std::jthread([this, k](std::stop_token st) { run(st, todo[k]); });
    }
    ~Impl() {
        if (timer) SDL_RemoveTimer(timer);
        for (std::jthread& w : workers) w.request_stop();
        cv.notify_all();
        for (std::jthread& w : workers)
            if (w.joinable()) w.join();
        for (Done& d : done) blit_picture_free(&d.pic), blit_frames_free(&d.frames);
    }
    void want(Job job) {
        {
            std::lock_guard l(mu);
            std::deque<Job>& q = todo[is_web(job.path) ? 2 : is_remote(job.path) ? 1 : 0];
            // (A drawing at another size not begun yet is not wanted any more: this one is.)
            auto same = std::ranges::find_if(q, [&](const Job& j) { return j.path == job.path && j.w > 0; });
            if (job.w > 0 && same != q.end()) *same = std::move(job);
            else q.push_back(std::move(job));
        }
        cv.notify_all();
    }
    void run(std::stop_token st, std::deque<Job>& queue) {
        for (;;) {
            Job job;
            {
                std::unique_lock l(mu);
                if (!cv.wait(l, st, [&] { return !queue.empty(); })) return;
                job = std::move(queue.front());
                queue.pop_front();
            }
            Done d;
            d.path = job.path;
            char why[200] = "";
            if (job.w > 0) {
                d.redraw = true;
                if (!blit_picture_draw(job.source->data(), job.source->size(), job.w, job.h, &d.pic, why, sizeof why)) d.error = why;
            } else if (const i64 there = job.check ? fs_remote_stamp(job.path) : 0; job.check && (!there || there == job.known)) {
                d.same = true;
            } else {
                d.stamp = stamp_of(job.path);
                std::string bytes;
                if (is_web(job.path) ? picture_web_read(job.path, &bytes, &d.error, st) : fs_read_whole(job.path, &bytes, &d.error, kMostBytes, st, &d.stamp)) {
                    if (!blit_picture_read(bytes.data(), bytes.size(), kMostSide, &d.pic, why, sizeof why)) d.error = why;
                    else if (d.pic.frames > 1) blit_frames_read(bytes.data(), bytes.size(), kMostSide, kMostFrameBytes, &d.frames);
                }
                d.bytes = bytes.size();
                if (d.pic.vector) d.source = std::make_shared<const std::string>(std::move(bytes));
            }
            // (See-through anywhere: in its first frame, or any of an animation's.)
            for (size_t k = 3; d.pic.rgba && k < static_cast<size_t>(d.pic.w) * static_cast<size_t>(d.pic.h) * 4 && !d.clear; k += 4) d.clear = d.pic.rgba[k] != 255;
            for (size_t k = 3; d.frames.rgba && k < static_cast<size_t>(d.frames.w) * static_cast<size_t>(d.frames.h) * 4 * static_cast<size_t>(d.frames.frames) && !d.clear; k += 4)
                d.clear = d.frames.rgba[k] != 255;
            if (st.stop_requested()) {
                blit_picture_free(&d.pic);
                blit_frames_free(&d.frames);
                return;
            }
            {
                std::lock_guard l(mu);
                done.push_back(std::move(d));
            }
            wake();
        }
    }

    void due(u64 at_ns);
};

PictureStore::PictureStore(Renderer& gpu) : impl_(std::make_unique<Impl>(gpu)) {}
PictureStore::~PictureStore() = default;

i64 PictureStore::file_stamp(const std::string& path) { return stamp_of(path); }


// The picture of this file: being read (asked for now, the first time),
// read, or not readable. The pointer is good until the next event.
const PictureInfo* PictureStore::get(const std::string& path) {
    Impl& m = *impl_;
    auto it = m.known.find(path);
    if (it == m.known.end()) {
        it = m.known.emplace(path, PictureInfo{}).first;
        m.want({path});
    }
    it->second.used_ns = now_ns();
    return &it->second;
}

const PictureInfo* PictureStore::made(const std::string& name, const u8* rgba, int w, int h, bool opaque) {
    Impl& m = *impl_;
    auto it = m.known.find(name);
    if (it == m.known.end()) {
        PictureInfo p;
        p.made = true;
        p.pixels = std::make_shared<const std::vector<u8>>(rgba, rgba + static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        p.gpu = m.gpu.image_add(rgba, w, h);
        p.state = p.gpu ? PictureInfo::kReady : PictureInfo::kFailed;
        p.w = p.full_w = w, p.h = p.full_h = h;
        p.clear = !opaque;
        p.kind = "diagram";
        p.bytes = static_cast<u64>(w) * static_cast<u64>(h) * 4;
        it = m.known.emplace(name, std::move(p)).first;
    }
    it->second.used_ns = now_ns();
    return &it->second;
}

size_t PictureStore::unmade(const std::function<bool(const std::string&)>& named) {
    Impl& m = *impl_;
    size_t left = 0;
    std::erase_if(m.known, [&](auto& kv) {
        PictureInfo& p = kv.second;
        if (!p.made) return false;
        if (named(kv.first)) return ++left, false;
        if (p.gpu) m.gpu.image_drop(p.gpu);
        return true;
    });
    return left;
}

namespace {

// An animation's frames, let go of on the GPU.
void drop_frames(Renderer& gpu, PictureInfo& p) {
    for (const u32 id : p.frame_gpu)
        if (id) gpu.image_drop(id);
    p.frame_gpu.clear();
    p.frame_ms.clear();
    p.frames_waiting.reset();
    p.frame = p.played = p.loops = 0;
    p.frame_due_ns = 0;
    p.finished = false;
}

}  // namespace

// Pictures that have been read go onto the GPU; an animation's timer that
// has fired asks for a frame.
bool PictureStore::sync(u64 frame) {
    Impl& m = *impl_;
    bool changed = false;
    if (m.gpu.device_generation() != m.device_gen) {
        m.device_gen = m.gpu.device_generation();
        device_lost();
        changed = true;
    }
    if (const u64 fired = g_frame_fired.exchange(0); fired && fired == m.timer_number) {
        m.timer = 0;
        m.timer_due = 0;
        if (m.shown_in == frame) changed = true;  // (not if the last frame drawn had none on show: it has gone since)
    }
    std::vector<Impl::Done> done;
    {
        std::lock_guard l(m.mu);
        done.swap(m.done);
    }
    for (Impl::Done& d : done) {
        auto it = m.known.find(d.path);
        if (it != m.known.end() && d.redraw) {  // drawn again at the size it is shown
            PictureInfo& p = it->second;
            p.redrawing = false;
            if (d.pic.rgba && p.state == PictureInfo::kReady && p.vector)
                if (const u32 id = m.gpu.image_add(d.pic.rgba, d.pic.w, d.pic.h)) {
                    if (p.gpu) m.gpu.image_drop(p.gpu);
                    p.gpu = id;
                    p.w = d.pic.w, p.h = d.pic.h;
                    p.clear = d.clear;
                }
            changed = true;
        } else if (it != m.known.end() && d.same) {
            it->second.again = false;
        } else if (it != m.known.end()) {
            PictureInfo& p = it->second;
            p.stamp = d.stamp;
            if (!d.error.empty()) {
                if (p.state != PictureInfo::kReady) {  // (one that was there stays, if reading it again fails: it may be being written)
                    p.state = PictureInfo::kFailed;
                    p.error = d.error;
                }
            } else if (const u32 id = m.gpu.image_add(d.pic.rgba, d.pic.w, d.pic.h)) {
                if (p.gpu) m.gpu.image_drop(p.gpu);
                drop_frames(m.gpu, p);
                p.gpu = id;
                p.state = PictureInfo::kReady;
                p.w = d.pic.w, p.h = d.pic.h, p.full_w = d.pic.full_w, p.full_h = d.pic.full_h;
                p.frames = d.pic.frames;
                p.kind = d.pic.kind;
                p.bytes = d.bytes;
                p.clear = d.clear;
                p.vector = d.pic.vector;
                p.redrawing = false;
                p.source = std::move(d.source);
                p.error.clear();
                if (d.frames.frames > 1) {  // an animation: its frames go up as they are shown
                    p.frame_gpu.assign(static_cast<size_t>(d.frames.frames), 0);
                    p.frame_ms.assign(d.frames.ms, d.frames.ms + d.frames.frames);
                    p.frames_waiting = std::shared_ptr<u8>(d.frames.rgba, std::free);
                    d.frames.rgba = nullptr;
                    p.frames_w = d.frames.w, p.frames_h = d.frames.h;
                    p.loops = static_cast<u32>(std::max(0, d.frames.loops));
                }
            } else if (p.state != PictureInfo::kReady) {
                p.state = PictureInfo::kFailed;
                p.error = "the GPU would not take it";
            }
            p.again = false;
            ++m.gen;
            changed = true;
        }
        blit_picture_free(&d.pic);
        blit_frames_free(&d.frames);
    }
    return changed;
}

// What to draw of a picture now (picture() has been asked for it): an
// animation's frame, played as the time goes while it is drawn, and paused
// while it is not (its next frame drawn when it is due, by the timer); a
// picture drawn from shapes drawn again when it is shown at another size.
u32 PictureStore::gpu(const std::string& path, double w, double h, u64 frame) {
    Impl& m = *impl_;
    auto it = m.known.find(path);
    if (it == m.known.end() || it->second.state != PictureInfo::kReady) return 0;
    PictureInfo& p = it->second;
    if (p.vector && p.source && w >= 1 && h >= 1) {
        // Drawn as large as the largest it is shown at (at most 4096 pixels a
        // side, as any picture), when that is larger than the drawing by
        // more than a little; smaller again only when it has been shown at
        // under half the size for two frames (two views of it at two sizes
        // share the larger drawing, and do not ask for each in turn).
        const double k = std::min(1.0, kMostSide / std::max(w, h));
        const int want_w = static_cast<int>(std::max(1.0, std::round(w * k))), want_h = static_cast<int>(std::max(1.0, std::round(h * k)));
        if (p.shown_frame != frame) {
            p.before_w = p.shown_w, p.before_h = p.shown_h;
            p.shown_w = p.shown_h = 0;
            p.shown_frame = frame;
        }
        p.shown_w = std::max(p.shown_w, want_w), p.shown_h = std::max(p.shown_h, want_h);
        const int most_w = std::max(p.shown_w, p.before_w), most_h = std::max(p.shown_h, p.before_h);
        if (p.redrawing) {
        } else if (p.shown_w > p.w + std::max(2, p.w / 50) || p.shown_h > p.h + std::max(2, p.h / 50)) {
            p.redrawing = true;
            m.want({path, p.shown_w, p.shown_h, p.source});
        } else if (most_w * 2 < p.w && most_h * 2 < p.h) {
            p.redrawing = true;
            m.want({path, most_w, most_h, p.source});
        }
    }
    const size_t n = p.frame_gpu.size();
    if (n < 2) return p.gpu;
    m.shown_in = frame;
    const u64 now = now_ns();
    if (!p.finished) {
        if (!p.frame_due_ns) {
            p.frame_due_ns = now + p.frame_ms[p.frame] * 1'000'000ull;  // (it starts, or goes on, from the frame it is at)
        } else if (now + 2'000'000 >= p.frame_due_ns) {  // (a timer a hair early is on time)
            auto next = [&] {  // (false: it has played its loops, and stays on its last frame)
                if (p.frame + 1 < n) {
                    ++p.frame;
                } else if (++p.played, p.loops && p.played >= p.loops) {
                    p.finished = true;
                    p.frame_due_ns = 0;
                    return false;
                } else {
                    p.frame = 0;
                }
                return true;
            };
            if (now > p.frame_due_ns + kLateNs) {
                if (next()) p.frame_due_ns = now + p.frame_ms[p.frame] * 1'000'000ull;
            } else {
                while (p.frame_due_ns && now + 2'000'000 >= p.frame_due_ns && next()) p.frame_due_ns += p.frame_ms[p.frame] * 1'000'000ull;
            }
        }
        if (p.frame_due_ns) m.due(p.frame_due_ns);
    }
    // The frame, up to the GPU the first time it is shown (the frames let go of once all are up).
    u32& id = p.frame_gpu[p.frame];
    if (!id && p.frames_waiting) {
        const size_t one = static_cast<size_t>(p.frames_w) * static_cast<size_t>(p.frames_h) * 4;
        id = m.gpu.image_add(p.frames_waiting.get() + one * p.frame, p.frames_w, p.frames_h);
        if (std::ranges::all_of(p.frame_gpu, [](u32 g) { return g != 0; })) p.frames_waiting.reset();
    }
    return id ? id : p.gpu;
}

// A frame has been drawn with no animation on show (its tab gone behind
// another, or closed): the timer set for its next frame is let go, so that
// nothing wakes the main loop for it. Shown again, it sets one again from
// where it was (gpu).
void PictureStore::drawn(u64 frame) {
    Impl& m = *impl_;
    if (!m.timer || m.shown_in == frame) return;
    SDL_RemoveTimer(m.timer);
    m.timer = 0;
    m.timer_due = 0;
    ++m.timer_number;  // (one that fired meanwhile, not yet heard: not this one's)
}

// The main loop woken when the soonest frame of an animation on show is due.
void PictureStore::Impl::due(u64 at_ns) {
    Impl& s = *this;
    if (s.timer && s.timer_due <= at_ns) return;  // (one as soon, or sooner, is set)
    if (s.timer) SDL_RemoveTimer(s.timer);
    const u64 now = now_ns();
    s.timer_due = at_ns;
    s.timer_number = s.timer_number + 1;
    s.timer = SDL_AddTimerNS(std::max<u64>(at_ns > now ? at_ns - now : 0, 1'000'000), frame_due, reinterpret_cast<void*>(static_cast<uintptr_t>(s.timer_number)));
}

// Pictures whose files have changed are read again (another machine's
// looked at there first, on its reader's thread).
void PictureStore::recheck() {
    Impl& m = *impl_;
    for (auto& [path, p] : m.known) {
        if (p.state == PictureInfo::kReading || p.again || p.made || is_web(path)) continue;
        const bool there = is_remote(path);
        if (!there && stamp_of(path) == p.stamp) continue;
        p.again = true;
        m.want({path, 0, 0, {}, there, p.stamp});
    }
}

// Pictures nobody has drawn for a minute are let go (those `keep` names, of open image tabs, are kept).
void PictureStore::tidy(std::span<const std::string> keep) {
    Impl& m = *impl_;
    const u64 now = now_ns();
    if (now - m.tidied_ns < 5'000'000'000ull) return;
    m.tidied_ns = now;
    for (const std::string& path : keep)
        if (auto it = m.known.find(path); it != m.known.end()) it->second.used_ns = now;
    std::erase_if(m.known, [&](auto& kv) {
        PictureInfo& p = kv.second;
        if (p.state == PictureInfo::kReading || p.again || p.redrawing || now - p.used_ns < kForgetNs) return false;
        if (p.gpu) m.gpu.image_drop(p.gpu);
        drop_frames(m.gpu, p);
        return true;
    });
}

void PictureStore::device_lost() {
    Impl& m = *impl_;
    for (auto& [path, p] : m.known) {
        p.frame_gpu.assign(p.frame_gpu.size(), 0);
        if (p.made) {
            p.gpu = p.pixels ? m.gpu.image_add(p.pixels->data(), p.w, p.h) : 0;
            if (!p.gpu) p.state = PictureInfo::kFailed;
        } else if (p.state == PictureInfo::kReady && !p.again) {
            // (An animation's frames come with it; one drawn from shapes is
            // drawn again at the size it was.)
            p.again = true;
            m.want({path});
        }
    }
    ++m.gen;
}

u64 PictureStore::gpu_bytes() const {
    u64 n = 0;
    for (const auto& [path, p] : impl_->known) {
        n += static_cast<u64>(std::max(p.w, 0)) * static_cast<u64>(std::max(p.h, 0)) * 4;
        if (p.frame_gpu.size() > 1) n += static_cast<u64>(p.frame_gpu.size() - 1) * static_cast<u64>(std::max(p.frames_w, 0)) * static_cast<u64>(std::max(p.frames_h, 0)) * 4;
    }
    return n;
}

bool PictureStore::busy() const {
    const Impl& m = *impl_;
    for (const auto& [path, p] : m.known)
        if (p.state == PictureInfo::kReading || p.again || p.redrawing) return true;
    return false;
}

u64 PictureStore::gen() const { return impl_->gen; }

}  // namespace blit
