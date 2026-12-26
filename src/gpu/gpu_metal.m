// The GPU on Apple's systems: Metal, used straight. See gpu.h.
//
// Each frame under way has memory of its own for the cells, which the CPU
// writes and the GPU reads where it is (shared memory: one memory on Apple
// silicon; a Mac with a GPU of its own reads it across the bus). Uniforms
// go into the commands themselves (setFragmentBytes). The glyph atlas
// lives in GPU memory and is copied to only on the frames that add glyphs.
// Compiled pipelines are kept in a cache folder (a binary archive), so a
// run after the first does not compile them again. Pictures are textures of
// their own, with their smaller copies (mipmaps), sampled smoothly.
//
// Objective-C with automatic reference counting; built by Apple's
// compiler, which can read Apple's framework headers (GCC cannot).
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <dispatch/dispatch.h>
#include <os/lock.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "gpu.h"

enum { kMaxFrames = 3 };
enum { kSeen = 16 };  // the frames that reached the screen kept until they are asked for
// Memory a picture is copied to the GPU from: a few kept, each for the next
// picture once the GPU has copied from it (a minimap's tile is about a
// megabyte), and a bigger picture's (a page, a photograph) its own.
enum { kStagings = 4, kStagingMost = 4 << 20 };
// The longest a frame's memory is waited for: a GPU that has not finished a
// frame in this long is behind for good (it has stopped) and is taken as
// lost, rather than the event loop waiting on it for ever.
static const int64_t kFrameWaitNs = 10 * (int64_t)NSEC_PER_SEC;

static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void say(char* err, size_t size, NSString* what, NSError* why) {
    if (!err || !size) return;
    NSString* all = why ? [NSString stringWithFormat:@"%@: %@", what, why.localizedDescription] : what;
    snprintf(err, size, "%s", all.UTF8String ? all.UTF8String : "Metal error");
}

@interface BlitMetal : NSObject {
@public
    id<MTLDevice> device;
    id<MTLCommandQueue> queue;
    CAMetalLayer* layer;  // the window frames are drawn into now
    CAMetalLayer* first;  // the window it was made with
    NSMutableDictionary<NSNumber*, CAMetalLayer*>* layers;  // the others (blit_gpu_window_add), by id
    int next_layer;
    MTLPixelFormat format;
    id<MTLRenderPipelineState> pipes[BLIT_PIPE_COUNT];
    id<MTLSamplerState> sampler;
    id<MTLSamplerState> smooth;  // (pictures')
    NSMutableDictionary<NSNumber*, id<MTLTexture>>* pictures;
    uint32_t next_picture;
    id<MTLBuffer> picture_staging[kStagings];
    id<MTLCommandBuffer> picture_copy[kStagings];  // (the copy from each, until it is done)
    MTLRenderPassDescriptor* pass;  // the same one each frame, with that frame's image put in
    id<MTLTexture> atlas;
    id<MTLTexture> colours;  // (colour emoji: the font's colour slots, RGBA)
    int colours_w, colours_h;
    id<MTLTexture> offscreen;
    int off_w, off_h, atlas_w, atlas_h;
    // Per frame under way: its cells, and the atlas rows it carries to the GPU.
    id<MTLBuffer> cells[kMaxFrames];
    id<MTLBuffer> staging[kMaxFrames];
    int frames, slot;
    dispatch_semaphore_t free_frames;
    BOOL begun;
    id<CAMetalDrawable> drawable;
    id<MTLTexture> target;
    BOOL atlas_pending;
    int atlas_y0, atlas_y1;
    id<MTLCommandBuffer> last;
    char name[160];
    char info[160];
    // The device is gone (BLIT_FRAME_LOST): a command buffer ended with the
    // GPU removed (an eGPU unplugged) or its use taken away. Set from the
    // completion handlers' thread (__atomic builtins).
    int lost;
    BOOL hung;  // it did not finish something in kFrameWaitNs (lost is set too): not waited for again
    // The first window's frames that have reached the screen, as its images
    // say so (on a thread of the system's: under the lock).
    os_unfair_lock seen_lock;
    BlitGpuShown seen[kSeen];
    uint64_t seen_count, seen_taken;
    uint64_t presented;  // (how many it has been given)
    uint64_t library_ns, pipelines_ns;
    int cached;
    dispatch_group_t caching;  // pipelines being put into the cache, after startup
}
@end

@implementation BlitMetal
@end

static BlitMetal* M(const BlitGpu* g) { return (__bridge BlitMetal*)(const void*)g; }

static void took_too_long(BlitMetal* m) {
    if (!m->hung) fprintf(stderr, "blit: metal: the GPU has not finished its work in %lld s: taken as lost\n", (long long)(kFrameWaitNs / (int64_t)NSEC_PER_SEC));
    m->hung = YES;
    __atomic_store_n(&m->lost, 1, __ATOMIC_RELEASE);
}

// A command buffer that ended in an error that leaves the device unusable:
// noted in `lost` (the BlitMetal's own, which outlives every command buffer:
// blit_gpu_destroy waits for them, and leaves it be if they do not end).
static void note_error(id<MTLCommandBuffer> c, int* lost) {
    if (c.status != MTLCommandBufferStatusError || !c.error) return;
    const NSInteger code = c.error.code;
    if (code == MTLCommandBufferErrorDeviceRemoved || code == MTLCommandBufferErrorAccessRevoked) __atomic_store_n(lost, 1, __ATOMIC_RELEASE);
}

// Waits for a command buffer to end, for so long: one that has not by then
// never will, and the device is taken as lost. NO then (and at once for any
// asked about after that which has not ended either).
static BOOL wait_done(BlitMetal* m, id<MTLCommandBuffer> c) {
    if (!c || c.status >= MTLCommandBufferStatusCompleted) return YES;
    if (m->hung) return NO;
    // (Metal's own wait has no limit: made on a thread of the system's,
    // which stays with a command buffer that does not end.)
    dispatch_group_t ended = dispatch_group_create();
    dispatch_group_async(ended, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{ [c waitUntilCompleted]; });
    if (dispatch_group_wait(ended, dispatch_time(DISPATCH_TIME_NOW, kFrameWaitNs)) == 0) return YES;
    took_too_long(m);
    return NO;
}

static id<MTLLibrary> library(id<MTLDevice> device, BlitGpuShader s, NSError** e) {
    if (s.source) {
        NSString* src = [[NSString alloc] initWithBytes:s.code length:s.size encoding:NSUTF8StringEncoding];
        if (!src) return nil;
        return [device newLibraryWithSource:src options:nil error:e];  // (the defaults, as SDL_GPU had them)
    }
    dispatch_data_t data = dispatch_data_create(s.code, s.size, dispatch_get_main_queue(), DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    return [device newLibraryWithData:data error:e];
}

// FNV-1a, for the name of the cache: the shaders, the GPU, the system.
static uint64_t mix(uint64_t h, const void* p, size_t n) {
    const uint8_t* b = (const uint8_t*)p;
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

static void layer_setup(BlitMetal* m, CAMetalLayer* layer) {
    layer.device = m->device;
    layer.pixelFormat = m->format;
    layer.framebufferOnly = YES;
    layer.opaque = YES;
    CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    layer.colorspace = srgb;
    CGColorSpaceRelease(srgb);
    layer.maximumDrawableCount = 3;
    layer.displaySyncEnabled = YES;
    layer.allowsNextDrawableTimeout = YES;
}

void blit_gpu_prefer(const char* which) { (void)which; }  // (the layer's preferredDevice: the GPU that shows the window)

BlitGpu* blit_gpu_create(void* view, const BlitGpuShaders* shaders, int frames, int debug, const char* cache_dir, char* err, size_t err_size) {
    @autoreleasepool {
        if (debug) setenv("MTL_DEBUG_LAYER", "1", 1);
        BlitMetal* m = [BlitMetal new];
        m->layer = (__bridge CAMetalLayer*)view;
        m->device = m->layer.preferredDevice ? m->layer.preferredDevice : MTLCreateSystemDefaultDevice();
        if (!m->device) {
            say(err, err_size, @"no Metal device", nil);
            return NULL;
        }
        m->queue = [m->device newCommandQueue];
        // What SDL_GPU set, which is what the system's own windows use: 8-bit
        // BGRA in sRGB, three images, drawn only by rendering into them.
        m->format = view ? MTLPixelFormatBGRA8Unorm : MTLPixelFormatRGBA8Unorm;
        if (m->layer) layer_setup(m, m->layer);
        m->first = m->layer;
        m->layers = [NSMutableDictionary new];
        m->seen_lock = OS_UNFAIR_LOCK_INIT;
        m->frames = frames < 1 ? 2 : frames > kMaxFrames ? kMaxFrames : frames;
        m->free_frames = dispatch_semaphore_create(m->frames);
        snprintf(m->name, sizeof m->name, "metal (%s)", m->device.name.UTF8String);

        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterNearest;
        sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
        sd.sAddressMode = sd.tAddressMode = sd.rAddressMode = MTLSamplerAddressModeClampToEdge;
        m->sampler = [m->device newSamplerStateWithDescriptor:sd];
        sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear;
        sd.mipFilter = MTLSamplerMipFilterLinear;
        m->smooth = [m->device newSamplerStateWithDescriptor:sd];
        m->pictures = [NSMutableDictionary dictionary];

        // The shaders.
        NSError* e = nil;
        const uint64_t t0 = now_ns();
        id<MTLLibrary> vlib = library(m->device, shaders->vertex, &e);
        id<MTLFunction> vfn = [vlib newFunctionWithName:@"main0"];
        if (!vfn) {
            say(err, err_size, @"the vertex shader", e);
            return NULL;
        }
        id<MTLFunction> ffn[BLIT_PIPE_POPUP_FX + 2];
        for (int i = 0; i <= BLIT_PIPE_POPUP_FX + 1; ++i) {
            id<MTLLibrary> lib = library(m->device, i <= BLIT_PIPE_POPUP_FX ? shaders->fragment[i] : shaders->image, &e);
            ffn[i] = [lib newFunctionWithName:@"main0"];
            if (!ffn[i]) {
                say(err, err_size, @"a fragment shader", e);
                return NULL;
            }
        }
        const uint64_t t1 = now_ns();
        m->library_ns = t1 - t0;

        // The pipelines, from the cache if they are in it.
        uint64_t key = 1469598103934665603ull;
        key = mix(key, shaders->vertex.code, shaders->vertex.size);
        for (int i = 0; i <= BLIT_PIPE_POPUP_FX; ++i) key = mix(key, shaders->fragment[i].code, shaders->fragment[i].size);
        key = mix(key, shaders->image.code, shaders->image.size);
        const char* dev = m->device.name.UTF8String;
        key = mix(key, dev, strlen(dev));
        NSString* os = [NSProcessInfo processInfo].operatingSystemVersionString;
        key = mix(key, os.UTF8String, strlen(os.UTF8String));
        key = mix(key, &m->format, sizeof m->format);
        NSURL* url = nil;
        id<MTLBinaryArchive> archive = nil;
        if (cache_dir && *cache_dir) {
            mkdir(cache_dir, 0755);
            url = [NSURL fileURLWithPath:[NSString stringWithFormat:@"%s/pipelines-%016llx.metallib", cache_dir, (unsigned long long)key]];
            MTLBinaryArchiveDescriptor* ad = [MTLBinaryArchiveDescriptor new];
            struct stat st;
            if (stat(url.fileSystemRepresentation, &st) == 0) ad.url = url;
            archive = [m->device newBinaryArchiveWithDescriptor:ad error:nil];
            if (!archive && ad.url) {  // (a cache that will not load is made afresh)
                ad.url = nil;
                archive = [m->device newBinaryArchiveWithDescriptor:ad error:nil];
            }
        }
        NSMutableArray<MTLRenderPipelineDescriptor*>* missing = [NSMutableArray array];
        m->cached = archive != nil;
        for (int p = 0; p < BLIT_PIPE_COUNT; ++p) {
            MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
            pd.vertexFunction = vfn;
            pd.fragmentFunction = ffn[p == BLIT_PIPE_POPUP_BLEND ? BLIT_PIPE_POPUP_FX : p >= BLIT_PIPE_IMAGE ? BLIT_PIPE_POPUP_FX + 1 : p];
            pd.inputPrimitiveTopology = MTLPrimitiveTopologyClassTriangle;
            MTLRenderPipelineColorAttachmentDescriptor* ca = pd.colorAttachments[0];
            ca.pixelFormat = m->format;
            if (p == BLIT_PIPE_POPUP_BLEND || p == BLIT_PIPE_IMAGE) {  // the shader gives colour times alpha: added to what is there, which keeps 1 - alpha
                ca.blendingEnabled = YES;
                ca.sourceRGBBlendFactor = ca.sourceAlphaBlendFactor = MTLBlendFactorOne;
                ca.destinationRGBBlendFactor = ca.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
                ca.rgbBlendOperation = ca.alphaBlendOperation = MTLBlendOperationAdd;
            }
            if (archive) {
                pd.binaryArchives = @[ archive ];
                m->pipes[p] = [m->device newRenderPipelineStateWithDescriptor:pd options:MTLPipelineOptionFailOnBinaryArchiveMiss reflection:nil error:nil];
                if (!m->pipes[p]) {
                    m->cached = 0;
                    [missing addObject:pd];
                }
            }
            if (!m->pipes[p]) m->pipes[p] = [m->device newRenderPipelineStateWithDescriptor:pd error:&e];
            if (!m->pipes[p]) {
                say(err, err_size, @"a pipeline", e);
                return NULL;
            }
        }
        m->pipelines_ns = now_ns() - t1;
        // Pipelines that were not in the cache go into it, compiled again
        // for it, on another thread: startup compiles each of them once.
        // (blit_gpu_destroy() waits for this, so that it is written.)
        if (archive && missing.count) {
            m->caching = dispatch_group_create();
            dispatch_group_async(m->caching, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                for (MTLRenderPipelineDescriptor* pd in missing) [archive addRenderPipelineFunctionsWithDescriptor:pd error:nil];
                [archive serializeToURL:url error:nil];
            });
        }
        return (BlitGpu*)(__bridge_retained void*)m;
    }
}

void blit_gpu_destroy(BlitGpu* g) {
    if (!g) return;
    blit_gpu_cancel(g);
    blit_gpu_wait_idle(g);
    // Every frame's completion handler must have signalled before the semaphore
    // goes: libdispatch aborts on one released below its starting value.
    const dispatch_time_t until = dispatch_time(DISPATCH_TIME_NOW, M(g)->hung ? 0 : kFrameWaitNs);
    int ended = 0;
    while (ended < M(g)->frames && dispatch_semaphore_wait(M(g)->free_frames, until) == 0) ++ended;
    for (int i = 0; i < ended; ++i) dispatch_semaphore_signal(M(g)->free_frames);
    if (ended < M(g)->frames) return;  // (a frame that does not end, using all this still: left as it is)
    if (M(g)->caching) dispatch_group_wait(M(g)->caching, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC));  // (the cache, written)
    BlitMetal* m = (__bridge_transfer BlitMetal*)(void*)g;  // (let go of here)
    (void)m;
}

const char* blit_gpu_name(const BlitGpu* g) { return g ? M(g)->name : ""; }

const char* blit_gpu_info(const BlitGpu* g) {
    if (!g) return "";
    BlitMetal* m = M(g);
    snprintf(m->info, sizeof m->info, "%s; %s", m->first ? "window format BGRA8Unorm, sRGB colour space" : "offscreen, RGBA8Unorm",
             m->first ? "2 drawables under way, 3 while scrolling" : "no window");
    return m->info;
}

int blit_gpu_lost(const BlitGpu* g) { return g && __atomic_load_n(&M(g)->lost, __ATOMIC_ACQUIRE); }

void blit_gpu_test_lose(BlitGpu* g) {
    if (g) __atomic_store_n(&M(g)->lost, 1, __ATOMIC_RELEASE);
}

void blit_gpu_setup_times(const BlitGpu* g, uint64_t* library_ns, uint64_t* pipelines_ns, int* cached) {
    BlitMetal* m = M(g);
    if (library_ns) *library_ns = m->library_ns;
    if (pipelines_ns) *pipelines_ns = m->pipelines_ns;
    if (cached) *cached = m->cached;
}

int blit_gpu_set_present(BlitGpu* g, int mode) {
    BlitMetal* m = M(g);
    if (!m->first || mode == BLIT_PRESENT_MAILBOX) return 0;
    m->first.displaySyncEnabled = mode == BLIT_PRESENT_VSYNC;
    for (CAMetalLayer* l in m->layers.allValues) l.displaySyncEnabled = mode == BLIT_PRESENT_VSYNC;
    return 1;
}

int blit_gpu_set_images(BlitGpu* g, int n) {
    BlitMetal* m = M(g);
    if (!m->first || n < 2 || n > 3) return 0;
    if (m->first.maximumDrawableCount != (NSUInteger)n) m->first.maximumDrawableCount = (NSUInteger)n;
    for (CAMetalLayer* l in m->layers.allValues)
        if (l.maximumDrawableCount != (NSUInteger)n) l.maximumDrawableCount = (NSUInteger)n;
    return 1;
}

int blit_gpu_window_add(BlitGpu* g, void* view) {
    BlitMetal* m = M(g);
    if (!view || !m->first) return 0;
    CAMetalLayer* layer = (__bridge CAMetalLayer*)view;
    layer_setup(m, layer);
    layer.displaySyncEnabled = m->first.displaySyncEnabled;
    layer.maximumDrawableCount = m->first.maximumDrawableCount;
    const int id = ++m->next_layer;
    m->layers[@(id)] = layer;
    return id;
}

void blit_gpu_window_drop(BlitGpu* g, int id) {
    BlitMetal* m = M(g);
    CAMetalLayer* layer = m->layers[@(id)];
    if (!layer) return;
    if (m->layer == layer) {
        blit_gpu_cancel(g);
        m->layer = m->first;
    }
    blit_gpu_wait_idle(g);
    [m->layers removeObjectForKey:@(id)];
}

int blit_gpu_window_use(BlitGpu* g, int id) {
    BlitMetal* m = M(g);
    CAMetalLayer* layer = id == 0 ? m->first : m->layers[@(id)];
    if (!layer) return 0;
    if (m->layer != layer) {
        blit_gpu_cancel(g);
        m->layer = layer;
    }
    return 1;
}

int blit_gpu_set_offscreen(BlitGpu* g, int w, int h) {
    BlitMetal* m = M(g);
    blit_gpu_wait_idle(g);
    if (m->hung) return 0;  // (the GPU may still be drawing into it, and frames do not keep what they use; the same below)
    m->offscreen = nil;
    m->off_w = m->off_h = 0;
    if (w <= 0 || h <= 0) return 1;
    MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:m->format width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModePrivate;
    m->offscreen = [m->device newTextureWithDescriptor:td];
    if (!m->offscreen) return 0;
    m->off_w = w;
    m->off_h = h;
    return 1;
}

int blit_gpu_set_atlas(BlitGpu* g, int w, int h) {
    BlitMetal* m = M(g);
    blit_gpu_wait_idle(g);  // (frames under way read the old one)
    if (m->hung) return 0;
    MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    td.usage = MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModePrivate;
    m->atlas = [m->device newTextureWithDescriptor:td];
    m->atlas_w = w;
    m->atlas_h = h;
    m->atlas_pending = NO;
    return m->atlas != nil;
}

int blit_gpu_set_colours(BlitGpu* g, int w, int h) {
    BlitMetal* m = M(g);
    if (w <= 0 || h <= 0) return 0;
    blit_gpu_wait_idle(g);
    if (m->hung) return 0;
    MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    td.usage = MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModeShared;
    m->colours = [m->device newTextureWithDescriptor:td];
    if (!m->colours) return 0;
    m->colours_w = w;
    m->colours_h = h;
    void* zero = calloc((size_t)w * 4, 1);
    for (int y = 0; y < h && zero; ++y) [m->colours replaceRegion:MTLRegionMake2D(0, (NSUInteger)y, (NSUInteger)w, 1) mipmapLevel:0 withBytes:zero bytesPerRow:(NSUInteger)w * 4];
    free(zero);
    return 1;
}

void blit_gpu_colour_rows(BlitGpu* g, const uint8_t* rgba, int y0, int y1) {
    BlitMetal* m = M(g);
    if (!m->colours || !rgba) return;
    if (y0 < 0) y0 = 0;
    if (y1 > m->colours_h) y1 = m->colours_h;
    if (y1 <= y0) return;
    blit_gpu_wait_idle(g);  // (no frame under way reads it as it changes)
    if (m->hung) return;
    [m->colours replaceRegion:MTLRegionMake2D(0, (NSUInteger)y0, (NSUInteger)m->colours_w, (NSUInteger)(y1 - y0)) mipmapLevel:0
                    withBytes:rgba + (size_t)y0 * (size_t)m->colours_w * 4 bytesPerRow:(NSUInteger)m->colours_w * 4];
}

static id<MTLBuffer> buffer_at_least(BlitMetal* m, id<MTLBuffer> have, NSUInteger bytes);

// A kept staging buffer of at least `bytes` that no copy still reads, made
// larger if none is that large (the smallest goes); -1 if all are being
// copied from. (Made afresh each time, a tile's buffer cost a fifth of a
// frame as the view jumped: its pages were faulted in as it was filled.)
static int picture_staging(BlitMetal* m, NSUInteger bytes) {
    int fits = -1, small = -1;
    for (int k = 0; k < kStagings; ++k) {
        id<MTLCommandBuffer> cb = m->picture_copy[k];
        if (cb && cb.status < MTLCommandBufferStatusCompleted) continue;
        m->picture_copy[k] = nil;
        const NSUInteger have = m->picture_staging[k] ? m->picture_staging[k].length : 0;
        if (have >= bytes && (fits < 0 || have < m->picture_staging[fits].length)) fits = k;
        if (small < 0 || have < (m->picture_staging[small] ? m->picture_staging[small].length : 0)) small = k;
    }
    if (fits >= 0) return fits;
    if (small < 0) return -1;
    m->picture_staging[small] = buffer_at_least(m, nil, bytes);
    return m->picture_staging[small] ? small : -1;
}

static uint32_t image_add(BlitGpu* g, const uint8_t* rgba, int w, int h, int mips) {
    BlitMetal* m = M(g);
    if (!rgba || w <= 0 || h <= 0) return 0;
    @autoreleasepool {
        // Its copies, each half the size of the one before, down to a pixel.
        NSUInteger levels = 1;
        for (int side = w > h ? w : h; mips && side > 1; side >>= 1) ++levels;
        MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:(NSUInteger)w height:(NSUInteger)h mipmapped:levels > 1];
        td.mipmapLevelCount = levels;
        td.usage = MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> tex = [m->device newTextureWithDescriptor:td];
        const NSUInteger row = (NSUInteger)w * 4, bytes = row * (NSUInteger)h;
        const int kept = tex && bytes <= kStagingMost ? picture_staging(m, bytes) : -1;
        id<MTLBuffer> src = nil;
        if (kept >= 0) {
            src = m->picture_staging[kept];
            memcpy(src.contents, rgba, bytes);
        } else if (tex) {
            src = [m->device newBufferWithBytes:rgba length:bytes options:MTLResourceStorageModeShared];
        }
        if (!src) return 0;
        // Copied, and its copies made, by the GPU ahead of the frames that
        // draw it (one queue: they come after this). Not waited for.
        id<MTLCommandBuffer> cb = [m->queue commandBuffer];
        id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
        [b copyFromBuffer:src sourceOffset:0 sourceBytesPerRow:row sourceBytesPerImage:bytes sourceSize:MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1)
                toTexture:tex destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
        if (levels > 1) [b generateMipmapsForTexture:tex];
        [b endEncoding];
        [cb commit];
        m->last = cb;
        if (kept >= 0) m->picture_copy[kept] = cb;
        const uint32_t id = ++m->next_picture;
        m->pictures[@(id)] = tex;
        return id;
    }
}

uint32_t blit_gpu_image_add(BlitGpu* g, const uint8_t* rgba, int w, int h) { return image_add(g, rgba, w, h, 1); }
uint32_t blit_gpu_image_add_flat(BlitGpu* g, const uint8_t* rgba, int w, int h) { return image_add(g, rgba, w, h, 0); }

int blit_gpu_image_update(BlitGpu* g, uint32_t picture, int x, int y, int w, int h, const uint8_t* rgba) {
    BlitMetal* m = M(g);
    id<MTLTexture> tex = m->pictures[@(picture)];
    if (!tex || !rgba || w <= 0 || h <= 0 || x < 0 || y < 0 || (NSUInteger)(x + w) > tex.width || (NSUInteger)(y + h) > tex.height) return 0;
    @autoreleasepool {
        // As image_add: through staging memory, copied by the GPU on the one
        // queue, so the frames before it draw what was there and those after
        // it what is now (Metal keeps the two apart for a texture it tracks).
        const NSUInteger row = (NSUInteger)w * 4, bytes = row * (NSUInteger)h;
        const int kept = bytes <= kStagingMost ? picture_staging(m, bytes) : -1;
        id<MTLBuffer> src = nil;
        if (kept >= 0) {
            src = m->picture_staging[kept];
            memcpy(src.contents, rgba, bytes);
        } else {
            src = [m->device newBufferWithBytes:rgba length:bytes options:MTLResourceStorageModeShared];
        }
        if (!src) return 0;
        id<MTLCommandBuffer> cb = [m->queue commandBuffer];
        id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
        [b copyFromBuffer:src sourceOffset:0 sourceBytesPerRow:row sourceBytesPerImage:bytes sourceSize:MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1)
                toTexture:tex destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake((NSUInteger)x, (NSUInteger)y, 0)];
        if (tex.mipmapLevelCount > 1) [b generateMipmapsForTexture:tex];
        [b endEncoding];
        [cb commit];
        m->last = cb;
        if (kept >= 0) m->picture_copy[kept] = cb;
    }
    return 1;
}

void blit_gpu_image_drop(BlitGpu* g, uint32_t id) {
    BlitMetal* m = M(g);
    [m->pictures removeObjectForKey:@(id)];
}

static id<MTLBuffer> buffer_at_least(BlitMetal* m, id<MTLBuffer> have, NSUInteger bytes) {
    if (have && have.length >= bytes) return have;
    const NSUInteger size = bytes + bytes / 2;
    return [m->device newBufferWithLength:size options:MTLResourceStorageModeShared | MTLResourceCPUCacheModeDefaultCache];
}

void blit_gpu_atlas_rows(BlitGpu* g, const uint8_t* pixels, int y0, int y1) {
    BlitMetal* m = M(g);
    if (!m->atlas || y1 <= y0) return;
    if (y0 < 0) y0 = 0;
    if (y1 > m->atlas_h) y1 = m->atlas_h;
    if (m->atlas_pending) {  // (more rows in the same frame: they go together)
        if (y0 > m->atlas_y0) y0 = m->atlas_y0;
        if (y1 < m->atlas_y1) y1 = m->atlas_y1;
    }
    const NSUInteger row = (NSUInteger)m->atlas_w, bytes = row * (NSUInteger)(y1 - y0);
    if (!m->begun) {
        // Outside a frame: now, and waited for.
        @autoreleasepool {
            id<MTLBuffer> src = [m->device newBufferWithBytes:pixels + (size_t)y0 * row length:bytes options:MTLResourceStorageModeShared];
            if (!src) return;  // (no memory for it)
            id<MTLCommandBuffer> cb = [m->queue commandBuffer];
            id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
            [b copyFromBuffer:src sourceOffset:0 sourceBytesPerRow:row sourceBytesPerImage:bytes sourceSize:MTLSizeMake(row, (NSUInteger)(y1 - y0), 1)
                    toTexture:m->atlas destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, (NSUInteger)y0, 0)];
            [b endEncoding];
            [cb commit];
            m->last = cb;
            wait_done(m, cb);
        }
        return;
    }
    id<MTLBuffer> to = buffer_at_least(m, m->staging[m->slot], bytes);
    if (!to) return;  // (no memory for it: the rows staged before are still there)
    m->staging[m->slot] = to;
    memcpy(m->staging[m->slot].contents, pixels + (size_t)y0 * row, bytes);
    m->atlas_pending = YES;
    m->atlas_y0 = y0;
    m->atlas_y1 = y1;
}

int blit_gpu_begin(BlitGpu* g, int want_w, int want_h, int* w, int* h, BlitGpuTimes* t) {
    BlitMetal* m = M(g);
    if (m->begun) blit_gpu_cancel(g);
    if (blit_gpu_lost(g)) return BLIT_FRAME_LOST;
    const uint64_t t0 = now_ns();
    if (dispatch_semaphore_wait(m->free_frames, dispatch_time(DISPATCH_TIME_NOW, kFrameWaitNs)) != 0) {
        if (t) t->free_ns = now_ns() - t0, t->target_ns = 0;
        took_too_long(m);  // (the semaphore is still owed by the frame it waits for)
        return BLIT_FRAME_LOST;
    }
    const uint64_t t1 = now_ns();
    uint64_t t2 = t1;
    if (m->offscreen) {
        m->target = m->offscreen;
    } else if (m->layer) {
        @autoreleasepool {
            if (want_w > 0 && want_h > 0 && (m->layer.drawableSize.width != want_w || m->layer.drawableSize.height != want_h))
                m->layer.drawableSize = CGSizeMake(want_w, want_h);
            m->drawable = [m->layer nextDrawable];
        }
        t2 = now_ns();
        if (!m->drawable) {  // minimized, hidden, or no image came in time
            dispatch_semaphore_signal(m->free_frames);
            if (t) t->free_ns = t1 - t0, t->target_ns = t2 - t1;
            return BLIT_FRAME_SKIPPED;
        }
        m->target = m->drawable.texture;
    } else {
        dispatch_semaphore_signal(m->free_frames);
        return BLIT_FRAME_FAILED;
    }
    m->begun = YES;
    *w = (int)m->target.width;
    *h = (int)m->target.height;
    if (t) t->free_ns = t1 - t0, t->target_ns = t2 - t1;
    return BLIT_FRAME_DRAWN;
}

uint32_t* blit_gpu_cells(BlitGpu* g, uint32_t count) {
    BlitMetal* m = M(g);
    if (!m->begun) return NULL;
    const NSUInteger bytes = (NSUInteger)(count ? count : 1) * sizeof(uint32_t);
    m->cells[m->slot] = buffer_at_least(m, m->cells[m->slot], bytes);
    if (!m->cells[m->slot]) return NULL;
    return (uint32_t*)m->cells[m->slot].contents;
}

void blit_gpu_cancel(BlitGpu* g) {
    BlitMetal* m = M(g);
    if (!m->begun) return;
    m->begun = NO;
    m->drawable = nil;  // (an image not shown goes back to the layer)
    m->target = nil;
    if (m->atlas_pending) {
        // Glyph rows staged for this frame go by themselves (the font has
        // forgotten they changed). Frames after this one come after them.
        @autoreleasepool {
            const NSUInteger row = (NSUInteger)m->atlas_w, rows = (NSUInteger)(m->atlas_y1 - m->atlas_y0);
            id<MTLCommandBuffer> cb = [m->queue commandBuffer];
            id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
            [b copyFromBuffer:m->staging[m->slot] sourceOffset:0 sourceBytesPerRow:row sourceBytesPerImage:row * rows sourceSize:MTLSizeMake(row, rows, 1)
                    toTexture:m->atlas destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, (NSUInteger)m->atlas_y0, 0)];
            [b endEncoding];
            dispatch_semaphore_t done = m->free_frames;
            int* lost = &m->lost;
            [cb addCompletedHandler:^(id<MTLCommandBuffer> c) {
                note_error(c, lost);
                dispatch_semaphore_signal(done);
            }];
            [cb commit];
            m->last = cb;
            m->atlas_pending = NO;
            m->slot = (m->slot + 1) % m->frames;  // (its staging buffer is in use until then)
        }
        return;
    }
    dispatch_semaphore_signal(m->free_frames);
}

int blit_gpu_end(BlitGpu* g, const void* uniforms, size_t stride, size_t blocks, const BlitGpuDraw* draws, uint32_t count, BlitGpuTimes* t) {
    BlitMetal* m = M(g);
    if (!m->begun) return BLIT_FRAME_FAILED;
    const uint64_t t0 = now_ns();
    const int slot = m->slot;
    @autoreleasepool {
        id<MTLCommandBuffer> cb = [m->queue commandBufferWithUnretainedReferences];
        if (m->atlas_pending) {
            const NSUInteger row = (NSUInteger)m->atlas_w, rows = (NSUInteger)(m->atlas_y1 - m->atlas_y0);
            id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
            [b copyFromBuffer:m->staging[slot] sourceOffset:0 sourceBytesPerRow:row sourceBytesPerImage:row * rows sourceSize:MTLSizeMake(row, rows, 1)
                    toTexture:m->atlas destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, (NSUInteger)m->atlas_y0, 0)];
            [b endEncoding];
            m->atlas_pending = NO;
        }

        if (!m->pass) {
            m->pass = [MTLRenderPassDescriptor renderPassDescriptor];
            m->pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;  // every pixel is written
            m->pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        }
        m->pass.colorAttachments[0].texture = m->target;
        id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:m->pass];
        m->pass.colorAttachments[0].texture = nil;  // (the image is not kept past its frame)
        [e setFragmentTexture:m->atlas atIndex:0];
        [e setFragmentSamplerState:m->sampler atIndex:0];
        [e setFragmentBuffer:m->cells[slot] offset:0 atIndex:1];
        [e setFragmentTexture:(m->colours ? m->colours : m->atlas) atIndex:2];
        [e setFragmentSamplerState:m->sampler atIndex:2];
        const NSInteger tw = (NSInteger)m->target.width, th = (NSInteger)m->target.height;
        uint32_t bound = ~0u;
        size_t given = (size_t)-1;  // the uniform block the last draw was given: the next with the same one is not given it again
        uint32_t shown_picture = 0;  // the picture in the atlas's place (0: the atlas is there)
        NSMutableArray<id<MTLTexture>>* drawn = nil;  // the pictures this frame draws, kept until it is done
        const uint8_t* u = (const uint8_t*)uniforms;
        for (uint32_t i = 0; i < count; ++i) {
            const BlitGpuDraw* d = &draws[i];
            NSInteger x0 = d->x, y0 = d->y, x1 = (NSInteger)d->x + d->w, y1 = (NSInteger)d->y + d->h;
            if (x0 < 0) x0 = 0;
            if (y0 < 0) y0 = 0;
            if (x1 > tw) x1 = tw;
            if (y1 > th) y1 = th;
            if (x1 <= x0 || y1 <= y0 || d->pipeline >= BLIT_PIPE_COUNT || d->uniforms >= blocks) continue;
            const uint32_t picture = d->pipeline == BLIT_PIPE_IMAGE || d->pipeline == BLIT_PIPE_IMAGE_SOLID ? d->image : 0;
            if (picture != shown_picture) {
                if (picture) {
                    id<MTLTexture> tex = m->pictures[@(picture)];
                    if (!tex) continue;
                    if (!drawn) drawn = [NSMutableArray array];
                    [drawn addObject:tex];
                    [e setFragmentTexture:tex atIndex:0];
                    if (!shown_picture) [e setFragmentSamplerState:m->smooth atIndex:0];
                } else {
                    [e setFragmentTexture:m->atlas atIndex:0];
                    [e setFragmentSamplerState:m->sampler atIndex:0];
                }
                shown_picture = picture;
            }
            if (d->pipeline != bound) {
                bound = d->pipeline;
                [e setRenderPipelineState:m->pipes[bound]];
            }
            if (d->uniforms != given) {
                given = d->uniforms;
                [e setFragmentBytes:u + (size_t)d->uniforms * stride length:stride atIndex:0];
            }
            [e setScissorRect:(MTLScissorRect){(NSUInteger)x0, (NSUInteger)y0, (NSUInteger)(x1 - x0), (NSUInteger)(y1 - y0)}];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        }
        [e endEncoding];
        const uint64_t t1 = now_ns();
        id<CAMetalDrawable> shown = m->drawable;
        if (shown && m->layer == m->first) {
            const uint64_t frame = ++m->presented;
            [shown addPresentedHandler:^(id<MTLDrawable> d) {
                const CFTimeInterval at = d.presentedTime;  // (0: it was never shown)
                os_unfair_lock_lock(&m->seen_lock);
                m->seen[m->seen_count++ % kSeen] = (BlitGpuShown){frame, at > 0 ? (uint64_t)(at * 1e9) : 0};
                os_unfair_lock_unlock(&m->seen_lock);
            }];
        }
        if (shown) [cb presentDrawable:shown];
        // The command buffer does not keep what it uses alive (it is cheaper
        // that way): this does, until the GPU is done with it.
        dispatch_semaphore_t done = m->free_frames;
        id<MTLBuffer> cells = m->cells[slot], staged = m->staging[slot];
        id<MTLTexture> atlas = m->atlas, target = m->target;
        int* lost = &m->lost;
        [cb addCompletedHandler:^(id<MTLCommandBuffer> c) {
            note_error(c, lost);
            (void)shown, (void)cells, (void)staged, (void)atlas, (void)target, (void)drawn;
            dispatch_semaphore_signal(done);
        }];
        [cb commit];
        m->last = cb;
        if (t) t->encode_ns = t1 - t0, t->submit_ns = now_ns() - t1;
    }
    m->drawable = nil;
    m->target = nil;
    m->begun = NO;
    m->slot = (m->slot + 1) % m->frames;
    return BLIT_FRAME_DRAWN;
}

uint64_t blit_gpu_presented(const BlitGpu* g) { return M(g)->presented; }

int blit_gpu_shown(BlitGpu* g, BlitGpuShown* out, int max) {
    BlitMetal* m = M(g);
    int n = 0;
    os_unfair_lock_lock(&m->seen_lock);
    if (m->seen_count > m->seen_taken + kSeen) m->seen_taken = m->seen_count - kSeen;
    while (n < max && m->seen_taken < m->seen_count) out[n++] = m->seen[m->seen_taken++ % kSeen];
    os_unfair_lock_unlock(&m->seen_lock);
    return n;
}

void blit_gpu_wait_idle(BlitGpu* g) {
    BlitMetal* m = M(g);
    wait_done(m, m->last);  // (one queue: the last to be given is the last to end)
}

int blit_gpu_read_pixels(BlitGpu* g, uint8_t* rgba, int w, int h) {
    BlitMetal* m = M(g);
    if (!m->offscreen || w != m->off_w || h != m->off_h) return 0;
    blit_gpu_wait_idle(g);
    @autoreleasepool {
        const NSUInteger row = (NSUInteger)w * 4, bytes = row * (NSUInteger)h;
        id<MTLBuffer> out = [m->device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
        if (!out) return 0;  // (no memory for it)
        id<MTLCommandBuffer> cb = [m->queue commandBuffer];
        id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
        [b copyFromTexture:m->offscreen sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1)
                  toBuffer:out destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:bytes];
        [b endEncoding];
        [cb commit];
        m->last = cb;
        if (!wait_done(m, cb)) return 0;
        memcpy(rgba, out.contents, bytes);
    }
    if (m->format == MTLPixelFormatBGRA8Unorm)
        for (size_t i = 0; i < (size_t)w * (size_t)h * 4; i += 4) {
            const uint8_t r = rgba[i + 2];
            rgba[i + 2] = rgba[i];
            rgba[i] = r;
        }
    return 1;
}
