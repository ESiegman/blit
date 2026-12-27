#include "project.hpp"
#include "armtools.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string_view>
#include <utility>

#include "cpptests.hpp"
#include "shell.hpp"
#include "hls.hpp"
#include "mcuboards.hpp"
#include "strutil.hpp"
#include "amdtools.hpp"
#include "vcpkgstate.hpp"

namespace blit {

bool ProjectField::shown(const ProjectValues& v) const {
    if (when_key.empty()) return true;
    const auto it = v.find(when_key);
    return it != v.end() && std::find(when_values.begin(), when_values.end(), it->second) != when_values.end();
}

namespace {

// The words a language keeps for itself, each with a space either side. (C
// and C++: with `main`, which a namespace cannot be called beside main(),
// `std`, and the two GCC defines as macros.)
constexpr std::string_view kKeptC =
    " alignas alignof and and_eq asm auto bitand bitor bool break case catch char char8_t char16_t char32_t class co_await co_return co_yield compl concept const const_cast "
    "consteval constexpr constinit continue decltype default delete do double dynamic_cast else enum explicit export extern false float for friend goto if inline int long "
    "main mutable namespace new noexcept not not_eq nullptr operator or or_eq private protected public register reinterpret_cast requires restrict return short signed sizeof "
    "static static_assert static_cast std struct switch template this thread_local throw true try typedef typeid typename typeof typeof_unqual union unsigned using virtual void "
    "volatile wchar_t while xor xor_eq linux unix ";
constexpr std::string_view kKeptPython =
    " and as assert async await break class continue def del elif else except finally for from global if import in is lambda nonlocal not or pass raise return try while with yield ";
constexpr std::string_view kKeptMatlab =
    " break case catch classdef continue else elseif end for function global if otherwise parfor persistent return spmd switch try while ";

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.'; }
bool says_which(char c) { return c == '<' || c == '>' || c == '=' || c == '!' || c == '~'; }  // (of a version)

}  // namespace

std::string project_ident(const std::string& name, IdentIn in) {
    std::string out;
    for (const char c : name) out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    if (in != IdentIn::kC) out = str_lower(out);
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0]))) out.insert(out.begin(), in == IdentIn::kMatlab ? 'x' : '_');
    const std::string_view kept = in == IdentIn::kC ? kKeptC : in == IdentIn::kPython ? kKeptPython : kKeptMatlab;
    if (kept.find(" " + out + " ") != std::string_view::npos) out += '_';
    return out;
}

std::string pypi_requirement(std::string_view typed) {
    std::string s;
    for (const char c : typed)
        if (c != ' ' && c != '\t') s += c;
    size_t at = 0;
    while (at < s.size() && name_char(s[at])) ++at;
    if (!at || !std::isalnum(static_cast<unsigned char>(s[0])) || !std::isalnum(static_cast<unsigned char>(s[at - 1]))) return {};
    if (at < s.size() && s[at] == '[') {  // (its extras)
        const size_t end = s.find(']', at);
        if (end == std::string::npos || end == at + 1) return {};
        for (size_t i = at + 1; i < end; ++i)
            if (!name_char(s[i]) && s[i] != ',') return {};
        at = end + 1;
    }
    while (at < s.size()) {  // (">=2", and each after a comma)
        size_t op = at;
        while (op < s.size() && says_which(s[op])) ++op;
        const std::string_view how = std::string_view(s).substr(at, op - at);
        if (how != "<" && how != ">" && how != "<=" && how != ">=" && how != "==" && how != "!=" && how != "~=" && how != "===") return {};
        size_t end = op;
        while (end < s.size() && (name_char(s[end]) || s[end] == '*' || s[end] == '+' || (s[end] == '!' && s.compare(end, 2, "!=") != 0))) ++end;
        if (end == op) return {};
        at = end;
        if (at == s.size()) break;
        if (s[at] != ',' || at + 1 == s.size()) return {};
        ++at;
    }
    return s;
}

std::string pypi_name(std::string_view requirement) {
    std::string out;
    for (const char c : requirement) {
        if (!name_char(c)) break;
        if (c != '-' && c != '_' && c != '.') out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        else if (!out.ends_with('-')) out += '-';
    }
    return out;
}

std::vector<std::string> pypi_requirements(std::string_view list) {
    std::vector<std::string> out;
    std::string one;
    bool extras = false, comma = false;  // (between [ and ]; a comma since the last letter)
    for (size_t at = 0; at < list.size();) {
        const char c = list[at++];
        if (c != ' ' && c != ',' && c != '\t' && c != ';' && c != '\n') {
            if (c == '[' || c == ']') extras = c == '[';
            one += c;
            continue;
        }
        // Between two: another package, or more about this one ("a >= 2, < 3", "a[x, y]").
        comma = c == ',';
        while (at < list.size() && (list[at] == ' ' || list[at] == ',' || list[at] == '\t' || list[at] == ';' || list[at] == '\n')) comma |= list[at++] == ',';
        const char next = at < list.size() ? list[at] : '\0';
        if (!one.empty() && (extras || says_which(next) || says_which(one.back()) || next == '[')) {
            if (comma && !says_which(one.back())) one += ',';
            continue;
        }
        if (!one.empty()) out.push_back(std::exchange(one, {}));
    }
    if (!one.empty()) out.push_back(std::move(one));
    return out;
}

ProjectValues project_defaults(const std::vector<ProjectField>& fields) {
    ProjectValues v;
    for (const ProjectField& f : fields) v[f.key] = !f.def.empty() || f.kind != ProjectField::kChoice || f.choices.empty() ? f.def : f.choices[0];
    return v;
}

namespace {

using F = ProjectField;

// The fields, made: a choice (the first is the default unless one is
// given), a switch, a line of text, libraries from a lookup. `when`: shown
// only while another field has one of these values.
struct When {
    std::string key;
    std::vector<std::string> values;
};
F choice(std::string key, std::string label, std::vector<std::string> choices, std::string def = {}, When when = {}) {
    F f;
    f.key = std::move(key), f.label = std::move(label), f.kind = F::kChoice, f.choices = std::move(choices);
    f.def = def.empty() ? f.choices[0] : std::move(def);
    f.when_key = std::move(when.key), f.when_values = std::move(when.values);
    return f;
}
F flag(std::string key, std::string label, bool on, When when = {}) {
    F f;
    f.key = std::move(key), f.label = std::move(label), f.kind = F::kSwitch, f.def = on ? "true" : "false";
    f.when_key = std::move(when.key), f.when_values = std::move(when.values);
    return f;
}
F text(std::string key, std::string label, std::string def = {}, When when = {}) {
    F f;
    f.key = std::move(key), f.label = std::move(label), f.kind = F::kText, f.def = std::move(def);
    f.when_key = std::move(when.key), f.when_values = std::move(when.values);
    return f;
}
F libraries(std::string key, std::string label, std::string source, When when = {}) {
    F f;
    f.key = std::move(key), f.label = std::move(label), f.kind = F::kLibraries, f.source = std::move(source);
    f.when_key = std::move(when.key), f.when_values = std::move(when.values);
    return f;
}

struct Get {
    const ProjectValues& v;
    std::string operator[](const std::string& k) const {
        const auto it = v.find(k);
        return it == v.end() ? std::string() : it->second;
    }
    bool on(const std::string& k) const { return (*this)[k] == "true"; }
};

// Words in a list typed as "a b, c".
std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    std::string w;
    for (const char c : s + " ") {
        if (c == ' ' || c == ',' || c == '\t' || c == ';' || c == '\n') {
            if (!w.empty()) out.push_back(std::move(w));
            w.clear();
        } else {
            w += c;
        }
    }
    return out;
}

std::vector<std::string> lines_of(const std::string& s) { return str_owned(str_words(s, "\n")); }

// A name for build systems' targets: what it was called, with what they cannot have made _.
std::string target_name(const std::string& name) {
    std::string out;
    for (const char c : name) out += std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' ? c : '_';
    return out.empty() ? "app" : out;
}

// CMake keeps some target names for itself (CMP0037): a project called that
// has its target named otherwise, and its output is what it was called.
std::string cmake_target(const std::string& real) {
    for (const char* reserved : {"all", "clean", "help", "install", "package", "test", "edit_cache", "rebuild_cache", "list_install_components", "package_source", "install/local", "install/strip"})
        if (real == reserved) return real + "_app";
    return real;
}

// A word for sh: as it is when it is plain (= + too), else quoted (shell.hpp).
std::string project_word(std::string_view w) { return sh_word(w, "=+"); }

std::string joined(const std::vector<std::string>& list, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < list.size(); ++i) out += (i ? sep : "") + list[i];
    return out;
}

std::string clang_format(const std::string& style) {
    if (style.empty() || style == "None") return {};
    return "BasedOnStyle: " + style + "\nColumnLimit: 120\n";
}

// Text with @KEY@ put in for each of its keys.
std::string filled(std::string text, std::initializer_list<std::pair<std::string_view, std::string>> keys) {
    for (const auto& [key, value] : keys) {
        const std::string mark = "@" + std::string(key) + "@";
        for (size_t at = text.find(mark); at != std::string::npos; at = text.find(mark, at + value.size())) text.replace(at, mark.size(), value);
    }
    return text;
}

// clang-tidy's checks for C, and for C++.
constexpr const char* kTidyC =
    "Checks: >\n  -*,\n  bugprone-*,\n  cert-*,\n  clang-analyzer-*,\n  misc-*,\n  -misc-include-cleaner,\n  performance-*,\n  portability-*\n";
constexpr const char* kTidyCpp =
    "Checks: >\n  -*,\n  bugprone-*,\n  clang-analyzer-*,\n  cppcoreguidelines-*,\n  -cppcoreguidelines-avoid-magic-numbers,\n"
    "  misc-*,\n  -misc-include-cleaner,\n  modernize-*,\n  -modernize-use-trailing-return-type,\n  performance-*,\n  readability-*,\n"
    "  -readability-magic-numbers,\n  -readability-identifier-length\n";

// The files that go with any project's sources, each where its field is on:
// clangd's (the folder `database` has compile_commands.json; "" none),
// clang-format's, clang-tidy's (`tidy`: its checks) and what git leaves out.
void around_sources(ProjectPlan& p, const Get& v, const std::string& database, const std::string& ignored, const char* tidy = kTidyC) {
    if (v.on("clangd") && !database.empty()) p.files.push_back({".clangd", "CompileFlags:\n  CompilationDatabase: " + database + "\n"});
    if (const std::string f = clang_format(v["format"]); !f.empty()) p.files.push_back({".clang-format", f});
    if (v.on("tidy")) p.files.push_back({".clang-tidy", tidy});
    if (v.on("git")) p.files.push_back({".gitignore", ignored});
}

// A line of C++ that prints: std::println when the standard has it, else
// std::cout. `fmt` has {} where each of args goes.
std::string say(bool println, const std::string& fmt, const std::vector<std::string>& args = {}) {
    if (println) {
        std::string s = "    std::println(\"" + fmt + "\"";
        for (const std::string& a : args) s += ", " + a;
        return s + ");\n";
    }
    std::string s = "    std::cout << ";
    size_t at = 0, i = 0;
    bool first = true;
    auto put = [&](const std::string& part, bool literal) {
        if (part.empty() && literal) return;
        s += (first ? "" : " << ") + (literal ? "\"" + part + "\"" : part);
        first = false;
    };
    for (size_t brace; (brace = fmt.find("{}", at)) != std::string::npos; at = brace + 2) {
        put(fmt.substr(at, brace - at), true);
        if (i < args.size()) put(args[i++], false);
    }
    put(fmt.substr(at), true);
    return s + " << '\\n';\n";
}

const std::vector<std::string> kWarnings = {"Standard", "Strict", "Off"};
const std::vector<std::string> kFormats = {"None", "LLVM", "Google", "Chromium", "Mozilla", "WebKit"};

// ---------------------------------------------------------------- C, C++ and HIP with CMake

enum class Lang { kCxx, kC, kHip };

// The API a new project starts with, declared in include/NAME/NAME.h(pp)
// and defined in src/ (or in the header, for a header-only library).
struct Api {
    std::string header, source, call;
};
Api api_of(Lang lang, const std::string& id, bool header_only) {
    Api a;
    const std::string include = id + "/" + id + (lang == Lang::kC ? ".h" : ".hpp");
    if (lang == Lang::kC) {
        const std::string guard = str_upper(id) + "_H";
        a.header = "#ifndef " + guard + "\n#define " + guard + "\n\nint " + id + "_add(int a, int b);\n\n#endif\n";
        a.source = "#include \"" + include + "\"\n\nint " + id + "_add(int a, int b) { return a + b; }\n";
        a.call = id + "_add(2, 3)";
    } else {
        a.header = "#pragma once\n\nnamespace " + id + " {\n\n" + (header_only ? "inline int add(int a, int b) { return a + b; }\n" : "int add(int a, int b);\n") +
                   "\n}  // namespace " + id + "\n";
        a.source = "#include \"" + include + "\"\n\nnamespace " + id + " {\n\nint add(int a, int b) { return a + b; }\n\n}  // namespace " + id + "\n";
        a.call = id + "::add(2, 3)";
    }
    return a;
}

// HIP's: what the GPUs are, and y = a * x + y on one; HIP_CHECK for every call.
struct HipFiles {
    std::string check, header, source, main, test;
};
HipFiles hip_files(const std::string& name, const std::string& id) {
    HipFiles h;
    h.check = "#pragma once\n\n#include <cstdio>\n#include <cstdlib>\n\n#include <hip/hip_runtime.h>\n\n"
              "// A HIP call that must not fail: if it does, where and why, and the program ends.\n"
              "#define HIP_CHECK(expr)                                                         \\\n"
              "    do {                                                                        \\\n"
              "        const hipError_t hip_check_error_ = (expr);                             \\\n"
              "        if (hip_check_error_ != hipSuccess) {                                   \\\n"
              "            std::fprintf(stderr, \"%s:%d: %s: %s\\n\", __FILE__, __LINE__, #expr,   \\\n"
              "                         hipGetErrorString(hip_check_error_));                  \\\n"
              "            std::exit(1);                                                       \\\n"
              "        }                                                                       \\\n"
              "    } while (0)\n";
    h.header = "#pragma once\n\n#include <vector>\n\nnamespace " + id +
               " {\n\n// How many GPUs there are (0 if there are none, or no driver).\nint device_count();\n// Each GPU: its name, its architecture, its compute units.\n"
               "void print_devices();\n// y = a * x + y, on the GPU.\nvoid saxpy(float a, const std::vector<float>& x, std::vector<float>& y);\n\n}  // namespace " +
               id + "\n";
    h.source = "#include <cstdio>\n\n#include \"" + id + "/" + id + ".hpp\"\n#include \"" + id + "/hip_check.hpp\"\n\nnamespace " + id +
               " {\n\nnamespace {\n\n__global__ void saxpy_kernel(float a, const float* x, float* y, int n) {\n"
               "    const int i = static_cast<int>(blockIdx.x * blockDim.x + threadIdx.x);\n    if (i < n) y[i] = a * x[i] + y[i];\n}\n\n}  // namespace\n\n"
               "int device_count() {\n    int n = 0;\n    return hipGetDeviceCount(&n) == hipSuccess ? n : 0;\n}\n\n"
               "void print_devices() {\n    for (int d = 0; d < device_count(); ++d) {\n        hipDeviceProp_t p;\n        HIP_CHECK(hipGetDeviceProperties(&p, d));\n"
               "        std::printf(\"GPU %d: %s (%s), %d compute units, wavefront %d\\n\", d, p.name, p.gcnArchName, p.multiProcessorCount, p.warpSize);\n    }\n}\n\n"
               "void saxpy(float a, const std::vector<float>& x, std::vector<float>& y) {\n    const int n = static_cast<int>(x.size());\n"
               "    const size_t bytes = x.size() * sizeof(float);\n    float* dx = nullptr;\n    float* dy = nullptr;\n    HIP_CHECK(hipMalloc(&dx, bytes));\n"
               "    HIP_CHECK(hipMalloc(&dy, bytes));\n    HIP_CHECK(hipMemcpy(dx, x.data(), bytes, hipMemcpyHostToDevice));\n"
               "    HIP_CHECK(hipMemcpy(dy, y.data(), bytes, hipMemcpyHostToDevice));\n    constexpr int block = 256;\n"
               "    saxpy_kernel<<<(n + block - 1) / block, block>>>(a, dx, dy, n);\n    HIP_CHECK(hipGetLastError());\n"
               "    HIP_CHECK(hipMemcpy(y.data(), dy, bytes, hipMemcpyDeviceToHost));\n    HIP_CHECK(hipFree(dx));\n    HIP_CHECK(hipFree(dy));\n}\n\n}  // namespace " +
               id + "\n";
    const std::string check_run = "    const int n = 1 << 20;\n    std::vector<float> x(n, 1.0f), y(n, 2.0f);\n    " + id +
                                  "::saxpy(3.0f, x, y);\n    int wrong = 0;\n    for (const float v : y) wrong += std::fabs(v - 5.0f) > 1e-6f;\n";
    h.main = "#include <cmath>\n#include <cstdio>\n#include <vector>\n\n#include \"" + id + "/" + id + ".hpp\"\n\nint main() {\n    if (" + id +
             "::device_count() == 0) {\n        std::puts(\"No GPU found.\");\n        return 1;\n    }\n    std::puts(\"Hello from " + name + "\");\n    " + id +
             "::print_devices();\n" + check_run + "    std::printf(\"saxpy on %d floats: %s\\n\", n, wrong ? \"wrong\" : \"right\");\n    return wrong ? 1 : 0;\n}\n";
    h.test = "#include <cmath>\n#include <cstdio>\n#include <vector>\n\n#include \"" + id + "/" + id +
             ".hpp\"\n\n// 77: skipped (no GPU here), which CTest reports as such rather than as passing.\nint main() {\n    if (" + id +
             "::device_count() == 0) return 77;\n" + check_run + "    if (wrong) std::printf(\"saxpy: %d of %d wrong\\n\", wrong, n);\n    return wrong ? 1 : 0;\n}\n";
    return h;
}

std::string main_of(Lang lang, bool println, const std::string& name, const std::string& id, const Api& api) {
    const std::string include = id + "/" + id + (lang == Lang::kC ? ".h" : ".hpp");
    if (lang == Lang::kC)
        return "#include <stdio.h>\n\n#include \"" + include + "\"\n\nint main(void) {\n    printf(\"Hello from " + name + "\\n\");\n    printf(\"2 + 3 = %d\\n\", " + api.call +
               ");\n    return 0;\n}\n";
    return std::string(println ? "#include <print>\n" : "#include <iostream>\n") + "\n#include \"" + include + "\"\n\nint main() {\n" + say(println, "Hello from " + name) +
           say(println, "2 + 3 = {}", {api.call}) + "    return 0;\n}\n";
}

std::string tests_of(Lang lang, const std::string& tests, const std::string& id, const Api& api) {
    const std::string include = id + "/" + id + (lang == Lang::kC ? ".h" : ".hpp");
    if (const CppTests* f = cpp_tests(tests))
        return std::string(f->header) + "\n#include \"" + include + "\"\n\n" + filled(std::string(f->test), {{"ID", id}, {"CALL", api.call}});
    const bool c = lang == Lang::kC;
    const std::string q = c ? "" : "std::";
    return std::string(c ? "#include <stdio.h>\n" : "#include <cstdio>\n") + "\n#include \"" + include + "\"\n\nint main(" + (c ? "void" : "") + ") {\n    if (" + api.call +
           " != 5) {\n        " + q + "puts(\"add(2, 3) is not 5\");\n        return 1;\n    }\n    " + q + "puts(\"ok\");\n    return 0;\n}\n";
}

// The flags of each warning level, for GCC and Clang.
std::string warning_flags(Lang lang, const std::string& level) {
    if (level == "Off") return {};
    std::string w = "-Wall -Wextra";
    if (lang != Lang::kHip) w += " -Wpedantic";
    if (level == "Strict") {
        w += " -Wshadow -Wconversion";
        if (lang == Lang::kC) w += " -Wstrict-prototypes -Wmissing-prototypes";
    }
    return w;
}

// A CMake project of C, C++ or HIP: headers in include/, sources in src/, a
// program as a library of what it does and a thin main (so tests have
// something to link); flags on a target of their own, never global;
// libraries from vcpkg (and ROCm's, and pkg-config's) by their usage notes.
ProjectPlan cmake_plan(const ProjectValues& values, Lang lang) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], real = target_name(name), t = cmake_target(real), id = project_ident(name);
    const bool hip = lang == Lang::kHip, c_lang = lang == Lang::kC;
    const std::string lang_cmake = c_lang ? "C" : "CXX", ext = c_lang ? "c" : "cpp", hdr = c_lang ? "h" : "hpp";
    const std::string target = v["target"];
    const bool program = target == "Program", header_only = target == "Header-only library";
    std::string tests = v["tests"];
    if (tests == "true") tests = "CTest";
    if (tests == "false") tests = "None";
    const bool testing = !tests.empty() && tests != "None";
    const bool profiled = hip && program && v.on("profiling");  // (a library has nothing to run)
    const std::string std_level = v["std"];
    const bool println = lang == Lang::kCxx && (std_level == "23" || std_level == "26");
    const std::vector<std::string> libs = words(v["libraries"]), rocm_libs = words(v["rocm_libraries"]), modules = words(v["pkgconfig"]);
    const CppTests* const framework = cpp_tests(tests);
    // (No vcpkg on the machine and no libraries but the test framework's:
    // CMake's FetchContent brings that, rather than a find_package that fails.)
    const bool no_vcpkg = values.contains("vcpkg_root") && v["vcpkg_root"].empty();
    const bool fetch = framework && libs.empty() && no_vcpkg;
    const bool vcpkg = (!libs.empty() || framework) && !fetch;
    const std::string lib = program ? t + "_core" : t;  // what the libraries are linked to
    const std::string scope = header_only ? "INTERFACE" : "PUBLIC";
    const std::string sanitizers = v["sanitizers"];
    const std::string san_flags = sanitizers == "Thread"                ? "-fsanitize=thread"
                                  : sanitizers == "Address"             ? "-fsanitize=address -shared-libsan"
                                  : sanitizers.starts_with("Address")   ? "-fsanitize=address,undefined"
                                                                        : "";
    const std::string gen = v["generator"].empty() ? std::string("Ninja") : v["generator"];
    const bool own_gen = gen != "CMake's default";

    // What the libraries' usage notes say to write, for the target they go to.
    // (needs: those of the finds that who links the library, installed, needs too.)
    std::vector<std::string> finds, uses, unknown, needs;
    auto use = [&](const std::string& usage, const std::string& lib_name, const std::string& as) {
        if (usage.empty()) {
            unknown.push_back(lib_name);
            return;
        }
        for (const std::string& line : lines_of(usage)) {
            if (line.starts_with("find_")) {
                if (!std::ranges::contains(finds, line)) finds.push_back(line);
                // (A shared library's own are linked in it; a path found is written in its targets.)
                if (line.starts_with("find_package(") && (as != "PRIVATE" || target != "Shared library") && !std::ranges::contains(needs, line)) needs.push_back(line);
                continue;
            }
            std::string u = line;
            if (const size_t at = u.find("(main "); at != std::string::npos) u.replace(at, 6, "(" + lib + " ");
            for (const char* sc : {" PRIVATE ", " PUBLIC ", " INTERFACE "})
                if (const size_t at = u.find(sc); at != std::string::npos) {
                    u.replace(at, std::string_view(sc).size(), " " + as + " ");
                    break;
                }
            uses.push_back(u);
        }
    };
    // (ROCm's are the GPU code's alone: their targets bring HIP's compile flags,
    // which the C++ that uses the project's own header must not get.)
    for (const std::string& l : rocm_libs) use(v["usage:" + l], l, "PRIVATE");
    for (const std::string& l : libs) use(v["usage:" + l], l, scope);
    if (!modules.empty()) {
        finds.push_back("find_package(PkgConfig REQUIRED)");
        needs.push_back(finds.back());
        for (const std::string& m : modules) {
            const std::string var = str_upper(project_ident(m));
            finds.push_back("pkg_check_modules(" + var + " REQUIRED IMPORTED_TARGET " + m + ")");
            needs.push_back(finds.back());
            uses.push_back("target_link_libraries(" + lib + " " + scope + " PkgConfig::" + var + ")");
        }
    }
    // OpenMP, for C++ (not HIP: its own runtime).
    if (lang == Lang::kCxx && !hip && v.on("openmp")) {
        finds.push_back("find_package(OpenMP REQUIRED)");
        needs.push_back(finds.back());
        uses.push_back("target_link_libraries(" + lib + " " + scope + " OpenMP::OpenMP_CXX)");
    }
    if (fetch) {
        const std::string pkg(framework->fetched);
        finds.push_back("# (No vcpkg here: the test framework comes from its repository.)\ninclude(FetchContent)\nFetchContent_Declare(" + pkg + " GIT_REPOSITORY " +
                        std::string(framework->repository) + " GIT_TAG " + std::string(framework->tag) + " GIT_SHALLOW TRUE)\n" + std::string(framework->fetched_first) +
                        "FetchContent_MakeAvailable(" + pkg + ")");
    } else if (framework) {
        finds.push_back("find_package(" + std::string(framework->find) + ")");
    }

    // CMakeLists.txt
    std::string c = "cmake_minimum_required(VERSION 3.25)\n\n";
    if (vcpkg)
        c += "# The libraries in vcpkg.json come from vcpkg: its toolchain, from VCPKG_ROOT.\nif(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND DEFINED ENV{VCPKG_ROOT})\n"
             "  set(CMAKE_TOOLCHAIN_FILE \"$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake\" CACHE FILEPATH \"vcpkg's toolchain\")\nendif()\n\n";
    if (hip)
        c += "# ROCm: where ROCM_PATH says, else where it usually is. The GPUs to build for are the\n"
             "# presets' (CMAKE_HIP_ARCHITECTURES), or -DCMAKE_HIP_ARCHITECTURES=gfx942 and the like.\n"
             "if(DEFINED ENV{ROCM_PATH})\n  list(APPEND CMAKE_PREFIX_PATH \"$ENV{ROCM_PATH}\")\nelse()\n  list(APPEND CMAKE_PREFIX_PATH /opt/rocm)\nendif()\n\n";
    c += "project(" + t + " VERSION 0.1.0 LANGUAGES " + (hip ? "CXX HIP" : lang_cmake) + ")\n\n";
    for (const std::string& l : hip ? std::vector<std::string>{"CXX", "HIP"} : std::vector<std::string>{lang_cmake})
        c += "set(CMAKE_" + l + "_STANDARD " + std_level + ")\nset(CMAKE_" + l + "_STANDARD_REQUIRED ON)\nset(CMAKE_" + l + "_EXTENSIONS OFF)\n";
    if (v.on("clangd")) c += "set(CMAKE_EXPORT_COMPILE_COMMANDS ON)\n";
    c += "\nif(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)\n  set(CMAKE_BUILD_TYPE " + std::string(hip ? "RelWithDebInfo" : "Debug") +
         " CACHE STRING \"Debug, Release, RelWithDebInfo or MinSizeRel\" FORCE)\nendif()\n";
    if (v.on("lto")) {
        c += "\n# Link-time optimization in Release builds, where the compiler can do it.\ninclude(CheckIPOSupported)\n";
        c += "check_ipo_supported(RESULT " + id + "_ipo OUTPUT " + id + "_ipo_why LANGUAGES " + lang_cmake + ")\n";
        c += "if(" + id + "_ipo)\n  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)\nelse()\n  message(STATUS \"No link-time optimization: ${" + id + "_ipo_why}\")\nendif()\n";
    }
    if (!finds.empty()) c += "\n" + joined(finds, "\n") + "\n";

    // The flags every target of the project's builds with.
    const std::string flags = t + "_flags";
    const bool with_flags = !header_only || testing;
    if (with_flags) {
        c += "\n# What every target here is built with: warnings, sanitizers, tuning.\nadd_library(" + flags + " INTERFACE)\n";
        const std::string langs = hip ? "CXX,HIP" : lang_cmake;
        if (const std::string w = warning_flags(lang, v["warnings"]); !w.empty()) {
            std::string list = w;
            std::replace(list.begin(), list.end(), ' ', ';');
            c += "if(MSVC)\n  target_compile_options(" + flags + " INTERFACE /W4)\nelse()\n  target_compile_options(" + flags + " INTERFACE \"$<$<COMPILE_LANGUAGE:" + langs +
                 ">:" + list + ">\")\nendif()\n";
        }
        if (!san_flags.empty()) {
            std::string list = san_flags + " -fno-omit-frame-pointer";
            std::replace(list.begin(), list.end(), ' ', ';');
            std::string link = san_flags;
            std::replace(link.begin(), link.end(), ' ', ';');
            c += "if(NOT MSVC)  # sanitizers, in Debug builds\n";
            c += "  target_compile_options(" + flags + " INTERFACE \"$<$<CONFIG:Debug>:" + list + ">\")\n";
            c += "  target_link_options(" + flags + " INTERFACE \"$<$<CONFIG:Debug>:" + link + ">\")\nendif()\n";
        }
        if (c_lang && v.on("hardening"))
            c += "if(NOT MSVC)  # hardening, in optimized builds\n  target_compile_definitions(" + flags +
                 " INTERFACE \"$<$<NOT:$<CONFIG:Debug>>:_FORTIFY_SOURCE=3>\")\n  target_compile_options(" + flags + " INTERFACE -fstack-protector-strong)\nendif()\n";
        if (v["tuning"].starts_with("This machine")) {
            const std::string check = c_lang ? "check_c_compiler_flag" : "check_cxx_compiler_flag";
            c += "# Release builds for this machine's processor.\ninclude(" + std::string(c_lang ? "CheckCCompilerFlag" : "CheckCXXCompilerFlag") + ")\n";
            c += check + "(-march=native " + id + "_march_native)\n" + check + "(-mcpu=native " + id + "_mcpu_native)\n";
            const std::string when = "$<AND:$<CONFIG:Release,RelWithDebInfo>,$<COMPILE_LANGUAGE:" + langs + ">>";
            c += "if(" + id + "_march_native)\n  target_compile_options(" + flags + " INTERFACE \"$<" + when + ":-march=native>\")\n";
            c += "elseif(" + id + "_mcpu_native)\n  target_compile_options(" + flags + " INTERFACE \"$<" + when + ":-mcpu=native>\")\nendif()\n";
        }
    }

    // The targets.
    const std::string source = hip ? "src/" + id + ".hip" : "src/" + id + "." + ext;
    c += "\n";
    if (header_only) {
        c += "add_library(" + t + " INTERFACE)\ntarget_include_directories(" + t + " INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>)\n";
        c += "target_compile_features(" + t + " INTERFACE " + std::string(c_lang ? "c" : "cxx") + "_std_" + std_level + ")\n";
    } else if (program) {
        c += "add_library(" + lib + " STATIC " + source + ")\ntarget_include_directories(" + lib + " PUBLIC include)\n";
        c += "target_link_libraries(" + lib + " PRIVATE " + flags + ")\n";
        c += "\nadd_executable(" + t + " src/main." + ext + ")\ntarget_link_libraries(" + t + " PRIVATE " + flags + " " + lib + ")\n";
    } else {
        c += "add_library(" + t + (target == "Shared library" ? " SHARED " : " STATIC ") + source + ")\ntarget_include_directories(" + t +
             " PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>)\n";
        c += "target_link_libraries(" + t + " PRIVATE $<BUILD_INTERFACE:" + flags + ">)\n";
        if (target == "Shared library") c += "set_target_properties(" + t + " PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)  # (a DLL exports nothing otherwise)\n";
    }
    if (t != real && !header_only) c += "set_target_properties(" + t + " PROPERTIES OUTPUT_NAME " + real + ")  # (" + real + " is a name CMake keeps for itself)\n";
    if (!uses.empty() || !unknown.empty()) {
        c += "\n# The libraries.\n";
        for (const std::string& u : uses) c += u + "\n";
        for (const std::string& l : unknown)
            c += "# " + l + ": vcpkg says what to find_package and link (target_link_libraries(" + lib + " " + scope + " ...)) when it installs it.\n";
    }
    if (!program && v.on("install")) {
        const std::string dir = "${CMAKE_INSTALL_LIBDIR}/cmake/" + t, made = "${CMAKE_CURRENT_BINARY_DIR}/" + t;
        c += "\n# Installed, it is found by find_package(" + t + " CONFIG), and linked as " + t + "::" + t + ".\n";
        c += "include(GNUInstallDirs)\ninclude(CMakePackageConfigHelpers)\ninstall(TARGETS " + t + " EXPORT " + t + "Targets)\ninstall(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})\ninstall(EXPORT " +
             t + "Targets NAMESPACE " + t + ":: DESTINATION " + dir + ")\n";
        c += "configure_package_config_file(cmake/" + t + "Config.cmake.in " + made + "Config.cmake INSTALL_DESTINATION " + dir + ")\n";
        c += "write_basic_package_version_file(" + made + "ConfigVersion.cmake COMPATIBILITY SameMajorVersion" + (header_only ? " ARCH_INDEPENDENT" : "") + ")\n";
        c += "install(FILES " + made + "Config.cmake " + made + "ConfigVersion.cmake DESTINATION " + dir + ")\n";
        // What find_package(t) reads: the libraries it needs found first, then its targets.
        std::string config = "@PACKAGE_INIT@\n\n";
        if (!needs.empty()) config += "include(CMakeFindDependencyMacro)\n";
        for (std::string line : needs) {
            if (line.starts_with("find_package(")) {
                line.replace(0, 12, "find_dependency");
                if (const size_t at = line.find(" REQUIRED"); at != std::string::npos) line.erase(at, 9);  // (find_dependency passes on what its caller asked)
            }
            config += line + "\n";
        }
        config += std::string(needs.empty() ? "" : "\n") + "include(\"${CMAKE_CURRENT_LIST_DIR}/" + t + "Targets.cmake\")\ncheck_required_components(" + t + ")\n";
        p.files.push_back({"cmake/" + t + "Config.cmake.in", config});
    }

    // A Python module, made with pybind11 or nanobind, of the library's API.
    if (const std::string py = v["pymodule"]; lang == Lang::kCxx && !hip && (py == "pybind11" || py == "nanobind")) {
        const std::string mod = id + "_py";
        const bool nb = py == "nanobind";
        c += "\n# The Python module " + mod + " (python/" + mod + ".cpp), with " + py + ": import " + mod + "\n";
        c += "find_package(Python 3.9 REQUIRED COMPONENTS Interpreter Development.Module)\ninclude(FetchContent)\n";
        c += nb ? "FetchContent_Declare(nanobind GIT_REPOSITORY https://github.com/wjakob/nanobind.git GIT_TAG v2.10.2 GIT_SHALLOW TRUE GIT_SUBMODULES_RECURSE TRUE)\n"
                  "FetchContent_MakeAvailable(nanobind)\n"
                : "FetchContent_Declare(pybind11 GIT_REPOSITORY https://github.com/pybind/pybind11.git GIT_TAG v3.0.1 GIT_SHALLOW TRUE)\nFetchContent_MakeAvailable(pybind11)\n";
        if (!header_only) c += "set_target_properties(" + lib + " PROPERTIES POSITION_INDEPENDENT_CODE ON)\n";
        c += std::string(nb ? "nanobind_add_module(" : "pybind11_add_module(") + mod + " python/" + mod + ".cpp)\ntarget_link_libraries(" + mod + " PRIVATE " + lib + ")\n";
        const std::string inc = "#include \"" + id + "/" + id + ".hpp\"\n\n";
        p.files.push_back({"python/" + mod + ".cpp",
                           nb ? "#include <nanobind/nanobind.h>\n\n" + inc + "NB_MODULE(" + mod + ", m) {\n    m.def(\"add\", &" + id + "::add, \"Adds two numbers.\");\n}\n"
                              : "#include <pybind11/pybind11.h>\n\n" + inc + "PYBIND11_MODULE(" + mod + ", m) {\n    m.def(\"add\", &" + id + "::add, \"Adds two numbers.\");\n}\n"});
    }

    // Tests.
    if (testing) {
        const std::string tt = t + "_tests";
        const std::string fw = framework ? " " + std::string(framework->link) : std::string();
        c += "\nenable_testing()\nadd_executable(" + tt + " tests/test_" + id + "." + ext + ")\n";
        c += "target_link_libraries(" + tt + " PRIVATE " + flags + " " + lib + fw + ")\n";
        c += filled(framework ? std::string(framework->cmake) : "add_test(NAME @T@ COMMAND @T@)\n", {{"T", tt}});
        if (hip)
            c += "set_tests_properties(" + tt + " PROPERTIES LABELS gpu SKIP_RETURN_CODE 77" + (sanitizers == "Address" ? " ENVIRONMENT HSA_XNACK=1" : "") +
                 ")  # (ctest -LE gpu: all but these)\n";
    }
    p.files.push_back({"CMakeLists.txt", c});

    // The sources.
    const Api api = api_of(lang, id, header_only);
    if (hip) {
        const HipFiles h = hip_files(name, id);
        p.files.push_back({"include/" + id + "/" + id + ".hpp", h.header});
        p.files.push_back({"include/" + id + "/hip_check.hpp", h.check});
        p.files.push_back({source, h.source});
        if (program) p.files.push_back({"src/main.cpp", h.main});
        if (testing) p.files.push_back({"tests/test_" + id + ".cpp", h.test});
        p.open = source;
    } else {
        p.files.push_back({"include/" + id + "/" + id + "." + hdr, api.header});
        p.open = "include/" + id + "/" + id + "." + hdr;
        if (!header_only) {
            p.files.push_back({source, api.source});
            p.open = source;
        }
        if (program) {
            p.files.push_back({"src/main." + ext, main_of(lang, println, name, id, api)});
            p.open = "src/main." + ext;
        }
        if (testing) p.files.push_back({"tests/test_" + id + "." + ext, tests_of(lang, tests, id, api)});
    }
    if (vcpkg) {
        std::vector<std::string> all = libs;
        if (framework) all.emplace_back(framework->vcpkg);
        std::string deps;
        for (size_t i = 0; i < all.size(); ++i) deps += (i ? ",\n    \"" : "\n    \"") + all[i] + "\"";
        const std::string baseline = v["vcpkg_baseline"];
        p.files.push_back({"vcpkg.json", "{\n  \"name\": \"" + vcpkg_name(name) + "\",\n  \"version-string\": \"0.1.0\",\n" +
                                             (baseline.empty() ? std::string() : "  \"builtin-baseline\": \"" + baseline + "\",\n") + "  \"dependencies\": [" + deps +
                                             "\n  ]\n}\n"});
    }

    // Presets: debug (with the sanitizers), release, and ci (warnings as errors).
    // (HIP's debug build first too, unless it has ASan, which on the GPU
    // needs xnack, that most GPUs, a Radeon's, have not: a release build's
    // locals were optimized away under rocgdb.)
    const bool hip_release = hip && sanitizers == "Address";
    const std::string first = hip_release ? "release" : "debug";
    if (v.on("presets")) {
        std::string arch;
        for (const std::string& a : words(v["gpu"])) arch += (arch.empty() ? "" : ";") + a;
        std::string arch_xnack;  // (ASan on the GPU needs xnack+)
        for (const std::string& a : words(v["gpu"])) arch_xnack += (arch_xnack.empty() ? "" : ";") + a + ":xnack+";
        struct Preset {
            const char* name;
            const char* shown;
            const char* type;
            bool werror;
        };
        Preset presets[] = {{"debug", "Debug", "Debug", false},
                            {"release", hip ? "Release, with debug information" : "Release", hip ? "RelWithDebInfo" : "Release", false},
                            {"ci", "CI (warnings are errors)", "Release", true}};
        if (hip_release) std::swap(presets[0], presets[1]);  // (the one configured comes first: the Run button builds the first build preset)
        std::string pr = "{\n  \"version\": 6,\n  \"configurePresets\": [\n";
        for (size_t i = 0; i < std::size(presets); ++i) {
            const Preset& s = presets[i];
            std::string cache = "\"CMAKE_BUILD_TYPE\": \"" + std::string(s.type) + "\"";
            if (s.werror) cache += ", \"CMAKE_COMPILE_WARNING_AS_ERROR\": \"ON\"";
            if (hip && !arch.empty())
                cache += ", \"CMAKE_HIP_ARCHITECTURES\": \"" + (std::string(s.name) == "debug" && sanitizers == "Address" ? arch_xnack : arch) + "\"";
            pr += std::string("    {\n      \"name\": \"") + s.name + "\",\n      \"displayName\": \"" + s.shown + "\",\n" +
                  (own_gen ? "      \"generator\": \"" + gen + "\",\n" : "") + "      \"binaryDir\": \"${sourceDir}/build/" + s.name + "\",\n      \"cacheVariables\": {" +
                  cache + "}\n    }" + (i + 1 < std::size(presets) ? ",\n" : "\n");
        }
        pr += "  ],\n  \"buildPresets\": [\n";
        for (size_t i = 0; i < std::size(presets); ++i)
            pr += std::string("    {\"name\": \"") + presets[i].name + "\", \"configurePreset\": \"" + presets[i].name + "\"}" + (i + 1 < std::size(presets) ? ",\n" : "\n");
        pr += "  ]";
        if (testing) {
            pr += ",\n  \"testPresets\": [\n";
            for (size_t i = 0; i < std::size(presets); ++i)
                pr += std::string("    {\"name\": \"") + presets[i].name + "\", \"configurePreset\": \"" + presets[i].name +
                      "\", \"output\": {\"outputOnFailure\": true}}" + (i + 1 < std::size(presets) ? ",\n" : "\n");
            pr += "  ]";
        }
        pr += "\n}\n";
        p.files.push_back({"CMakePresets.json", pr});
    }
    around_sources(p, v, v.on("presets") ? "build/" + first : std::string(),
                   std::string("build/\n.cache/\ncompile_commands.json\nCMakeUserPresets.json\n") + (vcpkg ? "vcpkg_installed/\n" : "") + (profiled ? "profile/\n" : ""),
                   c_lang ? kTidyC : kTidyCpp);
    if (profiled) {
        const std::string make = v.on("presets") ? "cmake --build --preset release" : "cmake --build build", at = v.on("presets") ? "build/release/" : "build/";
        p.files.push_back({"scripts/profile.sh", "#!/bin/sh\n# The program, profiled with rocprofv3: each kernel's times, into profile/.\nset -e\ncd \"$(dirname \"$0\")/..\"\n"
                                                 + make + "\nrocprofv3 --kernel-trace --stats -d profile -o run -- ./" + at + real + " \"$@\"\n"});
    }
    const std::string configure = v.on("presets") ? "cmake --preset " + first : "cmake -S . -B build" + std::string(own_gen ? " -G " + project_word(gen) : "");
    std::vector<std::string> env;
    if (vcpkg && !v["vcpkg_root"].empty()) env.push_back("VCPKG_ROOT=" + project_word(v["vcpkg_root"]));
    if (hip && !v["rocm_root"].empty()) env.push_back("ROCM_PATH=" + project_word(v["rocm_root"]));
    if (v.on("readme")) {
        const std::string build = v.on("presets") ? "cmake --build --preset " + first : "cmake --build build";
        const std::string test = testing ? (v.on("presets") ? "\nctest --preset " + first : "\nctest --test-dir build") : "";
        std::string notes;
        if (vcpkg) notes += "Its libraries come from vcpkg: VCPKG_ROOT says where vcpkg is.\n";
        if (hip) notes += "ROCM_PATH says where ROCm is (else /opt/rocm); the GPUs it is built for are the presets' CMAKE_HIP_ARCHITECTURES.\n";
        if (profiled) notes += "scripts/profile.sh profiles it with rocprofv3.\n";
        p.files.push_back({"README.md", "# " + name + "\n\n" + notes + (notes.empty() ? "" : "\n") + "```sh\n" + configure + "\n" + build + test + "\n```\n"});
    }
    if (v.on("configure")) p.then = (env.empty() ? std::string() : joined(env, " ") + " ") + configure;
    if (profiled) p.then = "chmod +x scripts/profile.sh" + (p.then.empty() ? std::string() : "; " + p.then);
    return p;
}

// ---------------------------------------------------------------- C with Meson or make

ProjectPlan meson_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], t = target_name(name), id = project_ident(name);
    const std::string target = v["target"];
    const bool program = target == "Program", testing = v.on("tests");
    const std::string lib = project_ident(program ? t + "_core" : t);
    const std::vector<std::string> modules = words(v["pkgconfig"]);
    const std::string sanitizers = v["sanitizers"];
    const std::string san = sanitizers == "Thread" ? "thread" : sanitizers == "None" ? "none" : "address,undefined";
    std::string m = "project('" + t + "', 'c',\n  version: '0.1.0',\n  meson_version: '>=1.1',\n  default_options: ['c_std=c" + v["std"] + "', 'warning_level=" +
                    std::string(v["warnings"] == "Off" ? "1" : "3") + "', 'buildtype=debug', 'b_sanitize=" + san + "'])\n\ncc = meson.get_compiler('c')\n";
    if (v["warnings"] == "Strict")
        m += "add_project_arguments(cc.get_supported_arguments(['-Wshadow', '-Wconversion', '-Wstrict-prototypes', '-Wmissing-prototypes']), language: 'c')\n";
    if (v.on("hardening"))
        m += "if get_option('buildtype') != 'debug'\n  add_project_arguments(cc.get_supported_arguments(['-D_FORTIFY_SOURCE=3', '-fstack-protector-strong']), language: 'c')\nendif\n";
    if (v["tuning"].starts_with("This machine"))
        m += "if get_option('buildtype').startswith('release')\n  add_project_arguments(cc.first_supported_argument(['-march=native', '-mcpu=native']), language: 'c')\nendif\n";
    m += "\ninc = include_directories('include')\ndeps = [";
    for (size_t i = 0; i < modules.size(); ++i) m += (i ? ", " : "") + std::string("dependency('") + modules[i] + "')";
    m += "]\n\n";
    const std::string kind = target == "Shared library" ? "shared_library" : "static_library";
    m += lib + " = " + (program ? "static_library" : kind) + "('" + (program ? t + "_core" : t) + "', 'src/" + id + ".c', include_directories: inc, dependencies: deps" +
         (program ? "" : ", install: true") + ")\n";
    m += lib + "_dep = declare_dependency(link_with: " + lib + ", include_directories: inc, dependencies: deps)\n";
    if (program) m += "executable('" + t + "', 'src/main.c', dependencies: " + lib + "_dep, install: true)\n";
    if (!program) m += "install_subdir('include/" + id + "', install_dir: get_option('includedir'))\n";
    if (testing) m += "\ntest('" + id + "', executable('test_" + id + "', 'tests/test_" + id + ".c', dependencies: " + lib + "_dep))\n";
    p.files.push_back({"meson.build", m});
    const Api api = api_of(Lang::kC, id, false);
    p.files.push_back({"include/" + id + "/" + id + ".h", api.header});
    p.files.push_back({"src/" + id + ".c", api.source});
    p.open = "src/" + id + ".c";
    if (program) {
        p.files.push_back({"src/main.c", main_of(Lang::kC, false, name, id, api)});
        p.open = "src/main.c";
    }
    if (testing) p.files.push_back({"tests/test_" + id + ".c", tests_of(Lang::kC, "CTest", id, api)});
    around_sources(p, v, "build", "build/\nbuild-*/\n.cache/\n");
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\n```sh\nmeson setup build                 # debug, with the sanitizers\nmeson compile -C build" +
                                             std::string(testing ? "\nmeson test -C build" : "") +
                                             "\nmeson setup build-release --buildtype=release -Db_sanitize=none\n```\n"});
    if (v.on("configure")) p.then = "meson setup build";
    return p;
}

ProjectPlan make_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], t = target_name(name), id = project_ident(name);
    const std::string target = v["target"];
    const bool program = target == "Program", shared = target == "Shared library", testing = v.on("tests");
    const std::vector<std::string> modules = words(v["pkgconfig"]);
    const std::string w = warning_flags(Lang::kC, v["warnings"]);
    const std::string san = v["sanitizers"] == "Thread" ? "-fsanitize=thread" : v["sanitizers"] == "None" ? "" : "-fsanitize=address,undefined";
    const bool native = v["tuning"].starts_with("This machine");
    std::string m = "# make: a debug build in build/debug; make BUILD=release: an optimized one in build/release.\nCC ?= cc\nBUILD ?= debug\n\n";
    m += "CFLAGS := -std=c" + v["std"] + (w.empty() ? "" : " " + w) + " -MMD -MP" + (shared ? " -fPIC" : "") + "\nCPPFLAGS := -Iinclude\nLDFLAGS :=\nLDLIBS :=\n";
    if (!modules.empty()) {
        const std::string mods = joined(modules, " ");
        m += "\n# Libraries, by pkg-config.\nCFLAGS += $(shell pkg-config --cflags " + mods + ")\nLDLIBS += $(shell pkg-config --libs " + mods + ")\n";
    }
    m += "\nifeq ($(BUILD),release)\n" +
         std::string(native ? "  # This machine's processor, with whichever of the flags the compiler has.\n"
                              "  NATIVE := $(shell for f in -march=native -mcpu=native; do $(CC) $$f -x c -fsyntax-only /dev/null >/dev/null 2>&1 && echo $$f && break; done)\n"
                            : "") +
         "  CFLAGS += -O2 -DNDEBUG" + std::string(native ? " $(NATIVE)" : "") +
         (v.on("hardening") ? "\n  CPPFLAGS += -D_FORTIFY_SOURCE=3\n  CFLAGS += -fstack-protector-strong" : "") + "\nelse\n  CFLAGS += -O0 -g" +
         (san.empty() ? "" : " " + san + " -fno-omit-frame-pointer") + "\n" + (san.empty() ? "" : "  LDFLAGS += " + san + "\n") + "endif\n";
    m += "\nOUT := build/$(BUILD)\nSRC := $(wildcard src/*.c)\nOBJ := $(SRC:src/%.c=$(OUT)/%.o)\nCORE := $(filter-out $(OUT)/main.o,$(OBJ))\n";
    if (program)
        m += "BIN := $(OUT)/" + t + "\n\nall: $(BIN)\n\n$(BIN): $(OBJ)\n\t$(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@ $(LDLIBS)\n\nrun: $(BIN)\n\t./$(BIN)\n\n";
    else if (shared)
        m += "LIB := $(OUT)/lib" + t + ".so\n\nall: $(LIB)\n\n$(LIB): $(OBJ)\n\t$(CC) -shared $(LDFLAGS) $^ -o $@ $(LDLIBS)\n\n";
    else
        m += "LIB := $(OUT)/lib" + t + ".a\n\nall: $(LIB)\n\n$(LIB): $(OBJ)\n\tar rcs $@ $^\n\n";
    m += "$(OUT)/%.o: src/%.c | $(OUT)\n\t$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@\n\n$(OUT):\n\tmkdir -p $@\n\n";
    if (testing)
        m += "$(OUT)/test_" + id + ": tests/test_" + id + ".c $(CORE) | $(OUT)\n\t$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $^ -o $@ $(LDLIBS)\n\ntest: $(OUT)/test_" + id +
             "\n\t./$(OUT)/test_" + id + "\n\n";
    m += "release:\n\t$(MAKE) BUILD=release\n\nclean:\n\trm -rf build\n\n-include $(OBJ:.o=.d)\n\n.PHONY: all " + std::string(program ? "run " : "") +
         (testing ? "test " : "") + "release clean\n";
    p.files.push_back({"Makefile", m});
    const Api api = api_of(Lang::kC, id, false);
    p.files.push_back({"include/" + id + "/" + id + ".h", api.header});
    p.files.push_back({"src/" + id + ".c", api.source});
    p.open = "src/" + id + ".c";
    if (program) {
        p.files.push_back({"src/main.c", main_of(Lang::kC, false, name, id, api)});
        p.open = "src/main.c";
    }
    if (testing) p.files.push_back({"tests/test_" + id + ".c", tests_of(Lang::kC, "CTest", id, api)});
    if (v.on("clangd")) {
        std::string flags = "-std=c" + v["std"] + "\n-Iinclude\n";
        for (const std::string& f : words(w)) flags += f + "\n";
        p.files.push_back({"compile_flags.txt", flags});
    }
    around_sources(p, v, {}, "build/\n.cache/\n");
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\n```sh\nmake          # build/debug, with the sanitizers\n" + std::string(testing ? "make test\n" : "") +
                                             "make release  # build/release\n```\n"});
    return p;
}

ProjectPlan c_plan(const ProjectValues& values) {
    const std::string build = Get{values}["build"];
    if (build == "Meson") return meson_plan(values);
    if (build == "Make") return make_plan(values);
    return cmake_plan(values, Lang::kC);
}

// ---------------------------------------------------------------- Python

ProjectPlan python_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], pkg = project_ident(name, IdentIn::kPython);
    const bool uv = v["manager"] != "pip";
    const std::string type = v["type"];
    const bool script = type == "Script", library = type == "Library", app = !script && !library;
    const bool src = v["layout"] != "Flat";
    const std::string dir = src ? "src/" + pkg : pkg;
    const std::string backend = script ? "None" : uv ? v["backend_uv"] : v["backend_pip"];
    const bool packaged = backend != "None" && !backend.empty();
    const std::vector<std::string> deps = pypi_requirements(v["deps"]), dev_deps = pypi_requirements(v["dev"]);
    std::string py = v["python"];
    if (py.empty()) py = "3.13";
    std::string pyshort = py;
    pyshort.erase(std::remove(pyshort.begin(), pyshort.end(), '.'), pyshort.end());
    const std::string tests = script ? "None" : v["tests"];
    const std::string types = v["types"];
    const bool ruff = v.on("ruff"), cli = app && v.on("cli") && packaged;
    std::vector<std::string> tools;  // the dev tools the choices need
    if (tests == "pytest") tools.push_back("pytest");
    if (ruff) tools.push_back("ruff");
    if (!types.empty() && types != "None") tools.push_back(types);
    auto quoted_list = [](const std::vector<std::string>& list) {
        std::string out;
        for (size_t i = 0; i < list.size(); ++i) out += (i ? ", \"" : "\"") + list[i] + "\"";
        return out;
    };
    const std::string run_py = uv ? "uv run" : ".venv/bin/python";
    // Under src/ with nothing to install it, the package is found by the path.
    const std::string path_env = src && !packaged ? "PYTHONPATH=src " : "";

    if (script) {
        // One file, with what it needs written in it (PEP 723): `uv run` reads that.
        p.files.push_back({pkg + ".py", "# /// script\n# requires-python = \">=" + py + "\"\n# dependencies = [" + quoted_list(deps) + "]\n# ///\n\"\"\"" + name +
                                            ".\"\"\"\n\n\ndef main() -> None:\n    print(\"Hello from " + name + "\")\n\n\nif __name__ == \"__main__\":\n    main()\n"});
        p.open = pkg + ".py";
        if (!uv && !deps.empty()) p.files.push_back({"requirements.txt", joined(deps, "\n") + "\n"});
    } else {
        std::string t;
        t += "[project]\nname = \"" + name + "\"\nversion = \"0.1.0\"\ndescription = \"\"\n" + std::string(v.on("readme") ? "readme = \"README.md\"\n" : "") +
             "requires-python = \">=" + py + "\"\ndependencies = [" + quoted_list(deps) + "]\n";
        if (cli) t += "\n[project.scripts]\n\"" + name + "\" = \"" + pkg + ".__main__:main\"\n";
        if (packaged) {
            if (backend == "uv_build") {
                const std::string ver = v["uv_version"];  // (uv_build's version is uv's)
                std::string bound;
                if (const size_t dot = ver.find('.'); dot != std::string::npos) {
                    const size_t dot2 = ver.find('.', dot + 1);
                    bound = ver.substr(0, dot + 1) + std::to_string(std::atoi(ver.substr(dot + 1, dot2 - dot - 1).c_str()) + 1);
                }
                t += "\n[build-system]\nrequires = [\"uv_build" + (ver.empty() || bound.empty() ? std::string() : ">=" + ver + ",<" + bound) +
                     "\"]\nbuild-backend = \"uv_build\"\n";
                if (!src) t += "\n[tool.uv.build-backend]\nmodule-root = \"\"\n";
            } else if (backend == "hatchling") {
                t += "\n[build-system]\nrequires = [\"hatchling\"]\nbuild-backend = \"hatchling.build\"\n\n[tool.hatch.build.targets.wheel]\npackages = [\"" + dir + "\"]\n";
            } else {
                t += "\n[build-system]\nrequires = [\"setuptools>=77\"]\nbuild-backend = \"setuptools.build_meta\"\n";
            }
        }
        {
            std::vector<std::string> dev = tools;
            dev.insert(dev.end(), dev_deps.begin(), dev_deps.end());
            if (!dev.empty()) t += "\n[dependency-groups]\ndev = [" + quoted_list(dev) + "]\n";
        }
        if (ruff) t += "\n[tool.ruff]\nline-length = 100\ntarget-version = \"py" + pyshort + "\"\n\n[tool.ruff.lint]\nselect = [\"E\", \"F\", \"I\", \"B\", \"UP\"]\n";
        if (tests == "pytest") t += "\n[tool.pytest.ini_options]\ntestpaths = [\"tests\"]\n" + std::string(src && !packaged ? "pythonpath = [\"src\"]\n" : "");
        if (types == "mypy") t += "\n[tool.mypy]\nstrict = true\n";
        if (types == "pyright" || types == "basedpyright") t += "\n[tool." + types + "]\ntypeCheckingMode = \"strict\"\n";
        p.files.push_back({"pyproject.toml", t});
        if (uv) p.files.push_back({".python-version", py + "\n"});
        if (!uv && !packaged) {
            if (!deps.empty()) p.files.push_back({"requirements.txt", joined(deps, "\n") + "\n"});
            std::vector<std::string> dev = tools;
            dev.insert(dev.end(), dev_deps.begin(), dev_deps.end());
            p.files.push_back({"requirements-dev.txt", std::string(deps.empty() ? "" : "-r requirements.txt\n") + joined(dev, "\n") + (dev.empty() ? "" : "\n")});
        }
        if (library) {
            p.files.push_back({dir + "/__init__.py", "\"\"\"" + name + ".\"\"\"\n\n\ndef add(a: int, b: int) -> int:\n    return a + b\n"});
            p.files.push_back({dir + "/py.typed", ""});
            p.open = dir + "/__init__.py";
        } else {
            p.files.push_back({dir + "/__init__.py", "\"\"\"" + name + ".\"\"\"\n"});
            p.files.push_back({dir + "/__main__.py", "def main() -> None:\n    print(\"Hello from " + name + "\")\n\n\nif __name__ == \"__main__\":\n    main()\n"});
            p.open = dir + "/__main__.py";
        }
        if (tests == "pytest") {
            p.files.push_back({"tests/test_" + pkg + ".py",
                               library ? "from " + pkg + " import add\n\n\ndef test_add() -> None:\n    assert add(2, 3) == 5\n"
                                       : "import pytest\n\nfrom " + pkg + ".__main__ import main\n\n\ndef test_main(capsys: pytest.CaptureFixture[str]) -> None:\n    main()\n    assert \"" +
                                             name + "\" in capsys.readouterr().out\n"});
        } else if (tests == "unittest") {
            p.files.push_back({"tests/__init__.py", ""});
            p.files.push_back({"tests/test_" + pkg + ".py",
                               "import unittest\n\n" +
                                   (library ? "from " + pkg + " import add\n\n\nclass TestAdd(unittest.TestCase):\n    def test_add(self) -> None:\n        self.assertEqual(add(2, 3), 5)\n"
                                            : "from " + pkg + ".__main__ import main\n\n\nclass TestMain(unittest.TestCase):\n    def test_main(self) -> None:\n        main()\n") +
                                   "\n\nif __name__ == \"__main__\":\n    unittest.main()\n"});
        }
    }
    if (v.on("git")) p.files.push_back({".gitignore", "__pycache__/\n*.egg-info/\n.venv/\ndist/\nbuild/\n.pytest_cache/\n.ruff_cache/\n.mypy_cache/\n"});
    const std::string test_cmd = tests == "pytest" ? run_py + (uv ? " pytest -q" : " -m pytest -q") : tests == "unittest" ? path_env + run_py + (uv ? " python" : "") + " -m unittest" : "";
    if (v.on("readme")) {
        std::string how;
        if (script) how = uv ? "uv run " + pkg + ".py" : ".venv/bin/python " + pkg + ".py";
        else how = (cli ? (uv ? "uv run " : ".venv/bin/") + name : path_env + run_py + (uv ? " python" : "") + " -m " + pkg) + (test_cmd.empty() ? "" : "\n" + test_cmd);
        p.files.push_back({"README.md", "# " + name + "\n\n```sh\n" + how + "\n```\n"});
    }

    // Once the files are written: the environment, and what goes in it.
    std::vector<std::string> then;
    const bool install = v.on("install");
    if (uv) {
        if (install && !script) {
            then.push_back("uv sync");
            if (!test_cmd.empty()) then.push_back(test_cmd);
        }
    } else {
        const std::string python = "python" + py;
        then.push_back("(command -v " + python + " >/dev/null && " + python + " -m venv .venv || python3 -m venv .venv)");
        if (install) {
            then.push_back(".venv/bin/python -m pip install -q -U pip");
            if (script) {
                if (!deps.empty()) then.push_back(".venv/bin/python -m pip install -r requirements.txt");
            } else if (packaged) {
                then.push_back(".venv/bin/python -m pip install -e ." + std::string(tools.empty() && dev_deps.empty() ? "" : " --group dev"));
            } else {
                then.push_back(".venv/bin/python -m pip install -r requirements-dev.txt");
            }
            if (!test_cmd.empty()) then.push_back(test_cmd);
        }
    }
    p.then = joined(then, " && ");
    return p;
}

// ---------------------------------------------------------------- the boards' and MATLAB's


// The boards a project can be made for, and those that have a peripheral
// (for the form's rows).
std::vector<std::string> board_names(bool (*has)(const FpgaBoard&) = nullptr) {
    std::vector<std::string> out;
    for (const FpgaBoard& b : fpga_boards())
        if (b.mhz && (!has || has(b))) out.push_back(b.name);
    return out;
}

// The microcontroller boards one of the kinds can build for: those with
// its name for them.
std::vector<std::string> mcu_names(std::string McuBoard::* named) {
    std::vector<std::string> out;
    for (const McuBoard& b : mcu_boards())
        if (!(b.*named).empty()) out.push_back(b.name);
    return out;
}

bool has_display(const FpgaBoard& b) { return !b.seg.empty() || !b.hex.empty(); }
bool has_vga(const FpgaBoard& b) { return !b.vga_r.empty() && b.mhz % 25 == 0; }  // (its pixels are at 25 MHz)

FpgaParts fpga_use(const FpgaBoard& b, const std::function<bool(const std::string&)>& on) {
    return {on("p_sw") && !b.sw.empty(), on("p_led") && !b.led.empty(), on("p_btn") && !b.btn.empty(), on("p_seg") && has_display(b),
            on("p_uart") && !b.uart_rx.ball.empty(), on("p_vga") && has_vga(b), on("p_pmod") && !b.pmod.empty()};
}

// The top module for what the project uses: the switches (and buttons) on
// the LEDs, the last blinking once a second; the seconds counted in hex on
// the 7-segment display; the UART's input echoed back out; colour bars on
// VGA (640x480 at 60 Hz, a pixel at 25 MHz); the seconds on the Pmod's pins.
// What the board has at 0 when it is lit or pressed is turned over here.
std::string fpga_top(const FpgaBoard& b, const FpgaParts& u, bool sv, const std::string& name) {
    const std::string in = sv ? "input  logic" : "input  wire", out = sv ? "output logic" : "output wire";
    auto range = [](size_t n) { return n > 1 ? "[" + std::to_string(n - 1) + ":0]" : std::string(); };
    auto pad = [](std::string s, size_t w) { return s + std::string(w > s.size() ? w - s.size() : 0, ' '); };
    struct Port {
        std::string decl, comment;
    };
    const bool own_clock = b.clk.ball.empty(), scanned = u.seg && !b.seg.empty();
    std::vector<Port> ports;
    if (!own_clock) ports.push_back({in + " " + pad("", 6) + " clk", std::to_string(b.mhz) + " MHz"});
    auto add = [&](const std::string& dir, size_t n, const std::string& port, const std::string& comment = {}) { ports.push_back({dir + " " + pad(range(n), 6) + " " + port, comment}); };
    if (u.sw) add(in, b.sw.size(), "sw", b.sw.low ? "0 when on" : "");
    if (u.btn) add(in, b.btn.size(), "btn", b.cross ? "centre, up, left, right, down" : b.btn.low ? "0 when pressed" : "");
    if (u.led) add(out, b.led.size(), "led", b.led.low ? "lit by a 0" : "");
    if (scanned) add(sv ? out : "output reg ", 7, "seg", "CA to CG, low lights one"), add(out, 1, "dp"), add(out, b.an.size(), "an", "a digit's, low turns it on");
    if (u.seg && !scanned) add(out, 7 * b.hex.size(), "hex", "segments A to G of each digit, right first, low lights one");
    if (u.uart) add(in, 1, "uart_rx"), add(out, 1, "uart_tx");
    if (u.vga) add(out, b.vga_r.size(), "vga_r"), add(out, b.vga_g.size(), "vga_g"), add(out, b.vga_b.size(), "vga_b"), add(out, 1, "vga_hs"), add(out, 1, "vga_vs");
    if (u.pmod) add(out, 8, "pmod", b.pmod_name + "'s pins 1-4, 7-10");
    const std::string last = b.led.size() > 1 ? "the leftmost" : "it";
    std::string what = !u.led ? "a second's beat"
                       : u.sw || u.btn ? std::string(u.sw ? "the switches" : "the buttons") + " on the LED" + (b.led.size() > 1 ? "s; the leftmost blinks once a second while its " + std::string(u.sw ? "switch" : "button") + " is on" : ", which blinks once a second")
                                       : (b.led.size() > 1 ? "the leftmost LED" : "the LED") + std::string(" blinks once a second");
    if (u.seg) what += "; the seconds in hex on the display";
    if (u.uart) what += "; the UART's input echoed";
    if (u.vga) what += "; colour bars on VGA";
    std::string s = "// " + name + ": " + what + ".\n`timescale 1ns / 1ps\nmodule top #(\n";
    s += sv ? "    parameter int unsigned HALF = " : "    parameter HALF = ";
    const long half = b.mhz * 500'000L;
    std::string h = std::to_string(half);
    if (sv)
        for (int at = static_cast<int>(h.size()) - 3; at > 0; at -= 3) h.insert(static_cast<size_t>(at), "_");
    s += h + "  // clock cycles to half a second at " + std::to_string(b.mhz) + " MHz\n) (\n";
    for (size_t i = 0; i < ports.size(); ++i) s += "    " + ports[i].decl + (i + 1 < ports.size() ? "," : "") + (ports[i].comment.empty() ? "" : "  // " + ports[i].comment) + "\n";
    s += ");\n";
    if (own_clock)
        s += "    // The clock: the FPGA's own oscillator, 48 MHz divided by " + std::to_string(48 / b.mhz) + " (sim/SB_HFOSC.v stands in for it in a simulation).\n    wire clk;\n    SB_HFOSC #(.CLKHF_DIV(\"0b" +
             std::string(b.mhz == 48 ? "00" : b.mhz == 24 ? "01" : b.mhz == 12 ? "10" : "11") + "\")) osc (.CLKHFPU(1'b1), .CLKHFEN(1'b1), .CLKHF(clk));\n\n";
    const std::string zero = sv ? "'0" : "0", reg_kw = sv ? "logic" : "reg", ff = sv ? "always_ff @(posedge clk)" : "always @(posedge clk)";
    s += "    " + reg_kw + " [31:0] count = " + zero + ";\n    " + reg_kw + "        beat = 1'b0;\n";
    const bool secs = u.seg || u.pmod;
    if (secs) s += "    " + reg_kw + (scanned ? " [15:0]" : u.seg ? " " + range(4 * std::max<size_t>(b.hex.size(), 2)) : " [7:0] ") + " seconds = " + zero + ";\n";
    s += "\n    " + ff + " begin\n        if (count == HALF - 1) begin\n            count <= " + zero + ";\n            beat  <= ~beat;\n";
    if (secs) s += "            if (beat) seconds <= seconds + 1;\n";
    s += "        end else begin\n            count <= count + 1;\n        end\n    end\n";
    // (An input that is 0 when it is on, turned over under a name of its own.)
    std::string sw = "sw", btn = "btn";
    if ((u.sw && b.sw.low) || (u.btn && b.btn.low)) s += "\n";
    if (u.sw && b.sw.low) s += "    wire " + pad(range(b.sw.size()), 5) + " on = ~sw;\n", sw = "on";
    if (u.btn && b.btn.low) s += "    wire " + pad(range(b.btn.size()), 5) + " pressed = ~btn;\n", btn = "pressed";
    if (u.led) {
        const size_t L = b.led.size();
        // (the inputs: the switches, the buttons laid over them; else the buttons)
        size_t W = 0;
        std::string src;
        if (u.sw && u.btn) {
            W = std::max(b.sw.size(), b.btn.size());
            const auto wide = [&](size_t n, const std::string& port) { return W > n ? "{" + std::to_string(W - n) + "'b0, " + port + "}" : port; };
            s += "\n    wire " + range(W) + " in = " + wide(b.sw.size(), sw) + " ^ " + wide(b.btn.size(), btn) + ";  // (a button held flips its switch's LED)\n";
            src = "in";
        } else if (u.sw || u.btn) {
            W = u.sw ? b.sw.size() : b.btn.size();
            src = u.sw ? sw : btn;
        }
        auto bits = [&](size_t hi) { return W == 1 ? src : hi == 0 ? src + "[0]" : src + "[" + std::to_string(hi) + ":0]"; };
        std::string rhs;
        if (L == 1) rhs = W > 1 ? "beat ^ (^" + src + ")" : W ? "beat ^ " + src : "beat";  // (an input on turns it over)
        else if (W > L) rhs = "{beat & (|" + src + "[" + std::to_string(W - 1) + ":" + std::to_string(L - 1) + "]), " + bits(L - 2) + "}";
        else if (W == L) rhs = "{beat & " + src + "[" + std::to_string(L - 1) + "], " + bits(L - 2) + "}";
        else if (W == 0) rhs = "{beat, " + std::to_string(L - 1) + "'b0}";
        else rhs = "{beat, " + (L - 1 > W ? std::to_string(L - 1 - W) + "'b0, " : std::string()) + bits(W - 1) + "}";
        s += "\n    assign led = " + (b.led.low ? (L == 1 && !W ? "~" + rhs : L == 1 ? "~(" + rhs + ")" : "~" + rhs) : rhs) + ";\n";
    }
    static const char* const kSegs[16] = {"1000000", "1111001", "0100100", "0110000", "0011001", "0010010", "0000010", "1111000",
                                          "0000000", "0010000", "0001000", "0000011", "1000110", "0100001", "0000110", "0001110"};
    if (scanned) {
        const size_t N = b.an.size();
        s += "\n    // The display: a digit at a time, each lit for 2^18 cycles, the seconds' four hex digits on the right.\n";
        s += "    " + reg_kw + " [19:0] scan = " + zero + ";\n    " + ff + " scan <= scan + 1;\n";
        s += "    wire [1:0] digit = scan[19:18];\n";
        s += "    wire [3:0] nibble = seconds[digit * 4 +: 4];\n";
        s += "    " + std::string(sv ? "always_comb begin" : "always @* begin") + "\n        case (nibble)\n";
        // (seg is a reg in Verilog-2001: written in an always block)
        for (int i = 0; i < 16; ++i) s += "            4'h" + std::string(1, "0123456789ABCDEF"[i]) + ": seg = 7'b" + kSegs[i] + ";\n";
        s += "            default: seg = 7'b1111111;\n        endcase\n    end\n";
        s += "    assign dp = 1'b1;\n";
        s += "    assign an = ~(" + std::to_string(N) + "'b1 << digit);\n";
    } else if (u.seg) {
        s += "\n    // The display: the seconds in hex, each digit with segments of its own.\n    function " + std::string(sv ? "automatic " : "") + "[6:0] segments(input [3:0] nibble);\n        case (nibble)\n";
        for (int i = 0; i < 16; ++i) s += "            4'h" + std::string(1, "0123456789ABCDEF"[i]) + ": segments = 7'b" + kSegs[i] + ";\n";
        s += "            default: segments = 7'b1111111;\n        endcase\n    endfunction\n    assign hex = {";
        for (size_t d = b.hex.size(); d-- > 0;) s += "segments(seconds[" + std::to_string(d * 4 + 3) + ":" + std::to_string(d * 4) + "])" + (d ? ", " : "};\n");
    }
    if (u.uart) s += "\n    assign uart_tx = uart_rx;  // (what comes in goes back out)\n";
    if (u.vga) {
        const int every = b.mhz / 25;
        static constexpr const char* kEvery[] = {"", "every cycle", "every other cycle", "every third cycle", "every fourth cycle", "every fifth cycle"};
        const int tick_bits = every > 4 ? 3 : every > 2 ? 2 : 1;
        s += "\n    // VGA, 640x480 at 60 Hz: a pixel " + std::string(every < 6 ? kEvery[every] : "every " + std::to_string(every) + " cycles") + " (25 MHz), 800 by 525 in all; the syncs low.\n";
        const std::string last_tick = std::to_string(tick_bits) + "'d" + std::to_string(every - 1);
        if (every > 1) s += "    " + reg_kw + " " + pad(range(static_cast<size_t>(tick_bits)), 5) + " tick = " + zero + ";\n";
        s += "    " + reg_kw + " [9:0] hx = " + zero + ", vy = " + zero + ";\n";
        s += "    " + ff + " begin\n";
        if (every > 1) s += "        tick <= " + (every == 1 << tick_bits ? std::string("tick + 1") : "tick == " + last_tick + " ? " + zero + " : tick + 1") + ";\n        if (tick == " + last_tick + ") begin\n";
        const std::string deep = every > 1 ? "    " : "";
        s += deep + "        if (hx == 10'd799) begin\n" + deep + "            hx <= " + zero + ";\n" + deep + "            vy <= vy == 10'd524 ? 10'd0 : vy + 1;\n" + deep + "        end else begin\n" + deep +
             "            hx <= hx + 1;\n" + deep + "        end\n";
        s += std::string(every > 1 ? "        end\n" : "") + "    end\n";
        s += "    wire shown = hx < 10'd640 && vy < 10'd480;\n";
        s += "    assign vga_hs = !(hx >= 10'd656 && hx < 10'd752);\n    assign vga_vs = !(vy >= 10'd490 && vy < 10'd492);\n";
        const auto colour = [&](const char* port, size_t n, int bit) {
            char on[32], off[32];
            std::snprintf(on, sizeof on, "%zu'h%X", n, (1u << n) - 1), std::snprintf(off, sizeof off, "%zu'h0", n);
            return "    assign " + std::string(port) + " = shown && hx[" + std::to_string(bit) + "] ? " + on + " : " + off + ";";
        };
        s += colour("vga_r", b.vga_r.size(), 8) + "  // (bars 64 pixels wide: the colours in turn)\n";
        s += colour("vga_g", b.vga_g.size(), 7) + "\n" + colour("vga_b", b.vga_b.size(), 6) + "\n";
    }
    if (u.pmod) s += "\n    assign pmod = seconds[7:0];\n";
    s += "endmodule\n";
    return s;
}

// What stands in for an iCE40's own oscillator in a simulation, and for
// Verilator's lint.
constexpr const char* kHfosc = R"(// The iCE40 UltraPlus's oscillator, as a simulation has it (nextpnr has the real one).
`timescale 1ns / 1ps
/* verilator lint_off UNUSED */
/* verilator lint_off DECLFILENAME */
module SB_HFOSC #(
    parameter CLKHF_DIV = "0b00"
) (
    input  wire CLKHFPU,
    input  wire CLKHFEN,
    output reg  CLKHF
);
    initial CLKHF = 1'b0;
`ifndef LINT
    always #5 CLKHF = ~CLKHF;
`endif
endmodule
)";

// Its testbench: a short HALF; the inputs set, the LEDs and the UART's echo
// checked, and the beat turning over after HALF cycles.
std::string fpga_tb(const FpgaBoard& b, const FpgaParts& u) {
    auto range = [](size_t n) { return n > 1 ? "[" + std::to_string(n - 1) + ":0] " : std::string(); };
    const bool own_clock = b.clk.ball.empty();
    std::string s = "// The top's test: ";
    s += u.led ? std::string(u.sw || u.btn ? "the inputs reach the LEDs, and " : "") + "the beat turns over\n// every HALF cycles (a short half here, to be quick)" : "it runs (a short half here, to be quick)";
    s += u.uart ? "; the UART's input comes back.\n" : ".\n";
    s += "`timescale 1ns / 1ps\nmodule top_tb;\n" + std::string(own_clock ? "" : "    logic        clk = 1'b0;\n");
    std::string conns = own_clock ? "" : ".clk(clk)";
    auto sig = [&](size_t n, const std::string& port, const std::string& init = {}) {
        s += "    logic " + range(n) + port + (init.empty() ? "" : " = " + init) + ";\n";
        conns += (conns.empty() ? "." : ", .") + port + "(" + port + ")";
    };
    // (the inputs' pattern: the top bit on, for the beat's LED; the rest the Basys 3's 9234's)
    auto pattern = [](size_t n) { return std::to_string(n) + "'h" + [&] {
                                             char x[16];
                                             std::snprintf(x, sizeof x, "%x", static_cast<unsigned>((0x9234u & ((1u << n) - 1)) | (1u << (n - 1))));
                                             return std::string(x);
                                         }(); };
    const auto off = [](const FpgaBus& pins) { return pins.low ? "~" + std::to_string(pins.size()) + "'h0" : std::to_string(pins.size()) + "'h0"; };
    if (u.sw) sig(b.sw.size(), "sw", off(b.sw));
    if (u.btn) sig(b.btn.size(), "btn", off(b.btn));
    if (u.led) sig(b.led.size(), "led");
    if (u.seg && !b.seg.empty()) sig(7, "seg"), sig(1, "dp"), sig(b.an.size(), "an");
    else if (u.seg) sig(7 * b.hex.size(), "hex");
    if (u.uart) sig(1, "uart_rx", "1'b1"), sig(1, "uart_tx");
    if (u.vga) sig(b.vga_r.size(), "vga_r"), sig(b.vga_g.size(), "vga_g"), sig(b.vga_b.size(), "vga_b"), sig(1, "vga_hs"), sig(1, "vga_vs");
    if (u.pmod) sig(8, "pmod");
    s += "\n    top #(.HALF(4)) dut (" + conns + ");\n\n    " + std::string(own_clock ? "wire clk = dut.clk;  // (the FPGA's own oscillator, sim/SB_HFOSC.v)" : "always #5 clk = ~clk;") + "\n";
    const size_t L = u.led ? b.led.size() : 0;
    // (Both on the LEDs: the more of the two, so that the leftmost LED has its input.)
    const bool switches = u.sw && (!u.btn || b.sw.size() >= b.btn.size());
    const std::string src = switches ? "sw" : u.btn ? "btn" : "";
    const FpgaBus& from = switches ? b.sw : b.btn;
    const size_t W = src.empty() ? 0 : from.size();
    const std::string led = L && b.led.low ? "lit" : "led", given = W && from.low ? "given" : src;
    if (led == "lit") s += "    wire " + range(L) + "lit = ~led;  // (an LED is lit by a 0)\n";
    if (W && from.low) s += "    wire " + range(W) + "given = ~" + src + ";  // (an input is 0 when it is on)\n";
    s += "\n    initial begin\n";
    // (Its waves, build/top_tb.vcd, opened in blit as the run ends; xsim's
    // logged by blit's own script, its run in build/.)
    s += "`ifndef XILINX_SIMULATOR\n        $dumpfile(\"build/top_tb.vcd\");\n        $dumpvars(0, top_tb);\n`endif\n";
    if (W) s += "        " + src + " = " + (from.low ? "~" : "") + pattern(W) + ";" + (W >= L && L > 1 ? "  // (the leftmost on: its LED the beat)" : "") + "\n";
    if (u.uart) s += "        uart_rx = 1'b0;\n";
    s += "        @(posedge clk);\n        #1;\n";
    const auto part = [](const std::string& v, size_t width, size_t n) { return width == 1 ? v : v + "[" + std::to_string(n - 1) + ":0]"; };
    if (L > 1) {
        const size_t n = std::min(W, L - 1);
        const std::string lo = led + "[" + std::to_string(L - 2) + ":0]";
        if (n) s += "        if (" + part(led, L, n) + " !== " + part(given, W, n) + ") $fatal(1, \"led %h, not the inputs %h\", " + led + ", " + given + ");\n";
        if (n < L - 1) s += "        if (" + lo + " >> " + std::to_string(n) + " !== 0) $fatal(1, \"led %h: those with no input on\", " + led + ");\n";
    }
    // (One LED alone: the beat, turned over by the inputs.)
    const std::string beat = L > 1 ? led + "[" + std::to_string(L - 1) + "]" : led;
    const std::string start = L == 1 && W ? "^" + given : "1'b0", after = L == 1 && W ? "~^" + given : "1'b1";
    if (L) s += "        if (" + beat + " !== " + start + ") $fatal(1, \"the beat started on\");\n";
    if (u.uart) s += "        if (uart_tx !== 1'b0) $fatal(1, \"the UART's input did not come back\");\n";
    if (L) {
        s += "        repeat (4) @(posedge clk);\n        #1;\n";
        s += "        if (" + beat + " !== " + after + ") $fatal(1, \"the beat did not turn over after HALF cycles\");\n";
    }
    s += "        $display(\"PASS\");\n        $finish;\n    end\nendmodule\n";
    return s;
}

// Vivado for a Makefile: the PATH's, else the newest where AMD's installer
// puts it (FOLDER/VERSION/Vivado/bin from 2025.1, FOLDER/Vivado/VERSION/bin
// before), which a non-login shell over ssh does not have on its PATH; its
// folder put on the PATH too, for xvlog, xelab and xsim.
std::string make_vivado() {
    return "# Vivado: the PATH's, else the newest where AMD installs it (a shell over ssh has no settings64.sh sourced).\n"
           "ifeq ($(origin VIVADO),undefined)\nVIVADO := $(or $(shell command -v vivado 2>/dev/null || { " + amd_newest_make({"Vivado"}, "bin/vivado") + "; }),vivado)\nendif\n"
           "ifneq ($(filter /%,$(VIVADO)),)\nexport PATH := $(dir $(VIVADO)):$(PATH)\nendif\n";
}

// A testbench run by one of the simulators ("Icarus Verilog", "Verilator",
// "Vivado xsim"), for every kind of project that has one.
struct Simulated {
    std::string simulator;
    bool sv = true;       // SystemVerilog (else Verilog 2005)
    bool waves = true;    // the testbench writes build/TOP.vcd
    std::string top;      // its module
    std::string sources;  // the sources and it, as the Makefile says them
    std::vector<std::string> files;  // and as they are
};

// The Makefile's `test`: shown as it comes and kept in the log; it fails
// where the simulator does, or where the testbench said so.
std::string simulate_make(const Simulated& s) {
    const auto logged = [&](const std::string& run, const std::string& dir) {
        return "{ " + run + "; echo $$? > " + dir + "sim.status; } | tee " + dir + "sim.log; test \"$$(cat " + dir + "sim.status)\" = 0 && ! grep -q '^\\(" + (s.simulator == "Vivado xsim" ? "Error:\\|" : "") + "ERROR\\|FAIL\\|FATAL\\|Fatal\\)' " + dir + "sim.log\n\n";
    };
    const std::string m = "test:\n\tmkdir -p build\n\t";
    if (s.simulator == "Icarus Verilog")
        return m + "iverilog " + (s.sv ? "-g2012" : "-g2005") + " -Wall -s " + s.top + " -o build/" + s.top + " " + s.sources + "\n\t" + logged("vvp -n build/" + s.top, "build/");
    if (s.simulator == "Vivado xsim")  // (in build/, so xsim's own files are there: the sources from it)
        return m + "cd build && xvlog --nolog" + (s.sv ? " --sv" : "") + " $(addprefix ../," + s.sources + ") && xelab --nolog -debug typical " + s.top + " -s " + s.top + "\n\tcd build && " +
               logged("xsim --nolog " + s.top + " -R", "");
    return m + "verilator --binary -j 0 -Wno-fatal" + (s.waves ? " --trace" : "") + " --top-module " + s.top + " --Mdir build/obj -o " + s.top + " " + s.sources + "\n\t" + logged("build/obj/" + s.top, "build/");
}

// What blit runs it by: the Build tab's Simulate (a simulation, so its waves
// open as it ends), and the simulation configuration, which "Run this
// testbench" and the regression run, the testbench named, whichever file is
// in front.
void simulate_files(ProjectPlan& p, const Simulated& s) {
    p.files.push_back({".blit/tasks.json", "{ \"tasks\": [\n  { \"label\": \"Simulate\", \"command\": \"make test\", \"kind\": \"simulation\" }\n] }\n"});
    const std::string tool = s.simulator == "Icarus Verilog" ? "icarus" : s.simulator == "Vivado xsim" ? "xsim" : "verilator";
    p.files.push_back({".blit/sim.json", "{\n  \"active\": \"" + tool + "\",\n  \"configs\": [\n    { \"name\": \"" + tool + "\", \"simulator\": \"" + tool + "\", \"top\": \"" + s.top +
                                             "\",\n      \"files\": [\"" + joined(s.files, "\", \"") + "\"]" +
                                             (tool == "verilator" ? ",\n      \"options\": [\"--timing\", \"-Wno-fatal\"]" : "") + " }\n  ]\n}\n"});
}
constexpr const char* kSimIgnored = ".blit/sim/\n*.vcd\n*.fst\n";
std::string simulate_waves_said(const Simulated& s) {
    return s.waves ? "\nThe testbench writes `build/" + s.top + ".vcd`; blit's Simulate task (`.blit/tasks.json`) opens it in a wave tab when it ends.\n" : std::string();
}

// A design with no board: RTL, its testbench, and a simulator (no Vivado).
ProjectPlan verilog_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], sim = v["sim"];
    const bool sv = v["hdl"] != "Verilog", waves = v.on("waves");
    const bool cocotb = v.on("cocotb") && sim != "Vivado xsim";  // (cocotb does not run in xsim)
    const std::string ext = sv ? ".sv" : ".v";
    // (To build/counter_tb.vcd: xsim runs in build/, simulate_make.)
    const std::string dump = !waves ? std::string() : "        $dumpfile(\"" + std::string(sim == "Vivado xsim" ? "" : "build/") + "counter_tb.vcd\");\n        $dumpvars(0, counter_tb);\n";
    if (sv) {
        p.files.push_back({"rtl/counter.sv", filled(R"(// @NAME@: a counter that counts while enabled and wraps at LIMIT - 1.
`timescale 1ns / 1ps
module counter #(
    parameter int unsigned WIDTH = 8,
    parameter int unsigned LIMIT = 10
) (
    input  logic             clk,
    input  logic             rst,  // synchronous, active high
    input  logic             en,
    output logic [WIDTH-1:0] count,
    output logic             wrap  // high for the cycle count goes back to 0
);
    always_ff @(posedge clk) begin
        if (rst) count <= '0;
        else if (en) count <= (count == WIDTH'(LIMIT - 1)) ? '0 : count + 1'b1;
    end

    assign wrap = en && count == WIDTH'(LIMIT - 1);
endmodule
)",
                                                   {{"NAME", name}})});
        p.files.push_back({"tb/counter_tb.sv", filled(R"(// The counter's test: it counts while enabled, holds while not, wraps at
// LIMIT - 1 with wrap high for that cycle, and resets.
`timescale 1ns / 1ps
module counter_tb;
    logic       clk = 1'b0, rst = 1'b1, en = 1'b0;
    logic [3:0] count;
    logic       wrap;
    int         errors = 0;

    counter #(.WIDTH(4), .LIMIT(5)) dut (.clk(clk), .rst(rst), .en(en), .count(count), .wrap(wrap));

    always #5 clk = ~clk;

    task automatic expect_count(input logic [3:0] want, input string what);
        if (count !== want) begin
            $error("%s: count %0d, not %0d", what, count, want);
            errors++;
        end
    endtask

    initial begin
@WAVES@        @(posedge clk); #1 rst = 1'b0;
        expect_count(0, "after reset");
        en = 1'b1;
        repeat (3) @(posedge clk);
        #1 expect_count(3, "three cycles enabled");
        en = 1'b0;
        repeat (2) @(posedge clk);
        #1 expect_count(3, "held while not enabled");
        en = 1'b1;
        @(posedge clk); #1;
        if (!wrap) begin $error("wrap low at LIMIT - 1"); errors++; end
        @(posedge clk); #1 expect_count(0, "wrapped");
        if (errors == 0) $display("PASS");
        else $fatal(1, "%0d failed", errors);
        $finish;
    end
endmodule
)",
                                                      {{"WAVES", dump}})});
    } else {
        p.files.push_back({"rtl/counter.v", filled(R"(// @NAME@: a counter that counts while enabled and wraps at LIMIT - 1.
`timescale 1ns / 1ps
module counter #(
    parameter WIDTH = 8,
    parameter LIMIT = 10
) (
    input  wire             clk,
    input  wire             rst,  // synchronous, active high
    input  wire             en,
    output reg  [WIDTH-1:0] count,
    output wire             wrap  // high for the cycle count goes back to 0
);
    always @(posedge clk) begin
        if (rst) count <= 0;
        else if (en) count <= (count == LIMIT - 1) ? 0 : count + 1'b1;
    end

    assign wrap = en && count == LIMIT - 1;
endmodule
)",
                                                  {{"NAME", name}})});
        p.files.push_back({"tb/counter_tb.v", filled(R"(// The counter's test: it counts while enabled, holds while not, wraps at
// LIMIT - 1 with wrap high for that cycle, and resets.
`timescale 1ns / 1ps
module counter_tb;
    reg        clk = 1'b0, rst = 1'b1, en = 1'b0;
    wire [3:0] count;
    wire       wrap;
    integer    errors = 0;

    counter #(.WIDTH(4), .LIMIT(5)) dut (.clk(clk), .rst(rst), .en(en), .count(count), .wrap(wrap));

    always #5 clk = ~clk;

    task expect_count(input [3:0] want);
        if (count !== want) begin
            $display("ERROR at %0t: count %0d, not %0d", $time, count, want);
            errors = errors + 1;
        end
    endtask

    initial begin
@WAVES@        @(posedge clk); #1 rst = 1'b0;
        expect_count(0);
        en = 1'b1;
        repeat (3) @(posedge clk);
        #1 expect_count(3);
        en = 1'b0;
        repeat (2) @(posedge clk);
        #1 expect_count(3);
        en = 1'b1;
        @(posedge clk); #1;
        if (!wrap) begin $display("ERROR: wrap low at LIMIT - 1"); errors = errors + 1; end
        @(posedge clk); #1 expect_count(0);
        if (errors == 0) $display("PASS");
        else $display("FAIL: %0d", errors);
        $finish;
    end
endmodule
)",
                                                     {{"WAVES", dump}})});
    }
    p.open = "rtl/counter" + ext;
    std::string m = "# make (or make test): the testbench; make lint: Verilator's lint; make clean.\n" + (sim == "Vivado xsim" ? make_vivado() : std::string()) + "RTL := $(wildcard rtl/*" + ext +
                    ")\nTB := tb/counter_tb" + ext + "\n\n";
    const Simulated bench{sim, sv, waves, "counter_tb", "$(RTL) $(TB)", {"rtl/counter" + ext, "tb/counter_tb" + ext}};
    m += simulate_make(bench);
    if (v.on("lint")) m += "lint:\n\tverilator --lint-only -Wall --top-module counter $(RTL)\n\n";
    m += "clean:\n\trm -rf build\n\n.PHONY: test" + std::string(v.on("lint") ? " lint" : "") + " clean\n";
    p.files.push_back({"Makefile", m});
    simulate_files(p, bench);
    // A cocotb test of the counter, in Python: pytest builds the design with
    // the simulator (cocotb's runner) and runs the coroutines in it.
    if (cocotb) {
        const std::string csim = sim == "Verilator" ? "verilator" : "icarus";
        p.files.push_back({"tests/test_counter.py", filled(R"(# The counter's test in Python (cocotb 2): `pytest tests` builds the design
# with the simulator (SIM=icarus or verilator) and runs the tests below in it.
import os
from pathlib import Path

import cocotb
from cocotb.clock import Clock
from cocotb.triggers import RisingEdge, Timer

LIMIT = 5


@cocotb.test()
async def counts_and_wraps(dut):
    cocotb.start_soon(Clock(dut.clk, 10, unit="ns").start())
    dut.rst.value = 1
    dut.en.value = 0
    await RisingEdge(dut.clk)
    await Timer(1, unit="ns")
    dut.rst.value = 0
    dut.en.value = 1
    for want in [1, 2, 3, 4, 0]:
        await RisingEdge(dut.clk)
        await Timer(1, unit="ns")
        assert int(dut.count.value) == want, f"count {int(dut.count.value)}, not {want}"


def test_counter():
    from cocotb_tools.runner import get_runner

    root = Path(__file__).resolve().parent.parent
    runner = get_runner(os.getenv("SIM", "@SIM@"))
    runner.build(
        sources=[root / "rtl" / "counter@EXT@"],
        hdl_toplevel="counter",
        parameters={"WIDTH": 4, "LIMIT": LIMIT},
        build_dir=root / "build" / "cocotb",
        timescale=("1ns", "1ps"),
        always=True,
    )
    runner.test(hdl_toplevel="counter", test_module="test_counter", test_dir=Path(__file__).parent, waves=@WAVES@)
)",
                                                          {{"SIM", csim}, {"EXT", ext}, {"WAVES", waves ? "True" : "False"}})});
        p.files.push_back({"requirements.txt", "cocotb>=2.0\npytest\n"});
    }
    if (v.on("git")) p.files.push_back({".gitignore", "build/\n" + std::string(kSimIgnored) + (cocotb ? "__pycache__/\nresults.xml\nsim_build/\n" : "")});
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\nRTL in `rtl/`, its testbench in `tb/`, simulated with " + sim + ".\n\n```sh\nmake        # the testbench\n" +
                                             (v.on("lint") ? "make lint   # Verilator's lint\n" : "") + "```\n" +
                                             simulate_waves_said(bench) +
                                             (cocotb ? "\n`tests/test_counter.py` is a cocotb test of the counter: `pip install -r requirements.txt`, then `pytest tests` (SIM=verilator for Verilator).\n" : "")});
    return p;
}

ProjectPlan fpga_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"];
    const bool sv = v["hdl"] != "Verilog";
    const std::string ext = sv ? ".sv" : ".v", sim = v["sim"];
    const FpgaBoard* named = fpga_board_named(v["board"]);
    const FpgaBoard& b = named && named->mhz ? *named : *std::ranges::find_if(fpga_boards(), [](const FpgaBoard& x) { return x.mhz > 0; });
    const FpgaParts u = fpga_use(b, [&](const std::string& k) { return v[k] != "false"; });
    const bool vivado = b.family == FpgaFamily::kXilinx7 && (!fpga_open_too(b) || v["flow"] != kOpenFlow);
    const FpgaFlow flow = fpga_flow(b, u, !vivado, ext);
    const bool own_clock = b.clk.ball.empty();
    const std::string xdc = flow.constraints;
    p.files.push_back({"src/top" + ext, fpga_top(b, u, sv, name)});
    p.open = "src/top" + ext;
    for (const auto& [path, text] : flow.files) p.files.push_back({path, text});
    if (own_clock) p.files.push_back({"sim/SB_HFOSC.v", kHfosc});
    if (vivado) p.files.push_back({"build.tcl", filled(R"(# @NAME@: from the sources to a bitstream, in Vivado's non-project mode (make bit).
set part @PART@
# (IP and block designs are made for the project's part, not synth_design's.)
set_part $part
file mkdir build
@READ@ [glob src/*@EXT@]
# (IP made in Vivado's catalog, kept as sources: ip/NAME/NAME.xci)
foreach xci [glob -nocomplain ip/*.xci ip/*/*.xci] { read_ip $xci }
read_xdc @XDC@
synth_design -top top -part $part
write_checkpoint -force build/post_synth.dcp
opt_design
place_design
route_design
# (the routed design kept: open_checkpoint build/post_route.dcp in the Tcl console, for timing closure)
write_checkpoint -force build/post_route.dcp
report_timing_summary -max_paths 20 -report_unconstrained -file build/timing.rpt
report_utilization -file build/utilization.rpt
# (each module's: "Show utilization by module")
report_utilization -hierarchical -file build/hierarchy.rpt
report_power -file build/power.rpt
report_methodology -file build/methodology.rpt
report_cdc -file build/cdc.rpt
write_bitstream -force build/top.bit
)",
                                           {{"NAME", name}, {"PART", b.part}, {"READ", sv ? "read_verilog -sv" : "read_verilog"}, {"EXT", ext}, {"XDC", xdc}})});
    if (sim != "None") p.files.push_back({"tb/top_tb.sv", fpga_tb(b, u)});
    // (The design's file list: what the Pins, Timing and schematic views
    // read the design from, its top named.)
    p.files.push_back({"files.f", "// The design's sources, for blit's views (Pins, Timing, the schematic); build.tcl reads src/ itself.\n--top top\nsrc/top" + ext + "\n"});
    std::string m = "# make bit: the bitstream (" + flow.title + "); make test: the testbench; make lint: Verilator's lint.\n" + (vivado || sim == "Vivado xsim" ? make_vivado() : std::string()) + "SRC := $(wildcard src/*" + ext + ")\n\n";
    if (vivado) m += "bit: build/top.bit\n\nbuild/top.bit: build.tcl " + xdc + " $(SRC)\n\tmkdir -p build\n\t$(VIVADO) -mode batch -nojournal -log build/vivado.log -source build.tcl\n\n";
    else m += flow.makes;
    // (xsim's waves are logged by blit's own script, not by the testbench: fpga_tb.)
    const Simulated bench{sim, true, sim != "Vivado xsim", "top_tb", "$(SRC) " + std::string(own_clock ? "sim/SB_HFOSC.v " : "") + "tb/top_tb.sv",
                          own_clock ? std::vector<std::string>{"src/top" + ext, "sim/SB_HFOSC.v", "tb/top_tb.sv"} : std::vector<std::string>{"src/top" + ext, "tb/top_tb.sv"}};
    const bool testing = sim != "None";
    if (testing) m += simulate_make(bench);
    if (v.on("lint"))
        m += "# (PROCASSINIT off: a register's value on its declaration is the FPGA's at power-up, as Vivado takes it. Verilator\n"
             "# before 5.036 has no such warning, and stops at its name.)\n"
             "NOINIT := $(shell verilator -Wno-PROCASSINIT --version >/dev/null 2>&1 && echo -Wno-PROCASSINIT)\n"
             "lint:\n\tverilator --lint-only -Wall $(NOINIT) " + std::string(own_clock ? "-DLINT " : "") + "--top-module top $(SRC)" + (own_clock ? " sim/SB_HFOSC.v" : "") + "\n\n";
    m += "clean:\n\trm -rf build" + std::string(vivado ? " .Xil" : b.family == FpgaFamily::kIntel ? " db incremental_db" : "") + "\n\n.PHONY: bit" + std::string(testing ? " test" : "") + (v.on("lint") ? " lint" : "") + " clean\n";
    p.files.push_back({"Makefile", m});
    if (testing) simulate_files(p, bench);
    // Run (and Flash the board) builds with make, then loads the bitstream
    // with the board's own tool: into the FPGA until its power goes, or
    // where the board loads only its flash, there.
    p.files.push_back({".blit/run.json", filled(R"({ "configurations": [
  { "name": "@NAME@", "program": "@BIT@",
    "board": {
      "chip": "@PART@",
      "bitstream": "@BIT@",
      "flash": @LOAD@ } }
] }
)",
                                                {{"NAME", name}, {"PART", b.part}, {"LOAD", b.load}, {"BIT", flow.bitstream}})});
    if (v.on("git"))
        p.files.push_back({".gitignore", "build/\n" + std::string(vivado || sim == "Vivado xsim" ? ".Xil/\n*.jou\n*.log\n*.str\n*.backup.jou\n*.backup.log\nusage_statistics_webtalk.*\nwebtalk*\nclockInfo.txt\n.cache/\n*.cache/\n*.hw/\n*.runs/\n*.sim/\n*.ip_user_files/\n" : "") +
                                             (b.family == FpgaFamily::kIntel ? "db/\nincremental_db/\n*.qws\n" : "") + std::string(testing ? kSimIgnored : "")});
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\nFor the " + b.name + " (" + b.part + ").\n\n```sh\nmake bit    # " + flow.bitstream + ", with " + flow.title + "\n" +
                                             std::string(testing ? "make test   # the testbench\n" : "") + (v.on("lint") ? "make lint   # Verilator's lint\n" : "") +
                                             fpga_load_command(b, flow.bitstream) + "\n```\n" + (b.note.empty() ? std::string() : "\n" + b.note + "\n") + (testing ? simulate_waves_said(bench) : std::string())});
    return p;
}

// Vitis HLS: a C++ function synthesized to RTL (the unified flow,
// v++ --mode hls with an hls_config.cfg), its C testbench, a Makefile for
// each step, and a .clangd that finds Vitis's own headers (ap_int.h) where
// AMD installs them, so that clangd does not mark every HLS type an error.
ProjectPlan hls_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], top = project_ident(v["top"].empty() ? std::string("fir") : v["top"]);
    std::string part = v["part"];
    if (const FpgaBoard* b = fpga_board_named(part)) part = b->part;  // (a board's name: its part)
    p.files.push_back({"src/" + top + ".h", filled(R"(#pragma once
// @TOP@: a 16-tap FIR filter, one sample in and one out each call.
constexpr int kTaps = 16;
using sample_t = int;
using coef_t = int;
using acc_t = long long;

void @TOP@(sample_t x, sample_t* y);
)",
                                                   {{"TOP", top}})});
    p.files.push_back({"src/" + top + ".cpp", filled(R"(#include "@TOP@.h"

// The coefficients, and the delay line shifted one place a sample: fully
// partitioned, so that each tap is a register and the loop is one cycle.
static const coef_t kCoef[kTaps] = {1, 2, 3, 4, 5, 6, 7, 8, 8, 7, 6, 5, 4, 3, 2, 1};

void @TOP@(sample_t x, sample_t* y) {
#pragma HLS INTERFACE mode=ap_none port=x
#pragma HLS INTERFACE mode=ap_vld port=y
#pragma HLS PIPELINE II=1
    static sample_t shift[kTaps];
#pragma HLS ARRAY_PARTITION variable=shift type=complete
    acc_t acc = 0;
taps:
    for (int i = kTaps - 1; i >= 0; --i) {
#pragma HLS UNROLL
        shift[i] = i == 0 ? x : shift[i - 1];
        acc += static_cast<acc_t>(shift[i]) * kCoef[i];
    }
    *y = static_cast<sample_t>(acc);
}
)",
                                                     {{"TOP", top}})});
    p.open = "src/" + top + ".cpp";
    p.files.push_back({"tb/" + top + "_tb.cpp", filled(R"(// @TOP@'s C testbench: an impulse in, the coefficients out (C simulation
// and C/RTL co-simulation both run it; 0 is a pass).
#include <cstdio>

#include "../src/@TOP@.h"

int main() {
    int errors = 0;
    const int want[kTaps] = {1, 2, 3, 4, 5, 6, 7, 8, 8, 7, 6, 5, 4, 3, 2, 1};
    for (int n = 0; n < kTaps + 4; ++n) {
        sample_t y = 0;
        @TOP@(n == 0 ? 1 : 0, &y);
        const int expect = n < kTaps ? want[n] : 0;
        if (y != expect) {
            std::printf("ERROR: sample %d: %d, not %d\n", n, y, expect);
            ++errors;
        }
    }
    std::printf(errors ? "FAIL: %d\n" : "PASS\n", errors);
    return errors ? 1 : 0;
}
)",
                                                       {{"TOP", top}})});
    p.files.push_back({"hls_config.cfg", filled(R"(# Vitis HLS's unified flow: v++ -c --mode hls --config hls_config.cfg (make synth).
part=@PART@

[hls]
package.output.format=ip_catalog
syn.top=@TOP@
syn.file=src/@TOP@.cpp
tb.file=tb/@TOP@_tb.cpp
clock=@CLOCK@
)",
                                                {{"PART", part}, {"TOP", top}, {"CLOCK", v["clock"].empty() ? std::string("10ns") : v["clock"]}})});
    p.files.push_back({"Makefile", filled(R"(# make (or make csim): C simulation; make synth: synthesis to RTL; make cosim: C/RTL co-simulation.
# (Vitis's tools where AMD installs them, when the PATH has none: a shell over ssh has no settings64.sh sourced.)
VITIS_BIN := $(patsubst %/vitis-run,%,$(shell @VITIS@))
ifeq ($(shell command -v vitis-run 2>/dev/null),)
ifneq ($(VITIS_BIN),)
export PATH := $(VITIS_BIN):$(PATH)
endif
endif
CFG := --config hls_config.cfg --work_dir hls

csim:
	vitis-run --mode hls --csim $(CFG)

synth:
	v++ -c --mode hls $(CFG)

cosim: synth
	vitis-run --mode hls --cosim $(CFG)

clean:
	rm -rf hls *.log logs .Xil

.PHONY: csim synth cosim clean
)", {{"VITIS", amd_newest_make({"Vitis", "Vitis_HLS"}, "bin/vitis-run")}})});
    // (Run once it is made, where it is made: Vitis's include folder for clangd.)
    p.then = hls_clangd();
    if (v.on("git")) p.files.push_back({".gitignore", "hls/\nlogs/\n*.log\n.Xil/\n"});
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\n`" + top + "` in `src/`, synthesized by Vitis HLS for " + part + ", tested by `tb/" + top +
                                             "_tb.cpp`.\n\n```sh\nmake          # C simulation\nmake synth    # synthesis (hls/" + top +
                                             "/syn/report)\nmake cosim    # C/RTL co-simulation\n```\n\nblit's HLS commands (C sim, synthesis, co-simulation, Show the HLS report) run the same steps.\n"});
    return p;
}

// CMake's file for a Cortex-M's cross compiler: `head` says what for (its
// first line, a comment), `cpu` the compiler's words for the core. `gc`:
// the linker drops what nothing uses. `assembler`: the project has .S files.
std::string arm_toolchain(const std::string& head, const std::string& cpu, bool gc, bool assembler) {
    return filled(R"(@HEAD@
# under $ARM_TOOLCHAIN, or where Arm's installers put it.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

file(GLOB _arm_bins @BINS@)
find_program(ARM_GCC arm-none-eabi-gcc HINTS $ENV{ARM_TOOLCHAIN}/bin ${_arm_bins} REQUIRED)
get_filename_component(_arm_bin ${ARM_GCC} DIRECTORY)
set(CMAKE_C_COMPILER ${_arm_bin}/arm-none-eabi-gcc)
@ASM@set(CMAKE_OBJCOPY ${_arm_bin}/arm-none-eabi-objcopy CACHE FILEPATH "")
set(CMAKE_SIZE ${_arm_bin}/arm-none-eabi-size CACHE FILEPATH "")

set(_cpu "@CPU@")
@FLAGS@set(CMAKE_EXE_LINKER_FLAGS_INIT "${_cpu} -specs=nano.specs -specs=nosys.specs")
)",
                  {{"HEAD", head},
                   {"BINS", arm_gcc_cmake()},
                   {"ASM", assembler ? "set(CMAKE_ASM_COMPILER ${_arm_bin}/arm-none-eabi-gcc)\n" : ""},
                   {"CPU", cpu},
                   {"FLAGS", std::string(gc ? "set(CMAKE_C_FLAGS_INIT \"${_cpu} -ffunction-sections -fdata-sections\")\n"
                                            : "# (No -ffunction-sections and --gc-sections: the code starts at address 0\n"
                                              "# here, and the debug information of a function the linker dropped says 0\n"
                                              "# too, which gdb would name the faulting code by.)\n"
                                              "set(CMAKE_C_FLAGS_INIT \"${_cpu}\")\n") +
                                 (assembler ? "set(CMAKE_ASM_FLAGS_INIT \"${_cpu}\")\n" : "")}});
}

// A Cortex-M's startup.c: the reset, the handlers and the 16 vectors every
// core has. `head`: its first comment. `first` and `last`: what the reset
// does before .data is copied, and after .bss is zeroed. `kernel`: SVC, PendSV
// and SysTick are an RTOS's own, not weak ones.
std::string cortex_startup(const std::string& head, const std::string& first, const std::string& last, bool kernel) {
    std::string own, weak;
    for (const std::string h : {"NMI", "HardFault", "MemManage", "BusFault", "UsageFault", "SVC", "DebugMon", "PendSV", "SysTick"}) {
        if (kernel && (h == "SVC" || h == "PendSV" || h == "SysTick")) own += "void " + h + "_Handler(void);\n";
        else weak += "void " + h + "_Handler(void) __attribute__((weak, alias(\"Default_Handler\")));\n";
    }
    return filled(R"(@HEAD@#include <stdint.h>

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);
@OWN@
void Reset_Handler(void) {
@FIRST@    for (uint32_t *from = &_sidata, *to = &_sdata; to < &_edata;) *to++ = *from++;
    for (uint32_t* to = &_sbss; to < &_ebss;) *to++ = 0;
@LAST@    main();
    for (;;) {
    }
}

void Default_Handler(void) {
    for (;;) {
    }
}

@WEAK@
typedef void (*Vector)(void);
__attribute__((section(".isr_vector"), used)) const Vector vectors[16] = {
    (Vector)(uintptr_t)&_estack, Reset_Handler,    NMI_Handler,      HardFault_Handler, MemManage_Handler, BusFault_Handler,
    UsageFault_Handler,          0,                0,                0,                 0,                 SVC_Handler,
    DebugMon_Handler,            0,                PendSV_Handler,   SysTick_Handler,
};
)",
                  {{"HEAD", head}, {"OWN", own}, {"FIRST", first}, {"LAST", last}, {"WEAK", weak}});
}

// A pin of the STM32H743's as typed ("PB0"), its port and number: PA0 to PJ15, PK0 to PK7.
bool stm32_pin(std::string pin, char* port, int* number) {
    pin = str_upper(pin);
    if (pin.size() < 3 || pin.size() > 4 || pin[0] != 'P' || pin[1] < 'A' || pin[1] > 'K' || !std::all_of(pin.begin() + 2, pin.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) return false;
    const int n = std::atoi(pin.c_str() + 2);
    if (n > (pin[1] == 'K' ? 7 : 15)) return false;
    *port = pin[1], *number = n;
    return true;
}

std::string stm32_wrong(const ProjectValues& values) {
    const std::string pin = Get{values}["led"];
    char port = 0;
    int number = 0;
    if (stm32_pin(pin, &port, &number)) return {};
    return (pin.empty() ? std::string("The LED needs its pin") : "\"" + pin + "\" is not a pin of the STM32H743") + ": PA0 to PJ15, or PK0 to PK7.";
}

ProjectPlan stm32_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], t = target_name(name);
    // The LED's pin (PB0, Nucleo-H743ZI's LD1, where it is not one: stm32_wrong said so).
    char port = 'B';
    int number = 0;
    stm32_pin(v["led"], &port, &number);
    const bool dfu = v["flash"].starts_with("DFU");
    p.files.push_back({"CMakeLists.txt", filled(R"(cmake_minimum_required(VERSION 3.24)
# The cross compiler first: before project() looks for one.
set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/arm-none-eabi.cmake CACHE FILEPATH "")
project(@NAME@ C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_executable(@T@ src/main.c src/startup.c)
set_target_properties(@T@ PROPERTIES SUFFIX .elf)
target_compile_options(@T@ PRIVATE -Wall -Wextra $<$<CONFIG:Debug>:-Og -g3>)
target_link_options(@T@ PRIVATE -T${CMAKE_CURRENT_SOURCE_DIR}/stm32h743.ld -nostartfiles -Wl,--gc-sections -Wl,-Map=$<TARGET_FILE_DIR:@T@>/@T@.map)
# The .bin beside the ELF (what DFU writes), and the sizes.
add_custom_command(TARGET @T@ POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:@T@> $<TARGET_FILE_DIR:@T@>/@T@.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:@T@>)
)",
                                                {{"NAME", name}, {"T", t}})});
    p.files.push_back({"cmake/arm-none-eabi.cmake",
                       arm_toolchain("# Arm's GNU toolchain for the Cortex-M7 (the STM32H7's), with its FPU: on the PATH,", "-mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard", true, false)});
    p.files.push_back({"stm32h743.ld", R"(/* The STM32H743's memory: 2 MB of flash, the DTCM's 128 KB for the data and
   the stack (the CPU's own, and on at reset); the AXI SRAM's 512 KB is free. */
ENTRY(Reset_Handler)

MEMORY
{
    FLASH   (rx)  : ORIGIN = 0x08000000, LENGTH = 2048K
    DTCM    (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
    AXISRAM (rwx) : ORIGIN = 0x24000000, LENGTH = 512K
}

_estack = ORIGIN(DTCM) + LENGTH(DTCM);

SECTIONS
{
    .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
    .text : { *(.text*) *(.rodata*) . = ALIGN(4); } > FLASH
    .ARM.exidx : { *(.ARM.exidx*) } > FLASH

    _sidata = LOADADDR(.data);
    .data : { _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > DTCM AT > FLASH
    .bss (NOLOAD) : { _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > DTCM
    PROVIDE(end = _ebss);
}
)"});
    p.files.push_back({"src/startup.c", cortex_startup("// The reset: the FPU on, .data copied from flash, .bss zeroed, then main.\n"
                                                       "// The first 16 vectors are the Cortex-M7's; add the STM32H743's own after\n"
                                                       "// them as interrupts are used.\n",
                                                       "    *(volatile uint32_t*)0xE000ED88u |= 0xFu << 20;  // CPACR: CP10 and CP11, the FPU, on\n"
                                                       "    __asm volatile(\"dsb\\n\\tisb\");\n",
                                                       {}, false)});
    p.files.push_back({"src/main.c", filled(R"(// @NAME@: an LED blinking, on the clock the chip starts with (HSI, 64 MHz).
#include <stdint.h>

#define REG(address) (*(volatile uint32_t*)(address))
#define RCC_AHB4ENR REG(0x580244E0u)  // the GPIO ports' clocks
#define GPIO(port) (0x58020000u + 0x400u * (uint32_t)(port))
#define MODER 0x00u
#define ODR 0x14u

enum { LED_PORT = '@PORT@' - 'A', LED_PIN = @PIN@ };  // P@PORT@@PIN@

static void wait(uint32_t n) {
    for (volatile uint32_t i = 0; i < n; ++i) {
    }
}

int main(void) {
    RCC_AHB4ENR |= 1u << LED_PORT;
    (void)RCC_AHB4ENR;  // (read back: the port's clock is on before it is written)
    const uint32_t gpio = GPIO(LED_PORT);
    REG(gpio + MODER) = (REG(gpio + MODER) & ~(3u << (2 * LED_PIN))) | (1u << (2 * LED_PIN));  // an output
    for (;;) {
        REG(gpio + ODR) ^= 1u << LED_PIN;
        wait(4000000);
    }
}
)",
                                            {{"NAME", name}, {"PORT", std::string(1, port)}, {"PIN", std::to_string(number)}})});
    p.open = "src/main.c";
    p.files.push_back({".blit/run.json", filled(dfu ? R"({ "configurations": [
  { "name": "@NAME@", "program": "build/@T@.elf",
    "board": {
      "probe": "dfu",
      "chip": "STM32H743ZITx",
      "elf": "build/@T@.elf",
      "flash": { "tool": "dfu-util", "address": "0x08000000" } } }
] }
)"
                                                    : R"({ "configurations": [
  { "name": "@NAME@", "program": "build/@T@.elf",
    "board": {
      "probe": "stlink",
      "chip": "STM32H743ZITx",
      "elf": "build/@T@.elf",
      "flash": "probe-rs",
      "debug": "probe-rs" } }
] }
)",
                                                {{"NAME", name}, {"T", t}})});
    around_sources(p, v, "build", "build/\n.cache/\n");
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\nFor the STM32H743, with Arm's GNU toolchain (arm-none-eabi-gcc).\n\n```sh\ncmake -S . -B build -DCMAKE_BUILD_TYPE=Debug\ncmake --build build\n" +
                                             std::string(dfu ? "dfu-util -a 0 -s 0x08000000:leave -D build/" + t + ".bin   # BOOT0 high, then reset: the DFU boot ROM\n"
                                                             : "probe-rs download --chip STM32H743ZITx build/" + t + ".elf\n") +
                                             "```\n"});
    if (v.on("configure")) p.then = "cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON";
    return p;
}

// FreeRTOS on QEMU's mps2-an385 (a Cortex-M3): the kernel fetched by CMake,
// two tasks and a queue between them, debugged under QEMU with the RTOS and
// fault views; no board needed. (configMAX_SYSCALL_INTERRUPT_PRIORITY is
// 5 << 5 = 160: the M3 there has 3 priority bits, and the kernel's port
// asserts on a value it cannot hold.)
ProjectPlan freertos_qemu_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], t = target_name(name);
    p.files.push_back({"CMakeLists.txt", filled(R"(cmake_minimum_required(VERSION 3.24)
# The cross compiler first: before project() looks for one.
set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/arm-none-eabi.cmake CACHE FILEPATH "")
project(@NAME@ C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# FreeRTOS's kernel, from its repository: its port for the Cortex-M3, heap_4,
# configured by include/FreeRTOSConfig.h.
include(FetchContent)
add_library(freertos_config INTERFACE)
target_include_directories(freertos_config SYSTEM INTERFACE include)
set(FREERTOS_PORT GCC_ARM_CM3 CACHE STRING "")
set(FREERTOS_HEAP 4 CACHE STRING "")
FetchContent_Declare(freertos_kernel GIT_REPOSITORY https://github.com/FreeRTOS/FreeRTOS-Kernel.git GIT_TAG V11.1.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(freertos_kernel)

add_executable(@T@ src/main.c src/startup.c)
set_target_properties(@T@ PROPERTIES SUFFIX .elf)
target_include_directories(@T@ PRIVATE include)
target_link_libraries(@T@ PRIVATE freertos_kernel freertos_config)
target_compile_options(@T@ PRIVATE -Wall -Wextra $<$<CONFIG:Debug>:-Og -g3>)
target_link_options(@T@ PRIVATE -T${CMAKE_CURRENT_SOURCE_DIR}/mps2-an385.ld -nostartfiles -Wl,--no-warn-rwx-segments -Wl,-Map=$<TARGET_FILE_DIR:@T@>/@T@.map)
add_custom_command(TARGET @T@ POST_BUILD COMMAND ${CMAKE_SIZE} $<TARGET_FILE:@T@>)
)",
                                                {{"NAME", name}, {"T", t}})});
    p.files.push_back({"cmake/arm-none-eabi.cmake", arm_toolchain("# Arm's GNU toolchain for the Cortex-M3 (QEMU's mps2-an385): on the PATH,", "-mcpu=cortex-m3 -mthumb", false, true)});
    p.files.push_back({"mps2-an385.ld", R"(/* QEMU's mps2-an385: 4 MB of code memory at 0, 4 MB of RAM at 0x20000000. */
ENTRY(Reset_Handler)

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x00000000, LENGTH = 4M
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 4M
}

_estack = ORIGIN(RAM) + LENGTH(RAM);

SECTIONS
{
    .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
    .text : { *(.text*) *(.rodata*) . = ALIGN(4); } > FLASH
    .ARM.exidx : { *(.ARM.exidx*) } > FLASH

    _sidata = LOADADDR(.data);
    .data : { _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > RAM AT > FLASH
    .bss (NOLOAD) : { _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > RAM
    PROVIDE(end = _ebss);
}
)"});
    p.files.push_back({"include/FreeRTOSConfig.h", R"(// FreeRTOS for QEMU's mps2-an385: a Cortex-M3 at 25 MHz with 3 bits of
// interrupt priority. What blit's Kernel view reads is kept on: the trace
// facility, the queue registry, the stacks' high-water marks.
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#define configCPU_CLOCK_HZ 25000000UL
#define configTICK_RATE_HZ 1000
#define configUSE_PREEMPTION 1
#define configUSE_TIME_SLICING 1
#define configMAX_PRIORITIES 5
#define configMINIMAL_STACK_SIZE 128
#define configTOTAL_HEAP_SIZE (32 * 1024)
#define configMAX_TASK_NAME_LEN 16
#define configUSE_16_BIT_TICKS 0
#define configUSE_IDLE_HOOK 0
#define configUSE_TICK_HOOK 0
#define configUSE_MUTEXES 1
#define configUSE_RECURSIVE_MUTEXES 1
#define configUSE_COUNTING_SEMAPHORES 1
#define configQUEUE_REGISTRY_SIZE 8
#define configUSE_TRACE_FACILITY 1
#define configRECORD_STACK_HIGH_ADDRESS 1
#define configCHECK_FOR_STACK_OVERFLOW 2
#define configUSE_MALLOC_FAILED_HOOK 1
#define configSUPPORT_DYNAMIC_ALLOCATION 1
#define configSUPPORT_STATIC_ALLOCATION 0
#define configUSE_TIMERS 1
#define configTIMER_TASK_PRIORITY (configMAX_PRIORITIES - 1)
#define configTIMER_QUEUE_LENGTH 8
#define configTIMER_TASK_STACK_DEPTH (configMINIMAL_STACK_SIZE * 2)

// The priorities: 3 bits on this core. The kernel's own at the lowest;
// an interrupt that calls FreeRTOS's FromISR functions must be at
// configMAX_SYSCALL_INTERRUPT_PRIORITY (5 << 5 = 160) or lower in urgency.
#define configPRIO_BITS 3
#define configKERNEL_INTERRUPT_PRIORITY (7 << (8 - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY (5 << (8 - configPRIO_BITS))

#define INCLUDE_vTaskDelay 1
#define INCLUDE_vTaskDelayUntil 1
#define INCLUDE_vTaskDelete 1
#define INCLUDE_vTaskSuspend 1
#define INCLUDE_uxTaskPriorityGet 1
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define INCLUDE_xTaskGetCurrentTaskHandle 1

// A failed assertion stops where it failed: the debugger shows the line.
#define configASSERT(x) \
    if (!(x)) {         \
        __asm volatile("cpsid i");     \
        for (;;) {      \
        }               \
    }

// The kernel's handlers are the vector table's (src/startup.c).
#define vPortSVCHandler SVC_Handler
#define xPortPendSVHandler PendSV_Handler
#define xPortSysTickHandler SysTick_Handler

#endif
)"});
    p.files.push_back({"src/startup.c", cortex_startup("// The reset: .data copied, .bss zeroed, then main. The Cortex-M3's 16\n"
                                                       "// vectors; the kernel's SVC, PendSV and SysTick handlers are in them by\n"
                                                       "// FreeRTOSConfig.h's names. A fault spins in its handler: blit's fault\n"
                                                       "// report says what it was.\n",
                                                       {},
                                                       "    *(volatile uint32_t*)0xE000ED24u |= 7u << 16;  // SHCSR: MemManage, BusFault and UsageFault on (else all are HardFaults)\n",
                                                       true)});
    p.files.push_back({"src/main.c", filled(R"(// @NAME@: FreeRTOS on QEMU. "sampler" makes a reading every 10 ms and
// sends it on the queue "samples"; "filter" takes them and keeps a running
// average. Pause (F6) to see both in the Kernel view (Show the RTOS's tasks
// and queues); set FAULT to 1 to see the fault report name the task.
#include <stdint.h>

#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

#define FAULT 0

static QueueHandle_t samples;
static volatile int32_t average;

static void sampler(void* arg) {
    (void)arg;
    TickType_t last = xTaskGetTickCount();
    for (int32_t n = 0;; ++n) {
        const int32_t reading = (n * 37) % 100;
        xQueueSend(samples, &reading, portMAX_DELAY);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(10));
    }
}

static void filter(void* arg) {
    (void)arg;
    int32_t reading = 0, count = 0;
    for (;;) {
        if (xQueueReceive(samples, &reading, portMAX_DELAY) != pdPASS) continue;
        ++count;
        average += (reading - average) / (count < 16 ? count : 16);
#if FAULT
        if (count == 50) *(volatile int32_t*)0x5FF00000u = average;  // (nothing there: a bus fault, in this task)
#endif
    }
}

int main(void) {
    samples = xQueueCreate(8, sizeof(int32_t));
    vQueueAddToRegistry(samples, "samples");
    xTaskCreate(sampler, "sampler", configMINIMAL_STACK_SIZE * 2, NULL, 2, NULL);
    xTaskCreate(filter, "filter", configMINIMAL_STACK_SIZE * 2, NULL, 1, NULL);
    vTaskStartScheduler();
    for (;;) {  // (only if the heap could not hold the idle task)
    }
}

// A task's stack overflowed, or the heap ran out: stopped here, the task named.
void vApplicationStackOverflowHook(TaskHandle_t task, char* name) {
    (void)task, (void)name;
    __asm volatile("cpsid i");
    for (;;) {
    }
}

void vApplicationMallocFailedHook(void) {
    __asm volatile("cpsid i");
    for (;;) {
    }
}
)",
                                            {{"NAME", name}})});
    p.open = "src/main.c";
    p.files.push_back({".blit/run.json", filled(R"({ "configurations": [
  { "name": "@NAME@ on QEMU", "program": "build/@T@.elf",
    "board": {
      "chip": "mps2-an385",
      "elf": "build/@T@.elf",
      "debug": { "preset": "qemu" } } }
] }
)",
                                                {{"NAME", name}, {"T", t}})});
    around_sources(p, v, "build", "build/\n.cache/\n");
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name +
                                             "\n\nFreeRTOS on QEMU's mps2-an385 (a Cortex-M3), with Arm's GNU toolchain (arm-none-eabi-gcc) and qemu-system-arm. "
                                             "The kernel is fetched by CMake.\n\n```sh\ncmake -S . -B build -DCMAKE_BUILD_TYPE=Debug\ncmake --build build\n"
                                             "qemu-system-arm -M mps2-an385 -nographic -kernel build/" +
                                             t + ".elf\n```\n\nIn blit, F5 builds it and debugs it under QEMU; F6 pauses, and Show the RTOS's tasks and queues lists the tasks and the queue.\n"});
    if (v.on("configure")) p.then = "cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON";
    return p;
}

ProjectPlan esp_idf_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], id = project_ident(name), chip = v["chip"];
    p.files.push_back({"CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(" + id + ")\n"});
    p.files.push_back({"main/CMakeLists.txt", "idf_component_register(SRCS \"main.c\" INCLUDE_DIRS \".\")\n"});
    p.files.push_back({"main/main.c", filled(R"~(// @NAME@: says hello on the console once a second.
#include <stdio.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char* TAG = "@ID@";

void app_main(void) {
    for (int i = 0;; ++i) {
        ESP_LOGI(TAG, "Hello from @NAME@ (%d)", i);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
)~",
                                             {{"NAME", name}, {"ID", id}})});
    p.open = "main/main.c";
    // (The chip: idf.py takes it from here while there is no sdkconfig yet.)
    p.files.push_back({"sdkconfig.defaults", "CONFIG_IDF_TARGET=\"" + chip + "\"\n"});
    around_sources(p, v, "build\n  Remove: [-mlongcalls, -fno-tree-switch-conversion, -fstrict-volatile-bitfields]", "build/\nsdkconfig\nsdkconfig.old\nmanaged_components/\n.cache/\n");
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\nESP-IDF, for the " + chip + ".\n\n```sh\nidf.py build\nidf.py -p PORT flash monitor\n```\n"});
    return p;
}

// The board chosen, else the first the kind can build for.
const McuBoard& mcu_chosen(const Get& v, std::string McuBoard::* named) {
    if (const McuBoard* b = mcu_board_named(v["board"]); b && !(b->*named).empty()) return *b;
    return *std::ranges::find_if(mcu_boards(), [&](const McuBoard& b) { return !(b.*named).empty(); });
}

// A blink that says hello, for any Arduino core. (A board's own LED pin
// where its core names none.)
std::string arduino_sketch(const std::string& name, const McuBoard& b, bool sketch) {
    return filled(R"~(// @NAME@: blinks the @BOARD@'s LED and says hello on the serial port once a second.
@INCLUDE@const int kLed = @LED@;

void setup() {
    pinMode(kLed, OUTPUT);
    Serial.begin(@BAUD@);
}

void loop() {
    static unsigned long count = 0;
    digitalWrite(kLed, HIGH);
    delay(500);
    digitalWrite(kLed, LOW);
    delay(500);
    Serial.print("Hello from @NAME@ ");
    Serial.println(count++);
}
)~",
                  {{"NAME", name}, {"BOARD", b.name}, {"INCLUDE", (sketch ? "" : "#include <Arduino.h>\n") + (b.include.empty() ? std::string() : "#include <" + b.include + ">  // Serial\n") + (sketch && b.include.empty() ? "" : "\n")}, {"LED", b.led.empty() ? "LED_BUILTIN" : b.led}, {"BAUD", msp430_chip(b.chip) ? "9600" : "115200"}});
}

// The run configuration that flashes and debugs what the SDK builds, by the
// board's own boot loader or the probe chosen. (An ESP32's and an RP2040's
// tasks do that by themselves.)
void mcu_run(ProjectPlan& p, const std::string& name, const McuBoard& b, const std::string& elf, const std::string& build) {
    if (b.chip.starts_with("esp32") || b.chip.starts_with("RP2")) return;
    p.files.push_back({".blit/run.json", filled(R"({ "configurations": [
  { "name": "@NAME@ on the board", "program": "@ELF@", "build": "@BUILD@",
    "board": {
      "chip": "@CHIP@",
      "elf": "@ELF@"@FLASH@ } }
] }
)",
                                                {{"NAME", name}, {"ELF", elf}, {"BUILD", build}, {"CHIP", b.chip}, {"FLASH", b.load.empty() ? "" : ",\n      \"flash\": " + b.load}})});
}

ProjectPlan arduino_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"];
    const McuBoard& b = mcu_chosen(v, &McuBoard::arduino);
    // (arduino-cli takes only a sketch named as its folder is.)
    p.files.push_back({name + ".ino", arduino_sketch(name, b, true)});
    p.open = name + ".ino";
    p.files.push_back({"sketch.yaml", "default_fqbn: " + b.arduino + "\n"});
    mcu_run(p, name, b, "build/" + name + ".ino.elf", "Arduino: Build");
    around_sources(p, v, "build", "build/\n.cache/\n");
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\nAn Arduino sketch for the " + b.name + " (" + b.chip + ").\n\n```sh\narduino-cli compile --build-path build .\narduino-cli upload --input-dir build -p PORT .\n```\n"});
    return p;
}

ProjectPlan platformio_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"];
    const McuBoard& b = mcu_chosen(v, &McuBoard::pio);
    p.files.push_back({"platformio.ini", "[env:" + b.pio + "]\nplatform = " + b.platform + "\nboard = " + b.pio + "\nframework = arduino\nmonitor_speed = " + (msp430_chip(b.chip) ? "9600" : "115200") + "\n"});
    p.files.push_back({"src/main.cpp", arduino_sketch(name, b, false)});
    p.open = "src/main.cpp";
    mcu_run(p, name, b, ".pio/build/" + b.pio + "/firmware.elf", "PlatformIO: Build");
    around_sources(p, v, ".", ".pio/\ncompile_commands.json\n.cache/\n");
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\nPlatformIO with the Arduino framework, for the " + b.name + " (" + b.chip + ").\n\n```sh\npio run\npio run -t upload\npio device monitor\n```\n"});
    return p;
}

ProjectPlan zephyr_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], id = project_ident(name);
    const McuBoard& b = mcu_chosen(v, &McuBoard::zephyr);
    p.files.push_back({"CMakeLists.txt", filled(R"(cmake_minimum_required(VERSION 3.20.0)
# The board it is built for, unless west build -b names another.
if(NOT DEFINED BOARD)
  set(BOARD @BOARD@)
endif()
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(@ID@ C)

target_sources(app PRIVATE src/main.c)
)",
                                                {{"BOARD", b.zephyr}, {"ID", id}})});
    p.files.push_back({"prj.conf", "CONFIG_GPIO=y\nCONFIG_PRINTK=y\n"});
    p.files.push_back({"src/main.c", filled(R"~(// @NAME@: says hello on the console once a second, and blinks the board's
// LED where its devicetree names one (the alias led0).
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#if DT_NODE_HAS_STATUS(DT_ALIAS(led0), okay) && DT_NODE_HAS_PROP(DT_ALIAS(led0), gpios)
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);
#define HAS_LED 1
#endif

int main(void) {
#ifdef HAS_LED
    if (gpio_is_ready_dt(&led)) gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
#endif
    for (int i = 0;; ++i) {
#ifdef HAS_LED
        gpio_pin_toggle_dt(&led);
#endif
        printk("Hello from @NAME@ (%d) on %s\n", i, CONFIG_BOARD);
        k_msleep(1000);
    }
    return 0;
}
)~",
                                            {{"NAME", name}})});
    p.open = "src/main.c";
    around_sources(p, v, "build", "build/\n.cache/\n");
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\nA Zephyr application for the " + b.name + " (" + b.chip + ").\n\n```sh\nwest build -b " + b.zephyr + "\nwest flash\n```\n"});
    return p;
}

ProjectPlan matlab_plan(const ProjectValues& values) {
    const Get v{values};
    ProjectPlan p;
    const std::string name = v["name"], pkg = project_ident(name, IdentIn::kMatlab);
    const bool tests = v.on("tests"), check = v.on("check");
    p.files.push_back({"+" + pkg + "/add.m", filled(R"(function c = add(a, b)
%ADD The sum of two numbers: @PKG@.add(2, 3) is 5.
arguments
    a double
    b double
end
c = a + b;
end
)",
                                                   {{"PKG", pkg}})});
    p.files.push_back({"main.m", filled(R"(%% @NAME@
% Run with F5 or the Run button (its run configuration), or main at MATLAB's prompt.
x = linspace(0, 2*pi, 200);
plot(x, sin(x));
title("@NAME@");
fprintf("2 + 3 = %g\n", @PKG@.add(2, 3));
)",
                                        {{"NAME", name}, {"PKG", pkg}})});
    p.open = "main.m";
    if (tests)
        p.files.push_back({"tests/test_add.m", filled(R"(function tests = test_add
tests = functiontests(localfunctions);
end

function setupOnce(testCase)
% The project's folder on the path, wherever the tests are run from (buildtool's TestTask runs them from theirs).
testCase.applyFixture(matlab.unittest.fixtures.PathFixture(fileparts(fileparts(mfilename("fullpath")))));
end

function testSum(testCase)
verifyEqual(testCase, @PKG@.add(2, 3), 5);
end

function testNegative(testCase)
verifyEqual(testCase, @PKG@.add(-2, 1), -1);
end
)",
                                                      {{"PKG", pkg}})});
    if (tests || check) {
        std::string b = "function plan = buildfile\n% MATLAB's build tool: buildtool runs the default tasks, buildtool NAME one.\nimport matlab.buildtool.tasks.*\nplan = buildplan(localfunctions);\n";
        std::vector<std::string> defaults;
        if (check) b += "plan(\"check\") = CodeIssuesTask;\n", defaults.push_back("\"check\"");
        if (tests) b += "plan(\"test\") = TestTask(\"tests\");\n", defaults.push_back("\"test\"");
        b += "plan.DefaultTasks = [" + joined(defaults, " ") + "];\nend\n";
        p.files.push_back({"buildfile.m", b});
    }
    if (v.on("run")) p.files.push_back({".blit/run.json", "{ \"configurations\": [\n  { \"name\": \"" + name + "\", \"matlab\": \"main\" }\n] }\n"});
    if (v.on("git")) p.files.push_back({".gitignore", "*.asv\n*.autosave\n*.mex*\nslprj/\nresources/project/\n"});
    if (v.on("readme"))
        p.files.push_back({"README.md", "# " + name + "\n\n```sh\nmatlab -batch main\n" + std::string(tests || check ? "matlab -batch buildtool\n" : "") + "```\n"});
    return p;
}

const std::vector<std::string> kTests = {"CTest", "Catch2", "GoogleTest", "doctest", "None"};

}  // namespace

const std::vector<ProjectKind>& project_kinds() {
    static const std::vector<ProjectKind> kinds = [] {
        std::vector<ProjectKind> k;
        k.push_back({"C++",
                     "CMake, libraries from vcpkg",
                     {
                         choice("target", "Builds", {"Program", "Static library", "Shared library", "Header-only library"}),
                         choice("std", "C++ standard", {"26", "23", "20", "17"}, "23"),
                         libraries("libraries", "Libraries (vcpkg)", "vcpkg"),
                         choice("tests", "Tests", kTests),
                         choice("warnings", "Warnings", kWarnings),
                         choice("sanitizers", "Sanitizers (debug)", {"Address + undefined", "Thread", "None"}),
                         choice("tuning", "Release tuning", {"Portable", "This machine (-march=native)"}),
                         flag("lto", "Link-time optimization (release)", false),
                         flag("openmp", "OpenMP", false),
                         choice("pymodule", "Python module", {"None", "pybind11", "nanobind"}),
                         choice("generator", "Generator", {"Ninja", "Unix Makefiles", "CMake's default"}),
                         flag("presets", "CMakePresets.json (debug, release, ci)", true),
                         flag("install", "Install rules", true, {"target", {"Static library", "Shared library", "Header-only library"}}),
                         flag("clangd", "compile_commands.json for clangd", true),
                         flag("tidy", ".clang-tidy", false),
                         choice("format", ".clang-format", kFormats),
                         flag("readme", "README.md", true),
                         flag("configure", "Configure once made", true),
                     },
                     [](const ProjectValues& v) { return cmake_plan(v, Lang::kCxx); }});
        k.push_back({"HIP",
                     "AMD GPUs with ROCm, CMake",
                     {
                         choice("target", "Builds", {"Program", "Static library", "Shared library"}),
                         text("gpu", "GPU targets (gfx942 ...)", "gfx942"),
                         choice("std", "C++ standard", {"17", "20", "23"}),
                         libraries("rocm_libraries", "ROCm libraries", "rocm"),
                         libraries("libraries", "Host libraries (vcpkg)", "vcpkg"),
                         flag("tests", "Tests (CTest, labelled gpu)", true),
                         choice("warnings", "Warnings", kWarnings),
                         choice("sanitizers", "Sanitizers (debug)", {"None", "Address"}),
                         flag("profiling", "rocprofv3 script", false, {"target", {"Program"}}),
                         choice("generator", "Generator", {"Ninja", "Unix Makefiles", "CMake's default"}),
                         flag("presets", "CMakePresets.json (debug, release, ci)", true),
                         flag("clangd", "compile_commands.json for clangd", true),
                         choice("format", ".clang-format", kFormats),
                         flag("readme", "README.md", true),
                         flag("configure", "Configure once made", true),
                     },
                     [](const ProjectValues& v) { return cmake_plan(v, Lang::kHip); }});
        k.push_back({"C",
                     "CMake, Meson or make",
                     {
                         choice("build", "Build system", {"CMake", "Meson", "Make"}),
                         choice("target", "Builds", {"Program", "Static library", "Shared library"}),
                         choice("std", "C standard", {"17", "23", "11", "99"}),
                         libraries("libraries", "Libraries (vcpkg)", "vcpkg", {"build", {"CMake"}}),
                         libraries("pkgconfig", "Libraries (pkg-config)", "pkg-config"),
                         flag("tests", "Tests", true),
                         choice("warnings", "Warnings", kWarnings),
                         choice("sanitizers", "Sanitizers (debug)", {"Address + undefined", "Thread", "None"}),
                         flag("hardening", "Hardening (optimized builds)", true),
                         choice("tuning", "Release tuning", {"Portable", "This machine (-march=native)"}),
                         choice("generator", "Generator", {"Ninja", "Unix Makefiles", "CMake's default"}, {}, {"build", {"CMake"}}),
                         flag("presets", "CMakePresets.json (debug, release, ci)", true, {"build", {"CMake"}}),
                         flag("install", "Install rules", true, {"build", {"CMake"}}),
                         flag("clangd", "Compile commands for clangd", true),
                         flag("tidy", ".clang-tidy", false),
                         choice("format", ".clang-format", kFormats),
                         flag("readme", "README.md", true),
                         flag("configure", "Configure once made", true, {"build", {"CMake", "Meson"}}),
                     },
                     c_plan});
        k.push_back({"Python",
                     "uv or pip, packages from PyPI",
                     {
                         choice("manager", "Manager", {"uv", "pip"}),
                         choice("type", "Type", {"Application", "Library", "Script"}),
                         choice("python", "Python at least", {"3.13", "3.14", "3.12", "3.11", "3.10"}),
                         choice("layout", "Layout", {"src/", "Flat"}, {}, {"type", {"Application", "Library"}}),
                         choice("backend_uv", "Build backend", {"uv_build", "hatchling", "setuptools", "None"}, {}, {"manager", {"uv"}}),
                         choice("backend_pip", "Build backend", {"hatchling", "setuptools", "None"}, {}, {"manager", {"pip"}}),
                         libraries("deps", "Dependencies (PyPI)", "pypi"),
                         libraries("dev", "Dev dependencies (PyPI)", "pypi", {"type", {"Application", "Library"}}),
                         flag("cli", "A command (and python -m)", true, {"type", {"Application"}}),
                         choice("tests", "Tests", {"pytest", "unittest", "None"}, {}, {"type", {"Application", "Library"}}),
                         flag("ruff", "Ruff (lint and format)", true),
                         choice("types", "Type checker", {"mypy", "pyright", "basedpyright", "ty", "None"}),
                         flag("readme", "README.md", true),
                         flag("install", "Install once made (network)", true),
                     },
                     python_plan});
        k.push_back({"Verilog",
                     "RTL and a testbench, Icarus, Verilator or xsim",
                     {
                         choice("hdl", "Language", {"SystemVerilog", "Verilog"}),
                         choice("sim", "Simulator", {"Icarus Verilog", "Verilator", "Vivado xsim"}),
                         flag("waves", "Waves (VCD, opened when it ends)", true),
                         flag("lint", "Verilator lint (make lint)", true),
                         flag("cocotb", "cocotb test in Python (pytest)", false, {"sim", {"Icarus Verilog", "Verilator"}}),
                         flag("readme", "README.md", true),
                     },
                     verilog_plan});
        k.push_back({"FPGA",
                     "a board of AMD's, Lattice's, Gowin's or Intel's; a testbench",
                     {
                         choice("board", "Board", board_names()),
                         choice("flow", "Built with", {"Vivado", kOpenFlow}, {}, {"board", board_names(fpga_open_too)}),
                         flag("p_sw", "Switches", true, {"board", board_names([](const FpgaBoard& b) { return !b.sw.empty(); })}),
                         flag("p_led", "LEDs", true),
                         flag("p_btn", "Buttons", false, {"board", board_names([](const FpgaBoard& b) { return !b.btn.empty(); })}),
                         flag("p_seg", "7-segment display", false, {"board", board_names(has_display)}),
                         flag("p_uart", "UART (echoed)", false, {"board", board_names([](const FpgaBoard& b) { return !b.uart_rx.ball.empty(); })}),
                         flag("p_vga", "VGA (colour bars)", false, {"board", board_names(has_vga)}),
                         flag("p_pmod", "A Pmod port (the seconds)", false, {"board", board_names([](const FpgaBoard& b) { return !b.pmod.empty(); })}),
                         choice("hdl", "Language", {"SystemVerilog", "Verilog"}),
                         choice("sim", "Testbench", {"Icarus Verilog", "Verilator", "Vivado xsim", "None"}),
                         flag("lint", "Verilator lint (make lint)", true),
                         flag("readme", "README.md", true),
                     },
                     fpga_plan});
        k.push_back({"Vitis HLS",
                     "C++ synthesized to RTL, a C testbench",
                     {
                         text("top", "Top function", "fir"),
                         choice("part", "Part or board", [] {
                             std::vector<std::string> parts = board_names([](const FpgaBoard& b) { return b.family == FpgaFamily::kXilinx7; });
                             parts.push_back("xczu3eg-sbva484-1-e");
                             parts.push_back("xcvu9p-flga2104-2-i");
                             return parts;
                         }()),
                         text("clock", "Clock", "10ns"),
                         flag("readme", "README.md", true),
                     },
                     hls_plan});
        k.push_back({"STM32",
                     "STM32H743 firmware, CMake, Arm's GCC",
                     {
                         text("led", "LED pin", "PB0"),
                         choice("flash", "Flashed by", {"DFU (dfu-util)", "ST-LINK (probe-rs)"}),
                         flag("clangd", "compile_commands.json for clangd", true),
                         flag("readme", "README.md", true),
                         flag("configure", "Configure once made", true),
                     },
                     stm32_plan,
                     false,
                     stm32_wrong});
        k.push_back({"ESP-IDF",
                     "ESP32 firmware, Espressif's IDF",
                     {
                         choice("chip", "Chip", {"esp32s3", "esp32", "esp32c3", "esp32c6"}),
                         flag("clangd", "compile_commands.json for clangd", true),
                         flag("readme", "README.md", true),
                     },
                     esp_idf_plan});
        k.push_back({"MATLAB",
                     "Functions in a package, tests, buildtool",
                     {
                         flag("tests", "Tests (functiontests)", true),
                         flag("check", "Code checks (buildtool check)", true),
                         flag("run", "Run configuration (main)", true),
                         flag("readme", "README.md", true),
                     },
                     matlab_plan});
        k.push_back({"FreeRTOS",
                     "FreeRTOS on QEMU (Cortex-M3), no board needed",
                     {
                         flag("clangd", "compile_commands.json for clangd", true),
                         flag("readme", "README.md", true),
                         flag("configure", "Configure once made", true),
                     },
                     freertos_qemu_plan});
        k.push_back({"Arduino",
                     "a sketch for a board: AVR, SAMD, nRF52, Teensy, ESP32, ...",
                     {
                         choice("board", "Board", mcu_names(&McuBoard::arduino)),
                         flag("clangd", "compile_commands.json for clangd", true),
                         flag("readme", "README.md", true),
                     },
                     arduino_plan});
        k.push_back({"PlatformIO",
                     "Arduino's libraries, built by PlatformIO",
                     {
                         choice("board", "Board", mcu_names(&McuBoard::pio)),
                         flag("clangd", "compile_commands.json for clangd", true),
                         flag("readme", "README.md", true),
                     },
                     platformio_plan});
        k.push_back({"Zephyr",
                     "an RTOS application: Nordic, NXP, TI, Renesas, ST, ...",
                     {
                         choice("board", "Board", mcu_names(&McuBoard::zephyr)),
                         flag("clangd", "compile_commands.json for clangd", true),
                         flag("readme", "README.md", true),
                     },
                     zephyr_plan});
        return k;
    }();
    return kinds;
}

}  // namespace blit
