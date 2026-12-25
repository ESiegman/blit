#pragma once
// Virtual signals (WAL's, Klemmer and Große, ASP-DAC 2024): a signal made
// from an expression over a dump's signals, drawn as a row like the
// dump's own, so that a fix can be tried against the waves without
// simulating again ("fixed_fwd = (ex_rd == id_rs1) && ex_we && ex_rd != 0").
//
//   name = expression                 evaluated wherever a signal it reads changes
//   name = expression @ posedge clk   sampled at each rising edge of clk (negedge,
//                                     or @ clk for both), as a register would
//
// A path no Verilog name can be (tb.g[0].q) is written as an escaped one: a
// backslash before it, a space after it.
//
// The expression is the wave tab's f's (hdlexpr.hpp), with prev(sig): the
// signal's value at the sample before. A value read as X or Z makes the
// result X. The result is one bit wide if every value it takes is 0 or 1,
// else as wide as Verilog makes the expression (as the widest signal it reads,
// where only numbers give it none; a select, as many bits). Its lane
// goes into the dump as a variable of a scope "virtual" (wavetabs.cpp, as
// a protocol decoder's do). Knows no window.
#include <stop_token>
#include <string>
#include <string_view>

#include "wave.hpp"
#include "wavedecode.hpp"

namespace blit {

struct HdlBits;  // hdlexpr.hpp

struct WaveVirtual {
    std::string name, expr, clock;
    int edge = 1;  // the clock's: 1 rising, -1 falling, 0 both
};

// "name = expr [@ posedge clk]": false, and why, if it is not one.
bool wave_virtual_parse(std::string_view text, WaveVirtual* out, std::string* why);
std::string wave_virtual_text(const WaveVirtual& v);

// The signal made over the dump (its lock held, shared): false, and why,
// if a name is not one of its signals of bits, or the expression cannot be
// read. `scope`, the scope the names are looked for from first (the chosen
// row's), as f looks. `out` null: only whether it can be made. Asked to
// stop, it gives up ("stopped").
bool wave_virtual_run(const Wave& w, const WaveVirtual& v, const std::string& scope, WaveDecoded* out, std::string* why, const std::stop_token& stop = {});

// A variable's value at its lane's change i, all its bits, with its width and
// range as declared, for an expression: false (the width given all the same) where
// it has none then, or an x or a z in it.
bool wave_bits(const Wave& w, u32 var, u64 i, HdlBits* out);

// A name as f resolves it: a full path, else from `scope` up, else any
// variable whose path ends in it; -1 if none.
i64 wave_resolve(const Wave& w, const std::string& name, const std::string& scope);

// Its names (and its clock's) written whole, as resolved from `scope`, so
// that its line means the same wherever it is read again (its lock held).
void wave_virtual_whole(const Wave& w, WaveVirtual* v, const std::string& scope);

}  // namespace blit
