// What "Pipe the selection to…" reads from a selection (selpipe.hpp): its
// numbers as columns, its hex bytes, a struct laid over them.
#include <cmath>
#include <cstdio>
#include <stop_token>
#include <string>
#include <vector>

#include "hexrows.hpp"
#include "selpipe.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// A number as %g writes it (std::to_string(double) differs between libraries).
static std::string num(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

// Whether a cell is a number, and the number (each read in its own statement:
// the operands of + are not read in an order C++ sets).
static std::string number_of(const char* cell) {
    double v = 0;
    const bool ok = pipe_number(cell, &v);
    return std::to_string(ok) + " " + num(v);
}

static std::string csv_of(const char* text) {
    PipeNumbers n;
    std::string why;
    if (!pipe_numbers(text, &n, &why)) return "error: " + why;
    return pipe_numbers_csv(n);
}

static std::string hex_of(const char* text) {
    std::string bytes, why;
    if (!pipe_hex_bytes(text, &bytes, &why)) return "error: " + why;
    std::string out;
    for (const char c : bytes) {
        char b[4];
        std::snprintf(b, sizeof b, "%02x", static_cast<unsigned char>(c));
        out += b;
    }
    return out;
}

int main() {
    // ---- numbers
    double v = 0;
    check("decimal", number_of(" -1.5e2 "), "1 -150");
    check("hex", number_of("0x1F"), "1 31");
    check("plus, quoted", number_of("\"+3\""), "1 3");
    check("not a number", std::to_string(pipe_number("12abc", &v)) + std::to_string(pipe_number("nan", &v)) + std::to_string(pipe_number("", &v)), "000");

    check("csv with a header", csv_of("t,volts,amps\n0,1.5,0.1\n1,1.6,0.2\n"), "t,volts,amps\n0,1.5,0.1\n1,1.6,0.2\n");
    check("spaces", csv_of("1 2\n3 4\n"), "column 1,column 2\n1,2\n3,4\n");
    check("tabs, a text column dropped", csv_of("a\tx\nfoo\t3\nbar\t4\n"), "x\n3\n4\n");
    check("one line: a column", csv_of("1, 2, 3"), "value\n1\n2\n3\n");
    check("named cells", csv_of("temp=20 hum:40\ntemp=21 hum:41\n"), "temp,hum\n20,40\n21,41\n");
    check("quoted cells with commas", csv_of("name,\"x, y\",z\n\"a, b\",1,2\n\"c\",3,4\n"), "\"x, y\",z\n1,2\n3,4\n");
    check("quotes in a name, one that is not closed", csv_of("\"a \"\"b\"\"\",c\n1,2\n\"3,4\n"), "\"a \"\"b\"\"\",c\n1,2\n,4\n");
    check("quoted words apart by spaces", csv_of("\"first run\" 3\n\"second run\" 4\n"), "column 2\n3\n4\n");
    check("commas in quotes are not between cells", csv_of("\"a,b\"\t1\t2\n\"c,d\"\t3\t4\n"), "column 2,column 3\n1,2\n3,4\n");
    check("decimal commas, tabs", csv_of("t\tv\n1,5\t2,25\n2,5\t-0,125\n"), "t,v\n1.5,2.25\n2.5,-0.125\n");
    check("decimal commas, semicolons", csv_of("1,5;2\n2,250;3,5\n"), "column 1,column 2\n1.5,2\n2.25,3.5\n");
    check("commas at thousands, tabs", csv_of("1,234\t2\n12,345,678.5\t3\n"), "column 1,column 2\n1234,2\n12345678.5,3\n");
    check("a missing cell", csv_of("x,y\n1,2\n3,\n"), "x,y\n1,2\n3,\n");
    check("a column that comes later", csv_of("a=1\na=2 b=5\n"), "a,b\n1,\n2,5\n");
    check("a title line then the header", csv_of("Results\nn;ms\n1;20\n2;25\n"), "n,ms\n1,20\n2,25\n");
    check("lines with no numbers after them skipped", csv_of("1\n2\n-- end --\n"), "column 1\n1\n2\n");
    check("a name with a comma quoted", csv_of("\"a,b\"\t\"c\"\n1\t2\n"), "\"a,b\",c\n1,2\n");
    check("no numbers", csv_of("hello world\n"), "error: no numbers in the selection");
    check("empty", csv_of("\n  \n"), "error: the selection is empty");

    // ---- hex bytes
    check("spaced", hex_of("de ad be ef"), "deadbeef");
    check("0x and commas", hex_of("0xde, 0xAD,0x1"), "dead01");
    check("a C array", hex_of("static const uint8_t buf[4] = { 0x7f, 0x45, 0x4c, 0x46 };"), "7f454c46");
    check("a run of digits", hex_of("DEADBEEF\nCAFE"), "deadbeefcafe");
    {
        // Names that turn up later: the rows before them empty there.
        PipeNumbers n;
        std::string why;
        std::string got = std::to_string(pipe_numbers("a=1\na=2 b=3\nc=4\n", &n, &why));
        for (const std::vector<double>& r : n.rows) got += " " + std::to_string(r.size()) + (std::isnan(r.back()) ? "" : ":" + num(r.back()));
        check("a column that starts late", got, "1 3 3 3:4");
        // A name of its own on every line: said, not a square of them made.
        std::string many;
        for (int k = 0; k < 20'000; ++k) many += "n" + std::to_string(k) + "x=" + std::to_string(k) + "\n";
        const bool made = pipe_numbers(many, &n, &why);
        check("too many names", std::to_string(made) + why, "020000 rows of 20000 differently named numbers are too many to plot");
        std::stop_source stop;
        stop.request_stop();
        const bool went_on = pipe_numbers(many, &n, &why, stop.get_token());
        check("stopped", std::to_string(went_on) + why, "0stopped");
    }
    check("escapes", hex_of("\\x01\\x02\\xff"), "0102ff");
    check("h suffix", hex_of("10h 2Fh"), "102f");
    check("a hex view's rows", hex_of("00000000  7f 45 4c 46 02 01 01 00  00 00 00 00 00 00 00 00  |.ELF............|\n00000010  03 00  |..|\n"),
          "7f454c460201010000000000000000000300");
    check("not hex", hex_of("de ad zz"), "error: \"zz\" is not hex");
    check("odd digits", hex_of("abc"), "error: \"abc\" has an odd number of hex digits");
    check("one digit is a byte", hex_of("1 2 f"), "01020f");
    check("nothing", hex_of("  "), "error: no hex bytes in the selection");

    // ---- a struct laid over them
    StructLayout s;
    std::string why;
    const bool parsed = struct_parse("struct hdr { u32 magic; u16 ver; u8 flags[2]; }", &s, &why);
    check("struct parsed", std::to_string(parsed) + why, "1");
    const std::string bytes("\x7f\x45\x4c\x46\x02\x00\x01\x02\x09", 9);
    const std::string t = pipe_struct_page(s, bytes).text;
    check("header", t.substr(0, t.find('\n')), "struct hdr over 9 bytes selected (8 bytes)");
    check("magic", std::to_string(t.find("+0x0000  u32    magic  0x464c457f (1179403647)") != std::string::npos), "1");
    check("ver", std::to_string(t.find("+0x0004  u16    ver    0x0002 (2)") != std::string::npos), "1");
    check("after it", std::to_string(t.find("(1 byte after it)") != std::string::npos), "1");
    const std::string short_t = pipe_struct_page(s, std::string_view(bytes).substr(0, 5)).text;
    check("past the end", std::to_string(short_t.find("ver    (past the end)") != std::string::npos), "1");
    StructLayout big;
    struct_parse("struct { u16 a; } big", &big, &why);
    struct_parse("struct { long a; } 32", &big, &why);
    check("a 32-bit machine's long", pipe_struct_page(big, std::string(4, '\1')).text.substr(0, 48), "struct over 4 bytes selected (4 bytes, 32-bit)\n+");
    struct_parse("struct { u16 a; } big", &big, &why);
    check("big-endian", std::to_string(pipe_struct_page(big, std::string("\x01\x02", 2)).text.find("big-endian") != std::string::npos), "1");

    if (failed) return 1;
    std::printf("selpipe: ok\n");
    return 0;
}
