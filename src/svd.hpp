#pragma once
// A chip's peripherals from its CMSIS-SVD file: each peripheral's base
// address and registers, each register's offset, size, access and fields,
// each field's bits and named values. derivedFrom (a peripheral, register
// or field like another), dim arrays (TIM%s, ARR[%s]) and clusters are
// expanded as the file says. Read once; nothing here reads the chip.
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
    std::vector<SvdValue> values;  // its named values (enumeratedValues), if any
};

struct SvdRegister {
    std::string name, description;
    u64 address = 0;  // (the peripheral's base and its offset: where it is)
    u32 size = 32;    // bits
    std::string access;   // "read-only", "read-write", ...
    bool read_clears = false;  // (its readAction: reading it changes it, so it is not read unasked)
    std::vector<SvdField> fields;
};

struct SvdPeripheral {
    std::string name, description, group;
    u64 base = 0;
    std::vector<SvdRegister> registers;
};

struct Svd {
    std::string device;
    std::vector<SvdPeripheral> peripherals;
    const SvdPeripheral* peripheral(std::string_view name) const;
    const SvdRegister* reg(std::string_view peripheral, std::string_view reg) const;
};

// The SVD's text read; false, with why, if it is no SVD.
bool svd_read(std::string_view xml, Svd* out, std::string* why);

// A field's value in a register's, and its name where it has one ("Output").
u64 svd_field_value(const SvdField& f, u64 reg);
std::string svd_value_name(const SvdField& f, u64 value);

}  // namespace blit
