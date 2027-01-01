#include "ircompilers.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <utility>

#include "fsio.hpp"
#include "paths.hpp"
#include "strutil.hpp"

namespace blit {

bool is_gcc(std::string_view version) { return version.find("Free Software Foundation") != std::string_view::npos; }

std::vector<std::vector<std::string>> gcc_compilers(const std::vector<std::string>& command) {
    const std::string kind = !command.empty() && compiler_name(command[0]).cxx ? "g++" : "gcc";
    const std::string target = compile_target(command);
    if (target.empty()) return {{kind}};
    std::vector<std::vector<std::string>> out{{target + "-" + kind}};
    // (riscv64-unknown-linux-gnu is riscv64-linux-gnu to a distribution's packages.)
    if (const size_t vendor = target.find("-unknown-"); vendor != std::string::npos) out.push_back({target.substr(0, vendor) + target.substr(vendor + 8) + "-" + kind});
    return out;
}

std::vector<std::vector<std::string>> clang_compilers(const std::vector<std::string>& command) {
    const bool cxx = !command.empty() && compiler_name(command[0]).cxx;
    std::vector<std::string> c{cxx ? "clang++" : "clang"};
    if (const std::string target = compile_target(command); !target.empty()) c.push_back("--target=" + target);
    return {c};
}

bool gcc_dump_file(std::string_view name, char kind) {
    const size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot < 5) return false;
    const size_t before = name.rfind('.', dot - 1);
    const std::string_view pass = name.substr(before + 1, dot - before - 1);
    return pass.size() == 4 && pass[3] == kind && std::ranges::all_of(pass.substr(0, 3), [](char c) { return c >= '0' && c <= '9'; });
}

// ---------------------------------------------------------------- builds of your own

namespace {

#if defined(__APPLE__)
constexpr bool kApple = true;
#else
constexpr bool kApple = false;
#endif
#if defined(__x86_64__)
constexpr std::string_view kHostArch = "x86_64";
#elif defined(__aarch64__)
constexpr std::string_view kHostArch = "aarch64";
#else
constexpr std::string_view kHostArch = "";
#endif

// A line of a Makefile or a CMakeCache.txt: what is after "KEY=", "KEY :=" or "KEY:TYPE=".
std::string value_of(std::string_view text, std::string_view key) {
    for (size_t at = text.find(key); at != std::string_view::npos; at = text.find(key, at + 1)) {
        const size_t from = at + key.size(), end = std::min(text.find('\n', from), text.size()), eq = text.find('=', from);
        if ((at > 0 && text[at - 1] != '\n') || eq >= end || std::string_view("=: ").find(text[from]) == std::string_view::npos) continue;
        return std::string(str_trim(text.substr(eq + 1, end - eq - 1)));
    }
    return {};
}

std::string arch_of(std::string_view target) {
    const std::string arch(target.substr(0, target.find('-')));
    return arch == "arm64" ? "aarch64" : arch == "amd64" ? "x86_64" : arch;
}

// A target without its vendor: riscv64-unknown-linux-gnu is riscv64-linux-gnu to a distribution's packages.
std::string plain_target(std::string_view target) {
    std::string out = arch_of(target);
    for (size_t at = target.find('-'); at < target.size();) {
        const size_t end = std::min(target.find('-', at + 1), target.size());
        const std::string_view part = target.substr(at + 1, end - at - 1);
        if (part != "unknown" && part != "pc" && part != "none") out += "-" + std::string(part);
        at = end;
    }
    return out;
}

// Whether a target is this machine: one with an operating system, of its architecture.
bool this_machine(std::string_view target) {
    return target.empty() || (!kHostArch.empty() && arch_of(target) == kHostArch && target.find(kApple ? "apple" : "linux") != std::string_view::npos);
}

// LLVM's name for what makes an architecture's code ("": it has none that is known here).
std::string_view backend_of(std::string_view arch) {
    static constexpr std::pair<std::string_view, std::string_view> kOf[] = {
        {"x86_64", "X86"}, {"i", "X86"}, {"aarch64", "AArch64"}, {"arm", "ARM"}, {"thumb", "ARM"}, {"riscv", "RISCV"}, {"powerpc", "PowerPC"}, {"ppc", "PowerPC"}, {"mips", "Mips"}, {"s390x", "SystemZ"},
        {"sparc", "Sparc"}, {"wasm", "WebAssembly"}, {"loongarch", "LoongArch"}, {"avr", "AVR"}, {"msp430", "MSP430"}, {"hexagon", "Hexagon"}, {"xtensa", "Xtensa"}};
    for (const auto& [starts, name] : kOf)
        if (arch.starts_with(starts)) return name;
    return {};
}

bool makes_code_for(const CompilerBuild& b, std::string_view arch) {
    static constexpr std::string_view kExperimental[] = {"Xtensa"};
    const std::string_view want = backend_of(arch);
    return b.backends.empty() || std::ranges::any_of(b.backends, [&](const std::string& n) {
               return n == want || (n == "all" && !want.empty() && std::ranges::find(kExperimental, want) == std::end(kExperimental)) || ((n == "host" || n == "Native") && arch == kHostArch);
           });
}

enum class Family : u8 { kOther, kEither, kGcc, kClang };
Family family_of(std::string_view program) {
    const std::string kind = compiler_name(program).kind;
    if (kind == "clang" || kind == "clang++") return Family::kClang;
    if (kind == "gcc" || kind == "g++" || path_base(program) == "xgcc" || path_base(program) == "xg++") return Family::kGcc;
    if (kind == "cc" || kind == "c++") return kApple ? Family::kClang : Family::kEither;  // (a Mac's are its Clang)
    return Family::kOther;
}

// Where a Mac's headers are, which a Clang of one's own is not told ("": its
// environment says, or there are none).
std::string mac_sdk() {
    if (!kApple || std::getenv("SDKROOT")) return {};
    for (const char* p : {"/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk", "/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"})
        if (fs_kind(p) == 2) return p;
    return {};
}

void with_sdk(std::vector<std::string>* words) {
    if (const std::string sdk = mac_sdk(); !sdk.empty()) words->insert(words->end(), {"-isysroot", sdk});
}

std::string build_name(const std::string& dir) {
    const std::string leaf(path_base(dir)), in(path_base(parent_of(dir)));
    return in.empty() || !(leaf.starts_with("build") || leaf.starts_with("obj") || leaf.starts_with("install")) ? leaf : in + "/" + leaf;
}

// A GCC as it is built: gcc/xgcc and gcc/xg++, which find the rest of
// themselves by -B, and the C++ library's headers by being told them.
// (`at`: the build's gcc folder.)
bool gcc_built(const std::string& at, CompilerBuild* b) {
    const bool c = fs_kind(at + "/xgcc") == 1, cxx = fs_kind(at + "/xg++") == 1;
    if (!c && !cxx) return false;
    if (c) b->cc = {at + "/xgcc", "-B" + at + "/"};
    if (cxx) b->cxx = {at + "/xg++", "-B" + at + "/"};
    std::string make;
    (void)fs_read(at + "/Makefile", &make, 2u << 20);  // (none: taken for one of this machine's)
    const std::string target = value_of(make, "target"), called = value_of(make, "target_noncanonical");
    if (target != value_of(make, "host")) b->target = called.empty() ? target : called;
    const std::string named = called.empty() ? target : called, headers = parent_of(at) + "/" + named + "/libstdc++-v3/include";
    if (cxx && !named.empty() && fs_kind(headers) == 2) {
        std::string source = value_of(make, "srcdir");
        if (!source.empty() && !source.starts_with('/')) source = full_path(at + "/" + source);
        b->cxx.insert(b->cxx.end(), {"-nostdinc++", "-isystem", headers + "/" + named, "-isystem", headers});
        if (!source.empty()) b->cxx.insert(b->cxx.end(), {"-isystem", parent_of(source) + "/libstdc++-v3/libsupc++"});
    }
    return true;
}

}  // namespace

std::vector<CompilerBuild> compiler_builds(const std::vector<std::string>& folders, const std::string& root) {
    std::vector<CompilerBuild> out;
    for (const std::string& f : folders) {
        std::string dir = from_tilde(f);
        if (dir.empty() || (!dir.starts_with('/') && root.empty())) continue;
        dir = full_path(dir.starts_with('/') ? dir : root + "/" + dir);
        while (dir.size() > 1 && dir.ends_with('/')) dir.pop_back();
        if (std::ranges::find(out, dir, &CompilerBuild::dir) != out.end()) continue;
        CompilerBuild b;
        b.dir = dir, b.name = build_name(dir);
        const std::string bin = dir + "/bin";
        auto there = [&](const char* name) { return fs_kind(bin + "/" + name) == 1; };
        if (gcc_built(dir + "/gcc", &b) || gcc_built(dir, &b)) {
        } else if (there("clang") || there("clang++") || there("llc") || there("opt") || there("llvm-mca") || there("mlir-opt")) {
            b.llvm = true, b.bin = bin;
            if (there("clang")) b.cc = {bin + "/clang"};
            if (there("clang++")) b.cxx = {bin + "/clang++"};
            else if (there("clang")) b.cxx = {bin + "/clang", "--driver-mode=g++"};
            std::string cache;
            (void)fs_read(dir + "/CMakeCache.txt", &cache, 4u << 20);  // (none where it is installed)
            for (const char* key : {"LLVM_TARGETS_TO_BUILD", "LLVM_EXPERIMENTAL_TARGETS_TO_BUILD"}) {
                std::string one;
                for (const char c : value_of(cache, key) + ";") {
                    if (c != ';') one += c;
                    else if (!one.empty()) b.backends.push_back(std::exchange(one, {}));
                }
            }
        } else {
            // (One installed may have its version after its name alone: the newest.)
            const auto gcc = [&](const std::string& name) {
                if (there(name.c_str())) return bin + "/" + name;
                for (int v = 30; v >= 9; --v)
                    if (const std::string with = name + "-" + std::to_string(v); there(with.c_str())) return bin + "/" + with;
                return std::string();
            };
            if (const std::string c = gcc("gcc"); !c.empty()) b.cc = {c};
            if (const std::string c = gcc("g++"); !c.empty()) b.cxx = {c};
            if (b.cc.empty() && b.cxx.empty()) continue;
        }
        out.push_back(std::move(b));
    }
    return out;
}

OwnCompilers own_compilers(const std::vector<CompilerBuild>& builds, const std::vector<std::string>& command) {
    OwnCompilers own;
    for (const CompilerBuild& b : builds)
        if (!b.bin.empty()) own.bins.push_back(b.bin);
    const Family family = command.empty() ? Family::kOther : family_of(command[0]);
    if (family == Family::kOther) return own;
    const std::string target = compile_target(command);
    const bool cxx = compiler_name(command[0]).cxx, here = this_machine(target);
    bool first = false;
    for (const CompilerBuild& b : builds) {
        OwnCompiler o{cxx ? b.cxx : b.cc, b.name, b.llvm};
        if (o.words.empty()) continue;
        if (b.llvm ? !makes_code_for(b, here ? std::string(kHostArch) : arch_of(target)) : b.target.empty() ? !here : plain_target(b.target) != plain_target(target)) continue;
        if (b.llvm && here) with_sdk(&o.words);
        if (b.llvm && !target.empty()) o.words.push_back("--target=" + target);
        o.first = !first && (!b.llvm || here || family == Family::kClang);
        first |= o.first;
        own.all.push_back(std::move(o));
    }
    if (first) own.was = command;
    return own;
}

OwnCompilers every_own_compiler(const std::vector<CompilerBuild>& builds) {
    OwnCompilers own;
    for (const CompilerBuild& b : builds)
        for (const std::vector<std::string>& c : {b.cxx, b.cc}) {
            if (c.empty() || own.has(c[0])) continue;
            OwnCompiler o{c, b.name, b.llvm};
            if (b.llvm) with_sdk(&o.words);
            own.all.push_back(std::move(o));
        }
    return own;
}

std::vector<std::string> own_command(const OwnCompiler& own, const std::vector<std::string>& command) {
    std::vector<std::string> out = own.words;
    if (command.empty()) return out;
    const bool same = family_of(command[0]) == (own.clang ? Family::kClang : Family::kGcc);
    std::vector<std::string> options = same ? std::vector<std::string>(command.begin() + 1, command.end()) : portable_options(command);
    // (What the file's own options say already is not said twice.)
    if (std::ranges::any_of(options, [](const std::string& o) { return o == "-target" || o.starts_with("--target="); })) std::erase_if(out, [](const std::string& o) { return o.starts_with("--target="); });
    if (std::ranges::any_of(options, [](const std::string& o) { return o == "-isysroot" || o.starts_with("--sysroot"); }))
        if (const auto at = std::ranges::find(out, std::string("-isysroot")); at != out.end()) out.erase(at, at + 2);
    out.insert(out.end(), std::make_move_iterator(options.begin()), std::make_move_iterator(options.end()));
    return out;
}

// ---------------------------------------------------------------- what is said of them (ir.hpp)

std::string options_line(const std::vector<std::string>& options) {
    std::string out;
    for (const std::string& o : options) out += (out.empty() ? "" : " ") + o;
    return out;
}

std::string OwnCompilers::tool(const std::string& program) const {
    for (const std::string& bin : bins)
        if (const std::string at = bin + "/" + program; fs_kind(at) == 1) return at;
    return {};
}

bool OwnCompilers::has(const std::string& program) const {
    return std::ranges::any_of(all, [&](const OwnCompiler& o) { return o.words[0] == program; }) || std::ranges::any_of(bins, [&](const std::string& bin) { return parent_of(program) == bin; });
}

std::string OwnCompilers::called(const std::string& program) const {
    std::string name(path_base(program));
    if (!has(program)) return name;
    if (name == "xgcc" || name == "xg++") name.erase(0, 1);  // (GCC's own, before it is installed)
    for (const OwnCompiler& o : all)
        if (o.words[0] == program) return o.name + "'s " + name;
    return build_name(parent_of(parent_of(program))) + "'s " + name;
}

std::string FileCompile::note(const std::string& program) const {
    const std::string out = own.has(program) ? own.called(program) : std::string(), options = options_line(extra);
    return out + (out.empty() || options.empty() ? "" : ", ") + options;
}

}  // namespace blit
