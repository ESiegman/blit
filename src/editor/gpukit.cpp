#include "gpukit.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#include "amount.hpp"
#include "cxxtext.hpp"
#include "sdkfind.hpp"
#include "strutil.hpp"
#include "csv.hpp"
#include "shell.hpp"
#include "gpucode.hpp"
#include "isa.hpp"
#include "json.hpp"
#include "match.hpp"
#include "nsysfind.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

template <typename F>
void each_line(std::string_view text, F f) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        f(l);
        at = nl + 1;
    }
}

int to_int(std::string_view s, int otherwise = -1) {
    s = trim(s);
    int n = otherwise;
    if (s.empty() || std::from_chars(s.data(), s.data() + s.size(), n).ec != std::errc{}) return otherwise;
    return n;
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string base_name(std::string_view p) { return std::string(path_base(p)); }

// ---------------------------------------------------------------- the instructions' families

struct Family {
    const char* prefix;
    const char* text;
};

// The common CDNA (gfx9: MI100 to MI355; gfx1250: MI455X) and RDNA (gfx10 to
// gfx12) families, CDNA 5's own as its ISA guide and LLVM's say them,
// in plain words: longest prefix wins.
constexpr Family kFamilies[] = {
    // Waits and barriers.
    {"s_waitcnt", "Waits until few enough memory operations are still outstanding: vmcnt counts vector memory loads (and on CDNA stores), lgkmcnt LDS, scalar memory and messages, expcnt exports. Samples stalled here mean the load before it was not hidden by other work."},
    {"s_waitcnt_vscnt", "Waits for the vector memory stores still outstanding (RDNA counts stores apart from loads)."},
    {"s_waitcnt_vmcnt", "Waits for the vector memory loads still outstanding (vmcnt alone)."},
    {"s_waitcnt_lgkmcnt", "Waits for the LDS, scalar memory and message operations still outstanding (lgkmcnt alone)."},
    {"s_waitcnt_expcnt", "Waits for the exports (and GDS operations) still outstanding."},
    {"s_wait_loadcnt", "Waits for the vector memory loads still outstanding (RDNA 4 and CDNA 5 have a counter of their own for them)."},
    {"s_wait_storecnt", "Waits for the vector memory stores still outstanding (RDNA 4 and CDNA 5)."},
    {"s_wait_dscnt", "Waits for the LDS operations still outstanding (RDNA 4 and CDNA 5)."},
    {"s_wait_kmcnt", "Waits for the scalar memory loads and messages still outstanding (RDNA 4 and CDNA 5)."},
    {"s_wait_samplecnt", "Waits for the image samples still outstanding (RDNA 4)."},
    {"s_wait_bvhcnt", "Waits for the ray-tracing (BVH) operations still outstanding (RDNA 4)."},
    {"s_wait_expcnt", "Waits for the exports still outstanding (RDNA 4)."},
    {"s_wait_loadcnt_dscnt", "Waits for the vector memory loads and the LDS operations still outstanding, both in one (RDNA 4 and CDNA 5)."},
    {"s_wait_storecnt_dscnt", "Waits for the vector memory stores and the LDS operations still outstanding, both in one (RDNA 4 and CDNA 5)."},
    {"s_wait_xcnt", "Waits until the addresses of the memory operations before it are translated (CDNA 5): only then can none of them fault and be done again, so the registers they read may be written over. Shorter than waiting for their data."},
    {"s_wait_asynccnt", "Waits for the loads that go straight from global memory to LDS (CDNA 5's global_load_async_to_lds). The compiler never adds it by itself."},
    {"s_wait_tensorcnt", "Waits for the tensor data mover's copies (CDNA 5's tensor_load_to_lds and tensor_store_from_lds). The compiler never adds it by itself."},
    {"s_wait_alu", "Waits for earlier ALU results a later instruction depends on (RDNA 4's hazard wait)."},
    {"s_barrier", "The work-group's barrier (__syncthreads()): the wave waits here until every wave of its work-group has come. It does not wait for memory: an s_waitcnt before it does."},
    {"s_barrier_signal", "Says this wave has reached the barrier (the split barrier of RDNA 4 and CDNA 5: s_barrier_wait waits for the others; -1 is the work-group's own, m0 or a number a named one)."},
    {"s_barrier_wait", "Waits for every wave to have signalled the barrier (RDNA 4 and CDNA 5): all of the work-group's for -1, those that joined it for a named one."},
    {"s_barrier_signal_isfirst", "Says this wave has reached the barrier, and gives in SCC whether it is the first to."},
    {"s_barrier_init", "Sets up a named barrier (CDNA 5): how many waves it waits for."},
    {"s_barrier_join", "Joins this wave to a named barrier (CDNA 5): from now on it is one of those the barrier waits for. A wave is in one at a time."},
    {"s_barrier_leave", "Leaves the named barrier the wave had joined (CDNA 5): it waits for one fewer."},
    {"s_wakeup_barrier", "Wakes the waves that wait at a named barrier (CDNA 5), whether the others have come or not."},
    {"s_get_barrier_state", "Reads a barrier's state: how many waves it waits for and how many have come."},
    {"s_monitor_sleep", "Sleeps until a line of memory that a load_monitor watches changes, or a time has passed (CDNA 5): waiting for a flag without a loop of loads."},
    {"s_set_vgpr_msb", "Says which quarter of the registers the numbers of the next instructions' VGPRs mean (CDNA 5): an instruction can name 256, and a wave has up to 1,024. The listing says the register meant beside each: v24 /*v792*/. It does no work of its own."},
    {"s_nop", "Does nothing for a cycle or a few: the compiler's wait between two instructions the hardware cannot issue back to back."},
    {"s_delay_alu", "Tells RDNA 3 and later (and CDNA 5) how far back the next VALU instruction's input was made, so that it waits just long enough (in place of s_nop)."},
    {"s_sleep", "Puts the wave to sleep for a while (a spin loop's back-off)."},
    {"s_setprio", "Raises or lowers the wave's priority among the SIMD's waves (the compiler raises it around matrix core work)."},
    {"s_clause", "Keeps the memory instructions that follow together as one clause, issued back to back."},
    // Control flow.
    {"s_branch", "Jumps, for the whole wave."},
    {"s_cbranch_execz", "Jumps when no lane is active: the whole wave skips a block every lane has left (an if none of its lanes took)."},
    {"s_cbranch_execnz", "Jumps when some lane is still active: a divergent loop goes round again while any lane is in it."},
    {"s_cbranch_scc0", "Jumps when the scalar condition (SCC, from an s_cmp) is false: a uniform branch, the same for every lane."},
    {"s_cbranch_scc1", "Jumps when the scalar condition (SCC, from an s_cmp) is true: a uniform branch, the same for every lane."},
    {"s_cbranch_vccz", "Jumps when no lane's VCC bit is set (a vector compare false for every lane)."},
    {"s_cbranch_vccnz", "Jumps when some lane's VCC bit is set."},
    {"s_endpgm", "The kernel's end: the wave ends and frees its registers and LDS."},
    {"s_trap", "Traps to the trap handler or the debugger (an assert that failed, __builtin_trap, abort)."},
    {"s_setpc", "Jumps to an address in SGPRs (a return from a call)."},
    {"s_swappc", "Calls a function: jumps to an address in SGPRs, keeping the return address (a call that was not inlined)."},
    {"s_set_pc", "Jumps to an address in SGPRs (a return from a call)."},
    {"s_swap_pc", "Calls a function: jumps to an address in SGPRs, keeping the return address (a call that was not inlined)."},
    {"s_get_pc", "Reads the program counter into SGPRs (to find constants and functions relative to the code)."},
    {"s_add_pc", "Jumps by a distance, for the whole wave (CDNA 5's branch to a place too far for s_branch)."},
    {"s_getpc", "Reads the program counter into SGPRs (to find constants and functions relative to the code)."},
    {"s_call", "Calls a function, keeping the return address in SGPRs."},
    {"s_sendmsg", "Sends a message to the hardware (a wave's end, freeing its VGPRs early, a debugger's)."},
    // The exec mask (divergence).
    {"s_and_saveexec", "Saves the exec mask and keeps only the lanes where the condition holds: the start of an if that lanes take apart (divergence)."},
    {"s_and_not1_saveexec", "Saves the exec mask and keeps the lanes where the condition does not hold: an else."},
    {"s_andn2_saveexec", "Saves the exec mask and keeps the lanes where the condition does not hold: an else."},
    {"s_or_saveexec", "Saves the exec mask and adds lanes back to it: where divergent paths meet again."},
    {"s_xor_saveexec", "Saves the exec mask and flips it to the lanes that did not take the if: the else of a divergent branch."},
    // Scalar memory.
    {"s_load", "A scalar memory load: values the same for every lane (the kernel's arguments, a uniform pointer's data) read through the scalar cache into SGPRs, once for the wave. Waited for with lgkmcnt (kmcnt on RDNA 4 and CDNA 5)."},
    {"s_buffer_load", "A scalar load through a buffer resource: uniform data (a constant buffer) into SGPRs, once for the wave."},
    {"s_store", "A scalar memory store from SGPRs."},
    {"s_buffer_store", "A scalar store through a buffer resource."},
    {"s_prefetch_inst", "Brings code into the instruction cache before it is reached."},
    {"s_prefetch_data", "Brings memory into the scalar data cache before it is loaded."},
    {"s_buffer_prefetch", "Brings memory into the scalar data cache before it is loaded, through a buffer resource."},
    {"s_dcache_inv", "Invalidates the scalar data cache, so the next scalar loads read memory again."},
    {"s_dcache_wb", "Writes the scalar data cache back to memory."},
    {"s_memtime", "Reads the shader clock (64 bits) into SGPRs: clock64() and timing code."},
    {"s_memrealtime", "Reads the constant-rate real-time clock into SGPRs: wall_clock64()."},
    {"s_getreg", "Reads a hardware register (the wave's place: its CU, SIMD and slot, the mode, the clock) into an SGPR."},
    {"s_setreg", "Writes a hardware register (the floating-point mode, say)."},
    {"s_icache_inv", "Invalidates the instruction cache."},
    // Scalar ALU.
    {"s_mov", "Copies a value into SGPRs, once for the whole wave."},
    {"s_movk", "Puts a 16-bit constant into an SGPR."},
    {"s_cmp", "Compares two uniform values, setting the scalar condition (SCC) for the whole wave."},
    {"s_cselect", "Chooses one of two uniform values by the scalar condition (SCC)."},
    {"s_bcnt1", "Counts the set bits of SGPRs: often how many lanes are active (a popcount of exec or of a ballot)."},
    {"s_ff1", "Finds the first set bit of SGPRs (the first active lane)."},
    {"s_flbit", "Finds the last set bit of SGPRs."},
    {"s_bitset", "Sets or clears one bit of SGPRs."},
    {"s_mul", "Multiplies uniform integers in SGPRs, once for the wave (index and address arithmetic)."},
    {"s_", "A scalar ALU instruction: done once for the whole wave on values in SGPRs, the same for every lane (addresses, loop counters, uniform values), beside the vector work."},
    // Vector ALU: lanes and moves.
    {"v_mov", "Copies a value for each active lane (into a VGPR)."},
    {"v_cndmask", "Chooses, for each lane, one of two values by a bit of a mask (VCC or an SGPR pair): a ?: or a min that lanes decide apart, without a branch."},
    {"v_readfirstlane", "The first active lane's value into an SGPR: a value every lane has the same, made uniform."},
    {"v_readlane", "One lane's value into an SGPR."},
    {"v_writelane", "An SGPR's value into one lane's VGPR."},
    {"v_mbcnt_lo", "Counts the bits of a mask below this lane (with v_mbcnt_hi for lanes 32 to 63): the lane's own index (with -1 as the mask), or its place among the active lanes."},
    {"v_mbcnt_hi", "Counts the bits of a mask below this lane in lanes 32 to 63 (after v_mbcnt_lo): the lane's index in a wave64."},
    {"v_permlane", "Exchanges values between lanes across rows (RDNA's v_permlane16, v_permlanex16, v_permlane64): shuffles wider than DPP's 16 lanes, without LDS."},
    {"v_permlane16_swap", "Exchanges values between the two halves of each row of 32 lanes (CDNA 4 and 5): a step of a transpose, without LDS."},
    {"v_dual_", "Two vector ALU instructions in one (VOPD: RDNA 3 and later in waves of 32, and CDNA 5): the one after :: is done at the same time, on registers of other banks."},
    {"v_swap", "Swaps two VGPRs."},
    // Vector ALU: arithmetic.
    {"v_add", "Adds, for each active lane (_f32 floats, _u32 and _i32 integers; _co with a carry out to VCC, the low half of a 64-bit add)."},
    {"v_addc", "Adds with the carry from VCC: the high half of a 64-bit add (an address)."},
    {"v_add_co", "Adds 32-bit integers for each lane with a carry out (VCC or an SGPR pair): the low half of a 64-bit add, an address usually."},
    {"v_add_lshl", "Adds then shifts left, for each lane: index arithmetic in one instruction."},
    {"v_sub", "Subtracts, for each active lane (_co: with a borrow out)."},
    {"v_subrev", "Subtracts the other way round (b - a), for each active lane."},
    {"v_subb", "Subtracts with the borrow from VCC: the high half of a 64-bit subtraction."},
    {"v_mul", "Multiplies, for each active lane (v_mul_lo_u32 and v_mul_hi_u32: a 32-bit integer product's low and high halves, at a quarter of the rate)."},
    {"v_mad", "Multiplies and adds, for each active lane (v_mad_u64_u32: a 64-bit address from an index, in one)."},
    {"v_mac", "Multiplies and adds into its destination, for each active lane."},
    {"v_fma", "A fused multiply-add for each active lane (a*b + c, rounded once): the work of most float arithmetic."},
    {"v_fmac", "A fused multiply-add into its destination (d = a*b + d), for each active lane."},
    {"v_fmamk", "A fused multiply-add with a constant as the multiplier."},
    {"v_fmaak", "A fused multiply-add with a constant to add."},
    {"v_pk_", "Packed math: two 16-bit values in each register (and from CDNA 2 on, v_pk_fma_f32 and its kin: two 32-bit ones in a pair), both done at once."},
    {"v_dot", "A dot product of packed small values into one (v_dot2_f32_f16: two halves multiplied and summed into a float; v_dot4_i32_i8: four bytes)."},
    {"v_max", "The larger of its operands, for each active lane (v_max3: of three)."},
    {"v_min", "The smaller of its operands, for each active lane (v_min3: of three)."},
    {"v_med3", "The middle one of three values, for each lane: a clamp in one instruction."},
    {"v_cmp", "Compares, for each active lane, writing a bit a lane into VCC or an SGPR pair: what a divergent if or a v_cndmask then reads."},
    {"v_cmpx", "Compares, for each active lane, and switches off (in exec) the lanes where it fails: the if's condition and its narrowing in one."},
    {"v_cvt", "Converts between number formats, for each active lane (float and integer, 16 and 32 bits; _pk_: two at once)."},
    {"v_rcp", "An approximate reciprocal (1/x), for each lane, at a quarter of the rate (RDNA 3: on its own transcendental unit)."},
    {"v_rsq", "An approximate reciprocal square root, for each lane, at a quarter of the rate."},
    {"v_sqrt", "A square root, for each lane, at a quarter of the rate."},
    {"v_exp", "An approximate 2 to the power x, for each lane (expf is this and a multiply)."},
    {"v_log", "An approximate log base 2, for each lane."},
    {"v_sin", "An approximate sine (of x turns), for each lane."},
    {"v_cos", "An approximate cosine (of x turns), for each lane."},
    {"v_tanh", "An approximate hyperbolic tangent, for each lane (CDNA 5)."},
    {"v_prng", "The next number of a pseudo-random series, for each lane (CDNA 4 and 5): rounding by chance."},
    {"v_cvt_scale", "Converts from a small float format and multiplies by a power of two, for each lane: a block of numbers that share a scale (MX formats, CDNA 4 and 5)."},
    {"v_div_scale", "A step of an exact (IEEE) division: a / b without fast math is v_div_scale, v_rcp, a few FMAs, v_div_fmas and v_div_fixup."},
    {"v_div_fmas", "A step of an exact (IEEE) division (see v_div_scale)."},
    {"v_div_fixup", "The last step of an exact division: infinities, zeros and NaNs put right."},
    {"v_ldexp", "Multiplies by a power of two, for each lane."},
    {"v_frexp", "Splits a float into its mantissa and exponent, for each lane."},
    {"v_fract", "The fractional part of a float, for each lane."},
    {"v_floor", "Rounds down, for each lane."},
    {"v_ceil", "Rounds up, for each lane."},
    {"v_trunc", "Rounds toward zero, for each lane."},
    {"v_rndne", "Rounds to the nearest even, for each lane."},
    // Vector ALU: bits.
    {"v_lshlrev", "Shifts left, for each lane (rev: the shift's amount comes first)."},
    {"v_lshrrev", "Shifts right (logical), for each lane (rev: the amount first)."},
    {"v_ashrrev", "Shifts right keeping the sign, for each lane (rev: the amount first)."},
    {"v_lshl_add", "Shifts left then adds, for each lane: an index scaled and offset in one."},
    {"v_lshl_or", "Shifts left then ors, for each lane: bits packed in one."},
    {"v_and", "Bitwise and, for each lane."},
    {"v_or", "Bitwise or, for each lane (v_or3: of three)."},
    {"v_xor", "Bitwise exclusive or, for each lane."},
    {"v_not", "Bitwise not, for each lane."},
    {"v_bfe", "Takes a field of bits out of a value, for each lane."},
    {"v_bfi", "Puts bits into a field of a value, for each lane."},
    {"v_alignbit", "Takes 32 bits out of a 64-bit pair at a bit offset, for each lane (a rotate, a funnel shift)."},
    {"v_bitop3", "Any bitwise function of three values, for each lane: bitop3: is its truth table (CDNA 4 and 5)."},
    {"v_perm", "Picks bytes out of two values into one, for each lane."},
    {"v_bfrev", "Reverses the bits, for each lane."},
    {"v_ffbh", "Finds the first set bit from the top, for each lane (count leading zeros)."},
    {"v_ffbl", "Finds the first set bit from the bottom, for each lane."},
    {"v_bcnt", "Counts the set bits, for each lane (popcount)."},
    // Matrix cores.
    {"v_mfma", "A matrix fused multiply-add on CDNA's matrix cores: a block of A times a block of B added to C, the blocks spread over the wave's lanes, C in AGPRs or VGPRs. The name says its shape: v_mfma_f32_32x32x8_f16 is a 32x32 result, 8 deep, f16 in and f32 out. It takes many cycles: independent ones in a row keep the matrix cores busy."},
    {"v_smfmac", "A sparse matrix multiply-add (CDNA 3 on): A with two of every four values zero (4:2 structured sparsity), at twice the dense rate."},
    {"v_wmma", "A wave matrix multiply-accumulate (RDNA 3 and 4's matrix instructions, and in CDNA 5 those of its matrix cores): a tile of A times one of B added to C, held across the wave's lanes in VGPRs. The name says its shape: v_wmma_f32_16x16x64_fp8_fp8 is a 16x16 result, 64 deep, fp8 in and f32 out. It takes many cycles: independent ones in a row keep the unit busy."},
    {"v_swmmac", "A sparse wave matrix multiply-accumulate (RDNA 4 and CDNA 5): A with two of every four values zero (4:2 structured sparsity)."},
    {"v_accvgpr_read", "Copies an AGPR (an accumulation register, where MFMA keeps its results) into a VGPR."},
    {"v_accvgpr_write", "Copies a value into an AGPR, ready for MFMA (or a spill of a VGPR into an AGPR)."},
    {"v_accvgpr_mov", "Copies one AGPR into another."},
    {"v_", "A vector ALU instruction: done for each active lane (exec) on its own values in VGPRs."},
    // LDS.
    {"ds_read", "Reads LDS (__shared__ memory, the work-group's own) into VGPRs; _b128 reads 16 bytes a lane. Lanes reading the same bank at different addresses wait for each other (bank conflicts). Waited for with lgkmcnt (dscnt on RDNA 4 and CDNA 5)."},
    {"ds_load", "Reads LDS (__shared__ memory, the work-group's own) into VGPRs; _b128 reads 16 bytes a lane. Bank conflicts slow it. Waited for with lgkmcnt (dscnt on RDNA 4 and CDNA 5)."},
    {"ds_read2", "Reads two values from LDS at two offsets in one instruction (read2st64: offsets in steps of 64 elements)."},
    {"ds_load_2addr", "Reads two values from LDS at two offsets in one instruction."},
    {"ds_write", "Writes VGPRs into LDS (__shared__ memory). Bank conflicts slow it."},
    {"ds_store", "Writes VGPRs into LDS (__shared__ memory). Bank conflicts slow it."},
    {"ds_write2", "Writes two values into LDS at two offsets in one instruction."},
    {"ds_store_2addr", "Writes two values into LDS at two offsets in one instruction."},
    {"ds_add", "An atomic add in LDS (_rtn: giving back the value before)."},
    {"ds_sub", "An atomic subtract in LDS."},
    {"ds_min", "An atomic minimum in LDS."},
    {"ds_max", "An atomic maximum in LDS."},
    {"ds_and", "An atomic and in LDS."},
    {"ds_or", "An atomic or in LDS."},
    {"ds_xor", "An atomic exclusive or in LDS."},
    {"ds_inc", "An atomic increment (wrapping) in LDS."},
    {"ds_dec", "An atomic decrement (wrapping) in LDS."},
    {"ds_cmpst", "An atomic compare-and-swap in LDS."},
    {"ds_cmpstore", "An atomic compare-and-swap in LDS."},
    {"ds_wrxchg", "An atomic exchange in LDS."},
    {"ds_storexchg", "An atomic exchange in LDS."},
    {"ds_load_tr", "Reads LDS and transposes: the lanes' values as the columns of a block, not its rows (a matrix's other order, for v_wmma)."},
    {"ds_atomic_barrier_arrive", "Arrives at a barrier kept in LDS (CDNA 5): counts down those it waits for, and starts its next round when all have come."},
    {"ds_atomic_async_barrier_arrive", "Arrives at a barrier kept in LDS once the asynchronous loads before it are done (CDNA 5)."},
    {"ds_bpermute", "Each lane reads the value of the lane its address names, through LDS's crossbar but not its memory: __shfl and its kin."},
    {"ds_permute", "Each lane writes its value to the lane its address names, through LDS's crossbar but not its memory."},
    {"ds_swizzle", "Lanes exchange values in a fixed pattern (a butterfly, a broadcast in groups), through LDS's crossbar but not its memory: __shfl_xor's kin."},
    {"ds_append", "Adds the count of active lanes to a counter in LDS (or GDS), giving each lane its slot: a queue's append."},
    {"ds_consume", "Takes the count of active lanes from a counter in LDS (or GDS)."},
    {"ds_gws", "Global wave sync: a barrier or semaphore across work-groups (GDS)."},
    {"ds_", "An LDS instruction: the work-group's local data share (__shared__ memory)."},
    // Global, buffer, flat and scratch memory.
    {"global_load", "Reads global memory: each lane from its own address (a 64-bit pointer in VGPRs, or an SGPR base and a VGPR offset), through the vector L1 and L2 caches. Waited for with vmcnt (loadcnt on RDNA 4 and CDNA 5). Neighbouring lanes reading neighbouring addresses (coalesced) is what makes it fast."},
    {"global_load_lds", "Reads global memory straight into LDS, past the VGPRs (CDNA 3 on): a tile staged for the matrix cores."},
    {"global_load_async_to_lds", "Copies global memory straight into LDS while the wave goes on (CDNA 5): a tile staged ahead of the matrix work. Waited for with asynccnt."},
    {"cluster_load_async_to_lds", "Copies global memory straight into the LDS of several work-groups of a cluster at once (CDNA 5), M0 saying which: what they all need is read from L2 once. Waited for with asynccnt."},
    {"cluster_load", "Reads global memory once for several work-groups of a cluster (CDNA 5), M0 saying which."},
    {"tensor_load_to_lds", "Has the tensor data mover copy a tile of a tensor from global memory into LDS (CDNA 5): its place, shape and strides are in descriptors in SGPRs, and the wave goes on meanwhile. Waited for with tensorcnt."},
    {"tensor_store_from_lds", "Has the tensor data mover copy a tile from LDS to global memory (CDNA 5), as its descriptors in SGPRs say. Waited for with tensorcnt."},
    {"tensor_stop", "Stops the wave's tensor data mover copies (CDNA 5)."},
    {"global_load_monitor", "Reads global memory and watches the line it came from: s_monitor_sleep then sleeps until it changes (CDNA 5)."},
    {"flat_load_monitor", "Reads memory at a flat address and watches the line it came from: s_monitor_sleep then sleeps until it changes (CDNA 5)."},
    {"global_load_tr", "Reads global memory and transposes: the lanes' values as the columns of a block, not its rows (for v_wmma)."},
    {"global_prefetch", "Brings a line of global memory into the L2 cache before it is loaded (CDNA 5): no register waits for it."},
    {"flat_prefetch", "Brings a line of memory into the L2 cache before it is loaded (CDNA 5): no register waits for it."},
    {"global_wb", "Writes caches back to memory as far as its scope says: a release's part (RDNA 4 and CDNA 5)."},
    {"global_inv", "Invalidates caches as far as its scope says: an acquire's part (RDNA 4 and CDNA 5)."},
    {"global_wbinv", "Writes caches back and invalidates them, as far as its scope says (RDNA 4 and CDNA 5)."},
    {"global_store", "Writes global memory from each lane's VGPRs, through the caches (waited for with vscnt or storecnt on RDNA, vmcnt on CDNA)."},
    {"global_atomic", "An atomic read-modify-write in global memory, done in the L2 cache (a return form, glc or sc0 set, gives back the value before; without it the wave does not wait for it)."},
    {"buffer_load", "Reads memory through a buffer resource (base, size and stride in four SGPRs) plus each lane's offset: out of range it reads zero, so it needs no bounds check of its own. Waited for with vmcnt."},
    {"buffer_store", "Writes memory through a buffer resource plus each lane's offset; out of range, nothing is written."},
    {"buffer_atomic", "An atomic read-modify-write through a buffer resource, done in the L2 cache."},
    {"buffer_wbinvl1", "Writes back and invalidates the vector L1 cache (a memory fence's part, GCN and CDNA 1)."},
    {"buffer_wbl2", "Writes the L2 cache back to memory (a system-scope release on CDNA 2 and 3)."},
    {"buffer_inv", "Invalidates the vector caches (an acquire's part on CDNA 3)."},
    {"buffer_gl0_inv", "Invalidates RDNA's first-level (GL0) cache: an acquire's part."},
    {"buffer_gl1_inv", "Invalidates RDNA's GL1 cache: an acquire's part."},
    {"flat_load", "Reads memory at a flat address, which may be global memory, LDS or scratch, told apart for each lane as it runs: it counts against both vmcnt and lgkmcnt. The compiler uses it when it cannot tell which; a pointer it can tell is global (a kernel's argument, __restrict__) gets global_load instead."},
    {"flat_store", "Writes memory at a flat address (global, LDS or scratch, told apart as it runs): counts against both vmcnt and lgkmcnt."},
    {"flat_atomic", "An atomic at a flat address (global or LDS, told apart as it runs)."},
    {"scratch_load", "Reads scratch: the lane's private memory in global memory (registers spilled, an array indexed as it runs, the stack). As slow as global memory: in a hot loop, a sign of spilling."},
    {"scratch_store", "Writes scratch: the lane's private memory in global memory (registers spilled, an array indexed as it runs, the stack). In a hot loop, a sign of spilling."},
    {"image_", "An image (texture) instruction: a load, store or sample through an image resource."},
    {"tbuffer_", "A typed buffer access: memory through a buffer resource, converted from a format (8-bit unsigned normalized, say)."},
    {"exp", "An export (graphics): a pixel's colour, a vertex's position."},
};

// "_dpp" and "_sdwa", "_e32" and "_e64": what the end of a name says.
std::string_view without_encoding(std::string_view m, std::string* note) {
    for (const auto& [end, said] : {std::pair<std::string_view, const char*>{"_dpp", " (_dpp: one operand read from another lane of its row of 16, as a shuffle, a scan or a reduction does it, without LDS.)"},
                                    {"_sdwa", " (_sdwa: on a byte or a 16-bit half of its registers.)"},
                                    {"_e64", ""},
                                    {"_e32", ""},
                                    {"_e64_dpp", " (_dpp: one operand read from another lane of its row of 16.)"}})
        if (m.ends_with(end)) {
            *note = said;
            return m.substr(0, m.size() - end.size());
        }
    return m;
}

}  // namespace

std::string insn_doc(std::string_view mnemonic) {
    std::string note;
    const std::string m = str_lower(without_encoding(trim(mnemonic), &note));
    if (m.empty()) return {};
    const Family* best = nullptr;
    size_t len = 0;
    for (const Family& f : kFamilies) {
        const std::string_view p = f.prefix;
        // ("exp" is the export alone, not v_exp's start or "expcnt".)
        if (p == "exp" ? m == "exp" || m.starts_with("exp ") : m.starts_with(p))
            if (p.size() > len) best = &f, len = p.size();
    }
    if (!best) return {};
    return best->text + note;
}

std::string insn_doc_table() {
    std::string out;
    for (const Family& f : kFamilies) out += std::string(f.prefix) + "\t" + f.text + "\n";
    return out;
}

// ---------------------------------------------------------------- ISA compared

namespace {

// A line's text without its comment (the compiler's "; ...", a disassembly's "; <sym+0x10>").
std::string_view uncommented(std::string_view l) {
    if (const size_t sc = l.find(';'); sc != std::string_view::npos) l = l.substr(0, sc);
    if (const size_t sl = l.find("//"); sl != std::string_view::npos) l = l.substr(0, sl);
    while (!l.empty() && (l.back() == ' ' || l.back() == '\t' || l.back() == '\r')) l.remove_suffix(1);
    return l;
}

}  // namespace

std::string isa_normalized(std::string_view text, const GpuRegisters& written) {
    std::map<std::string_view, std::map<int, int>> regs;
    std::map<std::string_view, int> next;
    std::map<std::string, int> labels;
    std::string out;
    auto label = [&](std::string_view name) {
        const auto [it, fresh] = labels.emplace(std::string(name), static_cast<int>(labels.size()));
        return ".L" + std::to_string(it->second);
    };
    // (Each register of a tuple numbered by itself: one read alone later is
    // then known as the element it is.)
    auto reg = [&](std::string_view cls, int r) {
        const auto [it, fresh] = regs[cls].try_emplace(r, next[cls]);
        if (fresh) ++next[cls];
        return it->second;
    };
    // A tuple as it is written now: "[2:5]", or its runs where its registers were met apart: "[0,3:5]".
    auto tuple = [&](std::string_view cls, int lo, int hi) {
        std::string s = "[";
        for (int r = lo; r <= hi;) {
            const int first = reg(cls, r);
            int last = first;
            while (++r <= hi && reg(cls, r) == last + 1) ++last;
            s += (s.size() > 1 ? "," : "") + std::to_string(first) + (last > first || lo == hi ? ":" + std::to_string(last) : std::string());
        }
        return s + "]";
    };
    auto digits = [](std::string_view s, size_t at) {
        size_t e = at;
        while (e < s.size() && std::isdigit(static_cast<unsigned char>(s[e]))) ++e;
        return e;
    };
    // The register at the front of `s`: v12, s[4:5], %rd3; as it is written now, and how long it was.
    auto renamed = [&](std::string_view s) -> std::pair<std::string, size_t> {
        for (const std::string_view cls : written.classes) {
            if (!s.starts_with(cls)) continue;
            const size_t n = cls.size();
            if (const size_t e = digits(s, n); e > n && (e == s.size() || !word_char(s[e]))) {
                const int r = to_int(s.substr(n, e - n), 0);
                return {std::string(cls) + std::to_string(reg(cls, r)), e};
            }
            if (!written.ranges || n >= s.size() || s[n] != '[') continue;
            const size_t colon = s.find(':'), close = s.find(']');
            if (colon == std::string_view::npos || close == std::string_view::npos || colon > close) continue;
            const int lo = to_int(s.substr(n + 1, colon - n - 1)), hi = to_int(s.substr(colon + 1, close - colon - 1));
            if (lo < 0 || hi < lo || hi - lo >= 1024) continue;
            return {std::string(cls) + tuple(cls, lo, hi), close + 1};
        }
        return {{}, 0};
    };
    each_line(text, [&](std::string_view raw) {
        const std::string said = written.meant ? written.meant(raw) : std::string();
        const std::string_view l = uncommented(written.meant ? std::string_view(said) : raw);
        if (trim(l).empty()) return;
        if (!gpu_function(l).empty()) {
            regs.clear(), next.clear(), labels.clear();
            out += std::string(l) + "\n";
            return;
        }
        const std::string_view t = trim(l);
        if (l[0] != ' ' && l[0] != '\t' && t.ends_with(":")) {
            const std::string_view name = t.substr(0, t.size() - 1);
            const std::string as = renamed(name).first;
            out += (!as.empty() ? as : name.starts_with('%') ? std::string(name) : label(name)) + ":\n";
            return;
        }
        // An instruction: its name, then its operands, the registers renumbered.
        const size_t gap = t.starts_with('%') || t.starts_with('@') ? 0 : t.find_first_of(" \t");  // (assigned to, or on a condition: that first)
        const std::string_view name = t.substr(0, gap);
        const std::string_view ops = gap == std::string_view::npos ? std::string_view() : trim(t.substr(gap));
        std::string o;
        const bool branch = name.starts_with("s_branch") || name.starts_with("s_cbranch") || name.starts_with("s_call_");
        for (size_t i = 0; i < ops.size();) {
            const char c = ops[i];
            if (i == 0 || (!word_char(ops[i - 1]) && ops[i - 1] != '.')) {
                if (const auto [as, len] = renamed(ops.substr(i)); len) {
                    o += as;
                    i += len;
                    continue;
                }
                if (std::ranges::any_of(written.labels, [&](std::string_view w) { return ops.substr(i).starts_with(w); })) {
                    size_t e = i + 1;
                    while (e < ops.size() && (word_char(ops[e]) || ops[e] == '.' || ops[e] == '$')) ++e;
                    o += label(ops.substr(i, e - i));
                    i = e;
                    continue;
                }
            }
            if (c == ' ' || c == '\t') {
                if (!o.empty() && o.back() != ' ') o += ' ';
                ++i;
                continue;
            }
            o += c;
            ++i;
        }
        // (A branch's offset, a number, moves with every instruction before its target.)
        if (branch && !o.empty() && (std::isdigit(static_cast<unsigned char>(o[0])) || o[0] == '-')) o = "<target>";
        out += "    " + std::string(name) + (name.empty() || o.empty() ? "" : " ") + o + "\n";
    });
    return out;
}

std::vector<std::string> isa_functions(std::string_view text) {
    std::vector<std::string> out;
    each_line(text, [&](std::string_view raw) {
        const std::string_view l = uncommented(raw);
        if (const std::string_view f = gpu_function(l); !f.empty()) {
            std::string n(f);
            if (std::find(out.begin(), out.end(), n) == out.end()) out.push_back(std::move(n));
        }
    });
    return out;
}

std::string isa_function_text(std::string_view text, std::string_view name) {
    std::string out;
    bool in = false;
    each_line(text, [&](std::string_view raw) {
        const std::string_view l = uncommented(raw);
        if (const std::string_view f = gpu_function(l); !f.empty()) in = f == name;
        if (in) out += std::string(raw) + "\n";
    });
    return out;
}

// ---------------------------------------------------------------- occupancy

namespace {

int round_up(int n, int step) { return step <= 0 ? n : (n + step - 1) / step * step; }

// A SIMD's VGPRs a lane and their step, for a wave of `wave` lanes (RDNA's wave64 has half).
std::pair<int, int> vgpr_file(const GpuArch& a, int wave) {
    if (a.wave == 32 && wave == 64) return {a.vgprs / 2, a.vgpr_granule / 2};
    return {a.vgprs, a.vgpr_granule};
}

// Why a wave cannot have so many lanes there ("" where it can).
std::string no_such_wave(const GpuArch& a, int wave) {
    if (wave == a.wave || (wave == 64 && a.wave64)) return {};
    return std::string(a.name) + "'s waves have " + std::to_string(a.wave) + " lanes, not " + std::to_string(wave);
}

std::string kb(int bytes) { return size_text(static_cast<u64>(std::max(bytes, 0))); }

std::string pad(std::string s, size_t w) {
    size_t cells = 0;
    for (const char c : s) cells += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    if (cells < w) s.append(w - cells, ' ');
    return s;
}

}  // namespace

Occupancy occupancy(const GpuArch& a, int vgprs, int agprs, int sgprs, int lds, int group, int wave) {
    Occupancy o;
    if (wave <= 0) wave = a.wave;
    group = std::max(1, group);
    const auto [file, granule] = vgpr_file(a, wave);
    o.waves_per_group = (group + wave - 1) / wave;
    // VGPRs (and AGPRs): the waves a SIMD holds with as many as the kernel's.
    // (Where the registers would let more in than a SIMD takes, they are not what limits it: vgpr_room, sgpr_room.)
    int by_vgpr_waves = a.max_waves;
    bool vgpr_room = false, sgpr_room = false;
    const int used = a.unified ? round_up(std::max(0, vgprs), 4) + std::max(0, agprs) : std::max(0, vgprs);
    if (used > 0) {
        o.vgpr_alloc = round_up(used, granule);
        by_vgpr_waves = file / o.vgpr_alloc;
        if (used > a.max_vgprs) o.fits = false, o.why = std::to_string(used) + " VGPRs: more than a wave can have (" + std::to_string(a.max_vgprs) + ")";
    }
    if (a.agprs && agprs > 0) by_vgpr_waves = std::min(by_vgpr_waves, a.agprs / round_up(agprs, granule));
    if ((vgpr_room = by_vgpr_waves > a.max_waves)) by_vgpr_waves = a.max_waves;
    int by_sgpr_waves = -1;
    if (a.sgprs && sgprs > 0) {
        o.sgpr_alloc = round_up(sgprs, a.sgpr_granule);
        by_sgpr_waves = a.sgprs / o.sgpr_alloc;
        if ((sgpr_room = by_sgpr_waves > a.max_waves)) by_sgpr_waves = a.max_waves;
    }
    // In work-groups a unit (a CU, a WGP) holds at once.
    const int wpg = o.waves_per_group;
    o.by_waves = a.max_waves * a.simds / wpg;
    o.by_vgpr = by_vgpr_waves * a.simds / wpg;
    o.by_sgpr = by_sgpr_waves < 0 ? -1 : by_sgpr_waves * a.simds / wpg;
    o.by_lds = -1;
    if (lds > 0) {
        o.lds_alloc = round_up(lds, a.lds_granule);
        o.by_lds = a.lds_kb * 1024 / o.lds_alloc;
        if (lds > a.lds_wg_kb * 1024) o.fits = false, o.why = kb(lds) + " of LDS: more than a work-group can have (" + std::to_string(a.lds_wg_kb) + " KB)";
    }
    // (A work-group of one wave needs no barrier of the hardware's.)
    o.by_barriers = wpg > 1 ? a.max_groups : -1;
    if (const std::string no = no_such_wave(a, wave); !no.empty()) o.fits = false, o.why = no;
    if (group > 1024) o.fits = false, o.why = std::to_string(group) + " work-items: more than a work-group can have (1024)";
    o.groups = o.by_waves, o.limit = "waves";
    struct By {
        int n;
        const char* what;
        bool room;  // (as many as the waves let in, and no more to say of it)
    };
    for (const By& by : {By{o.by_sgpr, "SGPRs", sgpr_room}, By{o.by_lds, "LDS", false}, By{o.by_barriers, "barriers", true}, By{o.by_vgpr, "VGPRs", vgpr_room || used <= 0}})
        if (by.n >= 0 && (by.n < o.groups || (by.n == o.groups && !by.room))) o.groups = by.n, o.limit = by.what;
    if (!o.fits) o.groups = 0;
    o.waves_unit = o.groups * wpg;
    o.waves_simd = static_cast<double>(o.waves_unit) / a.simds;
    if (o.fits && o.groups == 0) o.fits = false, o.why = "a work-group of " + std::to_string(wpg) + " waves does not fit in a " + a.unit + " with these " + o.limit;
    return o;
}

std::string occupancy_text(const GpuArch& a, int vgprs, int agprs, int sgprs, int lds, int group, int wave) {
    if (wave <= 0) wave = a.wave;
    const Occupancy o = occupancy(a, vgprs, agprs, sgprs, lds, group, wave);
    const auto [file, granule] = vgpr_file(a, wave);
    std::string t;
    char b[256];
    t += "Occupancy on " + std::string(a.name) + " (" + a.family + ")\n";
    if (*a.runs_on) t += "  (code " + gpu_products(a) + ": the limits LLVM compiles it by, and one of them may have others)\n";
    std::snprintf(b, sizeof b, "  VGPRs %d%s \xC2\xB7 SGPRs %d \xC2\xB7 LDS %s a work-group \xC2\xB7 %d work-items (%d %s of %d)\n", vgprs, agprs > 0 ? (" \xC2\xB7 AGPRs " + std::to_string(agprs)).c_str() : "", sgprs,
                  kb(lds).c_str(), group, o.waves_per_group, o.waves_per_group == 1 ? "wave" : "waves", wave);
    t += b;
    t += "\n";
    if (!o.fits) {
        t += "  Does not fit: " + o.why + "\n";
    } else {
        std::snprintf(b, sizeof b, "  %.4g waves a SIMD (of %d at most), %d a %s: %d work-group%s at once, %s%s\n", o.waves_simd, a.max_waves, o.waves_unit, a.unit, o.groups,
                      o.groups == 1 ? "" : "s", o.limit == "waves" ? "as many as it holds" : "limited by its ", o.limit == "waves" ? "" : o.limit.c_str());
        t += b;
    }
    t += "\n";
    t += "  " + pad("Limit", 10) + pad("work-groups a " + std::string(a.unit), 20) + "uses\n";
    auto row = [&](const char* what, int n, const std::string& uses) {
        t += "  " + pad(what, 10) + pad(n < 0 ? std::string("no limit") : std::to_string(n), 20) + uses + "\n";
    };
    const int used = a.unified ? round_up(std::max(0, vgprs), 4) + std::max(0, agprs) : vgprs;
    row("VGPRs", o.by_vgpr, std::to_string(used) + (a.unified && agprs > 0 ? " with the AGPRs" : "") + ", given " + std::to_string(o.vgpr_alloc) + " of " + std::to_string(file) + " a lane (in steps of " + std::to_string(granule) + ")");
    if (a.sgprs) row("SGPRs", o.by_sgpr, std::to_string(sgprs) + ", given " + std::to_string(o.sgpr_alloc) + " of " + std::to_string(a.sgprs) + " (in steps of " + std::to_string(a.sgpr_granule) + ")");
    else row("SGPRs", -1, std::to_string(sgprs) + " (each wave has its own: they do not limit waves here)");
    row("LDS", o.by_lds, lds > 0 ? kb(lds) + ", given " + kb(o.lds_alloc) + " of " + std::to_string(a.lds_kb) + " KB" : std::string("none"));
    row("waves", o.by_waves, std::to_string(o.waves_per_group) + " a work-group, " + std::to_string(a.max_waves * a.simds) + " a " + a.unit + " at most");
    row("barriers", o.by_barriers, o.by_barriers < 0 ? std::string("none needed: a work-group is one wave") : std::string("one a work-group"));
    // What-if: the VGPRs that would allow each count of waves, and the LDS each count of work-groups.
    t += "\n  VGPRs a wave for each count of waves a SIMD\n";
    int last = -1;
    for (int w = a.max_waves; w >= 1; --w) {
        int most = std::min(a.max_vgprs, file / w / granule * granule);
        if (a.unified) most = std::min(most, 512);
        if (most < granule || most == last) continue;
        last = most;
        std::snprintf(b, sizeof b, "    \xE2\x89\xA4 %-4d %2d %s%s\n", most, w, w == 1 ? "wave" : "waves", used > 0 && used <= most && (w == a.max_waves || used > file / (w + 1) / granule * granule) ? "   \xE2\x86\x90 this kernel" : "");
        t += b;
    }
    t += "\n  LDS a work-group for each count of work-groups a " + std::string(a.unit) + "\n";
    for (int n = 1; n <= std::min(8, std::max(1, o.by_waves)); ++n) {
        const int most = std::min(a.lds_wg_kb * 1024, a.lds_kb * 1024 / n / a.lds_granule * a.lds_granule);
        std::snprintf(b, sizeof b, "    \xE2\x89\xA4 %-9s %d work-group%s (%d waves)%s\n", kb(most).c_str(), n, n == 1 ? "" : "s", n * o.waves_per_group, lds > 0 && o.by_lds == n ? "   \xE2\x86\x90 this kernel" : "");
        t += b;
    }
    return t;
}

bool read_occupancy_ask(std::string_view line, OccupancyAsk* out, std::string* why) {
    auto fail = [why](std::string w) {
        if (why) *why = std::move(w);
        return false;
    };
    OccupancyAsk q;
    std::string word;
    std::vector<std::string> words;
    for (const char c : line) {
        if (c == ' ' || c == ',' || c == '\t') {
            if (!word.empty()) words.push_back(std::move(word)), word.clear();
        } else {
            word += c;
        }
    }
    if (!word.empty()) words.push_back(std::move(word));
    // ("16 KB": a number, then its unit as a word of its own.)
    for (size_t i = 0; i + 1 < words.size(); ++i)
        if (const std::string u = str_lower(words[i + 1]); (u == "kb" || u == "k" || u == "b") && words[i].find('=') != std::string::npos) words[i] += words[i + 1], words.erase(words.begin() + static_cast<long>(i) + 1);
    auto value = [](std::string v) {
        int mul = 1;
        std::string l = str_lower(v);
        if (l.ends_with("kb")) mul = 1024, l.resize(l.size() - 2);
        else if (l.ends_with("k")) mul = 1024, l.pop_back();
        else if (l.ends_with("b")) l.pop_back();
        const int n = to_int(l, -1);
        return n < 0 ? -1 : n * mul;
    };
    for (const std::string& w : words) {
        const size_t eq = w.find('=');
        if (eq == std::string::npos) {
            if (str_lower(w).starts_with("gfx")) q.arch = str_lower(w);
            else return fail("\"" + w + "\": not an architecture (gfx90a) nor name=value");
            continue;
        }
        const std::string k = str_lower(w.substr(0, eq));
        const int v = value(w.substr(eq + 1));
        if (v < 0) return fail("\"" + w + "\": not a number");
        if (k == "vgpr" || k == "vgprs" || k == "v") q.vgprs = v;
        else if (k == "agpr" || k == "agprs" || k == "a") q.agprs = v;
        else if (k == "sgpr" || k == "sgprs" || k == "s") q.sgprs = v;
        else if (k == "lds" || k == "shared") q.lds = v;
        else if (k == "group" || k == "wg" || k == "block" || k == "workgroup") q.group = v;
        else if (k == "wave" || k == "wavefront") q.wave = v;
        else if (k == "arch") q.arch = str_lower(w.substr(eq + 1));
        else return fail("\"" + k + "\": vgpr, agpr, sgpr, lds, group or wave");
    }
    if (q.arch.empty()) return fail("No architecture named (gfx90a, gfx942, gfx1100, ...)");
    if (!gpu_arch(q.arch)) {
        // (The nearest by name: those that begin as it does, the longest beginning first.)
        std::string near;
        for (size_t n = q.arch.size(); near.empty() && n > 3; --n)
            for (const GpuArch& a : gpu_archs())
                if (std::string_view(a.name).starts_with(std::string_view(q.arch).substr(0, n))) near += (near.empty() ? "" : ", ") + std::string(a.name);
        return fail(q.arch + " is not one blit knows the limits of" + (near.empty() ? std::string() : ": " + near));
    }
    if (q.wave != 0 && q.wave != 32 && q.wave != 64) return fail("wave is 32 or 64");
    if (const GpuArch& a = *gpu_arch(q.arch); q.wave)
        if (const std::string no = no_such_wave(a, q.wave); !no.empty()) return fail(no);
    *out = q;
    return true;
}

std::string occupancy_ask_text(const OccupancyAsk& q) {
    std::string s = (q.arch.empty() ? std::string() : q.arch + " ") + "vgpr=" + std::to_string(q.vgprs);
    if (q.agprs) s += " agpr=" + std::to_string(q.agprs);
    s += " sgpr=" + std::to_string(q.sgprs) + " lds=" + std::to_string(q.lds) + " group=" + std::to_string(q.group);
    if (q.wave) s += " wave=" + std::to_string(q.wave);
    return s;
}

// ---------------------------------------------------------------- rocminfo, ROCm installs

std::vector<RocmAgent> read_rocminfo(std::string_view text) {
    std::vector<RocmAgent> out;
    RocmAgent cur;
    bool in = false, gpu = false, named = false, group_seg = false;
    auto flush = [&] {
        if (in && gpu && !cur.name.empty()) out.push_back(cur);
        cur = {}, in = false, gpu = false, named = false, group_seg = false;
    };
    // "Wavefront Size:          64(0x40)": the number before its hex.
    auto num = [](std::string_view v) { return to_int(v.substr(0, v.find('(')), 0); };
    each_line(text, [&](std::string_view raw) {
        const std::string_view l = trim(raw);
        if (l.starts_with("Agent ") && l.find_first_not_of("0123456789", 6) == std::string_view::npos) {
            flush();
            in = true;
            return;
        }
        if (!in) return;
        const size_t colon = l.find(':');
        if (colon == std::string_view::npos) return;
        const std::string_view k = trim(l.substr(0, colon)), v = trim(l.substr(colon + 1));
        if (k == "Name" && !named) cur.name = std::string(v), named = true;
        else if (k == "Marketing Name") cur.marketing = std::string(v);
        else if (k == "Uuid") cur.uuid = std::string(v);
        else if (k == "Device Type") gpu = v == "GPU";
        else if (k == "Compute Unit") cur.cus = num(v);
        else if (k == "SIMDs per CU") cur.simds = num(v);
        else if (k == "Max Clock Freq. (MHz)") cur.mhz = num(v);
        else if (k == "Wavefront Size") cur.wave = num(v);
        else if (k == "Max Waves Per CU") cur.max_waves_cu = num(v);
        else if (k == "Workgroup Max Size") cur.group_max = num(v);
        else if (k == "Segment") group_seg = v.starts_with("GROUP");
        else if (k == "Size" && group_seg && !cur.lds_kb) cur.lds_kb = num(v), group_seg = false;
    });
    flush();
    return out;
}

std::vector<std::string> read_machine_archs(std::string_view text) {
    std::vector<std::string> out;
    auto add = [&](const std::string& a) {
        if (std::ranges::find(out, a) == out.end()) out.push_back(a);
    };
    const size_t split = text.find("--- amdgpu-arch");
    for (const RocmAgent& a : read_rocminfo(text.substr(0, split))) add(a.name);
    if (out.empty() && split != std::string_view::npos)
        for (const std::string_view l : str_split(text.substr(split), '\n'))
            if (l.starts_with("gfx")) add(std::string(l));
    return out;
}

std::string main_arch(const std::vector<std::string>& archs) {
    for (const std::string& a : archs)
        if (!integrated_gpu(a)) return a;
    return archs.empty() ? std::string() : archs.front();
}

std::string rocm_installs_script(const std::string& opt) {
    const std::string o = opt.empty() ? std::string("/opt") : opt;
    return "for d in ${ROCM_PATH:+\"$ROCM_PATH\"} " + o + "/rocm " + o + "/rocm-* " + o + "/rocm/core-*; do "
           "[ -d \"$d/bin\" ] || continue; "
           "r=$(cd \"$d/bin\" 2>/dev/null && pwd -P); r=${r%/bin}; "  // (ROCm 10's /opt/rocm is a folder of links into its core-10.1, where its version is)
           "v=$(head -n 1 \"$d/.info/version\" 2>/dev/null || head -n 1 \"$r/.info/version\" 2>/dev/null); "
           "printf 'blit-rocm\\t%s\\t%s\\t%s\\n' \"$d\" \"$v\" \"$r\"; done; true";
}

std::vector<RocmInstall> read_rocm_installs(std::string_view out) {
    std::vector<RocmInstall> list;
    each_line(out, [&](std::string_view l) {
        if (!l.starts_with("blit-rocm\t")) return;
        l.remove_prefix(10);
        RocmInstall r;
        const size_t a = l.find('\t'), b = a == std::string_view::npos ? a : l.find('\t', a + 1);
        r.path = std::string(l.substr(0, a));
        if (a != std::string_view::npos) r.version = std::string(trim(l.substr(a + 1, b == std::string_view::npos ? std::string_view::npos : b - a - 1)));
        if (b != std::string_view::npos) r.real = std::string(trim(l.substr(b + 1)));
        while (r.path.size() > 1 && r.path.back() == '/') r.path.pop_back();
        if (r.path.empty()) return;
        if (r.version.empty()) {
            const std::string leaf = base_name(r.real.empty() ? r.path : r.real);
            if (leaf.starts_with("rocm-")) r.version = leaf.substr(5);
            else if (leaf.starts_with("core-")) r.version = leaf.substr(5);
        }
        if (std::none_of(list.begin(), list.end(), [&](const RocmInstall& x) { return x.path == r.path; })) list.push_back(std::move(r));
    });
    return list;
}

const RocmInstall* rocm_in_use(const std::vector<RocmInstall>& list, std::string_view rocm_path) {
    while (rocm_path.size() > 1 && rocm_path.ends_with('/')) rocm_path.remove_suffix(1);
    const RocmInstall* best = nullptr;
    for (const RocmInstall& r : list) {
        if (!rocm_path.empty() && r.path == rocm_path) return &r;
        if (rocm_path.empty() && base_name(r.path) == "rocm") return &r;
        if (!best || sdk::newer_version(r.version, best->version)) best = &r;
    }
    return rocm_path.empty() ? best : nullptr;
}

std::vector<std::string> gpu_project_vars(const std::string& rocm, const std::string& archs, const std::string& gpus) {
    std::vector<std::string> v;
    if (!rocm.empty()) {
        v = {"ROCM_PATH=" + rocm, "HIP_PATH=" + rocm, "HIPCXX=" + rocm + "/llvm/bin/clang++", "CMAKE_PREFIX_PATH^=" + rocm, "PATH^=" + rocm + "/bin:" + rocm + "/llvm/bin"};
    }
    if (!archs.empty()) {
        std::string flags, commas;
        for (size_t at = 0; at <= archs.size();) {
            size_t semi = archs.find(';', at);
            if (semi == std::string::npos) semi = archs.size();
            const std::string a(trim(std::string_view(archs).substr(at, semi - at)));
            at = semi + 1;
            if (a.empty()) continue;
            flags += (flags.empty() ? "" : " ") + std::string("--offload-arch=") + a;
            commas += (commas.empty() ? "" : ";") + a;
        }
        v.push_back("HIPARCHS=" + commas);
        v.push_back("HIPCC_COMPILE_FLAGS_APPEND=" + flags);
        v.push_back("PYTORCH_ROCM_ARCH=" + commas);
    }
    if (!gpus.empty())
        for (std::string& g : gpu_visible_vars(gpus)) v.push_back(std::move(g));
    return v;
}

bool read_gpu_choice(std::string_view typed, GpuChoice* out, std::string* why) {
    std::string s(typed);
    std::erase(s, ' ');
    GpuChoice c;
    c.ids = s;
    if (const size_t colon = s.find(':'); colon != std::string::npos) c.maker = s.substr(0, colon), c.ids = s.substr(colon + 1);
    if ((c.maker != "amd" && c.maker != "nvidia") || !std::ranges::all_of(c.ids, [](char ch) { return (ch >= '0' && ch <= '9') || ch == ','; }))
        return *why = "\"" + s + "\": the GPUs' numbers, with commas between (nvidia: before NVIDIA's)", false;
    *out = std::move(c);
    return true;
}

std::string gpu_choice_text(const std::string& maker, const std::string& ids) { return ids.empty() || maker == "amd" ? ids : maker + ":" + ids; }

std::vector<std::string> gpu_visible_vars(const std::string& chosen) {
    GpuChoice c;
    std::string why;
    if (!read_gpu_choice(chosen, &c, &why) || c.ids.empty()) return {};
    const std::string& ids = c.ids;
    if (c.maker == "nvidia") return {"CUDA_DEVICE_ORDER=PCI_BUS_ID", "CUDA_VISIBLE_DEVICES=" + ids};
    int n = 0;
    for (size_t at = 0; at <= ids.size();) {
        size_t comma = ids.find(',', at);
        if (comma == std::string::npos) comma = ids.size();
        if (!trim(std::string_view(ids).substr(at, comma - at)).empty()) ++n;
        at = comma + 1;
    }
    std::string seen;
    for (int i = 0; i < n; ++i) seen += (i ? "," : "") + std::to_string(i);
    return {"ROCR_VISIBLE_DEVICES=" + ids, "HIP_VISIBLE_DEVICES=" + seen, "CUDA_VISIBLE_DEVICES=" + seen};
}

// ---------------------------------------------------------------- building for an architecture

std::vector<std::string> db_offload_archs(std::string_view db) {
    json::Doc doc;
    std::vector<std::string> out;
    if (!doc.parse(std::string(db)) || !doc.root().is_array()) return out;
    for (const json::Value c : doc.root()) {
        for (const std::string& a : hip_archs(db_entry_words(c)))
            if (std::find(out.begin(), out.end(), a) == out.end()) out.push_back(a);
        if (out.size() > 32) break;
    }
    return out;
}

std::string hip_db_with_pass(std::string_view db, const std::string& pass, const std::string& arch) {
    json::Doc doc;
    if (!doc.parse(std::string(db)) || !doc.root().is_array()) return {};
    json::Writer w;
    w.begin_array();
    for (const json::Value c : doc.root()) {
        std::vector<std::string> argv = db_entry_words(c);
        const bool hip = !argv.empty() && (pass == "host" || pass == "device") && hip_command(argv, c["file"].str());
        if (hip) hip_one_pass(&argv, pass == "device", arch);
        w.begin_object();
        for (const json::Value m : c) {
            if (hip && (m.key() == "command" || m.key() == "arguments")) continue;
            w.key(m.key());
            std::string raw;
            json::dump(raw, m);
            w.raw(raw);
        }
        if (hip) {
            w.key("arguments");
            w.begin_array();
            for (const std::string& a : argv) w.value(a);
            w.end_array();
        }
        w.end_object();
    }
    w.end_array();
    return w.out + "\n";
}

// ---------------------------------------------------------------- a value in each lane

std::string gdb_value(std::string_view printed) {
    printed = trim(printed);
    while (!printed.empty() && (printed.back() == '\n' || printed.back() == '\r')) printed.remove_suffix(1);
    if (printed.starts_with('$')) {
        size_t i = 1;
        while (i < printed.size() && std::isdigit(static_cast<unsigned char>(printed[i]))) ++i;
        if (printed.substr(i).starts_with(" = ")) printed.remove_prefix(i + 3);
    }
    std::string out(printed);
    std::replace(out.begin(), out.end(), '\n', ' ');
    return out;
}

std::vector<std::string> lane_exprs(std::string_view typed) {
    std::vector<std::string> out;
    int depth = 0;
    std::string cur;
    for (const char c : typed) {
        if (c == '(' || c == '[' || c == '{') ++depth;
        if (c == ')' || c == ']' || c == '}') --depth;
        if (c == ';' && depth <= 0) {
            if (!trim(cur).empty()) out.emplace_back(trim(cur));
            cur.clear();
            continue;
        }
        cur += c;
    }
    if (!trim(cur).empty()) out.emplace_back(trim(cur));
    return out;
}

std::vector<std::string> lane_grid(const std::vector<std::string>& exprs, const std::vector<LaneRow>& rows, std::vector<std::vector<std::pair<u32, u32>>>* odd, std::string_view item) {
    // Each column's width, and the value most active lanes have.
    const size_t n = exprs.size();
    std::vector<size_t> w(n);
    std::vector<std::string> most(n);
    size_t posw = 11;
    for (const LaneRow& r : rows) posw = std::max(posw, r.pos.size() + 2);
    for (size_t e = 0; e < n; ++e) {
        w[e] = std::min<size_t>(40, std::max<size_t>(exprs[e].size(), 4) + 2);
        std::map<std::string, size_t> count;
        for (const LaneRow& r : rows)
            if (r.active && e < r.values.size()) {
                ++count[r.values[e]];
                w[e] = std::min<size_t>(40, std::max(w[e], r.values[e].size() + 2));
            }
        size_t best = 0;
        for (const auto& [v, c] : count)
            if (c > best) most[e] = v, best = c;
        if (count.size() < 2) most[e] = "\x01";  // (all alike: none odd)
    }
    auto cell = [](std::string v, size_t width) {
        if (v.size() > width - 1) v = v.substr(0, width - 2) + "~";
        v.append(width - v.size(), ' ');
        return v;
    };
    std::vector<std::string> lines;
    std::string head = "lane  " + cell(std::string(item), posw);
    for (size_t e = 0; e < n; ++e) head += cell(exprs[e], w[e]);
    while (!head.empty() && head.back() == ' ') head.pop_back();
    lines.push_back(head);
    if (odd) odd->assign(1, {});
    char b[16];
    for (const LaneRow& r : rows) {
        std::snprintf(b, sizeof b, "%-4d  ", r.lane);
        std::string l = b + cell(r.pos.empty() ? std::string("-") : r.pos, posw);
        std::vector<std::pair<u32, u32>> marks;
        for (size_t e = 0; e < n; ++e) {
            const std::string v = !r.active ? std::string("-") : e < r.values.size() ? r.values[e] : std::string("?");
            if (r.active && e < r.values.size() && most[e] != "\x01" && v != most[e]) marks.emplace_back(static_cast<u32>(l.size()), static_cast<u32>(l.size() + std::min(v.size(), w[e] - 1)));
            l += cell(v, w[e]);
        }
        while (!l.empty() && l.back() == ' ') l.pop_back();
        lines.push_back(std::move(l));
        if (odd) odd->push_back(std::move(marks));
    }
    return lines;
}

// ---------------------------------------------------------------- porting lint

namespace {

// The arguments of a call whose '(' is at `open` (on the same line), split at its top-level commas.
std::vector<std::string> call_args(std::string_view l, size_t open, size_t* close) {
    std::vector<std::string> args;
    std::string cur;
    int depth = 0;
    for (size_t i = open + 1; i < l.size(); ++i) {
        const char c = l[i];
        if (c == '(' || c == '[' || c == '{') ++depth;
        if ((c == ')' || c == ']' || c == '}') && depth-- == 0) {
            args.emplace_back(trim(cur));
            if (close) *close = i;
            return args;
        }
        if (c == ',' && depth == 0) {
            args.emplace_back(trim(cur));
            cur.clear();
            continue;
        }
        cur += c;
    }
    if (close) *close = std::string_view::npos;
    return {};
}

bool is_word_at(std::string_view l, size_t at, size_t len) {
    return (at == 0 || !word_char(l[at - 1])) && (at + len >= l.size() || !word_char(l[at + len]));
}

}  // namespace

std::vector<PortHit> cuda_port_lint(std::string_view text) {
    std::vector<PortHit> out;
    u32 n = 0;
    bool in_comment = false;
    each_line(text, [&](std::string_view raw) {
        ++n;
        // (Comments left out: a line's // and the /* */ it is in.)
        std::string l(raw);
        for (size_t i = 0; i < l.size();) {
            if (in_comment) {
                const size_t e = l.find("*/", i);
                const size_t to = e == std::string::npos ? l.size() : e + 2;
                for (size_t k = i; k < to; ++k) l[k] = ' ';
                if (e == std::string::npos) break;
                in_comment = false;
                i = to;
                continue;
            }
            const size_t s = l.find("/*", i), d = l.find("//", i);
            if (d != std::string::npos && (s == std::string::npos || d < s)) {
                l.resize(d);
                break;
            }
            if (s == std::string::npos) break;
            in_comment = true;
            i = s;
        }
        const std::string low = str_lower(l);
        size_t hits_before = out.size();
        auto hit = [&](size_t col, const char* code, std::string msg) {
            for (size_t k = hits_before; k < out.size(); ++k)
                if (out[k].code == code) return;  // (one of each kind a line)
            out.push_back({n, static_cast<u32>(col + 1), code, std::move(msg)});
        };
        // __shfl*'s width of 32.
        for (size_t at = l.find("__shfl"); at != std::string::npos; at = l.find("__shfl", at + 6)) {
            size_t e = at;
            while (e < l.size() && word_char(l[e])) ++e;
            const std::string name = l.substr(at, e - at);
            const size_t open = l.find_first_not_of(" \t", e);
            if (open == std::string::npos || l[open] != '(') continue;
            const std::vector<std::string> args = call_args(l, open, nullptr);
            const size_t width_at = name.ends_with("_sync") ? 3 : 2;
            if (args.size() > width_at && (args[width_at] == "32" || args[width_at] == "32u" || args[width_at] == "32U"))
                hit(at, "warp-32", name + " with a width of 32: on CDNA a wavefront is 64 lanes, so it shuffles within each half of it; warpSize is the GPU's own");
        }
        // A 32-lane mask.
        for (size_t at = low.find("0xffffffff"); at != std::string::npos; at = low.find("0xffffffff", at + 10)) {
            const size_t e = at + 10;
            if (e < low.size() && std::isxdigit(static_cast<unsigned char>(low[e]))) {
                at = e;
                continue;
            }
            if (low.find("_sync") != std::string::npos || low.find("ballot") != std::string::npos || low.find("activemask") != std::string::npos || low.find("mask") != std::string::npos)
                hit(at, "lane-mask", "a mask of 32 lanes (0xffffffff): a wave64 has 64, so lanes 32 to 63 are left out; HIP's masks are 64 bits (__activemask(), or ~0ull)");
        }
        // The lane's number, or the warp's, worked out for 32.
        if (low.find("threadidx") != std::string::npos || low.find("lane") != std::string::npos || low.find("tid") != std::string::npos) {
            for (const char* op : {"% 32", "%32", "& 31", "&31", "& 0x1f", "&0x1f", "/ 32", "/32", ">> 5", ">>5"}) {
                const size_t at = low.find(op);
                if (at == std::string::npos) continue;
                const size_t e = at + std::strlen(op);
                if (e < low.size() && (std::isalnum(static_cast<unsigned char>(low[e])) || low[e] == '.')) continue;
                if (op[0] == '&' && at > 0 && low[at - 1] == '&') continue;  // (&&)
                hit(at, "lane-math", std::string("\"") + op + "\" on a thread's index: the lane (or warp) for a warp of 32; on a wave64 GPU, % warpSize and / warpSize (or __lane_id())");
                break;
            }
        }
        // A warp size of 32 named.
        for (size_t at = l.find("32"); at != std::string::npos; at = l.find("32", at + 2)) {
            if (!is_word_at(l, at, 2)) continue;
            size_t b = at;
            while (b > 0 && (l[b - 1] == ' ' || l[b - 1] == '\t' || l[b - 1] == '=' || l[b - 1] == '(' || l[b - 1] == '{')) --b;
            size_t a = b;
            while (a > 0 && word_char(l[a - 1])) --a;
            const std::string name = l.substr(a, b - a);
            const std::string lname = str_lower(name);
            const bool compared = l.find("==", a) != std::string::npos || l.find("!=", a) != std::string::npos;
            if (lname.find("warp") == std::string::npos || (lname == "warpsize" && !compared)) continue;
            hit(a, "warp-32", (name == "warpSize" ? std::string("warpSize compared with 32") : name + " is 32") + ": a warp of 32 assumed; AMD's CDNA GPUs have 64 lanes a wavefront (warpSize says)");
        }
        // __activemask() and __ballot kept in 32 bits; their bits counted as 32.
        for (const char* f : {"__activemask", "__ballot"}) {
            const size_t at = l.find(f);
            if (at == std::string::npos) continue;
            std::string before = low.substr(0, at);
            // (Kept as it is: "unsigned int m = __activemask()", not passed on to a call.)
            const size_t eq = before.rfind('=');
            if (eq == std::string::npos || !trim(std::string_view(before).substr(eq + 1)).empty()) continue;
            before.resize(eq);
            const bool narrow = (before.find("unsigned int ") != std::string::npos || before.find("uint32_t ") != std::string::npos || before.find("int ") != std::string::npos ||
                                 (before.find("unsigned ") != std::string::npos && before.find("unsigned long") == std::string::npos)) &&
                                before.find("long") == std::string::npos && before.find("uint64_t") == std::string::npos && before.find("auto") == std::string::npos;
            if (narrow) hit(at, "mask-32bit", std::string(f) + "() is 64 bits on HIP (a wave64's lanes): kept in 32 bits, lanes 32 to 63 are lost; keep it in an unsigned long long (or uint64_t, or auto)");
        }
        for (const char* f : {"__popc(", "__ffs("}) {
            const size_t at = l.find(f);
            if (at == std::string::npos) continue;
            const std::string rest = low.substr(at);
            if (rest.find("ballot") != std::string::npos || rest.find("activemask") != std::string::npos || rest.find("mask") != std::string::npos)
                hit(at, "popc-32", std::string(f).substr(0, std::strlen(f) - 1) + " of a lane mask counts 32 bits of it: " + (f[2] == 'p' ? "__popcll" : "__ffsll") + " takes all 64");
        }
        // Compute capability read from the device's properties.
        if (low.find("prop") != std::string::npos)
            for (const char* f : {".major", ".minor"}) {
                const size_t at = l.find(f);
                if (at != std::string::npos && is_word_at(l, at + 1, std::strlen(f) - 1))
                    hit(at, "compute-capability", std::string("the device's ") + (f + 1) + " version: on AMD's GPUs major.minor is the GPU's own (9.0 for gfx90a, 11.0 for gfx1100), not a CUDA compute capability; gcnArchName names the architecture");
            }
        // __CUDA_ARCH__ compared: not defined for AMD's GPUs.
        if (const size_t at = l.find("__CUDA_ARCH__"); at != std::string::npos) {
            const std::string rest = l.substr(at + 13);
            const std::string_view r = trim(rest);
            if (r.starts_with(">") || r.starts_with("<") || r.starts_with("==") || r.starts_with("!="))
                hit(at, "cuda-arch", "__CUDA_ARCH__ is not defined when HIP compiles for AMD's GPUs (hipify keeps it): the code it chooses is left out; __HIP_DEVICE_COMPILE__ says device code, __gfx90a__ and its kin the GPU");
        }
    });
    return out;
}

// ---------------------------------------------------------------- sweeps

namespace {

bool name_ok(std::string_view s) {
    if (s.empty() || std::isdigit(static_cast<unsigned char>(s[0]))) return false;
    return std::all_of(s.begin(), s.end(), [](char c) { return word_char(c); });
}

constexpr size_t kSweepMost = 10000;  // points of a sweep

// "64..1024*2", "1..8", "1..9+2": the values; false if it is not a range.
// (One of more than a sweep's points is left at one too many, for read_sweep to refuse.)
bool range(std::string_view v, std::vector<std::string>* out) {
    const size_t dots = v.find("..");
    if (dots == std::string_view::npos) return false;
    const std::string_view a = v.substr(0, dots);
    std::string_view b = v.substr(dots + 2);
    char op = '+';
    long step = 1;
    if (const size_t s = b.find_first_of("*+"); s != std::string_view::npos) {
        op = b[s];
        step = to_int(b.substr(s + 1), 0);
        b = b.substr(0, s);
    }
    const long lo = to_int(a, -1), hi = to_int(b, -1);
    if (lo < 0 || hi < lo || step <= 0 || (op == '*' && (step < 2 || lo == 0))) return false;
    for (long x = lo; x <= hi && out->size() <= kSweepMost; x = op == '*' ? x * step : x + step) out->push_back(std::to_string(x));
    return true;
}

}  // namespace

bool read_sweep(std::string_view line, Sweep* out, std::string* why) {
    Sweep s;
    size_t colon = line.find(" : ");
    if (colon == std::string_view::npos) return *why = "No command: the parameters, then \" : \", then the command (BLOCK=64,128 N=1000,10000 : ./bench -n {N})", false;
    const std::vector<std::string> words = command_words(line.substr(0, colon));
    s.command = std::string(trim(line.substr(colon + 3)));
    if (s.command.empty()) return *why = "No command after \" : \"", false;
    for (const std::string& w : words) {
        const size_t eq = w.find('=');
        if (eq == std::string::npos || !name_ok(std::string_view(w).substr(0, eq))) return *why = "\"" + w + "\": a parameter is NAME=value,value,... (or NAME=1..8, 64..1024*2)", false;
        std::vector<std::string> values;
        const std::string_view list = std::string_view(w).substr(eq + 1);
        for (size_t at = 0; at <= list.size();) {
            size_t c = list.find(',', at);
            if (c == std::string_view::npos) c = list.size();
            const std::string_view v = trim(list.substr(at, c - at));
            at = c + 1;
            if (v.empty()) continue;
            if (!range(v, &values)) values.emplace_back(v);
        }
        if (values.empty()) return *why = w.substr(0, eq) + " has no values", false;
        if (values.size() > kSweepMost) return *why = w.substr(0, eq) + " has more than 10,000 values: a sweep has at most 10,000 points", false;
        s.params.emplace_back(w.substr(0, eq), std::move(values));
    }
    if (s.params.empty()) return *why = "No parameters before \" : \"", false;
    size_t points = 1;
    for (const auto& p : s.params)
        if ((points *= p.second.size()) > kSweepMost) return *why = "More than 10,000 points: a sweep has at most that many", false;
    *out = std::move(s);
    return true;
}

std::vector<std::vector<std::string>> sweep_points(const Sweep& s) {
    std::vector<std::vector<std::string>> out{{}};
    for (const auto& [name, values] : s.params) {
        std::vector<std::vector<std::string>> next;
        for (const std::vector<std::string>& p : out)
            for (const std::string& v : values) {
                next.push_back(p);
                next.back().push_back(v);
            }
        out = std::move(next);
    }
    return out;
}

std::string sweep_command(const Sweep& s, const std::vector<std::string>& point) {
    std::string c = s.command;
    for (size_t i = 0; i < s.params.size() && i < point.size(); ++i) {
        const std::string key = "{" + s.params[i].first + "}";
        // (On from after the value put in: it may have the parameter's own {NAME} in it.)
        for (size_t at = 0; (at = c.find(key, at)) != std::string::npos; at += point[i].size()) c.replace(at, key.size(), point[i]);
    }
    return c;
}

// ---------------------------------------------------------------- a sweep's kernels traced

namespace {

// A tool's CSV, a record at a time, each field found by its column's name (a
// unit after it left out: "Duration (ns)"). A header is a line that has
// `named` among its fields; what comes before one is the tool's own words.
template <typename Fn>
void each_record(std::string_view csv, std::string_view named, Fn&& fn) {
    std::map<std::string, size_t> col;
    each_line(csv, [&](std::string_view line) {
        if (line.empty() || line == "\r") return;
        const std::vector<std::string> f = csv_fields(line);
        if (std::ranges::find(f, named) != f.end()) {
            col.clear();
            for (size_t i = 0; i < f.size(); ++i) col[f[i].substr(0, f[i].find(" ("))] = i;
            return;
        }
        if (col.empty()) return;
        fn([&](const char* name) -> std::string {
            const auto it = col.find(name);
            return it != col.end() && it->second < f.size() ? f[it->second] : std::string();
        });
    });
}

int count_of(const std::string& s) { return s.empty() ? -1 : std::atoi(s.c_str()); }
u64 ns_of(const std::string& s) { return std::strtoull(s.c_str(), nullptr, 10); }
// (x by y by z, -1 where x is not known)
int volume_of(int x, int y, int z) { return x > 0 ? x * std::max(1, y) * std::max(1, z) : -1; }

// A dispatch counted to its kernel: `of` says what the kernel's counts are, once.
template <typename Fn>
void add_dispatch(std::map<std::string, std::pair<u64, SweepKernel>>* by, const std::string& name, u64 ns, Fn&& of) {
    auto& [total, k] = (*by)[name];
    if (!k.dispatches++) k.name = name, of(k);
    total += ns;
}

using SweepKernels = std::map<std::string, std::pair<u64, SweepKernel>>;  // by name: its time in ns, and the rest

void rocprof_kernels(std::string_view csv, SweepKernels* by) {
    // (Its table of the machine's agents comes first: which GPU "Agent 1" is.)
    std::map<std::string, std::string> gpus;
    each_record(csv, "Logical_Node_Id", [&](const auto& get) {
        if (get("Agent_Type") == "GPU") gpus["Agent " + get("Logical_Node_Id")] = get("Name");
    });
    each_record(csv, "Kind", [&](const auto& get) {
        const std::string name = get("Kernel_Name");
        if (name.empty()) return;
        const u64 t0 = ns_of(get("Start_Timestamp")), t1 = ns_of(get("End_Timestamp"));
        add_dispatch(by, name, t1 > t0 ? t1 - t0 : 0, [&](SweepKernel& k) {
            if (const auto on = gpus.find(get("Agent_Id")); on != gpus.end()) k.gpu = on->second;
            k.vgprs = count_of(get("VGPR_Count")), k.agprs = count_of(get("Accum_VGPR_Count")), k.sgprs = count_of(get("SGPR_Count"));
            k.lds = count_of(get("LDS_Block_Size")), k.scratch = count_of(get("Scratch_Size"));
            k.group = volume_of(count_of(get("Workgroup_Size_X")), count_of(get("Workgroup_Size_Y")), count_of(get("Workgroup_Size_Z")));
        });
    });
}

// (nsys's cuda_gpu_trace has the copies too: a kernel is what has a grid.)
void nsys_kernels(std::string_view csv, SweepKernels* by) {
    each_record(csv, "CorrId", [&](const auto& get) {
        const std::string name = get("Name");
        if (name.empty() || count_of(get("GrdX")) <= 0) return;
        add_dispatch(by, name, ns_of(get("Duration")), [&](SweepKernel& k) {
            k.registers = count_of(get("Reg/Trd"));
            const int fixed = count_of(get("StcSMem")), asked = count_of(get("DymSMem"));
            if (fixed >= 0 || asked >= 0) k.shared = std::max(0, fixed) + std::max(0, asked);
            k.group = volume_of(count_of(get("BlkX")), count_of(get("BlkY")), count_of(get("BlkZ")));
        });
    });
}

constexpr SweepColumn kAmdColumns[] = {
    {"vgprs", "VGPR", 6, &SweepKernel::vgprs},      {"agprs", nullptr, 0, &SweepKernel::agprs},
    {"sgprs", "SGPR", 6, &SweepKernel::sgprs},      {"lds", "LDS", 7, &SweepKernel::lds},
    {"scratch", nullptr, 0, &SweepKernel::scratch}, {"workgroup", "group", 7, &SweepKernel::group},
    {"occupancy", "occupancy", 26, nullptr},
};
constexpr SweepColumn kNvidiaColumns[] = {
    {"registers", "registers", 11, &SweepKernel::registers},
    {"shared", "shared", 9, &SweepKernel::shared},
    {"block", "block", 7, &SweepKernel::group},
};

// A maker's tool: the sh lines that set $blit_have where it is there, and
// those that run "$blit_run" under it in the folder $blit_t, print its table
// after the mark and leave the run's exit status in blit_s.
struct SweepTracer {
    const char* maker;
    const char* tool;
    const char* find;
    const char* run;
    void (*read)(std::string_view csv, SweepKernels* by);
    std::span<const SweepColumn> columns;
};
const SweepTracer kTracers[] = {
    {"amd", "rocprofv3", "PATH=\"$PATH:${ROCM_PATH:-/opt/rocm}/bin\"; command -v rocprofv3 >/dev/null 2>&1 && blit_have=1\n",
     "rocprofv3 --kernel-trace --output-format csv -d \"$blit_t\" -o k -- sh -c \"$blit_run\"; blit_s=$?\n"
     "printf '@@blit-sweep-kernels@@ amd\\n'; find \"$blit_t\" -name '*agent_info.csv' -exec cat {} +; find \"$blit_t\" -name '*kernel_trace.csv' -exec cat {} +\n",
     rocprof_kernels, kAmdColumns},
    // (What nsys says on its way is not the program's: the program's output
    // goes by files, and its exit status too, which nsys may put its own for.)
    {"nvidia", "nsys", "[ -n \"$nsys\" ] && blit_have=1\n",
     "\"$nsys\" profile --trace=cuda --sample=none --cpuctxsw=none --force-overwrite=true -o \"$blit_t/k\" "
     "sh -c 'sh -c \"$1\" >\"$2/out\" 2>\"$2/err\"; echo $? >\"$2/status\"' sh \"$blit_run\" \"$blit_t\" >\"$blit_t/log\" 2>&1; blit_s=$?\n"
     "if [ -s \"$blit_t/status\" ]; then read -r blit_s <\"$blit_t/status\"; cat \"$blit_t/out\"; cat \"$blit_t/err\" >&2; else cat \"$blit_t/log\" >&2; fi\n"
     "printf '@@blit-sweep-kernels@@ nvidia\\n'\n"
     "for blit_k in \"$blit_t\"/k.nsys-rep \"$blit_t\"/k.qdrep; do [ -s \"$blit_k\" ] && \"$nsys\" stats --report cuda_gpu_trace --format csv --output - \"$blit_k\" 2>/dev/null; done\n",
     nsys_kernels, kNvidiaColumns},
};

const SweepTracer& tracer_of(std::string_view maker) {
    for (const SweepTracer& t : kTracers)
        if (maker == t.maker) return t;
    return kTracers[0];
}

}  // namespace

std::span<const SweepColumn> sweep_columns(std::string_view maker) { return tracer_of(maker).columns; }

std::string sweep_maker(const std::vector<SweepRow>& rows) {
    for (const SweepRow& r : rows)
        if (!r.kernel.maker.empty()) return r.kernel.maker;
    return kTracers[0].maker;
}

std::string sweep_kernels_command(const std::string& command, const std::string& maker) {
    std::vector<const SweepTracer*> order;
    for (const SweepTracer& t : kTracers) order.insert(maker == t.maker ? order.begin() : order.end(), &t);
    std::string s = "blit_run=" + sh_quote(command) + "\nblit_t=$(mktemp -d) || exit 1\ntrap 'rm -rf \"$blit_t\"' EXIT\nblit_have=\n" + kFindNsys;
    std::string tools;
    for (const SweepTracer* t : order) {
        s += std::string("if [ -z \"$blit_have\" ]; then\n") + t->find + "if [ -n \"$blit_have\" ]; then\n" + t->run + "fi\nfi\n";
        tools += (tools.empty() ? "" : " nor ") + std::string(t->tool);
    }
    return s + "[ -n \"$blit_have\" ] || { echo 'Neither " + tools + " is there to trace the kernels' >&2; exit 127; }\nexit $blit_s";
}

std::string sweep_kernels_read(std::string_view output, const GpuArch* arch, SweepKernel* out) {
    const size_t mark = output.find(kSweepKernelsMark);
    if (mark == std::string_view::npos) return std::string(output);
    const std::string said(output.substr(0, mark));
    std::string_view csv = output.substr(mark + std::strlen(kSweepKernelsMark));
    const size_t nl = std::min(csv.find('\n'), csv.size());
    const SweepTracer& t = tracer_of(trim(csv.substr(0, nl)));
    SweepKernels by;
    t.read(csv.substr(nl), &by);
    const auto best = std::ranges::max_element(by, [](const auto& a, const auto& b) { return a.second.first < b.second.first; });
    if (best == by.end()) return said;
    SweepKernel k = std::move(best->second.second);
    k.maker = t.maker;
    k.gpu_ms = static_cast<double>(best->second.first) / 1e6;
    if (!k.gpu.empty()) arch = gpu_arch(k.gpu);  // (the one it ran on, whatever the project is set to)
    if (arch && k.vgprs >= 0 && k.group > 0) {
        const Occupancy o = occupancy(*arch, k.vgprs, std::max(0, k.agprs), std::max(0, k.sgprs), std::max(0, k.lds), k.group, 0);
        char b[64];
        if (!o.fits) k.occupancy = "does not fit";
        else std::snprintf(b, sizeof b, "%.0f waves/SIMD (%s)", o.waves_simd, o.limit == "waves" ? "full" : o.limit.c_str()), k.occupancy = b;
    }
    *out = std::move(k);
    return said;
}

std::string sweep_metric(std::string_view output, std::string_view pattern) {
    if (pattern.empty()) return {};
    std::string p(pattern);
    std::string why;
    const int caps = lua_pattern_check(p, &why);
    if (caps < 0) return {};
    if (caps == 0) {
        // (The whole match: the pattern made a capture, inside its anchors.)
        const bool head = p.starts_with('^');
        // ("%$" is a dollar, "%%$" a percent at the end: the '$' is escaped by an odd run of them.)
        size_t percents = 0;
        while (percents + 1 < p.size() && p[p.size() - 2 - percents] == '%') ++percents;
        const bool tail = p.size() > 1 && p.ends_with('$') && percents % 2 == 0;
        p = std::string(head ? "^" : "") + "(" + p.substr(head ? 1 : 0, p.size() - (head ? 1 : 0) - (tail ? 1 : 0)) + ")" + (tail ? "$" : "");
    }
    std::vector<std::string_view> lines;
    each_line(output, [&](std::string_view l) { lines.push_back(l); });
    std::string_view got[kMaxLuaCaptures];
    for (size_t i = lines.size(); i-- > 0;)
        if (lua_find(lines[i], p, got) > 0) return std::string(trim(got[0]));
    return {};
}

std::string sweep_csv(const Sweep& s, const std::vector<SweepRow>& rows, bool metric, bool kernels) {
    std::string out;
    for (const auto& p : s.params) out += csv_field(p.first) + ",";
    out += "seconds";
    if (metric) out += ",metric";
    const std::span<const SweepColumn> cols = sweep_columns(sweep_maker(rows));
    if (kernels) {
        out += ",kernel,dispatches,gpu_ms";
        for (const SweepColumn& c : cols) out += std::string(",") + c.csv;
    }
    out += ",status\n";
    char b[32];
    for (const SweepRow& r : rows) {
        for (const std::string& v : r.point) out += csv_field(v) + ",";
        std::snprintf(b, sizeof b, "%.4f", r.seconds);
        out += b;
        if (metric) out += "," + csv_field(r.metric);
        if (kernels) {
            const SweepKernel& k = r.kernel;
            std::snprintf(b, sizeof b, "%.4f", k.gpu_ms);
            out += "," + csv_field(k.name) + "," + (k.name.empty() ? std::string() : std::to_string(k.dispatches)) + "," + (k.name.empty() ? std::string() : std::string(b));
            for (const SweepColumn& c : cols) out += "," + (c.count ? k.*c.count < 0 ? std::string() : std::to_string(k.*c.count) : csv_field(k.occupancy));
        }
        out += "," + std::to_string(r.status) + "\n";
    }
    return out;
}

}  // namespace blit
