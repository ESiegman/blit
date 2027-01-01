// A number, a Base64 text or a JWT decoded, and written again from any of
// its forms (valuedecode.hpp).
#include <cstdio>
#include <string>

#include "valuedecode.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static i64 west(i64) { return -5 * 3600; }
// (An hour more from a day in 2023 on: a clock put forward.)
static i64 summer(i64 utc) { return utc >= 1'679'792'400 ? 7200 : 3600; }

static ValueAsk g_ask{true, false, 1'800'000'000, nullptr};

// The hover's rows, " | " between them; the place is where ^ stands in `line` (taken out).
static size_t place(std::string* line) {
    const size_t at = line->find('^');
    line->erase(at, 1);
    return at;
}
static std::string rows(std::string line, bool wanted = false) {
    const size_t at = place(&line);
    ValueAsk ask = g_ask;
    ask.wanted = wanted;
    DecodedValue v;
    if (!value_decode(line, at, ask, &v)) return "none";
    std::string out;
    for (const ValueRow& r : v.rows) out += (out.empty() ? "" : " | ") + r.text;
    return out;
}
static std::string form(std::string line, const std::string& name) {
    const size_t at = place(&line);
    ValueAsk ask = g_ask;
    ask.wanted = true;
    DecodedValue v;
    if (!value_decode(line, at, ask, &v)) return "none";
    for (const ValueForm& f : v.forms)
        if (f.name == name) return f.text;
    return "no " + name;
}
// The line with that form of its value typed anew.
static std::string typed(std::string line, const std::string& name, const std::string& text) {
    const size_t at = place(&line);
    ValueAsk ask = g_ask;
    ask.wanted = true;
    DecodedValue v;
    if (!value_decode(line, at, ask, &v)) return "none";
    for (size_t i = 0; i < v.forms.size(); ++i) {
        if (v.forms[i].name != name) continue;
        std::string now, why;
        if (!value_encode(line, v, i, text, ask, &now, &why)) return "! " + why;
        return line.substr(0, v.start) + now + line.substr(v.end);
    }
    return "no " + name;
}

static void floats() {
    check("f32's bits, its parts and bytes swapped", rows("x = ^0x3FC00000;"),
          "hex 0x3fc0_0000   dec 1,069,547,520   oct 0o7760000000 | bin 0b11_1111_1100_0000_0000_0000_0000_0000   (30 bits) | "
          "f32 1.5: sign 0, exponent 127 (2^0), fraction 0x400000 (\xC3\x97""1.5) | next to it in f32: 1.4999999 and 1.5000001 | bytes swapped: 0x0000c03f");
    check("half precision", rows("x = ^0x3C00;").substr(rows("x = ^0x3C00;").find("f16")), "f16 1: sign 0, exponent 15 (2^0), fraction 0x000 (\xC3\x97""1) | next to it in f16: 0.9995 and 1.001 | bytes swapped: 0x003c");
    check("Verilog's size", rows("16'h^C000").contains("f16 -2: sign 1, exponent 16 (2^1), fraction 0x000") ? "yes" : rows("16'h^C000"), "yes");
    check("next to nothing: not said", rows("^0x00000010").contains("f32") ? "said" : "not", "not");
    check("infinite", rows("^0x7F800000").contains("f32 inf: sign 0, exponent 255, fraction 0x000000 |") ? "yes" : rows("^0x7F800000"), "yes");
    check("a float's", rows("float x = ^1.5f;"),
          "double 1.5 | bits: f32 0x3fc00000  f16 0x3e00 | f32 1.5: sign 0, exponent 127 (2^0), fraction 0x400000 (\xC3\x97""1.5) | "
          "f16 1.5: sign 0, exponent 15 (2^0), fraction 0x200 (\xC3\x97""1.5) | next to it in f32: 1.4999999 and 1.5000001 | bytes swapped: f32 0x0000c03f  f16 0x003e");
    check("its sign with it", form("x = -^2.0;", "f32 bits"), "0xc0000000");
    check("no sign of its own", form("x = a-^2.0;", "f32 bits"), "0x40000000");
    check("a double has all three", rows("^0.1").contains("f64 0.1: sign 0, exponent 1019 (2^-4), fraction 0x999999999999a") ? "yes" : rows("^0.1"), "yes");
    check("a NaN: which, and no neighbours", rows("^0x7FC00123").contains("f32 nan: sign 0, exponent 255, fraction 0x400123 (quiet NaN, payload 0x123) | bytes swapped") ? "yes" : rows("^0x7FC00123"), "yes");
    check("one that signals", rows("^0xFF800001").contains("(signaling NaN, payload 0x1)") ? "yes" : rows("^0xFF800001"), "yes");
    check("a subnormal is said to be one", rows("^1e-40f").contains("(\xC3\x97""0.00850701) (subnormal) |") ? "yes" : rows("^1e-40f"), "yes");
    check("next to the largest: infinity", rows("^0x7F7FFFFF").contains(" and inf |") ? "yes" : rows("^0x7F7FFFFF"), "yes");
    // (By way of a double it would be rounded twice: to a tie, and that to 1.)
    check("a literal rounded once", form("x = ^1.00000005960464477539062500000000000000000001f;", "f32 bits"), "0x3f800001");
    check("and one typed", typed("x = ^0x3FC00000;", "f32", "1.00000005960464477539062500000000000000000001"), "x = 0x3F800001;");
    check("too large for f16: left out", rows("^1e6f").contains("f16") ? "said" : "not", "not");
    check("a small number: nothing to say", rows("x = ^7;"), "");
    check("a name's digits: none", rows("x8^6 = 1"), "none");
    check("a version: none", rows("1.2.^3"), "none");

    check("a float typed into bits", typed("x = ^0x3FC00000;", "f32", "2.5"), "x = 0x40200000;");
    check("its parts typed", typed("x = ^0x3FC00000;", "f32 sign exponent fraction", "1 128 0x200000"), "x = 0xC0200000;");
    check("parts too large", typed("x = ^0x3FC00000;", "f32 sign exponent fraction", "0 256 0"), "! the exponent has 8 bits");
    check("parts missing", typed("x = ^0x3FC00000;", "f32 sign exponent fraction", "0 1"), "! type its sign, its exponent and its fraction, blanks between them");
    check("a half typed, worked out", typed("x = ^0x3C00;", "f16", "1/4.0"), "x = 0x3400;");
    check("too large for a half", typed("x = ^0x3C00;", "f16", "1e9"), "! that is too large for f16");
    check("bf16", typed("x = ^0x3C00;", "bf16", "1.0"), "x = 0x3F80;");
    check("-0.0", typed("x = ^0x3FC00000;", "f32", "-0.0"), "x = 0x80000000;");
    check("infinite, typed", typed("x = ^0x3FC00000;", "f32", "-inf"), "x = 0xFF800000;");
    check("swapped bytes typed", typed("x = ^0x3FC00000;", "bytes swapped", "0x11223344"), "x = 0x44332211;");
    check("bits typed into a float", typed("x = ^1.5f;", "f32 bits", "0x3dcccccd"), "x = 0.1f;");
    check("digits after the point kept", typed("x = ^1.50;", "decimal", "2"), "x = 2.00;");
    check("a float's parts typed", typed("x = ^1.5f;", "f32 sign exponent fraction", "1, 127, 0"), "x = -1.0f;");
    check("no literal is infinite", typed("x = ^1.5f;", "f32 bits", "0x7f800000"), "! a literal cannot be infinite or no number");
}

static void wholes() {
    check("in hexadecimal, decimal typed", typed("x = ^0x10u;", "decimal", "5"), "x = 0x05u;");
    check("separators and capitals", typed("x = ^0xFFFF'0000;", "decimal", "2882400001"), "x = 0xABCD'EF01;");
    check("decimal, hex typed", typed("x = ^16;", "hex", "0xff"), "x = 255;");
    check("below 0 in decimal", typed("x = ^16;", "decimal", "-3"), "x = -3;");
    check("a sign is replaced, not doubled", typed("x = -^16;", "decimal", "-3"), "x = -3;");
    check("and taken away", typed("x = -^16;", "decimal", "3"), "x = 3;");
    check("-5's bits", form("x = -^5;", "hex"), "0xfb");
    check("-5's bits typed", typed("x = -^5;", "hex", "0xf0"), "x = -16;");
    check("-5 as unsigned", typed("x = -^5;", "u8", "255"), "x = -1;");
    check("below 0 in hexadecimal: two's complement", typed("x = ^0xFF00;", "decimal", "-2"), "x = 0xFFFE;");
    check("as signed", typed("x = ^0xFFFE;", "i16", "-1"), "x = 0xFFFF;");
    check("all 64 bits", typed("x = ^0x10;", "decimal", "18446744073709551615"), "x = 0xffffffffffffffff;");
    check("more than 64", typed("x = ^0x10;", "decimal", "18446744073709551616"), "! that is larger than 64 bits");
    check("Verilog keeps its size", typed("x = 8'h^0F;", "decimal", "200"), "x = 8'hC8;");
    check("and does not outgrow it", typed("x = 8'h^0F;", "decimal", "256"), "! 256 does not fit in 8 bits");
    check("Verilog with none", typed("x = 'h^FF;", "decimal", "18"), "x = 'h12;");
    check("C's octal", typed("mode = 0^17;", "decimal", "8"), "mode = 010;");
    check("a character", typed("c = ^65;", "character", "z"), "c = 122;");
    check("one that is not seen", typed("c = ^65;", "character", "\\n"), "c = 10;");
    check("not two", typed("c = ^65;", "character", "ab"), "! type one ASCII character (\\n, \\x1b for those that cannot be seen)");
    check("a fraction is no whole number", typed("c = ^65;", "hex", "1.5"), "! that is not a whole number of 64 bits");
}

static void times() {
    check("seconds", rows("t = ^1700000000").contains("time 2023-11-14 22:13:20 UTC (seconds since 1970)") ? "yes" : rows("t = ^1700000000"), "yes");
    check("milliseconds", form("t = ^1700000000123", "time, UTC"), "2023-11-14 22:13:20.123 UTC");
    check("microseconds", form("t = ^1700000000123456", "time, UTC"), "2023-11-14 22:13:20.123456 UTC");
    check("nanoseconds", form("t = ^1700000000123456789", "time, UTC"), "2023-11-14 22:13:20.123456789 UTC");
    check("Python's", form("t = ^1700000000.5", "time, UTC"), "2023-11-14 22:13:20.500000 UTC");
    check("an address is not said to be a time", rows("p = ^0x60000000").contains("time") ? "said" : "not", "not");
    check("but can be one", form("p = ^0x60000000", "time, UTC"), "2021-01-14 08:25:36 UTC");
    check("too small for one", form("t = ^99999", "time, UTC"), "no time, UTC");
    check("typed", typed("t = ^1700000000", "time, UTC", "2024-02-29 12:00"), "t = 1709208000");
    check("as ISO 8601 has it, in milliseconds", typed("t = ^1700000000123", "time, UTC", "2024-02-29T12:00:00.25Z"), "t = 1709208000250");
    check("elsewhere", typed("t = ^1700000000", "time, UTC", "2024-02-29 12:00:00 +01:00"), "t = 1709204400");
    check("a day alone", typed("t = ^1700000000", "time, UTC", "1970-01-02"), "t = 86400");
    check("no such day", typed("t = ^1700000000", "time, UTC", "2023-02-29").substr(0, 15), "! that is no ti");
    g_ask.local = west;
    check("local", form("t = ^1700000000", "time, local"), "2023-11-14 17:13:20 -05:00");
    check("local, typed with no zone", typed("t = ^1700000000", "time, local", "2023-11-14 17:13:21"), "t = 1700000001");
    check("local, typed with one", typed("t = ^1700000000", "time, local", "2023-11-14 22:13:21Z"), "t = 1700000001");
    g_ask.local = summer;
    check("the hour after the clock was put forward", typed("t = ^1700000000", "time, local", "2023-03-26 03:30"), "t = 1679794200");
    check("the hour before", typed("t = ^1700000000", "time, local", "2023-03-26 01:30"), "t = 1679790600");
    g_ask.local = nullptr;
}

static void base64() {
    check("text", rows("s = \"aGVs^bG8gd29ybGQ=\""), "Base64: 11 bytes of text | hello world");
    check("in YAML, no quotes", rows("password: cGFz^c3dvcmQ="), "Base64: 8 bytes of text | password");
    check("lines in it", rows("\"^YQpiCWNcZA==\""), "Base64: 7 bytes of text | a\\nb\\tc\\\\d");
    check("bytes", rows("\"3q2+7wABAgMEBQYH^CA==\""), "Base64: 13 bytes | de ad be ef 00 01 02 03 04 05 06 07 08");
    check("URL's alphabet", rows("\"3q2-7wABAgMEBQYH^CA==\"").substr(0, 22), "Base64 (URL): 13 bytes");
    check("a word is none", rows("the pass^word is"), "none");
    check("nor is a name", rows("x = getValue^Name12;"), "none");
    check("nor a hash", rows("\"d41d8cd98f00b204^e9800998ecf8427e\""), "none");
    check("nor a path", rows("#include \"include/Boost/Config2/detail/Abc^d1\""), "none");
    check("nor both alphabets", rows("\"sha512-abcd+fgh^/klm==\""), "none");
    check("bits left over: none", rows("\"aGVsbG8gd29ybGR^=\""), "none");
    check("a short one, asked for", rows("\"TW^Fu\"", true), "Base64: 3 bytes of text | Man");
    check("but not a name, asked for", rows("int pass^word;", true), "none");
    check("text typed", typed("s = \"aGVs^bG8gd29ybGQ=\"", "text", "hi\\n"), "s = \"aGkK\"");
    check("text typed that needs padding", typed("s = \"aGVs^bG8gd29ybGQ=\"", "text", "hi"), "s = \"aGk=\"");
    check("bytes typed", typed("s = \"aGVs^bG8gd29ybGQ=\"", "bytes", "0xfb 0xff,fe"), "s = \"+//+\"");
    check("in URL's alphabet, as it was", typed("s = \"3q2-7wAB^AgMEBQYHCA==\"", "bytes", "fbfffe"), "s = \"-__-\"");
    check("no padding, as it was", typed("s = \"aGVs^bG8gd29ybGQ\"", "text", "hi"), "s = \"aGk\"");
    check("half a byte", typed("s = \"aGVs^bG8gd29ybGQ=\"", "bytes", "abc"), "! a byte is two hexadecimal digits");
    check("a wrong escape", typed("s = \"aGVs^bG8gd29ybGQ=\"", "text", "\\q").substr(0, 9), "! after a");
}

static void jwt() {
    const std::string head = "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9", body = "eyJzdWIiOiIxMjM0NTY3ODkwIiwibmFtZSI6IkpvaG4gRG9lIiwiaWF0IjoxNTE2MjM5MDIyfQ", sign = "SflKxwRJSMeKKF2QT4fwpMeJf36POk6yJV_adQssw5c";
    const std::string token = head + "." + body + "." + sign;
    const std::string said = "JWT, HS256: its signature is not checked | header {\"alg\":\"HS256\",\"typ\":\"JWT\"} | sub \"1234567890\" | name \"John Doe\" | iat 2018-01-18 01:30:22 UTC";
    check("its claims", rows("Authorization: Bearer ^" + token), said);
    check("from its signature too", rows("t = \"" + token.substr(0, token.size() - 3) + "^" + token.substr(token.size() - 3) + "\""), said);
    check("at a sentence's end", rows("It is ^" + token + ". Then"), said);
    check("another algorithm, one with none", rows("^eyJhbGciOiJub25lIn0.eyJleHAiOjF9."), "JWT, none: not signed | header {\"alg\":\"none\"} | exp 1970-01-01 00:00:01 UTC (expired)");
    check("encrypted", rows("^eyJhbGciOiJSU0EifQ.a.b.c.d"), "JWT, RSA: encrypted, only its header can be read | header {\"alg\":\"RSA\"}");
    check("no algorithm: none", rows("^eyJhIjoxfQ.eyJhIjoxfQ.abc"), "none");
    const auto again = [&](const std::string& name, const std::string& text) { return typed("t=^" + token, name, text); };
    check("a claim typed", rows(again("name", "\"Ann\"").insert(3, "^")).contains("name \"Ann\"") ? "yes" : again("name", "\"Ann\""), "yes");
    check("only the payload changes", again("name", "\"Ann\"").starts_with("t=" + head + ".") && again("name", "\"Ann\"").ends_with("." + sign) ? "yes" : "no", "yes");
    check("a time typed as a time", form(again("iat", "2026-01-31 12:00").insert(3, "^"), "payload"), "{\"sub\":\"1234567890\",\"name\":\"John Doe\",\"iat\":1769860800}");
    check("or as a number", form(again("iat", "5").insert(3, "^"), "iat"), "1970-01-01 00:00:05 UTC");
    check("the payload typed", rows(again("payload", "{\"a\": [1, {\"b\": \"},\"}], \"c\": null}").insert(3, "^")).contains("| a [1, {\"b\": \"},\"}] | c null") ? "yes" : "no", "yes");
    check("the header typed", rows(again("header", "{\"alg\":\"none\"}").insert(3, "^")).substr(0, 9), "JWT, none");
    check("why never says what was typed", again("name", "hunter2"), "! a claim is a JSON value: a text goes in quotes");
    check("a claim is no more than one", again("name", "1,\"x\":2"), "! a claim is a JSON value: a text goes in quotes");
    check("a payload stays an object", again("payload", "[1]"), "! this payload is a JSON object: what was typed is none");
}

// Every form of a value typed as it stands leaves the value as it was.
static void unchanged() {
    for (const char* line : {"^0x3FC00000", "^0x3C00", "^16", "^1.5f", "^0.1", "-^5", "-^300", "16'h^C000", "8'd^200", "0b^1010_0101", "^1700000000", "^1700000000123", "\"aGVs^bG8gd29ybGQ=\"", "\"3q2-7wAB^AgMEBQYHCA==\"", "^eyJhbGciOiJub25lIn0.eyJleHAiOjEsImEiOiJcbiJ9."}) {
        std::string l = line;
        const size_t at = place(&l);
        ValueAsk ask = g_ask;
        ask.wanted = true;
        DecodedValue v;
        if (!value_decode(l, at, ask, &v)) {
            check(line, "none", "a value");
            continue;
        }
        for (size_t i = 0; i < v.forms.size(); ++i) {
            if (l == "0.1" && v.forms[i].name != "decimal" && !v.forms[i].name.starts_with("f64")) continue;  // (rounded to fewer bits)
            std::string now, why;
            const std::string same = v.forms[i].text;
            check(std::string(line) + " left as it was", value_encode(l, v, i, same, ask, &now, &why) ? now : why, l.substr(v.start, v.end - v.start));
            if (v.kind != DecodedValue::kNumber || same == "nan" || v.forms[i].name == "character") continue;
            check(std::string(line) + " as " + v.forms[i].name + " " + v.forms[i].text, value_encode(l, v, i, same + " ", ask, &now, &why) ? l.substr(0, v.start) + now + l.substr(v.end) : "! " + why, l);
        }
    }
}

int main() {
    floats();
    wholes();
    times();
    base64();
    jwt();
    unchanged();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("values decoded: all passed\n");
    return failed ? 1 : 0;
}
