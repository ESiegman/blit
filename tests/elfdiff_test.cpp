// Two ELF files compared (src/core/elfdiff.hpp, blit --diff a.elf b.elf):
// small ELFs made here, byte by byte (a Mac's compilers make no ELF), with
// the sections and symbols each case needs.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "elfdiff.hpp"
#include "hexdiff.hpp"

using namespace blit;

namespace {

int failed = 0;

void check(const char* what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what, got.c_str());
    ++failed;
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

struct Sec {
    std::string name;
    u32 type = 1;  // PROGBITS
    u64 flags = 2;  // ALLOC
    std::string bytes;  // (NOBITS: its size in `size`)
    u64 size = 0;
};
struct Sym {
    std::string name;
    u8 type = 2;  // FUNC
    u8 bind = 1;  // GLOBAL
    u16 shndx = 1;
    u64 value = 0, size = 0;
};

void put(std::string* b, u64 v, int n) {
    for (int i = 0; i < n; ++i) b->push_back(static_cast<char>((v >> (8 * i)) & 0xff));
}
void put_at(std::string* b, size_t at, u64 v, int n) {
    for (int i = 0; i < n; ++i) (*b)[at + i] = static_cast<char>((v >> (8 * i)) & 0xff);
}

// An ELF64, little-endian, x86-64 executable with these sections (after the
// null one) and then .symtab, .strtab and .shstrtab.
std::string make_elf(std::vector<Sec> secs, const std::vector<Sym>& syms, u64 entry = 0x1000) {
    std::string strtab(1, '\0'), symtab(24, '\0');
    for (const Sym& y : syms) {
        const u64 name = strtab.size();
        strtab += y.name + '\0';
        put(&symtab, name, 4);
        put(&symtab, static_cast<u64>(y.bind << 4 | y.type), 1);
        put(&symtab, 0, 1);
        put(&symtab, y.shndx, 2);
        put(&symtab, y.value, 8);
        put(&symtab, y.size, 8);
    }
    const u32 first_extra = static_cast<u32>(secs.size()) + 1;
    secs.push_back({".symtab", 2, 0, symtab, 0});
    secs.push_back({".strtab", 3, 0, strtab, 0});
    std::string shstr(1, '\0');
    std::vector<u64> names;
    for (const Sec& s : secs) names.push_back(shstr.size()), shstr += s.name + '\0';
    names.push_back(shstr.size());
    shstr += ".shstrtab";
    shstr += '\0';
    secs.push_back({".shstrtab", 3, 0, shstr, 0});

    std::string b(64, '\0');
    b.replace(0, 4, "\x7f" "ELF");
    b[4] = 2, b[5] = 1, b[6] = 1;
    put_at(&b, 16, 2, 2);   // EXEC
    put_at(&b, 18, 62, 2);  // x86-64
    put_at(&b, 20, 1, 4);
    put_at(&b, 24, entry, 8);
    std::vector<u64> offs;
    for (const Sec& s : secs) {
        offs.push_back(b.size());
        if (s.type != 8) b += s.bytes;
    }
    while (b.size() % 8) b.push_back('\0');
    const u64 shoff = b.size();
    b.append(64, '\0');  // (the null section)
    for (size_t i = 0; i < secs.size(); ++i) {
        const Sec& s = secs[i];
        put(&b, names[i], 4);
        put(&b, s.type, 4);
        put(&b, s.flags, 8);
        put(&b, 0, 8);
        put(&b, offs[i], 8);
        put(&b, s.type == 8 ? s.size : s.bytes.size(), 8);
        put(&b, s.type == 2 ? first_extra + 1 : 0, 4);  // (.symtab's link: .strtab)
        put(&b, s.type == 2 ? 1 : 0, 4);
        put(&b, s.type == 2 ? 8 : 1, 8);
        put(&b, s.type == 2 ? 24 : 0, 8);
    }
    put_at(&b, 40, shoff, 8);
    put_at(&b, 52, 64, 2);
    put_at(&b, 58, 64, 2);
    put_at(&b, 60, secs.size() + 1, 2);
    put_at(&b, 62, secs.size(), 2);  // (.shstrtab, the last)
    return b;
}

std::shared_ptr<const Elf> read(const std::string& bytes) {
    std::string why;
    auto e = Elf::read(bytes, &why);
    if (!e) std::printf("FAIL: the test's ELF is not read: %s\n", why.c_str()), ++failed;
    return e;
}

int diff(const std::string& a, const std::string& b, std::string* out) {
    auto ea = read(a), eb = read(b);
    if (!ea || !eb) return -1;
    return elf_diff(*ea, *eb, "a.elf", "b.elf", out);
}

}  // namespace

int main() {
    const std::vector<Sec> secs = {{".text", 1, 6, std::string(64, '\x90')}, {".data", 1, 3, std::string(16, '\1')}, {".bss", 8, 3, {}, 32}};
    const std::vector<Sym> syms = {{"main", 2, 1, 1, 0x1000, 40}, {"helper", 2, 1, 1, 0x1028, 24}, {"counter", 1, 1, 2, 0x2000, 8}};
    const std::string base = make_elf(secs, syms);
    std::string out;

    // The same bytes: identical, 0.
    check("identical: 0", diff(base, base, &out) == 0, out);
    check("identical: said", has(out, "identical"), out);

    // A section grown, one added, one gone; a symbol grown, one added, one gone.
    {
        std::vector<Sec> s2 = secs;
        s2[0].bytes = std::string(96, '\x90');  // .text 64 -> 96
        s2.erase(s2.begin() + 1);              // .data gone
        s2.push_back({".rodata", 1, 2, std::string(10, 'x')});
        const std::vector<Sym> y2 = {{"main", 2, 1, 1, 0x1000, 72}, {"counter", 1, 1, 3, 0x2000, 8}, {"fresh", 2, 1, 1, 0x1048, 16}};
        const std::string other = make_elf(s2, y2, 0x1010);
        check("changed: 1", diff(base, other, &out) == 1, out);
        check("section grown", has(out, "~ .text") && has(out, "64 -> 96  (+32)"), out);
        check("section removed", has(out, "- .data"), out);
        check("section added", has(out, "+ .rodata"), out);
        check("bss unchanged", !has(out, ".bss"), out);
        check("symbol grown", has(out, "~ main") && has(out, "40 -> 72  (+32)"), out);
        check("symbol removed", has(out, "- helper"), out);
        check("symbol added", has(out, "+ fresh"), out);
        check("symbol unchanged", !has(out, "counter"), out);
        check("entry", has(out, "~ entry        0x1000 -> 0x1010"), out);
        check("totals: sections", has(out, "sections       6 -> 6  (1 added, 1 removed, 4 changed)"), out);
        check("totals: symbols", has(out, "symbols        3 -> 3  (1 added, 1 removed, 1 changed)"), out);
        check("totals: loaded", has(out, "loaded bytes   112 -> 138  (+26)"), out);
        // And the other way round: what was added is removed.
        diff(other, base, &out);
        check("reversed", has(out, "+ .data") && has(out, "- .rodata") && has(out, "40  (-32)"), out);
    }

    // The same sizes, other bytes: the section said to differ, 1.
    {
        std::vector<Sec> s2 = secs;
        s2[0].bytes[10] = '\xcc';
        check("bytes: 1", diff(base, make_elf(s2, syms), &out) == 1, out);
        check("bytes: said", has(out, "~ .text") && has(out, "same size, bytes differ"), out);
        check("bytes: no symbols", !has(out, "\nsymbols:"), out);
    }

    // Two local symbols of one name, from two files: two symbols.
    {
        const std::vector<Sym> y1 = {{"a.c", 4, 0, 0xfff1}, {"tmp", 2, 0, 1, 0x1000, 8}, {"b.c", 4, 0, 0xfff1}, {"tmp", 2, 0, 1, 0x1008, 8}};
        std::vector<Sym> y2 = y1;
        y2[3].size = 12;
        diff(make_elf(secs, y1), make_elf(secs, y2), &out);
        check("locals by file", has(out, "~ tmp (b.c)") && !has(out, "tmp (a.c)"), out);
        // The Compare tab's table (hexdiff.hpp) goes by the same.
        const std::string a = make_elf(secs, y1), b = make_elf(secs, y2);
        const auto lines = [&](const std::string& was, const std::string& now) { return hex_diff_lay(was, now, hex_diff(was, now), "a.elf", "b.elf").text; };
        out = lines(a, b);
        check("locals by file, in the table", has(out, "  tmp (b.c)                                   8          12  +4\n") && !has(out, "tmp (a.c)"), out);
        // Sections of one name, as an object file's: added up.
        std::vector<Sec> s1 = secs, s2 = secs;
        s1.push_back({".text", 1, 6, "1234"}), s2.push_back({".text", 1, 6, "12345678"});
        std::swap(s1[0].bytes, s1.back().bytes), std::swap(s2[0].bytes, s2.back().bytes);
        out = lines(make_elf(s1, y1), make_elf(s2, y1));
        check("sections of one name, in the table", has(out, "  .text                                      68          72  +4\n"), out);
        // A name longer than any buffer (a template's): whole, its sizes after it.
        const std::string endless(3000, 't');
        std::vector<Sym> n1 = y1, n2 = y1;
        n1[3].name = n2[3].name = endless, n2[3].size = 12;
        diff(make_elf(secs, n1), make_elf(secs, n2), &out);
        const size_t name_at = out.find(endless);
        check("a name of 3000 bytes keeps its sizes", name_at != std::string::npos && out.substr(name_at, out.find('\n', name_at) - name_at).find("8 -> 12") != std::string::npos, out);
        const std::string deep(40, 'd');
        y2[3].name = deep;
        out = lines(a, make_elf(secs, y2));
        check("a long name keeps its file", has(out, "  " + deep.substr(0, 26) + ".. (b.c)"), out);
        // Names with letters of two bytes: cut between letters, and their columns as wide as any.
        std::string accents;
        for (int i = 0; i < 40; ++i) accents += "\xC3\xA9";
        y2[3].name = accents;
        out = hex_diff_lay(a, make_elf(secs, y2), {}, "ab" + accents, "m\xC3\xB3tor").text;
        check("names cut between letters, in the heading", has(out, "Sections                              ab" + accents.substr(0, 16) + "  m\xC3\xB3tor       change\n"), out);
        check("and in the rows", has(out, "  " + accents.substr(0, 52) + ".. (b.c)     (none)          12  new\n"), out);
    }

    // Bytes compared: far apart, moved a long way, and each change's line in the text.
    {
        std::string a(300'000, '\0');
        u32 x = 1;
        for (char& c : a) x = x * 1664525 + 1013904223, c = static_cast<char>(x >> 24);
        const auto said = [&](const std::string& b) {
            std::string s;
            for (const HexHunk& h : hex_diff(a, b)) s += std::to_string(h.a) + "+" + std::to_string(h.an) + "/" + std::to_string(h.b) + "+" + std::to_string(h.bn) + " ";
            return s;
        };
        check("the same bytes", said(a).empty(), said(a));
        std::string b = a;
        b[5] ^= 1, b[65536] ^= 1, b[299'999] ^= 1;
        check("bytes changed far apart", said(b) == "5+1/5+1 65536+1/65536+1 299999+1/299999+1 ", said(b));
        b = a;
        b[200'000] ^= 1;
        b.insert(100'000, std::string(500, '\x55'));
        check("many bytes put in", said(b) == "100000+0/100000+500 200000+1/200500+1 ", said(b));
        b = a;
        b.erase(100'003, 1000);
        b[50'000] ^= 1;
        check("many taken out, past the first change", said(b) == "50000+1/50000+1 100003+1000/100003+0 ", said(b));
        b = a;
        for (size_t i = 100; i < b.size(); i += 1000) b[i] ^= 1;
        const HexDiffText t = hex_diff_lay(a, b, hex_diff(a, b), "a", "b");
        size_t line = 0, at = 0, right = 0;
        for (const u64 l : t.hunk_lines) {
            for (; line < l; ++line) at = t.text.find('\n', at) + 1;
            right += t.text.compare(at, 5, "@@ a ") == 0;
        }
        check("each change's line", t.hunk_lines.size() == 300 && right == 300, std::to_string(right) + " of " + std::to_string(t.hunk_lines.size()));
    }

    // Files: one that is no ELF is trouble (2); is_elf by the first bytes.
    {
        const std::string dir = std::string(std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp") + "/";
        const std::string pa = dir + "blit_elfdiff_a.elf", pb = dir + "blit_elfdiff_b.txt";
        if (FILE* f = std::fopen(pa.c_str(), "wb")) std::fwrite(base.data(), 1, base.size(), f), std::fclose(f);
        if (FILE* f = std::fopen(pb.c_str(), "wb")) std::fputs("just text\n", f), std::fclose(f);
        check("file_is_elf", file_is_elf(pa) && !file_is_elf(pb) && !file_is_elf(dir + "blit_elfdiff_none"));
        check("files: same", elf_diff_files(pa, pa, &out) == 0, out);
        check("files: not an ELF", elf_diff_files(pa, pb, &out) == 2 && has(out, "not an ELF"), out);
        check("files: missing", elf_diff_files(pa, dir + "blit_elfdiff_none", &out) == 2, out);
        std::remove(pa.c_str());
        std::remove(pb.c_str());
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("elfdiff: all passed\n");
    return failed ? 1 : 0;
}
