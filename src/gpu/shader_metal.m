// A shader being tried, on Metal (shadergpu.h): MSL's text, compiled here,
// what it declares told by Metal's own reflection, drawn into a picture of
// its own and read back. One thing at a time and nothing under way between
// two calls: each draw is waited for. A slow picture is drawn in strips,
// each a command buffer of its own, so that the GPU gets to blit's window
// (and everyone else's) between them.
//
// A fragment shader's vertex shader is in the text already, named
// blit_vertex (src/editor/shaderlang.cpp's metal_vertex writes it).
//
// Objective-C with automatic reference counting, as gpu_metal.m is.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "shadergpu.h"
#include "metaldevice.h"

enum { kMostStrips = 64, kMostSlots = 31, kMostValues = 256, kMostElements = 16 };
static const uint64_t kStripNs = 8000000;            // about how long a strip may take
static const NSUInteger kStorageBytes = 4 << 20;     // a buffer's whose length its shader does not say (zeros)

static uint64_t now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static int fail(char* err, size_t size, NSString* what, NSError* why) {
    NSString* all = why ? (what.length ? [NSString stringWithFormat:@"%@: %@", what, why.localizedDescription] : why.localizedDescription) : what;
    if (err && size) snprintf(err, size, "%s", all.UTF8String ? all.UTF8String : "Metal error");
    return 0;
}

// A shader taken: its pipeline, and what is bound for it.
@interface BlitTried : NSObject {
@public
    id<MTLRenderPipelineState> draws;
    id<MTLComputePipelineState> computes;
    NSMutableDictionary<NSNumber*, id<MTLBuffer>>* buffers;
    NSMutableDictionary<NSNumber*, id<MTLTexture>>* pictures;
    NSMutableDictionary<NSNumber*, id<MTLTexture>>* written;  // (a compute shader's: made at the picture's size as it is drawn)
    NSMutableIndexSet* writes;
    NSMutableIndexSet* samplers;
    int strips;
    MTLSize group;  // (a compute shader's own, or 0: as suits the GPU)
}
@end
@implementation BlitTried
@end

@interface BlitShaderMetal : NSObject {
@public
    id<MTLDevice> device;
    id<MTLCommandQueue> queue;
    id<MTLSamplerState> sampler;
    id<MTLTexture> target;
    id<MTLBuffer> readback;
    id<MTLComputePipelineState> copy;  // (a compute shader's picture, of any format, into the target)
    BlitTried* tried;
    BOOL partial;  // (it takes a grid whose last groups are not whole)
    char name[160];
}
@end
@implementation BlitShaderMetal
@end

static BlitShaderMetal* M(const BlitShaderGpu* g) { return (__bridge BlitShaderMetal*)(const void*)g; }

BlitShaderGpu* blit_shader_gpu_create(char* err, size_t err_size) {
    @autoreleasepool {
        BlitShaderMetal* m = [BlitShaderMetal new];
        m->device = blit_metal_device();
        m->queue = [m->device newCommandQueue];
        if (!m->queue) {
            fail(err, err_size, @"no Metal device", nil);
            return NULL;
        }
        MTLSamplerDescriptor* s = [MTLSamplerDescriptor new];
        s.minFilter = s.magFilter = MTLSamplerMinMagFilterLinear;
        s.sAddressMode = s.tAddressMode = MTLSamplerAddressModeRepeat;
        m->sampler = [m->device newSamplerStateWithDescriptor:s];
        NSError* e = nil;
        id<MTLLibrary> lib = [m->device newLibraryWithSource:@"#include <metal_stdlib>\n"
                                                              "kernel void blit_copy(metal::texture2d<float, metal::access::read> from [[texture(0)]],\n"
                                                              "                      metal::texture2d<float, metal::access::write> to [[texture(1)]], uint2 at [[thread_position_in_grid]]) {\n"
                                                              "    to.write(from.read(at), at);\n"
                                                              "}\n"
                                                     options:nil
                                                       error:&e];
        id<MTLFunction> f = [lib newFunctionWithName:@"blit_copy"];
        if (f) m->copy = [m->device newComputePipelineStateWithFunction:f error:&e];
        if (!m->copy) {
            fail(err, err_size, @"Metal would not start", e);
            return NULL;
        }
        m->partial = [m->device supportsFamily:MTLGPUFamilyApple4] || [m->device supportsFamily:MTLGPUFamilyMac2];
        snprintf(m->name, sizeof m->name, "Metal (%s)", m->device.name.UTF8String);
        return (BlitShaderGpu*)(void*)CFBridgingRetain(m);
    }
}

void blit_shader_gpu_destroy(BlitShaderGpu* g) {
    if (g) CFRelease((CFTypeRef)(const void*)g);
}

const char* blit_shader_gpu_name(const BlitShaderGpu* g) { return M(g)->name; }

static id<MTLTexture> picture(BlitShaderMetal* m, const uint8_t* rgba, int w, int h) {
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    d.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> t = [m->device newTextureWithDescriptor:d];
    [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0 withBytes:rgba bytesPerRow:(NSUInteger)w * 4];
    return t;
}

// The values in a block, told by their names.
typedef struct Told {
    BlitShaderTell tell;
    void* to;
    int slot, count;
} Told;

static void values_of(MTLDataType type, MTLStructType* st, MTLArrayType* array, NSString* name, uint32_t offset, Told* t, int depth) {
    if (depth > 16 || t->count >= kMostValues) return;
    if (st) {
        // (Slang and SPIRV-Cross put an array in a struct of its own, as "data".)
        const BOOL wrap = st.members.count == 1 && [st.members[0].name isEqualToString:@"data"] && name.length;
        for (MTLStructMember* m in st.members) {
            NSString* own = wrap ? name : name.length ? [NSString stringWithFormat:@"%@.%@", name, m.name] : m.name;
            values_of(m.dataType, m.structType, m.arrayType, own, offset + (uint32_t)m.offset, t, depth + 1);
        }
        return;
    }
    if (array) {
        for (NSUInteger i = 0; i < array.arrayLength && i < kMostElements; ++i)
            values_of(array.elementType, array.elementStructType, array.elementArrayType, [NSString stringWithFormat:@"%@[%lu]", name, (unsigned long)i], offset + (uint32_t)(i * array.stride), t, depth + 1);
        return;
    }
    BlitShaderInput in;
    memset(&in, 0, sizeof in);
    in.kind = BLIT_SHADER_VALUE;
    in.slot = t->slot;
    in.offset = offset;
    in.count = 0;
    int columns = 1, stride = 0;
    switch (type) {
        case MTLDataTypeFloat: in.type = 'f', in.count = 1; break;
        case MTLDataTypeFloat2: in.type = 'f', in.count = 2; break;
        case MTLDataTypeFloat3: in.type = 'f', in.count = 3; break;
        case MTLDataTypeFloat4: in.type = 'f', in.count = 4; break;
        case MTLDataTypeInt: in.type = 'i', in.count = 1; break;
        case MTLDataTypeInt2: in.type = 'i', in.count = 2; break;
        case MTLDataTypeInt3: in.type = 'i', in.count = 3; break;
        case MTLDataTypeInt4: in.type = 'i', in.count = 4; break;
        case MTLDataTypeUInt: in.type = 'u', in.count = 1; break;
        case MTLDataTypeUInt2: in.type = 'u', in.count = 2; break;
        case MTLDataTypeUInt3: in.type = 'u', in.count = 3; break;
        case MTLDataTypeUInt4: in.type = 'u', in.count = 4; break;
        case MTLDataTypeBool: in.type = 'b', in.count = 1; break;
        case MTLDataTypeFloat2x2: in.type = 'f', in.count = 2, columns = 2, stride = 8; break;
        case MTLDataTypeFloat2x3: in.type = 'f', in.count = 3, columns = 2, stride = 16; break;
        case MTLDataTypeFloat2x4: in.type = 'f', in.count = 4, columns = 2, stride = 16; break;
        case MTLDataTypeFloat3x2: in.type = 'f', in.count = 2, columns = 3, stride = 8; break;
        case MTLDataTypeFloat3x3: in.type = 'f', in.count = 3, columns = 3, stride = 16; break;
        case MTLDataTypeFloat3x4: in.type = 'f', in.count = 4, columns = 3, stride = 16; break;
        case MTLDataTypeFloat4x2: in.type = 'f', in.count = 2, columns = 4, stride = 8; break;
        case MTLDataTypeFloat4x3: in.type = 'f', in.count = 3, columns = 4, stride = 16; break;
        case MTLDataTypeFloat4x4: in.type = 'f', in.count = 4, columns = 4, stride = 16; break;
        default: return;  // (halves, packed and wide ones: left at zeros)
    }
    for (int c = 0; c < columns; ++c) {
        NSString* said = columns > 1 ? [NSString stringWithFormat:@"%@[%d]", name, c] : name;
        in.name = said.UTF8String;
        in.offset = offset + (uint32_t)(c * stride);
        t->tell(t->to, &in);
        ++t->count;
    }
}

int blit_shader_gpu_load(BlitShaderGpu* g, const void* code, size_t size, const char* entry, int compute, const uint32_t* group, BlitShaderTell tell, void* to, char* err, size_t err_size) {
    @autoreleasepool {
        BlitShaderMetal* m = M(g);
        NSString* text = [[NSString alloc] initWithBytes:code length:size encoding:NSUTF8StringEncoding];
        if (!text) return fail(err, err_size, @"the shader is not UTF-8 text", nil);
        NSError* e = nil;
        id<MTLLibrary> lib = [m->device newLibraryWithSource:text options:nil error:&e];
        if (!lib) return fail(err, err_size, @"", e);  // (the compiler's lines, as they are)
        id<MTLFunction> f = [lib newFunctionWithName:@(entry)];
        if (!f) return fail(err, err_size, [NSString stringWithFormat:@"it has no function named %s", entry], nil);
        BlitTried* p = [BlitTried new];
        p->buffers = [NSMutableDictionary new];
        p->pictures = [NSMutableDictionary new];
        p->written = [NSMutableDictionary new];
        p->writes = [NSMutableIndexSet new];
        p->samplers = [NSMutableIndexSet new];
        if (compute && group) p->group = MTLSizeMake(group[0], group[1], group[2]);
        p->strips = 8;  // (nothing is known of how long it takes)
        NSArray<id<MTLBinding>>* bindings = nil;
        const MTLPipelineOption want = (MTLPipelineOption)(1 << 0) | MTLPipelineOptionBufferTypeInfo;  // (1 << 0: what is bound. Its name differs between SDKs)
        if (compute) {
            MTLComputePipelineReflection* r = nil;
            p->computes = [m->device newComputePipelineStateWithFunction:f options:want reflection:&r error:&e];
            bindings = r.bindings;
        } else {
            MTLRenderPipelineDescriptor* d = [MTLRenderPipelineDescriptor new];
            d.vertexFunction = [lib newFunctionWithName:@"blit_vertex"];
            d.fragmentFunction = f;
            d.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
            if (!d.vertexFunction) return fail(err, err_size, @"what it takes from its vertex shader could not be made out", nil);
            MTLRenderPipelineReflection* r = nil;
            p->draws = [m->device newRenderPipelineStateWithDescriptor:d options:want reflection:&r error:&e];
            bindings = r.fragmentBindings;
        }
        if (!p->draws && !p->computes) return fail(err, err_size, @"Metal refused the shader", e);

        uint8_t checks[16 * 16 * 4];
        for (int i = 0; i < 16 * 16; ++i) {
            const uint8_t v = ((i / 16 / 4 + i % 16 / 4) & 1) ? 0xE0 : 0x60;
            checks[4 * i] = checks[4 * i + 1] = checks[4 * i + 2] = v, checks[4 * i + 3] = 255;
        }
        // What cannot be given is looked for before anything is told.
        for (id<MTLBinding> b in bindings) {
            if (!b.used) continue;
            if (b.type == MTLBindingTypeTexture) {
                id<MTLTextureBinding> t = (id<MTLTextureBinding>)b;
                if (t.textureType != MTLTextureType2D || t.depthTexture || t.arrayLength > 1) return fail(err, err_size, [NSString stringWithFormat:@"%@ is a texture of another kind: blit gives a shader plain 2D pictures", b.name], nil);
                if (t.textureDataType != MTLDataTypeFloat && t.textureDataType != MTLDataTypeHalf) return fail(err, err_size, [NSString stringWithFormat:@"%@ is a texture of whole numbers: blit gives a shader pictures of floats", b.name], nil);
                if (b.access != MTLBindingAccessReadOnly) [p->writes addIndex:b.index];
            } else if (b.type != MTLBindingTypeBuffer && b.type != MTLBindingTypeSampler && b.type != MTLBindingTypeThreadgroupMemory) {
                return fail(err, err_size, [NSString stringWithFormat:@"%@ is of a kind blit cannot give a shader", b.name], nil);
            }
        }
        if (compute && !p->writes.count) return fail(err, err_size, @"it writes no picture: a compute shader is shown by the first 2D image it can write", nil);
        for (id<MTLBinding> b in bindings) {
            if (!b.used) continue;
            BlitShaderInput in;
            memset(&in, 0, sizeof in);
            in.name = b.name.UTF8String;
            if (b.type == MTLBindingTypeSampler) {
                [p->samplers addIndex:b.index];
            } else if (b.type == MTLBindingTypeTexture) {
                if ([p->writes containsIndex:b.index]) continue;
                p->pictures[@(b.index)] = picture(m, checks, 16, 16);
                in.kind = BLIT_SHADER_PICTURE, in.slot = kMostSlots + (int)b.index;
                tell(to, &in);
            } else if (b.type == MTLBindingTypeBuffer) {
                id<MTLBufferBinding> bb = (id<MTLBufferBinding>)b;
                // (`constant T& name` is one T, which has values to give; `device T* name` is as long as it likes.)
                const BOOL block = b.access == MTLBindingAccessReadOnly && (bb.bufferStructType || bb.bufferDataType != MTLDataTypeNone);
                const NSUInteger bytes = block ? (bb.bufferDataSize + 15) & ~(NSUInteger)15 : kStorageBytes;
                // (Room after a block: one declared as a pointer may be read further on.)
                id<MTLBuffer> made = [m->device newBufferWithLength:bytes + (block ? 65536 : 0) options:MTLResourceStorageModeShared];
                memset(made.contents, 0, made.length);
                p->buffers[@(b.index)] = made;
                if (!block) continue;
                in.kind = BLIT_SHADER_BLOCK, in.slot = (int)b.index, in.size = (uint32_t)bytes;
                tell(to, &in);
                Told t = {tell, to, in.slot, 0};
                values_of(bb.bufferDataType, bb.bufferStructType, bb.bufferPointerType.elementArrayType, bb.bufferStructType ? @"" : b.name, 0, &t, 0);
            }
        }
        m->tried = p;
        return 1;
    }
}

int blit_shader_gpu_set(BlitShaderGpu* g, int block, uint32_t offset, const void* bytes, uint32_t size) {
    BlitTried* p = M(g)->tried;
    id<MTLBuffer> b = p ? p->buffers[@(block)] : nil;
    if (!b || offset > b.length || size > b.length - offset) return 0;
    memcpy((uint8_t*)b.contents + offset, bytes, size);
    return 1;
}

int blit_shader_gpu_picture(BlitShaderGpu* g, int slot, const uint8_t* rgba, int w, int h) {
    @autoreleasepool {
        BlitShaderMetal* m = M(g);
        NSNumber* at = @(slot - kMostSlots);
        if (!m->tried || !m->tried->pictures[at] || w <= 0 || h <= 0 || w > 16384 || h > 16384) return 0;
        id<MTLTexture> t = picture(m, rgba, w, h);
        if (t) m->tried->pictures[at] = t;
        return t != nil;
    }
}

// A kernel run once for each pixel (a write past the picture's edge does nothing).
static void dispatch(BlitShaderMetal* m, id<MTLComputeCommandEncoder> e, NSUInteger w, NSUInteger h, MTLSize group) {
    if (m->partial) [e dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:group];
    else [e dispatchThreadgroups:MTLSizeMake((w + group.width - 1) / group.width, (h + group.height - 1) / group.height, 1) threadsPerThreadgroup:group];
}

// Waited for without an end (whoever started this program ends it): 1, or 0
// or -1 and why.
static int finish(id<MTLCommandBuffer> c, char* err, size_t err_size) {
    [c commit];
    [c waitUntilCompleted];
    if (c.status == MTLCommandBufferStatusCompleted) return 1;
    fail(err, err_size, @"the GPU could not draw it", c.error);
    const NSInteger code = c.error.code;
    return code == MTLCommandBufferErrorOutOfMemory || code == MTLCommandBufferErrorInvalidResource ? 0 : -1;
}

int blit_shader_gpu_draw(BlitShaderGpu* g, int w, int h, uint8_t* rgba, char* err, size_t err_size) {
    @autoreleasepool {
        BlitShaderMetal* m = M(g);
        BlitTried* p = m->tried;
        if (!p) return fail(err, err_size, @"there is no shader", nil);
        const NSUInteger W = (NSUInteger)w, H = (NSUInteger)h, row = (W * 4 + 255) & ~(NSUInteger)255;
        if (!m->target || m->target.width != W || m->target.height != H) {
            MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:W height:H mipmapped:NO];
            d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderWrite;
            d.storageMode = MTLStorageModePrivate;
            m->target = [m->device newTextureWithDescriptor:d];
            m->readback = [m->device newBufferWithLength:row * H options:MTLResourceStorageModeShared];
            if (!m->target || !m->readback) {
                m->target = nil;
                return fail(err, err_size, @"the GPU is out of memory", nil);
            }
        }
        if (p->computes) {
            __block int made = 1;
            [p->writes enumerateIndexesUsingBlock:^(NSUInteger i, BOOL* stop) {
                id<MTLTexture> t = p->written[@(i)];
                if (t && t.width == W && t.height == H) return;
                MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:W height:H mipmapped:NO];
                d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
                d.storageMode = MTLStorageModePrivate;
                t = [m->device newTextureWithDescriptor:d];
                if (t) p->written[@(i)] = t;
                else made = 0, *stop = YES;
            }];
            if (!made) return fail(err, err_size, @"the GPU is out of memory", nil);
            id<MTLCommandBuffer> c = [m->queue commandBuffer];
            id<MTLComputeCommandEncoder> e = [c computeCommandEncoder];
            [e setComputePipelineState:p->computes];
            for (NSNumber* k in p->buffers) [e setBuffer:p->buffers[k] offset:0 atIndex:k.unsignedIntegerValue];
            for (NSNumber* k in p->pictures) [e setTexture:p->pictures[k] atIndex:k.unsignedIntegerValue];
            for (NSNumber* k in p->written) [e setTexture:p->written[k] atIndex:k.unsignedIntegerValue];
            [p->samplers enumerateIndexesUsingBlock:^(NSUInteger i, BOOL* stop) {
                (void)stop;
                [e setSamplerState:m->sampler atIndex:i];
            }];
            const NSUInteger tw = p->computes.threadExecutionWidth, th = MAX(p->computes.maxTotalThreadsPerThreadgroup / tw, (NSUInteger)1);
            const BOOL own = p->group.width && p->group.width * p->group.height * p->group.depth <= p->computes.maxTotalThreadsPerThreadgroup;
            dispatch(m, e, W, H, own ? p->group : MTLSizeMake(tw, th, 1));
            [e setComputePipelineState:m->copy];
            [e setTexture:p->written[@(p->writes.firstIndex)] atIndex:0];
            [e setTexture:m->target atIndex:1];
            dispatch(m, e, W, H, MTLSizeMake(m->copy.threadExecutionWidth, 1, 1));
            [e endEncoding];
            const int done = finish(c, err, err_size);
            if (done != 1) return done;
        } else {
            const uint64_t began = now();
            const int strips = MAX(1, MIN(p->strips, MIN((int)kMostStrips, h)));
            for (int s = 0; s < strips; ++s) {
                MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
                pass.colorAttachments[0].texture = m->target;
                pass.colorAttachments[0].loadAction = s ? MTLLoadActionLoad : MTLLoadActionClear;
                pass.colorAttachments[0].storeAction = MTLStoreActionStore;
                id<MTLCommandBuffer> c = [m->queue commandBuffer];
                id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:pass];
                const NSUInteger y0 = H * (NSUInteger)s / (NSUInteger)strips, y1 = H * (NSUInteger)(s + 1) / (NSUInteger)strips;
                [e setScissorRect:(MTLScissorRect){0, y0, W, y1 - y0}];
                [e setRenderPipelineState:p->draws];
                for (NSNumber* k in p->buffers) [e setFragmentBuffer:p->buffers[k] offset:0 atIndex:k.unsignedIntegerValue];
                for (NSNumber* k in p->pictures) [e setFragmentTexture:p->pictures[k] atIndex:k.unsignedIntegerValue];
                [p->samplers enumerateIndexesUsingBlock:^(NSUInteger i, BOOL* stop) {
                    (void)stop;
                    [e setFragmentSamplerState:m->sampler atIndex:i];
                }];
                [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [e endEncoding];
                const int done = finish(c, err, err_size);
                if (done != 1) return done;
            }
            p->strips = (int)MIN((uint64_t)kMostStrips, (now() - began) / kStripNs + 1);
        }
        id<MTLCommandBuffer> c = [m->queue commandBuffer];
        id<MTLBlitCommandEncoder> b = [c blitCommandEncoder];
        [b copyFromTexture:m->target sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(W, H, 1) toBuffer:m->readback destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:row * H];
        [b endEncoding];
        const int done = finish(c, err, err_size);
        if (done != 1) return done;
        for (NSUInteger y = 0; y < H; ++y) {
            uint8_t* to = rgba + y * W * 4;
            memcpy(to, (const uint8_t*)m->readback.contents + y * row, W * 4);
            for (NSUInteger x = 0; x < W; ++x) to[4 * x + 3] = 255;
        }
        return 1;
    }
}
