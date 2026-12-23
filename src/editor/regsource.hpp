#pragma once
// A chip's registers as source code names them: which of an SVD's registers
// a line reads or writes, and which of their fields it names. The ways
// vendors' headers and languages spell a register are rows of a table
// (kSpellings, regsource.cpp): CMSIS's "GPIOA->ODR", the Pico SDK's
// "sio_hw->gpio_out", GigaDevice's "GPIO_OCTL(GPIOA)", SiFive's
// "GPIO_REG(GPIO_OUTPUT_VAL)", ESP-IDF's "GPIO_OUT_REG", LiteX's
// "leds_out_write(1)", Rust's "dp.GPIOA.odr". A project's own macros are
// expanded first (LED_PORT, a "(*(volatile uint32_t *)(BASE + 0x08))"), so
// that a header of any make is followed to the register's address.
// A register's address given to an accessor (Xil_Out32, writel) is found the
// same way (kAccessors). Its value put into words, only the fields that say
// something. The other way round, every line of a project's firmware that
// names a register (reg_hits). Knows no window, no debugger and no file:
// text in, data out.
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "livewatch.hpp"
#include "svd.hpp"

namespace blit {

// A C macro: what it stands for, and its parameters where it takes any.
struct RegMacro {
    bool call = false;  // (it is used as NAME(...))
    std::vector<std::string> params;
    std::string body;
};
using RegMacros = std::map<std::string, RegMacro, std::less<>>;
// The macros a C or C++ text defines, added to `out` (a later one of a name
// takes the earlier's place), and the files it includes ("" ones and <> ones).
void reg_macros(std::string_view text, RegMacros* out, std::vector<std::string>* includes = nullptr);

// A piece of a line: a name, a number, or a mark ("->", "::", "<<", else
// one character); where it is in the line (a macro's pieces: where the
// macro's name is). Comments and strings are left out.
struct RegToken {
    std::string text;
    u32 begin = 0, end = 0;
    bool name() const { return (text[0] >= 'a' && text[0] <= 'z') || (text[0] >= 'A' && text[0] <= 'Z') || text[0] == '_'; }
    bool number() const { return text[0] >= '0' && text[0] <= '9'; }
};
std::vector<RegToken> reg_tokens(std::string_view line);
// The same with the macros' values in their places, macros in macros too.
std::vector<RegToken> reg_expanded(const std::vector<RegToken>& tokens, const RegMacros& macros);
// A C or Rust number: 0x40020014UL, 1_000.
std::optional<u64> reg_number(std::string_view text);
// Whether a function reads or writes the register whose address it is given (Xil_Out32, writel).
bool reg_accessor(std::string_view name);

// A register a line names.
struct RegUse {
    u32 begin = 0, end = 0;  // where, in the line's bytes
    const SvdPeripheral* peripheral = nullptr;
    const SvdRegister* reg = nullptr;
    std::vector<const SvdField*> fields;  // those the line names (by a macro, a method, a bit shifted), in the register's order
};

class RegIndex {
public:
    explicit RegIndex(std::shared_ptr<const Svd> svd);
    // The registers a line of source names, first to last, each once.
    // `language`: "rust" has the PAC crates' lower-case names; others C's.
    std::vector<RegUse> find(std::string_view line, const RegMacros& macros, std::string_view language = "c") const;
    // The same, and those of a name that is several peripherals' alike
    // (TIMER_CTRL_OFFSET, with timer0 and timer1): the first's.
    std::vector<RegUse> find_alike(std::string_view line, const RegMacros& macros, std::string_view language = "c") const { return find_in(line, macros, language, true); }
    // The register the name at byte `col` of a line stands for, for a jump: as
    // find() has it, or a macro whose value is a register's address, one named
    // for a register's offset, address or field (TIMER_CTRL_EN_MASK), its own
    // #define's name too; else the only register the line names. Where a name
    // may be any of several peripherals alike (TIMER_CTRL_OFFSET, with timer0
    // and timer1) it is the first's.
    std::optional<RegUse> at(std::string_view line, size_t col, const RegMacros& macros, std::string_view language = "c") const;
    // Whether a line names one of these registers (or that of a peripheral
    // alike, where it does not say which); where, in *use.
    bool names(std::string_view line, const RegMacros& macros, std::string_view language, const std::vector<const SvdRegister*>& those, RegUse* use) const;
    // A register by the names an SVD or a manual gives it: "RCC.CSR" is
    // also a file's "RCC.RCC_CSR"; null when the chip has none.
    const SvdRegister* named(std::string_view peripheral, std::string_view reg, const SvdPeripheral** of = nullptr) const;
    const Svd& svd() const { return *svd_; }

private:
    struct At {
        const SvdPeripheral* peripheral = nullptr;
        const SvdRegister* reg = nullptr;
    };
    At look(std::string_view peripheral, std::string_view reg, bool exact, bool family = false) const;
    std::vector<RegUse> find_in(std::string_view line, const RegMacros& macros, std::string_view language, bool family) const;
    std::shared_ptr<const Svd> svd_;
    std::unordered_map<std::string, const SvdPeripheral*> peripherals_;  // (by each name it may go by, upper-case)
    std::unordered_map<const SvdPeripheral*, std::unordered_map<std::string, const SvdRegister*>> regs_;
    std::unordered_map<u64, At> by_address_;
    std::unordered_map<std::string, const SvdPeripheral*> families_;  // ("TIMER": timer0, the first of several)
};

// A project's source, and a line of one that names a register: where its
// name is (lines from 0; bytes), and whether the line is a macro's #define.
struct RegText {
    std::string path, text, language;  // ("c" for C and C++, "rust")
};
struct RegHit {
    std::string path, text;
    u32 line = 0, col = 0, len = 0;
    bool defines = false;
};
// Each of some files with the macros it sees: its own (`own`, where the
// caller has them: one a file), and those of the headers it includes that
// are among the files. False: stopped.
bool reg_each_file(const std::vector<RegText>& files, const std::vector<RegMacros>* own, const std::function<bool()>& stop, const std::function<void(size_t, const RegMacros&)>& with);
// The lines that name one of `those`, each file read with the macros of the
// headers it includes that are among `files`: uses first, then #defines.
std::vector<RegHit> reg_hits(const RegIndex& index, const std::vector<RegText>& files, const std::vector<const SvdRegister*>& those, const std::function<bool()>& stop = {});

// A register's value in words, in pieces, each with what it is for its colour.
struct RegWord {
    enum Kind : u8 { kQuiet, kValue, kChanged };
    std::string text;
    Kind kind = kQuiet;
};
// "ODR = 0x00000020  OD5=1": the fields the line names, else those that
// changed since `before` and those that are not zero, at most `most` of them
// ("+3" says how many more). `before`: its value at the stop before (null:
// not known). `full`: "GPIOA.ODR", where a line has more than one register.
std::vector<RegWord> reg_words(const RegUse& use, u64 value, const u64* before, bool full, size_t most = 4);
std::string reg_name(const RegUse& use, bool full);

// Why a register is not read unasked, "" when it can be: write only, or
// reading it changes it.
std::string reg_unread(const SvdRegister& r);

// The spans that read these registers and nothing else: only registers next
// to each other and of one size are read together, as reading what lies
// between two registers may change it.
std::vector<LiveSpan> reg_spans(const std::vector<const SvdRegister*>& regs, u32 most = 256);
// A register's value from the bytes read (little-endian); false: not among them.
bool reg_from(const std::map<u64, std::string>& got, const SvdRegister& r, u64* value);

}  // namespace blit
