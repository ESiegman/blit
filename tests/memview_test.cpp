// A debugger's bytes as typed values (memview.hpp): what a view shows, to
// six digits, and the table written out, whose floats read back the same.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "memview.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

template <class T>
static std::string bytes_of(const std::vector<T>& v) {
    return {reinterpret_cast<const char*>(v.data()), v.size() * sizeof(T)};
}

// The table's values, back as numbers: how many are not what was written.
template <class T>
static std::string round_trip(const char* spec, const std::vector<T>& v) {
    MemShape s;
    std::string why;
    if (!mem_shape(spec, &s, &why)) return why;
    std::string t = mem_tsv(s, bytes_of(v), 0x1000);
    t = t.substr(t.find('\n') + 1);
    size_t at = t.find('\t'), wrong = 0;
    for (const T want : v) {
        const T got = static_cast<T>(sizeof(T) == 4 ? std::strtof(t.c_str() + at + 1, nullptr) : std::strtod(t.c_str() + at + 1, nullptr));
        wrong += std::memcmp(&got, &want, sizeof got) != 0;
        at = t.find('\t', at + 1);
    }
    return std::to_string(wrong) + " wrong";
}

int main() {
    const std::vector<double> d = {0.1, 1.0 / 3, 123456789.125, -1e-300, 3.141592653589793, std::numeric_limits<double>::max(), std::numeric_limits<double>::denorm_min(), -0.0};
    const std::vector<float> f = {0.1f, 1.0f / 3, 16777217.0f, -1e-38f, 3.1415927f, std::numeric_limits<float>::max(), std::numeric_limits<float>::denorm_min(), 1234567.0f};
    check("f64s written read back the same", round_trip("f64 8", d), "0 wrong");
    check("f32s too", round_trip("f32 8", f), "0 wrong");
    MemShape s;
    std::string why;
    mem_shape("f32 2", &s, &why);
    check("an f32 in as few digits as it takes", mem_tsv(s, bytes_of(std::vector<float>{0.1f, 1234567.0f}), 0x10), "Address\t0\t1\n0x10\t0.1\t1234567\n");
    check("a view's: six digits", mem_value(s, reinterpret_cast<const u8*>(bytes_of(std::vector<float>{1.0f / 3}).data())), "0.333333");
    check("not a number, and infinite", mem_tsv(s, bytes_of(std::vector<float>{NAN, -INFINITY}), 0), "Address\t0\t1\n0x0\tnan\t-inf\n");
    mem_shape("i16 2", &s, &why);
    check("whole numbers", mem_tsv(s, bytes_of(std::vector<short>{-3, 7}), 0), "Address\t0\t1\n0x0\t-3\t7\n");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("memview: all passed\n");
    return failed ? 1 : 0;
}
