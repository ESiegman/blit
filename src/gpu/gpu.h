/* The GPU, as blit uses it: one window (or an offscreen image), a glyph
 * atlas, the cells of a frame, and a list of draws. A draw is the one
 * triangle that covers the window, cut to a rectangle, through one of a few
 * pipelines, with its own uniforms.
 *
 * More windows than the first may share the device (blit_gpu_window_add):
 * a frame is drawn into whichever blit_gpu_window_use() names.
 *
 * Metal on Apple's systems (gpu_metal.m), Vulkan everywhere else
 * (gpu_vulkan.cpp). The interface is C because the Metal side is
 * Objective-C, built by Apple's compiler: nothing of C++ crosses it.
 *
 * A frame: blit_gpu_begin() waits until the memory of a frame is free and
 * says how big the target is; the cells are written straight into the
 * memory the GPU reads (blit_gpu_cells(), no copy); blit_gpu_end() draws
 * and shows the frame. */
#ifndef BLIT_GPU_H
#define BLIT_GPU_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BlitGpu BlitGpu;

/* The pipelines: the text view's shader and its two other builds, the
 * boxes' shader, its other build, that one blended over what is there, and
 * pictures, each from a colour image of its own: blended, and written
 * straight (one with nothing see-through, which hides what is under it). */
enum {
    BLIT_PIPE_TEXT,
    BLIT_PIPE_TEXT_FX,
    BLIT_PIPE_TEXT_DIM,
    BLIT_PIPE_POPUP,
    BLIT_PIPE_POPUP_FX,
    BLIT_PIPE_POPUP_BLEND,
    BLIT_PIPE_IMAGE,
    BLIT_PIPE_IMAGE_SOLID,
    BLIT_PIPE_COUNT
};

enum { BLIT_PRESENT_VSYNC, BLIT_PRESENT_IMMEDIATE, BLIT_PRESENT_MAILBOX };
/* BLIT_FRAME_LOST: the device, or the window's surface, is gone (a GPU
 * reset, a driver after suspend, a compositor that restarted, a GPU that
 * stopped answering): nothing more can be drawn with it, and it is to be
 * destroyed and made again. */
enum { BLIT_FRAME_LOST = -2, BLIT_FRAME_FAILED = -1, BLIT_FRAME_SKIPPED = 0, BLIT_FRAME_DRAWN = 1 };

/* One shader: compiled (a Metal library, SPIR-V) or source (MSL). */
typedef struct BlitGpuShader {
    const void* code;
    size_t size;
    int source; /* 1: source text, compiled when the device is made */
} BlitGpuShader;

/* The vertex shader, then the fragment shaders of BLIT_PIPE_TEXT to
 * BLIT_PIPE_POPUP_FX (BLIT_PIPE_POPUP_BLEND uses BLIT_PIPE_POPUP_FX's), and
 * BLIT_PIPE_IMAGE's (BLIT_PIPE_IMAGE_SOLID's too). */
typedef struct BlitGpuShaders {
    BlitGpuShader vertex;
    BlitGpuShader fragment[BLIT_PIPE_POPUP_FX + 1];
    BlitGpuShader image;
} BlitGpuShaders;

typedef struct BlitGpuDraw {
    uint32_t pipeline;
    uint32_t uniforms;         /* which of the frame's uniform blocks */
    int32_t x, y, w, h;        /* the rectangle it is cut to, in pixels */
    uint32_t image;            /* BLIT_PIPE_IMAGE(_SOLID): which picture (blit_gpu_image_add()) */
} BlitGpuDraw;

/* A frame that reached the screen: which of the first window's (its
 * blit_gpu_presented() then), and when, on now_ns()'s clock (0: it never
 * did, a later one took its place). */
typedef struct BlitGpuShown {
    uint64_t frame;
    uint64_t at_ns;
} BlitGpuShown;

typedef struct BlitGpuTimes {
    uint64_t free_ns;    /* waiting for a frame's memory to be free (the GPU is behind) */
    uint64_t target_ns;  /* waiting for an image of the window to draw into */
    uint64_t encode_ns;  /* the glyph atlas and the draws, made into commands */
    uint64_t submit_ns;  /* the commands handed to the GPU, the image shown */
} BlitGpuTimes;

/* view: the window's CAMetalLayer (Metal) or its SDL_Window (Vulkan, which
 * makes its surface from it); null for offscreen use only. frames: how
 * many frames may be under way at once (1 to 3). cache_dir: where compiled
 * pipelines are kept from one run to the next (null: they are not). On
 * failure: null, and why in err. */
/* The GPU to draw with where there are two (window.gpu): "auto" (the
 * default: the faster one, the one built in on a machine with a battery),
 * "integrated" or "discrete"; called before blit_gpu_create.
 * BLIT_GPU_PREFER in the environment, one run's, says the same and wins
 * over it (gpu_pick.hpp). Metal draws with the GPU that shows the window
 * and takes no notice. */
void blit_gpu_prefer(const char* which);
BlitGpu* blit_gpu_create(void* view, const BlitGpuShaders* shaders, int frames, int debug, const char* cache_dir, char* err, size_t err_size);
void blit_gpu_destroy(BlitGpu* g);
const char* blit_gpu_name(const BlitGpu* g);
/* How it draws, in a line for --doctor: the window's pixel format, how
 * many of its images are under way, and how it waits for them. */
const char* blit_gpu_info(const BlitGpu* g);
/* The device is gone (see BLIT_FRAME_LOST): every frame from now on is
 * BLIT_FRAME_LOST. */
int blit_gpu_lost(const BlitGpu* g);
/* For the tests: the device taken as lost from now on (it is not), so
 * that what is done when one is lost runs where no GPU can be broken. */
void blit_gpu_test_lose(BlitGpu* g);
/* What making the device took: the shader libraries, the pipelines, and
 * whether the pipelines came from the cache in cache_dir (Vulkan's: with
 * Metal macOS keeps its own, and cached is 0). */
void blit_gpu_setup_times(const BlitGpu* g, uint64_t* library_ns, uint64_t* pipelines_ns, int* cached);

/* 0 if the window has no such mode (Metal has no mailbox). */
int blit_gpu_set_present(BlitGpu* g, int mode);
/* How many images of the window may be drawn or waiting to be shown (2 or
 * 3). Fewer: what is drawn is on the screen sooner; more: frames drawn one
 * after another keep their pace better. 0 if there is no window. */
int blit_gpu_set_images(BlitGpu* g, int n);
/* Another window drawn by the same device, with the same atlas, pictures
 * and pipelines: view as for blit_gpu_create. Its id (above 0; the first
 * window's is 0), or 0 if it cannot be (no first window, a display the
 * device cannot show on). */
int blit_gpu_window_add(BlitGpu* g, void* view);
void blit_gpu_window_drop(BlitGpu* g, int id);
/* Which window frames are drawn into from now on (a frame begun in another
 * is given up). 0 if there is no such window. */
int blit_gpu_window_use(BlitGpu* g, int id);
int blit_gpu_set_offscreen(BlitGpu* g, int w, int h); /* 0, 0: the window again */
int blit_gpu_set_atlas(BlitGpu* g, int w, int h);
/* Rows y0 to y1 (not y1) of the atlas have changed; pixels is all of it,
 * one byte a pixel. They reach the GPU with the next frame. */
void blit_gpu_atlas_rows(BlitGpu* g, const uint8_t* pixels, int y0, int y1);
/* The colour atlas (colour emoji: the font's colour slots, its last rows),
 * w * h pixels of RGBA, premultiplied, made empty; and rows y0 to y1 of it
 * replaced (rgba is all of it). Rare (a new emoji): each waits for the GPU. */
int blit_gpu_set_colours(BlitGpu* g, int w, int h);
void blit_gpu_colour_rows(BlitGpu* g, const uint8_t* rgba, int y0, int y1);

/* A picture, for BLIT_PIPE_IMAGE draws: w * h pixels of 4 bytes, RGBA,
 * the colours already multiplied by their alpha. It is on the GPU from the
 * next frame on (smaller copies of it too, for when it is drawn smaller).
 * Returns its id (above 0), or 0 if it could not be made. */
uint32_t blit_gpu_image_add(BlitGpu* g, const uint8_t* rgba, int w, int h);
/* The same without its smaller copies: for a picture that is changed
 * often (the inspector's tiles) and drawn no smaller than it is. */
uint32_t blit_gpu_image_add_flat(BlitGpu* g, const uint8_t* rgba, int w, int h);
/* A rectangle of a picture made again: w * h pixels (rows packed) at x, y,
 * from the next frame on; frames under way draw what they had. Its smaller
 * copies are made again too, where it has them. 0 where it could not be
 * (no such picture, a rectangle past its edge). */
int blit_gpu_image_update(BlitGpu* g, uint32_t id, int x, int y, int w, int h, const uint8_t* rgba);
/* Done with: frames under way that draw it still have it. */
void blit_gpu_image_drop(BlitGpu* g, uint32_t id);

/* want_w, want_h: the window's size in pixels (ignored offscreen). Returns
 * BLIT_FRAME_DRAWN with the target's size, BLIT_FRAME_SKIPPED when there is
 * nothing to draw into (a minimized window), BLIT_FRAME_FAILED, or
 * BLIT_FRAME_LOST. */
int blit_gpu_begin(BlitGpu* g, int want_w, int want_h, int* w, int* h, BlitGpuTimes* t);
/* Memory for this frame's cells, which the shaders read as they are. Null
 * if it cannot be had. */
uint32_t* blit_gpu_cells(BlitGpu* g, uint32_t count);
/* uniforms: count blocks of `stride` bytes, the draws pick theirs. */
int blit_gpu_end(BlitGpu* g, const void* uniforms, size_t stride, size_t blocks, const BlitGpuDraw* draws, uint32_t count, BlitGpuTimes* t);
/* A frame begun and not to be drawn after all. */
void blit_gpu_cancel(BlitGpu* g);

/* How many frames of the first window have been handed to the display. */
uint64_t blit_gpu_presented(const BlitGpu* g);
/* Those that have reached the screen since the last call, up to max of
 * them, oldest first: how many. Not every frame is heard of: only those
 * whose showing was waited for (Vulkan), so that its time is known. */
int blit_gpu_shown(BlitGpu* g, BlitGpuShown* out, int max);

void blit_gpu_wait_idle(BlitGpu* g);
/* The offscreen target as RGBA bytes (w * h * 4 of them). */
int blit_gpu_read_pixels(BlitGpu* g, uint8_t* rgba, int w, int h);

#ifdef __cplusplus
}
#endif

#endif
