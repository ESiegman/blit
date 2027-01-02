#include "rvcore.hpp"

#include <algorithm>
#include <utility>

#include "calc.hpp"
#include "custominsn.hpp"
#include "rvinsn.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u16 kRiscv = 243;  // (an ELF's e_machine)

i32 as_signed(u32 v) { return static_cast<i32>(v); }

u32 alu(const std::string_view name, u32 a, u32 b) {
    if (name == "add" || name == "addi") return a + b;
    if (name == "sub") return a - b;
    if (name == "sll" || name == "slli") return a << (b & 31);
    if (name == "slt" || name == "slti") return as_signed(a) < as_signed(b);
    if (name == "sltu" || name == "sltiu") return a < b;
    if (name == "xor" || name == "xori") return a ^ b;
    if (name == "srl" || name == "srli") return a >> (b & 31);
    if (name == "sra" || name == "srai") return static_cast<u32>(as_signed(a) >> (b & 31));
    if (name == "or" || name == "ori") return a | b;
    return a & b;  // and, andi
}

bool branches(const std::string_view name, u32 a, u32 b) {
    if (name == "beq") return a == b;
    if (name == "bne") return a != b;
    if (name == "blt") return as_signed(a) < as_signed(b);
    if (name == "bge") return as_signed(a) >= as_signed(b);
    if (name == "bltu") return a < b;
    return a >= b;  // bgeu
}

u32 size_of(const std::string_view name) { return name[1] == 'b' ? 1 : name[1] == 'h' ? 2 : 4; }

}  // namespace

void RvCore::load(RvProgram program, std::shared_ptr<const InsnBook> book) {
    program_ = std::move(program), book_ = std::move(book);
    reset();
}

void RvCore::reset() {
    regs_ = {};
    regs_[2] = kRvMemory;
    pc_ = program_.entry;
    memory_.assign(kRvMemory, '\0');
    memory_.replace(kRvText, program_.text.size(), program_.text);
    memory_.replace(kRvData, program_.data.size(), program_.data);
    steps_.clear();
    at_ = 0;
    stop_ = kGoing, why_.clear();
}

u32 RvCore::word(u32 addr) const {
    u32 v = 0;
    for (u32 i = 0; i < 4; ++i) v |= static_cast<u32>(byte(addr + i)) << (8 * i);
    return v;
}

void RvCore::poke(u32 addr, u32 size, u32 value) {
    for (u32 i = 0; i < size; ++i) memory_[addr + i] = static_cast<char>(value >> (8 * i) & 0xff);
}

const CustomInsn* RvCore::custom(u32 word) const { return book_ && !rv_read(word).op ? book_->find(kRiscv, word, 32) : nullptr; }

std::string RvCore::text(u32 word, u32 pc) const {
    if (const CustomInsn* c = custom(word)) return c->text(word, pc);
    return rv_text(word, pc, [&](u32 at) { return program_.label(at); });
}

bool RvCore::stops(Stop how, std::string why) { return stop_ = how, why_ = std::move(why), false; }

bool RvCore::access(u32 addr, u32 size, const char* what) {
    const std::string of = std::string(what) + " " + std::to_string(size) + (size == 1 ? " byte at " : " bytes at ") + hex_u64(addr);
    if (addr >= kRvMemory || addr + size > kRvMemory) return stops(kHalted, of + ": the memory ends at " + hex_u64(kRvMemory));
    if (addr % size) return stops(kHalted, of + ": this core does only aligned ones, at a multiple of " + std::to_string(size));
    if (*what == 's' && addr < kRvData && addr + size > kRvText) return stops(kHalted, of + ": the program's own instructions are there");
    return true;
}

// A custom instruction's result, by the project's model of it.
bool RvCore::model(const CustomInsn& c, RvStep* s) {
    if (!c.model.there) return stops(kHalted, c.name + " at " + hex_u64(pc_) + " has no \"model\" that works in " + std::string(kInsnFile) + ": what it does is not known");
    CalcScope scope;
    std::vector<std::pair<std::string, CalcValue>> names;
    size_t read = 0;
    const InsnOperand* to = nullptr;
    for (const InsnOperand& o : c.operands) {
        i64 v = o.value(s->word);
        if (o.kind == InsnOperand::kRegister) {
            if (o.file != "x") return stops(kHalted, c.name + " uses a register of " + o.file + ", which this core has none of");
            const u32 n = static_cast<u32>(o.bits_of(s->word));
            if (o.written) to = &o;
            if (!o.read) continue;
            if (read < s->reads.size()) s->reads[read++] = static_cast<u8>(n);
            v = as_signed(regs_[n]);
            names.emplace_back(o.name + "_u", CalcValue{false, static_cast<i64>(regs_[n]), 0});
        }
        names.emplace_back(o.name, CalcValue{false, v, 0});
    }
    names.emplace_back("pc", CalcValue{false, static_cast<i64>(pc_), 0});
    for (const auto& [n, v] : names) scope.names.emplace_back(n, v);
    s->cycles = c.model.cycles;
    s->custom = true;
    if (!to) return true;
    CalcValue v;
    std::string why;
    if (!calc_eval(c.model.gives, &v, &why, &scope)) return stops(kHalted, c.name + "'s model, \"" + c.model.gives + "\": " + why);
    if (v.is_float) return stops(kHalted, c.name + "'s model, \"" + c.model.gives + "\", gives no integer");
    s->wrote = static_cast<u8>(to->bits_of(s->word)), s->now = static_cast<u32>(v.i);
    return true;
}

bool RvCore::make(RvStep* s) {
    const u32 end = kRvText + static_cast<u32>(program_.text.size());
    if (pc_ == 0 && at_) return stops(kEnded, "The program has returned: a0 is " + std::to_string(as_signed(regs_[10])));
    if (pc_ % 4) return stops(kHalted, "pc is " + hex_u64(pc_) + ": an instruction's address is a multiple of 4");
    if (pc_ < kRvText || pc_ >= end) return stops(kHalted, "There is no instruction at " + hex_u64(pc_) + ": the program's are from " + hex_u64(kRvText) + " to " + hex_u64(end - 4));
    s->pc = pc_, s->word = word(pc_), s->next = pc_ + 4;
    const RvInsn i = rv_read(s->word);
    if (!i.op) {
        const CustomInsn* c = custom(s->word);
        if (!c) return stops(kHalted, "Not RV32I: " + hex_u64(s->word, 8) + " is " + rv_unknown(s->word));
        if (!model(*c, s)) return false;
    } else {
        if (i.reads_rs1()) s->reads[0] = i.rs1;
        if (i.reads_rs2()) s->reads[1] = i.rs2;
        const u32 a = regs_[i.rs1], b = regs_[i.rs2], imm = static_cast<u32>(i.imm);
        const std::string_view name = i.op->name;
        s->wrote = i.rd;
        switch (i.op->does) {
            case RvDoes::kAlu: s->now = name == "lui" ? imm : name == "auipc" ? pc_ + imm : alu(name, a, i.reads_rs2() ? b : imm); break;
            case RvDoes::kLoad: {
                s->kind = RvStep::kLoad, s->addr = a + imm, s->size = static_cast<u8>(size_of(name));
                if (!access(s->addr, s->size, "load")) return false;
                const u32 v = word(s->addr), away = 32 - 8 * s->size;
                s->mem_was = s->mem_now = v << away >> away;
                s->now = name.ends_with('u') ? s->mem_now : static_cast<u32>(as_signed(v << away) >> away);
                break;
            }
            case RvDoes::kStore: {
                s->kind = RvStep::kStore, s->addr = a + imm, s->size = static_cast<u8>(size_of(name));
                if (!access(s->addr, s->size, "store")) return false;
                const u32 away = 32 - 8 * s->size;
                s->mem_was = word(s->addr) << away >> away, s->mem_now = b << away >> away;
                break;
            }
            case RvDoes::kBranch:
                s->kind = RvStep::kBranch, s->taken = branches(name, a, b), s->backward = i.imm < 0;
                if (s->taken) s->next = pc_ + imm;
                break;
            case RvDoes::kJump: s->kind = RvStep::kJump, s->now = pc_ + 4, s->next = pc_ + imm; break;
            case RvDoes::kJumpTo: s->kind = RvStep::kJumpTo, s->now = pc_ + 4, s->next = (a + imm) & ~1u; break;
            case RvDoes::kFence: break;
            case RvDoes::kCall: return stops(kEnded, "ecall: the program asks its environment (a7 is " + std::to_string(as_signed(regs_[17])) + ", a0 is " + std::to_string(as_signed(regs_[10])) + "), and this core has none");
            case RvDoes::kBreak: return stops(kEnded, "ebreak: the program stops here");
        }
        if (s->next == pc_) return stops(kEnded, "The program stays here: it jumps to itself");
    }
    if (!s->wrote) s->now = 0;  // (x0 is 0, whatever is written to it)
    s->was = regs_[s->wrote];
    return true;
}

void RvCore::take(const RvStep& s, bool forward) {
    if (s.wrote) regs_[s.wrote] = forward ? s.now : s.was;
    if (s.size && s.kind != RvStep::kLoad) poke(s.addr, s.size, forward ? s.mem_now : s.mem_was);
    pc_ = forward ? s.next : s.pc;
}

bool RvCore::step() {
    if (at_ == steps_.size()) {
        if (stop_ != kGoing) return false;
        if (at_ >= kRvMostSteps) return stops(kHalted, std::to_string(kRvMostSteps) + " steps are kept, and no more are taken: reset it, or go back");
        RvStep s;
        if (!make(&s)) return false;
        steps_.push_back(s);
    }
    take(steps_[at_++], true);
    return true;
}

bool RvCore::back() {
    if (!at_) return false;
    stop_ = kGoing, why_.clear();
    take(steps_[--at_], false);
    return true;
}

void RvCore::seek(size_t n) {
    n = std::min(n, steps_.size());
    while (at_ > n) (void)back();
    while (at_ < n) (void)step();
}

void RvCore::run(const u32* until) {
    while (step())
        if (until && pc_ == *until) return;
}

// ---------------------------------------------------------------- by hand

void RvCore::by_hand(RvStep s) {
    steps_.resize(at_);
    stop_ = kGoing, why_.clear();
    s.kind = RvStep::kByHand, s.pc = pc_;
    steps_.push_back(s);
    take(steps_[at_++], true);
}

bool RvCore::set_register(u32 n, u32 value, std::string* why) {
    if (!n || n > 31) return *why = "x0 is always 0", false;
    RvStep s;
    s.wrote = static_cast<u8>(n), s.was = regs_[n], s.now = value, s.next = pc_;
    return by_hand(s), true;
}

bool RvCore::set_word(u32 addr, u32 value, std::string* why) {
    if (addr % 4) return *why = hex_u64(addr) + " is not a word's address: a multiple of 4", false;
    if (addr >= kRvMemory) return *why = "the memory ends at " + hex_u64(kRvMemory), false;
    RvStep s;
    s.addr = addr, s.size = 4, s.mem_was = word(addr), s.mem_now = value, s.next = pc_;
    return by_hand(s), true;
}

bool RvCore::set_pc(u32 at, std::string* why) {
    if (at % 4) return *why = "an instruction's address is a multiple of 4", false;
    if (at < kRvText || at >= kRvText + program_.text.size()) return *why = "the program has no instruction at " + hex_u64(at), false;
    RvStep s;
    s.next = at;
    return by_hand(s), true;
}

bool RvCore::set(std::string_view typed, std::string* why) {
    const size_t is = typed.find('=');
    if (is == std::string_view::npos) return *why = "what to set, and its value: a0 = 5, 0x4000 = 7 or pc = main", false;
    const std::string_view what = str_trim(typed.substr(0, is)), to = str_trim(typed.substr(is + 1));
    i64 v = 0, at = 0;
    if (!rv_value(to, program_, &v, why)) return false;
    if (v < -(i64{1} << 31) || v >= i64{1} << 32) return *why = std::string(to) + " has more than 32 bits", false;
    const u32 value = static_cast<u32>(v);
    if (const int r = rv_register_of(what); r >= 0) return set_register(static_cast<u32>(r), value, why);
    if (what == "pc") return set_pc(value, why);
    if (!rv_value(what, program_, &at, why)) return *why = "\"" + std::string(what) + "\" is no register, address or label", false;
    if (at < 0 || at >= kRvMemory) return *why = "the memory ends at " + hex_u64(kRvMemory), false;
    return set_word(static_cast<u32>(at), value, why);
}

}  // namespace blit
