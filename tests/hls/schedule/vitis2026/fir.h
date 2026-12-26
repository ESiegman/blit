#pragma once
constexpr int N = 64, TAPS = 32;
using data_t = short;
using acc_t = int;
void dsp(const data_t in[N], data_t out[N], const data_t coef[TAPS], const unsigned char levels[N], int bins[256]);
