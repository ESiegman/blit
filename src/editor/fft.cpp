// The Fourier transform a spectrum is made with (fft.hpp).
#include "fft.hpp"

#include <cmath>
#include <numbers>
#include <utility>

namespace blit {

Fft::Fft(u64 n) : n_(n), w_(n / 2) {
    for (u64 k = 0; k < n / 2; ++k) w_[k] = std::polar(1.0, -2 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(n));
}

void Fft::run(std::complex<double>* x) const {
    for (u64 i = 1, j = 0; i < n_; ++i) {
        u64 bit = n_ >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    for (u64 len = 2, step = n_ / 2; len <= n_; len <<= 1, step >>= 1)
        for (u64 i = 0; i < n_; i += len)
            for (u64 j = 0; j < len / 2; ++j) {
                const std::complex<double> u = x[i + j], a = x[i + j + len / 2], w = w_[j * step];
                // (Multiplied out: the operator looks for infinities at each one.)
                const std::complex<double> v(a.real() * w.real() - a.imag() * w.imag(), a.real() * w.imag() + a.imag() * w.real());
                x[i + j] = u + v;
                x[i + j + len / 2] = u - v;
            }
}

}  // namespace blit
