#include "rvpage.hpp"

#include <algorithm>
#include <utility>

#include "bitfields.hpp"
#include "custominsn.hpp"
#include "rvinsn.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

namespace blit {

namespace {

constexpr u32 kInsnRows = 16, kInsnFew = 8, kStepRows = 12, kMemoryRows = 6, kStackRows = 8, kSaidRows = 10;
constexpr u32 kLeft = 60;       // the left column's cells
constexpr u32 kInsnCells = 28;  // an instruction's text
constexpr u32 kStepCells = 24;  // and among the steps
constexpr u32 kCycles = 30;     // the cycles shown of the steps, a cell each

constexpr const char* kArrow = "\xE2\x96\xB6";      // ▶
constexpr const char* kThrown = "\xC3\x97";         // ×

std::string hex8(u32 v) { return hex_u64(v, 8).substr(2); }
std::string number(u64 v) { return std::to_string(v); }
std::string count(u64 n, const char* one) { return number(n) + " " + one + (n == 1 ? "" : "s"); }

size_t cells(std::string_view s) { return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; })); }

// At most so many cells of it, the last one … where it is cut.
std::string cut(const std::string& s, size_t most) {
    if (cells(s) <= most) return s;
    size_t n = 0, i = 0;
    for (; i < s.size(); ++i)
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80 && n++ == most - 1) break;
    return s.substr(0, i) + "\xE2\x80\xA6";
}

// A pane: rows of pieces, each of which may stand for something.
struct Piece {
    std::string text;
    u8 style = 0;
    int of = -1;  // (a RvPage::Spot::Of)
    u32 value = 0;
};
struct Row {
    std::vector<Piece> pieces;
    size_t width = 0;
    Row& put(std::string s, u8 style = 0, int of = -1, u32 value = 0) {
        width += cells(s);
        pieces.push_back({std::move(s), style, of, value});
        return *this;
    }
    Row& to(size_t column) {
        if (width < column) put(std::string(column - width, ' '));
        return *this;
    }
};
using Pane = std::vector<Row>;

Row heading(std::string title, std::string about = {}) {
    Row r;
    r.put(std::move(title), RvPage::kHere);
    if (!about.empty()) r.put("  " + std::move(about), RvPage::kQuiet);
    return r;
}

class Page {
public:
    Page(const RvCore& core, const RvTiming& timing, const RvView& view) : c_(core), t_(timing), v_(view) {
        if (core.at()) last_ = &core.steps()[core.at() - 1];
    }

    RvPage run() {
        for (Row& r : top()) put(r);
        if (v_.wide) {
            beside(instructions(), registers());
            beside(steps(), stack_and_memory());
            beside(said(), encoding());
        } else {
            for (Pane p : {instructions(), registers(), steps(), stack_and_memory(), said(), encoding()}) {
                Row none;
                put(none);
                for (Row& r : p) put(r);
            }
        }
        Row none;
        put(none);
        Row keys;
        keys.put("s step   b back   c run on   t run to the line   Enter go to   e set   m memory at   p predictor   r reset", RvPage::kQuiet);
        put(keys);
        out_.text = std::move(text_.text), out_.off = std::move(text_.off), out_.style = std::move(text_.style);
        return std::move(out_);
    }

private:
    void put(const Row& r) {
        const size_t from = text_.text.size();
        for (const Piece& p : r.pieces) {
            const u32 at = static_cast<u32>(text_.text.size() - from);
            text_.put(p.text, p.style);
            if (p.of >= 0) out_.spots.push_back({static_cast<RvPage::Spot::Of>(p.of), line_, at, static_cast<u32>(text_.text.size() - from), p.value});
        }
        text_.end();
        ++line_;
    }
    void beside(Pane a, Pane b) {
        Row none;
        put(none);
        for (size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
            Row r = i < a.size() ? std::move(a[i]) : Row{};
            if (i < b.size() && !b[i].pieces.empty()) {
                r.to(kLeft + 2);
                for (Piece& p : b[i].pieces) r.put(std::move(p.text), p.style, p.of, p.value);
            }
            put(r);
        }
    }

    Pane top() const {
        Pane p(5);
        p[0].put(v_.name, RvPage::kHere).put("  on the " + std::string(kRvModel) + " (its cycles are not a chip's)", RvPage::kQuiet);
        const size_t at = c_.at(), all = c_.steps().size();
        p[1].put("Step " + number(at)).put(all > at ? " of " + number(all) : "", RvPage::kQuiet);
        p[1].put("   pc " + hex_u64(c_.pc()));
        if (!v_.note.empty()) p[1].put("   " + v_.note, RvPage::kChanged);
        switch (c_.stop()) {
            case RvCore::kGoing: p[2].put("Next: ", RvPage::kQuiet).put(c_.text(c_.word(c_.pc()), c_.pc())); break;
            case RvCore::kEnded: p[2].put(c_.why(), RvPage::kChanged); break;
            case RvCore::kHalted: p[2].put("Halted: " + c_.why(), RvPage::kBad); break;
        }
        p[3].put(count(t_.cycles, "cycle"));
        if (t_.steps) {
            const u64 hundredths = (t_.cycles * 100 + t_.steps / 2) / t_.steps;
            p[3].put(" for " + count(t_.steps, "instruction") + ", " + number(hundredths / 100) + "." + (hundredths % 100 < 10 ? "0" : "") + number(hundredths % 100) + " each");
            p[3].put("   stalls: " + number(t_.data) + " data, " + number(t_.control) + " control" + (t_.busy ? ", " + number(t_.busy) + " busy" : ""));
        }
        p[4].put("Branches guessed: ").put(rv_predict_words(v_.predict));
        if (t_.branches && v_.predict != RvPredict::kWait) p[4].put("   " + number(t_.wrong) + " of " + number(t_.branches) + " wrong");
        return p;
    }

    Pane instructions() const {
        Pane p;
        p.push_back(heading("Instructions"));
        const u32 rows = v_.wide ? kInsnRows : kInsnFew;
        const u32 words = static_cast<u32>(c_.program().text.size() / 4);
        const u32 here = c_.pc() >= kRvText ? (c_.pc() - kRvText) / 4 : 0;
        u32 from = here > rows / 3 ? here - rows / 3 : 0;
        from = std::min(from, words > rows ? words - rows : 0);
        for (u32 i = from; i < from + rows; ++i) {
            Row r;
            if (i < words) {
                const u32 pc = kRvText + i * 4, word = c_.word(pc);
                const bool next = pc == c_.pc();
                const u8 style = next ? c_.stop() == RvCore::kHalted ? RvPage::kBad : RvPage::kHere : RvPage::kPlain;
                r.put(next ? std::string(kArrow) + " " : "  ", style);
                r.put(cut(c_.program().label(pc), 10), RvPage::kQuiet).to(13);
                r.put(hex_u64(pc), style, RvPage::Spot::kInsn, pc).put("  " + hex8(word) + "  ", RvPage::kQuiet, RvPage::Spot::kInsn, pc);
                r.put(cut(c_.text(word, pc), kInsnCells), style, RvPage::Spot::kInsn, pc);
            }
            p.push_back(std::move(r));
        }
        return p;
    }

    // By column, as they are numbered.
    Pane registers() const {
        Pane p;
        p.push_back(heading("Registers"));
        for (u32 i = 0; i < 16; ++i) {
            Row r;
            for (const u32 n : {i, i + 16}) {
                const bool changed = last_ && last_->wrote && last_->wrote == n;
                const bool read = last_ && n && std::ranges::find(last_->reads, n) != last_->reads.end();
                const u32 v = c_.reg(n);
                r.to(n == i ? 0 : 27);
                r.put(read ? "\xE2\x80\xA2" : " ", RvPage::kHere);
                r.put(std::string("x") + number(n) + std::string(n < 10 ? 2 : 1, ' '), RvPage::kQuiet, RvPage::Spot::kRegister, n);
                std::string name = rv_register(n);
                name.resize(5, ' ');
                r.put(name, RvPage::kPlain, RvPage::Spot::kRegister, n);
                r.put(hex8(v), changed ? RvPage::kChanged : v ? RvPage::kPlain : RvPage::kQuiet, RvPage::Spot::kRegister, n);
                // (In decimal too, where it is a small number and not itself again.)
                const i32 s = static_cast<i32>(v);
                if (v > 9 && s > -100000 && s < 1000000) r.put(" " + std::to_string(s), RvPage::kQuiet);
            }
            p.push_back(std::move(r));
        }
        return p;
    }

    // The last steps, each with the stage it was in in each cycle.
    Pane steps() const {
        Pane p;
        const size_t at = c_.at();
        size_t from = at > kStepRows ? at - kStepRows : 0;
        const auto begins = [&](size_t i) { return t_.slots[i].fetch - t_.slots[i].thrown; };
        u64 first = 0, end = 0;
        for (size_t i = at; i-- > from;) {
            if (!t_.slots[i].fetch) continue;
            end = std::max(end, t_.slots[i].write);
            first = begins(i);
        }
        if (end + 1 > first + kCycles) first = end + 1 - kCycles;
        p.push_back(heading("Steps", end ? "cycles " + number(first) + " to " + number(end) + "; lower case waits, " + kThrown + " thrown away" : ""));
        for (size_t i = from; i < from + kStepRows; ++i) {
            Row r;
            if (i < at) {
                const RvStep& s = c_.steps()[i];
                const RvSlot& o = t_.slots[i];
                const u32 n = static_cast<u32>(i);
                r.put(std::string(number(i + 1).size() < 4 ? 4 - number(i + 1).size() : 0, ' ') + number(i + 1) + " ", RvPage::kQuiet, RvPage::Spot::kStep, n);
                r.put(cut(said_short(s), kStepCells), i + 1 == at ? RvPage::kHere : RvPage::kPlain, RvPage::Spot::kStep, n);
                r.to(5 + kStepCells + 1);
                for (u64 cycle = first; o.fetch && cycle <= o.write; ++cycle) {
                    if (cycle < o.fetch - o.thrown) r.put(" ");
                    else if (cycle < o.fetch) r.put(kThrown, RvPage::kBad);
                    else stage(&r, o, cycle);
                }
            }
            p.push_back(std::move(r));
        }
        return p;
    }
    static void stage(Row* r, const RvSlot& o, u64 cycle) {
        const auto one = [&](char c, u64 since, u8 waits) { r->put(std::string(1, cycle == since ? c : static_cast<char>(c - 'A' + 'a')), cycle == since ? RvPage::kPlain : waits); };
        if (cycle >= o.write) r->put("W");
        else if (cycle >= o.memory) r->put("M");
        else if (cycle >= o.execute) one('E', o.execute, RvPage::kChanged);
        else if (cycle >= o.decode) one('D', o.decode, RvPage::kBad);
        else one('F', o.fetch, RvPage::kBad);
    }
    std::string said_short(const RvStep& s) const {
        if (s.kind != RvStep::kByHand) return c_.text(s.word, s.pc);
        return "set " + (s.wrote ? std::string(rv_register(s.wrote)) : s.size ? hex_u64(s.addr) : "pc") + " by hand";
    }

    Pane stack_and_memory() const {
        Pane p;
        const u32 sp = c_.reg(2);
        p.push_back(heading("Stack", "from sp up"));
        for (u32 i = 0; i < kStackRows; ++i) {
            Row r;
            const u32 at = sp + i * 4;
            if (sp % 4 || sp > kRvMemory) {
                if (!i) r.put("sp is " + hex_u64(sp) + ": no place for a stack", RvPage::kBad);
            } else if (at < kRvMemory) {
                std::string where = i ? "sp+" + number(i * 4) : "sp";
                where.resize(7, ' ');
                r.put(where, RvPage::kQuiet).put(hex_u64(at) + "  ", RvPage::kQuiet, RvPage::Spot::kWord, at);
                word(&r, at);
                const std::string name = c_.program().label(c_.word(at));
                const i32 v = static_cast<i32>(c_.word(at));
                r.put(name.empty() ? "  " + std::to_string(v) : "  " + cut(name, 16), RvPage::kQuiet);
            } else if (!i) {
                r.put("empty: sp is at its top, " + hex_u64(kRvMemory), RvPage::kQuiet);
            }
            p.push_back(std::move(r));
        }
        p.emplace_back();
        p.push_back(heading("Memory", c_.program().label(v_.memory)));
        for (u32 i = 0; i < kMemoryRows; ++i) {
            Row r;
            const u32 at = v_.memory + i * 16;
            if (at < kRvMemory) {
                r.put(hex_u64(at, 4) + " ", RvPage::kQuiet);
                std::string letters;
                for (u32 k = 0; k < 4; ++k) {
                    r.put(" ");
                    word(&r, at + k * 4);
                }
                for (u32 k = 0; k < 16; ++k) {
                    const char ch = static_cast<char>(c_.byte(at + k));
                    letters += ch >= ' ' && ch < 0x7f ? ch : '.';
                }
                r.put(" " + letters, RvPage::kQuiet);
            }
            p.push_back(std::move(r));
        }
        return p;
    }
    void word(Row* r, u32 at) const {
        const u32 v = c_.word(at);
        const bool touched = last_ && last_->size && last_->addr / 4 == at / 4;
        r->put(hex8(v), touched ? last_->kind == RvStep::kLoad ? RvPage::kHere : RvPage::kChanged : v ? RvPage::kPlain : RvPage::kQuiet, RvPage::Spot::kWord, at);
    }

    // What the last step did, needed and waited for.
    Pane said() const {
        Pane p;
        const size_t at = c_.at();
        p.push_back(heading("The last step", at ? number(at) + ", " + cut(said_short(*last_), kStepCells + 8) : "none yet: s takes one"));
        const auto line = [&](const std::string& s, u8 style = RvPage::kPlain) { p.emplace_back().put("  " + (v_.wide ? cut(s, kLeft - 2) : s), style); };
        if (last_) {
            const RvStep& s = *last_;
            const RvSlot& o = t_.slots[at - 1];
            if (s.size) {
                const std::string what = count(s.size, "byte") + " at " + hex_u64(s.addr);
                if (s.kind == RvStep::kLoad) line("loaded " + what + ": " + hex_u64(s.mem_now));
                else line((s.kind == RvStep::kByHand ? "set " : "stored ") + what + ": " + hex_u64(s.mem_was) + " is now " + hex_u64(s.mem_now));
            }
            if (s.wrote) line(std::string(rv_register(s.wrote)) + ": " + hex_u64(s.was) + " is now " + hex_u64(s.now), RvPage::kChanged);
            if (s.kind == RvStep::kJump || s.kind == RvStep::kJumpTo || (s.kind == RvStep::kBranch && s.taken) || (s.kind == RvStep::kByHand && s.next != s.pc)) {
                const std::string name = c_.program().label(s.next);
                line("goes on at " + hex_u64(s.next) + (name.empty() ? "" : ", " + name));
            }
            if (s.custom) line("by the model in " + std::string(kInsnFile) + (o.busy ? ", " + count(s.cycles, "cycle") + " long" : ""));
            for (size_t k = 0; k < o.needs.size(); ++k) {
                const RvNeed& n = o.needs[k];
                if (!n.reg || std::ranges::any_of(o.needs.begin(), o.needs.begin() + static_cast<std::ptrdiff_t>(k), [&](const RvNeed& m) { return m.reg == n.reg; })) continue;
                std::string l(rv_register(n.reg));
                if (n.step < 0) {
                    line(l + " as it was: no step before this wrote it");
                    continue;
                }
                l += " from step " + number(static_cast<u64>(n.step) + 1);
                switch (n.from) {
                    case RvNeed::kRegisters: l += ", in the registers by now"; break;
                    case RvNeed::kExecute: l += "'s execute stage, forwarded"; break;
                    case RvNeed::kMemory: l += "'s memory stage, forwarded"; break;
                }
                if (n.waited) l += ": waits " + count(n.waited, "cycle");
                line(l, n.waited ? RvPage::kBad : RvPage::kPlain);
            }
            if (s.kind == RvStep::kBranch) {
                const std::string went = s.taken ? "taken" : "not taken";
                if (!o.guessed) line("a branch, " + went + ": 2 cycles waited for it", RvPage::kBad);
                else if (o.wrong) line("guessed " + std::string(o.guess ? "taken" : "not taken") + ", wrongly: 2 fetches thrown away", RvPage::kBad);
                else line("guessed " + went + ", rightly" + (s.taken ? ": 1 fetch thrown away" : ""));
            }
            if (s.kind == RvStep::kJump) line("a jump: 1 fetch thrown away");
            if (s.kind == RvStep::kJumpTo) line("a jump to a register: 2 fetches thrown away");
        }
        p.resize(std::max<size_t>(p.size(), kSaidRows));
        return p;
    }

    Pane encoding() const {
        Pane p;
        if (!last_ || last_->kind == RvStep::kByHand) return Pane(1);
        const u32 w = last_->word;
        p.push_back(heading("Its word", hex8(w)));
        if (const CustomInsn* c = c_.custom(w)) {
            p.emplace_back().put("  " + c->encoding);
            if (!c->model.gives.empty()) p.emplace_back().put("  gives " + c->model.gives);
            if (!c->says.empty()) p.emplace_back().put("  " + cut(c->says, 60), RvPage::kQuiet);
            return p;
        }
        for (const std::string& r : field_rows(rv_fields(w), w)) p.emplace_back().put("  " + r);
        return p;
    }

    const RvCore& c_;
    const RvTiming& t_;
    const RvView& v_;
    const RvStep* last_ = nullptr;
    ViewText text_;
    RvPage out_;
    u32 line_ = 0;
};

}  // namespace

const RvPage::Spot* RvPage::at(u32 line, u32 byte) const {
    const auto it = std::ranges::find_if(spots, [&](const Spot& s) { return s.line == line && byte >= s.from && byte < s.to; });
    return it == spots.end() ? nullptr : &*it;
}

u32 rv_memory_follow(const RvCore& core, u32 from) {
    if (!core.at()) return from;
    const RvStep& s = core.steps()[core.at() - 1];
    if (!s.size || (s.addr >= from && s.addr < from + kMemoryRows * 16)) return from;
    if (const u32 sp = core.reg(2); s.addr >= sp && s.addr < sp + kStackRows * 4) return from;
    return s.addr & ~15u;
}

RvPage rv_page(const RvCore& core, const RvTiming& timing, const RvView& view) { return Page(core, timing, view).run(); }

RvPage rv_faults_page(const RvProgram& p, const std::string& name) {
    RvPage out;
    ViewText t;
    u32 line = 0;
    const auto end = [&] { t.end(), ++line; };
    t.put(name, RvPage::kHere), t.put("  on the " + std::string(kRvModel), RvPage::kQuiet), end();
    end();
    t.put("It does not assemble as RV32I (Enter goes to the line, r tries again):", RvPage::kBad), end();
    for (const RvFault& f : p.faults) {
        const std::string l = "  line " + number(f.line) + "  " + f.says;
        out.spots.push_back({RvPage::Spot::kInsn, line, 0, static_cast<u32>(l.size()) + 1, f.line});
        t.put(l), end();
    }
    out.text = std::move(t.text), out.off = std::move(t.off), out.style = std::move(t.style);
    return out;
}

const char* const kRvExample = R"(# The largest number of a list, found by a function.
# s takes a step in the tab beside this, r puts a changed program in.
        .data
list:   .word   3, 41, 7, 26, 15
most:   .word   0

        .text
main:
        addi    sp, sp, -16
        sw      ra, 12(sp)
        la      a0, list
        li      a1, 5
        call    largest
        la      t0, most
        sw      a0, 0(t0)
        lw      ra, 12(sp)
        addi    sp, sp, 16
        ret

# a0: the list, a1: how many it has. The largest in a0.
largest:
        lw      t0, 0(a0)
loop:
        addi    a1, a1, -1
        beqz    a1, done
        addi    a0, a0, 4
        lw      t1, 0(a0)
        ble     t1, t0, loop
        mv      t0, t1
        j       loop
done:
        mv      a0, t0
        ret
)";

}  // namespace blit
