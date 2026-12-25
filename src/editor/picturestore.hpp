#pragma once
// The pictures: image files read on threads of their own (picture.h: the
// system's reader) and put on the GPU, for an image file's tab, the
// Markdown preview and notebooks (picturestore.cpp says how). Each is asked
// for by its path, and is reading, read, or not readable; one not drawn for
// a minute is let go, one whose file changes is read again. An animation is
// played as it is drawn (a timer wakes the main loop for its next frame,
// only while one is on show); a picture drawn from shapes (SVG) is drawn
// again at the size it is shown. What a reader has done wakes the main loop
// as Wake::kPicture.
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

class Renderer;

// A picture on the web, from blit's cache when it was fetched in the last
// day (a worker's call; only with markdown.web_pictures).
bool picture_web_read(const std::string& url, std::string* bytes, std::string* why, std::stop_token st);

// A picture read from its file (or made in memory) and put on the GPU.
struct PictureInfo {
    enum : u8 { kReading, kReady, kFailed };
    u8 state = kReading;
    bool clear = false;   // some of it is see-through
    bool again = false;   // being read again (its file changed); what is here stays until then
    u32 gpu = 0;          // the renderer's id for it
    int w = 0, h = 0;     // as read (smaller than it is, if it is very large)
    int full_w = 0, full_h = 0, frames = 1;
    std::string kind, error;
    u64 bytes = 0;        // the file's size
    i64 stamp = 0;        // its change time when it was read (a file here)
    u64 used_ns = 0;      // when it was last drawn or asked about
    // An animation (a GIF, an animated PNG or WebP): each frame's picture on
    // the GPU (0: not yet; it goes up the first time it is shown), how long
    // each shows, the frames not up yet (let go once all are), which one is
    // shown, until when (0: it is not playing), and how many times it has
    // played through, of how many (0: for ever).
    std::vector<u32> frame_gpu, frame_ms;
    std::shared_ptr<u8> frames_waiting;
    int frames_w = 0, frames_h = 0;
    u32 frame = 0, played = 0, loops = 0;
    u64 frame_due_ns = 0;
    bool finished = false;
    // Drawn from shapes (an SVG): drawn again at the size it is shown, from
    // its file's bytes, one size at a time; the largest size it was shown
    // at in the frame it was last drawn in, and in the frame before that.
    bool vector = false, redrawing = false;
    bool made = false;  // made in memory (a diagram's), not read from a file
    std::shared_ptr<const std::vector<u8>> pixels;  // (a made one's, w * h RGBA: put on the GPU again if its device is made again)
    std::shared_ptr<const std::string> source;
    u64 shown_frame = 0;
    int shown_w = 0, shown_h = 0, before_w = 0, before_h = 0;
};

class PictureStore {
public:
    explicit PictureStore(Renderer& gpu);
    ~PictureStore();
    PictureStore(const PictureStore&) = delete;
    PictureStore& operator=(const PictureStore&) = delete;

    static i64 file_stamp(const std::string& path);  // a file here: its change time (0 there, or none)

    // A picture's file as get() reads it, on any thread: here, on another machine, on the web.
    static bool read_file(const std::string& path, std::string* bytes, std::string* why, std::stop_token stop);

    // The picture of this file: being read (asked for now, the first time),
    // read, or not readable. The pointer is good until the next sync or tidy.
    const PictureInfo* get(const std::string& path);
    // A picture made in memory (a diagram's), by a name of its own: put on
    // the GPU the first time it is asked for (and again if it has been let go).
    const PictureInfo* made(const std::string& name, const u8* rgba, int w, int h, bool opaque = false);  // (opaque: no checkerboard behind it)
    // Those made pictures that `named` says no one names any more, let go
    // of now (on the GPU too); how many made ones are left.
    size_t unmade(const std::function<bool(const std::string&)>& named);
    // What to draw of it now, shown w by h pixels, in frame `frame`: an
    // animation's frame (its next asked for when it is due), a drawing from
    // shapes made again at that size if it was made at another.
    u32 gpu(const std::string& path, double w, double h, u64 frame);

    // What the readers have done put on the GPU, and an animation's timer
    // heard; whether something on show changed (`frame`: the last drawn).
    bool sync(u64 frame);
    void drawn(u64 frame);  // (a frame drawn: no animation on show in it, its timer let go)
    void recheck();         // those whose files have changed read again
    void tidy(std::span<const std::string> keep);  // those not drawn for a minute let go, but `keep`
    // The GPU's device was made again (Renderer::recover): every picture's
    // id is of the device gone. Those made in memory go up again now; those
    // read from files are read again (the old id, drawn as nothing, stays
    // until then). sync() does this when it sees the device's generation go
    // up.
    void device_lost();
    bool busy() const;
    u64 gpu_bytes() const;  // what the pictures read or made take on the GPU, about (w * h * 4 a frame)
    u64 gen() const;  // counts up whenever a picture has been read (or could not be)

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit
