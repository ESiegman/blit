// (pgo.hpp)
#include "pgo.hpp"
#include "fsio.hpp"
#include "shell.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::ranges::sort(v);
    return v.size() % 2 ? v[v.size() / 2] : (v[v.size() / 2 - 1] + v[v.size() / 2]) / 2;
}

std::string ms(double ns) {
    char b[32];
    std::snprintf(b, sizeof b, ns >= 1e9 ? "%.2f s" : "%.1f ms", ns >= 1e9 ? ns / 1e9 : ns / 1e6);
    return b;
}

}  // namespace

std::string cmake_cache_get(std::string_view cache, std::string_view key) {
    for (size_t at = 0; at < cache.size();) {
        size_t nl = cache.find('\n', at);
        if (nl == std::string_view::npos) nl = cache.size();
        std::string_view l = cache.substr(at, nl - at);
        at = nl + 1;
        if (!l.starts_with(key) || l.size() <= key.size() || (l[key.size()] != ':' && l[key.size()] != '=')) continue;
        const size_t eq = l.find('=');
        if (eq == std::string_view::npos) continue;
        l = l.substr(eq + 1);
        while (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        return std::string(l);
    }
    return {};
}

std::string cmake_folder_of(const std::string& program, std::string* cache) {
    cache->clear();
    for (size_t slash = program.rfind('/'); slash != std::string::npos && slash != 0; slash = program.rfind('/', slash - 1))
        if (const std::string dir = program.substr(0, slash); fs_read(dir + "/CMakeCache.txt", cache, 4u << 20) && !cache->empty()) return dir;
    cache->clear();
    return {};
}

std::string pgo_script(const PgoPlan& p) {
    const std::string O = sh_quote(p.out);
    std::string s = "set -e\ncd " + sh_quote(p.source) + "\nO=" + O + "\nrm -rf \"$O\" && mkdir -p \"$O/prof\"\n";
    s += "CXX=" + sh_quote(p.cxx.empty() ? "c++" : p.cxx) + "\nCC=" + sh_quote(p.cc.empty() ? "cc" : p.cc) + "\n";
    s += "if \"$CXX\" --version 2>&1 | grep -qi clang; then K=clang; else K=gcc; fi\n";
    s += "echo \"compiler: $K ($CXX)\" > \"$O/about.txt\"\n";
    // (Linux, and llvm-bolt here: relocations kept in the binary, as BOLT wants them.)
    s += std::string("BOLT=") + (p.bolt ? "1" : "0") + "\n";
    s += "[ \"$BOLT\" = 1 ] && { [ \"$(uname -s)\" = Linux ] && command -v llvm-bolt >/dev/null 2>&1 || BOLT=0; }\n";
    s += "[ \"$BOLT\" = 1 ] && LD='-Wl,--emit-relocs' || LD=\n";
    s += "cfg() {\n  cmake -S . -B \"$O/$1\"" + (p.generator.empty() ? std::string() : " -G " + sh_quote(p.generator)) +
         " -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=\"$CXX\" -DCMAKE_C_COMPILER=\"$CC\" \"-DCMAKE_CXX_FLAGS=$2\" \"-DCMAKE_C_FLAGS=$2\" \"-DCMAKE_EXE_LINKER_FLAGS=$3\" >/dev/null\n"
         "  cmake --build \"$O/$1\" -j" + (p.target.empty() ? std::string() : " --target " + sh_quote(p.target)) + "\n}\n";
    s += "now() { perl -MTime::HiRes=time -e 'printf \"%.0f\\n\", time*1e9'; }\n";
    s += "go() { (cd " + sh_quote(p.cwd.empty() ? p.source : p.cwd) + " && \"$@\" " + p.args + " >/dev/null); }\n";
    s += "timed() { for i in $(seq " + std::to_string(std::max(1, p.runs)) + "); do a=$(now); go \"$O/$1/\"" + sh_quote(p.program) + "; b=$(now); echo \"$1 $((b-a))\" >> \"$O/times.txt\"; done; }\n";
    s += "echo '== baseline (Release)'\ncfg base '' \"$LD\"\n";
    s += "echo '== instrumented (-fprofile-generate)'\ncfg pgo \"\\\"-fprofile-generate=$O/prof\\\"\" \"$LD\"\n";  // (quoted in the flags too: a path with a space)
    s += "echo '== training run'\ngo \"$O/pgo/\"" + sh_quote(p.program) + "\n";
    // (GCC's .gcda are found where the instrumented objects were: the same build folder, built again.)
    // (The compiler's own llvm-profdata, whose version reads its profiles; else the PATH's, else Xcode's.)
    s += "if [ $K = clang ]; then\n  PROFDATA=$(command -v \"$(\"$CXX\" -print-prog-name=llvm-profdata 2>/dev/null)\" || command -v llvm-profdata || xcrun -f llvm-profdata 2>/dev/null || echo llvm-profdata)\n"
         "  \"$PROFDATA\" merge -o \"$O/merged.profdata\" \"$O\"/prof/*.profraw\n  USE=\"\\\"-fprofile-use=$O/merged.profdata\\\" -Wno-profile-instr-unprofiled\"\n"
         "else\n  USE=\"\\\"-fprofile-use=$O/prof\\\" -fprofile-partial-training -Wno-missing-profile\"\nfi\n";
    s += "echo '== optimized with the profile (-fprofile-use)'\ncfg pgo \"$USE\" \"$LD\"\n";
    s += "if [ \"$BOLT\" = 1 ]; then\n  echo '== BOLT: instrumented, run, laid out'\n  mkdir -p \"$O/bolt\"\n"
         "  llvm-bolt \"$O/pgo/\"" + sh_quote(p.program) + " -instrument -o \"$O/bolt.inst\" --instrumentation-file=\"$O/bolt.fdata\" >/dev/null\n"
         "  go \"$O/bolt.inst\"\n"
         "  llvm-bolt \"$O/pgo/\"" + sh_quote(p.program) + " -o \"$O/bolt/\"" + sh_quote(p.program.substr(p.program.rfind('/') == std::string::npos ? 0 : p.program.rfind('/') + 1)) +
         " -data=\"$O/bolt.fdata\" -reorder-blocks=ext-tsp -reorder-functions=cdsort -split-functions -split-all-cold >/dev/null\nfi\n";
    s += "echo '== timing (" + std::to_string(std::max(1, p.runs)) + " runs each)'\ntimed base\ntimed pgo\n";
    s += "[ \"$BOLT\" = 1 ] && { b=" + sh_quote(p.program.substr(p.program.rfind('/') == std::string::npos ? 0 : p.program.rfind('/') + 1)) +
         "; for i in $(seq " + std::to_string(std::max(1, p.runs)) + "); do a=$(now); go \"$O/bolt/$b\"; c=$(now); echo \"bolt $((c-a))\" >> \"$O/times.txt\"; done; }\n";
    s += "echo '== done'\n";
    return s;
}

std::map<std::string, std::vector<double>> pgo_times(std::string_view text) {
    std::map<std::string, std::vector<double>> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        const size_t sp = l.find(' ');
        if (sp == std::string_view::npos) continue;
        out[std::string(l.substr(0, sp))].push_back(std::atof(std::string(l.substr(sp + 1)).c_str()));
    }
    return out;
}

std::string pgo_markdown(const std::map<std::string, std::vector<double>>& times, const PgoPlan& p, std::string_view compiler) {
    std::string md = "# Profile-guided optimization: " + p.program + "\n\n";
    md += "Trained and timed on `" + p.program + (p.args.empty() ? "" : " " + p.args) + "`" + (compiler.empty() ? "" : ", built by " + std::string(compiler)) + ". The median of " +
          std::to_string(std::max(1, p.runs)) + " runs each.\n\n";
    const auto base = times.find("base");
    if (base == times.end() || base->second.empty()) return md + "No times were written: the build or the runs failed (the terminal has why).\n";
    const double b = median(base->second);
    md += "| Build | Time | Against the baseline |\n|---|---:|---:|\n";
    const std::pair<const char*, const char*> rows[] = {{"base", "Release (the baseline)"}, {"pgo", "With the profile (PGO)"}, {"bolt", "PGO, then BOLT"}};
    for (const auto& [key, label] : rows) {
        const auto it = times.find(key);
        if (it == times.end() || it->second.empty()) continue;
        const double m = median(it->second);
        char vs[48];
        if (std::string_view(key) == "base") std::snprintf(vs, sizeof vs, "\xE2\x80\x94");
        else std::snprintf(vs, sizeof vs, "%+.1f%% (%.2fx)", (b - m) / b * 100, m > 0 ? b / m : 0);
        md += "| " + std::string(label) + " | " + ms(m) + " | " + vs + " |\n";
    }
    md += "\nA plus is faster. The builds are in " + p.out + " (base, pgo" + (times.contains("bolt") ? ", bolt" : "") +
          "); a short or noisy workload says little, and the profile is only as good as the training run is like real use.\n";
    return md;
}

}  // namespace blit
