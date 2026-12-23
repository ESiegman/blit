// The sum of products, then the taps smoothed.
void fir(const float x[128], const float c[128], int h[64], float *y) {
#pragma HLS interface mode=ap_memory port=x
    float acc = 0;
MAC:
    for (int i = 0; i < 128; ++i) {
#pragma HLS pipeline II=1
        acc += x[i] * c[i];
    }
SMOOTH:
    for (int i = 0; i < 62; ++i) {
#pragma HLS pipeline II=1
        h[i] = (h[i + 1] + h[i + 2]) >> 1;
    }
    *y = acc;
}
