/* The GPU, as a shader being tried uses it (`blit --shader-run`,
 * src/editor/shaderrun.cpp): one shader at a time, a fragment shader drawn
 * over the whole of a picture or a compute shader that writes one, the
 * inputs it declares found and given, and the picture read back. Nothing of
 * blit's own window is here: it runs in a program of its own, so that a
 * shader that never ends, or a driver that fails on it, takes only that
 * program with it.
 *
 * Metal on Apple's systems (shader_metal.m: the shader is MSL), Vulkan
 * everywhere else (shader_vulkan.cpp: SPIR-V). C, as gpu.h is. */
#ifndef BLIT_SHADERGPU_H
#define BLIT_SHADERGPU_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BlitShaderGpu BlitShaderGpu;

/* What a shader declares that is to be given: a block of bytes, a value in
 * one (told after its block), a picture it reads. */
enum { BLIT_SHADER_BLOCK, BLIT_SHADER_VALUE, BLIT_SHADER_PICTURE };
typedef struct BlitShaderInput {
    int kind;
    int slot;             /* the block's number (a value's too), or the picture's */
    uint32_t offset;      /* a value's place in its block */
    uint32_t size;        /* a block's bytes */
    char type;            /* a value's numbers: 'f' float, 'i' int, 'u' uint, 'b' a bool of one byte */
    int count;            /* how many of them, 1 to 4, one after another */
    const char* name;     /* as the shader has it; of a value inside another: "light.at", "steps[2]" */
} BlitShaderInput;
typedef void (*BlitShaderTell)(void* to, const BlitShaderInput* in);

BlitShaderGpu* blit_shader_gpu_create(char* err, size_t err_size);
void blit_shader_gpu_destroy(BlitShaderGpu* g);
const char* blit_shader_gpu_name(const BlitShaderGpu* g);

/* A shader taken in place of the last: its code (SPIR-V, or MSL's text), the
 * function it starts at, whether it is a compute shader (group: the size of
 * its groups, three numbers, where its text gives one that MSL does not
 * keep; or null). What it declares is told, every block is zeros and every picture a checkerboard. 0, and why in
 * err, if it cannot be drawn with: the last one is still there. */
int blit_shader_gpu_load(BlitShaderGpu* g, const void* code, size_t size, const char* entry, int compute, const uint32_t* group, BlitShaderTell tell, void* to, char* err, size_t err_size);
/* Bytes of a block, from the next draw on; a picture (rows from the top,
 * RGBA). 0: there is no such block, place or picture. */
int blit_shader_gpu_set(BlitShaderGpu* g, int block, uint32_t offset, const void* bytes, uint32_t size);
int blit_shader_gpu_picture(BlitShaderGpu* g, int slot, const uint8_t* rgba, int w, int h);
/* Drawn, w by h, into rgba (w * h * 4 bytes, rows from the top, opaque),
 * waiting for it as long as it takes. 1; 0 if it could not be, or -1 if the
 * GPU gave up on it (a time limit of the system's, a fault): why in err. */
int blit_shader_gpu_draw(BlitShaderGpu* g, int w, int h, uint8_t* rgba, char* err, size_t err_size);

#ifdef __cplusplus
}
#endif

#endif
