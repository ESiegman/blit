// Races between the CPU and the GPU, read (gpurace.hpp): what the recorder
// reads out of a compiler's text for the GPU (tests/gpurace/*.ll of clang,
// *.ptx of nvcc) and out of a kernel's types, the reports of blit's recorder
// and of Scabbard into the same pairs, the places found, the wait each pair
// is missing, and the files a run is given.
//
//   blit_gpurace_test                      the tests
//   blit_gpurace_test page FILE ROOT TREE  a report's page and problems (to look at one)
//   blit_gpurace_test files DIR KEY=VALUE...
//       a run's files written to DIR: root, program, args, cwd, build,
//       cache (the CMake build folder), target, checker, scabbard
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../src/editor/gpurace/blit_gpurace_code.hpp"
#include "gpurace.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string slurp(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

static std::string recorded(const std::string& name) { return slurp("tests/gpurace/recorded/" + name); }

static std::string problems_text(const std::vector<BuildProblem>& ps) {
    std::string s;
    for (const BuildProblem& p : ps) {
        s += p.path + ":" + std::to_string(p.line) + ": " + (p.severity == 1 ? "error" : "warning") + ": " + p.message + " [" + p.code + "]\n";
        for (const BuildNote& n : p.notes) s += "  " + (n.line ? n.path + ":" + std::to_string(n.line) + ": " : std::string()) + n.message + "\n";
    }
    return s;
}

// ---- what a kernel does with its arguments

static std::string kernels_text(const std::string& code) {
    blit_gpurace::Kernels kernels;
    blit_gpurace::read_code(code, &kernels);
    std::string s;
    for (const auto& [name, touches] : kernels) {
        s += name + ":";
        std::vector<std::string> said;
        for (const blit_gpurace::Touch& t : touches) {
            const auto line = [](const blit_gpurace::Place& p) { return p.line ? "@" + std::to_string(p.line) : std::string(); };
            const std::string to = !t.global.empty() ? t.global : std::to_string(t.arg) + (t.offset ? "+" + std::to_string(t.offset) : "");
            said.push_back(to + (t.read ? " reads" + line(t.read_at) : "") + (t.write ? " writes" + line(t.write_at) : "") + (t.atomic ? " atomic" : ""));
        }
        std::ranges::sort(said);
        for (const std::string& one : said) s += " [" + one + "]";
        s += "\n";
    }
    return s;
}

static void kernels() {
    // The same from Clang's text for an AMD GPU and nvcc's for NVIDIA's: a
    // read through a function put in line, a structure's pointers apart, a
    // managed variable, an atomic, and a pointer that is given and not used.
    const std::string want =
        "_Z10only_readsPfS_i: [0 reads@21] [1 writes@21]\n"
        "_Z16through_a_struct4Viewf: [0 writes@25] [0+8 reads@25] [counter writes@26]\n"
        "_Z6countsPiPKi: [0 reads@29 writes@29 atomic] [1 reads@29]\n"
        "_Z6unusedPfS_: [1 writes@32]\n";
    check("clang's LLVM IR", kernels_text(recorded("kernels.hip.ll")), want);
    check("nvcc's PTX", kernels_text(recorded("kernels.cu.ptx")), want);
    check("no code", kernels_text("; ModuleID = 'x'\n"), "");

    const auto types = [](const std::string& name) {
        bool known = false;
        std::string s;
        for (const blit_gpurace::Touch& t : blit_gpurace::read_signature(name, &known)) s += std::to_string(t.arg) + (t.write ? " writes " : " reads ");
        return s + (known ? "" : "(not known)");
    };
    check("types", types("saxpy(float, float const*, float*, int)"), "1 reads 2 writes ");
    check("no pointers", types("fill(int)"), "");
    check("not C++'s name", types("saxpy"), "(not known)");
}

// ---- the reports

static GpuRaceReport placed(const std::string& name, const GpuRaceWhere& where, const std::string& source) {
    GpuRaceReport r = gpurace_read(recorded(name));
    gpurace_places(&r, where, [&](const std::string& path) {
        return path == where.prefix + where.root + "/" + source ? slurp("tests/gpurace/" + source.substr(source.rfind('/') + 1)) : std::string();
    });
    return r;
}

// What tests/gpurace/race.hip has, and race.cu.
static std::string planted(const std::string& file, const std::string& api, const std::string& pinned) {
    const std::string at = file + ":", base = file.substr(file.rfind('/') + 1);
    const auto made = [&](int line, const std::string& call, const char* byte) { return "  " + at + std::to_string(line) + ": the memory is made here (4,096 bytes from " + call + ", met at byte " + byte + ")\n"; };
    return at + "40: error: The CPU reads memory that the kernel saxpy may still be writing: add " + api + "StreamSynchronize(stream) before " + base + ":49 [cpu-gpu-race]\n" +
           "  " + at + "48: the kernel saxpy is launched here, on stream\n  " + at + "22: the kernel saxpy writes it here\n  " + at + "49: add " + api + "StreamSynchronize(stream) before this line\n" + made(95, api + "MallocManaged", "0") +
           at + "64: error: The CPU reads memory that " + api + "MemcpyAsync may still be writing: add " + api + "EventSynchronize(event), with the event recorded after " + api +
           "MemcpyAsync, before this line, or make the copy one that waits (" + api + "Memcpy) [cpu-gpu-race]\n" +
           "  " + at + "62: " + api + "MemcpyAsync writes it here\n" + made(61, pinned, "4,092") +
           at + "75: error: The kernel twice on stream second writes memory that the kernel saxpy on stream first may still be reading: record an event on stream first after the kernel saxpy (" + api +
           "EventRecord(event, first)) and add " + api + "StreamWaitEvent(second, event, 0) before this line [stream-race]\n" +
           "  " + at + "74: the kernel saxpy is launched here, on stream first\n  " + at + "22: the kernel saxpy reads it here\n  " + at + "27: the kernel twice writes it here\n" + made(94, api + "MallocManaged", "0") +
           at + "87: error: The CPU writes memory that the kernel total may still be reading: add " + api + "DeviceSynchronize() before this line [cpu-gpu-race]\n" +
           "  " + at + "86: the kernel total is launched here, on the default stream\n  " + at + "32: the kernel total reads it here\n" + made(83, api + "MallocManaged", "0");
}

static void reports() {
    // Built by the real compilers: HIP by CMake, whose names are whole, and
    // CUDA by make in a copy of the folder, whose names are short.
    GpuRaceWhere hip;
    hip.root = "/p/my src", hip.tree = "/p/my src/.blit/gpurace/tree";
    const GpuRaceReport r = placed("race.hip.jsonl", hip, "race.hip");
    check("HIP", problems_text(gpurace_problems(r)), planted("/p/my src/race.hip", "hip", "hipHostMalloc"));
    check("a report's numbers", std::to_string(r.launches) + " " + std::to_string(r.copies) + " " + std::to_string(r.streams) + (r.ended ? " ended" : ""), "4 1 4 ended");
    GpuRaceWhere cuda;
    cuda.root = "/w", cuda.tree = "/p/run/tree", cuda.dirs = {"/p/run/tree"};
    check("CUDA", problems_text(gpurace_problems(placed("race.cu.jsonl", cuda, "src/race.cu"))), planted("/w/src/race.cu", "cuda", "cudaHostAlloc"));
    cuda.prefix = "ssh://gpu";
    check("on another machine", gpurace_problems(placed("race.cu.jsonl", cuda, "src/race.cu"))[0].path, "ssh://gpu/w/src/race.cu");

    const std::string page = gpurace_page(r, hip.root);
    check("the page's places", page.contains("| First | The kernel saxpy writes on stream | [race.hip:48](</p/my src/race.hip#L48>) | [race.hip:22](</p/my src/race.hip#L22>) |\n| Then | The CPU reads | \xE2\x80\x94 | [race.hip:40]"));
    check("the page's wait", page.contains("**The missing wait:** add hipStreamSynchronize(stream) before [race.hip:49]("));
    check("the page's calls", page.contains("The CPU was in:\n\n- add\\_up, [race.hip:40]("));

    GpuRaceReport none = gpurace_read(
        "{\"begin\":1,\"pid\":7}\n{\"note\":\"signature\",\"of\":\"f(float*)\"}\n{\"note\":\"graph\",\"of\":\"hipGraphLaunch\"}\n"
        "{\"end\":1,\"launches\":2,\"copies\":0,\"waits\":3,\"streams\":1,\"told\":0,\"cpu\":true}\n");
    none.program = "/p/app";
    check("none", gpurace_headline(none), "No races between the CPU and the GPU in app");
    const std::string clean = gpurace_page(none, "/p");
    check("what was not seen", clean.contains("- f(float\\*)") && clean.contains("- hipGraphLaunch") && clean.contains("own threads race"));
    check("stopped", gpurace_headline(gpurace_read("{\"begin\":1,\"pid\":7}\n")), "No race was seen before it stopped, which was before its end");
    check("nothing given", gpurace_headline(gpurace_read("{\"begin\":1,\"pid\":7}\n{\"end\":1,\"launches\":0,\"copies\":0}\n")), "The program gave the GPU nothing to do, so there was nothing to check");
    check("no report", !gpurace_read("hello").error.empty());
}

static void scabbard() {
    // What Scabbard's own state machine and report writer made of a run's
    // events, written to a file (its indentation there is of odd characters).
    GpuRaceWhere w;
    w.root = "/p";
    const GpuRaceReport r = placed("scabbard.txt", w, "race.hip");
    check("Scabbard's", r.checker, "Scabbard");
    check("Scabbard's races", problems_text(gpurace_problems(r)),
          "/p/race.hip:64: warning: The CPU reads memory that the GPU may still be writing: add hipStreamSynchronize(stream), with the stream the kernel was given to, before this line [cpu-gpu-race]\n"
          "/p/race.hip:87: error: The CPU writes memory that the kernel total may still be reading: add hipDeviceSynchronize() before this line [cpu-gpu-race]\n"
          "  /p/race.hip:32: the kernel total reads it here\n"
          "/p/race.hip:40: error: The CPU reads memory that the kernel saxpy may still be writing: add hipStreamSynchronize(stream), with the stream the kernel saxpy was given to, before this line [cpu-gpu-race]\n"
          "  /p/race.hip:22: the kernel saxpy writes it here\n");
    const GpuRaceReport clean = gpurace_read(recorded("scabbard.clean.txt"));
    check("Scabbard's clean", clean.error + gpurace_headline(clean), "No races between the CPU and the GPU");
    // (On a terminal each line has a mark.)
    std::string marked;
    for (const char* l : {"DEFAULT STREAM BEHAVIOR: per-thread", "- {", "    RESULT: POSSIBLE Data Race Found", "    OCCURRENCE COUNT: 12", "    EVENT 1: {", "        device: DEVICE / GPU",
                          "        srcLoc: [`fill(int*)()`:3,9](\"/p/a.hip\":3,9)", "        metadata: [ON_DEVICE, WRITE, 0b0]", "    EVENT 2: {", "        device: HOST / CPU",
                          "        srcLoc: [`main()`:9,1](\"/p/a.hip\":9,1)", "        metadata: [ON_HOST, READ, 0b0]"})
        marked += std::string("\n[scab.rtl:REPORT] ") + l;
    const GpuRaceReport m = gpurace_read(marked);
    check("marked", m.pairs.size() == 1 && !m.pairs[0].certain && m.pairs[0].times == 12 && m.pairs[0].first.kernel == "fill(int*)" && m.pairs[0].second.at.line == 9);
}

// ---- the missing wait, by what the two are

static void waits() {
    GpuRacePair p;
    p.first.gpu = true, p.first.write = true, p.first.stream = 2, p.first.call = "cudaLaunchKernel", p.first.kernel = "ns::step<float>(float*)", p.first.queue = "s";
    p.second.at = {"/p/a.cu", "main", 9, 1};
    check("a stream", gpurace_wait(p), "add cudaStreamSynchronize(s) before this line");
    check("a kernel's name", gpurace_what(p), "The CPU reads memory that the kernel ns::step<float> may still be writing");
    p.first.waited_after = true, p.second.thread = 3;
    check("another thread waits", gpurace_wait(p).starts_with("another thread waits for stream s, but nothing makes this one wait for that thread: join it"));
    std::swap(p.first, p.second);
    p.first.write = true;
    check("the CPU first", gpurace_wait(p).starts_with("make the kernel ns::step<float>'s launch wait for the CPU's thread 3: join that thread"));
    p.first = {}, p.first.gpu = true, p.first.stream = 1, p.first.call = "cudaMemcpyAsync", p.first.write = true, p.first.queue = "copies", p.first.event_after = true;
    check("two streams, the event there", gpurace_wait(p), "add cudaStreamWaitEvent(s, event, 0) before this line, with the event that is recorded on stream copies after cudaMemcpyAsync");
    p.second.guessed = true;
    GpuRaceReport r;
    r.pairs = {p};
    check("guessed is a warning", gpurace_problems(r)[0].severity == 2);

    check("a launch's stream", gpurace_queue("  f<<<dim3(4, 4), 256, 0, streams[i]>>>(x, y);", "hipLaunchKernel", "f(float*)"), "streams[i]");
    check("the kernel's own launch", gpurace_queue("a<<<1, 1, 0, p>>>(x); b<<<1, 1, 0, q>>>(x);", "hipLaunchKernel", "b(float*)"), "q");
    check("a launch with none", gpurace_queue("f<<<4, 256>>>(x);", "hipLaunchKernel", "f(float*)"), "");
    check("a copy's stream", gpurace_queue("CHECK(cudaMemcpyAsync(a, b, f(n, 4), cudaMemcpyDefault, s));", "cudaMemcpyAsync_ptsz", ""), "s");
    check("a copy with none", gpurace_queue("hipMemcpyAsync(a, b, n, hipMemcpyDefault);", "hipMemcpyAsync", ""), "");
    check("a fill's stream", gpurace_queue("cudaMemsetAsync(a, 0, n, s);", "cudaMemsetAsync", ""), "s");
    check("a line that goes on", gpurace_queue("f<<<4, 256,", "hipLaunchKernel", "f(float*)"), "");
}

// ---- a run's files

static void files() {
    const std::string cache =
        "# a comment\n//Flags\nCMAKE_BUILD_TYPE:STRING=Debug\nCMAKE_CXX_FLAGS:STRING=-Wall -fsanitize=address -O1\nCMAKE_EXE_LINKER_FLAGS:STRING=-fsanitize=address -lm\n"
        "CMAKE_CXX_COMPILER:FILEPATH=/opt/rocm/bin/hipcc\nCMAKE_CXX_COMPILER_LAUNCHER:STRING=ccache\nfmt_DIR:PATH=/p/build/_deps/fmt\nCUDA_LIB:FILEPATH=CUDA_LIB-NOTFOUND\n"
        "GIVEN:UNINITIALIZED=a]]b;c\\d\nCMAKE_HOME_DIRECTORY:INTERNAL=/p\nCMAKE_GENERATOR:INTERNAL=Ninja\nproj_BINARY_DIR:STATIC=/p/build\n";
    std::string want =
        "# The options of /p/build, for a build with the race checker in it.\n"
        "set(CMAKE_BUILD_TYPE [[Debug]] CACHE STRING \"\" FORCE)\nset(CMAKE_CXX_FLAGS [[-Wall -O1]] CACHE STRING \"\" FORCE)\nset(CMAKE_CXX_COMPILER [[/opt/rocm/bin/hipcc]] CACHE FILEPATH \"\" FORCE)\n"
        "set(GIVEN [=[a]]b;c\\d]=] CACHE STRING \"\" FORCE)\n";
    for (const char* lang : {"C", "CXX", "HIP", "CUDA"}) want += "set(CMAKE_" + std::string(lang) + "_COMPILER_LAUNCHER [[sh;/s/run/blit_gpurace_cc.sh]] CACHE STRING \"\" FORCE)\n";
    want +=
        "set(CMAKE_EXE_LINKER_FLAGS [[-lm -fsanitize=thread \"-Wl,@/s/run/link\"]] CACHE STRING \"\" FORCE)\n"
        "set(CMAKE_MODULE_LINKER_FLAGS [[-fsanitize=thread \"-Wl,@/s/run/wraps\"]] CACHE STRING \"\" FORCE)\n"
        "set(CMAKE_SHARED_LINKER_FLAGS [[-fsanitize=thread \"-Wl,@/s/run/wraps\"]] CACHE STRING \"\" FORCE)\n";
    check("CMake's options", gpurace_cmake(cache, "/p/build", "/s/run", "blit"), want);
    check("Scabbard's", gpurace_cmake(cache, "/p/build", "/s/run", "scabbard").contains("-ldefaultStream.leg"));

    GpuRacePlan p;
    p.root = "/p", p.dir = "/s/run", p.program = "bin/app", p.args = "--n 3 'a b'", p.cache = cache, p.cache_dir = "/p/build", p.target = "app";
    const std::map<std::string, std::string> made = gpurace_files(p);
    const std::string& plan = made.at("plan.sh");
    for (const char* line : {"KIND='cmake'\n", "SOURCE='/p'\n", "GENERATOR='Ninja'\n", "CXX_USED='/opt/rocm/bin/hipcc'\n"}) check(line, plan.contains(line));
    check("its files", made.contains("run.sh") && made.contains("init.cmake") && made.at("blit_gpurace_cc.sh").starts_with("#!/bin/sh\n") && made.at("blit_gpurace.cpp").contains("__tsan_on_report"));
    p.build = "make -B", p.cache.clear();
    check("a command's", gpurace_files(p).at("plan.sh").contains("KIND='command'\n") && !gpurace_files(p).contains("init.cmake"));
}

int main(int argc, char** argv) {
    const std::string verb = argc > 1 ? argv[1] : "";
    if (verb == "page" && argc > 4) {
        GpuRaceReport r = gpurace_read(slurp(argv[2]));
        GpuRaceWhere w;
        w.root = argv[3], w.tree = argv[4], w.dirs = {w.tree};
        gpurace_places(&r, w, slurp);
        std::printf("%s\n%s", problems_text(gpurace_problems(r)).c_str(), gpurace_page(r, w.root).c_str());
        return 0;
    }
    if (verb == "files" && argc > 2) {
        GpuRacePlan p;
        p.dir = argv[2];
        for (int i = 3; i < argc; ++i) {
            const std::string a = argv[i], key = a.substr(0, a.find('=')), value = a.substr(std::min(a.size(), key.size() + 1));
            for (const auto& [name, to] : std::initializer_list<std::pair<const char*, std::string*>>{{"root", &p.root}, {"program", &p.program}, {"args", &p.args}, {"cwd", &p.cwd}, {"build", &p.build}, {"cache", &p.cache_dir}, {"target", &p.target}, {"checker", &p.checker}, {"scabbard", &p.scabbard}})
                if (key == name) *to = value;
        }
        if (!p.cache_dir.empty()) p.cache = slurp(p.cache_dir + "/CMakeCache.txt");
        std::filesystem::create_directories(p.dir);
        for (const auto& [name, text] : gpurace_files(p)) std::ofstream(p.dir + "/" + name, std::ios::binary) << text;
        return 0;
    }
    kernels();
    reports();
    scabbard();
    waits();
    files();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("gpurace: all passed\n");
    return 0;
}
