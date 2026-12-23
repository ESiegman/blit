// The stand-in for a chip's trace unit: registers of its own in RAM, which
// blit writes as a unit's (.blit/chip.json), and at the end of the work
// the buffer as a real one would have left it (recorded.S), if it is on.
typedef unsigned u32;
struct Unit {
    volatile u32 control, base, size, pointer, status;
} unit;
u32 blit_trace[256] __attribute__((aligned(1024)));
extern const unsigned char recorded[], recorded_end[];
extern const u32 recorded_at, recorded_wrapped;

void fill(void) {
    if (!(unit.control & 1))
        return;
    unsigned char *to = (unsigned char *)unit.base;
    u32 n = (u32)(recorded_end - recorded);
    for (u32 i = 0; i < n && i < unit.size; ++i)
        to[i] = recorded[i];
    unit.pointer = unit.base + recorded_at;
    unit.status = recorded_wrapped << 1 | 1;
}
