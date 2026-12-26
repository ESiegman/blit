// A struct's layouts planned and made (src/editor/layoutplan.hpp,
// layoutread.hpp, layoutedit.hpp): the sources of tests/datalayout, with the
// debug information GCC and Clang gave them (its make.sh), and the count of
// cache lines held against a cache simulated here.
//   blit_datalayout_test DIR
//   blit_datalayout_test --page OBJECT STRUCT LINE SOURCE...
//   blit_datalayout_test --change LAYOUT OBJECT STRUCT OUT SOURCE...   (the sources changed, into OUT)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <list>
#include <string>
#include <unordered_map>

#include "binfile.hpp"
#include "debuginfo.hpp"
#include "fsio.hpp"
#include "layoutedit.hpp"

using namespace blit;

namespace {

int failed = 0;
std::string dir;

void check(const std::string& what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what.c_str(), got.c_str());
    ++failed;
}
void same(const std::string& what, const std::string& got, const std::string& want) { check(what, got == want, "got:\n" + got + "\nwant:\n" + want); }

std::string file(const std::string& path) {
    std::string b, why;
    check("read " + path, fs_read_whole(path, &b, &why, u64{64} << 20, {}), why);
    return b;
}

struct Planned {
    std::vector<LayoutSource> files;
    LayoutText text;
    LayoutCode code;
    LayoutStruct s;
    std::vector<DataLayout> all;
    std::string why;
};

// A struct found in the first of the files by its name, with no compiler's word of it.
Planned read(std::vector<LayoutSource> files, const std::string& name) {
    Planned p;
    p.files = std::move(files);
    p.files.insert(p.files.begin(), {"?", name});  // (the name, to be on)
    if (!layout_text(p.files, 0, 0, &p.text, &p.why)) return p;
    p.code = layout_code(p.files, p.text);
    return p;
}
// Its layout made up: `sizes` of its fields, each aligned to itself (or to `aligns`).
void laid(Planned& p, const std::vector<u64>& sizes, const std::vector<u64>& aligns = {}) {
    p.s = {};
    p.s.name = p.text.name;
    std::vector<size_t> order;
    for (size_t i = 0; i < p.text.decls.size(); ++i) {
        LayoutField f;
        for (const LayoutDeclarator& n : p.text.decls[i].names) f.names.push_back(n.name);
        f.size = sizes.at(i), f.align = aligns.empty() ? sizes[i] : aligns.at(i), f.part = p.text.decls[i].part;
        p.s.align = std::max(p.s.align, f.align);
        p.s.fields.push_back(f);
        order.push_back(i);
    }
    const LayoutGroup g = layout_place(p.s, order, 0);
    p.s.size = g.size;
    for (size_t i = 0; i < order.size(); ++i) p.s.fields[i].at = g.at[i];
    p.all = data_layouts(p.s, p.code.loops);
}
bool compiled(Planned& p, const std::string& object) {
    BinInput in;
    in.path = object, in.bytes = std::make_shared<const std::string>(file(object));
    const std::shared_ptr<const BinFile> f = bin_read(std::move(in), &p.why);
    const auto info = f ? DebugInfo::read(f, {}, &p.why) : nullptr;
    if (!info || p.text.decls.empty() || !layout_struct(*info, p.text, p.files[p.text.file].path, &p.s, &p.why)) return false;
    p.all = data_layouts(p.s, p.code.loops);
    return true;
}

std::string text_after(const Planned& p, const LayoutChange& c, size_t f) {
    const auto it = c.files.find(f);
    return it == c.files.end() ? p.files[f].text : plan_made(p.files[f].text, it->second);
}
LayoutChange change(const Planned& p, DataLayout::Kind k) {
    for (const DataLayout& d : p.all)
        if (d.kind == k) return layout_change(p.files, p.text, p.code, d);
    LayoutChange none;
    none.why = "no such layout";
    return none;
}

// What a change makes of sources written here, for the tests: each file
// after it, then what it leaves; or why it can't be made. The struct is S,
// its fields each as large as `sizes` says.
std::string made(DataLayout::Kind k, std::vector<LayoutSource> files, const std::vector<u64>& sizes, const std::vector<u64>& aligns = {}) {
    Planned p = read(std::move(files), "S");
    if (!p.why.empty()) return p.why;
    laid(p, sizes, aligns);
    const LayoutChange c = change(p, k);
    if (!c.why.empty()) return "not: " + c.why;
    std::string out;
    for (size_t f = 1; f < p.files.size(); ++f) {
        std::string now = text_after(p, c, f);
        // (What the type of its arrays has is tested by itself.)
        if (const size_t a = now.find("\n// S in "); a != std::string::npos) now.erase(a, now.find("\n};", a) + 3 - a);
        for (const char* h : {"#include <cstddef>\n", "#include <iterator>\n", "#include <vector>\n"})
            if (const size_t a = now.find(h); a != std::string::npos) now.erase(a, std::string(h).size());
        out += now;
    }
    for (const LayoutPlace& l : c.left) out += "left " + std::to_string(layout_line_of(p.files[l.file].text, l.at)) + ": " + l.why + "\n";
    for (const LayoutPlace& l : c.stay) out += "stay " + std::to_string(layout_line_of(p.files[l.file].text, l.at)) + ": " + l.why + "\n";
    return out;
}
// What the loops of sources use of S: "f:LINE ps in order, step 1: x y*" (* written).
std::string loops_of(std::vector<LayoutSource> files) {
    const Planned p = read(std::move(files), "S");
    if (!p.why.empty()) return p.why;
    std::string out;
    for (const LayoutLoop& l : p.code.loops) {
        out += l.function + ":" + std::to_string(l.line) + " " + l.over + (l.in_order ? "" : " in no order") + (l.step > 1 ? " by " + std::to_string(l.step) : "") + ":";
        for (const size_t f : l.used) out += " " + (p.text.decls[f].names.empty() ? std::string("?") : p.text.decls[f].names[0].name) + (std::ranges::contains(l.written, f) ? "*" : "");
        out += "\n";
    }
    return out;
}

int shown(int argc, char** argv, bool page) {
    int a = 2;
    const int kind = page ? 0 : std::atoi(argv[a++]);
    const std::string object = argv[a++], name = argv[a++], last = argv[a++];
    std::vector<LayoutSource> files;
    for (; a < argc; ++a) files.push_back({argv[a], file(argv[a])});
    Planned p = read(std::move(files), name);
    if (!compiled(p, object)) return std::printf("%s\n", p.why.c_str()), 1;
    if (page) {
        LayoutPage g;
        g.line = static_cast<u32>(std::atoi(last.c_str()));
        g.path = p.files[p.text.file].path, g.at = p.text.line;
        std::printf("%s", layout_page(p.s, p.all, p.code.loops, g).c_str());
        return 0;
    }
    const LayoutChange c = change(p, static_cast<DataLayout::Kind>(kind));
    if (!c.why.empty()) return std::printf("not converted: %s\n", c.why.c_str()), 1;
    for (const LayoutPlace& l : c.left) std::printf("left: %s:%u: %s\n", p.files[l.file].path.c_str(), layout_line_of(p.files[l.file].text, l.at), l.why.c_str());
    for (const LayoutPlace& l : c.stay) std::printf("stays: %s:%u: %s\n", p.files[l.file].path.c_str(), layout_line_of(p.files[l.file].text, l.at), l.why.c_str());
    for (size_t f = 1; f < p.files.size(); ++f) {
        std::string err;
        const std::string to = last + "/" + p.files[f].path.substr(p.files[f].path.rfind('/') + 1);
        if (!fs_write(to, text_after(p, c, f), &err)) return std::printf("%s: %s\n", to.c_str(), err.c_str()), 1;
    }
    return failed != 0;
}

// ---------------------------------------------------------------- the count

// The misses of a cache of 2 KB (LRU, whole) with lines of `line` bytes, an
// element: the loop run over arrays several times as large, each field's bytes
// asked for in turn.
double simulated(const LayoutStruct& s, const DataLayout& how, const LayoutLoop& loop, u32 line) {
    constexpr size_t kElements = 4096;
    const size_t most = 2048 / line;
    double sum = 0;
    u32 starts = 0;
    for (u64 begin = 0; begin < line; begin += 16, ++starts) {
        std::vector<u64> order(kElements);
        for (size_t i = 0; i < order.size(); ++i) order[i] = i * loop.step;
        u64 x = 1;
        if (!loop.in_order)
            for (size_t i = order.size() - 1; i; --i) {
                x = x * 6364136223846793005ull + 1442695040888963407ull;
                std::swap(order[i], order[(x >> 33) % (i + 1)]);
            }
        std::list<u64> lines;
        std::unordered_map<u64, std::list<u64>::iterator> at;
        u64 missed = 0;
        for (const u64 i : order)
            for (size_t g = 0; g < how.groups.size(); ++g)
                for (size_t f = 0; f < how.groups[g].fields.size(); ++f) {
                    const size_t field = how.groups[g].fields[f];
                    if (!std::ranges::contains(loop.used, field)) continue;
                    const u64 a = (u64{g} << 32) + begin / std::max<u64>(16, how.groups[g].align) * std::max<u64>(16, how.groups[g].align) + i * how.groups[g].size + how.groups[g].at[f];
                    for (u64 l = a / line; l <= (a + s.fields[field].size - 1) / line; ++l) {
                        if (const auto it = at.find(l); it != at.end()) {
                            lines.splice(lines.begin(), lines, it->second);
                            continue;
                        }
                        ++missed;
                        lines.push_front(l), at[l] = lines.begin();
                        if (lines.size() > most) at.erase(lines.back()), lines.pop_back();
                    }
                }
        sum += static_cast<double>(missed) / kElements;
    }
    return sum / starts;
}

// Each layout's count beside a cache's, and the order of any two of them.
void counted(const std::string& what, const LayoutStruct& s, const std::vector<LayoutLoop>& loops) {
    const std::vector<DataLayout> all = data_layouts(s, loops);
    for (const u32 line : {64u, 128u})
        for (const LayoutLoop& l : loops) {
            std::vector<std::pair<double, double>> n;
            for (const DataLayout& d : all) {
                n.emplace_back(layout_lines(s, d, l, line), simulated(s, d, l, line));
                // (In no order, some are still in the cache from an element before.)
                const auto [said, was] = n.back();
                check(what + " " + l.over + ", " + layout_title(d.kind) + ", " + std::to_string(line), std::abs(said - was) <= (l.in_order ? 0.02 : 0.15) * std::max(was, 0.1), std::to_string(said) + " said, " + std::to_string(was) + " in a cache");
            }
            for (const auto& a : n)
                for (const auto& b : n)
                    if (a.first < b.first - 0.05) check(what + " " + l.over + ": the order of two layouts, " + std::to_string(line), a.second < b.second);
        }
}

LayoutStruct made_of(const std::vector<u64>& sizes) {
    LayoutStruct s;
    std::vector<size_t> order;
    for (size_t i = 0; i < sizes.size(); ++i) {
        LayoutField f;
        f.names = {"f" + std::to_string(i)};
        f.size = sizes[i], f.align = std::min<u64>(8, sizes[i] & (~sizes[i] + 1));
        s.align = std::max(s.align, f.align);
        s.fields.push_back(f);
        order.push_back(i);
    }
    const LayoutGroup g = layout_place(s, order, 0);
    for (size_t i = 0; i < order.size(); ++i) s.fields[i].at = g.at[i];
    s.name = "S", s.size = g.size;
    return s;
}
LayoutLoop over(const std::string& name, std::vector<size_t> used, bool in_order = true, u64 step = 1) {
    LayoutLoop l;
    l.over = name, l.used = std::move(used), l.in_order = in_order, l.step = step;
    return l;
}

void the_count() {
    // (Of 64, 24, 56, 200 and 12 bytes: some on a line by themselves, some across two.)
    counted("a line's", made_of({1, 8, 4, 4, 4, 20, 4, 4, 4, 4}), {over("a", {1}), over("b", {2, 3, 4, 6}), over("c", {8, 9}, false), over("d", {3}, true, 2), over("all", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9})});
    counted("small", made_of({4, 8, 4}), {over("a", {0}), over("b", {0, 2}), over("c", {1}, false), over("d", {2}, true, 3)});
    counted("large", made_of({8, 100, 4, 80, 2, 1}), {over("a", {0, 5}), over("b", {2}), over("c", {1}, false), over("d", {0, 2, 4}, false)});
    counted("chars", made_of({1, 1, 1, 9}), {over("a", {0, 2}), over("b", {3}, true, 5)});
    // The smallest is only offered where it is smaller.
    const LayoutStruct s = made_of({1, 8, 1});
    std::string kinds;
    for (const DataLayout& d : data_layouts(s, {})) kinds += std::string(layout_title(d.kind)) + " " + std::to_string(d.bytes()) + "; ";
    same("no loops: only what makes it smaller, or takes it apart", kinds, "As written 24; Largest fields first 16; An array for each field 10; ");
}

// The struct of tests/datalayout, by both compilers: what bench.py counted
// (cachegrind, of the sources as blit converts them, GCC 16 at -O2, a run of
// Dec 24, 2026) beside what is said of it here.
struct Benched {
    u32 line;
    const char* loop;
    double written, first, apart, arrays;
};
constexpr Benched kBenched[] = {
    {64, "step", 1.000, 1.000, 0.625, 0.375},  {64, "total", 1.000, 1.000, 0.625, 0.141},  {64, "picked", 1.063, 1.063, 1.058, 1.018},  {64, "highest", 1.000, 1.000, 1.000, 0.125},
    {128, "step", 0.500, 0.500, 0.313, 0.188}, {128, "total", 0.500, 0.500, 0.313, 0.070}, {128, "picked", 1.028, 1.028, 1.024, 0.983}, {128, "highest", 1.000, 1.000, 0.625, 0.063},
};

Planned particle(const std::string& by) {
    Planned p = read({{"particle.hpp", file(dir + "/particle.hpp")}, {"sim.cpp", file(dir + "/sim.cpp")}}, "Particle");
    check("Particle, by " + by, compiled(p, dir + "/sim-" + by + ".o"), p.why);
    return p;
}
Planned sensor(const std::string& by) {
    Planned p = read({{"sensor.h", file(dir + "/sensor.h")}, {"sensor.c", file(dir + "/sensor.c")}}, "sensor");
    check("sensor, by " + by, compiled(p, dir + "/sensor-" + by + ".o"), p.why);
    return p;
}
std::string laid_out(const LayoutStruct& s) {
    std::string out = std::to_string(s.size) + ":";
    for (size_t i = 0; i < s.fields.size(); ++i) out += " " + s.field(i) + "@" + std::to_string(s.fields[i].at) + "+" + std::to_string(s.fields[i].size);
    return out;
}

void by_the_compilers() {
    for (const char* by : {"gcc", "clang"}) {
        const std::string who = std::string(", by ") + by;
        const Planned p = particle(by), c = sensor(by);
        same("where Particle's fields lie" + who, laid_out(p.s), "64: alive@0+1 mass@8+8 x@16+4 y@20+4 z@24+4 name@28+20 vx@48+4 vy@52+4 vz@56+4 id@60+4");
        same("and sensor's" + who, laid_out(c.s), "56: id@0+1 scale@8+8 kind@16+1 last@20+4 label@24+28 sum@52+4");
        for (const Benched& b : kBenched)
            for (const LayoutLoop& l : p.code.loops) {
                if (l.function != b.loop) continue;
                const double was[] = {b.written, b.first, b.apart, b.arrays};
                check("four layouts" + who, p.all.size() == 4);
                for (size_t i = 0; i < p.all.size(); ++i) {
                    const double n = layout_lines(p.s, p.all[i], l, b.line);
                    check(std::string("as benchmarked: ") + b.loop + ", " + layout_title(p.all[i].kind) + ", " + std::to_string(b.line) + who, std::abs(n - was[i]) < 0.07, std::to_string(n));
                    for (size_t j = 0; j < p.all.size(); ++j)
                        if (n < layout_lines(p.s, p.all[j], l, b.line) - 0.01) check(std::string("the order of two, as benchmarked: ") + b.loop + who, was[i] < was[j]);
                }
            }
        LayoutPage g;
        g.path = "/p/a dir/particle.hpp", g.at = 5, g.root = "/p";
        g.about.emplace_back(DataLayout::kSplit, "Converting leaves 1 place");
        g.notes.push_back("sim.cpp:3: memcpy() takes it as bytes");
        const std::string page = layout_page(p.s, p.all, p.code.loops, g);
        for (const char* row : {
                 "# Data layout: Particle\n\n[a dir/particle.hpp:5](</p/a dir/particle.hpp#L5>): 64 bytes, 7 bytes of them padding.",
                 "**An array for each field** brings in the fewest cache lines: 2.4 times fewer than now, over all its loops.",
                 "| Loop | Now | Used first | Used apart | Arrays |",
                 "| [step():12](sim.cpp#L12) | 1,000 | 1,000 | 625 | **375** |",
                 "| [picked():28](sim.cpp#L28) | **1,000** | **1,000** | **1,000** | **1,000** |",
                 "| **All, 64-byte lines** | 4,000 | 4,000 | 3,250 | **1,641** |",
                 "| **All, 128-byte lines** | 3,000 | 3,000 | 2,250 | **1,320** |",
                 "- [step():12](sim.cpp#L12) in sim.cpp goes through w.particles: reads vx, vy, vz; writes x, y, z\n",
                 "- [picked():28](sim.cpp#L28) in sim.cpp goes through w.particles in no order: reads mass\n",
                 "- [highest():34](sim.cpp#L34) in sim.cpp goes through w.particles, one element in 2: reads y\n",
                 "    0 |.......|mass   |x  |y  |z  |nam|\n      ^       ^^^^^^^^^^^^^^^^^^^^\n      e               |vx |vy |vz |id |\n                      ^^^^^^^^^^^^\n",
                 "**Used fields apart**: 64 bytes an element, in 2 arrays. Converting leaves 1 place\n",
                 "- sim.cpp:3: memcpy() takes it as bytes\n",
             })
            check(std::string("the page has ") + row + who, page.find(row) != std::string::npos, page);
        same("one to choose" + who, layout_offer(p.s, p.all, p.code.loops, 3, 64), "An array for each field: 1,641 cache lines, now 4,000; 57 bytes, now 64");
        check("C's, converted" + who, text_after(c, change(c, DataLayout::kSmallest), 2).contains("none = {.id = 0, .scale = 1.0, .kind = 'n', .last = 0, .label = \"none\", .sum = 0};"));
        check("each array of C's" + who, text_after(c, change(c, DataLayout::kArrays), 2).contains("static struct {\n    unsigned char id[SENSORS];\n    double scale[SENSORS];\n    unsigned char kind[SENSORS];\n    int last[SENSORS];\n    char label[SENSORS][28];\n    int sum[SENSORS];\n} sensors;\n"));
        same("nothing of it is left" + who, std::to_string(change(c, DataLayout::kArrays).left.size() + change(c, DataLayout::kArrays).stay.size() + change(p, DataLayout::kArrays).left.size() + change(p, DataLayout::kSplit).left.size()), "0");
    }
    Planned p = read({{"particle.hpp", file(dir + "/particle.hpp") + "struct Other { int a; };"}}, "Other");
    check("one the compiler does not know", !compiled(p, dir + "/sim-gcc.o"));
    same("said", p.why, "the compiler says nothing of Other when it compiles this file");
    p = read({{"particle.hpp", "\n\n\n\nstruct Particle { int id, weight; };"}}, "Particle");
    check("text newer than what was compiled", !compiled(p, dir + "/sim-gcc.o"));
    same("which field", p.why, "weight is not in what the compiler says of Particle");
    p = read({{"particle.hpp", "\n\n\n\nstruct Particle { int id; MOST(); };"}}, "Particle");
    check("a macro's fields", !compiled(p, dir + "/sim-gcc.o"));
    same("which", p.why, "alive is in what the compiler says of Particle, and not in what is written there");
    same("no struct", read({{"a.cpp", "int main() {}"}}, "S").why, "No struct at the cursor: on its name, or in its body");
}

// ---------------------------------------------------------------- the loops

const std::string kS = "struct S {\n    int a = 0;\n    double b = 0;\n    int c = 0;\n};\n";
const std::string kPlain = "struct S { int a; double b; int c; };\n";
const std::string kUses = "void f(std::vector<S>& v) {\n    for (auto& p : v) p.c = 1;\n}\n";

void the_loops() {
    const auto of = [](const std::string& code) { return loops_of({{"a.cpp", kPlain + code}}); };
    same("by index, in a while, back to front", of("int f(std::vector<S>& v) {\n    int n = 0;\n    for (size_t i = v.size(); i-- > 0;)\n        for (size_t j = 0; j < v.size(); j += 4) n += v[i].a * v[j].c;\n    size_t k = 0;\n    while (k < v.size()) v[k++].b = 1;\n    return n;\n}\n"),
         "f:4 v: a\nf:5 v by 4: c\nf:7 v: b*\n");
    same("by iterator and by pointer", of("int f(std::vector<S>& v, S* p, int m) {\n    int n = 0;\n    for (auto it = v.begin(); it != v.end(); ++it) n += it->a;\n    for (S* q = p; q != p + m; ++q) n += q->c;\n    for (int i = 0; i < m; ++i) n += p[i].a;\n    return n;\n}\n"),
         "f:4 v.begin(): a\nf:5 p: c\nf:6 p: a\n");
    same("an array of pointers, an index looked up", of("int f(std::vector<S*>& v, std::vector<S>& w, const int* at) {\n    int n = 0;\n    for (S* p : v) n += p->a;\n    for (int i = 0; i < 9; ++i) n += w[at[i]].c;\n    return n;\n}\n"), "f:4 v in no order: a\nf:5 w in no order: c\n");
    same("through the functions it gives them to", of("void h(S& p) { p.a += p.c; }\nvoid g(S& p) { h(p); }\nvoid f(std::vector<S>& v) {\n    for (S& p : v) g(p);\n}\n"), "f:5 v: a* c\n");
    same("one element is no loop", of("int f(std::vector<S>& v) { return v[0].a; }\n"), "");
    same("C", loops_of({{"a.c", "typedef struct { int a; double b; int c; } S;\nstatic S g[9];\nint f(void) {\n    int n = 0;\n    for (int i = 0; i < 9; i++) n += g[i].c;\n    return n;\n}\n"}}), "f:5 g: c\n");
}

// ---------------------------------------------------------------- the edits

void in_another_order() {
    const auto of = [](const std::string& s, const std::string& code, const std::vector<u64>& sizes = {4, 8, 4}) { return made(DataLayout::kUsedFirst, {{"a.cpp", s + code}}, sizes); };
    same("each with its comments, and the values that go by their places",
         of("struct S {\n    int a;     // one\n    double b;\n    // three\n    int c;\n};\n",
            "S one = {1, 2, 3}, two = {1};\nvoid g(S) {}\nvoid f(std::vector<S>& v) {\n    v.push_back({1, 2, 3});\n    g({4, 5});\n    for (auto& p : v) p.c = 1;\n}\n"),
         "struct S {\n    // three\n    int c;\n    double b;\n    int a;     // one\n};\nS one = {3, 2, 1}, two = {{}, {}, 1};\nvoid g(S) {}\nvoid f(std::vector<S>& v) {\n    v.push_back({3, 2, 1});\n    g({{}, 5, 4});\n    for (auto& p : v) p.c = 1;\n}\n");
    same("several declared at once", of("struct S {\n    int a, b, c;  // some\n    char d;\n};\n", kUses, {4, 4, 4, 1}), "struct S {\n    int c;  // some\n    int a;\n    int b;\n    char d;\n};\n" + kUses);
    same("designated: in the fields' order, as C++ wants", of(kPlain, kUses + "S g{.a = 1, .c = 2};\n"), "struct S { int c; double b; int a; };\n" + kUses + "S g{.c = 2, .a = 1};\n");
    same("a value left out that is not zero", of(kS, kUses + "S g{1};\n"), "not: a field left out of these values has one of its own (a.cpp:9)");
    same("a structured binding", of(kPlain, kUses + "void g(S s) { auto [a, b, c] = s; }\n"), "not: its fields are taken by their places (a.cpp:5)");
    same("one made from another", of("struct S {\n    int a = 0;\n    double b = a;\n    int c = 0;\n};\n", kUses), "not: b is made from a, which must come before it (a.cpp:3)");
    same("names of one statement, each with its value", of("struct S {\n    int a = 0, b = 0, c = 0;\n};\n", kUses, {4, 4, 4}), "struct S {\n    int c = 0;\n    int a = 0;\n    int b = 0;\n};\n" + kUses);
    // Taken as bytes: said, for the page.
    const Planned p = read({{"a.cpp", kPlain + "void w(S* s, FILE* f) { fwrite(s, sizeof(S), 1, f); }\n"}}, "S");
    same("written out as bytes", std::to_string(p.code.bytes.size()), "1");
}

void in_arrays() {
    const auto of = [](const std::string& code, const std::string& s = kS, const std::vector<u64>& sizes = {4, 8, 4}) {
        const std::string out = made(DataLayout::kArrays, {{"a.cpp", s + code}}, sizes);
        const size_t at = out.starts_with(s) ? s.size() : 0;
        return out.substr(at + (at && out[at] == '\n' ? 1 : 0));
    };
    same("a swap: what is copied stays a copy", of("void f(std::vector<S>& v) {\n    const S t = v[0];\n    v[0].a = v[1].a;\n    v[1].a = t.a;\n    v[2] = t;\n}\n"),
         "void f(SArrays& v) {\n    const S t = v.get(0);\n    v.a[0] = v.a[1];\n    v.a[1] = t.a;\n    v.set(2, t);\n}\n");
    same("a loop's copy", of("int f(std::vector<S>& v) {\n    int n = 0;\n    for (auto p : v) n += p.a;\n    return n;\n}\n"), "int f(SArrays& v) {\n    int n = 0;\n    for (std::size_t i = 0; i < v.size(); ++i) n += v.a[i];\n    return n;\n}\n");
    same("one that the loop changes meanwhile", of("void f(std::vector<S>& v) {\n    for (S p : v) {\n        v[0].a = 2;\n        use(p.a);\n    }\n}\n"),
         "void f(SArrays& v) {\n    for (S p : v) {\n        v.a[0] = 2;\n        use(p.a);\n    }\n}\nleft 7: p: p is a copy, and v may change while it is in use\n");
    same("an index that moves on", of("void f(std::vector<S>& v) {\n    size_t i = 0;\n    S& p = v[i];\n    ++i;\n    p.a = 1;\n}\n"), "void f(SArrays& v) {\n    size_t i = 0;\n    S& p = v[i];\n    ++i;\n    p.a = 1;\n}\nleft 8: p: i changes while it is in use\n");
    same("given on: by value or const it can be made, by reference not",
         of("void g(S& p) { p.a += p.c; }\nvoid h(const S& p);\nvoid f(std::vector<S>& v) {\n    for (S& p : v) g(p);\n    for (S& p : v) h(p);\n    g(v[1]);\n}\nconst S& r(std::vector<S>& v) { return v[0]; }\nS q(std::vector<S>& v) { return v[0]; }\n"),
         "void g(S& p) { p.a += p.c; }\nvoid h(const S& p);\nvoid f(SArrays& v) {\n    for (S& p : v) g(p);\n    for (std::size_t j = 0; j < v.size(); ++j) h(v.get(j));\n    g(v[1]);\n}\nconst S& r(SArrays& v) { return v[0]; }\nS q(SArrays& v) { return v.get(0); }\n"
         "left 9: p: p is given on by reference, or a function of it is called\nleft 11: an element of v is used by reference\nleft 13: an element of v is used by reference\n");
    same("bound by reference", of("void f(std::vector<S>& v) {\n    auto& [a, b, c] = v[1];\n}\n"), "void f(SArrays& v) {\n    auto& [a, b, c] = v[1];\n}\nleft 7: an element of v is used by reference\n");
    same("iterators and an algorithm", of("void f(std::vector<S>& v) {\n    std::sort(v.begin(), v.end());\n}\n"), "void f(SArrays& v) {\n    std::sort(v.begin(), v.end());\n}\nleft 7: v.begin() is not in SArrays\nleft 7: v.end() is not in SArrays\n");
    same("what the new type has, and has not", of("void f(std::vector<S>& v) {\n    v.emplace_back();\n    v.push_back({1, 2, 3});\n    v.resize(4);\n    v.back().a = 1;\n    std::vector<S> w(10);\n    std::vector<S> x{S{}, S{}};\n}\n"),
         "void f(SArrays& v) {\n    v.emplace_back();\n    v.push_back({1, 2, 3});\n    v.resize(4);\n    v.a.back() = 1;\n    SArrays w(10);\n    SArrays x{S{}, S{}};\n}\nleft 7: v.emplace_back() is not in SArrays\nleft 12: x begins with values\n");
    same("a vector in another", of("int f(std::vector<std::vector<S>>& v) { return v[0][0].a; }\n").substr(0, 36), "int f(std::vector<SArrays>& v) { ret");
    same("a C array", of("S g[8];\nint f() {\n    int n = 0;\n    for (const S& p : g) n += p.a;\n    for (int i = 8; i--;) n += g[i].c;\n    return n;\n}\n", kPlain),
         "struct {\n    int a[8];\n    double b[8];\n    int c[8];\n} g;\nint f() {\n    int n = 0;\n    for (std::size_t j = 0; j < 8; ++j) n += g.a[j];\n    for (int i = 8; i--;) n += g.c[i];\n    return n;\n}\n");
    same("one whose elements begin with values", of("S g[8];\n" + kUses), "S g[8];\nvoid f(SArrays& v) {\n    for (std::size_t i = 0; i < v.size(); ++i) v.c[i] = 1;\n}\nstay 6: g stays an array of S: its elements begin with values of their own\n");
    same("a pointer to a function, two arrays", of("S g[8];\nvoid f() {\n    for (S& p : g) p.d(p.a);\n}\n", "struct S { int a; void (*d)(int); char b[4]; };\n", {4, 8, 4}),
         "struct {\n    int a[8];\n    void (*d[8])(int);\n    char b[8][4];\n} g;\nvoid f() {\n    for (std::size_t i = 0; i < 8; ++i) g.d[i](g.a[i]);\n}\n");
    // Refused, and why.
    const auto no = [&](const std::string& s, const std::vector<u64>& sizes = {4, 8, 4}) { return of(kUses, s, sizes); };
    same("a template", no("template <class T> struct S { int a; T b; int c; };\n"), "not: S is a template");
    same("an #if", no("struct S {\n#ifdef X\n    int a;\n#endif\n    double b; int c;\n};\n"), "not: an #if is among its fields");
    same("bit fields", no("struct S { int a : 3; int b : 4; int c; };\n", {4, 4}), "not: it has bit fields");
    same("a base", no("struct B {}; struct S : B { int a; double b; int c; };\n"), "not: it has a base, whose fields would stay behind");
    same("private fields", no("class S { int a; double b; public: int c; };\n"), "not: some of its fields are private");
    same("const ones", no("struct S { const int a; double b; int c; };\n"), "not: some of its fields are const or references");
    same("rows", no("struct S { int a[2][3]; double b; int c; };\n", {24, 8, 4}), "not: a has rows of arrays");
    same("what can't be copied", no("struct S { std::unique_ptr<int> a; double b; int c; };\n", {8, 8, 4}), "not: a can't be copied");
    same("two structs of the name", of(kUses + "namespace x { struct S { int q; }; }\n"), "not: another struct is called S (a.cpp:9)");
    same("no array of it", of("void f(S* s) { s->a = 1; }\n"), "not: the project has no std::vector or C array of it to take apart");
    // Where what is left lies after the edits.
    const std::vector<PlanEdit> edits{{2, 4, "xyz", 0}, {6, 6, "!", 0}, {9, 12, "", 0}};
    same("before, between and after them", std::to_string(layout_moved(edits, 1)) + " " + std::to_string(layout_moved(edits, 5)) + " " + std::to_string(layout_moved(edits, 7)) + " " + std::to_string(layout_moved(edits, 13)), "1 6 9 12");
}

}  // namespace

int main(int argc, char** argv) {
    const std::string first = argc > 1 ? argv[1] : "";
    if (first == "--page" && argc > 5) return shown(argc, argv, true);
    if (first == "--change" && argc > 6) return shown(argc, argv, false);
    dir = first;
    the_count();
    by_the_compilers();
    the_loops();
    in_another_order();
    in_arrays();
    return failed != 0;
}
