// Arrow files read in place (arrowtable.hpp): tests/arrow's, which
// tests/arrow/make.py wrote with pyarrow, and each of them cut short and
// changed at every byte.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "arrowtable.hpp"
#include "fsio.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

// Column `name`: its type, how it is shown, its rows.
static std::string column(const ArrowTable& t, const std::string& name) {
    for (u32 c = 0; c < t.columns().size(); ++c) {
        if (t.columns()[c].name != name) continue;
        std::string s = t.types()[c] + " " + "tif"[static_cast<int>(t.columns()[c].type)] + ":";
        for (u64 r = 0; r < t.rows(); ++r) s += " <" + t.cell(r, c) + ">";
        return s;
    }
    return "no such column";
}

static std::string why_not(const std::string& path) {
    std::string why;
    return ArrowTable::open_file(path, &why) ? "read" : why;
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::string in = std::string(argv[1]) + "/";
    std::string why;
    if (const auto t = ArrowTable::open_file(in + "types.arrow", &why)) {
        check("rows", std::to_string(t->rows()) + " " + t->kind(), "3 arrow");
        const std::vector<std::pair<const char*, const char*>> want = {
            {"i8", "int8 i: <1> <-2> <>"},
            {"u64", "uint64 i: <18446744073709551615> <0> <1>"},
            {"f", "double f: <1.5> <nan> <>"},
            {"h", "halffloat f: <0.5> <1> <2>"},
            {"b", "bool t: <true> <> <false>"},
            {"s", "string t: <\xC3\xA5> <> <>"},
            {"ls", "string t: <x> <yy> <>"},
            {"bin", "binary t: <a\\x00> <> <>"},
            {"d", "date t: <2026-01-02> <1969-12-31> <>"},
            {"d64", "date t: <2026-01-02> <> <>"},
            {"t", "time[us] t: <01:02:03.004> <> <00:00:00>"},
            {"ts", "timestamp[us] t: <2026-01-02 03:04:05.6> <> <1960-01-01 00:00:00>"},
            {"tz", "timestamp[ms, America/New_York] t: <2026-01-02 00:00:00+00:00> <> <>"},
            {"dur", "duration[ms] t: <5 ms> <> <-1 ms>"},
            {"iv", "interval t: <1 year 2 months 3 days 01:00:00> <> <00:00:00>"},
            {"dec", "decimal(2) f: <-1.05> <12345678901234567890.10> <>"},
            {"dec256", "decimal(3) f: <0.001> <> <-7.000>"},
            {"dic", "string t: <red> <blue> <red>"},
            {"l", "list<int64> t: <[1, null]> <[]> <>"},
            {"fl", "list<int32> t: <[1, 2]> <> <[5, 6]>"},
            {"st", "struct t: <{a: 1, b: x}> <> <{a: null, b: z}>"},
            {"m", "map t: <{k: 1}> <{}> <>"},
            {"n", "null t: <> <> <>"},
            {"fb", "binary[2] t: <ab> <> <\\xFF\\x5C>"},
            {"sv", "string t: <short> <a string of more than twelve> <>"},
            {"lv", "list<int64> t: <[1]> <[2, 3]> <>"},
            {"ree", "string t: <r> <r> <q>"},
            {"un", "union t: <10> <w> <20>"},
            {"us", "union t: <10> <v> <20>"},
        };
        for (const auto& [name, says] : want) check(name, column(*t, name), says);
        check("every column looked at", std::to_string(t->columns().size()), std::to_string(want.size()));
        check("past its end", t->cell(3, 0) + t->cell(0, 99), "");
    } else {
        check("types.arrow", why, "read");
    }
    if (const auto t = ArrowTable::open_file(in + "pieces.arrow", &why)) check("several batches, a dictionary that grows", column(*t, "c") + " " + column(*t, "n"), "string t: <x> <y> <z> <x> int64 i: <1> <2> <3> <4>");
    else check("pieces.arrow", why, "read");
    if (const auto t = ArrowTable::open_file(in + "polars.arrow", &why)) check("polars' texts, kept as views", column(*t, "s") + " " + column(*t, "c"), "string t: <one> <a string of more than twelve> string t: <u> <v>");
    else check("polars.arrow", why, "read");
    if (const auto t = ArrowTable::open_file(in + "empty.arrow", &why)) check("no rows", std::to_string(t->rows()) + " " + column(*t, "a"), "0 int64 i:");
    else check("empty.arrow", why, "read");
    check("compressed: said", why_not(in + "packed.arrow"), "an Arrow file compressed with zstd");
    check("not one", why_not(in + "make.py") + " / " + why_not(in + "none.arrow") + " / " + why_not(in), "not an Arrow file / No such file or directory / not a file");

    // Nothing in a file is trusted: cut anywhere, changed anywhere, it is refused or read, and no more.
    for (const char* name : {"types.arrow", "pieces.arrow", "polars.arrow"}) {
        std::string bytes, last;
        if (!fs_read(in + name, &bytes)) check(name, "cannot be read", "");
        std::vector<std::string> cells;
        u64 read = 0;
        const auto look = [&](std::string b) {
            const auto t = ArrowTable::from_bytes(std::move(b), &last);
            if (!t) return;
            ++read;
            for (u64 r = 0; r < std::min<u64>(t->rows(), 4); ++r) t->row(r, cells);
        };
        for (size_t n = 0; n < bytes.size(); n += 7) look(bytes.substr(0, n)), look(bytes.substr(0, n) + bytes.substr(bytes.size() - 10));
        for (size_t k = 0; k < bytes.size(); ++k)
            for (const char c : {'\x00', '\x7f', '\xff'}) {
                std::string b = bytes;
                b[k] = c;
                look(std::move(b));
            }
        check(std::string(name) + " read changed", read > bytes.size() ? "often" : "seldom", "often");
    }
    if (!failed) std::printf("arrowtable: ok\n");
    return failed != 0;
}
