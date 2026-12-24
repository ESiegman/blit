// Proton's profiles read (src/editor/proton.hpp), in the shapes its writers
// have (triton/third_party/proton/csrc/lib/Data/Dump: Hatchet's tree as JSON
// and as MessagePack, the Chrome trace), for the two kinds of GPU it knows.
// Written by hand after those: no recording of a real GPU's is among them.
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "json.hpp"
#include "profile.hpp"
#include "proton.hpp"

using namespace blit;

namespace {

int failed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

// A JSON text as MessagePack, the way Proton's packer writes it (the
// smallest form of each, a node's keys as they come).
void pack(const json::Value& v, std::string* out) {
    auto head = [&](size_t n, int fix, int most, int wide) {
        if (n <= static_cast<size_t>(most)) return void(*out += static_cast<char>(fix | static_cast<int>(n)));
        *out += static_cast<char>(wide);
        *out += static_cast<char>(n >> 8), *out += static_cast<char>(n);
    };
    auto text = [&](std::string_view s) { head(s.size(), 0xa0, 31, 0xda), *out += s; };
    if (v.is_object()) {
        head(v.size(), 0x80, 15, 0xde);
        // (A node's frame is first there, its children last.)
        const bool node = v["frame"].exists();
        for (const std::string_view k : {"frame", "metrics", "children"})
            if (node) text(k), pack(v[k], out);
        for (const json::Value m : v)
            if (!node) text(m.key()), pack(m, out);
    } else if (v.is_array()) {
        head(v.size(), 0x90, 15, 0xdc);
        for (const json::Value e : v) pack(e, out);
    } else if (v.is_string()) {
        text(v.str());
    } else if (const double d = v.number(); d != static_cast<double>(v.integer())) {
        u64 bits;
        std::memcpy(&bits, &d, 8);
        *out += static_cast<char>(0xcb);
        for (int s = 56; s >= 0; s -= 8) *out += static_cast<char>(bits >> s);
    } else {
        const u64 n = static_cast<u64>(v.integer());
        const int log = n < 0x80 ? -1 : n < 0x100 ? 0 : n < 0x10000 ? 1 : n >> 32 ? 3 : 2;
        if (log >= 0) *out += static_cast<char>(0xcc + log);
        for (int s = log < 0 ? 0 : (8 << log) - 8; s >= 0; s -= 8) *out += static_cast<char>(n >> s);
    }
}
std::string packed(const std::string& text) {
    json::Doc d;
    if (!d.parse(text)) return "not JSON";
    std::string out;
    pack(d.root(), &out);
    return out;
}

const std::map<std::string, std::pair<std::string, u32>> kKernels{{"scale_add", {"/w/scale.py", 6}}, {"softmax", {"/w/more.py", 40}}};

std::string read(const std::string& bytes, bool kernels = true) {
    if (!proton_profile(bytes)) return "not Proton's";
    Profile p;
    p.program = "run";
    std::string why;
    if (!parse_proton(bytes, kernels ? kKernels : decltype(kKernels){}, &p, &why)) return "error: " + why;
    p.finish();
    std::string out = p.kind + " " + std::to_string(p.weight) + " " + p.unit + " of " + std::to_string(p.samples);
    for (const ProfileThread& t : p.by_thread) out += "; " + t.name + " " + std::to_string(t.weight);
    for (const auto& [file, lines] : p.lines)
        for (const auto& [line, l] : lines) out += " | " + file.substr(file.rfind('/') + 1) + ":" + std::to_string(line) + " " + std::to_string(l.self) + "/" + std::to_string(l.total) + (l.hits ? " x" + std::to_string(l.hits) : "");
    if (p.isa)
        for (const auto& [file, lines] : *p.isa)
            for (const auto& [line, insns] : lines)
                for (const auto& [why_not, n] : insns.at("").stalls) out += " | " + std::to_string(line) + " " + why_not + " " + std::to_string(n);
    for (const u32 f : p.by_self())
        if (p.funcs[f].self) out += " | " + p.funcs[f].name + (p.funcs[f].own ? "" : " (a library's)") + " " + std::to_string(p.funcs[f].self);
    if (!p.note.empty()) out += " | " + p.note.substr(0, 25);
    return out;
}

std::string node(const std::string& name, const std::string& metrics, const std::string& children = "") {
    return R"({"children":[)" + children + R"(],"frame":{"name":")" + name + R"(","type":"function"},"metrics":{)" + metrics + "}}";
}
std::string tree(const std::string& children) { return "[" + node("ROOT", R"~("count":0,"time (ns)":0)~", children) + R"(,{"CUDA":{"0":{"arch":"80","num_sms":108}}}])"; }
std::string kernel(const std::string& name, const char* gpu, int id, int ns, int count, const std::string& children = "") {
    return node(name, "\"count\":" + std::to_string(count) + ",\"device_id\":\"" + std::to_string(id) + "\",\"device_type\":\"" + gpu + "\",\"time (ns)\":" + std::to_string(ns), children);
}

}  // namespace

int main() {
    // ---- the time of each kernel, under the Python that launched it, on two GPUs; what Proton ran for its own metrics left out
    const std::string timed = tree(node("/w/train.py:30@main", "", node("/w/train.py:12@step", "", kernel("scale_add", "CUDA", 0, 3000, 3) + "," + kernel("aten::add", "CUDA", 1, 500, 1) + "," +
                                                                                                       node("__proton_launch_metadata", "", kernel("cuda_kernel", "CUDA", 0, 9999, 1)) + "," +
                                                                                                       node("/v/lib/python3.12/site-packages/torch/nn.py:7@forward", "", kernel("softmax", "CUDA", 0, 1000, 2)))) +
                                   "," + node("evaluate", R"("accuracy":0.5)", kernel("scale_add", "CUDA", 0, 100, 1)));
    const std::string funcs = " | scale_add 3100 | softmax 1000 | aten::add 500";
    check("each kernel's time, at its definition and at the launch", read(timed), "gpu 4600 ns of 7; CUDA 0 4100; CUDA 1 500 | nn.py:7 0/1000 x2 | more.py:40 1000/1000 x2 | scale.py:6 3100/3100 x4 | train.py:12 0/4500 x4 | train.py:30 0/4500" + funcs);
    check("the same as MessagePack", read(packed(timed)), read(timed));
    check("a cut MessagePack", read(packed(timed).substr(0, 200)), "error: its MessagePack is cut short");
    check("no Triton cache: at the launch alone", read(tree(kernel("scale_add", "HIP", 0, 100, 1)), false), "gpu 100 ns of 1; HIP 0 100 | scale_add 100 | no source lines in it: Tr");

    // ---- PC samples: the kernel's own lines, and what they waited for
    auto line = [](const std::string& at, int n, const std::string& stalls) { return node(at, "\"num_samples\":" + std::to_string(n) + ",\"num_stalled_samples\":" + std::to_string(n / 2) + stalls); };
    check("PC samples of an NVIDIA GPU", read(tree(node("test", "", kernel("scale_add", "CUDA", 0, 2000, 1, line("/w/scale.py:12@scale_add", 30, R"(,"stalled_wait":10,"stalled_long_scoreboard":5,"stalled_other":0)") + "," + line("/w/scale.py:10@scale_add", 12, "") + "," + line("/w/util.py:3@clip", 4, ""))))),
          "gpusamples 46 samples of 46; CUDA 0 46 | scale.py:6 0/4 | scale.py:10 12/12 | scale.py:12 30/30 | util.py:3 4/4 | 12 long_scoreboard 5 | 12 wait 10 | scale_add 42 | clip 4");
    check("PC samples of an AMD GPU", read(packed(tree(kernel("scale_add", "HIP", 1, 2000, 1, line("/w/scale.py:12@scale_add", 300, R"(,"stalled_waitcnt":140,"stalled_not_Selected":7)"))))),
          "gpusamples 300 samples of 300; HIP 1 300 | scale.py:12 300/300 | 12 not_Selected 7 | 12 waitcnt 140 | scale_add 300");
    check("samples with no lines: the kernel's", read(tree(node("softmax", R"("num_samples":9,"device_id":"0","device_type":"HIP")"))), "gpusamples 9 samples of 9; HIP 0 9 | more.py:40 9/9 | softmax 9");

    // ---- its instrumentation's cycles, by the kernel's own scopes; and scopes timed on the CPU, each without those in it
    check("cycles", read(tree(kernel("scale_add", "HIP", 0, 10, 1, node("load", R"("cycles":700,"normalized_cycles":7.5,"device_id":"0","device_type":"1")") + "," + node("exp", R"("cycles":300,"normalized_cycles":3.0,"device_id":"0","device_type":"1")")))),
          "gpucycles 1000 cycles of 2; GPU 0 1000 | scale.py:6 0/1000 | load 700 | exp 300");
    check("the CPU's time", read(tree(node("outer", R"~("cpu_time (ns)":1000)~", node("/w/a.py:3@f", "", node("inner", R"~("cpu_time (ns)":400)~"))))), "time 1000 ns of 2; CPU 1000 | a.py:3 0/400 | outer 600 | inner 400");

    // ---- the Chrome trace: each launch where it was in time, on its stream
    auto event = [](const char* cat, const char* name, double ts, double dur, int tid, const char* stack) {
        return std::string(R"({"args":{"call_stack":[)") + stack + R"(]},"cat":")" + cat + R"(","dur":)" + std::to_string(dur) + R"(,"name":")" + name + R"(","ph":"X","pid":0,"tid":)" + std::to_string(tid) + R"(,"ts":)" + std::to_string(ts) + "}";
    };
    const std::string trace = R"({"baseTimeNanoseconds":1766570000000000000,"displayTimeUnit":"us","traceEvents":[{"args":{"name":"GPU Stream 7"},"name":"thread_name","ph":"M","pid":0,"tid":2007},)" +
                              event("scope", "step", 0, 90, 1, R"("ROOT","step")") + "," + event("kernel", "scale_add", 10, 2.5, 2007, R"("ROOT","/w/train.py:12@step","scale_add")") + "," +
                              event("kernel", "scale_add", 20, 1.5, 2007, R"("ROOT","/w/train.py:12@step","scale_add")") + "," + event("kernel", "cuda_kernel", 30, 9, 2007, R"("ROOT","__proton_launch_metadata","cuda_kernel")") + "]}";
    check("the Chrome trace", read(trace), "gpu 4000 ns of 2; GPU Stream 7 4000 | scale.py:6 4000/4000 x2 | train.py:12 0/4000 x2 | scale_add 4000");
    {
        Profile p;
        std::string why;
        parse_proton(trace, kKernels, &p, &why);
        char at[64] = "";
        if (p.timeline.size() == 2) std::snprintf(at, sizeof at, "%.1f %.1f us over %.1f", p.timeline[0].t * 1e6, p.timeline[1].t * 1e6, p.seconds * 1e6);
        check("each launch in time", at, "10.0 20.0 us over 11.5");
    }

    // ---- what is not
    check("nothing recorded", read("[" + node("ROOT", R"~("count":0,"time (ns)":0)~") + ",{}]"), "error: nothing measured in it (Proton found no GPU to profile, or no kernel ran while it did)");
    check("a trace with no kernels", read(R"({"displayTimeUnit":"us","traceEvents":[)" + event("scope", "step", 0, 90, 1, R"("ROOT","step")") + "]}"), "error: no kernel ran while Proton was recording");
    for (const char* const other : {"", "[]", "[1,2]", R"([{"name":"x"}])", R"({"traceEvents":[{"name":"ExecuteCompiler","ph":"X"}]})", "main;f 12\n", "\x92\x83"}) check(std::string("not Proton's: ") + other, read(other), "not Proton's");
    std::string deep = kernel("scale_add", "HIP", 0, 5, 1);
    for (int i = 0; i < 250; ++i) deep = node("/w/r.py:" + std::to_string(i + 1) + "@f", "", deep);
    check("a Python stack 250 calls deep", read(packed(tree(deep))).substr(0, 14), "gpu 5 ns of 1;");
    check("MessagePack's kinds", msgpack_json(std::string("\x9b\x01\xff\xd0\x80\xd1\xff\x00\xcd\x01\x00\xca\x3f\x80\x00\x00\xc0\xc2\xc3\xa1\"\x81\xa1k\x90", 25)), R"([1,-1,-128,-256,256,1,null,false,true,"\"",{"k":[]}])");

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("Proton: ok\n");
    return 0;
}
