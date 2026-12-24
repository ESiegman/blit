#include "triton.hpp"

#include <algorithm>
#include <cstdlib>

#include "gpucode.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

int num_or(const json::Value& v) {
    if (!v.exists()) return -1;
    const std::string_view s = v.str();
    if (!s.empty()) return std::atoi(std::string(s).c_str());
    return static_cast<int>(v.number());
}

template <typename F>
void each_line(std::string_view text, F f) {
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        f(text.substr(at, nl - at));
        at = nl + 1;
    }
}

struct Place {
    std::string file;
    u32 line = 0;
};

// The first place a location says, in the text from where it starts: a file's
// own ("/x/add.py":28:1), or that of the alias it goes by (loc("x"(#loc3))).
Place mlir_place(std::string_view at, const std::map<std::string_view, std::string_view>& aliases, int deep = 0) {
    for (size_t i = 0; i < at.size(); ++i) {
        if (at[i] == '"') {
            const size_t end = at.find('"', i + 1);
            if (end == std::string_view::npos) return {};
            if (end + 1 < at.size() && at[end + 1] == ':') {
                const int n = std::atoi(std::string(at.substr(end + 2, 10)).c_str());
                if (n > 0) return {std::string(at.substr(i + 1, end - i - 1)), static_cast<u32>(n)};
            }
            i = end;
        } else if (at[i] == '#') {
            const size_t end = std::min(at.find_first_of(" )],", i), at.size());
            if (const auto a = aliases.find(at.substr(i, end - i)); a != aliases.end() && deep < 16)
                if (Place p = mlir_place(a->second, aliases, deep + 1); p.line) return p;
            i = end;
        }
    }
    return {};
}

// Where a kernel is defined, as an IR says it: at the first location after
// its name (its first argument's, which is the function's own).
Place mlir_kernel(std::string_view text, const std::string& name) {
    std::map<std::string_view, std::string_view> aliases;
    std::string_view head;
    const std::string called = "@" + name + "(";
    each_line(text, [&](std::string_view l) {
        if (l.starts_with("#loc")) {
            if (const size_t eq = l.find(" = "); eq != std::string_view::npos) aliases.emplace(l.substr(0, eq), l.substr(eq + 3));
        } else if (head.empty() && l.find("func") < l.find(called) && l.find(called) != std::string_view::npos) {
            head = l.substr(l.find(called) + called.size());
        }
    });
    const size_t loc = head.find("loc(");
    return loc == std::string_view::npos ? Place{} : mlir_place(head.substr(loc), aliases);
}

// As an assembly says it: in its first .file that names a .py (which may
// come after the code), the line of the first .loc of that.
Place assembly_kernel(std::string_view text) {
    Place p;
    int file = -1;
    each_line(text, [&](std::string_view l) {
        l = trim(l);
        if (file >= 0 || !l.starts_with(".file")) return;
        std::vector<std::string> parts;
        for (size_t q = 0; (q = l.find('"', q)) != std::string_view::npos;) {
            const size_t e = l.find('"', q + 1);
            if (e == std::string_view::npos) break;
            parts.emplace_back(l.substr(q + 1, e - q - 1));
            q = e + 1;
        }
        if (parts.empty() || !(parts.size() > 1 ? parts[1] : parts[0]).ends_with(".py")) return;
        p.file = parts.size() > 1 && !parts[1].starts_with('/') ? parts[0] + "/" + parts[1] : parts.size() > 1 ? parts[1] : parts[0];
        file = std::atoi(std::string(trim(l.substr(5))).c_str());
    });
    if (file < 0) return {};
    each_line(text, [&](std::string_view l) {
        l = trim(l);
        if (p.line || !l.starts_with(".loc")) return;
        const std::string_view rest = trim(l.substr(4));
        if (std::atoi(std::string(rest).c_str()) != file) return;
        const size_t sp = rest.find_first_of(" \t");
        if (sp != std::string_view::npos) p.line = static_cast<u32>(std::max(0, std::atoi(std::string(trim(rest.substr(sp))).c_str())));
    });
    return p;
}

constexpr TritonStage kStages[] = {
    // (As the frontend wrote it, before any pass: Triton's own language's, or Gluon's.)
    {"source", "IR as written", "mlir", "", 0, false, TritonStage::kMlir},
    {"ttir", "Triton IR", "mlir", "", 0, false, TritonStage::kMlir},
    {"glir", "Gluon IR", "mlir", "", 0, false, TritonStage::kMlir},
    {"ttgir", "TritonGPU IR", "mlir", "", 0, false, TritonStage::kMlir},
    {"llir", "LLVM IR", "llvm-ir", ""},
    {"ptx", "PTX", "", "NVIDIA", 1, false, TritonStage::kAssembly},
    {"cubin", "SASS", "", "NVIDIA", 0, true},
    {"amdgcn", "ISA", "", "AMD", 0, false, TritonStage::kAssembly},
    {"hsaco", "Linked ISA", "", "AMD", 0, true},
    {"spv", "SPIR-V", "", "SPIR-V", 0, true},
};

}  // namespace

std::span<const TritonStage> triton_stages() { return kStages; }

int TritonKernel::code() const {
    int binary = -1;
    for (size_t i = 0; i < kept.size(); ++i) {
        const TritonStage& s = kStages[kept[i].stage];
        if (s.gpu.empty()) continue;
        if (!s.binary) return static_cast<int>(i);
        if (binary < 0) binary = static_cast<int>(i);
    }
    return binary;
}

int TritonKernel::first_ir() const {
    for (size_t i = 0; i < kept.size(); ++i)
        if (!kStages[kept[i].stage].ir.empty()) return static_cast<int>(i);
    return -1;
}

bool triton_read_kernel(std::string_view json_text, std::string_view places, TritonKernel* out) {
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
    // (The libraries it was linked with are Triton's own: ".../triton/backends/nvidia/lib/libdevice.10.bc", its tools in the bin beside them.)
    for (const json::Value lib : r["extern_libs"]) {
        const std::string_view path = lib.at(1).str();
        if (const size_t at = path.rfind("/lib/"); k.tools.empty() && at != std::string_view::npos && path.substr(0, at).find("/backends/") != std::string_view::npos) k.tools = std::string(path.substr(0, at)) + "/bin";
    }
    Place p = mlir_kernel(places, k.name);
    if (!p.line) p = assembly_kernel(places);
    k.source = std::move(p.file);
    k.line = p.line;
    *out = std::move(k);
    return true;
}

// What it writes, a line at a time: "cache DIR"; for each kernel "kernel
// FOLDER/NAME", its metadata's lines ("j ..."), each stage kept ("stage
// ENDING") and, until one of them has said where the kernel is written, the
// lines of it that do ("p ...").
std::string triton_list_script(size_t most) {
    std::string ends;
    for (const TritonStage& s : kStages) ends += (ends.empty() ? "" : " ") + std::string(s.ending) + (s.lines == TritonStage::kMlir ? ":m" : s.lines == TritonStage::kAssembly ? ":a" : ":-");
    return R"sh(d=${TRITON_CACHE_DIR:-$HOME/.triton/cache}
echo "cache $d"
cd "$d" 2> /dev/null || exit 0
find . -name '*.json' ! -name '__grp__*' -exec ls -t {} + 2> /dev/null | head -n )sh" +
           std::to_string(most) + R"sh( | LC_ALL=C awk -v ends=')sh" + ends + R"sh(' '
BEGIN { n = split(ends, end, " ") }
{
    stem = substr($0, 3, length($0) - 7)
    print "kernel " stem
    while ((getline l < $0) > 0) print "j " l
    close($0)
    name = stem
    sub(/.*\//, "", name)
    said = 0
    for (i = 1; i <= n; i++) {
        split(end[i], e, ":")
        f = "./" stem "." e[1]
        if ((getline l < f) > 0) {
            print "stage " e[1]
            if (!said && e[2] == "m") {
                do {
                    if (l ~ /^#loc/) print "p " l
                    else if (index(l, "@" name "(")) { print "p " l; if (index(l, "loc(")) said = 1 }
                } while ((getline l < f) > 0)
            } else if (!said && e[2] == "a") {
                locs = 0
                do {
                    if (l ~ /^[ \t]*\.file[ \t]/ || (l ~ /^[ \t]*\.loc[ \t]/ && locs++ < 100)) print "p " l
                } while ((getline l < f) > 0)
                said = 1
            }
        }
        close(f)
    }
}'
)sh";
}

TritonCache triton_list_read(std::string_view text) {
    TritonCache c;
    std::string stem, json, places;
    std::vector<TritonKernel::Kept> kept;
    auto done = [&] {
        TritonKernel k;
        if (!stem.empty() && triton_read_kernel(json, places, &k)) {
            k.kept = std::move(kept);
            k.json = c.dir + "/" + stem + ".json";
            c.kernels.push_back(std::move(k));
        }
        stem.clear(), json.clear(), places.clear(), kept.clear();
    };
    each_line(text, [&](std::string_view l) {
        if (l.starts_with("j ")) {
            json.append(l.substr(2)) += '\n';
        } else if (l.starts_with("p ")) {
            places.append(l.substr(2)) += '\n';
        } else if (l.starts_with("stage ")) {
            const auto s = std::ranges::find(kStages, l.substr(6), &TritonStage::ending);
            if (s != std::end(kStages)) kept.push_back({static_cast<size_t>(s - kStages), c.dir + "/" + stem + "." + std::string(s->ending)});
        } else if (l.starts_with("kernel ")) {
            done();
            stem = l.substr(7);
        } else if (l.starts_with("cache ") && c.dir.empty()) {
            c.dir = l.substr(6);
        }
    });
    done();
    return c;
}

std::map<std::string, std::pair<std::string, u32>> triton_places(const TritonCache& cache) {
    std::map<std::string, std::pair<std::string, u32>> out;
    for (const TritonKernel& k : cache.kernels) {
        if (k.source.empty() || !k.line) continue;
        const std::pair<std::string, u32> here{k.source, k.line};
        // (The newest is first; its file edited since, an older one's line is another: the newest's holds.)
        if (const auto [it, fresh] = out.try_emplace(k.name, here); !fresh && it->second.first != here.first) it->second = {};
    }
    std::erase_if(out, [](const auto& k) { return k.second.first.empty(); });
    return out;
}

std::vector<std::string> triton_stage_command(const TritonKernel& k, size_t stage) {
    const TritonKernel::Kept& f = k.kept[stage];
    const TritonStage& s = kStages[f.stage];
    if (!s.binary) return {"cat", f.path};
    std::vector<std::string> argv{"sh", "-c", "PATH=\"${PATH:-/usr/bin:/bin}${1:+:$1}\"; export PATH; shift; exec \"$@\"", "sh", k.tools};
    for (std::string& w : gpu_program_command(f.path, k.arch, s.form)) argv.push_back(std::move(w));
    return argv;
}

std::string triton_stage_title(const TritonKernel& k, size_t stage) {
    const std::string target = triton_target(k);
    return std::string(kStages[k.kept[stage].stage].name) + ": " + k.name + " (" + (target.empty() ? "" : target + ", ") + std::to_string(stage + 1) + " of " + std::to_string(k.kept.size()) + ")";
}

std::string triton_target(const TritonKernel& k) {
    // (A number alone says nothing: "cuda 90".)
    const bool number = !k.arch.empty() && k.arch.find_first_not_of("0123456789.") == std::string::npos;
    return number || k.arch.empty() ? k.backend + (k.arch.empty() || k.backend.empty() ? "" : " ") + k.arch : k.arch;
}

std::string triton_label(const TritonKernel& k) {
    std::string s = k.name;
    if (const std::string t = triton_target(k); !t.empty()) s += " \xC2\xB7 " + t;
    if (!k.source.empty()) s += " \xC2\xB7 " + std::string(path_base(k.source)) + (k.line ? ":" + std::to_string(k.line) : std::string());
    if (k.warps > 0) s += " \xC2\xB7 " + std::to_string(k.warps) + (k.warps == 1 ? " warp" : " warps");
    if (k.kept.empty()) s += " (nothing kept of its compile)";
    return s;
}

}  // namespace blit
