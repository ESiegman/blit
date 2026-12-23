// RISC-V's standard trace encoder (Efficient Trace for RISC-V, "E-Trace"),
// its instruction packets read (itrace.hpp). Written from the
// specification's decoder (version 2.1, chapter 11), and tried against the
// specification's own encoder model.
//
// A packet says how up to 31 branches went, and the address reached where
// it cannot be told from the program (after a jump through a register), as
// the difference from the one before; a synchronisation has it in full.
// Each packet's top bits are left out where they are all the same as the
// last one sent. The optional modes that make a packet mean less by itself
// (implicit returns or exceptions, a branch predictor, a jump target cache,
// sequentially inferred jumps) are not read: blit leaves them off when it records, and
// says so of a recording that has one.
//
// With (ItRecording::with), a chip's own where they are not as below:
//   address-bits 32, address-lsb 1, privilege-bits 2, ecause-bits 6,
//   time-bits 0, context-bits 0: the fields' widths
//   support-bits 0: the support packet's form: 0 the specification's
//     example (its reference encoder's), 1 the standard one (version 2.1)
//   flags-first 0: 1 where notify and updiscon come before an address
//     that starts on a byte (Espressif's)
//   delta-lsb: as address-lsb, of an address that is a difference
//   index 0: 1 where each packet has its number after a one-byte header
//     that counts all of its bytes (Espressif's); 0: the RISC-V packet
//     encapsulation, with source-bits 0, timestamp-bytes 0 and type-bits 0
#include <algorithm>

#include "itracewalk.hpp"

namespace blit {

namespace {

std::string trap_name(bool interrupt, u32 cause) {
    static constexpr const char* kExceptions[] = {"instruction address misaligned", "instruction access fault", "illegal instruction", "breakpoint", "load address misaligned", "load access fault",
                                                  "store address misaligned", "store access fault", "call from user mode", "call from supervisor mode", "", "call from machine mode",
                                                  "instruction page fault", "load page fault", "", "store page fault"};
    if (interrupt) return cause == 3 ? "software interrupt" : cause == 7 ? "timer interrupt" : cause == 11 ? "external interrupt" : "interrupt " + std::to_string(cause);
    if (cause < std::size(kExceptions) && *kExceptions[cause]) return kExceptions[cause];
    return "exception " + std::to_string(cause);
}

// A packet's bits, the first the lowest of its first byte; past its end,
// its last bit again.
struct Bits {
    std::string_view b;
    size_t at = 0;
    u64 take(u32 n) {
        u64 v = 0;
        for (u32 i = 0; i < n; ++i, ++at) v |= static_cast<u64>(bit(at)) << (i & 63);
        return v;
    }
    u32 bit(size_t i) const {
        const size_t last = b.size() * 8 - 1;
        i = std::min(i, last);
        return static_cast<u8>(b[i / 8]) >> (i & 7) & 1;
    }
    size_t left() const { return at < b.size() * 8 ? b.size() * 8 - at : 0; }
};

struct Packet {
    u32 format = 0, sub = 0;  // (3: 0 start, 1 trap, 2 context, 3 support; 1: branches; 2: an address alone)
    u32 branches = 0;         // (of a format 1: 0 is 31 of them and no address)
    u32 map = 0;
    bool branch = false, interrupt = false, handler = false;
    u32 privilege = 0, cause = 0, status = 0;
    u64 address = 0;
    bool notify = false, updiscon = false;
    size_t at = 0;            // (its first byte's place)
};

class Etrace {
public:
    Etrace(const ItRecording& r, const ItImage& image, ItTrace* out) : r_(r), image_(image), out_(out), walk_(image, out) {
        auto n = [&](const char* name, u64 otherwise) { return static_cast<u32>(it_with(r, name, otherwise)); };
        address_bits_ = std::clamp(n("address-bits", 32), 8u, 64u), lsb_ = std::min(n("address-lsb", 1), 2u);
        delta_lsb_ = std::min(n("delta-lsb", lsb_), 2u);
        privilege_bits_ = n("privilege-bits", 2), cause_bits_ = n("ecause-bits", 6), time_bits_ = n("time-bits", 0), context_bits_ = n("context-bits", 0);
        standard_support_ = n("support-bits", 0) == 1, flags_first_ = n("flags-first", 0), indexed_ = n("index", 0);
        source_bits_ = n("source-bits", 0), stamp_ = n("timestamp-bytes", 0), type_bits_ = n("type-bits", 0);
        full_ = n("full-address", 0);
    }

    void run() {
        const std::string& b = r_.bytes;
        size_t p = 0;
        if (r_.wrapped) {
            p = boundary(0);
            if (p == std::string::npos) {
                out_->why = "none of the buffer's " + std::to_string(b.size()) + " bytes is a point to pick the trace up at (a run of zeros between packets)";
                return;
            }
            out_->mark(ItMark::kLost, 0, p, "the buffer filled up: what ran before is written over");
        }
        while (p < b.size()) {
            at_ = p;
            std::string why;
            std::string_view payload;
            const size_t n = frame(p, &payload, &why);
            if (!why.empty()) {
                const size_t next = boundary(p + 1);
                lose(std::move(why), next == std::string::npos ? b.size() : next);
                if (next == std::string::npos) return;
                p = next, last_index_ = -1;
                continue;
            }
            if (!n) {
                finish();
                walk_.lost(p, b.size(), "the last packet is cut short");
                return;
            }
            p += n;
            if (payload.empty()) continue;
            Packet k;
            k.at = at_;
            if (!read(payload, &k)) continue;
            if (again_ && !(k.format == 3 && k.sub == 3 && k.status == 1)) take(*again_);
            again_.reset();
            // No difference: round a loop to where the program is, or, at the trace's end, the instruction told of already.
            if (k.format == 2 && !start_ && !astray_ && !inferred_ && !branches_ && !full_ && !k.address) again_ = k;
            else take(k);
        }
        if (again_) take(*again_);
        finish();
    }

private:
    // ------------------------------------------------------------ packets out of bytes

    // The first packet after a run of zeros no packet can have in it.
    size_t boundary(size_t p) const {
        const size_t most = indexed_ ? 14 : 31 + stamp_ + source_bits_ / 8 + 1;
        size_t nulls = 0;
        for (; p < r_.bytes.size(); ++p) {
            const u8 c = static_cast<u8>(r_.bytes[p]);
            if (indexed_ ? !c : !(c & 31)) {
                ++nulls;
                continue;
            }
            if (nulls >= most) return p;
            nulls = 0;
        }
        return std::string::npos;
    }
    // The packet at p: its whole length (0: it is not all there), what it carries.
    size_t frame(size_t p, std::string_view* payload, std::string* why) {
        const std::string_view b = r_.bytes;
        const u8 h = static_cast<u8>(b[p]);
        const size_t length = h & 31;
        if (!length) return h & 0x60 && indexed_ ? (*why = "a packet's header is damaged", 0) : 1;
        if (indexed_) {
            if (h & 0xE0 || length < 4) return *why = "a packet's header is damaged", 0;
            if (p + length > b.size()) return 0;
            const i64 index = static_cast<u8>(b[p + 1]) | static_cast<i64>(static_cast<u8>(b[p + 2])) << 8;
            if (last_index_ >= 0 && index != ((last_index_ + 1) & 0xFFFF)) {
                const i64 missing = (index - last_index_ - 1) & 0xFFFF;
                lose(missing < 0x8000 ? std::to_string(missing) + (missing == 1 ? " packet is" : " packets are") + " missing before packet " + std::to_string(index) : "packet " + std::to_string(index) + " comes after packet " + std::to_string(last_index_), p);
            }
            last_index_ = index;
            *payload = b.substr(p + 3, length - 3);
            return length;
        }
        const size_t before = 1 + source_bits_ / 8 + (h & 0x80 ? stamp_ : 0);
        if (p + before + length > b.size()) return 0;
        *payload = b.substr(p + before, length);
        return before + length;
    }

    bool read(std::string_view payload, Packet* k) const {
        Bits b{payload};
        b.take(source_bits_ % 8);
        if (type_bits_ && b.take(type_bits_)) return false;  // (data's)
        k->format = static_cast<u32>(b.take(2));
        const u32 full = address_bits_ - lsb_;
        if (k->format == 3) {
            k->sub = static_cast<u32>(b.take(2));
            if (k->sub == 3) {
                b.take(1);
                b.take(standard_support_ ? 2 : 1);
                k->status = static_cast<u32>(b.take(2));
                k->map = static_cast<u32>(b.take(standard_support_ ? 8 : 6));
                return true;
            }
            if (k->sub != 2) k->branch = b.take(1);
            k->privilege = static_cast<u32>(b.take(privilege_bits_));
            b.take(time_bits_);
            b.take(context_bits_);
            if (k->sub == 2) return true;
            k->handler = true;
            if (k->sub == 1) k->cause = static_cast<u32>(b.take(cause_bits_)), k->interrupt = b.take(1), k->handler = b.take(1);
            k->address = b.take(full) << lsb_;
            return true;
        }
        if (k->format == 1) {
            k->branches = static_cast<u32>(b.take(5));
            const u32 n = k->branches;
            k->map = static_cast<u32>(b.take(!n || n > 15 ? 31 : n > 7 ? 15 : n > 3 ? 7 : n > 1 ? 3 : 1));
            if (!n) return true;
            k->map &= (1u << n) - 1;
        }
        if (!k->format) return true;
        const u32 bits = address_bits_ - delta_lsb_;
        if (flags_first_) {
            const u32 notify = static_cast<u32>(b.take(1)), updiscon = static_cast<u32>(b.take(1));
            b.take(static_cast<u32>((8 - b.at % 8) % 8));
            k->address = b.take(bits) << delta_lsb_;
            const u32 top = b.bit(b.at - 1);
            k->notify = notify != top, k->updiscon = updiscon != notify;
        } else {
            k->address = b.take(bits) << delta_lsb_;
            const u32 top = b.bit(b.at - 1), notify = static_cast<u32>(b.take(1)), updiscon = static_cast<u32>(b.take(1));
            k->notify = notify != top, k->updiscon = updiscon != notify;
        }
        return true;
    }

    // ------------------------------------------------------------ what they say

    u64 held(u64 a) const { return address_bits_ >= 64 ? a : a & ((1ull << address_bits_) - 1); }
    bool branch_at(u64 a) const {
        const auto i = image_.at(a);
        return i && i->kind == Insn::kBranch;
    }
    static bool foretold(const Insn& i) { return i.kind != Insn::kIndirect && i.kind != Insn::kTrap && i.kind != Insn::kLeave; }
    bool branches_left() const { return branches_ != (branch_at(walk_.pc()) ? 1u : 0u); }

    void take(const Packet& k) {
        at_ = k.at;
        if (k.format == 3) return synchronise(k);
        if (unread_) return;
        if (start_) {  // (a difference, from an address not known)
            const ItMark* last = out_->marks.empty() ? nullptr : &out_->marks.back();
            if (!last || last->run != out_->runs.size() || (last->kind != ItMark::kLost && last->kind != ItMark::kOverflow)) walk_.lost(at_, at_ + 1, "no packet has said an address in full yet");
            return;
        }
        if (!k.format) return lose("a packet of an optional mode blit does not read (a branch predictor's, or a jump target cache's)", at_), wait();
        const bool has_address = k.format == 2 || k.branches;
        if (has_address) address_ = held(full_ ? k.address : address_ + sign(k.address));
        if (astray_) {  // the program was lost, the packets were not: on from the address this one has
            if (!has_address) return;
            branches_ = 0, map_ = 0;
            if (branch_at(address_) && k.format == 1) map_ = k.map >> (k.branches - 1) & 1, branches_ = 1;
            walk_.go(address_);
            astray_ = inferred_ = stop_at_last_ = false;
            return;
        }
        if (has_address) stop_at_last_ = k.format == 1 && branch_at(address_);
        if (k.format == 1) {
            if (!k.branches) stop_at_last_ = true;
            map_ |= static_cast<u64>(k.map) << branches_;
            branches_ += k.branches ? k.branches : 31;
        }
        follow(address_, k);
    }
    u64 sign(u64 v) const {
        const u32 by = 64 - address_bits_;
        return static_cast<u64>(static_cast<i64>(v << by) >> by);
    }

    void synchronise(const Packet& k) {
        if (k.sub == 2) return;
        if (k.sub == 3) return support(k);
        if (unread_) return;
        if (start_ || astray_) walk_.found(at_);
        if (k.sub == 1) {
            trapped(k);
            if (!k.handler) {
                after_trap_ = true;
                return;
            }
        }
        inferred_ = false;
        address_ = held(k.address);
        if (k.sub == 1 || start_ || astray_) branches_ = 0, map_ = 0;
        const bool on = !k.sub && !start_ && !after_trap_ && !astray_;
        if (branch_at(address_)) map_ |= static_cast<u64>(k.branch) << branches_, ++branches_;
        stop_at_last_ = false;
        if (on) follow(address_, k);
        else {
            if (paused_ && !out_->runs.empty()) out_->mark(ItMark::kPause, at_, at_, "tracing stopped, and started again");
            walk_.go(address_);
            astray_ = false;
        }
        if (astray_) {  // (it did not follow: but this is in full)
            branches_ = 0, map_ = 0;
            if (branch_at(address_)) map_ = k.branch, branches_ = 1;
            walk_.go(address_);
            astray_ = false;
        }
        privilege_ = k.privilege;
        start_ = paused_ = after_trap_ = false;
    }

    void support(const Packet& k) {
        // The options, in the order each form has them.
        static constexpr const char* kExample[] = {"implicit returns", "implicit exceptions", "", "a jump target cache", "a branch predictor", "sequentially inferred jumps"};
        static constexpr const char* kStandard[] = {"sequentially inferred jumps", "implicit returns", "a branch predictor", "a jump target cache", "implicit exceptions", "", "", ""};
        const u32 full = standard_support_ ? 5 : 2;
        full_ = k.map >> full & 1;
        if (k.status) {
            if (k.status == 3 && inferred_)
                for (u32 n = 0; inferred_ && n < ItWalk::kMost && !astray_; ++n)
                    if (next(before_)) inferred_ = false;
            finish();
            if (k.status == 2) out_->mark(ItMark::kOverflow, at_, at_, "the unit's own buffer overflowed: some of what ran is missing here");
            else paused_ = true;
            wait();
        }
        const char* const* names = standard_support_ ? kStandard : kExample;
        const bool before = unread_;
        unread_ = false;
        for (u32 i = 0; i < (standard_support_ ? 8u : 6u) && !unread_; ++i)
            if (k.map >> i & 1 && *names[i]) {
                if (!before) lose(std::string("the unit was recorded with ") + names[i] + ", an optional mode blit does not read", at_);
                unread_ = true;
            }
    }

    void trapped(const Packet& k) {
        if (!start_ && !astray_ && !after_trap_) {
            // Where it was: the instruction reached last ran, and the next did not.
            const auto i = walk_.here();
            if (i && !foretold(*i) && !k.handler) walk_.take(*i, held(k.address));
            else if (i && foretold(*i)) next(walk_.pc());
            // A call into the handler (ecall, ebreak) is shown as run, though it is what trapped.
            if (const auto by = walk_.here(); by && by->kind == Insn::kTrap && !k.interrupt && !astray_) walk_.pass(*by);
        }
        inferred_ = astray_ = false;
        walk_.except(at_, k.cause, trap_name(k.interrupt, k.cause));
    }

    // On to where a packet says: all its branches taken or not, and its
    // address reached.
    void follow(u64 address, const Packet& k) {
        const u64 start = walk_.pc();
        for (u32 n = 0; n < ItWalk::kMost; ++n) {
            if (inferred_) {  // (the last address was reached without a jump to it: it may be come to again)
                if (next(before_)) inferred_ = false;
                if (astray_) return;
                continue;
            }
            const bool jumped = next(address);
            if (astray_) return;
            const bool there = walk_.pc() == address, sync = k.format == 3;
            if (branches_ == 1 && stop_at_last_ && branch_at(walk_.pc())) {
                stop_at_last_ = false;
                return;
            }
            if (jumped) {
                if (branches_left()) stray(!branches_ ? "the last branch told of is not on the program's way to " + it_hex(address) : std::to_string(branches_) + (branches_ == 1 ? " branch more is" : " branches more are") + " told of than the program has on its way to " + it_hex(address));
                return;
            }
            if (!there || stop_at_last_ || branches_left()) continue;
            if (sync) {
                if (k.privilege == privilege_ || left_) return;
                continue;
            }
            if (k.notify) return;
            if (last_foretold_ && !k.updiscon) {
                before_ = address, inferred_ = true;
                return;
            }
        }
        stray("the program never comes to " + it_hex(address) + " from " + it_hex(start));
    }

    // Through the instruction reached last, to the next: true where that is
    // `address`, as nothing else says where it goes.
    bool next(u64 address) {
        const auto i = walk_.here();
        if (!i) return stray("the program has no code at " + it_hex(walk_.pc())), false;
        const u64 pc = walk_.pc();
        last_foretold_ = foretold(*i), left_ = i->kind == Insn::kLeave;
        if (!last_foretold_) {
            if (stop_at_last_ && !branch_at(address)) return stray("the jump at " + it_hex(pc) + " has no address told"), false;
            walk_.take(*i, address);
            return true;
        }
        if (i->kind == Insn::kBranch) {
            if (!branches_) return stray("the branch at " + it_hex(pc) + " is not told of"), false;
            const bool taken = !(map_ & 1);
            map_ >>= 1, --branches_;
            if (!taken) return walk_.pass(*i), false;
        }
        if (i->kind != Insn::kBranch && i->kind != Insn::kJump) return walk_.pass(*i), false;
        walk_.take(*i, i->target);
        return i->target == pc;  // (a loop on itself: it is there already)
    }

    // The last instruction reached did run.
    void finish() {
        if (const auto i = walk_.here(); i && !start_ && !astray_ && !after_trap_) walk_.pass(*i);
        walk_.flush(ItRun::kOn);
    }
    void wait() { start_ = true, astray_ = inferred_ = stop_at_last_ = after_trap_ = false; }
    void lose(std::string why, size_t next) {
        if (!start_) finish();
        walk_.lost(at_, next, std::move(why));
        wait();
    }
    void stray(std::string why) {
        walk_.lost(at_, at_, std::move(why));
        astray_ = true, inferred_ = stop_at_last_ = false;
    }

    const ItRecording& r_;
    const ItImage& image_;
    ItTrace* out_;
    ItWalk walk_;
    u32 address_bits_, lsb_, delta_lsb_, privilege_bits_, cause_bits_, time_bits_, context_bits_, source_bits_, stamp_, type_bits_;
    bool standard_support_, flags_first_, indexed_, full_;
    size_t at_ = 0;
    std::optional<Packet> again_;
    i64 last_index_ = -1;
    u64 address_ = 0, before_ = 0, map_ = 0;
    u32 branches_ = 0, privilege_ = 0;
    bool start_ = true, astray_ = false, paused_ = false, after_trap_ = false;  // (waiting for a synchronisation; lost in the program alone; ...)
    bool unread_ = false;  // (in a mode blit does not read)
    bool inferred_ = false, stop_at_last_ = false, last_foretold_ = true, left_ = false;
};

}  // namespace

void it_decode_etrace(const ItRecording& r, const ItImage& image, ItTrace* out) { Etrace(r, image, out).run(); }

}  // namespace blit
