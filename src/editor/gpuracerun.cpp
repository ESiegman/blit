// A run for races between the CPU and the GPU (gpurace.hpp): the files of
// its folder. The scripts and the recorder are blit's own
// (src/editor/gpurace/), the same for every project; plan.sh says what this
// one is, and init.cmake configures a CMake project's second build folder.
#include "gpurace.hpp"
#include "pgo.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr char kRecorder[] = {
#embed "gpurace/blit_gpurace.cpp" suffix(, )
    0};
constexpr char kCalls[] = {
#embed "gpurace/blit_gpurace_calls.inc" suffix(, )
    0};
constexpr char kCode[] = {
#embed "gpurace/blit_gpurace_code.hpp" suffix(, )
    0};
constexpr char kCompile[] = {
#embed "gpurace/blit_gpurace_cc.sh" suffix(, )
    0};
constexpr char kRun[] = {
#embed "gpurace/blit_gpurace_run.sh" suffix(, )
    0};
#else
constexpr char kRecorder[] = {
#include "embed/blit_gpurace.cpp.inc"
    0};
constexpr char kCalls[] = {
#include "embed/blit_gpurace_calls.inc.inc"
    0};
constexpr char kCode[] = {
#include "embed/blit_gpurace_code.hpp.inc"
    0};
constexpr char kCompile[] = {
#include "embed/blit_gpurace_cc.sh.inc"
    0};
constexpr char kRun[] = {
#include "embed/blit_gpurace_run.sh.inc"
    0};
#endif

// A value as CMake reads it whatever is in it.
std::string bracket(const std::string& s) {
    std::string eq;
    while (s.find("]" + eq + "]") != std::string::npos || s.ends_with("]" + eq)) eq += '=';
    return "[" + eq + "[" + s + "]" + eq + "]";
}

// Compile or link options without a sanitizer (no two go together).
std::string unsanitized(std::string_view flags) {
    std::string out;
    for (const std::string_view f : str_split(flags, ' '))
        if (!f.empty() && !f.starts_with("-fsanitize=")) out += (out.empty() ? "" : " ") + std::string(f);
    return out;
}

}  // namespace

std::string gpurace_cmake(std::string_view cache, const std::string& cache_dir, const std::string& dir, const std::string& checker) {
    std::string out = "# The options of " + cache_dir + ", for a build with the race checker in it.\n";
    const auto set = [&](const std::string& key, const std::string& type, const std::string& value) { out += "set(" + key + " " + bracket(value) + " CACHE " + type + " \"\" FORCE)\n"; };
    std::map<std::string, std::string> link = {{"CMAKE_EXE_LINKER_FLAGS", ""}, {"CMAKE_SHARED_LINKER_FLAGS", ""}, {"CMAKE_MODULE_LINKER_FLAGS", ""}};
    for (std::string_view line : str_split(cache, '\n')) {
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.empty() || line[0] == '/' || line[0] == '#') continue;
        const size_t eq = line.find('='), colon = line.rfind(':', eq);
        if (eq == std::string_view::npos || colon == std::string_view::npos) continue;
        std::string key(line.substr(0, colon)), type(line.substr(colon + 1, eq - colon - 1)), value(line.substr(eq + 1));
        if (key.size() > 1 && key.front() == '"' && key.back() == '"') key = key.substr(1, key.size() - 2);
        if (type == "INTERNAL" || type == "STATIC" || key.find_first_of(" ()\"#") != std::string::npos) continue;
        if (type == "UNINITIALIZED") type = "STRING";
        // (What the old folder found or made in itself, the new one does too.)
        if (value.ends_with("-NOTFOUND") || value == cache_dir || value.starts_with(cache_dir + "/")) continue;
        if (key.ends_with("_COMPILER_LAUNCHER")) continue;
        if (const auto l = link.find(key); l != link.end()) {
            l->second = unsanitized(value);
            continue;
        }
        if (key.find("_FLAGS") != std::string::npos) value = unsanitized(value);
        set(key, type, value);
    }
    for (const char* lang : {"C", "CXX", "HIP", "CUDA"}) set("CMAKE_" + std::string(lang) + "_COMPILER_LAUNCHER", "STRING", "sh;" + dir + "/blit_gpurace_cc.sh");
    for (auto& [key, value] : link) {
        const bool program = key == "CMAKE_EXE_LINKER_FLAGS";
        if (!value.empty()) value += ' ';
        if (checker == "scabbard") {
            if (program) value += "\"-L${blit_scabbard}\" -lrtl -lrtl.device -ldefaultStream.leg -lpthread";
        } else {
            value += "-fsanitize=thread \"-Wl,@" + dir + (program ? "/link\"" : "/wraps\"");
        }
        if (checker != "scabbard" || value.empty()) set(key, "STRING", value);
        else out += "set(blit_scabbard \"$ENV{SCABBARD_PATH}\")\nset(" + key + " \"" + [&] {
            std::string s;
            for (const char c : value) s += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
            return s;
        }() + "\" CACHE STRING \"\" FORCE)\n";
    }
    return out;
}

std::map<std::string, std::string> gpurace_files(const GpuRacePlan& p) {
    const bool cmake = p.build.empty();
    const auto got = [&](const char* key) { return cmake_cache_get(p.cache, key); };
    std::string config;  // (a generator of several configurations puts each in a folder of its own)
    if (cmake && !got("CMAKE_CONFIGURATION_TYPES").empty())
        for (const std::string_view c : str_split(got("CMAKE_CONFIGURATION_TYPES"), ';'))
            if (("/" + p.program).find("/" + std::string(c) + "/") != std::string::npos) config = c;
    const std::string cxx = cmake ? got("CMAKE_CXX_COMPILER") : std::string();
    const bool libcxx = (got("CMAKE_CXX_FLAGS") + p.build).find("-stdlib=libc++") != std::string::npos;
    std::string plan = "# What is checked, written by blit for run.sh.\n";
    const auto say = [&](const char* name, const std::string& value) { plan += std::string(name) + "=" + sh_quote(value) + "\n"; };
    say("TOOL", p.checker), say("KIND", cmake ? "cmake" : "command");
    say("ROOT", p.root), say("PROGRAM", p.program), say("ARGS", p.args), say("CWD", p.cwd);
    say("BUILD", p.build), say("SOURCE", cmake ? got("CMAKE_HOME_DIRECTORY") : ""), say("GENERATOR", cmake ? got("CMAKE_GENERATOR") : ""), say("TARGET", p.target), say("CONFIG", config);
    say("CXX_USED", cxx.empty() ? "" : sh_word(cxx, "+")), say("STDLIB", libcxx ? "-stdlib=libc++" : ""), say("SCABBARD", p.scabbard);
    std::map<std::string, std::string> files = {{"plan.sh", plan},
                                                {"run.sh", kRun},
                                                {"blit_gpurace_cc.sh", kCompile},
                                                {"blit_gpurace.cpp", kRecorder},
                                                {"blit_gpurace_calls.inc", kCalls},
                                                {"blit_gpurace_code.hpp", kCode},
                                                {".gitignore", "*\n"}};
    if (cmake) files["init.cmake"] = gpurace_cmake(p.cache, p.cache_dir, p.dir, p.checker);
    return files;
}

}  // namespace blit
