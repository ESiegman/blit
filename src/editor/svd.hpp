#pragma once
// A chip's peripherals from its CMSIS-SVD file: each peripheral's base
// address and registers, each register's offset, size, access and fields,
// each field's bits and named values. derivedFrom (a peripheral, register
// or field like another), dim arrays (TIM%s, ARR[%s]) and clusters are
// expanded as the file says. Read once; nothing here reads the chip.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct SvdValue {
    std::string name, description;
    u64 value = 0;
};

struct SvdField {
    std::string name, description;
    u32 lsb = 0, width = 1;
    std::string access;  // its own, where it says ("" its register's)
    std::string modified;  // modifiedWriteValues: "oneToClear", "zeroToSet", ... ("" a plain write; its register's when it says none)
    std::vector<SvdValue> values;  // its named values (enumeratedValues), if any
    u64 mask() const { return (width >= 64 ? ~u64{0} : (u64{1} << width) - 1) << lsb; }
};

struct SvdRegister {
    std::string name, description;
    u64 address = 0;  // (the peripheral's base and its offset: where it is)
    u32 size = 32;    // bits
    std::string access;   // "read-only", "read-write", ...
    bool read_clears = false;  // (its readAction, or known to: reading it changes it, so it is not read unasked)
    bool read_changes = false;  // (the file itself says that a read changes it)
    std::string modified;  // modifiedWriteValues, for its fields that say none
    u64 reset = 0;  // resetValue
    u64 reset_mask = 0;  // (the bits of it that are said: resetMask, or the fields that have one; 0: it is not said)
    u64 key = 0, key_mask = 0;  // (a key its writes carry in those bits, as AIRCR's VECTKEY: none in an SVD's)
    std::vector<SvdField> fields;
};

struct SvdPeripheral {
    std::string name, description, group;
    u64 base = 0;
    std::vector<SvdRegister> registers;
};

struct SvdInterrupt {
    std::string name, description;
    u32 value = 0;  // (its number: NVIC's line, 0 the first after the core's own)
};

struct Svd {
    std::string device, cpu;  // (cpu: its <cpu><name>, "CM4", "CM33", ...)
    u32 nvic_bits = 0;  // (<cpu><nvicPrioBits>: 0 where it says none)
    std::vector<SvdPeripheral> peripherals;
    std::vector<SvdInterrupt> interrupts;  // (by number, each once)
    const SvdPeripheral* peripheral(std::string_view name) const;
    const SvdRegister* reg(std::string_view peripheral, std::string_view reg) const;
    const SvdInterrupt* interrupt(u32 n) const;
};

// The SVD's text read; false, with why, if it is no SVD (or one too large
// to be real: a dim of millions). Registers whose read changes them that
// the file does not mark (a UART's DR: svd_mark_reads_change) are marked.
bool svd_read(std::string_view xml, Svd* out, std::string* why);
// Registers whose read changes what they hold (a UART's received byte, an
// ADC's conversion, a FIFO's word), which vendors' SVDs leave unmarked,
// marked read_clears (not read unasked); and `more`, "USART2.DR", those a
// board names (run.json's "svd": {"no_read": [...]}).
void svd_mark_reads_change(Svd* svd, const std::vector<std::string>& more);

// How many 32-bit words from the one a register is in are read for it, and
// its value in them (-1 in a word: it could not be read; -1: so is the
// register): a byte's or a half's of its word, a 64-bit one's both.
inline u32 svd_words(u32 size) { return size > 32 ? 2 : 1; }
i64 svd_words_value(const std::vector<i64>& words, u64 address, u32 size);

// A field's value in a register's, and its name where it has one ("Output").
u64 svd_field_value(const SvdField& f, u64 reg);
std::string svd_value_name(const SvdField& f, u64 value);
// What a register is after a reset, as its row says it after the value:
// "(reset 0xa8000000)", with the bits that are said where not all are; a
// field's, "(reset 0x2 Alternate)", only where `now` differs from it. Empty
// where the file does not say. `number` writes a value of that many bits.
std::string svd_reset_words(const SvdRegister& r, const std::function<std::string(u64, u32)>& number);
std::string svd_reset_words(const SvdRegister& r, const SvdField& f, u64 now, const std::function<std::string(u64, u32)>& number);

// Writing: whether a register (or one of its fields: null for the whole)
// can be written, or why not; and the value a field's write puts in the
// register, from what it holds now: read-modify-write, but with the bits
// of the other fields whose write is not plain (a 1 that clears, a 0 that
// sets...) given the value that leaves them as they are.
bool svd_writable(const SvdRegister& r, const SvdField* f, std::string* why);
u64 svd_field_write(const SvdRegister& r, const SvdField& f, u64 now, u64 value);

}  // namespace blit
