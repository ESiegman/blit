#include "fir.h"

// A 32-tap FIR filter over a block of samples, its coefficients in a block RAM.
void fir(const data_t in[N], data_t out[N], const data_t coef[TAPS]) {
#pragma HLS INTERFACE bram port = in
#pragma HLS INTERFACE bram port = out
#pragma HLS INTERFACE bram port = coef
    static data_t shift[TAPS];
samples:
    for (int n = 0; n < N; n++) {
        acc_t acc = 0;
    shift_loop:
        for (int t = TAPS - 1; t > 0; t--) shift[t] = shift[t - 1];
        shift[0] = in[n];
    taps:
        for (int t = 0; t < TAPS; t++) {
#pragma HLS PIPELINE II = 1
            acc += static_cast<acc_t>(shift[t]) * coef[t];
        }
        out[n] = static_cast<data_t>(acc >> 15);
    }
}

// A running sum fed back through memory: II=1 is asked for and cannot be had.
void histogram(const unsigned char in[N], int bins[256]) {
#pragma HLS INTERFACE bram port = in
#pragma HLS INTERFACE bram port = bins
count:
    for (int n = 0; n < N; n++) {
#pragma HLS PIPELINE II = 1
        bins[in[n]] = bins[in[n]] * 7 + bins[(in[n] * 3) & 255];
    }
}

void dsp(const data_t in[N], data_t out[N], const data_t coef[TAPS], const unsigned char levels[N], int bins[256]) {
#pragma HLS INTERFACE bram port = levels
#pragma HLS INTERFACE bram port = bins
    fir(in, out, coef);
    histogram(levels, bins);
}
