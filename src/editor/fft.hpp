#pragma once
// The Fourier transform a spectrum is made with (a wave's, a tone's, an
// audio file's): radix 2, in place, its factors worked out once for a size.
#include <complex>
#include <vector>

#include "common.hpp"

namespace blit {

class Fft {
public:
    explicit Fft(u64 n);  // n: a power of two
    void run(std::complex<double>* x) const;  // (n of them)
    u64 size() const { return n_; }

private:
    u64 n_;
    std::vector<std::complex<double>> w_;  // (the n / 2 factors)
};

}  // namespace blit
