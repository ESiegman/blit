#include "gpudebug.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "amdgpus.hpp"
#include "amdtools.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kStarted = "blit-debugger: gdb (", kNone = "blit-debugger: no ", kOld = "blit-debugger: old ";

i64 number(std::string_view s) { return std::atoll(std::string(s).c_str()); }

template <class F>
void each_line(std::string_view text, F&& f) {
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        f(text.substr(at, nl - at));
        at = nl + 1;
    }
}

// ---------------------------------------------------------------- rocgdb

std::string rocm_prepare() {
    // (The HIP runtime's code objects loaded at once, so that breakpoints in
    // kernels are placed before they run; the debug agent's support on. A
    // run configuration's env, exported before, wins.)
    return ": \"${HIP_ENABLE_DEFERRED_LOADING:=0}\" \"${HSA_ENABLE_DEBUG:=1}\"; export HIP_ENABLE_DEFERRED_LOADING HSA_ENABLE_DEBUG; "
           // (Loaded at once, the runtime wants code for every GPU, and aborts in
           // __hipRegisterFunction on one the program was not built for: a
           // desktop's integrated GPU beside its card. So, where the run
           // configuration chose no GPUs, only those the program's code is for are
           // shown it: the fatbin's targets, "hipv4-amdgcn-amd-amdhsa--gfx1100",
           // against rocm_agent_enumerator's GPUs, the CPU's gfx000 left out.)
           "if [ -z \"${ROCR_VISIBLE_DEVICES+x}${HIP_VISIBLE_DEVICES+x}\" ]; then "
           "e=$(command -v rocm_agent_enumerator || ls ${ROCM_PATH:+\"$ROCM_PATH/bin/rocm_agent_enumerator\"} /opt/rocm/bin/rocm_agent_enumerator 2>/dev/null | head -n 1); "
           // (Code for a generic target is code for each GPU it stands for.)
           "if [ -n \"$e\" ]; then t=$(grep -a -o 'amdgcn-amd-amdhsa--gfx[0-9a-z-]*' \"$BLIT_DEBUG_PROGRAM\" 2>/dev/null | sed 's/.*--//' | sort -u); "
           "i=0; v=; all=1; for a in $(\"$e\" 2>/dev/null | grep -v '^gfx000$'); do "
           "g=$a; case \"$a\" in " + generic_cases() + "esac; "
           "if printf '%s\\n' $t | grep -qx -e \"$a\" -e \"$g\"; then v=${v:+$v,}$i; else all=0; fi; i=$((i+1)); done; "
           "if [ $all = 0 ] && [ -n \"$v\" ]; then ROCR_VISIBLE_DEVICES=$v; export ROCR_VISIBLE_DEVICES; fi; fi; fi; ";
}

std::string nothing() { return {}; }

std::vector<GpuWave> rocm_waves(std::span<const std::string> said) { return read_gpu_waves(said[0]); }

GpuLanes rocm_lanes(std::span<const std::string> said) {
    GpuLanes l;
    l.known = gdb_number(said[0], &l.exec);
    l.count = gdb_number(said[1]);
    l.current = gdb_number(said[2]);
    // (A wave32 gives exec as 32 bits; wave64 as 64; no count: from exec's width.)
    if (const size_t x = said[0].find("0x"); l.count <= 0 && l.known) l.count = x != std::string::npos && said[0].size() - x > 12 ? 64 : 32;
    return l;
}

std::string rocm_choose(const GpuWave&, int lane) { return lane < 0 ? std::string() : "lane " + std::to_string(lane); }

std::string rocm_dispatch(std::string_view line) {
    constexpr std::string_view kMark = "AMDGPU Dispatch ";
    const size_t at = line.find(kMark);
    return at == std::string_view::npos ? std::string() : std::string(line.substr(at + kMark.size(), line.find(' ', at + kMark.size()) - at - kMark.size()));
}

std::string rocm_bytes(std::string_view space, std::string_view address, u64 count) { return "x/" + std::to_string(count) + "xb " + std::string(space) + "#" + std::string(address); }

// ("local#0x10": its space before the number.)
bool rocm_pointer(std::string_view printed, std::string* space, std::string* rest) {
    const size_t hash = printed.find("#0x");
    if (hash == std::string_view::npos) return false;
    size_t from = hash;
    while (from > 0 && (std::isalnum(static_cast<unsigned char>(printed[from - 1])) || printed[from - 1] == '_')) --from;
    return gpu_address_space(gpu_debuggers()[0], printed.substr(from), space, rest);
}

// ---------------------------------------------------------------- cuda-gdb

// What blit adds to cuda-gdb's DAP, which knows the program's threads alone
// (and choosing one of them takes the focus off the GPU, so that no warp's
// stack or variables could be asked for): its warps as threads after them,
// the one in focus the one that stopped, one chosen by its number; and a
// GPU's core dump opened as one. Written for the DAP of gdb 16, which
// cuda-gdb is from CUDA 13.2 on; an older one is left as it is, and says so.
constexpr std::string_view kCudaDap = R"py(
import importlib, re, sys
import gdb

def blit():
    bt, events, frames, launch, steps, server, startup, state = (importlib.import_module("gdb.dap." + m) for m in "bt events frames launch next server startup state".split())
    send, later, host_thread = server.send_gdb_with_response, launch._LaunchOrAttachDeferredRequest, state.set_thread
    base = 1 << 40  # (a warp's id: this, its device, SM and warp; for a frame's, its lane too)

    def focus():
        try:
            m = re.search(r"device (\d+), sm (\d+), warp (\d+), lane (\d+)", gdb.execute("cuda device sm warp lane", to_string=True))
        except gdb.error:
            return None
        return m and tuple(map(int, m.groups()))

    def warp_id(dev, sm, warp):
        return base + (dev << 24) + (sm << 12) + warp

    def warps():
        try:
            said = gdb.execute("info cuda warps device all sm all", to_string=True)
        except gdb.error:
            return
        at = None
        for line in said.splitlines():
            head = re.match(r"\s*Device (\d+) SM (\d+)", line)
            row = re.match(r"[ *]*(\d+)\s+0x", line)
            if head:
                at = tuple(map(int, head.groups()))
            elif at and row:
                yield (*at, int(row.group(1)))

    class Focused:  # gdb as dap/events.py and dap/frames.py see it: a warp in focus is the thread chosen
        def __init__(self, lanes):
            self.lanes = lanes

        def __getattr__(self, name):
            return getattr(gdb, name)

        def selected_thread(self):
            f = focus()
            if not f:
                return gdb.selected_thread()
            return type("Warp", (), {"global_num": warp_id(*f[:3]) + (f[3] + 1 << 48 if self.lanes else 0)})

    def set_thread(id):
        if id < base:
            return host_thread(id)
        lane, want = (id >> 48) - 1, (id >> 24 & 0xFFFF, id >> 12 & 0xFFF, id & 0xFFF)
        f = focus()
        if not f or f[:3] != want:
            startup.exec_and_log("cuda device %d sm %d warp %d" % want)
            f = focus()
        if lane >= 0 and f and f[3] != lane:
            startup.exec_and_log("cuda lane %d" % lane)

    def threads(**args):
        out = [{"id": t.global_num, "name": t.name or t.details or ""} for t in gdb.selected_inferior().threads()]
        return {"threads": out + [{"id": warp_id(*w), "name": "CUDA Warp %d:%d:%d" % w} for w in warps()]}

    def attach(*, program=None, pid=None, target=None, core=None, **args):
        def do():
            if program is not None:
                launch.file_command(program)
            if core is not None:
                with open(core, "rb") as f:
                    gpu = f.read(20)[18:] == bytes([190, 0])  # (EM_CUDA)
                command = ("target cudacore " if gpu else "core-file ") + core
            elif pid is not None:
                command = "attach " + str(pid)
            else:
                command = "target remote " + str(target)
            events.expect_process("attach")
            events.expect_stop("attach")
            startup.exec_and_log(command, True)
            if core is not None and events.inferior_running:  # (a GPU's: no event of its own)
                events.inferior_running = False
                events._expected_stop_reason = None
                server.send_event("stopped", {"reason": "attach", "threadId": events.gdb.selected_thread().global_num, "allThreadsStopped": True})

        return later(lambda: send(do))

    frames.gdb, events.gdb = Focused(True), Focused(False)
    for module in (state, bt, frames, steps):
        module.set_thread = set_thread
    for name in ("threads", "attach"):
        del server._commands[name]
    server.request("threads")(threads)
    server.request("attach", on_dap_thread=True)(attach)

try:
    blit()
except (AttributeError, ImportError):
    print("blit-debugger: old cuda-gdb", file=sys.stderr)
)py";

std::string cuda_arguments() { return " -iex " + sh_word("python exec(" + json::quoted(kCudaDap) + ")"); }

struct Triple {
    long long x = 0, y = 0, z = 0;
};
bool read_triple(std::string_view said, Triple* t) { return std::sscanf(std::string(said).c_str(), "(%lld,%lld,%lld)", &t->x, &t->y, &t->z) == 3; }

// The name a kernel's invocation or a frame starts with: up to its
// arguments, a template's own brackets passed over.
std::string kernel_name(std::string_view call) {
    int depth = 0;
    for (size_t i = 0; i < call.size(); ++i) {
        if (call[i] == '<') ++depth;
        else if (call[i] == '>') --depth;
        else if (call[i] == '(' && depth <= 0) return std::string(call.substr(0, i));
    }
    return std::string(call);
}

// The commands of `waves`, below: the focus, the kernels, the warps, and
// the threads, whose rows say which source line a PC is.
std::vector<GpuWave> cuda_waves(std::span<const std::string> said) {
    CudaFocus focus;
    const bool focused = read_cuda_focus(said[0], &focus);
    struct Kernel {
        std::string name, frame;
        Triple block;
    };
    // "*      0   0    1 Active 0x00000003 (3,1,1) (64,1,1) vadd(a=0x7fff..., n=168)"
    std::map<i64, Kernel> kernels;
    each_line(said[1], [&](std::string_view line) {
        std::vector<std::string_view> w = str_words(line);
        if (!w.empty() && w[0] == "*") w.erase(w.begin());
        const auto grid = std::ranges::find_if(w, [](std::string_view s) { return s.starts_with('('); });
        if (w.empty() || !std::isdigit(static_cast<unsigned char>(w[0][0])) || w.end() - grid < 3) return;
        Kernel k;
        k.frame = std::string(str_trim(line.substr(static_cast<size_t>(grid[2].data() - line.data())), " \t\r"));
        k.name = kernel_name(k.frame);
        (void)read_triple(grid[1], &k.block);
        kernels[number(w[0])] = std::move(k);
    });
    // "*  (0,0,0)   (0,0,0)     (0,0,0)  (31,0,0)    32 0x00007fff25a00630  vadd.cu    10"
    std::map<std::string, std::pair<std::string, u32>, std::less<>> place;
    each_line(said[3], [&](std::string_view line) {
        const size_t at = line.find(" 0x");
        if (at == std::string_view::npos || line.find('(') == std::string_view::npos) return;
        const std::string_view rest = line.substr(at + 1);
        const std::vector<std::string_view> w = str_words(rest);
        if (w.size() < 3 || !std::isdigit(static_cast<unsigned char>(w.back()[0]))) return;
        const size_t from = static_cast<size_t>(w[1].data() - rest.data()), to = static_cast<size_t>(w.back().data() - rest.data());
        place.emplace(w[0], std::pair(std::string(str_trim(rest.substr(from, to - from), " \t")), static_cast<u32>(number(w.back()))));
    });
    // "Device 0 SM 1", then "   1        0x000000ff           0xffffff00 0x00007fff25a00630      0  (2,0,0)               (32,0,0)"
    std::vector<GpuWave> out;
    i64 device = -1, sm = -1;
    each_line(said[2], [&](std::string_view line) {
        std::vector<std::string_view> w = str_words(line);
        if (w.size() == 4 && w[0] == "Device" && w[2] == "SM") {
            device = number(w[1]), sm = number(w[3]);
            return;
        }
        if (!w.empty() && w[0] == "*") w.erase(w.begin());
        if (device < 0 || w.size() < 7 || !w[1].starts_with("0x") || !w[3].starts_with("0x") || !w[5].starts_with('(')) return;  // (none in it: "<inactive>")
        const i64 warp = number(w[0]);
        GpuWave g;
        g.thread = cuda_warp_thread(device, sm, warp);
        g.unit = "device " + std::to_string(device) + " sm " + std::to_string(sm) + " warp " + std::to_string(warp);
        g.current = focused && focus.device == device && focus.sm == sm && focus.warp == warp;
        g.dispatch = std::string(w[4]);
        g.id = g.dispatch + ":" + std::to_string(device) + ":" + std::to_string(sm) + ":" + std::to_string(warp);
        g.group = std::string(w[5]);
        if (const auto k = kernels.find(number(w[4])); k != kernels.end()) {
            g.kernel = k->second.name, g.frame = k->second.frame;
            const Triple& in = k->second.block;
            // (A warp is 32 threads of the block in a row, on every NVIDIA GPU.)
            if (Triple first; read_triple(w[6], &first)) g.index = static_cast<int>((first.x + in.x * (first.y + in.y * first.z)) / 32);
        }
        if (const auto p = place.find(w[3]); p != place.end()) g.file = p->second.first, g.line = p->second.second;
        out.push_back(std::move(g));
    });
    return out;
}

std::string cuda_choose(const GpuWave& w, int lane) {
    return "cuda device " + std::to_string(w.thread >> 24 & 0xFFFF) + " sm " + std::to_string(w.thread >> 12 & 0xFFF) + " warp " + std::to_string(w.thread & 0xFFF) +
           (lane < 0 ? "" : " lane " + std::to_string(lane));
}

struct CudaLane {
    GpuLane lane;
    std::string exception;
};
std::vector<CudaLane> cuda_lane_rows(std::string_view said) {
    // "*  5 active 0x00007fff25a00630   (5,0,0) Warp Illegal Address"
    std::vector<CudaLane> out;
    each_line(said, [&](std::string_view line) {
        std::vector<std::string_view> w = str_words(line);
        const bool current = !w.empty() && w[0] == "*";
        if (current) w.erase(w.begin());
        if (w.size() < 2 || !std::isdigit(static_cast<unsigned char>(w[0][0]))) return;
        CudaLane l;
        l.lane.lane = static_cast<int>(number(w[0]));
        l.lane.current = current;
        l.lane.active = w[1] == "active";
        const auto pos = std::ranges::find_if(w, [](std::string_view s) { return s.starts_with('('); });
        if (pos != w.end()) {
            l.lane.pos = std::string(*pos);
            const std::string_view after = str_trim(line.substr(static_cast<size_t>(pos->data() + pos->size() - line.data())), " \t\r");
            if (after != "None") l.exception = std::string(after);
        }
        out.push_back(std::move(l));
    });
    return out;
}

GpuLanes cuda_lanes(std::span<const std::string> said) {
    GpuLanes out;
    const std::vector<CudaLane> rows = cuda_lane_rows(said[0]);
    if (rows.empty()) return out;
    out.known = true;
    out.count = static_cast<i64>(rows.size());
    for (const CudaLane& l : rows) {
        if (l.lane.active && l.lane.lane < 64) out.exec |= u64{1} << l.lane.lane;
        if (l.lane.current) out.current = l.lane.lane;
        if (!l.exception.empty() && out.fault < 0) out.fault = l.lane.lane, out.exception = l.exception;
    }
    return out;
}

std::vector<GpuLane> cuda_positions(std::string_view said) {
    std::vector<GpuLane> out;
    for (CudaLane& l : cuda_lane_rows(said)) out.push_back(std::move(l.lane));
    return out;
}

// One lane's registers: "R0             0xac                172".
GpuVectorRegs cuda_registers(std::string_view said) {
    GpuVectorRegs r;
    each_line(said, [&](std::string_view line) {
        const std::vector<std::string_view> w = str_words(line);
        if (w.size() < 2 || w[0].size() < 2 || w[0][0] != 'R' || !std::ranges::all_of(w[0].substr(1), [](unsigned char c) { return std::isdigit(c); }) || !w[1].starts_with("0x")) return;
        r.names.emplace_back(w[0]);
        r.values.push_back({static_cast<u32>(std::strtoull(std::string(w[1]).c_str(), nullptr, 16))});
    });
    return r;
}

// "*      0   0    1 Active ...", a kernel's row: its number.
std::string cuda_kernel(std::string_view line) {
    std::vector<std::string_view> w = str_words(line);
    if (!w.empty() && w[0] == "*") w.erase(w.begin());
    return w.size() < 8 || !std::ranges::all_of(w[0], [](unsigned char c) { return std::isdigit(c); }) || !w[4].starts_with("0x") || !w[5].starts_with('(') ? std::string() : std::string(w[0]);
}

std::string cuda_bytes(std::string_view space, std::string_view address, u64 count) { return "x/" + std::to_string(count) + "xb (@" + std::string(space.empty() ? "generic" : space) + " char*)" + std::string(address); }

// ("(@shared int (*)[64]) 0x0", "(@generic float * @parameter) 0x7fff...": the
// first word is what is pointed at, any after it where the pointer is kept.)
bool cuda_pointer(std::string_view printed, std::string* space, std::string* rest) {
    const size_t at = printed.find("(@"), value = printed.rfind(") 0x");
    if (at == std::string_view::npos || value == std::string_view::npos || value < at) return false;
    const std::string_view name = printed.substr(at + 2, printed.find(' ', at) - at - 2);
    if (name == "generic" || name == "global") return false;  // (an address as any other)
    return gpu_address_space(gpu_debuggers()[1], std::string(name) + "#" + std::string(printed.substr(value + 2)), space, rest);
}

}  // namespace

i64 cuda_warp_thread(i64 device, i64 sm, i64 warp) { return (i64{1} << 40) + (device << 24) + (sm << 12) + warp; }

bool read_cuda_focus(std::string_view said, CudaFocus* out) {
    // "device 0, sm 1, warp 1, lane 0"
    const size_t at = said.find("device ");
    long long d, s, w, l;
    if (at == std::string_view::npos || std::sscanf(std::string(said.substr(at)).c_str(), "device %lld, sm %lld, warp %lld, lane %lld", &d, &s, &w, &l) != 4) return false;
    *out = {d, s, w, l};
    return true;
}

std::span<const GpuDebugger> gpu_debuggers() {
    static const std::string kRocgdb = "${ROCM_PATH:+\"$ROCM_PATH/bin/rocgdb\"} /opt/rocm/bin/rocgdb $(" + rocm_newest_command("/bin/rocgdb") + ")";
    static const std::vector<GpuDebugger> kAll = {
        {
            .name = "rocgdb",
            .api = "HIP",
            .code = "hipFatBinSegmen[t]",
            .mark = "AMDGPU Wave",
            .words = {},
            .prepare = rocm_prepare,
            .places = kRocgdb,
            .arguments = nothing,
            .needs = {},
            .waves = {"info threads"},
            .read_waves = rocm_waves,
            .lanes = {"p/x $exec", "p $_lane_count", "p $_lane"},
            .read_lanes = rocm_lanes,
            .positions = "info lanes",
            .read_positions = read_gpu_lanes,
            .choose = rocm_choose,
            .framed = true,
            .registers = "info registers vector",
            .registers_each = false,
            .read_registers = read_vector_registers,
            .sections = {{"Dispatches (Enter on one: its waves)", "info dispatches"}, {"Agents", "info agents"}, {"Queues", "info queues"}},
            .dispatch_of = rocm_dispatch,
            .stop_at_errors = "catch hiperr",
            .error_frame = "__hipOnError",
            .error_value = "p $_hiperr",
            .spaces = {"global", "local", "private_lane", "private_wave", "generic"},
            .spaces_hint = "local#, private_lane#",
            .read_bytes = rocm_bytes,
            .pointer_space = rocm_pointer,
            .own_memory = false,
        },
        {
            .name = "cuda-gdb",
            .api = "CUDA",
            .code = "nvFatBinSegmen[t]",
            .mark = "CUDA Warp",
            .words = {.wave = "warp", .waves = "warps", .group = "block", .dispatch = "kernel", .dispatches = "kernels", .item = "thread"},
            .prepare = nothing,
            .places = "${CUDA_HOME:+\"$CUDA_HOME/bin/cuda-gdb\"} ${CUDA_PATH:+\"$CUDA_PATH/bin/cuda-gdb\"} /usr/local/cuda/bin/cuda-gdb /opt/cuda/bin/cuda-gdb "
                      "$(ls -d /usr/local/cuda-*/bin/cuda-gdb 2>/dev/null | sort -t- -k2 -V | tail -n 1)",
            .arguments = cuda_arguments,
            .needs = "cuda-gdb of CUDA 13.2 or newer, with Python",
            .waves = {"cuda device sm warp lane", "info cuda kernels", "info cuda warps device all sm all", "info cuda threads kernel all block all thread all"},
            .read_waves = cuda_waves,
            .lanes = {"info cuda lanes"},
            .read_lanes = cuda_lanes,
            .positions = "info cuda lanes",
            .read_positions = cuda_positions,
            .choose = cuda_choose,
            .framed = false,
            .registers = "info registers general",
            .registers_each = true,
            .read_registers = cuda_registers,
            .sections = {{"Kernels (Enter on one: its warps)", "info cuda kernels"}, {"Devices", "info cuda devices"}, {"SMs", "info cuda sms"}},
            .dispatch_of = cuda_kernel,
            .stop_at_errors = "set cuda api_failures stop",
            .error_frame = "cudbgReportDriverApiError",
            .error_value = "",
            .spaces = {"global", "shared", "local", "parameter", "constant", "generic"},
            .spaces_hint = "shared#, local#",
            .read_bytes = cuda_bytes,
            .pointer_space = cuda_pointer,
            .own_memory = true,
        },
    };
    return kAll;
}

const GpuDebugger* gpu_debugger_started(std::string_view errors) {
    for (const GpuDebugger& g : gpu_debuggers())
        if (errors.find(std::string(kStarted) + std::string(g.name) + ")") != std::string_view::npos) return &g;
    return nullptr;
}

std::string gpu_debugger_trouble(std::string_view errors) {
    for (const GpuDebugger& g : gpu_debuggers()) {
        const std::string name(g.name), api(g.api);
        if (errors.find(std::string(kNone) + name + "\n") != std::string_view::npos)
            return "The program runs " + api + " kernels, but " + name + " is not installed: only its CPU code is debugged";
        if (errors.find(std::string(kOld) + name) != std::string_view::npos)
            return "This " + name + " is too old for the GPU's " + std::string(g.words.waves) + " to be shown (it needs the " + std::string(g.needs) + "): only the CPU code's threads are";
    }
    return {};
}

std::string gpu_debugger_script() {
    std::string out;
    for (const GpuDebugger& g : gpu_debuggers()) {
        const std::string name(g.name);
        // (A kernel's line is not known until its code object is loaded, after
        // the program has started: gdb is told to keep such a breakpoint
        // pending, which in DAP it refused, so kernel breakpoints never stopped.)
        const std::string run = "$d -q -iex 'set breakpoint pending on'" + g.arguments() + " -i dap";
        out += "if [ -n \"$BLIT_DEBUG_PROGRAM\" ] && grep -q -a -m1 '" + std::string(g.code) + "' \"$BLIT_DEBUG_PROGRAM\" 2>/dev/null; then " + g.prepare() + "for d in " + name + " " +
               std::string(g.places) + "; do if command -v $d >/dev/null 2>&1; then echo '" + std::string(kStarted) + name +
               ")' >&2; command -v stdbuf >/dev/null 2>&1 && exec stdbuf -oL " + run + "; exec " + run + "; fi; done; echo '" + std::string(kNone) + name + "' >&2; fi; ";
    }
    return out;
}

namespace {
std::string either(std::string_view GpuDebugger::*what) {
    std::string out;
    for (const GpuDebugger& g : gpu_debuggers()) out += (out.empty() ? "" : " or ") + std::string(g.*what);
    return out;
}
}  // namespace

std::string gpu_debugger_names() { return either(&GpuDebugger::name); }
std::string gpu_debugger_apis() { return either(&GpuDebugger::api); }

bool gpu_address_space(const GpuDebugger& g, std::string_view typed, std::string* space, std::string* rest) {
    while (!typed.empty() && typed.front() == ' ') typed.remove_prefix(1);
    for (const std::string_view k : g.spaces) {
        if (!typed.starts_with(k) || typed.size() <= k.size() || typed[k.size()] != '#') continue;
        *space = k == "global" ? std::string() : std::string(k);
        *rest = std::string(typed.substr(k.size() + 1));
        return true;
    }
    return false;
}

u64 gdb_readable(std::string_view why, u64 address, u64 count) {
    // "Cannot access memory at address local#0x10000", "... failed to read shared memory at address 0x100 size 1, ...", "Generic memory address 0x7fff... is not available"
    const size_t at = why.find(" address ");
    if (at == std::string_view::npos) return 0;
    std::string_view where = why.substr(at + 9);
    where = where.substr(0, where.find(' '));
    const size_t x = where.find("0x");
    if (x == std::string_view::npos) return 0;
    const u64 stopped = std::strtoull(std::string(where.substr(x)).c_str(), nullptr, 16);
    return stopped > address && stopped - address < count ? stopped - address : 0;
}

void gpu_registers_add(GpuVectorRegs* all, const GpuVectorRegs& lane, size_t at, size_t lanes) {
    for (size_t i = 0; i < lane.names.size(); ++i) {
        auto it = std::ranges::find(all->names, lane.names[i]);
        if (it == all->names.end()) {
            all->names.push_back(lane.names[i]);
            all->values.emplace_back(lanes, 0u);
            it = all->names.end() - 1;
        }
        std::vector<u32>& row = all->values[static_cast<size_t>(it - all->names.begin())];
        if (at < row.size() && !lane.values[i].empty()) row[at] = lane.values[i][0];
    }
    all->missing.resize(lanes, true);
    if (at < lanes) all->missing[at] = lane.names.empty();
}

}  // namespace blit
