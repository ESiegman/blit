// Arm's Embedded Trace Macrocell, version 4 (the Cortex-M7's, M23's, M33's
// and later ones'), its instruction stream read (itrace.hpp). Written from
// the ETMv4 architecture specification (Arm IHI 0064), and tried against
// OpenCSD's recordings.
//
// An atom (E or N) says that the program went on to the next instruction
// that may branch, and whether it did (E). Where a branch's target is not
// in the program, an address packet follows, unless it is a return the
// unit's return stack foretold. A core that speculates takes atoms back
// (cancel, mispredict) until it commits them. The stream can be picked up
// at an alignment synchronisation (eleven zero bytes and 0x80).
//
// With (ItRecording::with): the unit's registers as they were recorded
// with: "config" (TRCCONFIGR), "idr0", "idr2", "idr8"; "framed" and "id" for
// a buffer in CoreSight's frames.
#include <deque>

#include "itracewalk.hpp"

namespace blit {

namespace {

constexpr u64 kTailChain = 0xFFFFFFFE;  // (an exception's return address: another handler's end, no code run between)

std::string exception_name(u32 n) {
    static constexpr const char* kNames[] = {"", "reset", "NMI", "HardFault", "MemManage", "BusFault", "UsageFault", "SecureFault", "", "", "", "SVCall", "DebugMonitor", "", "PendSV", "SysTick"};
    if (n < std::size(kNames) && *kNames[n]) return kNames[n];
    if (n >= 0x10 && n < 0x18) return "interrupt " + std::to_string(n - 0x10);
    if (n >= 0x208 && n < 0x3F0) return "interrupt " + std::to_string(n - 0x200);
    if (n == 0x18) return "stopped by the debugger";
    if (n == 0x19) return "floating-point state saved late";
    if (n == 0x1A) return "lockup";
    return "exception " + std::to_string(n);
}

class Etm4 {
public:
    Etm4(const ItRecording& r, const ItImage& image, ItTrace* out)
        : out_(out), walk_(image, out), speculates_(it_with(r, "idr8", 0)), commit_apart_(it_with(r, "idr0", 0) >> 29 & 1), returns_(it_with(r, "config", 0) >> 12 & 1) {
        const u64 idr2 = it_with(r, "idr2", 0);
        context_ = (idr2 >> 5 & 31) ? 4 : 0;
        const u64 vmid = idr2 >> 10 & 31;
        vmid_ = vmid == 1 ? 1 : vmid == 2 ? 2 : vmid == 4 ? 4 : 0;
        if (it_with(r, "framed", 0)) b_ = it_unframe(r.bytes, static_cast<u32>(it_with(r, "id", 1)), &at_);
        else b_ = r.bytes;
    }

    void run(bool wrapped) {
        size_t p = sync_from(0);
        if (p == std::string::npos) {
            out_->why = b_.empty() ? "the buffer has nothing of this unit's in it" : "none of the buffer's " + std::to_string(b_.size()) + " bytes is a point to pick the trace up at (an alignment synchronisation)";
            return;
        }
        if (p) out_->mark(ItMark::kLost, 0, where(p), wrapped ? "the buffer filled up: what ran before is written over" : "no point to pick the trace up at before this");
        while (p < b_.size()) {
            at_packet_ = p;
            std::string why;
            const size_t n = packet(p, &why);
            if (n) {
                p += n;
                continue;
            }
            if (why.empty()) {  // (the last one is not all there)
                drain(false);
                walk_.lost(where(p), where(b_.size()), "the last packet is cut short");
                return;
            }
            const size_t next = sync_from(p + 1);
            lose(std::move(why), next == std::string::npos ? b_.size() : next);
            if (next == std::string::npos) break;
            p = next;
        }
        drain(false);
        walk_.flush(ItRun::kOn);
    }

private:
    struct Element {
        enum Kind : u8 { kAtom, kException, kReturn, kAddress, kOn } kind;  // (kOn: tracing on)
        bool taken = false;
        bool at_target = false;  // (an exception's: at the target of the branch before it, which its address says)
        u32 number = 0;
        u64 address = 0;
        size_t at = 0;
        bool counts() const { return kind != kAddress && kind != kOn; }  // (what a commit counts: P0 elements)
    };

    u64 where(size_t p) const { return at_.empty() ? p : p < at_.size() ? at_[p] : at_.back() + 1ull; }
    size_t sync_from(size_t p) const {
        size_t zeros = 0;
        for (; p < b_.size(); ++p) {
            const u8 c = static_cast<u8>(b_[p]);
            if (c == 0x80 && zeros >= 11) return p - 11;
            zeros = c ? 0 : zeros + 1;
        }
        return std::string::npos;
    }

    // A field of 7-bit groups, the low first; false when it runs off the end.
    bool groups(size_t* p, u64* v, u32 most) const {
        *v = 0;
        for (u32 i = 0; i < most; ++i) {
            if (*p >= b_.size()) return false;
            const u8 c = static_cast<u8>(b_[(*p)++]);
            const bool whole = most == 9 && i == 8;  // (a timestamp's ninth byte is all value)
            *v |= static_cast<u64>(whole ? c : c & 0x7F) << 7 * i;
            if (whole || !(c & 0x80)) break;
        }
        return true;
    }

    // The packet at p done: its length; 0 where it is not all there, or
    // (*why) it is none this reads.
    size_t packet(size_t start, std::string* why) {
        size_t p = start;
        const u8 h = static_cast<u8>(b_[p++]);
        u64 v = 0;
        auto left = [&](size_t n) { return p + n <= b_.size(); };
        if (h >= 0xC0) return atoms(h), 1;
        switch (h) {
            case 0x00: {
                if (!left(1)) return 0;
                const u8 x = static_cast<u8>(b_[p]);
                if (x == 0x05 || x == 0x03) {
                    drain(false);
                    if (x == 0x05) out_->mark(ItMark::kOverflow, where(start), where(start), "the unit's own buffer overflowed: some of what ran is missing here");
                    forget();
                    return 2;
                }
                if (x == 0x07) return 2;  // (a branch future flushed)
                size_t zeros = 1;
                while (p < b_.size() && !b_[p]) ++p, ++zeros;
                if (p >= b_.size()) return zeros > 11 ? zeros : 0;
                if (static_cast<u8>(b_[p]) == 0x80 && zeros >= 11) return p + 1 - start;
                *why = zeros >= 11 ? "zeros that are no synchronisation" : "a packet of a kind ETMv4 has none of (0x00 " + byte_text(b_[p]) + ")";
                return 0;
            }
            case 0x01: {  // trace info: what the unit has on, and a fresh start for what it foretells
                u64 has = 0, spec = 0;
                if (!groups(&p, &has, 2)) return 0;
                for (u32 bit = 0; bit < 5; ++bit)
                    if (has >> bit & 1) {
                        if (!groups(&p, &v, 5)) return 0;
                        if (bit == 2) spec = v;
                    }
                stack_.clear();
                last_[0] = last_[1] = last_[2] = 0;
                if (!synced_) unseen_ = spec;
                synced_ = true;
                return p - start;
            }
            case 0x02:
            case 0x03:  // a timestamp (and a count of cycles)
                if (!groups(&p, &v, 9) || (h & 1 && !groups(&p, &v, 3))) return 0;
                return p - start;
            case 0x04: return add({.kind = Element::kOn, .at = start}), 1;
            case 0x05: return 1;  // (a function's return into the other security state)
            case 0x06: {
                if (!left(1)) return 0;
                const u8 a = static_cast<u8>(b_[p++]);
                u32 number = a >> 1 & 31;
                if (a & 0x80) {
                    if (!left(1)) return 0;
                    number |= (static_cast<u32>(b_[p++]) & 31) << 5;
                }
                add({.kind = Element::kException, .at_target = (a & 0x41) == 0x40, .number = number, .at = start});
                return p - start;
            }
            case 0x07: return add({.kind = Element::kReturn, .at = start}), 1;
            case 0x0C:
            case 0x0D:
                if (!left(1)) return 0;
                if (!commit_apart_) commit((static_cast<u8>(b_[p]) >> 4) + (h & 1 ? speculates_ - 15 : 1));
                return 2;
            case 0x0E:
            case 0x0F:
                if (!commit_apart_) {
                    if (!groups(&p, &v, 5)) return 0;
                    commit(v);
                }
                if (!(h & 1) && !groups(&p, &v, 3)) return 0;
                return p - start;
            case 0x2D:
                if (!groups(&p, &v, 5)) return 0;
                commit(v);
                return p - start;
            case 0x2E:
            case 0x2F:
                if (!groups(&p, &v, 5)) return 0;
                cancel(v);
                if (h & 1) mispredicted();
                return p - start;
            case 0x30: case 0x31: case 0x32: case 0x33:
            case 0x34: case 0x35: case 0x36: case 0x37:
                if (h & 3) atom((h & 3) != 3, start);
                if ((h & 3) == 2) atom(true, start);
                if (h & 4) cancel(1);
                mispredicted();
                return 1;
            case 0x38: case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x3E: case 0x3F:
                if (h & 1) atom(true, start);
                cancel((h >> 1 & 3) + 2);
                mispredicted();
                return 1;
            case 0x80: return 1;
            case 0x81: return context(&p) ? p - start : 0;
            case 0x82: case 0x83: case 0x85: case 0x86:
            case 0x9A: case 0x9B: case 0x9D: case 0x9E: {  // an address in full
                const bool with_context = h < 0x90, wide = (h & 7) >= 5 || h >= 0x9D, half = with_context ? h == 0x83 || h == 0x86 : h == 0x9B || h == 0x9E;
                const size_t n = wide ? 8 : 4;
                if (!left(n)) return 0;
                u64 a = half ? static_cast<u64>(b_[p] & 0x7F) << 1 | static_cast<u64>(static_cast<u8>(b_[p + 1])) << 8 : static_cast<u64>(b_[p] & 0x7F) << 2 | static_cast<u64>(b_[p + 1] & 0x7F) << 9;
                for (size_t i = 2; i < n; ++i) a |= static_cast<u64>(static_cast<u8>(b_[p + i])) << 8 * i;
                p += n;
                if (with_context && !context(&p)) return 0;
                address(a, start);
                return p - start;
            }
            case 0x90: case 0x91: case 0x92: return address(last_[h & 3], start), 1;
            case 0x95: case 0x96: {  // the low bits of one
                const u32 shift = h == 0x95 ? 2 : 1;
                if (!left(1)) return 0;
                u32 bits = 7 + shift;
                u64 a = static_cast<u64>(b_[p] & 0x7F) << shift;
                if (b_[p++] & 0x80) {
                    if (!left(1)) return 0;
                    a |= static_cast<u64>(static_cast<u8>(b_[p++])) << bits;
                    bits += 8;
                }
                address((last_[0] & ~((1ull << bits) - 1)) | a, start);
                return p - start;
            }
            default: break;
        }
        if (h >= 0x10 && h < 0x20) {
            if (!commit_apart_) commit((h >> 2 & 3) + 1);
            return 1;
        }
        if (h >= 0x70 && h < 0x80) return 1;  // (nothing, an event)
        *why = (h >= 0x40 && h < 0x70 ? "a packet of instructions run on a condition, which blit does not read (" : h >= 0xA0 && h < 0xB0 ? "a packet that counts instructions and does not say which (" : "a packet of a kind ETMv4 has none of (") + byte_text(b_[start]) + ")";
        return 0;
    }

    static std::string byte_text(char c) {
        static constexpr char kHex[] = "0123456789ABCDEF";
        return std::string("0x") + kHex[static_cast<u8>(c) >> 4] + kHex[c & 15];
    }

    bool context(size_t* p) const {
        if (*p >= b_.size()) return false;
        const u8 c = static_cast<u8>(b_[(*p)++]);
        *p += (c & 0x40 ? vmid_ : 0) + (c & 0x80 ? context_ : 0);
        return *p <= b_.size();
    }

    void atoms(u8 h) {
        auto each = [&](u32 bits, u32 n) {
            for (u32 i = 0; i < n; ++i) atom(bits >> i & 1, at_packet_);
        };
        static constexpr u32 kFour[] = {0xE, 0x0, 0xA, 0x5};
        if (h >= 0xF8) return each(h & 7, 3);
        if (h == 0xF6 || h == 0xF7) return each(h & 1, 1);
        if (h >= 0xD8 && h < 0xDC) return each(h & 3, 2);
        if (h >= 0xDC && h < 0xE0) return each(kFour[h & 3], 4);
        if (h == 0xF5) return each(0x1E, 5);
        if (h >= 0xD5 && h < 0xD8) return each(h == 0xD5 ? 0x00 : h == 0xD6 ? 0x0A : 0x15, 5);
        const u32 n = (h & 31) + 3;  // (that many taken, then one that bit 5 says is not)
        each(((1u << n) - 1) | (h & 0x20 ? 0 : 1u << n), n + 1);
    }

    // ------------------------------------------------------------ what is not sure yet

    void atom(bool taken, size_t at) { add({.kind = Element::kAtom, .taken = taken, .at = at}); }
    void address(u64 a, size_t at) {
        last_[2] = last_[1], last_[1] = last_[0], last_[0] = a;
        add({.kind = Element::kAddress, .address = a, .at = at});
    }
    void add(Element e) {
        if (!speculates_) return done(e);
        pending_.push_back(e);
        u64 n = 0;
        for (const Element& x : pending_) n += x.counts();
        if (n + unseen_ > speculates_) commit(n + unseen_ - speculates_);  // (no more than so many can be open: the oldest are sure)
    }
    void commit(u64 n) {
        const u64 before = std::min(n, unseen_);
        unseen_ -= before, n -= before;
        while (!pending_.empty() && (n || !pending_.front().counts())) {
            const Element e = pending_.front();
            pending_.pop_front();
            if (e.counts()) --n;
            done(e);
        }
    }
    void cancel(u64 n) {
        while (n && !pending_.empty()) {
            if (pending_.back().counts()) --n;
            pending_.pop_back();
        }
        unseen_ -= std::min(n, unseen_);
    }
    void mispredicted() {
        while (!pending_.empty() && pending_.back().kind == Element::kAddress) pending_.pop_back();
        if (!pending_.empty() && pending_.back().kind == Element::kAtom) pending_.back().taken = !pending_.back().taken;
    }
    // (sure: what is left did run; else it is given up.)
    void drain(bool sure) {
        if (sure || !speculates_) commit(pending_.size());
        pending_.clear();
        unseen_ = 0;
    }

    // ------------------------------------------------------------ what ran

    void forget() {
        if (walk_.known()) walk_.flush(ItRun::kOn);
        following_ = false, wants_address_ = false, excepting_ = false;
        stack_.clear();
        synced_ = false;
    }
    void lose(std::string why, size_t next) {
        drain(false);
        walk_.lost(where(at_packet_), where(next), std::move(why));
        forget();
    }
    // The program cannot be followed from here, though the packets can be read.
    void astray(size_t at, std::string why) {
        walk_.lost(where(at), where(at), std::move(why));
        following_ = false, wants_address_ = false;
        stack_.clear();
    }

    // A return the unit foretold, which it sends no address for.
    bool foretold() {
        if (!wants_address_) return true;
        if (!returns_ || stack_.empty()) return false;
        walk_.go(stack_.back());
        stack_.pop_back();
        wants_address_ = false;
        return true;
    }

    void done(const Element& e) {
        switch (e.kind) {
            case Element::kAddress:
                if (excepting_) return excepted(e);
                if (!following_ || wants_address_ || walk_.pc() != e.address) walk_.go(e.address);
                following_ = true, wants_address_ = false;
                break;
            case Element::kException: excepting_ = true, exception_ = e; break;
            case Element::kReturn: walk_.leave(); break;
            case Element::kOn:
                walk_.flush(ItRun::kOn);
                if (!out_->runs.empty()) out_->mark(ItMark::kPause, where(e.at), where(e.at), "tracing stopped, and started again");
                following_ = false, wants_address_ = false, excepting_ = false;
                break;
            case Element::kAtom:
                if (following_) to_branch(e);
                break;
        }
    }

    void excepted(const Element& to) {
        excepting_ = false;
        const Element& e = exception_;
        if (e.at_target) walk_.go(to.address), following_ = true, wants_address_ = false;
        else if (following_ && !foretold()) walk_.flush(ItRun::kOn), following_ = false;
        if (to.address != kTailChain) {
            if (following_ && to.address > walk_.pc() && to.address - walk_.pc() < ItWalk::kMost)
                while (walk_.pc() < to.address) {
                    const auto i = walk_.here();
                    if (!i || (i->kind != Insn::kPlain && i->kind != Insn::kTrap)) break;  // (an atom would have said so)
                    walk_.pass(*i);
                }
            walk_.flush(ItRun::kOn);
            walk_.go(to.address);
        }
        walk_.except(where(e.at), e.number, exception_name(e.number));
        following_ = false, wants_address_ = false;
    }

    // On to the next instruction that an atom is of, and through it.
    void to_branch(const Element& e) {
        if (!foretold()) return astray(e.at, "no address says where the branch at " + it_hex(from_) + " went");
        for (u32 n = 0; n < ItWalk::kMost; ++n) {
            const auto i = walk_.here();
            if (!i) return astray(e.at, "the program has no code at " + it_hex(walk_.pc()));
            if (i->kind == Insn::kPlain || i->kind == Insn::kTrap) {
                walk_.pass(*i);
                continue;
            }
            const u64 pc = walk_.pc(), next = pc + i->size;
            if (i->call && e.taken && returns_) {
                if (stack_.size() == 3) stack_.pop_front();
                stack_.push_back(next);
            }
            if (!e.taken || i->kind == Insn::kBarrier) return walk_.pass(*i);
            from_ = pc;
            if (i->kind == Insn::kBranch || i->kind == Insn::kJump) return walk_.take(*i, i->target);
            walk_.take(*i, next);
            wants_address_ = true;
            return;
        }
        astray(e.at, "the program goes on without a branch from " + it_hex(walk_.pc()));
    }

    ItTrace* out_;
    ItWalk walk_;
    std::string b_;
    std::vector<u32> at_;  // (in a framed buffer: the byte of the buffer each was)
    u64 speculates_;       // (the elements that can be open at once)
    bool commit_apart_, returns_;
    u32 context_ = 0, vmid_ = 0;  // (bytes)
    size_t at_packet_ = 0;
    u64 last_[3] = {0, 0, 0};
    std::deque<Element> pending_;
    u64 unseen_ = 0;  // (elements still open that came before the point the trace was picked up at)
    std::deque<u64> stack_;
    bool synced_ = false, following_ = false, wants_address_ = false, excepting_ = false;
    Element exception_{};
    u64 from_ = 0;
};

}  // namespace

void it_decode_etm4(const ItRecording& r, const ItImage& image, ItTrace* out) { Etm4(r, image, out).run(r.wrapped); }

}  // namespace blit
