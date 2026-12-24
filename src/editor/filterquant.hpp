#pragma once
// A digital filter's coefficients rounded to a number format
// (numformat.hpp), for a chip or a program: the filter as one transfer
// function or as second-order sections, each section scaled so that its
// output stays within 1, its coefficients kept with a power of two of
// their own; whether the rounded one is still stable, and its response
// before and after. The options are one line of words:
//
//     format=Q1.15 as=c form=sections scale=peak shift=auto round=nearest name=lowpass
//
// Pure. filterread.hpp has the filters MATLAB and SciPy give, filterwrite.hpp
// the rounded ones as C, Verilog and VHDL; appfilter.cpp asks and shows.
#include <complex>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "numformat.hpp"

namespace blit {

// One transfer function: sum(b[k] z^-k) / (1 + sum(a[k] z^-(k+1))): the a
// the output's earlier values are taken off by, as MATLAB and SciPy have
// them, without the 1 they start with (none: no feedback).
struct FilterSection {
    std::vector<double> b, a;
};

struct Filter {
    std::string name;  // the variable it came from
    double fs = 0;     // samples a second (0: not known)
    std::vector<FilterSection> sections;  // one after the other
    bool fir() const;     // no feedback in any
    size_t order() const;  // the most delays, all sections' added up
};

// The filter as one section (its sections multiplied out), and as sections
// of second order at most: the poles and zeros of each found, each pole
// with the zeros nearest it, those nearest the unit circle last. False, and
// why: it cannot be split so that the parts still make the whole.
Filter filter_joined(const Filter& f);
bool filter_split(const Filter& f, Filter* out, std::string* why);
// The sections of these zeros and poles, by k. False: a complex one is
// there without its conjugate, or there are more zeros than poles.
bool filter_from_zeros(const std::vector<std::complex<double>>& zeros, const std::vector<std::complex<double>>& poles, double k, Filter* out);

// The distance from 0 of the pole furthest from it (0: none). The filter is
// stable below 1.
double filter_radius(const Filter& f);

enum class FilterAs : u8 { kC, kVerilog, kVhdl };

struct FilterAsk {
    NumFormat format{NumFormat::kSigned, 16, 15};
    FilterAs as = FilterAs::kC;
    enum Form : u8 { kAsIs, kSections, kDirect } form = kAsIs;  // (as it is: its own sections; one of a higher order is split)
    bool peak = true;    // each section's output scaled to a peak of 1
    bool shift = true;   // a power of two for each section's b and a, so that they fill the format
    NumRound round = NumRound::kNearest;
    std::string name;
    std::string text() const;
};
// The words read over what `out` has. False, and why.
bool filter_ask_parse(std::string_view line, FilterAsk* out, std::string* why);
// A name that C, Verilog and VHDL all take, made of a variable's.
std::string filter_name(std::string_view from);

// A section as it is written: whole numbers (or a float's bits), each the
// coefficient / 2^shift in the format.
struct QuantSection {
    std::vector<u64> b, a;
    int b_shift = 0, a_shift = 0;
};

struct QuantFilter {
    FilterAsk ask;
    Filter before;  // in the form and the scale asked for, not rounded
    Filter after;   // what the numbers written stand for
    std::vector<QuantSection> sections;
    size_t clipped = 0;  // coefficients that did not fit in the format
    double radius_before = 0, radius_after = 0;
    bool unstable() const { return radius_after >= 1; }
    bool broken() const { return unstable() && radius_before < 1; }  // (by the rounding)
};
bool filter_quantize(const Filter& f, const FilterAsk& ask, QuantFilter* out, std::string* why);

// The response of both, at frequencies from 0 to half the sample rate, close
// together where a pole or a zero is.
struct FilterResponse {
    bool hertz = false;          // the frequencies in Hz (else 1 is half the sample rate)
    std::vector<double> at;
    std::vector<double> before, after;  // dB; 160 dB below the peak and less is all that
    double off = 0, off_at = 0;  // the most the two differ within 3 dB of the peak, and where
    bool silent = false;         // the rounded one passes nothing
};
FilterResponse filter_response(const QuantFilter& q);

// In a sentence: what it became, how far off it is, and what is wrong with
// it (*bad: something is).
std::string filter_said(const QuantFilter& q, const FilterResponse& r, bool* bad);

}  // namespace blit
