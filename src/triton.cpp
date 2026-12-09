#include "triton.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cstdlib>

#include "fsio.hpp"
#include "json.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

std::string leaf(const std::string& p) { return p.substr(p.find_last_of('/') + 1); }

int num_or(const json::Value& v) {
    if (!v.exists()) return -1;
    const std::string_view s = v.str();
    if (!s.empty()) return std::atoi(std::string(s).c_str());
    return static_cast<int>(v.number());
}

}  // namespace

bool triton_read_kernel(std::string_view json_text, std::string_view assembly, TritonKernel* out) {
    json::Doc doc;
    if (!doc.parse(std::string(json_text))) return false;
    const json::Value r = doc.root();
    if (!r.is_object() || !r["name"].exists() || !r["num_warps"].exists()) return false;
    TritonKernel k;
    k.name = std::string(r["name"].str());
    k.warps = num_or(r["num_warps"]);
    k.stages = num_or(r["num_stages"]);
    k.shared = num_or(r["shared"]);
    const json::Value target = r["target"];
    if (target.is_object()) {
        k.backend = std::string(target["backend"].str());
        const json::Value arch = target["arch"];
        k.arch = !arch.str().empty() ? std::string(arch.str()) : arch.exists() ? std::to_string(static_cast<long long>(arch.number())) : std::string();
        k.warp_size = num_or(target["warp_size"]);
    }
    // (The Python file: the assembly's first .file that names a .py; its line, the first .loc in it.)
    int file = -1;
    for (size_t at = 0; at < assembly.size();) {
        size_t nl = assembly.find('\n', at);
        if (nl == std::string_view::npos) nl = assembly.size();
        const std::string_view t = trim(assembly.substr(at, nl - at));
        at = nl + 1;
        if (file < 0 && t.starts_with(".file")) {
            std::vector<std::string> parts;
            for (size_t q = 0; (q = t.find('"', q)) != std::string_view::npos;) {
                const size_t e = t.find('"', q + 1);
                if (e == std::string_view::npos) break;
                parts.emplace_back(t.substr(q + 1, e - q - 1));
                q = e + 1;
            }
            if (parts.empty() || !parts.back().ends_with(".py")) continue;
            k.source = parts.size() >= 2 && !parts[1].starts_with('/') ? parts[0] + "/" + parts[1] : parts.back();
            file = std::atoi(std::string(trim(t.substr(5))).c_str());
        } else if (file >= 0 && t.starts_with(".loc")) {
            const std::string_view rest = trim(t.substr(4));
            if (std::atoi(std::string(rest).c_str()) != file) continue;
            const size_t sp = rest.find_first_of(" \t");
            const int line = sp == std::string_view::npos ? 0 : std::atoi(std::string(trim(rest.substr(sp))).c_str());
            if (line > 0) {
                k.line = static_cast<u32>(line);
                break;
            }
        }
    }
    *out = std::move(k);
    return true;
}

std::string triton_cache_dir() {
    if (const char* d = std::getenv("TRITON_CACHE_DIR"); d && *d) return d;
    const char* home = std::getenv("HOME");
    return std::string(home ? home : "") + "/.triton/cache";
}

std::vector<TritonKernel> triton_kernels(const std::string& cache, size_t most) {
    std::vector<TritonKernel> out;
    for (const FsEntry& e : fs_list(cache)) {
        if (!e.dir) continue;
        const std::string dir = cache + "/" + e.name;
        for (const FsEntry& f : fs_list(dir)) {
            if (f.dir || !f.name.ends_with(".json") || f.name.starts_with("__grp__")) continue;
            const std::string stem = dir + "/" + f.name.substr(0, f.name.size() - 5);
            std::string js, as;
            if (!fs_read(dir + "/" + f.name, &js, 4u << 20)) continue;
            std::string asm_path = stem + ".amdgcn";
            if (!fs_read(asm_path, &as, 32u << 20)) {
                asm_path = stem + ".ptx";
                if (!fs_read(asm_path, &as, 32u << 20)) asm_path.clear(), as.clear();
            }
            TritonKernel k;
            if (!triton_read_kernel(js, as, &k)) continue;
            k.assembly = asm_path;
            struct stat st{};
            if (::stat((dir + "/" + f.name).c_str(), &st) == 0) k.when = static_cast<i64>(st.st_mtime);
            out.push_back(std::move(k));
        }
    }
    std::ranges::stable_sort(out, [](const TritonKernel& a, const TritonKernel& b) { return a.when > b.when; });
    if (out.size() > most) out.resize(most);
    return out;
}

std::string triton_label(const TritonKernel& k) {
    std::string s = k.name;
    if (!k.arch.empty()) s += " \xC2\xB7 " + k.arch;
    if (!k.source.empty()) s += " \xC2\xB7 " + leaf(k.source) + (k.line ? ":" + std::to_string(k.line) : std::string());
    if (k.warps > 0) s += " \xC2\xB7 " + std::to_string(k.warps) + (k.warps == 1 ? " warp" : " warps");
    if (k.assembly.empty()) s += " (no assembly kept)";
    return s;
}

}  // namespace blit
