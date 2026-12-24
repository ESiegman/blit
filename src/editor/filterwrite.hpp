#pragma once
// A rounded filter (filterquant.hpp) as source: a C header of arrays, a
// Verilog header of packed parameters, or a VHDL package. Each says in its
// comments what it is, the sum the numbers go in, and each number's value.
#include <string>
#include <string_view>

#include "filterquant.hpp"

namespace blit {

// `from`: where the filter came from ("sos of design.py"); `said`:
// filter_said's, a warning of it if `bad`. False, and why.
bool filter_write(const QuantFilter& q, std::string_view from, std::string_view said, bool bad, std::string* out, std::string* why);
// The file it goes in ("lowpass.vh"), and that text's language as blit names it.
std::string filter_file(const FilterAsk& ask);
std::string_view filter_language(FilterAs as);

}  // namespace blit
