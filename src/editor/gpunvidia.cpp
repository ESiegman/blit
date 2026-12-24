// NVIDIA's GPU code (gpucode.hpp's adapter): a CUDA file's, by its own
// command. SASS, what the GPU runs, is a cubin (nvcc -cubin, or Clang's
// device-only compile) read by nvdisasm; PTX, what the driver compiles it
// from, the compiler writes itself. A program's is taken out by cuobjdump.
//
// What a kernel takes is in ptxas's remarks ("Used 22 registers, ..."), in
// cuobjdump's -res-usage, and as far as a PTX says it, in its declarations
// (its registers there are virtual: ptxas gives out the real ones).
#include <algorithm>
#include <charconv>
#include <set>
#include <span>

#include "gpucode.hpp"
#include "gpuflow.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

enum Form : size_t { kSass = 0, kPtx = 1 };

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

template <typename F>
void each_line(std::string_view text, F f) {
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        f(text.substr(at, nl - at));
        at = nl + 1;
    }
}

i64 number(std::string_view s, i64 none = -1) {
    s = trim(s);
    i64 n = none;
    std::from_chars(s.data(), s.data() + s.size(), n);
    return n;
}

// The text between the first `open` and the next `close` after it.
std::string_view between(std::string_view s, char open, char close) {
    const size_t a = s.find(open), b = a == std::string_view::npos ? a : s.find(close, a + 1);
    return b == std::string_view::npos ? std::string_view() : s.substr(a + 1, b - a - 1);
}

const std::vector<CountShown> kCounts = {
    {"registers", "{regs}"},
    {"uniform", "{uregs}", CountShown::kNotZero},
    {"virtual registers", "{vregs}"},
    {"shared", "{shared:b}", CountShown::kNotZero},
    {"stack", "{stack:b}", CountShown::kNotZero},
    {"local", "{local:b}", CountShown::kNotZero},
    {"spilled", "{spill_out:b} out, {spill_in:b} in", CountShown::kNotZero | CountShown::kWarn},
    {"barriers", "{barriers}", CountShown::kNotZero},
    {"constants", "{constants:b}", CountShown::kNotZero},
};

KernelResources& kernel(std::vector<KernelResources>* res, std::string_view name) {
    const auto it = std::ranges::find(*res, name, &KernelResources::name);
    if (it != res->end()) return *it;
    KernelResources& r = res->emplace_back();
    r.name = name, r.shown = &kCounts;
    return r;
}

// ---------------------------------------------------------------- the command

bool is_arch(std::string_view a) { return a.starts_with("sm_") || a.starts_with("compute_") || a == "native"; }

std::string_view base_name(std::string_view p) { return p.substr(p.find_last_of('/') + 1); }

bool is_clang(const std::vector<std::string>& argv) { return !argv.empty() && base_name(argv[0]).find("clang") != std::string_view::npos; }

bool cuda_command(const std::vector<std::string>& argv) {
    if (argv.empty()) return false;
    if (base_name(argv[0]).starts_with("nvcc")) return true;
    for (size_t i = 1; i < argv.size(); ++i) {
        const std::string_view w = argv[i];
        if (w == "-xcuda" || w == "-xcu" || w == "--language=cu") return true;
        if ((w == "-x" || w == "--language") && i + 1 < argv.size() && (argv[i + 1] == "cu" || argv[i + 1] == "cuda")) return true;
        if ((w.starts_with("--offload-arch=") || w.starts_with("--cuda-gpu-arch=")) && w.find("sm_") != std::string_view::npos) return true;
    }
    return false;
}

// The options that say what a command compiles for, each with its value
// after it or behind a "=".
constexpr std::string_view kNvccArch[] = {"-arch", "--gpu-architecture", "-code", "--gpu-code", "-gencode", "--generate-code"};
constexpr std::string_view kClangArch[] = {"--offload-arch", "--no-offload-arch", "--cuda-gpu-arch", "--no-cuda-gpu-arch"};

// The architectures in an option's value: "sm_80,sm_90", "arch=compute_80,code=[sm_80,compute_80]".
void archs_in(std::string_view value, std::vector<std::string>* sm, std::vector<std::string>* compute) {
    for (size_t at = 0; at < value.size();) {
        const size_t end = std::min(value.find_first_of(",=[]\"' ", at), value.size());
        const std::string_view w = value.substr(at, end - at);
        std::vector<std::string>* const into = w.starts_with("sm_") ? sm : w.starts_with("compute_") ? compute : nullptr;
        if (into && std::ranges::find(*into, w) == into->end()) into->emplace_back(w);
        at = end + 1;
    }
}

// Its command without those options, nor those a cubin or a PTX alone can't be made with; what they named in *archs.
std::vector<std::string> device_words(const std::vector<std::string>& argv, bool clang, std::vector<std::string>* archs) {
    std::vector<std::string> out, sm, compute;
    for (size_t i = 0; i < argv.size(); ++i) {
        const std::string& w = argv[i];
        bool taken = false;
        for (const std::string_view o : clang ? std::span<const std::string_view>(kClangArch) : std::span<const std::string_view>(kNvccArch)) {
            if (w == o && i + 1 < argv.size()) archs_in(argv[++i], &sm, &compute), taken = true;
            else if (w.starts_with(o) && w.size() > o.size() && w[o.size()] == '=') archs_in(std::string_view(w).substr(o.size() + 1), &sm, &compute), taken = true;
            if (taken) break;
        }
        // (Whole-program optimization is the link's; a cubin of it can't be asked for.)
        if (taken || w == "-S" || w == "-dlto" || w == "--dlink-time-opt" || w == "--cuda-host-only" || w == "--offload-host-only") continue;
        out.push_back(w);
    }
    // (One named only by its virtual architecture runs on the GPU of that name.)
    if (sm.empty())
        for (const std::string& c : compute) sm.push_back("sm_" + c.substr(sizeof "compute_" - 1));
    *archs = sm;
    return out;
}

// The cubin the words after it write, read by nvdisasm: with the calls each
// line was inlined at, else (an older one's) its line, else neither.
constexpr const char* kDisassembled = R"sh(command -v "$1" > /dev/null || exit 127
command -v nvdisasm > /dev/null || { echo 'blit-gpu-missing: nvdisasm' >&2; exit 127; }
d=$(mktemp -d) || exit 1
trap 'rm -rf "$d"' EXIT
"$@" -o "$d/k.cubin" || exit $?
nvdisasm -c -gi "$d/k.cubin" 2> /dev/null || nvdisasm -c -g "$d/k.cubin" 2> /dev/null || nvdisasm -c "$d/k.cubin"
)sh";

GpuMake nv_make(const GpuAsk& ask) {
    GpuMake m;
    const bool clang = is_clang(ask.argv);
    std::vector<std::string> argv = compile_view_command(ask.argv.empty() ? std::vector<std::string>{"nvcc", ask.file} : ask.argv, AsmKind::kIr);
    argv = device_words(argv, clang, &m.archs);
    m.arch = !ask.arch.empty() ? ask.arch : m.archs.empty() ? std::string() : m.archs.front();
    std::vector<std::string> add;
    if (clang) {
        add = {"--cuda-device-only", "-g"};
        if (ask.form == kPtx) add.insert(add.end(), {"-S", "-o", "-"});
        else add.insert(add.end(), {"-c", "-Xcuda-ptxas", "-v"});
        if (!m.arch.empty()) add.push_back("--cuda-gpu-arch=" + m.arch);
    } else {
        add = {"-lineinfo"};
        if (ask.form == kPtx) add.insert(add.end(), {"-ptx", "-o", "-"});
        else add.insert(add.end(), {"-cubin", "-res-usage"});
        if (!m.arch.empty()) add.push_back("-arch=" + m.arch);
    }
    argv.insert(argv.begin() + 1, add.begin(), add.end());
    argv.insert(argv.end() - 1, ask.extra.begin(), ask.extra.end());
    if (ask.form == kPtx) {
        m.argv = std::move(argv);
    } else {
        m.argv = {"sh", "-c", kDisassembled, "sh"};
        m.argv.insert(m.argv.end(), argv.begin(), argv.end());
    }
    return m;
}

// ---------------------------------------------------------------- what a kernel takes

// ptxas's remarks: "Compiling entry function 'NAME' for 'sm_80'", "Function
// properties for NAME", "0 bytes stack frame, 0 bytes spill stores, ...",
// "Used 22 registers, used 1 barriers, 1024 bytes smem, 364 bytes cmem[0]".
void read_remarks(std::string_view text, std::vector<KernelResources>* res) {
    std::string name;
    each_line(text, [&](std::string_view l) {
        l = trim(l);
        if (l.starts_with("ptxas ") || l.starts_with("nvlink ")) l = trim(l.substr(std::min(l.find(':'), l.size() - 1) + 1));
        if (l.starts_with("Compiling entry function '")) {
            name = between(l, '\'', '\'');
            kernel(res, name);
            return;
        }
        if (constexpr std::string_view kFor = "Function properties for "; l.starts_with(kFor)) {
            name = between(l, '\'', '\'').empty() ? trim(l.substr(kFor.size())) : between(l, '\'', '\'');
            return;
        }
        const bool used = l.starts_with("Used "), bytes = l.find(" bytes ") != std::string_view::npos && l[0] >= '0' && l[0] <= '9';
        if (name.empty() || (!used && !bytes)) return;
        while (!l.empty()) {
            std::string_view one = trim(l.substr(0, l.find(',')));
            l.remove_prefix(std::min(l.size(), one.size() + 1 + static_cast<size_t>(one.data() - l.data())));
            if (one.starts_with("Used ") || one.starts_with("used ")) one.remove_prefix(5);
            const i64 n = number(one);
            const size_t sp = one.find(' ');
            if (n < 0 || sp == std::string_view::npos) continue;
            std::string_view what = trim(one.substr(sp));
            if (what.starts_with("bytes ")) what = trim(what.substr(6));
            static constexpr std::pair<std::string_view, std::string_view> kWhat[] = {
                {"registers", "regs"}, {"uniform registers", "uregs"}, {"barriers", "barriers"}, {"smem", "shared"}, {"lmem", "local"},
                {"stack frame", "stack"}, {"cumulative stack size", "stack"}, {"spill stores", "spill_out"}, {"spill loads", "spill_in"},
            };
            auto& counts = kernel(res, name).counts;
            if (what.starts_with("cmem[")) counts["constants"] = std::max<i64>(0, kernel(res, name).count("constants")) + n;
            for (const auto& [said, count] : kWhat)
                if (what == said) counts[std::string(count)] = std::max(n, kernel(res, name).count(count));  // (the stack with its calls' is the greater)
        }
    });
}

// cuobjdump -res-usage: " Function NAME:", then "  REG:22 STACK:0 SHARED:1024 ...".
std::vector<KernelResources> read_usage(std::string_view text) {
    std::vector<KernelResources> res;
    std::string name;
    each_line(text, [&](std::string_view l) {
        l = trim(l);
        if (l.starts_with("Function ") && l.ends_with(':')) {
            name = trim(l.substr(9, l.size() - 10));
            return;
        }
        if (name.empty() || !l.starts_with("REG:")) return;
        auto& counts = kernel(&res, name).counts;
        for (std::string_view rest = l; !rest.empty();) {
            const std::string_view w = rest.substr(0, rest.find(' '));
            rest = trim(rest.substr(w.size()));
            const size_t colon = w.find(':');
            if (colon == std::string_view::npos) continue;
            const std::string_view what = w.substr(0, colon);
            const i64 n = number(w.substr(colon + 1));
            if (what == "REG") counts["regs"] = n;
            else if (what == "UREG") counts["uregs"] = n;
            else if (what == "STACK") counts["stack"] = n;
            else if (what == "SHARED") counts["shared"] = n;
            else if (what == "LOCAL") counts["local"] = n;
            else if (what.starts_with("CONSTANT")) counts["constants"] += n;
        }
        name.clear();
    });
    return res;
}

// ---------------------------------------------------------------- SASS

// nvdisasm's: a function's name at the start of its section, its labels
// (".L_x_0:", and a function called in it "$_Z1uPfi$_Z1ffi:"), where the
// lines that follow are from ("//## File "f", line 3 inlined at "g", line
// 6"), and an instruction after its address.
void read_sass(std::string_view text, GpuText* out, GpuListing* l) {
    std::set<std::string, std::less<>> entries;
    std::string in;
    std::vector<GpuText::Place> at;
    bool fresh = true;             // (no instruction since the last place said)
    std::vector<std::pair<std::string, u64>> idle;  // NOPs and labels, shown only where something follows them: what a function ends in is padding
    auto awake = [&] {
        for (const auto& [name, a] : idle) name.empty() ? out->insn("NOP", {}, a) : out->label(name);
        idle.clear();
    };
    each_line(text, [&](std::string_view raw) {
        const std::string_view line = trim(raw);
        if (line.starts_with("//## File \"")) {
            std::vector<GpuText::Place> here;
            for (std::string_view rest = line; !between(rest, '"', '"').empty();) {
                const std::string_view file = between(rest, '"', '"');
                rest.remove_prefix(static_cast<size_t>(file.data() - rest.data()) + file.size() + 1);
                const size_t n = rest.find("line ");
                if (n == std::string_view::npos) break;
                here.push_back({std::string(file), static_cast<u32>(std::max<i64>(0, number(rest.substr(n + 5), 0)))});
                rest.remove_prefix(n + 5);
            }
            // (An inlined line is said first with all its calls, then each call again by itself.)
            const bool again = !fresh ? false : at.size() > here.size() && !here.empty() && at.back().line == here.back().line && at.back().file == here.back().file;
            if (!again) at = std::move(here), out->place(at);
            fresh = true;
            return;
        }
        if (line.starts_with("/*")) {
            const size_t close = line.find("*/");
            if (in.empty() || close == std::string_view::npos) return;
            u64 addr = 0;
            const std::string_view hex = line.substr(2, close - 2);
            if (std::from_chars(hex.data(), hex.data() + hex.size(), addr, 16).ptr != hex.data() + hex.size()) return;
            std::string_view insn = line.substr(close + 2);
            // (After its operands, whether it puts a register in memory for want of one, or back: (*"SpillRefill"*).)
            const std::string_view note = insn.find("SpillRefill") != std::string_view::npos ? "SpillRefill" : "";
            insn = trim(insn.substr(0, std::min(insn.find(';'), insn.find("(*\""))));
            if (insn == "NOP") {
                idle.emplace_back("", addr);
                return;
            }
            awake();
            out->insn(insn, note, addr);
            fresh = false;
            return;
        }
        if (line.starts_with(".target") && l->arch.empty()) {
            const std::string_view a = trim(line.substr(7));
            l->arch = a.substr(0, a.find_first_of(" ,\t"));
        } else if (line.starts_with(".other") && line.find("STO_CUDA_ENTRY") != std::string_view::npos) {
            entries.emplace(trim(line.substr(6, line.find(',') - 6)));
        } else if (raw.starts_with(".section") || raw.starts_with("\t.section")) {
            in.clear(), idle.clear(), at.clear();
        } else if (!raw.empty() && raw[0] != ' ' && raw[0] != '\t' && raw[0] != '/' && raw.ends_with(':')) {
            const std::string_view name = raw.substr(0, raw.size() - 1);
            if (name.starts_with(".text.")) return;
            if (raw[0] != '.' && raw[0] != '$') {
                in = name, idle.clear(), at.clear();
                out->function(name, entries.contains(name) ? "kernel" : "");
            } else if (!in.empty()) {
                idle.emplace_back(name, 0);
            }
        }
    });
}

// ---------------------------------------------------------------- PTX

bool name_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$'; }

// The bytes of a declaration's ".align 4 .b8 NAME[1024]", and its name.
std::pair<std::string, i64> declared(std::string_view s) {
    i64 bytes = 0;
    std::string name;
    for (std::string_view rest = s; !rest.empty();) {
        const std::string_view w = rest.substr(0, rest.find_first_of(" \t"));
        rest = trim(rest.substr(w.size()));
        if (w == ".align") {
            rest = trim(rest.substr(std::min(rest.find_first_of(" \t"), rest.size())));
        } else if (w.size() > 2 && w[0] == '.' && std::string_view("bfus").find(w[1]) != std::string_view::npos && number(w.substr(2), 0) >= 8) {
            bytes = number(w.substr(2), 0) / 8;
        } else if (w[0] != '.') {
            name = w.substr(0, w.find_first_of("[=;"));
            for (std::string_view dims = s.substr(static_cast<size_t>(w.data() - s.data()) + name.size()); dims.starts_with('[');) {
                bytes *= std::max<i64>(0, number(between(dims, '[', ']'), 0));
                dims.remove_prefix(std::min(dims.find(']'), dims.size() - 1) + 1);
            }
            break;
        }
    }
    return {name, bytes};
}

struct PtxPlace {
    u32 file = 0, line = 0, col = 0;
    auto operator<=>(const PtxPlace&) const = default;
};

// A PTX: ".visible .entry NAME(", its body in braces, a statement up to
// its ";", where the lines that follow are from in ".loc FILE LINE COLUMN"
// (and ", inlined_at FILE LINE COLUMN", or the same in Clang's comment).
class PtxReader {
public:
    PtxReader(std::string_view text, GpuText* out, GpuListing* l) : text_(text), out_(out), l_(l) {}
    void read() {
        // (The files are named at the end.)
        each_line(text_, [&](std::string_view line) {
            line = trim(line);
            if (!line.starts_with(".file")) return;
            const i64 n = number(line.substr(5), 0);
            if (n > 0) files_[static_cast<u32>(n)] = between(line, '"', '"');
        });
        each_line(text_, [&](std::string_view line) { one(line); });
        for (KernelResources& r : l_->res) {
            const i64 shared = shared_.of(r.name);
            r.counts["shared"] = shared;
        }
    }

private:
    // A line, its comment cut off; statements go on over lines and may share one.
    void one(std::string_view raw) {
        const size_t sl = raw.find("//");
        const std::string_view line = trim(raw.substr(0, sl)), comment = sl == std::string_view::npos ? std::string_view() : raw.substr(sl);
        if (line.empty()) return;
        if (line.starts_with(".loc")) return loc(line.substr(4), comment);
        if (line.starts_with(".target") && l_->arch.empty()) {
            const std::string_view a = trim(line.substr(7));
            l_->arch = a.substr(0, a.find_first_of(" ,\t"));
            return;
        }
        if (line[0] == '.' && depth_ == 0 && held_.empty() && (line.starts_with(".version") || line.starts_with(".address_size") || line.starts_with(".file"))) return;
        if (line.starts_with(".section")) in_section_ = true;
        for (size_t i = 0; i < line.size(); ++i) {
            const char c = line[i];
            if (in_section_) {
                if (c == '}') in_section_ = false;
                continue;
            }
            if (c == '{' && trim(held_).find('=') == std::string_view::npos && !in_operand()) {
                if (depth_++ == 0) begins(trim(held_));
                held_.clear();
            } else if (c == '}' && !in_operand()) {
                if (depth_ > 0 && --depth_ == 0) at_.clear();
                held_.clear();
            } else if (c == ';') {
                statement(trim(held_));
                held_.clear();
            } else if (c == ':' && i + 1 == line.size() && depth_ > 0) {
                const std::string_view name = trim(held_);
                // (Clang marks its debug information's ranges with labels nothing jumps to.)
                if (!name.starts_with("$L__tmp") && !name.starts_with("$L__func_")) out_->label(name[0] == '$' ? std::string(name) : "$" + std::string(name));
                held_.clear();
            } else {
                held_ += c == '\t' ? ' ' : c;
            }
        }
        if (!held_.empty() && held_.back() != ' ') held_ += ' ';
    }
    // In a vector's braces ("{%f1, %f2}") or an array's first values.
    bool in_operand() const {
        const std::string_view h = trim(held_);
        if (h.empty() || depth_ == 0) return h.find('=') != std::string_view::npos;
        return h[0] != '.';
    }

    void loc(std::string_view s, std::string_view comment) {
        auto place = [](std::string_view p) {
            PtxPlace o;
            u32* const to[] = {&o.file, &o.line, &o.col};
            for (u32* n : to) {
                p = trim(p);
                const size_t end = std::min(p.find_first_of(" \t,"), p.size());
                *n = static_cast<u32>(std::max<i64>(0, number(p.substr(0, end), 0)));
                p.remove_prefix(end);
            }
            return o;
        };
        const PtxPlace here = place(s);
        std::vector<GpuText::Place> chain{{file(here.file), here.line}};
        if (const size_t in = s.find("inlined_at "); in != std::string_view::npos) {
            const PtxPlace call = place(s.substr(in + 11));
            const auto it = chains_.find(call);
            if (it != chains_.end()) chain.insert(chain.end(), it->second.begin(), it->second.end());
            else chain.push_back({file(call.file), call.line});
        } else {
            // "// scale.hpp:3:18 @[ kernels.cu:6:24 @[ ... ] ]"
            for (size_t a = comment.find("@["); a != std::string_view::npos; a = comment.find("@[", a + 2)) {
                std::string_view p = trim(comment.substr(a + 2, comment.find_first_of("@]", a + 2) - a - 2));
                p = p.substr(0, p.rfind(':'));
                const size_t colon = p.rfind(':');
                if (colon == std::string_view::npos) break;
                chain.push_back({named(p.substr(0, colon)), static_cast<u32>(std::max<i64>(0, number(p.substr(colon + 1), 0)))});
            }
        }
        chains_[here] = chain;
        out_->place(std::move(chain));
    }
    std::string file(u32 n) const {
        const auto it = files_.find(n);
        return it == files_.end() ? std::string() : it->second;
    }
    // A file as a comment names it, by the name the table has.
    std::string named(std::string_view name) const {
        for (const auto& [n, f] : files_)
            if (f == name || (f.size() > name.size() && f.ends_with(name) && f[f.size() - name.size() - 1] == '/')) return f;
        return std::string(name);
    }

    // What the first brace opens: ".visible .entry NAME(...)", ".func (...) NAME(...)".
    void begins(std::string_view head) {
        at_.clear();
        const size_t entry = head.find(".entry "), func = head.find(".func ");
        if (entry == std::string_view::npos && func == std::string_view::npos) return;
        std::string_view s = trim(head.substr(entry != std::string_view::npos ? entry + 7 : func + 6));
        if (s.starts_with('(')) s = trim(s.substr(std::min(s.find(')'), s.size() - 1) + 1));  // (what it returns)
        at_ = s.substr(0, s.find_first_of("( \t"));
        out_->function(at_, entry != std::string_view::npos ? "kernel" : "");
        KernelResources r;
        r.name = at_, r.shown = &kCounts;
        r.counts["vregs"] = 0;
        l_->res.push_back(std::move(r));
    }

    void statement(std::string_view s) {
        if (s.empty()) return;
        // Memory a work-group shares, the function's own or the module's; its stack; its registers.
        const size_t shared = s.find(".shared ");
        if (s[0] == '.' && shared != std::string_view::npos) {
            const auto [name, bytes] = declared(s.substr(shared + 8));
            shared_.bytes[name] = bytes;
        }
        if (depth_ == 0 || at_.empty()) return;
        auto& counts = l_->res.back().counts;
        if (s.starts_with(".reg ")) {
            const i64 n = number(between(s, '<', '>'), 0);
            if (n > 1) counts["vregs"] += n - 1;  // (%f<6>: %f1 to %f5)
        } else if (s.starts_with(".local ")) {
            counts["stack"] += declared(s.substr(7)).second;
        }
        if (s[0] == '.') return;
        std::vector<std::string>& names = shared_.names[at_];
        for (size_t i = 0; i < s.size();) {
            size_t e = i;
            while (e < s.size() && name_char(s[e])) ++e;
            if (e > i && (i == 0 || (s[i - 1] != '%' && s[i - 1] != '.'))) names.emplace_back(s.substr(i, e - i));
            i = e + 1;
        }
        // (A call is written over several lines.)
        std::string text;
        for (const char c : s)
            if (c != ' ' || (!text.empty() && text.back() != ' ' && text.back() != '(')) text += c;
        for (size_t at; (at = text.find(" )")) != std::string::npos;) text.erase(at, 1);
        out_->insn(text);
    }

    std::string_view text_;
    GpuText* out_;
    GpuListing* l_;
    std::map<u32, std::string> files_;
    std::map<PtxPlace, std::vector<GpuText::Place>> chains_;
    GpuShared shared_;
    std::string held_;  // a statement so far
    std::string at_;    // the function it is in
    int depth_ = 0;
    bool in_section_ = false;  // (its debug information's)
};

// ---------------------------------------------------------------- read

GpuListing nv_read(const GpuOutput& o) {
    GpuListing l;
    GpuText text(o.source);
    if (o.form == kPtx) PtxReader(o.out, &text, &l).read();
    else read_sass(o.out, &text, &l), read_remarks(o.err, &l.res);
    l.code = text.done();
    return l;
}

GpuListing nv_program_read(const GpuOutput& o) {
    if (o.form == kPtx) return nv_read(o);
    const size_t split = o.out.find("\n--- resources");
    GpuListing l = nv_read({o.out.substr(0, split), {}, o.source, o.form});
    if (split != std::string_view::npos) l.res = read_usage(o.out.substr(split));
    return l;
}

// ---------------------------------------------------------------- a program's

// Whether it is a PTX, a cubin (an ELF file for NVIDIA's machine), or has
// CUDA's code in it.
constexpr const char* kProgramIs =
    R"sh(LC_ALL=C head -c 4096 "$p" 2> /dev/null | LC_ALL=C grep -Iq '^\.version ' || [ "$(od -An -tx1 -j18 -N2 "$p" 2> /dev/null | tr -d ' \n')" = be00 ] || LC_ALL=C grep -q nv_fatbin "$p" 2> /dev/null)sh";

// "$k" what cuobjdump calls the code: "elf" and "cubin", or "ptx" and "ptx".
constexpr const char* kProgram = R"sh(if LC_ALL=C head -c 4096 "$p" | LC_ALL=C grep -Iq '^\.version '; then
  echo 'blit-gpu: NVIDIA 1' >&2
  cat "$p"
  exit
fi
command -v cuobjdump > /dev/null || { echo 'blit-gpu-missing: cuobjdump' >&2; exit 127; }
case $p in /*) ;; *) p=$PWD/$p ;; esac
d=$(mktemp -d) || exit 1
trap 'rm -rf "$d"' EXIT
archs() { cuobjdump "-l$1" "$p" 2> /dev/null | sed -n "s/.*\.\(sm_[0-9a-z]*\)\.$2\$/\1/p" | sort -u; }
if [ $sass = 1 ]; then
  l=$(archs elf cubin)
  if [ -z "$l" ] && [ -n "$(archs ptx ptx)" ]; then
    # (Only what the driver compiles as it runs: that, then.)
    echo 'blit-gpu: NVIDIA 1' >&2
    sass=0
  fi
fi
if [ $sass = 1 ]; then k=elf e=cubin; else k=ptx e=ptx l=$(archs ptx ptx); fi
[ -n "$l" ] || { echo "blit-gpu-why: it has no $w for any GPU" >&2; exit 4; }
for x in $l; do echo "blit-gpu-arch: $x" >&2; done
case "
$l
" in *"
$a
"*) ;; *) a=$(echo "$l" | head -n 1) ;; esac
if [ $sass = 1 ]; then
  command -v nvdisasm > /dev/null || { echo 'blit-gpu-missing: nvdisasm' >&2; exit 127; }
fi
(cd "$d" && cuobjdump "-x$k" ".$a.$e" "$p" > /dev/null) || exit 1
for f in "$d"/*; do
  if [ $sass = 1 ]; then nvdisasm -c -gi "$f" 2> /dev/null || nvdisasm -c -g "$f" 2> /dev/null || nvdisasm -c "$f"; else cat "$f"; fi
done
if [ $sass = 1 ]; then
  echo
  echo '--- resources'
  for f in "$d"/*; do cuobjdump -res-usage "$f" 2> /dev/null; done
fi
)sh";

std::string nv_program(size_t form) { return std::string(form == kPtx ? "sass=0 w=PTX\n" : "sass=1 w=SASS\n") + kProgram; }

// ---------------------------------------------------------------- instructions

// SASS's by NVIDIA's own words for them (the CUDA Binary Utilities' tables
// of instructions), and PTX's by its manual's.
constexpr InsnFamily kFamilies[] = {
    {"FADD", "Adds two 32-bit floats."},
    {"FMUL", "Multiplies two 32-bit floats."},
    {"FFMA", "Multiplies two 32-bit floats and adds a third, rounded once."},
    {"FMNMX", "The smaller or the greater of two 32-bit floats."},
    {"FCHK", "Checks whether a division needs its slow path (a very large or very small divisor)."},
    {"FCMP", "Picks one of two values by a float compared with 0."},
    {"FRND", "Rounds a float to a whole number, still a float."},
    {"FSEL", "Picks one of two floats by a predicate."},
    {"FSET", "Compares floats: a predicate (FSETP), or a register of all ones or 1.0."},
    {"FSWZADD", "Adds floats of neighbouring lanes, for derivatives."},
    {"MUFU", "A slow function in its own unit: reciprocal, square root, sine, cosine, log2 or exp2, to about float precision."},
    {"RRO", "Prepares a value for MUFU's sine or exp2."},
    {"HADD", "Adds 16-bit floats, two at a time."},
    {"HMUL", "Multiplies 16-bit floats, two at a time."},
    {"HFMA", "Multiplies 16-bit floats and adds a third, two at a time."},
    {"HSET", "Compares 16-bit floats, two at a time."},
    {"HMNMX", "The smaller or the greater of 16-bit floats, two at a time."},
    {"DADD", "Adds two 64-bit floats, each a pair of registers. Slow on GeForce GPUs."},
    {"DMUL", "Multiplies two 64-bit floats. Slow on GeForce GPUs."},
    {"DFMA", "Multiplies two 64-bit floats and adds a third, rounded once. Slow on GeForce GPUs."},
    {"DMNMX", "The smaller or the greater of two 64-bit floats."},
    {"DSET", "Compares 64-bit floats."},
    {"IADD", "Adds integers, IADD3 three of them, with a carry in and out for wider ones."},
    {"IMAD", "Multiplies two integers and adds a third; .WIDE gives 64 bits, .MOV and .U32 with RZ only copy."},
    {"IMUL", "Multiplies two integers."},
    {"IMNMX", "The smaller or the greater of two integers."},
    {"VIMNMX", "The smaller or the greater of two integers."},
    {"VIADD", "Adds two integers."},
    {"IABS", "An integer without its sign."},
    {"IDP", "Dot product of small integers, added to a third value."},
    {"ISCADD", "Adds an integer shifted left to another: an array's index made an address."},
    {"ISETP", "Compares integers into a predicate, joined to another by AND, OR or XOR."},
    {"ISET", "Compares integers."},
    {"LEA", "Adds a base and an index shifted left: an address."},
    {"LOP", "Bitwise logic; LOP3 any function of three values, given as its truth table (0xc0 is a & b, 0x3c a ^ b, 0xfc a | b)."},
    {"PLOP3", "Any logic function of three predicates, by its truth table."},
    {"SHF", "Shifts two registers as one 64-bit value, left or right."},
    {"SHL", "Shifts left."},
    {"SHR", "Shifts right."},
    {"BFE", "Takes a range of bits out."},
    {"BFI", "Puts a range of bits in."},
    {"BMSK", "Makes a mask of a range of bits."},
    {"BREV", "Reverses the bits."},
    {"SGXT", "Extends a narrower integer's sign."},
    {"FLO", "Finds the highest bit that is set."},
    {"POPC", "Counts the bits that are set."},
    {"PRMT", "Picks four bytes out of two registers."},
    {"SEL", "Picks one of two values by a predicate."},
    {"MOV", "Copies a register, a constant or a number."},
    {"MOVM", "A mask of lanes to a predicate and back."},
    {"P2R", "Copies predicates to a register."},
    {"R2P", "Copies a register's bits to predicates."},
    {"F2F", "Converts between sizes of float, or rounds one."},
    {"F2I", "Converts a float to an integer."},
    {"I2F", "Converts an integer to a float."},
    {"I2I", "Converts between sizes of integer."},
    {"I2FP", "Converts an integer to a float in the float unit, faster than I2F."},
    {"F2FP", "Packs two floats as 16-bit ones in one register."},
    {"S2R", "Reads a special register (the thread's or block's number, a clock). Slow, about 20 cycles or more."},
    {"CS2R", "Reads a special register, or zeroes a pair of registers, without waiting."},
    {"S2UR", "Reads a special register into a uniform one."},
    {"LDG", "Loads from global memory, through the caches: hundreds of cycles if it misses them."},
    {"STG", "Stores to global memory."},
    {"LD", "Loads from an address of any memory, which is found out as it runs."},
    {"ST", "Stores to an address of any memory, which is found out as it runs."},
    {"LDC", "Loads from constant memory by an index: the kernel's arguments are there too."},
    {"LDL", "Loads from the thread's own memory: its arrays, its stack, or a register that was spilled."},
    {"STL", "Stores to the thread's own memory: its arrays, its stack, or a register spilled for want of one."},
    {"LDS", "Loads from memory the block shares, on the chip."},
    {"STS", "Stores to memory the block shares, on the chip."},
    {"ATOM", "Changes a value in global memory in one step and gives the old one."},
    {"ATOMG", "Changes a value in global memory in one step and gives the old one."},
    {"ATOMS", "Changes a value in shared memory in one step and gives the old one."},
    {"RED", "Changes a value in global memory in one step, the old one not wanted."},
    {"CCTL", "Writes back or throws out a line of a cache."},
    {"MATCH", "Finds the lanes of the warp with the same value."},
    {"QSPC", "Tells which memory an address is of."},
    {"TEX", "Reads a texture, filtered."},
    {"TLD", "Reads a texture's own values, unfiltered; TLD4 four neighbours'."},
    {"TMML", "Finds the level of detail a texture would be read at."},
    {"TXD", "Reads a texture with the derivatives given."},
    {"TXQ", "Asks a texture's size and format."},
    {"SULD", "Loads from a surface (an image read by its coordinates)."},
    {"SUST", "Stores to a surface."},
    {"SUATOM", "Changes a value of a surface in one step."},
    {"BRA", "Jumps; with a predicate, only those lanes for which it holds."},
    {"BRX", "Jumps to an address in a register: a switch's table."},
    {"JMP", "Jumps to an absolute address."},
    {"JMX", "Jumps to an absolute address in a register."},
    {"CALL", "Calls a function that was not inlined."},
    {"RET", "Returns from a function."},
    {"EXIT", "Ends the thread; with a predicate, only those lanes for which it holds."},
    {"BSSY", "Marks where lanes that go different ways meet again."},
    {"BSYNC", "Waits here for the lanes that went another way."},
    {"BREAK", "Takes lanes out of those that meet again at a BSYNC."},
    {"BMOV", "Copies the record of lanes that are to meet again."},
    {"SSY", "Marks where lanes that go different ways meet again."},
    {"SYNC", "Waits here for the lanes that went another way."},
    {"WARPSYNC", "Waits for the warp's lanes named."},
    {"YIELD", "Lets the warp's other lanes run."},
    {"KILL", "Ends the thread without its results."},
    {"BPT", "Stops for a debugger, or a trap (a failed assert)."},
    {"RPCMOV", "Copies the address to return to."},
    {"BAR", "Waits for all of the block's threads (__syncthreads)."},
    {"MEMBAR", "Waits until this thread's loads and stores are seen by others."},
    {"DEPBAR", "Waits for earlier slow instructions to finish."},
    {"ERRBAR", "Waits until errors of earlier stores are known."},
    {"NOP", "Does nothing."},
    {"NANOSLEEP", "Waits for a time."},
    {"VOTE", "Asks all lanes of the warp whether a predicate holds."},
    {"SHFL", "Takes a value from another lane of the warp."},
    {"LEPC", "Reads the address of the instruction."},
    {"GETLMEMBASE", "Reads where the thread's own memory is."},
    {"PIXLD", "Asks about the pixel being drawn."},
    {"U", "On uniform registers: done once for the whole warp, not by each lane."},
    {"ULDC", "Loads from constant memory into uniform registers, once for the whole warp."},
    {"UMOV", "Copies to a uniform register, once for the whole warp."},
    {"UIADD3", "Adds three integers, once for the whole warp."},
    {"UIMAD", "Multiplies two integers and adds a third, once for the whole warp."},
    {"ULEA", "Adds a base and an index shifted left, once for the whole warp."},
    {"ULOP3", "Any function of three values' bits, once for the whole warp."},
    {"UISETP", "Compares integers, once for the whole warp."},
    {"USHF", "Shifts two registers as one 64-bit value, once for the whole warp."},

    {"ld.param", "Loads one of the kernel's or function's arguments."},
    {"ld.const", "Loads from constant memory."},
    {"ld.global", "Loads from global memory, through the caches: hundreds of cycles if it misses them."},
    {"ld.shared", "Loads from memory the block shares, on the chip."},
    {"ld.local", "Loads from the thread's own memory: its arrays and its stack."},
    {"ld", "Loads from an address of any memory, which is found out as it runs."},
    {"ldu", "Loads a value that is the same for all of the warp."},
    {"st.param", "Sets an argument of a call, or what a function returns."},
    {"st.global", "Stores to global memory."},
    {"st.shared", "Stores to memory the block shares, on the chip."},
    {"st.local", "Stores to the thread's own memory: its arrays and its stack."},
    {"st", "Stores to an address of any memory, which is found out as it runs."},
    {"atom", "Changes a value in memory in one step and gives the old one."},
    {"red", "Changes a value in memory in one step, the old one not wanted."},
    {"cvta", "Turns an address of one memory into one of any (cvta.to back)."},
    {"cvt", "Converts between types and sizes, rounding as its name says."},
    {"mov", "Copies a register, a number, a variable's address or a special register (%tid the thread's number, %ntid how many)."},
    {"add", "Adds."},
    {"sub", "Subtracts."},
    {"mul.wide", "Multiplies two integers into one twice as wide: an array's index made an address."},
    {"mul", "Multiplies; of integers .lo the lower half, .hi the upper."},
    {"mul24", "Multiplies 24-bit integers."},
    {"mad", "Multiplies and adds; of integers .lo with the lower half, .wide with all of it."},
    {"fma", "Multiplies and adds, rounded once."},
    {"div", "Divides; .approx and .full are quicker and less exact."},
    {"rem", "The remainder of a division."},
    {"abs", "A value without its sign."},
    {"neg", "Changes the sign."},
    {"min", "The smaller of two."},
    {"max", "The greater of two."},
    {"rcp", "One divided by the value; .approx is quick and less exact."},
    {"sqrt", "Square root; .approx is quick and less exact."},
    {"rsqrt", "One divided by the square root, not exact."},
    {"sin", "Sine, not exact."},
    {"cos", "Cosine, not exact."},
    {"lg2", "Logarithm to base 2, not exact."},
    {"ex2", "2 to the power of the value, not exact."},
    {"tanh", "Hyperbolic tangent, not exact."},
    {"copysign", "One value with another's sign."},
    {"testp", "Tells whether a float is finite, a NaN and so on."},
    {"and", "Bitwise and."},
    {"or", "Bitwise or."},
    {"xor", "Bitwise exclusive or."},
    {"not", "Every bit the other way."},
    {"cnot", "1 if the value is 0, else 0."},
    {"lop3", "Any function of three values' bits, given as its truth table."},
    {"shl", "Shifts left."},
    {"shr", "Shifts right."},
    {"shf", "Shifts two registers as one 64-bit value."},
    {"bfe", "Takes a range of bits out."},
    {"bfi", "Puts a range of bits in."},
    {"bfind", "Finds the highest bit that is set."},
    {"brev", "Reverses the bits."},
    {"clz", "Counts the zeros above the highest bit set."},
    {"popc", "Counts the bits that are set."},
    {"prmt", "Picks four bytes out of two registers."},
    {"fns", "Finds the n-th bit that is set."},
    {"dp", "Dot product of small integers, added to a third value."},
    {"setp", "Compares two values into a predicate."},
    {"set", "Compares two values into a register."},
    {"selp", "Picks one of two values by a predicate."},
    {"slct", "Picks one of two values by a third's sign."},
    {"tex", "Reads a texture, filtered."},
    {"tld4", "Reads four neighbouring values of a texture."},
    {"txq", "Asks a texture's size and format."},
    {"suld", "Loads from a surface (an image read by its coordinates)."},
    {"sust", "Stores to a surface."},
    {"suq", "Asks a surface's size."},
    {"bra", "Jumps; with a predicate, only those lanes for which it holds (.uni: all of the warp go the same way)."},
    {"brx", "Jumps to one of a list of labels: a switch."},
    {"call", "Calls a function that was not inlined (.uni: by all of the warp)."},
    {"ret", "Returns; from a kernel, ends the thread."},
    {"exit", "Ends the thread."},
    {"bar", "Waits for all of the block's threads (__syncthreads)."},
    {"barrier", "Waits for all of the block's threads (__syncthreads)."},
    {"membar", "Waits until this thread's loads and stores are seen by others."},
    {"fence", "Orders this thread's loads and stores for others."},
    {"vote", "Asks all lanes of the warp whether a predicate holds."},
    {"match", "Finds the lanes of the warp with the same value."},
    {"shfl", "Takes a value from another lane of the warp."},
    {"activemask", "Tells which lanes of the warp are running."},
    {"trap", "Stops the program with an error (a failed assert)."},
    {"brkpt", "Stops for a debugger."},
    {"nanosleep", "Waits for a time."},
    {"alloca", "Takes some of the thread's own memory for as long as the function runs."},
};

InsnKind nv_kind(std::string_view insn) {
    const std::string_view n = insn_name(insn);
    if (n.empty()) return InsnKind::kOther;
    struct Of {
        std::string_view prefix;
        InsnKind kind;
    };
    // The longest prefix says; what is left is done by each lane.
    static constexpr Of kOf[] = {
        {"U", InsnKind::kSalu}, {"S2UR", InsnKind::kSalu}, {"ULDC", InsnKind::kSmem}, {"LDC", InsnKind::kSmem},
        {"LD", InsnKind::kVmem}, {"ST", InsnKind::kVmem}, {"ATOM", InsnKind::kVmem}, {"RED", InsnKind::kVmem}, {"CCTL", InsnKind::kVmem},
        {"TEX", InsnKind::kVmem}, {"TLD", InsnKind::kVmem}, {"TMML", InsnKind::kVmem}, {"TXD", InsnKind::kVmem}, {"TXQ", InsnKind::kVmem}, {"SULD", InsnKind::kVmem}, {"SUST", InsnKind::kVmem}, {"SUATOM", InsnKind::kVmem},
        {"LDS", InsnKind::kLds}, {"STS", InsnKind::kLds}, {"ATOMS", InsnKind::kLds},
        {"BRA", InsnKind::kBranch}, {"BRX", InsnKind::kBranch}, {"JM", InsnKind::kBranch}, {"CALL", InsnKind::kBranch}, {"RET", InsnKind::kBranch}, {"EXIT", InsnKind::kBranch}, {"KILL", InsnKind::kBranch},
        {"BSSY", InsnKind::kBranch}, {"BSYNC", InsnKind::kBranch}, {"BREAK", InsnKind::kBranch}, {"SSY", InsnKind::kBranch}, {"SYNC", InsnKind::kBranch}, {"BPT", InsnKind::kBranch},
        {"BAR", InsnKind::kWait}, {"MEMBAR", InsnKind::kWait}, {"DEPBAR", InsnKind::kWait}, {"ERRBAR", InsnKind::kWait}, {"WARPSYNC", InsnKind::kWait}, {"YIELD", InsnKind::kWait}, {"NANOSLEEP", InsnKind::kWait}, {"NOP", InsnKind::kOther},
        {"ld", InsnKind::kVmem}, {"st", InsnKind::kVmem}, {"atom", InsnKind::kVmem}, {"red", InsnKind::kVmem}, {"tex", InsnKind::kVmem}, {"tld4", InsnKind::kVmem}, {"txq", InsnKind::kVmem}, {"suld", InsnKind::kVmem}, {"sust", InsnKind::kVmem}, {"suq", InsnKind::kVmem},
        {"ld.param", InsnKind::kSmem}, {"ld.const", InsnKind::kSmem}, {"st.param", InsnKind::kOther},
        {"ld.shared", InsnKind::kLds}, {"st.shared", InsnKind::kLds}, {"atom.shared", InsnKind::kLds}, {"red.shared", InsnKind::kLds},
        {"bra", InsnKind::kBranch}, {"brx", InsnKind::kBranch}, {"call", InsnKind::kBranch}, {"ret", InsnKind::kBranch}, {"exit", InsnKind::kBranch}, {"trap", InsnKind::kBranch}, {"brkpt", InsnKind::kBranch},
        {"bar", InsnKind::kWait}, {"membar", InsnKind::kWait}, {"fence", InsnKind::kWait}, {"nanosleep", InsnKind::kWait},
    };
    InsnKind kind = InsnKind::kValu;
    size_t len = 0;
    for (const Of& o : kOf)
        if (o.prefix.size() > len && n.starts_with(o.prefix)) kind = o.kind, len = o.prefix.size();
    return kind;
}

}  // namespace

BLIT_GPU(nvidia, 200, {
    .name = "NVIDIA",
    .forms = {"SASS", "PTX"},
    .files = {".cu"},
    .command = cuda_command,
    .arch = is_arch,
    .archs = "sm_80, sm_90, ...",
    .path = "${CUDA_HOME:+:$CUDA_HOME/bin}${CUDA_PATH:+:$CUDA_PATH/bin}:/usr/local/cuda/bin:/opt/cuda/bin",
    .path_said = "nor in /usr/local/cuda/bin",
    .maker = "nvcc",
    .make = nv_make,
    .read = nv_read,
    .program_is = kProgramIs,
    .program = nv_program,
    .program_read = nv_program_read,
    .build_said = [](std::string_view out) {
        std::vector<KernelResources> res;
        if (out.find("ptxas") != std::string_view::npos) read_remarks(out, &res);
        std::erase_if(res, [](const KernelResources& r) { return r.count("regs") < 0; });  // (only a warning named it)
        return res;
    },
    .insn = insn_name,
    .doc = [](std::string_view m) { return std::string(insn_family(m, kFamilies, std::size(kFamilies))); },
    .kind = nv_kind,
    .kinds = "each lane's work, uniform (once a warp), constants, global memory, shared memory, jumps and waits each its own colour",
    .registers = {{"R", "UR", "P", "UP", "B", "%f", "%fd", "%h", "%r", "%rd", "%rs", "%rc", "%p"}, false, {".L_x_", "$L__"}},
    .flow = &kNvidiaFlow,
})

}  // namespace blit
