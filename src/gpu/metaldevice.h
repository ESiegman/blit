// The GPU as Metal has it, found without the WindowServer.
#pragma once

#import <Metal/Metal.h>

// The system's default GPU. Asking Metal for it asks the WindowServer which
// GPU shows the desktop, which only matters where there are two: with one,
// it is taken from the list, and a run with no window (the tests) never
// connects to what draws the user's screen.
static inline id<MTLDevice> blit_metal_device(void) {
    NSArray<id<MTLDevice>>* all = MTLCopyAllDevices();
    return all.count == 1 ? all.firstObject : MTLCreateSystemDefaultDevice();
}
