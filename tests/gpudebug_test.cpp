// The GPU debuggers' readers (src/editor/gpudebug.hpp) on sessions recorded
// with the real rocgdb and cuda-gdb, the checkers' command (gpucheck.hpp),
// and their reports as the build's output is read (src/core/buildgpu.cpp).
//
//   blit_gpudebug_test TESTS/gpu            the tests
//   blit_gpudebug_test --script             the sh a GPU's debugger is started with (for cudagdb/record.py)
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "buildscan.hpp"
#include "gpucheck.hpp"
#include "gpudebug.hpp"

using namespace blit;

namespace {

int failed = 0;
std::string folder;

void is(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAIL %s\n  got  %s\n  want %s\n", what, got.c_str(), want.c_str());
}
void has(const char* what, const std::string& got, const std::string& want) {
    if (got.find(want) != std::string::npos) return;
    ++failed;
    std::printf("FAIL %s\n  got  %s\n  has not %s\n", what, got.c_str(), want.c_str());
}
void yes(const char* what, bool ok) { is(what, ok ? "yes" : "no", "yes"); }

std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// A session's answers (tests/gdbsession.py says its shape), by "focus | command" or the command.
using Session = std::map<std::string, std::string>;
Session session(const std::string& dir) {
    Session out;
    std::istringstream in(slurp(folder + "/" + dir + "/session.txt"));
    std::string line, key;
    while (std::getline(in, line)) {
        if (line.starts_with("=== ")) continue;
        if (line.starts_with(">>> ")) {
            key = line.substr(4);
            if (const size_t lt = key.rfind(" < "); lt != std::string::npos) {
                out[key.substr(0, lt)] = slurp(folder + "/" + dir + "/" + key.substr(lt + 3));
                key.clear();
            } else {
                out[key];
            }
        } else if (!key.empty()) {
            out[key] += line + "\n";
        }
    }
    return out;
}

const GpuDebugger& debugger(std::string_view name) {
    for (const GpuDebugger& g : gpu_debuggers())
        if (g.name == name) return g;
    std::printf("no %s\n", std::string(name).c_str());
    std::exit(1);
}

// What a session has for some commands, asked with a focus.
std::vector<std::string> said(const Session& s, const std::vector<std::string>& commands, const std::string& focus = {}) {
    std::vector<std::string> out;
    for (const std::string& c : commands) {
        auto it = s.find(focus + " | " + c);
        if (it == s.end()) it = s.find(c);
        if (it == s.end()) std::printf("not recorded: %s | %s\n", focus.c_str(), c.c_str()), ++failed;
        out.push_back(it == s.end() ? std::string() : it->second);
    }
    return out;
}

std::string line_of(const std::string& text, size_t n) {
    std::istringstream in(text);
    std::string line;
    for (size_t i = 0; std::getline(in, line); ++i)
        if (i == n) return line;
    return "(no such line)";
}

// ---------------------------------------------------------------- the sessions, each through the one interface

void test_rocgdb() {
    const GpuDebugger& g = debugger("rocgdb");
    const Session s = session("rocgdb/mi300x");
    const std::vector<GpuWave> w = g.read_waves(said(s, g.waves));
    std::vector<i64> threads;
    const std::string text = gpu_waves_text(w, "", &threads, "", g.words);
    is("rocgdb's waves", line_of(text, 0), "24 GPU waves in 1 dispatch \xC2\xB7 stopped: wave (2,0,0)/0 at k.hip:11 (thread 5)");
    const GpuLanes l = g.read_lanes(said(s, g.lanes, "5:5"));
    is("its lanes", std::to_string(l.count) + " " + std::to_string(l.current) + " " + (l.exec == ~0ull && l.known ? "all" : "some"), "64 5 all");
    is("a lane's place", g.read_positions(said(s, {g.positions})[0]).at(5).pos, "[5,0,0]");
    is("its registers", g.read_registers(said(s, {g.registers})[0]).names.front(), "v0");
    is("choosing one", g.choose(w[0], 7) + "|" + g.choose(w[0], -1), "lane 7|");
    is("a dispatch of the list", g.dispatch_of(line_of(said(s, {std::string(g.sections[0].command)})[0], 1)), "1:1:1");
    is("its heading is none", g.dispatch_of(line_of(said(s, {std::string(g.sections[0].command)})[0], 0)), "");
    std::string space, rest;
    yes("a space typed", gpu_address_space(g, " private_lane#0x10", &space, &rest) && space == "private_lane" && rest == "0x10");
    yes("the global one is none", gpu_address_space(g, "global#0x10", &space, &rest) && space.empty());
    yes("another vendor's is not one", !gpu_address_space(g, "shared#0x10", &space, &rest));
    yes("a pointer's space", g.pointer_space("$1 = (int *) local#0xff80", &space, &rest) && space == "local" && rest == "0xff80");
    is("memory read", g.read_bytes("local", "0x10", 16), "x/16xb local#0x10");
    is("what stopped a read", std::to_string(gdb_readable("Cannot access memory at address local#0x10000", 0xff80, 4096)), "128");
}

void test_cudagdb() {
    const GpuDebugger& g = debugger("cuda-gdb");
    const Session s = session("cudagdb");
    const std::vector<GpuWave> w = g.read_waves(said(s, g.waves));
    std::vector<i64> threads;
    const std::string text = gpu_waves_text(w, "", &threads, "", g.words);
    is("cuda-gdb's warps, by kernel, then place, the one that stopped first", text,
       "6 GPU warps in 1 kernel \xC2\xB7 stopped: warp (0,0,0)/0 at vadd.cu:10 (device 0 sm 0 warp 0)\n"
       "\n"
       "Kernel 0 \xC2\xB7 vadd \xC2\xB7 6 warps\n"
       "  vadd.cu:10 \xC2\xB7 4 warps\n"
       "  \xE2\x96\xB6 (0,0,0)/0         device 0 sm 0 warp 0\n"
       "    (1,0,0)/0         device 0 sm 0 warp 2\n"
       "    (2,0,0)/0         device 0 sm 1 warp 0\n"
       "    (2,0,0)/1         device 0 sm 1 warp 1\n"
       "  vadd.cu:9 \xC2\xB7 2 warps\n"
       "    (0,0,0)/1         device 0 sm 0 warp 1\n"
       "    (1,0,0)/1         device 0 sm 0 warp 3");
    is("each with the number its thread has in DAP", std::to_string(threads[7]) + " " + std::to_string(cuda_warp_thread(0, 1, 1)), std::to_string((1ll << 40) + 4097) + " " + std::to_string((1ll << 40) + 4097));
    has("a kernel's alone", gpu_waves_text(w, "0:", &threads, "", g.words), "only kernel 0's warps (/ and nothing: all)");
    has("none of another's", gpu_waves_text(w, "1:", &threads, "", g.words), "(none)");
    // The warp that made the bad access, and one with lanes that did not take the branch.
    GpuLanes l = g.read_lanes(said(s, g.lanes, "0:0:0:5"));
    is("lanes, and what one did", std::to_string(l.count) + " " + std::to_string(l.current) + " " + (l.exec == 0xffffffffu ? "all" : "some") + " " + l.exception + " " + std::to_string(l.fault), "32 5 all Warp Illegal Address 5");
    l = g.read_lanes(said(s, g.lanes, "0:1:1:3"));
    is("lanes that wait", std::to_string(l.exec) + l.exception, "255");
    const std::vector<GpuLane> at = g.read_positions(said(s, {g.positions}, "0:1:1:3")[0]);
    is("a lane's place", at.at(9).pos + (at.at(9).active ? " on" : " off"), "(41,0,0) off");
    is("choosing a lane, a warp", g.choose(w.back(), 3) + "|" + g.choose(w.back(), -1), "cuda device 0 sm 1 warp 1 lane 3|cuda device 0 sm 1 warp 1");
    GpuVectorRegs all;
    for (size_t i = 0; i < 32; ++i) gpu_registers_add(&all, g.read_registers(said(s, {g.registers}, "0:1:1:" + std::to_string(i))[0]), i, 33);
    gpu_registers_add(&all, {}, 32, 33);
    is("registers gathered by lane: R3 is i", all.names.at(3) + " " + std::to_string(all.values.at(3).at(0)) + " " + std::to_string(all.values.at(3).at(31)) + " of " + std::to_string(all.names.size()), "R3 160 191 of 16");
    yes("a lane that could not be read", all.missing.at(32) && !all.missing.at(31));
    is("a kernel of the list", g.dispatch_of(line_of(said(s, {std::string(g.sections[0].command)})[0], 1)) + "|" + g.dispatch_of(line_of(said(s, {std::string(g.sections[0].command)})[0], 0)), "0|");
    is("a device is none", g.dispatch_of(line_of(said(s, {std::string(g.sections[1].command)})[0], 1)), "");
    std::string space, rest;
    yes("a pointer's space, from its type", g.pointer_space(said(s, {"print &seen"}, "0:1:1")[0], &space, &rest) && space == "shared" && rest.starts_with("0x0"));
    yes("a global one has none", !g.pointer_space(said(s, {"print a"}, "0:1:1")[0], &space, &rest));
    is("memory read", g.read_bytes("shared", "0x10", 16) + "|" + g.read_bytes("", "0x10", 8), "x/16xb (@shared char*)0x10|x/8xb (@generic char*)0x10");
    const std::string why = said(s, {"x/4096xb (@shared char*)0x0 !"}, "0:1:1")[0];
    is("what stopped a read", std::to_string(gdb_readable(why, 0, 4096)), "256");
    is("one of a core dump's", std::to_string(gdb_readable(said(s, {"x/4096xb (@generic char*)0x7fffb0000000 !"}, "0:1:1")[0], 0x7fffb0000000, 4096)), "672");
    is("nothing read", std::to_string(gdb_readable(why, 0x100, 4096)) + std::to_string(gdb_readable("No symbol \"x\" in current context.", 0, 64)), "00");
    const std::vector<int> bytes = read_gdb_x_bytes(said(s, {"x/256xb (@shared char*)0x0"}, "0:1:1")[0], 256);
    is("its bytes: seen[1] of the last block", std::to_string(bytes.at(4)) + " " + std::to_string(bytes.at(255)), "129 0");
}

// Lists as cuda-gdb has them for programs the recording is not of.
void test_cuda_lists() {
    const GpuDebugger& g = debugger("cuda-gdb");
    yes("nothing on the GPU: no warps, no lanes",
        g.read_waves(std::vector<std::string>{"", "No CUDA kernels.\n", "No CUDA Warps.\n", "No CUDA threads.\n"}).empty() && !g.read_lanes(std::vector<std::string>{"No CUDA Lanes.\n"}).known);
    const std::vector<GpuWave> w = g.read_waves(std::vector<std::string>{
        "device 1, sm 0, warp 2, lane 0\n",
        "  Kernel Dev Grid Status   SMs Mask GridDim BlockDim Invocation\n"
        "*      1   1    2 Active 0x00000003 (3,1,1) (16,8,2) void fill<(Kind)1, float>(float*)(out=0x7fff) \n",
        "  Wp Active Lanes Mask Divergent Lanes Mask Active PC Kernel BlockIdx First Active ThreadIdx\n"
        "Device 1 SM 0\n"
        "   1  <inactive>\n"
        "*  2        0xffffffff           0x00000000 0x0000000000a00630      1  (0,2,0)               (0,2,1)\n"
        "   3        0xffffffff           0x00000000 0x0000000000a00700      1  (0,2,0)               (0,4,1)\n",
        "  BlockIdx ThreadIdx To BlockIdx ThreadIdx Count                 PC Filename  Line\n"
        "Kernel 1\n*  (0,2,0)   (0,2,1)     (0,2,0)  (15,3,1)    32 0x0000000000a00630  my kernels/fill.cu   112\n"});
    is("two warps, the one with none in it left out", std::to_string(w.size()), "2");
    is("a warp's number in a block of three dimensions", w.at(0).group + "/" + std::to_string(w.at(0).index) + " " + std::to_string(w.at(1).index), "(0,2,0)/5 6");
    is("a template's kernel, a file with a space, one with no line", w.at(0).kernel + " | " + w.at(0).file + ":" + std::to_string(w.at(0).line) + " | " + w.at(1).file, "void fill<(Kind)1, float> | my kernels/fill.cu:112 | ");
    is("its id", w.at(0).id + (w.at(0).current ? "*" : "") + (w.at(1).current ? "*" : ""), "1:1:0:2*");
}

// ---------------------------------------------------------------- how they are started

void test_script() {
    const std::string sh = gpu_debugger_script();
    for (const GpuDebugger& g : gpu_debuggers()) {
        has("each looked for by the program's code", sh, "grep -q -a -m1 '" + std::string(g.code) + "'");
        has("each said as it starts", sh, "echo 'blit-debugger: gdb (" + std::string(g.name) + ")' >&2");
        yes("and found again by what it said", gpu_debugger_started("x\nblit-debugger: gdb (" + std::string(g.name) + ")\n") == &g);
        has("one that is not there is named", gpu_debugger_trouble("blit-debugger: no " + std::string(g.name) + "\n"), std::string(g.name) + " is not installed");
    }
    yes("gdb is neither", !gpu_debugger_started("blit-debugger: gdb\n"));
    is("nothing wrong", gpu_debugger_trouble("blit-debugger: gdb (cuda-gdb)\n"), "");
    has("one too old", gpu_debugger_trouble("blit-debugger: old cuda-gdb\n"), "too old for the GPU's warps");
    is("their names", gpu_debugger_names() + "; " + gpu_debugger_apis(), "rocgdb or cuda-gdb; HIP or CUDA");
}

// ---------------------------------------------------------------- the checkers

void test_checks() {
    std::string why;
    auto names = [&](std::string_view probe) {
        std::string out;
        for (const GpuCheckRow& r : gpu_check_rows(probe, "this machine", &why)) out += r.name + " ";
        return out + "| " + why;
    };
    is("a CUDA program: compute-sanitizer's", names("blit-check compute-sanitizer yes yes\nblit-check AddressSanitizer no no\n"), "memcheck racecheck initcheck synccheck | ");
    is("a HIP one built for it", names("blit-check compute-sanitizer no yes\nblit-check AddressSanitizer yes yes\n"), "AddressSanitizer | ");
    has("a HIP one that is not", names("blit-check compute-sanitizer no yes\nblit-check AddressSanitizer yes no\n"), "not built with AddressSanitizer");
    has("a HIP one built for it, where ROCm's own libraries built so are not", names("blit-check compute-sanitizer no yes\nblit-check AddressSanitizer yes part\n"),
        "| Nothing to check the kernels with: ROCm's own libraries built with AddressSanitizer, whose HIP reports what a kernel did, are not there");
    is("a CUDA one with no checker", names("blit-check compute-sanitizer yes no\nblit-check AddressSanitizer no no\n"),
       "| Nothing to check the kernels with: compute-sanitizer (the CUDA toolkit's) is not installed on this machine");
    is("code in a library: whatever can be used", names("blit-check compute-sanitizer no yes\nblit-check AddressSanitizer no no\n"), "memcheck racecheck initcheck synccheck | ");
    is("nothing at all", names("blit-check compute-sanitizer no no\nblit-check AddressSanitizer no no\n"), "| Nothing to check a GPU program with on this machine: compute-sanitizer for CUDA or AddressSanitizer for HIP");
    has("a row says what it finds", gpu_check_rows("blit-check compute-sanitizer yes yes\n", "", &why)[1].title, "racecheck: threads racing");
}

// ---------------------------------------------------------------- the reports

std::string scanned(const std::string& text, std::string* summary = nullptr) {
    BuildScan s("/p", [](const std::string& path) { return path.starts_with("/p/"); });
    s.feed(text);
    s.finish();
    std::string out;
    for (const BuildProblem& p : s.found()) {
        out += (p.severity == 1 ? "E " : "W ") + (p.path.empty() ? "-" : p.path + ":" + std::to_string(p.line)) + " " + p.message + (p.count > 1 ? " x" + std::to_string(p.count) : "") + "\n";
        for (const BuildNote& n : p.notes) out += "    " + n.message + (n.path.empty() ? "" : " @" + n.path + ":" + std::to_string(n.line)) + "\n";
    }
    if (summary) *summary = s.summary();
    return out;
}

void test_reports() {
    std::string sum;
    is("memcheck", scanned(slurp(folder + "/compute-sanitizer/memcheck.txt"), &sum), slurp(folder + "/compute-sanitizer/memcheck.want"));
    is("its count, for the task's row", sum, "5 GPU errors");
    is("racecheck, initcheck, synccheck", scanned(slurp(folder + "/compute-sanitizer/others.txt")), slurp(folder + "/compute-sanitizer/others.want"));
    is("a target that is not there (the real compute-sanitizer 2026.4)", scanned("========= COMPUTE-SANITIZER\n========= Target application doesn't exist or is not a valid executable\n"),
       "E - Target application doesn't exist or is not a valid executable\n");
    is("another tool's ruler is not one", scanned("========= 1 failed, 3 passed in 0.12s =========\n========= short summary info ==========\n"), "");
    is("nor after one", scanned("========= COMPUTE-SANITIZER\n========= ERROR SUMMARY: 0 errors\n========= 2 passed in 0.12s =========\n", &sum), "");
    is("none found, beside the tests' own count", sum, "2 passed \xC2\xB7 0 GPU errors");
    is("AMD's GPUs', through AddressSanitizer", scanned(slurp(folder + "/amdgpu-asan.txt")), slurp(folder + "/amdgpu-asan.want"));
}

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);  // (what failed, before a crash)
    if (argc > 1 && !std::strcmp(argv[1], "--script")) return std::printf("%s\n", gpu_debugger_script().c_str()), 0;
    folder = argc > 1 ? argv[1] : "tests/gpu";
    test_rocgdb();
    test_cudagdb();
    test_cuda_lists();
    test_script();
    test_checks();
    test_reports();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("GPU debuggers and checkers: all passed\n");
    return failed ? 1 : 0;
}
