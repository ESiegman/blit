// Names' cases and the text transforms (texttransform.hpp).
#include <cstdio>
#include <string>

#include "texttransform.hpp"
#include "vim.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string words(std::string_view name) {
    std::string out;
    for (const std::string& w : name_words(name)) out += (out.empty() ? "" : " ") + w;
    return out;
}

// The name in every case.
static std::string cases(std::string_view name) {
    std::string out;
    for (int k = 0; k < 5; ++k) out += (k ? " " : "") + name_in_case(name, static_cast<NameCase>(k));
    return out;
}

// Names cycled `times` over: what they are each time.
static std::string cycled(const std::vector<std::string>& first, int times) {
    std::string out;
    const NameCase began = names_case_of(first);
    NameCase at = began;
    for (int k = 0; k < times; ++k) {
        out += k ? " > " : "";
        const std::vector<std::string> made = names_next(first, began, &at);
        for (size_t i = 0; i < made.size(); ++i) out += (i ? "," : "") + made[i];
    }
    return out;
}

static std::string names(std::string_view text) {
    std::string out;
    for (const auto& [a, b] : names_in(text)) out += (out.empty() ? "" : " ") + std::string(text.substr(a, b - a));
    return out;
}

static std::string at(std::string_view line, size_t where, bool hyphens) {
    size_t a = 0, b = 0;
    return name_at(line, where, hyphens, &a, &b) ? std::string(line.substr(a, b - a)) : "none";
}

static size_t which(std::string_view name) {
    for (size_t i = 0; i < text_transforms().size(); ++i)
        if (text_transforms()[i].name == name) return i;
    std::printf("FAIL: no transform %s\n", std::string(name).c_str());
    ++failed;
    return 0;
}

static std::string made(std::string_view name, std::string_view in) {
    std::string out, why;
    return transform_text(which(name), in, &out, &why) ? out : "error: " + why;
}

// Escaped or encoded, and back again.
static void both(std::string_view there, std::string_view back, const std::string& in, const std::string& want) {
    check(std::string(there), made(there, in), want);
    check(std::string(back) + " (back)", made(back, want), in);
}

static std::string like(std::string_view matched, std::string with) {
    Vim::match_case(matched, &with);
    return with;
}

int main() {
    // ---- names
    check("words", words("HTTPServer2_ok"), "http server2 ok");
    check("words, camel", words("userIDs"), "user ids");
    check("words, digits", words("utf8Decode"), "utf8 decode");
    check("words, past ASCII", words("\xC3\xA9toile\xC3\x89t\xC3\xA9"), "\xC3\xA9toile \xC3\xA9t\xC3\xA9");
    check("snake", cases("foo_bar_baz"), "foo_bar_baz fooBarBaz FooBarBaz foo-bar-baz FOO_BAR_BAZ");
    check("upper", cases("MAX_SIZE"), "max_size maxSize MaxSize max-size MAX_SIZE");
    check("what is at its ends stays", cases("_fooBar_"), "_foo_bar_ _fooBar_ _FooBar_ _foo-bar_ _FOO_BAR_");
    check("a digit's word", cases("vec_3"), "vec_3 vec_3 Vec_3 vec-3 VEC_3");
    check("cycled, and back as it was", cycled({"HTTPServer"}, 6), "http-server > HTTP_SERVER > http_server > httpServer > HTTPServer > http-server");
    check("one word", cycled({"count"}, 4), "Count > COUNT > count > Count");
    check("one letter", cycled({"x"}, 2), "X > x");
    check("one word, a capital first", cycled({"Count"}, 3), "COUNT > count > Count");
    check("several, all to the same", cycled({"count", "fooBar", "BAZ_QUX"}, 3), "Count,FooBar,BazQux > count,foo-bar,baz-qux > COUNT,FOO_BAR,BAZ_QUX");
    check("a case that changes nothing is passed over", cycled({"vec_3"}, 1), "Vec_3");
    check("names in code", names("int foo_bar = a-b(0x1F, 12);"), "int foo_bar a b");
    check("one name, in kebab case", names("foo-bar"), "foo-bar");
    check("at the cursor", at("  foo_bar = 1", 4, false), "foo_bar");
    check("ending at it", at("foo_bar;", 7, false), "foo_bar");
    check("C's minus", at("foo-bar", 1, false), "foo");
    check("CSS's", at("foo-bar: 1", 1, true), "foo-bar");
    check("a number", at("x = 42;", 5, false), "none");

    // ---- lines
    check("A to Z", made("Sort lines: A to Z", "b\nC\na\n"), "C\na\nb\n");
    check("Z to A", made("Sort lines: backwards, Z to A", "b\nC\na"), "b\na\nC");
    check("capitals alike", made("Sort lines: A to Z, case ignored", "b\nC\na\n"), "a\nb\nC\n");
    check("by number", made("Sort lines: by the numbers in them", "img10\nimg9\nimg009b\n"), "img9\nimg009b\nimg10\n");
    check("shortest", made("Sort lines: shortest first", "ccc\nbb\n\xC3\xA9\n"), "\xC3\xA9\nbb\nccc\n");
    check("unique", made("Unique lines: only the first of each kept", "b\na\nb\na\n"), "b\na\n");
    check("reversed", made("Reverse the order of the lines", "1\n2\n3\n"), "3\n2\n1\n");
    check("trimmed", made("Trim the blanks at the ends of lines", " a \t\n  \nb"), " a\n\nb");
    check("trimmed both", made("Trim the blanks at both ends of lines", " a \t\n  \n b"), "a\n\nb");
    check("blank ones out", made("Remove blank lines", "\na\n  \nb\n"), "a\nb\n");
    check("every one blank", made("Remove blank lines", "\n\n"), "");
    check("blank ones one", made("Make several blank lines one", "a\n\n\n\nb\n"), "a\n\nb\n");
    check("CRLF kept", made("Sort lines: A to Z", "b\r\na\r\n"), "a\r\nb\r\n");
    check("CRLF, no break at the end", made("Sort lines: A to Z", "b\r\na"), "a\r\nb");
    const TransformItems t = transform_items(which("Unique lines: only the first of each kept"), {"a", "b", "a"});
    check("carets' lines", std::to_string(t.kept[0]) + std::to_string(t.kept[1]) + std::to_string(t.kept[2]), "110");

    // ---- text
    check("names", made("Name: camelCase", "int foo_bar = baz_qux;"), "int fooBar = bazQux;");
    check("capitals", made("Letters: ALL CAPITALS", "na\xC3\xAFve x"), "NA\xC3\x8FVE X");
    check("small", made("Letters: all small", "ABC"), "abc");
    check("title", made("Letters: Each Word With A Capital", "don't STOP now"), "Don't Stop Now");
    check("swapped", made("Letters: capitals and small letters swapped", "aBc"), "AbC");
    check("reversed characters", made("Reverse the characters", "ab\xC3\xA9 e\xCC\x81z"), "ze\xCC\x81 \xC3\xA9" "ba");
    both("Escape for a JSON string", "Unescape a JSON or C string", "a\"b\\\n\t\x01", "a\\\"b\\\\\\n\\t\\u0001");
    both("Escape for a C string", "Unescape a JSON or C string", "a\"\x1b[0m", "a\\\"\\033[0m");
    check("a pair", made("Unescape a JSON or C string", "\\ud83d\\ude00\\x41"), "\xF0\x9F\x98\x80" "A");
    check("no escape", made("Unescape a JSON or C string", "\\q"), "error: \\q is no escape");
    check("cut short", made("Unescape a JSON or C string", "\\u12"), "error: \\u wants 4 hex digits");
    both("Escape for HTML or XML", "Unescape HTML or XML", "<a href=\"x\">&'", "&lt;a href=&quot;x&quot;&gt;&amp;&#39;");
    check("entities", made("Unescape HTML or XML", "&#x41;&#66;&copy;&amp;lt; & b &nosuch;"), "AB\xC2\xA9&lt; & b &nosuch;");
    check("regex", made("Escape for a regular expression", "a.b[0]*"), "a\\.b\\[0\\]\\*");
    check("shell", made("Quote for the shell", "it's"), "'it'\\''s'");
    both("Encode as Base64", "Decode Base64", "hello", "aGVsbG8=");
    check("the URL kind", made("Decode Base64", "Pz8_"), "???");
    check("not Base64", made("Decode Base64", "hello!"), "error: not Base64");
    check("bytes", made("Decode Base64", "/////w=="), "error: not text once decoded");
    both("Encode for a URL (%20)", "Decode a URL's %20s", "a b/\xC3\xA9", "a%20b%2F%C3%A9");
    check("a bad %", made("Decode a URL's %20s", "100%"), "error: a % in it has no two hex digits after it");
    both("Encode as hex", "Decode hex", "Az\n", "417a0a");
    check("hex as C has it", made("Decode hex", "0x41, 0x42"), "AB");

    // ---- a row's note
    check("lines left", transform_note(which("Remove blank lines"), "a\n\nb\n"), "3 \xE2\x86\x92 2 lines");
    check("the start of it", transform_note(which("Sort lines: A to Z"), "b\na\n"), "a\xE2\x86\xB5" "b\xE2\x86\xB5");
    check("no change", transform_note(which("Letters: all small"), "abc"), "no change");
    check("why not", transform_note(which("Decode hex"), "xyz"), "not hex");

    // ---- each match's case, as replacing keeps it
    check("small", like("foo", "Bar"), "bar");
    check("a capital first", like("Foo", "bar"), "Bar");
    check("capitals", like("FOO", "bar"), "BAR");
    check("camel", like("fooBar", "BazQux"), "bazQux");
    check("Pascal", like("FooBar", "bazQux"), "BazQux");
    check("each word its own", like("Foo_BAR-baz", "one_two-three"), "One_TWO-three");
    check("not as many words", like("Foo_Bar", "one"), "One");
    check("past ASCII", like("\xC3\x89t\xC3\xA9", "\xC3\xA9l\xC3\xA9ment"), "\xC3\x89l\xC3\xA9ment");
    check("no letters", like("12", "Bar"), "Bar");

    if (!failed) std::printf("texttransform: all passed\n");
    return failed ? 1 : 0;
}
