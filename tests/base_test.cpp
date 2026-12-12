// blit_base's helpers, linked alone (so that the library is seen to need
// no other of blit's): words for sh (shell.hpp), trimming, splitting and
// paths (strutil.hpp), CSV records (csv.hpp), and JSON strings with control
// characters in them (json.hpp).
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "csv.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, std::string_view got, std::string_view want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%.*s]\n    got      [%.*s]\n", what, static_cast<int>(want.size()), want.data(), static_cast<int>(got.size()), got.data());
    ++failed;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += "<" + s + ">";
    return out;
}

int main() {
    // sh
    check("sh_quote, plain", sh_quote("abc"), "'abc'");
    check("sh_quote, a quote", sh_quote("it's"), "'it'\\''s'");
    check("sh_quote, empty", sh_quote(""), "''");
    check("sh_quote_inside", sh_quote_inside("a'b"), "a'\\''b");
    check("sh_word, plain", sh_word("src/a-b_c.d:1"), "src/a-b_c.d:1");
    check("sh_word, a space", sh_word("a b"), "'a b'");
    check("sh_word, empty", sh_word(""), "''");
    check("sh_word, = not plain", sh_word("A=1"), "'A=1'");
    check("sh_word, = made plain", sh_word("A=1", "="), "A=1");
    check("sh_word, $", sh_word("$HOME"), "'$HOME'");
    check("sh_join", sh_join(std::vector<std::string>{"cc", "-o", "a b", "it's"}), "cc -o 'a b' 'it'\\''s'");
    check("sh_join, also plain", sh_join(std::vector<std::string>{"-DX=1", "+define"}, "=+"), "-DX=1 +define");

    // strings and paths
    check("str_trim", str_trim("  \tx y\r\n"), "x y");
    check("str_trim, a set", str_trim("\"x\" ", " \""), "x");
    check("str_trim, all space", str_trim(" \t "), "");
    check("str_trim_left", str_trim_left("  x  "), "x  ");
    check("str_trim_right", str_trim_right("  x \r"), "  x");
    check("str_trim, \\r of a CRLF line", str_trim("value\r", " \t\r"), "value");
    std::string parts;
    for (std::string_view p : str_split("a,,b,", ',')) parts += "<" + std::string(p) + ">";
    check("str_split", parts, "<a><><b><>");
    parts.clear();
    for (std::string_view p : str_split("", ',')) parts += "<" + std::string(p) + ">";
    check("str_split, empty", parts, "<>");
    check("str_lower", str_lower("AbC-Ä"), "abc-Ä");
    check("path_base", path_base("a/b/c.txt"), "c.txt");
    check("path_base, no slash", path_base("c.txt"), "c.txt");
    check("path_base, a folder", path_base("a/b/"), "");
    check("path_dir", path_dir("a/b/c"), "a/b");
    check("path_dir, root", path_dir("/c"), "/");
    check("path_dir, no slash", path_dir("c"), "");
    check("hex_u64", hex_u64(255), "0xff");
    check("hex_u64, digits", hex_u64(0x1f, 8), "0x0000001f");

    // CSV
    check("csv_fields", joined(csv_fields("a,\"b,c\",\"d\"\"e\",")), "<a><b,c><d\"e><>");
    check("csv_fields, CRLF", joined(csv_fields("x,y\r")), "<x><y>");
    check("csv_fields, \\r in quotes kept", joined(csv_fields("\"a\rb\"")), "<a\rb>");
    check("csv_fields, empty", joined(csv_fields("")), "<>");

    // JSON strings
    check("json::quoted", json::quoted("a\"b\\c"), "\"a\\\"b\\\\c\"");
    check("json::quoted, control characters", json::quoted("a\r\n\tb"), "\"a\\r\\n\\tb\"");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("base: all passed\n");
    return failed ? 1 : 0;
}
