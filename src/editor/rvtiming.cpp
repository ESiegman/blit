#include "rvtiming.hpp"

#include <algorithm>
#include <unordered_map>

namespace blit {

const char* rv_predict_words(RvPredict p) {
    switch (p) {
        case RvPredict::kWait: return "no guess: the fetch waits for each branch";
        case RvPredict::kNotTaken: return "always not taken";
        case RvPredict::kTaken: return "always taken";
        case RvPredict::kBackward: return "taken if it goes back";
        case RvPredict::kOneBit: return "as it went the last time (1 bit)";
        case RvPredict::kTwoBit: return "a 2-bit counter for each branch";
    }
    return "";
}

RvTiming rv_time(std::span<const RvStep> steps, RvPredict predict) {
    RvTiming t;
    t.slots.resize(steps.size());
    std::unordered_map<u32, u8> seen;      // (by a branch's address: its bits)
    std::array<i64, 32> writer;            // the step that last wrote each register
    writer.fill(-1);
    const RvSlot* last = nullptr;
    u64 open = 1;  // the first cycle a fetch of use can be in
    for (size_t i = 0; i < steps.size(); ++i) {
        const RvStep& s = steps[i];
        RvSlot& o = t.slots[i];
        if (s.kind == RvStep::kByHand) {
            if (s.wrote) writer[s.wrote] = -1;
            continue;
        }
        ++t.steps;
        // In order, a stage each.
        const u64 free = last ? last->decode : 1;  // (the fetch stage, once the one before it has left)
        o.fetch = std::max(free, open);
        o.thrown = static_cast<u32>(o.fetch - free);
        o.decode = std::max(o.fetch + 1, last ? last->execute : 0);
        const u64 ready = std::max(o.decode + 1, last ? last->memory : 0);
        o.execute = ready;
        for (size_t k = 0; k < s.reads.size(); ++k) {
            const u32 r = s.reads[k];
            if (!r) continue;
            const i64 from = writer[r];
            RvNeed& n = o.needs[k];
            n.reg = static_cast<u8>(r), n.step = from;
            if (from < 0) continue;
            const RvSlot& w = t.slots[static_cast<size_t>(from)];
            const u64 has = steps[static_cast<size_t>(from)].kind == RvStep::kLoad ? w.write : w.memory;
            if (has > ready) n.waited = static_cast<u32>(has - ready);
            o.execute = std::max(o.execute, has);
        }
        for (RvNeed& n : o.needs) {
            if (!n.reg || n.step < 0) continue;
            const RvSlot& w = t.slots[static_cast<size_t>(n.step)];
            n.from = o.execute == w.memory ? RvNeed::kExecute : o.execute == w.write ? RvNeed::kMemory : RvNeed::kRegisters;
        }
        o.memory = o.execute + s.cycles;
        o.write = o.memory + 1;
        o.data = static_cast<u32>(o.execute - ready);
        o.busy = s.cycles - 1;
        // (Whatever else there is between it and the one before it is the front's.)
        o.control = last ? static_cast<u32>(ready - last->memory) : 0;
        t.data += o.data, t.busy += o.busy, t.control += o.control;
        if (s.wrote) writer[s.wrote] = static_cast<i64>(i);
        // What comes after it: fetched at once, after its decode, or after its execute.
        open = 0;
        if (s.kind == RvStep::kJump) open = o.decode + 1;
        if (s.kind == RvStep::kJumpTo) open = o.memory;
        if (s.kind == RvStep::kBranch) {
            ++t.branches;
            u8& bits = seen.try_emplace(s.pc, predict == RvPredict::kTwoBit ? u8{1} : u8{0}).first->second;
            o.guessed = predict != RvPredict::kWait;
            switch (predict) {
                case RvPredict::kWait:
                case RvPredict::kNotTaken: break;
                case RvPredict::kTaken: o.guess = true; break;
                case RvPredict::kBackward: o.guess = s.backward; break;
                case RvPredict::kOneBit: o.guess = bits != 0; break;
                case RvPredict::kTwoBit: o.guess = bits >= 2; break;
            }
            if (predict == RvPredict::kTwoBit) bits = static_cast<u8>(s.taken ? std::min(bits + 1, 3) : std::max(bits - 1, 0));
            else bits = s.taken;
            o.wrong = o.guessed && o.guess != s.taken;
            t.wrong += o.wrong;
            if (!o.guessed || o.wrong) open = o.memory;
            else if (s.taken) open = o.decode + 1;
        }
        last = &o;
    }
    if (last) t.cycles = last->write;
    return t;
}

}  // namespace blit
