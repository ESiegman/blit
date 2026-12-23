#pragma once
// A program followed as an instruction trace's packets say (itrace.hpp's
// decoders share it): where it is, and the run of instructions since it
// was last anywhere else.
#include <algorithm>
#include <string>

#include "itrace.hpp"

namespace blit {

class ItWalk {
public:
    // The instructions followed with no word from the trace, at most: a
    // loop that never ends is a place lost.
    static constexpr u32 kMost = 200'000;

    ItWalk(const ItImage& image, ItTrace* out) : image_(image), out_(out) {}
    bool known() const { return known_; }
    u64 pc() const { return pc_; }
    std::optional<Insn> here() const { return known_ ? image_.at(pc_) : std::nullopt; }
    // The program is at `pc` now, however it came there.
    void go(u64 pc) {
        flush(ItRun::kOn);
        pc_ = from_ = pc, known_ = true;
    }
    // Past an instruction, to the next.
    void pass(const Insn& i) { pc_ += i.size, ++count_, ++out_->instructions; }
    // Through one that goes elsewhere: a branch taken, a jump, a return.
    void take(const Insn& i, u64 to) {
        pass(i);
        flush(i.call ? ItRun::kCall : i.ret ? ItRun::kReturn : i.kind == Insn::kLeave ? ItRun::kOutOf : ItRun::kTaken);
        pc_ = from_ = to;
    }
    // The run so far ended.
    void flush(ItRun::End end) {
        if (count_) out_->runs.push_back({from_, pc_, count_, end});
        from_ = pc_, count_ = 0;
    }
    // Into a handler; the mark's pc is where the program goes on after it
    // (0: not known).
    void except(u64 at, u32 number, std::string text) {
        flush(ItRun::kOn);
        out_->mark(ItMark::kException, at, at, std::move(text), number, known_ ? pc_ : 0);
        known_ = false;
    }
    // The return just taken was a handler's.
    void leave() {
        flush(ItRun::kOn);
        if (!out_->runs.empty()) out_->runs.back().end = ItRun::kOutOf;
    }
    void lost(u64 at, u64 to, std::string why) {
        flush(ItRun::kOn);
        known_ = false;
        out_->mark(ItMark::kLost, at, to, std::move(why));
    }

    // Found again at the byte `at`: nothing before it could be used.
    void found(u64 at) {
        if (!out_->marks.empty() && out_->marks.back().kind == ItMark::kLost && out_->marks.back().run == out_->runs.size() && !count_) out_->marks.back().to = std::max(out_->marks.back().to, at);
    }

private:
    const ItImage& image_;
    ItTrace* out_;
    u64 pc_ = 0, from_ = 0;
    u32 count_ = 0;
    bool known_ = false;
};

// An address in hex, as the messages say it.

}  // namespace blit
