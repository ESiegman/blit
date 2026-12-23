// Arm's Micro Trace Buffer (CoreSight MTB-M0+, MTB-M23, MTB-M33), read
// (itrace.hpp). It keeps no compressed stream: each time the program does
// not go on to the next instruction it writes two words in the chip's own
// RAM, where it left and where it went:
//
//   the source address, bit 0 (A) set where it was no instruction that
//   branched: an exception, whose source is where the program goes on
//   after it (or the debugger, which moved the PC);
//   the destination, bit 0 (S) set in the first since tracing started.
//
// A return from an exception is two of them: the instruction that wrote
// EXC_RETURN to the PC, then EXC_RETURN itself as the source.
#include "itracewalk.hpp"

namespace blit {

void it_decode_mtb(const ItRecording& r, const ItImage& image, ItTrace* out) {
    ItWalk w(image, out);
    const std::string& b = r.bytes;
    auto word = [&](size_t at) {
        u32 v = 0;
        for (u32 i = 0; i < 4; ++i) v |= static_cast<u32>(static_cast<u8>(b[at + i])) << 8 * i;
        return v;
    };
    if (r.wrapped) out->mark(ItMark::kPause, 0, 0, "the buffer filled up: what ran before is written over");
    auto special = [](u32 a) { return a >> 28 == 0xF; };  // (EXC_RETURN and its kin: no code is there)
    // On from where the last packet went, up to `to`: why not, "" when it did.
    auto on_to = [&](u64 to) -> std::string {
        const u64 from = w.pc();
        if (to < from || to - from > ItWalk::kMost) return "its source " + it_hex(to) + " is not on from " + it_hex(from) + ", where the one before it went";
        u32 covered = 0;  // (instructions on a condition: a jump among them may not have been one)
        while (w.pc() < to) {
            const auto i = w.here();
            if (!i) return "the program has no code at " + it_hex(w.pc());
            if (!covered && (i->kind == Insn::kJump || i->kind == Insn::kIndirect)) return "the program goes elsewhere at " + it_hex(w.pc()) + ", before its source " + it_hex(to);
            covered = i->covers ? i->covers : covered ? covered - 1 : 0;
            w.pass(*i);
        }
        return w.pc() == to ? "" : "its source " + it_hex(to) + " is inside an instruction";
    };
    bool leaving = false;
    size_t at = 0;
    for (; at + 8 <= b.size(); at += 8) {
        const u32 s = word(at), d = word(at + 4), src = s & ~1u, dst = d & ~1u;
        if (d & 1 && at) out->mark(ItMark::kPause, at, at, "tracing stopped, and started again");
        if (special(src)) {  // (the second of an exception's return)
            if (!leaving) w.lost(at, at + 8, "a return from an exception with no beginning");
            else w.leave();
        } else {
            // The first there is, and the first since a start: where the program came from is not said.
            std::string why;
            if (d & 1 || !w.known()) w.go(src);
            else why = on_to(src);
            const auto i = image.at(src);
            if (why.empty() && !image.has(src)) why = "the program has no code at " + it_hex(src);
            if (why.empty() && !(s & 1) && (!i || i->kind == Insn::kPlain)) why = "there is no branch at its source " + it_hex(src);
            if (!why.empty()) {
                w.lost(at, at + 8, std::move(why));
                w.go(src);
            }
            if (s & 1) w.except(at, 0, "an exception");
            else if (i && i->kind != Insn::kPlain) w.take(*i, dst);
        }
        leaving = special(dst);
        if (!leaving) w.go(dst);
    }
    // To where the program was stopped, which the debugger knows.
    if (const u64 stop = it_with(r, "stop", 0); stop && w.known() && !leaving && stop >= w.pc() && stop - w.pc() < ItWalk::kMost) {
        const u64 from = w.pc();
        bool straight = true;
        for (u64 pc = from; straight && pc < stop;) {
            const auto i = image.at(pc);
            straight = i && (i->kind == Insn::kPlain || i->kind == Insn::kBranch || i->kind == Insn::kBarrier);
            pc += i ? i->size : 0;
        }
        if (straight) (void)on_to(stop);
    }
    w.flush(ItRun::kOn);
    if (at < b.size()) out->mark(ItMark::kLost, at, b.size(), "the last packet is cut short");
}

}  // namespace blit
