#include "isa.hpp"

#include "amdgpus.hpp"
#include "strutil.hpp"
#include "csv.hpp"
#include "shell.hpp"
#include "json.hpp"

#include <optional>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

int number(std::string_view s) {
    s = trim(s);
    int n = -1;
    if (std::from_chars(s.data(), s.data() + s.size(), n).ec != std::errc{}) return -1;
    return n;
}

// Each line of a text, without its end.
template <typename F>
void each_line(std::string_view text, F f) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        f(l);
        at = nl + 1;
    }
}

std::string base_of(std::string_view path) { return std::string(path_base(path)); }

// (In the order they are said; the occupancy the compiler worked out last.)
const std::vector<CountShown> kAmdCounts{
    {"VGPR", "{vgpr}"},
    {"AGPR", "{agpr}", CountShown::kNotZero},
    {"SGPR", "{sgpr}"},
    {"LDS", "{lds:b}"},
    {"scratch", "{scratch}", CountShown::kWarn},
    {"spills", "{vgpr_spill}v/{sgpr_spill}s", CountShown::kNotZero | CountShown::kWarn},
    {"dynamic stack", "{dynamic_stack:}", CountShown::kNotZero | CountShown::kWarn},
    {"occ", "{occ}"},
};

void said(KernelResources& r, const char* what, int n) {
    if (n >= 0) r.counts[what] = n;
}

}  // namespace

std::vector<KernelResources> read_resource_remarks(std::string_view text) {
    std::vector<KernelResources> out;
    each_line(text, [&](std::string_view l) {
        constexpr std::string_view kMark = ": remark: ";
        const size_t at = l.find(kMark);
        if (at == std::string_view::npos || l.find("kernel-resource-usage") == std::string_view::npos) return;
        std::string_view what = l.substr(at + kMark.size());
        if (const size_t br = what.rfind(" [-R"); br != std::string_view::npos) what = what.substr(0, br);
        const std::string_view head = trim(what);
        const size_t colon = head.find(':');
        if (colon == std::string_view::npos) return;
        const std::string_view key = trim(head.substr(0, colon)), value = trim(head.substr(colon + 1));
        if (key == "Function Name") {
            KernelResources r;
            r.shown = &kAmdCounts;
            r.name = std::string(value);
            // Its place: "file:line:col" before the remark.
            const std::string_view place = l.substr(0, at);
            const size_t c2 = place.rfind(':');
            const size_t c1 = c2 == std::string_view::npos || c2 == 0 ? std::string_view::npos : place.rfind(':', c2 - 1);
            if (c1 != std::string_view::npos && c1 > 0) {
                const int line = number(place.substr(c1 + 1, c2 - c1 - 1));
                if (line > 0) r.line = static_cast<u32>(line), r.file = std::string(place.substr(0, c1));
            }
            out.push_back(std::move(r));
            return;
        }
        if (out.empty()) return;
        KernelResources& r = out.back();
        // (By the key's first words: "ScratchSize [bytes/lane]", once "[bytes/thread]".)
        const int n = number(value);
        if (key.starts_with("SGPRs Spill")) said(r, "sgpr_spill", n);
        else if (key.starts_with("VGPRs Spill")) said(r, "vgpr_spill", n);
        else if (key == "SGPRs" || key == "TotalSGPRs") said(r, "sgpr", n);
        else if (key == "VGPRs" || key == "ArchVGPR") said(r, "vgpr", n);
        else if (key == "AGPRs" || key == "AccumVGPR") said(r, "agpr", n);
        else if (key.starts_with("ScratchSize")) said(r, "scratch", n);
        else if (key.starts_with("Occupancy")) said(r, "occ", n);
        else if (key.starts_with("LDS Size")) said(r, "lds", n);
        else if (key.starts_with("Dynamic Stack")) r.counts["dynamic_stack"] = value == "True" || value == "true";
    });
    return out;
}

std::vector<KernelResources> read_amdgpu_metadata(std::string_view text) {
    std::vector<KernelResources> out;
    bool in_kernels = false;
    each_line(text, [&](std::string_view l) {
        size_t indent = 0;
        while (indent < l.size() && l[indent] == ' ') ++indent;
        std::string_view t = l.substr(indent);
        if (t.empty()) return;
        if (indent == 0) {
            in_kernels = t.starts_with("amdhsa.kernels:");
            return;
        }
        if (!in_kernels) return;
        // A kernel's entry: "  - .key: value" opens it, "    .key: value" goes on (deeper: its args).
        if (indent == 2 && t.starts_with("- ")) {
            out.emplace_back().shown = &kAmdCounts;
            t.remove_prefix(2);
            while (!t.empty() && t.front() == ' ') t.remove_prefix(1);
            indent = 4;
        }
        if (indent != 4 || out.empty() || !t.starts_with('.')) return;
        const size_t colon = t.find(':');
        if (colon == std::string_view::npos) return;
        const std::string_view key = t.substr(1, colon - 1), value = trim(t.substr(colon + 1));
        KernelResources& r = out.back();
        if (key == "name") r.name = std::string(value);
        else if (key == "vgpr_count") said(r, "vgpr", number(value));
        else if (key == "sgpr_count") said(r, "sgpr", number(value));
        else if (key == "agpr_count") said(r, "agpr", number(value));
        else if (key == "group_segment_fixed_size") said(r, "lds", number(value));
        else if (key == "private_segment_fixed_size") said(r, "scratch", number(value));
        else if (key == "vgpr_spill_count") said(r, "vgpr_spill", number(value));
        else if (key == "sgpr_spill_count") said(r, "sgpr_spill", number(value));
        else if (key == "wavefront_size") said(r, "wave", number(value));
        else if (key == "uses_dynamic_stack") r.counts["dynamic_stack"] = value == "true";
    });
    std::erase_if(out, [](const KernelResources& r) { return r.name.empty(); });
    return out;
}

namespace {

// The architectures an option at argv[*i] names (--offload-arch=a,b or in
// the word after it, which *i is then at); nothing for any other word.
std::optional<std::string_view> hip_arch_word(const std::vector<std::string>& argv, size_t* i) {
    const std::string_view w = argv[*i];
    for (const std::string_view opt : {"--offload-arch", "--cuda-gpu-arch", "--amdgpu-target"}) {
        if (w == opt && *i + 1 < argv.size()) return argv[++*i];
        if (w.starts_with(opt) && w.size() > opt.size() && w[opt.size()] == '=') return w.substr(opt.size() + 1);
    }
    return std::nullopt;
}

}  // namespace

bool hip_command(const std::vector<std::string>& argv, std::string_view file) {
    if (file.ends_with(".hip")) return true;
    if (argv.empty()) return false;
    const std::string cc = base_of(argv[0]);
    if (cc == "hipcc" || cc == "hipcc.pl" || cc == "hipcc.bin" || cc.starts_with("amdclang")) return true;
    for (size_t i = 0; i < argv.size(); ++i) {
        const std::string& w = argv[i];
        if (w == "-xhip" || (w == "-x" && i + 1 < argv.size() && argv[i + 1] == "hip")) return true;
        // (An architecture of NVIDIA's, "sm_90": clang's compile of CUDA.)
        if (const std::optional<std::string_view> named = hip_arch_word(argv, &i); named && !named->starts_with("sm_")) return true;
    }
    return false;
}

std::vector<std::string> hip_archs(const std::vector<std::string>& argv, std::vector<std::string>* rest) {
    std::vector<std::string> named;
    for (size_t i = 0; i < argv.size(); ++i) {
        const size_t at = i;
        const std::optional<std::string_view> list = hip_arch_word(argv, &i);
        if (!list) {
            if (rest) rest->push_back(argv[at]);
            continue;
        }
        for (const std::string_view part : str_split(*list, ',')) {
            const std::string a(trim(part));
            if (!a.empty() && std::ranges::find(named, a) == named.end()) named.push_back(a);
        }
    }
    return named;
}

void hip_one_pass(std::vector<std::string>* argv, bool device, const std::string& arch, std::vector<std::string>* archs, std::string* chosen) {
    std::vector<std::string> out;
    const std::vector<std::string> named = hip_archs(*argv, device ? &out : nullptr);
    if (device) *argv = std::move(out);
    const std::string of = !arch.empty() ? arch : !named.empty() ? named.front() : "native";
    if (archs) *archs = named;
    if (chosen) *chosen = of;
    std::erase_if(*argv, [](const std::string& w) { return w == "--cuda-host-only" || w == "--cuda-device-only" || w == "--offload-host-only" || w == "--offload-device-only"; });
    if (argv->empty()) return;
    if (device) argv->insert(argv->begin() + 1, {"--cuda-device-only", "--offload-arch=" + of});
    else argv->insert(argv->begin() + 1, "--cuda-host-only");
}

void hip_device_command(std::vector<std::string>* argv, const std::string& arch, std::vector<std::string>* archs, std::string* chosen) {
    // (What would not write the device's code to the standard output as text.)
    std::erase_if(*argv, [](const std::string& w) { return w == "-fgpu-rdc" || w == "--offload-compress" || w == "-emit-llvm" || w.starts_with("--offload-new-driver") || w.starts_with("-flto"); });
    hip_one_pass(argv, true, arch, archs, chosen);
    if (!argv->empty()) argv->insert(argv->begin() + 3, "-Rpass-analysis=kernel-resource-usage");
}

bool gpu_native_unknown(std::string_view err) {
    return err.find("cannot determine") != std::string_view::npos || err.find("'native'") != std::string_view::npos || err.find(": native") != std::string_view::npos;
}

// (BLIT_ROCM_OPT: a folder in /opt's place, the tests'.)
const char* const kRocmPath = "${ROCM_PATH:+:$ROCM_PATH/bin:$ROCM_PATH/llvm/bin}:${BLIT_ROCM_OPT:-/opt}/rocm/bin:${BLIT_ROCM_OPT:-/opt}/rocm/llvm/bin";

std::vector<std::string> one_native_gpu(std::vector<std::string> argv) {
    const std::string native = "--offload-arch=native";
    if (std::ranges::find(argv, native) == argv.end()) return argv;
    // (Not two kinds of GPU, or nothing to ask: left to the compiler.)
    std::vector<std::string> out = {"sh", "-c",
                                    "g=$( (amdgpu-arch || rocm_agent_enumerator) 2>/dev/null | grep '^gfx' | grep -v '^gfx000$' | awk '!seen[$0]++')\n"
                                    "if [ \"$(echo \"$g\" | wc -l)\" -gt 1 ]; then\n"
                                    "  c=; for a in $g; do case \"$a\" in " + integrated_gpus("|") + ") ;; *) c=$a; break ;; esac; done\n"
                                    "  [ -n \"$c\" ] || c=$(echo \"$g\" | head -n 1)\n"
                                    "  n=$#; while [ $n -gt 0 ]; do w=$1; shift; n=$((n-1)); [ \"$w\" != " + native + " ] || w=--offload-arch=$c; set -- \"$@\" \"$w\"; done\n"
                                    "fi\nexec \"$@\"", "sh"};
    for (std::string& w : argv) out.push_back(std::move(w));
    return out;
}

std::vector<std::string> with_rocm_path(std::vector<std::string> argv) { return with_tools(kRocmPath, one_native_gpu(std::move(argv))); }

IsaView read_objdump(std::string_view text) {
    IsaView iv;
    AsmView& v = iv.v;
    i32 file = -1;
    u32 line = 0;
    auto mark = [&](u8 st) {
        const u32 at = static_cast<u32>(v.text.size());
        if (!v.style.empty() && v.style.back() == st) return;
        if (!v.off.empty() && v.off.back() == at) v.style.back() = st;
        else v.off.push_back(at), v.style.push_back(st);
    };
    each_line(text, [&](std::string_view raw) {
        const std::string_view t = trim(raw);
        if (t.empty() || t.starts_with("Disassembly of section") || t.find("file format") != std::string_view::npos) return;
        if (t.starts_with(';')) {
            // "; /path/k.hip:12" (where the next instructions are from), "; fn():" (which function's, inlined or not).
            const std::string_view s = trim(t.substr(1));
            const size_t colon = s.rfind(':');
            if (colon != std::string_view::npos && colon + 1 < s.size()) {
                const int n = number(s.substr(colon + 1));
                if (n >= 0) {
                    const std::string f(s.substr(0, colon));
                    auto it = std::find(iv.files.begin(), iv.files.end(), f);
                    if (it == iv.files.end()) iv.files.push_back(f), it = iv.files.end() - 1;
                    file = static_cast<i32>(it - iv.files.begin());
                    line = static_cast<u32>(n);
                }
            }
            return;
        }
        // "0000000000001900 <_Z5saxpyifPKfPf>:" a function.
        if (t.back() == ':' && t.find(" <") != std::string_view::npos && std::isxdigit(static_cast<unsigned char>(t.front()))) {
            const size_t lt = t.find(" <"), gt = t.rfind('>');
            mark(3);
            v.text += t.substr(lt + 2, gt == std::string_view::npos || gt < lt ? std::string_view::npos : gt - lt - 2);
            v.text += ":\n";
            v.places.line_done();
            v.line.push_back(0);
            iv.file.push_back(-1);
            iv.addr.push_back(0);
            file = -1, line = 0;
            return;
        }
        // An instruction: "s_load_b64 s[2:3], s[0:1], 0x0   // 000000001900: F4040080 F8000000 <sym+0x7c>".
        std::string_view insn = t, note;
        u64 addr = 0;
        if (const size_t sl = t.find("//"); sl != std::string_view::npos) {
            insn = trim(t.substr(0, sl));
            std::string_view c = trim(t.substr(sl + 2));
            const size_t colon = c.find(':');
            if (colon != std::string_view::npos) {
                std::from_chars(c.data(), c.data() + colon, addr, 16);
                c = trim(c.substr(colon + 1));
            }
            if (const size_t lt = c.find('<'); lt != std::string_view::npos) note = c.substr(lt);
        } else if (const size_t sc = t.find(';'); sc != std::string_view::npos) {
            insn = trim(t.substr(0, sc));
        }
        if (insn.empty()) return;
        mark(0);
        v.text += "    ";
        const size_t gap = insn.find_first_of(" \t");
        const std::string_view name = insn.substr(0, gap);
        v.text += name;
        if (gap != std::string_view::npos) {
            v.text.append(name.size() < 8 ? 8 - name.size() : 1, ' ');
            for (const char ch : trim(insn.substr(gap))) v.text += ch == '\t' ? ' ' : ch;
        }
        if (!note.empty()) {
            mark(4);
            v.text += "  ; ";
            v.text += note;
        }
        v.text += '\n';
        if (file >= 0) v.places.add(v.places.file(iv.files[static_cast<size_t>(file)]), line);
        v.places.line_done();
        v.line.push_back(file >= 0 ? line : 0);
        iv.file.push_back(file);
        iv.addr.push_back(addr);
    });
    if (!v.text.empty()) v.text.pop_back();
    return iv;
}

std::string code_object_arch(std::string_view notes) {
    const size_t at = notes.find("amdhsa.target:");
    if (at == std::string_view::npos) return {};
    const std::string_view l = trim(notes.substr(at, notes.find('\n', at) - at));
    // ("amdgcn-amd-amdhsa--gfx90a:xnack+"; from ROCm 10.2 "amdgpu12.50-amd-amdhsa-unknown-gfx1250".)
    const size_t gfx = l.rfind("-gfx");
    return gfx == std::string_view::npos ? std::string() : std::string(l.substr(gfx + 1, l.find_first_of("'\"", gfx) - gfx - 1));
}

void add_symbolized(IsaView* iv, std::string_view text) {
    // "0x3148", then for each call it is in, from the inside out, "wait()" and "/path/k.hip:12:5"; an empty line.
    std::unordered_map<u64, std::vector<std::pair<std::string_view, u32>>> found;
    std::vector<std::pair<std::string_view, u32>>* now = nullptr;
    bool name = false;
    each_line(text, [&](std::string_view raw) {
        const std::string_view t = trim(raw);
        if (t.empty()) return void(now = nullptr);
        if (!now) {
            u64 at = 0;
            if (t.starts_with("0x")) std::from_chars(t.data() + 2, t.data() + t.size(), at, 16);
            now = &found[at], now->clear(), name = true;
            return;
        }
        name = !name;
        if (!name) return;
        const size_t col = t.rfind(':'), line = col == std::string_view::npos || !col ? std::string_view::npos : t.rfind(':', col - 1);
        if (line == std::string_view::npos) return;
        if (const int n = number(t.substr(line + 1, col - line - 1)); n > 0) now->emplace_back(t.substr(0, line), static_cast<u32>(n));
    });
    LinePlaces all;
    for (size_t row = 0; row < iv->v.places.ends.size(); ++row) {
        const auto it = row < iv->addr.size() && iv->addr[row] ? found.find(iv->addr[row]) : found.end();
        if (it != found.end() && !it->second.empty())
            for (const auto& [file, line] : it->second) all.add(all.file(file), line);
        else
            for (const LinePlaces::Place& p : iv->v.places.of(row)) all.add(all.file(iv->v.places.files[p.file]), p.line);
        all.line_done();
    }
    iv->v.places = std::move(all);
}

std::vector<std::string> hip_flags_without_rocm(const std::string& stub) { return {"-nogpuinc", "-nogpulib", "-isystem", stub}; }

std::string hip_db_without_rocm(std::string_view db, const std::string& stub) {
    json::Doc doc;
    if (!doc.parse(std::string(db)) || !doc.root().is_array()) return {};
    const std::vector<std::string> flags = hip_flags_without_rocm(stub);
    json::Writer w;
    w.begin_array();
    for (const json::Value c : doc.root()) {
        w.begin_object();
        for (const json::Value m : c) {
            w.key(m.key());
            if (m.key() == "arguments" && m.is_array()) {
                w.begin_array();
                size_t i = 0;
                for (const json::Value a : m) {
                    w.value(a.str());
                    if (i++ == 0)
                        for (const std::string& f : flags) w.value(f);
                }
                w.end_array();
            } else if (m.key() == "command" && m.is_string()) {
                // (After its first word, quoted or not.)
                const std::string_view cmd = m.str();
                size_t end = 0;
                if (!cmd.empty() && (cmd[0] == '"' || cmd[0] == '\'')) {
                    end = cmd.find(cmd[0], 1);
                    end = end == std::string_view::npos ? cmd.size() : end + 1;
                } else end = std::min(cmd.find(' '), cmd.size());
                std::string out(cmd.substr(0, end));
                for (const std::string& f : flags)
                    out += " " + (f.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./=:+,-") == std::string::npos ? f : sh_quote(f));
                out += cmd.substr(end);
                w.value(out);
            } else {
                std::string raw;
                json::dump(raw, m);
                w.raw(raw);
            }
        }
        w.end_object();
    }
    w.end_array();
    return w.out + "\n";
}

bool gpu_failure_seen(std::string_view output) {
    // (AddressSanitizer in a kernel names its "amdgpu device": it stopped the program itself, and the driver knows nothing of it.)
    if (output.find("ERROR: AddressSanitizer: ") != std::string_view::npos) return gpu_fault_seen(output);
    for (const std::string_view sign : {"Memory access fault by GPU", "HSA_STATUS_ERROR", "hipError", "HIP error", "HIP failure", "Queue error", "GPU core dump",
                                        "HW Exception by GPU", "amdgpu", "hsa_queue", "Callback: Queue"})
        if (output.find(sign) != std::string_view::npos) return true;
    return false;
}

bool gpu_fault_seen(std::string_view output) {
    for (const std::string_view sign : {"Memory access fault by GPU", "HSA_STATUS_ERROR_MEMORY", "HSA_STATUS_ERROR_EXCEPTION", "HSA_STATUS_ERROR_ILLEGAL", "HW Exception by GPU"})
        if (output.find(sign) != std::string_view::npos) return true;
    return false;
}

std::string kernel_log_script(i64 since) {
    const std::string s = std::to_string(since);
    return "echo \"--- clock $(date +%s) $(cut -d' ' -f1 /proc/uptime 2>/dev/null)\"\n"
           "if command -v journalctl >/dev/null 2>&1; then echo '--- journal'; journalctl -k -o json --no-pager --since @" + s + " 2>&1 | tail -n 4000; fi\n"
           "echo '--- dmesg'; dmesg 2>&1 | grep -E -i 'amdgpu|drm|kfd|dmesg|not permitted' | tail -n 400\n";
}

namespace {

bool driver_line(std::string_view m) {
    std::string low(m);
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return low.find("amdgpu") != std::string::npos || low.find("drm") != std::string::npos || low.find("kfd") != std::string::npos;
}

bool telling_line(std::string_view m) {
    std::string low(m);
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* w : {"fault", "reset", "timeout", "timed out", "error", "hang", "fail"})
        if (low.find(w) != std::string::npos) return true;
    return false;
}

std::string since_text(double secs) {
    char b[32];
    std::snprintf(b, sizeof b, "+%.1f s", secs < 0 ? 0.0 : secs);
    return b;
}

}  // namespace

KernelLog read_kernel_log(std::string_view out, i64 since) {
    KernelLog k;
    double now = 0, uptime = -1;
    std::string section, journal_why, dmesg_why;
    bool journal_ok = false, dmesg_ok = false;
    std::vector<std::string> journal, dmesg;
    each_line(out, [&](std::string_view l) {
        if (l.starts_with("--- clock ")) {
            const std::string rest(l.substr(10));
            std::sscanf(rest.c_str(), "%lf %lf", &now, &uptime);
            return;
        }
        if (l == "--- journal" || l == "--- dmesg") {
            section = std::string(l.substr(4));
            return;
        }
        if (section == "journal") {
            if (l.starts_with("{")) {
                journal_ok = true;
                json::Doc d;
                if (!d.parse(std::string(l))) return;
                const json::Value msg = d.root()["MESSAGE"];
                if (!msg.is_string() || !driver_line(msg.str())) return;
                const double at = std::atof(std::string(d.root()["__REALTIME_TIMESTAMP"].str()).c_str()) * 1e-6;
                journal.push_back(since_text(at - static_cast<double>(since)) + "  " + std::string(trim(msg.str())));
            } else if (l.find("ermission") != std::string_view::npos || l.find("not seeing messages") != std::string_view::npos) {
                journal_why = "journalctl -k is not allowed (the systemd-journal group)";
            } else if (l.starts_with("-- No entries --")) {
                journal_ok = true;
            }
        } else if (section == "dmesg") {
            if (l.starts_with("dmesg:") || l.find("not permitted") != std::string_view::npos) {
                dmesg_why = "dmesg is not allowed (kernel.dmesg_restrict)";
                return;
            }
            dmesg_ok = true;
            // [ 12345.678901] amdgpu 0000:03:00.0: ...
            if (!l.starts_with("[")) return;
            const size_t close = l.find(']');
            if (close == std::string_view::npos) return;
            const double t = std::atof(std::string(l.substr(1, close - 1)).c_str());
            const double at = uptime >= 0 ? now - uptime + t : 0;
            if (uptime >= 0 && at + 1 < static_cast<double>(since)) return;  // (from before the run; a second's slack for the clocks)
            const std::string_view msg = trim(l.substr(close + 1));
            if (driver_line(msg)) dmesg.push_back(since_text(at - static_cast<double>(since)) + "  " + std::string(msg));
        }
    });
    // (The journal where it could be read and has the driver's lines; else dmesg's.)
    if (journal_ok && (!journal.empty() || !dmesg_ok)) k.lines = std::move(journal), k.read = true;
    else if (dmesg_ok) k.lines = std::move(dmesg), k.read = true;
    else if (journal_ok) k.read = true;
    if (!k.read) {
        k.why = journal_why;
        if (!dmesg_why.empty()) k.why += (k.why.empty() ? "" : ", and ") + dmesg_why;
        if (k.why.empty()) k.why = "neither journalctl nor dmesg answered";
    }
    if (k.lines.size() > 60) k.lines.erase(k.lines.begin(), k.lines.end() - 60);
    for (size_t i = 0; i < k.lines.size() && k.telling < 0; ++i)
        if (telling_line(k.lines[i])) k.telling = static_cast<int>(i);
    return k;
}

std::string isa_from_binary_script() {
    // The code objects are in the program's .hip_fatbin (a clang offload
    // bundle, compressed or not: the bundler reads both), or with the new
    // offloading driver in .llvm.offloading (llvm-objdump --offloading takes
    // them out). An object file (.o) holds a bundle the bundler reads as it is.
    // (No architecture chosen: the first the program names, or, of a bundle, the
    // first the bundler lists, which is not always the first in it and is the
    // one the tab says it shows: llvm 23 lists them in an order of its own.)
    // (Asked for a GPU the program has code for under a generic target's name only: that code.)
    std::string s = "asked=$a; g=; case \"${a%%:*}\" in " + generic_cases() + "esac; [ -n \"$a\" ] || a=$( (if llvm-readelf -S \"$p\" 2>/dev/null | grep -q '\\.hip_fatbin'; then llvm-objcopy --dump-section=.hip_fatbin=/dev/stdout \"$p\" /dev/null 2>/dev/null; else cat \"$p\"; fi) "
                    "| strings 2>/dev/null | grep -o 'amdgcn-amd-amdhsa--gfx[0-9a-z:+-]*' | head -n 1 | sed 's/.*--//'); [ -n \"$a\" ] || a=gfx; "
                    "d=$(mktemp -d \"${TMPDIR:-/tmp}/blit-isa.XXXXXX\") || exit 3; trap 'rm -rf \"$d\"' EXIT; "
                    "co=; "
                    "if llvm-readelf -S \"$p\" 2>/dev/null | grep -q '\\.hip_fatbin'; then "
                    "  llvm-objcopy --dump-section=.hip_fatbin=\"$d/fat\" \"$p\" \"$d/copy\" 2>/dev/null || objcopy -O binary --only-section=.hip_fatbin \"$p\" \"$d/fat\" || exit 3; "
                    "  in=\"$d/fat\"; "
                    "elif llvm-readelf -S \"$p\" 2>/dev/null | grep -q '\\.llvm\\.offloading'; then "
                    "  (cd \"$d\" && llvm-objdump --offloading \"$p\" >/dev/null 2>&1); "
                    "  for t in \"$a\" $g; do [ -n \"$co\" ] || for f in \"$d\"/*; do case \"$f\" in *\"$t\"*) co=\"$f\"; a=$t;; esac; done; done; "
                    "  [ -n \"$co\" ] || { echo \"blit-gpu-why: no code object for $a in $p\" >&2; ls \"$d\" | sed -n 's/.*amdgcn.*--\\(..*\\)$/blit-gpu-arch: \\1/p' >&2; exit 4; }; "
                    // (A code object by itself, ELF for AMD's GPUs, of the one architecture it says: Triton's .hsaco, ROCm's .co.)
                    "elif [ \"$(od -An -tx1 -j18 -N1 \"$p\" 2>/dev/null | tr -d ' \\n')\" = e0 ]; then co=\"$p\"; a=; "
                    "else in=\"$p\"; fi; "
                    "if [ -z \"$co\" ]; then "
                    "  command -v clang-offload-bundler > /dev/null || { echo 'blit-gpu-missing: clang-offload-bundler' >&2; exit 127; }; "
                    "  t=$(clang-offload-bundler --list --type=o --input=\"$in\" 2>&1) || { echo \"blit-gpu-why: $t\" >&2; exit 5; }; "
                    "  echo \"$t\" | sed -n 's/.*amdgcn.*--\\(..*\\)$/blit-gpu-arch: \\1/p' >&2; "
                    "  [ -n \"$asked\" ] || a=$(echo \"$t\" | sed -n 's/.*amdgcn.*--\\(..*\\)$/\\1/p' | head -n 1); "
                    "  tg=$(echo \"$t\" | grep \"amdgcn.*--$a\\$\" | head -n 1); "
                    "  [ -n \"$tg\" ] || [ -z \"$g\" ] || { tg=$(echo \"$t\" | grep \"amdgcn.*--$g\\$\" | head -n 1); [ -z \"$tg\" ] || a=$g; }; "
                    "  [ -n \"$tg\" ] || { echo \"blit-gpu-why: no code object for $a in $p\" >&2; exit 4; }; "
                    "  co=\"$d/co\"; clang-offload-bundler --unbundle --type=o --targets=\"$tg\" --input=\"$in\" --output=\"$co\" || exit 5; "
                    "fi; "
                    "mcpu=${a%%:*}; "
                    "llvm-objdump -d -l --no-show-raw-insn ${mcpu:+\"--mcpu=$mcpu\"} \"$co\" > \"$d/isa\" || exit 6; cat \"$d/isa\"; "
                    "echo '--- notes'; llvm-readelf --notes \"$co\" 2>/dev/null; "
                    // (Objdump says only the innermost place, a header's for each barrier: these ones' calls too.)
                    "echo '--- places'; sed -n -E '/s_barrier|_cmpx?_|saveexec|scratch|offset:.*s32/s/.*\\/\\/ *([0-9A-Fa-f]+):.*/0x\\1/p' \"$d/isa\" | llvm-symbolizer --obj=\"$co\" --inlines --print-address 2>/dev/null; exit 0";
    return s;
}

std::string registers_meant(std::string_view line) {
    if (trim(line).starts_with("s_set_vgpr_msb")) return {};
    std::string out(line);
    for (size_t open = out.find(" /*"); open != std::string::npos; open = out.find(" /*", open)) {
        const size_t shut = out.find("*/", open);
        if (shut == std::string::npos) break;
        const std::string means = out.substr(open + 3, shut - open - 3);
        size_t from = open;
        while (from > 0 && (std::isalnum(static_cast<unsigned char>(out[from - 1])) || std::string_view("[]:_").find(out[from - 1]) != std::string_view::npos)) --from;
        out.replace(from, shut + 2 - from, means);
        open = from + means.size();
    }
    return out;
}

InsnKind insn_kind(std::string_view m) {
    if (m.starts_with("s_waitcnt") || m.starts_with("s_wait_")) return InsnKind::kWait;
    if (m.starts_with("s_cbranch") || m.starts_with("s_branch") || m.starts_with("s_setpc") || m.starts_with("s_swappc") || m.starts_with("s_endpgm") ||
        m.starts_with("s_set_pc") || m.starts_with("s_swap_pc") || m.starts_with("s_add_pc") || m.starts_with("s_call")) return InsnKind::kBranch;
    if (m.starts_with("v_mfma") || m.starts_with("v_smfmac") || m.starts_with("v_wmma") || m.starts_with("v_swmmac")) return InsnKind::kMfma;
    if (m.starts_with("ds_")) return InsnKind::kLds;
    if (m.starts_with("s_load") || m.starts_with("s_buffer_load") || m.starts_with("s_store") || m.starts_with("s_buffer_store") || m.starts_with("s_dcache") ||
        m.starts_with("s_scratch") || m.starts_with("s_prefetch") || m.starts_with("s_buffer_prefetch"))
        return InsnKind::kSmem;
    if (m.starts_with("global_") || m.starts_with("buffer_") || m.starts_with("flat_") || m.starts_with("scratch_") || m.starts_with("image_") || m.starts_with("tbuffer_") ||
        m.starts_with("cluster_") || m.starts_with("tensor_"))
        return InsnKind::kVmem;
    if (m.starts_with("v_")) return InsnKind::kValu;
    if (m.starts_with("s_")) return InsnKind::kSalu;
    return InsnKind::kOther;
}

const char* insn_kind_name(InsnKind k) {
    switch (k) {
        case InsnKind::kSalu: return "SALU";
        case InsnKind::kValu: return "VALU";
        case InsnKind::kSmem: return "SMEM";
        case InsnKind::kVmem: return "VMEM";
        case InsnKind::kLds: return "LDS";
        case InsnKind::kMfma: return "MFMA";
        case InsnKind::kBranch: return "branch";
        case InsnKind::kWait: return "wait";
        default: return "other";
    }
}

std::string insn_key(std::string_view text) {
    std::string out;
    text = trim(text);
    if (const size_t sc = text.find(" ;"); sc != std::string_view::npos) text = trim(text.substr(0, sc));
    if (const size_t sl = text.find("//"); sl != std::string_view::npos) text = trim(text.substr(0, sl));
    bool space = false;
    for (const char c : text) {
        if (c == ' ' || c == '\t') {
            space = true;
            continue;
        }
        if (space && !out.empty()) out += ' ';
        space = false;
        out += c;
    }
    // (", " and "," alike.)
    std::string tidy;
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] == ' ' && i > 0 && out[i - 1] == ',') continue;
        tidy += out[i];
    }
    return tidy;
}


bool read_isa_samples(std::string_view csv, const std::string& prefix, IsaSamples* out, std::string* why) {
    std::vector<std::string> head;
    i64 c_insn = -1, c_where = -1, c_issued = -1, c_stall = -1;
    bool any = false;
    each_line(csv, [&](std::string_view l) {
        if (l.empty()) return;
        std::vector<std::string> f = csv_fields(l);
        if (head.empty()) {
            head = std::move(f);
            for (size_t c = 0; c < head.size(); ++c) {
                if (head[c] == "Instruction") c_insn = static_cast<i64>(c);
                else if (head[c] == "Instruction_Comment") c_where = static_cast<i64>(c);
                else if (head[c] == "Wave_Issued_Instruction") c_issued = static_cast<i64>(c);
                else if (head[c] == "Stall_Reason") c_stall = static_cast<i64>(c);
            }
            return;
        }
        if (c_insn < 0 || c_where < 0) return;
        auto cell = [&](i64 c) { return c >= 0 && static_cast<size_t>(c) < f.size() ? std::string_view(f[static_cast<size_t>(c)]) : std::string_view(); };
        std::string_view where = cell(c_where);
        if (const size_t arrow = where.rfind(" -> "); arrow != std::string_view::npos) where = where.substr(arrow + 4);
        const size_t colon = where.rfind(':');
        if (colon == std::string_view::npos || colon == 0) return;
        const int line = number(where.substr(colon + 1));
        if (line <= 0) return;
        InsnSamples& s = (*out)[prefix + std::string(where.substr(0, colon))][static_cast<u32>(line)][insn_key(cell(c_insn))];
        ++s.samples;
        any = true;
        if (c_issued >= 0) {
            s.issued_known = true;
            const std::string_view is = cell(c_issued);
            if (is == "1" || is == "true" || is == "True") ++s.issued;
        }
        if (c_stall >= 0) {
            std::string_view st = cell(c_stall);
            if (!st.empty() && st != "NONE" && st != "0") {
                if (st.starts_with("ROCPROFILER_PC_SAMPLING_INSTRUCTION_NOT_ISSUED_REASON_")) st.remove_prefix(54);
                ++s.stalls[std::string(st)];
            }
        }
    });
    if (c_insn < 0 || c_where < 0) return *why = "not rocprofv3's PC samples (no Instruction and Instruction_Comment columns)", false;
    if (!any) return *why = "no samples with a source line in it", false;
    return true;
}

}  // namespace blit
