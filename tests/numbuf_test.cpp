// Numbers a script and blit share (src/editor/numbuf.hpp): what fits each
// type and what does not, a reader's span that is the buffer's own memory
// until the buffer is written, slices, figures, and buffers as a table and
// as a chart's series (chart.hpp), read where they are.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include "chart.hpp"
#include "numbuf.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "true" : "false", "true"); }

static void test_types() {
    struct Case {
        const char* type;
        double fits, not_fits;
    };
    for (const Case c : {Case{"i8", -128, 128}, {"u8", 255, -1}, {"i16", 32767, 32768}, {"u16", 65535, 65536}, {"i32", -2147483648.0, 2147483648.0}, {"u32", 4294967295.0, 4294967296.0}, {"i64", -9223372036854775808.0, 9223372036854775808.0},
                         {"u64", 18446744073709549568.0, 18446744073709551616.0}}) {
        NumType t;
        char b[8] = {};
        check(c.type, num_type(c.type, &t) && std::string(num_name(t)) == c.type);
        check((std::string(c.type) + ": its furthest").c_str(), num_put(b, t, 0, c.fits) && num_at(b, t, 0) == c.fits);
        check((std::string(c.type) + ": one past it").c_str(), !num_put(b, t, 0, c.not_fits));
        check((std::string(c.type) + ": half of one").c_str(), !num_put(b, t, 0, 1.5));
        check((std::string(c.type) + ": not a number").c_str(), !num_put(b, t, 0, std::nan("")));
        check((std::string(c.type) + ": left as it was").c_str(), num_at(b, t, 0) == c.fits);
    }
    NumType t;
    check("no such type", !num_type("f16", &t));
    char b[8];
    check("a whole number past a u8", !num_put(b, NumType::kU8, 0, i64{256}));
    check("a u64 past the largest i64, as text", num_put(b, NumType::kU64, 0, i64{-1}) && num_text(b, NumType::kU64, 0) == "18446744073709551615");
    check("an f32 as text", num_put(b, NumType::kF32, 0, 0.1) && num_text(b, NumType::kF32, 0) == "0.1");
}

static void test_shared() {
    const u64 before = NumBuf::held();
    {
        NumBuf a(NumType::kF64, 1'000'000);
        const char* const at = a.data();
        check("counted", NumBuf::held() - before >= 8'000'000);
        NumSpan s = a.span();
        check("a span is the buffer's own memory", s.data() == at && a.read_now());
        const NumSpan part = s.part(10, 5);
        check("so is a part of it", part.data() == at + 80 && part.size() == 5);
        check("a part past the end is cut", s.part(999'999, 5).size() == 1 && s.part(2'000'000, 5).size() == 0);
        num_put(a.write(), NumType::kF64, 0, 7.0);
        check("written while it is read: the buffer has moved, the span has not", a.data() != at && s.data() == at && s.number(0) == 0 && num_at(a.data(), NumType::kF64, 0) == 7);
        const char* const now = a.data();
        num_put(a.write(), NumType::kF64, 1, 8.0);
        check("written again: no second copy", a.data() == now);
        {
            const NumSpan other = a.span();
        }
        num_put(a.write(), NumType::kF64, 2, 9.0);
        check("written once its reader has gone: no copy", a.data() == now);
        a.resize(1'000'001);
        check("grown: a zero at the end", num_at(a.data(), NumType::kF64, 1'000'000) == 0 && num_at(a.data(), NumType::kF64, 1) == 8);
    }
    check("all let go", NumBuf::held() == before);
    check("bytes that end in part of a number", std::to_string(NumBuf(NumType::kI32, std::string(10, '\0')).size()), "2");
}

static void test_figures() {
    NumBuf b(NumType::kF64, 4);
    for (size_t i = 0; i < 4; ++i) num_put(b.write(), NumType::kF64, i, i == 2 ? std::nan("") : static_cast<double>(i));
    const NumFigures f = num_figures(b.data(), NumType::kF64, 0, 4);
    check("figures: the one that is no number left out", f.count == 3 && f.min == 0 && f.max == 3 && f.sum == 4);
    check("none", num_figures(b.data(), NumType::kF64, 0, 0).count == 0);
}

static void test_table() {
    NumBuf a(NumType::kI16, 3);
    for (size_t i = 0; i < 3; ++i) num_put(a.write(), NumType::kI16, i, static_cast<i64>(i * i));
    NumBuf longer(NumType::kF32, 5);
    std::vector<NumColumn> cols(3);
    cols[0].name = "t", cols[0].even = true, cols[0].start = 1, cols[0].step = 0.5;
    cols[1].name = "a", cols[1].span = a.span();
    cols[2].name = "b", cols[2].span = longer.span();
    const NumTable t(std::move(cols));
    check("rows of the longest", t.rows() == 5 && t.columns().size() == 3 && t.columns()[1].name == "a");
    std::vector<NumColumn> fine(1);
    fine[0].even = true, fine[0].step = 1e-6;
    fine.push_back(NumColumn{"n", longer.span()});
    fine[0].start = 1e-6;
    check("even places as they are meant", NumTable(std::move(fine)).cell(4, 0), "5e-06");
    std::vector<std::string> row;
    t.row(2, row);
    check("a row", row.size() == 3 && row[0] == "2" && row[1] == "4" && row[2] == "0");
    check("past a shorter one's end", t.cell(4, 1), "");

    const ChartValues v(t.column(1).span);
    check("a chart's numbers are the buffer's own", v.shared() && v.size() == 3 && v[2] == 4 && t.column(1).span.data() == a.data());
    const ChartValues even = ChartValues::even(1, 0.5, 5);
    check("or evenly spaced, none kept", !even.shared() && even.size() == 5 && even[4] == 3);
}

int main() {
    test_types();
    test_shared();
    test_figures();
    test_table();
    std::printf(failed ? "%d failed\n" : "numbuf: all passed\n", failed);
    return failed ? 1 : 0;
}
