// What the recordings here are of (make.sh).
static int twice(int v) { return v + v; }

int total(const int* a, int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) s += twice(a[i]);
    return s;
}

void clear(int* a, int n) {
    for (int i = 0; i < n; ++i) a[i] = 0;
}
