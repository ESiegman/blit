// The one reader and writer each of the small formats many parts of blit
// read: zlib's and gzip's streams (core/inflate.hpp), entities
// (base/entities.hpp), JSON with comments (json::plain), NumPy's arrays
// (core/npy.hpp), and the FNV-1a hash (base/fnv.hpp).
#include <zlib.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "elfdiff.hpp"
#include "entities.hpp"
#include "fnv.hpp"
#include "inflate.hpp"
#include "json.hpp"
#include "npy.hpp"

using namespace blit;

namespace {

int failed = 0;

void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

std::string packed(std::string_view s, int bits) {
    z_stream z{};
    deflateInit2(&z, 6, Z_DEFLATED, bits, 8, Z_DEFAULT_STRATEGY);
    std::string out(deflateBound(&z, static_cast<uLong>(s.size())) + 32, '\0');
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(s.data())), z.avail_in = static_cast<uInt>(s.size());
    z.next_out = reinterpret_cast<Bytef*>(out.data()), z.avail_out = static_cast<uInt>(out.size());
    deflate(&z, Z_FINISH);
    out.resize(z.total_out);
    deflateEnd(&z);
    return out;
}

std::string outcome(Unpacked u, std::string_view out) { return std::string(u == Unpacked::kWhole ? "whole" : unpacked_why(u)) + " " + std::to_string(out.size()); }

void inflating() {
    std::string text;
    for (int i = 0; i < 40'000; ++i) text += std::to_string(i) + ",";
    const std::string z = packed(text, 15), gz = packed(text, 31), raw = packed(text, -15);
    const auto to = [&](std::string_view in, Packed how, u64 most) {
        std::string out;
        const Unpacked u = inflate_to(in, how, most, &out);
        return outcome(u, out) + (text.starts_with(out) ? "" : ", other text");
    };
    const std::string n = std::to_string(text.size());
    check("zlib", to(z, Packed::kZlib, text.size()), "whole " + n);
    check("gzip", to(gz, Packed::kGzip, text.size()), "whole " + n);
    check("raw", to(raw, Packed::kRaw, text.size()), "whole " + n);
    check("either, a zlib", to(z, Packed::kAny, text.size()), "whole " + n);
    check("either, a gzip", to(gz, Packed::kAny, text.size()), "whole " + n);
    check("one byte more than allowed: what fits", to(z, Packed::kZlib, text.size() - 1), "larger than blit unpacks " + std::to_string(text.size() - 1));
    check("cut short: what came", to(std::string_view(z).substr(0, z.size() - 4), Packed::kZlib, 1u << 30), "cut short " + n);
    std::string bad = z;
    bad.back() = static_cast<char>(bad.back() ^ 1);  // (its sum)
    check("its sum another", to(bad, Packed::kZlib, 1u << 30), "damaged " + n);
    check("not a zlib", to("hello, world", Packed::kZlib, 1u << 30), "damaged 0");
    check("nothing", to("", Packed::kGzip, 1u << 30), "cut short 0");

    // gzip's members are one file; padding after them is none.
    std::string out;
    u64 used = 0;
    const std::string two = packed("first ", 31) + packed("second", 31);
    check("members, one after another", inflate_to(two, Packed::kGzip, 100, &out, {}, &used) == Unpacked::kWhole && used == two.size() ? out : "", "first second");
    out.clear();
    check("padding after them", inflate_to(two + std::string(512, '\0'), Packed::kGzip, 100, &out, {}, &used) == Unpacked::kWhole && used == two.size() ? out : "", "first second");
    out.clear();
    check("the first alone", inflate_to(two, Packed::kGzipMember, 100, &out, {}, &used) == Unpacked::kWhole && used == packed("first ", 31).size() ? out : "", "first ");
    out = "kept ", check("onto what is there, its limit its own", inflate_to(two, Packed::kGzip, 12, &out) == Unpacked::kWhole ? out : "", "kept first second");
    std::stop_source stop;
    stop.request_stop();
    out.clear();
    check("stopped", outcome(inflate_to(gz, Packed::kGzip, 1u << 30, &out, stop.get_token()), out), "Stopped 0");

    // A size said before it: that many bytes, or none.
    check("as many as it says", inflate_exact(z, Packed::kZlib, text.size(), &out) && out == text);
    check("fewer than it says", !inflate_exact(z, Packed::kZlib, text.size() + 1, &out) && out.empty());
    check("more than it says", !inflate_exact(z, Packed::kZlib, text.size() - 1, &out) && out.empty());
    check("a size no deflate packs so small: no room made for it", !inflate_exact(z, Packed::kZlib, 1ull << 62, &out) && out.empty());
    const std::string zeros = packed(std::string(4u << 20, '\0'), -15);
    check("the most deflate packs", inflate_exact(zeros, Packed::kRaw, 4u << 20, &out) && out == std::string(4u << 20, '\0'));
    check("nothing, packed", inflate_exact(packed("", 15), Packed::kZlib, 0, &out) && out.empty());
    std::string room(text.size() + 1, '!');
    check("into room there already", inflate_exact(raw, Packed::kRaw, room.data(), text.size()) && room == text + "!");
    check("into too little of it", !inflate_exact(raw, Packed::kRaw, room.data(), text.size() - 1) && room.back() == '!');
    check("into too much of it", !inflate_exact(raw, Packed::kRaw, room.data(), text.size() + 1));

    std::string why;
    out.clear();
    check("a gzipped file: why not", gunzip("\x1f\x8b junk", &out, 100, &why) ? "" : why, "its gzip is damaged");
    out.clear();
    check("a gzipped file, too large", gunzip(gz, &out, 100, &why) ? "" : why, "larger than blit unpacks");
}

void entities() {
    check("the five", entities_read("&lt;a b=&quot;c&quot;&gt; &amp;&amp; &apos;d&apos;"), "<a b=\"c\"> && 'd'");
    check("each read once", entities_read("&amp;lt; &amp;#65;"), "&lt; &#65;");
    check("HTML's names, a letter's case its own", entities_read("&eacute;&Eacute; &rarr; &hellip; &alpha;&Omega; &zwnj;|&thetasym;"), "é\xC3\x89 → … αΩ \xE2\x80\x8C|ϑ");
    check("by number", entities_read("&#233;&#xE9;&#XE9; &#10;&#x1F600;&#x0010FFFF;"), "ééé \n😀\xF4\x8F\xBF\xBF");
    const std::string none = "a & b && &; &#; &#x; &nosuch; &amp &#0; &#xD800; &#x110000; &#12a; &# 65; &AMP; &#-5; &#99999999999; &";
    check("what is none stays as written", entities_read(none), none);
    check("a no-break space", entities_read("a&nbsp;b&#160;c"), "a\xC2\xA0""b\xC2\xA0""c");
    check("one as a space", entities_read("a&nbsp;b&#xA0;c", " "), "a b c");
    std::string out;
    check("how long one is", std::to_string(entity_at("&amp;c", &out)) + std::to_string(entity_at("&amp", &out)) + std::to_string(entity_at("amp;", &out)) + out, "500&");
    check("written", entities_written("<a b=\"c\"> && 'é'"), "&lt;a b=&quot;c&quot;&gt; &amp;&amp; 'é'");
    check("written and read", entities_read(entities_written("&lt; <&amp;>\"")), "&lt; <&amp;>\"");
}

void json_comments() {
    check("comments and commas out", json::plain("{ // a\n \"b\": 1, /* c */ \"d\": [1, 2, /* e */ // f\n ], }"), "{  \n \"b\": 1,   \"d\": [1, 2    \n ] }");
    check("what only looks like them", json::plain(R"({"a": "// b, ] /* \" , }", "c": "\\"})"), R"({"a": "// b, ] /* \" , }", "c": "\\"})");
    check("a comment is a space", json::plain("[1/**/2]"), "[1 2]");
    check("no end", json::plain("[1, /* 2") + "|" + json::plain("[\"a\\") + "|" + json::plain("[1,"), "[1,  |[\"a\\|[1,");
    check("keys with no quotes stay", json::plain("{a: 'b'}"), "{a: 'b'}");
    check("a script's", json::plain(R"({a: 'b "c" \'d\'', $e_1 : true, "f": [null, 1e5,],})", true), R"({"a": "b \"c\" 'd'", "$e_1" : true, "f": [null, 1e5]})");
    json::Doc d;
    check("and it is JSON", d.parse(json::plain("{signal: [{name: 'clk', wave: 'p...'}, {}, /* gap */]} // end", true)) && d.root()["signal"].size() == 2);
}

std::string npy_said(const std::string& bytes, NpyCheck as = NpyCheck::kWhole) {
    NpyHeader h;
    std::string why;
    if (!npy_header(bytes, &h, &why, as)) return why;
    return h.descr + " " + h.shape_text() + " " + h.kind + std::to_string(h.size) + (h.fortran ? " fortran" : "") + (h.swap ? " swapped" : "") + " at " + std::to_string(h.data_at) + " mod 64 " + std::to_string(h.data_at % 64);
}

std::string npy_of(const std::string& head, const std::string& values) {
    std::string out("\x93NUMPY\x01\x00", 8);
    out += static_cast<char>(head.size() & 0xff), out += static_cast<char>(head.size() >> 8);
    return out + head + values;
}

void npy() {
    const std::string a = npy_write({2, 3}, {1, 2, 3, 4, 5, 6});
    check("written: as NumPy writes it", a.substr(10, 60), "{'descr': '<f4', 'fortran_order': False, 'shape': (2, 3), } ");
    check("and read", npy_said(a), "<f4 (2, 3) f4 at 128 mod 64 0");
    check("a newline ends its header", a[127] == '\n' && a.size() == 128 + 24);
    for (const std::vector<u64>& shape : {std::vector<u64>{}, {5}, {0, 7}, {123456, 123456, 3}})
        check("shapes", npy_said(npy_write(npy_descr('u', 1), shape, ""), NpyCheck::kHeader), "|u1 " + npy_shape_text(shape) + " u1 at 128 mod 64 0");
    check("Fortran's order, its bytes the other way", npy_said(npy_of("{'descr': '>i2', 'fortran_order': True, 'shape': (2,), }\n", "abcd")), ">i2 (2,) i2 fortran swapped at 67 mod 64 3");
    check("characters, four bytes each", npy_said(npy_of("{'descr': '<U3', 'fortran_order': False, 'shape': (), }\n", std::string(12, 'a'))), "<U3 () U12 at 66 mod 64 2");
    check("cut short", npy_said(a.substr(0, a.size() - 1)), "the .npy is cut short: 23 bytes for 6 values");
    check("its header alone", npy_said(a.substr(0, a.size() - 1), NpyCheck::kHeader), "<f4 (2, 3) f4 at 128 mod 64 0");
    check("its header cut short", npy_said(a.substr(0, 100)), "the .npy's header is cut short");
    check("not one", npy_said("PK\3\4 and the rest"), "not a NumPy array (.npy)");
    check("no shape", npy_said(npy_of("{'descr': '<f4', }", "")), "the .npy's header gives no shape");
    check("no type", npy_said(npy_of("{'shape': (2,), }", "")), "the .npy's header names no type");
    check("a shape past any file", npy_said(npy_of("{'descr': '<f4', 'shape': (4294967296, 4294967296, 2), }", "")), "an array of shape (4294967296, 4294967296, 2): more than a file can hold");
    const std::string small = npy_of("{'descr': '|V2', 'fortran_order': False, 'shape': (1,), }", "ab");
    check("a type not read", npy_said(small), "an array of |V2 (Python objects, dates or another type that is not read)");
    check("but where any is", npy_said(small, NpyCheck::kAnyType), "|V2 (1,) V2 at 67 mod 64 3");
    check("objects are none", npy_said(npy_of("{'descr': '|O', 'fortran_order': False, 'shape': (1,), }", "ab"), NpyCheck::kAnyType), "an array of |O (Python objects, dates or another type that is not read)");
    check("fields", npy_said(npy_of("{'descr': [('a', '<f4')], 'fortran_order': False, 'shape': (1,), }", "abcd")), "an array of named fields (a structured type), which is not read");
}

void hashes() {
    const auto hex = [](u64 v) {
        char b[24];
        std::snprintf(b, sizeof b, "%llx", static_cast<unsigned long long>(v));
        return std::string(b);
    };
    // (The hash's own published values.)
    check("FNV-1a, 64 bits", hex(fnv1a("")) + " " + hex(fnv1a("a")) + " " + hex(fnv1a("foobar")), "cbf29ce484222325 af63dc4c8601ec8c 85944171f73967e8");
    check("FNV-1a, 32 bits", hex(fnv1a32("")) + " " + hex(fnv1a32("a")) + " " + hex(fnv1a32("foobar")), "811c9dc5 e40c292c bf9cf968");
    check("one text after another", fnv1a("bar", fnv1a("foo")) == fnv1a("foobar"));
    // The start blit's own files are named by (a folder's history, its
    // session): another would lose them all.
    check("the names on disk", hex(fnv1a("", kFnvShortStart)) + " " + hex(fnv1a("/home/ann/p", kFnvShortStart)), "14650fb0739d0383 11b6a64bab6edc88");
}

}  // namespace

int main() {
    inflating();
    entities();
    json_comments();
    npy();
    hashes();
    check("a symbol's key", symbol_key("init", "") + ", " + symbol_key("init", "uart.c"), "init, init (uart.c)");
    if (!failed) std::printf("formats: all passed\n");
    return failed != 0;
}
