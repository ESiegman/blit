// Cache lines that CPUs took from each other (src/editor/linecontend.hpp):
// tests/c2c/ring.cpp for x86-64 by GCC and for Arm by Clang, and what perf's
// own report says of made-up samples of each (tests/c2c/make.sh), on the
// fields of their structs: allocated ones and a variable's.
//   blit_linecontend_test DIR
#include "linecontend.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "addrsrc.hpp"
#include "binfile.hpp"
#include "debuginfo.hpp"
#include "fsio.hpp"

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
bool has(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }

std::string file(const std::string& path) {
    std::string b, why;
    check("read " + path, fs_read_whole(path, &b, &why, u64{64} << 20, {}), why);
    return b;
}
ContendModule module(const std::string& program, const std::string& path) {
    ContendModule m;
    m.path = path;
    std::string why;
    BinInput in;
    in.path = program, in.bytes = std::make_shared<const std::string>(file(dir + "/" + program));
    const std::shared_ptr<const BinFile> f = bin_read(std::move(in), &why);
    check("read " + program, f && f->elf, why);
    if (!f) return m;
    m.info = DebugInfo::read(f, {}, &why);
    m.code = std::make_shared<const AddrSource>(f->elf);
    check(program + "'s debug information", m.info != nullptr, why);
    return m;
}
std::string source(const std::string& path) { return path.find("ring.") != std::string::npos ? file(dir + "/" + path.substr(path.rfind('/') + 1)) : std::string(); }

std::string fields(const Contended& c) {
    std::string out;
    for (const ContendField& f : c.fields) out += std::to_string(f.line) + " +" + std::to_string(f.offset) + " " + f.of + " " + f.name + " " + f.path.substr(f.path.rfind('/') + 1) + ":" + std::to_string(f.at) + " " + std::to_string(f.waits) + "/" + std::to_string(f.stores) + "\n";
    return out;
}

void of(const std::string& arch, const std::string& program, bool snoop) {
    const ContendRun run = contend_read(file(dir + "/" + arch + ".txt"));
    check(arch + ": read", run.error.empty() && run.lines.size() == (snoop ? 5u : 4u), run.error + " " + std::to_string(run.lines.size()));
    if (run.lines.empty()) return;
    const ContendLine& l = run.lines[0];
    check(arch + ": the worst line first, its counts", l.address == 0x1c5e2c0 && l.remote == 40 && l.local == 595 && l.stores == 1210, std::to_string(l.stores));
    check(arch + ": how it was counted", has(run.counted, snoop ? "arm_spe_0/ts_enable=1,pa_enable=1,load_filter=1,min_latency=30/, arm_spe_0/" : "cpu/mem-loads,ldlat=30/P, cpu/mem-stores/P"), run.counted);
    const std::vector<std::string> modules = contend_modules(run);
    check(arch + ": the program to read", modules == std::vector<std::string>{"/tmp/blit-c2c/ring"}, modules.empty() ? "none" : modules[0]);
    const Contended c = contend_fields(run, {module(program, "/tmp/blit-c2c/ring")}, source);
    // An allocated Ring, whose first two fields a Queue has too: the lines that
    // touch it say which; a variable by its address, though the lines that do
    // name an atomic's own; two structs that nothing tells apart: neither;
    // and another Ring beside it on that line.
    const std::string stats = snoop ? "1 +0 net::Stats stats.each[1].sent ring.hpp:21 131/233\n2 +48 net::Stats stats.each[0].sent ring.hpp:21 120/240\n3 +8 net::Queue tail ring.hpp:17 75/115\n4 +0  +0x0 :0 12/0\n4 +32 net::Ring head ring.hpp:7 0/9\n"
                                    : "1 +8 net::Stats stats.each[0].sent ring.hpp:21 120/240\n1 +24 net::Stats stats.each[1].sent ring.hpp:21 131/233\n2 +8 net::Queue tail ring.hpp:17 75/115\n3 +0  +0x0 :0 12/0\n3 +32 net::Ring head ring.hpp:7 0/9\n";
    same(arch + ": the fields", fields(c), "0 +0 net::Ring head ring.hpp:7 310/620\n0 +8 net::Ring tail ring.hpp:8 325/590\n" + stats);
    same(arch + ": what is said of one", contend_words(c, 0), "waited for 310 times in this run: on one cache line with tail, which net::Ring::pop() writes");
    same(arch + ": of the other", contend_words(c, 1), "waited for 325 times in this run: on one cache line with head, which produce() writes");
    const std::string md = contend_markdown(run, c, "ring");
    check(arch + ": the page", has(md, "## `net::Ring`, 0x1c5e2c0") && has(md, "[`head`](ring.hpp#L7)") && has(md, "`produce()` [ring\\.cpp:9](./ring.cpp#L9) reads, writes"), md);
    check(arch + ": two that fit alike are named, not chosen", has(md, "What `+0x0` is in is not certain: net::Left or net::Right."), md);
    check(arch + ": no debug information: the places alone", has(fields(contend_fields(run, {}, source)), "0 +0  +0x0 :0 310/620\n0 +8  +0x8 :0 325/590\n"), fields(contend_fields(run, {}, source)));
}

void refusals() {
    const auto why = [](const char* text) { return contend_read(text).error; };
    check("no perf", why("blit: no perf\n") == "perf is not installed", why("blit: no perf\n"));
    // (perf 7.3's words on a virtual machine; those of one that may not count; a program that shares nothing.)
    check("no such counters", has(why("blit: status 255\nblit: err failed: no PMU supports the memory events\n"), "this machine does not sample memory accesses"));
    check("not allowed", has(why("blit: status 255\nblit: err Error:\nblit: err Access to performance monitoring and observability operations is limited.\nblit: err access to those without CAP_PERFMON: perf_event_paranoid setting is 4\n"), "perf_event_paranoid setting is 4"));
    const ContendRun none = contend_read("blit: status 0\nblit: report\n      Shared Cache Line Distribution Pareto      \n#\n");
    check("nothing shared", none.error.empty() && has(contend_markdown(none, {}, "app"), "No cache line was seen going"), none.error);
    const std::string s = contend_script("'./my app'", "--n 5");
    check("the script", has(s, "perf c2c record -o \"$f\" -- './my app' --n 5 >/dev/null") && has(s, "perf c2c report -i \"$f\" --stdio"), s);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    dir = argv[1];
    of("x86_64", "ring-gcc", false);
    of("aarch64", "ring-clang", true);
    refusals();
    if (!failed) std::printf("linecontend: ok\n");
    return failed ? 1 : 0;
}
