// Arrays of a running Python (src/editor/pyarrays.hpp): what the hover and
// a comparison's page say of its answers; and the code that gives them, run
// by the machine's Python where that has NumPy, on NumPy's arrays and on a
// GPU library's, which is played: its arrays come over only when asked to,
// as CuPy's do, and a piece at a time.
#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "json.hpp"
#include "process.hpp"
#include "pyarrays.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static void has(const std::string& what, const std::string& got, const std::string& want) {
    if (got.find(want) == std::string::npos) check(what, got, "..." + want + "...");
}

// The rows, a line each; what is a NaN's in <>.
static std::string rows(const std::string& answer) {
    std::string out;
    for (const ArrayRow& r : py_array_rows("x", answer)) {
        u32 at = 0;
        for (const ArrayRow::Run& run : r.runs) {
            const std::string text = r.text.substr(at, run.end - at);
            out += run.kind == ArrayRow::kNan ? "<" + text + ">" : text;
            at = run.end;
        }
        out += "\n";
    }
    for (size_t at; (at = out.find("\xC2\xA0")) != std::string::npos;) out.replace(at, 2, " ");
    return out;
}

// The values played below.
static const char kSetup[] = R"(
import json, numpy as np, sys, types
cupy = types.ModuleType("cupy")
class ndarray:
    log = []
    def __init__(self, a): self.a = np.asarray(a)
    dtype = property(lambda s: s.a.dtype)
    shape = property(lambda s: s.a.shape)
    nbytes = property(lambda s: s.a.nbytes)
    device = "<CUDA Device 0>"
    def __getitem__(self, at): return ndarray(self.a[at])
    def __array__(self, *a, **k): raise TypeError("Implicit conversion to a NumPy array is not allowed. Please use `.get()`")
    def get(self):
        ndarray.log.append(self.a.size)
        return self.a
ndarray.__module__ = "cupy"
z = np.arange(12, dtype="f4").reshape(3, 4)
bad = z.copy(); bad[1, 2] = np.nan; bad[0, 0] = np.inf
names = {"np": np, "z": z, "bad": bad, "gpu": ndarray(bad), "line": np.arange(1000.), "flag": np.array([True, False, True, True]),
         "image": np.zeros((40, 60, 3), "u1"), "cube": np.arange(24).reshape(2, 3, 4), "big": np.ones((3000, 1000), "f4"), "none": np.zeros((0, 3)),
         "word": np.array(["a"]), "one": np.float32(1), "plain": [1, 2], "wave": np.array([3 + 4j, 0]), "days": np.array(["2020-01-02", "2021-01-01"], "M8[D]"), "third": np.array([1 / 3, 2])}
names["huge"] = ndarray(names["big"])
class Dask(ndarray): dask = {}
names["lazy"] = Dask(z)
)";

// The answers to these, and at last the most values that came over at once,
// from the machine's Python; {}: it has no NumPy.
static std::vector<std::string> answers(const std::vector<std::string>& asks) {
    std::string list;
    for (const std::string& a : asks) list += (list.empty() ? "" : ",") + a;
    ProcessSpec spec;
    spec.argv = {"python3", "-I", "-"};
    spec.in = spec.out = spec.err = Stdio::kPipe;
    std::string out, err;
    const std::string program = std::string(py_arrays_source()) + kSetup + "for ask in json.loads(r'''[" + list + "]'''):\n    print(answer(names, ask))\nprint(max(ndarray.log, default=0))\n";
    process_run(spec, &out, 60000, {}, program, &err);
    std::vector<std::string> lines;
    for (size_t at = 0, nl; (nl = out.find('\n', at)) != std::string::npos; at = nl + 1) lines.push_back(out.substr(at, nl - at));
    if (lines.size() != asks.size() + 1 && err.find("No module named 'numpy'") == std::string::npos) check("the machine's Python", err, "an answer to each");
    return lines.size() == asks.size() + 1 ? lines : std::vector<std::string>();
}

int main() {
    check("no array", rows(R"({"ok":false,"why":""})"), "");
    check("no JSON", rows("Traceback"), "");
    ArrayTolerance tol, exact;
    exact.ulp = 0;
    std::vector<std::string> names = {"z", "bad", "gpu", "line", "flag", "image", "cube", "huge", "none", "word", "one", "plain", "wave", "days", "lazy", "nope", "z.real", "gpu.a", "third"}, asks;
    for (const std::string& n : names) asks.push_back(py_array_ask_look(n));
    asks.push_back(py_array_ask_compare("z", "bad", tol));
    asks.push_back(py_array_ask_compare("gpu", "bad * 1.5", tol));
    asks.push_back(py_array_ask_compare("z", "z.T", tol));
    asks.push_back(py_array_ask_compare("z", "np.nextafter(z, np.float32(99))", exact));
    asks.push_back(py_array_ask_compare("z", "plain", tol));
    asks.push_back(py_array_ask_list());
    const std::vector<std::string> got = answers(asks);
    if (got.empty()) return std::printf("no NumPy here: %d failed\n", failed), failed != 0;
    std::map<std::string, std::string> said;
    for (size_t k = 0; k < names.size(); ++k) said[names[k]] = rows(got[k]);
    const std::string kLight = "\xE2\x96\x91\xE2\x96\x91", kHalf = "\xE2\x96\x92\xE2\x96\x92", kDark = "\xE2\x96\x93\xE2\x96\x93", kFull = "\xE2\x96\x88\xE2\x96\x88", kCross = "\xC3\x97";
    const std::string last = kDark + kFull + kFull + kFull + "\n";
    check("NumPy's", said["z"], "x: float32 (3, 4)\nnumpy.ndarray, 48 B\n0.0 to 11.0, mean 5.5\n      " + kLight + "\n" + kLight + kHalf + kHalf + kDark + "\n" + last);
    const std::string nans = "1.0 to 11.0, mean 6\n<1 NaN, at [1, 2]; 1 infinite>\n      " + kLight + "\n" + kLight + kHalf + "<" + kCross + kCross + ">" + kDark + "\n" + last;
    check("with a NaN and an infinity", said["bad"], "x: float32 (3, 4)\nnumpy.ndarray, 48 B\n" + nans);
    check("a GPU library's", said["gpu"], "x: float32 (3, 4)\ncupy.ndarray, 48 B, on CUDA Device 0\n" + nans);
    check("a large one's came over in pieces", std::stoll(got.back()) <= 1 << 20 && std::stoll(got.back()) > 1 << 19 ? "yes" : got.back(), "yes");
    check("all one value: no plot", said["huge"], "x: float32 (3000, 1000)\ncupy.ndarray, 11.44 MB, on CUDA Device 0\n1.0 everywhere\n");
    has("a line's range", said["line"], "x: float64 (1000,)\nnumpy.ndarray, 7.8 KB\n0.0 to 999.0, mean 499.5\n");
    check("a line's rows", std::to_string(std::ranges::count(said["line"], '\n')), "7");
    has("a line's last points at the top", said["line"], "\xE2\xA0\x9B\xE2\xA0\x89\n");
    has("truths", said["flag"], "0 to 1, 0.75 of them true\n");
    has("more than two axes", said["cube"], "0 to 23, mean 11.5\ndrawn: [0, :, :]\n");
    check("a picture of one colour", said["image"], "x: uint8 (40, 60, 3)\nnumpy.ndarray, 7.0 KB\n0 everywhere\n");
    check("empty", said["none"], "x: float64 (0, 3)\nnumpy.ndarray, 0 B\nno values\n");
    has("text", said["word"], "\nits values are not numbers\n");
    has("a long fraction, shortened", said["third"], "\n0.3333333 to 2.0, mean 1.16667\n");
    has("complex numbers", said["wave"], "\nsizes from 0.0 to 5.0, mean 2.5\n");
    has("dates", said["days"], "\n2020-01-02 to 2021-01-01\n");
    has("one not worked out", said["lazy"], "\nnot worked out yet (Dask): its values are not asked for\n");
    check("no arrays", said["one"] + said["plain"] + said["nope"], "");
    has("a member", said["gpu.a"], "x: float32 (3, 4)\nnumpy.ndarray");

    std::string why;
    size_t k = names.size();
    auto page = [&] { return why.clear(), py_array_compare_markdown("z", "bad", tol, got[k++], &why); };
    const std::string one = page();
    has("the two", one, "# `z` against `bad`\n\n- **A** `z`: float32 (3, 4), numpy.ndarray\n");
    has("how many", one, "**2 of 12 values differ (16.67%).** 1 of them is NaN in one and not the other.\n");
    has("the worst", one, "| [0, 0] | 0.0 | inf | inf | 2139095040 |\n| [1, 2] | 6.0 | nan | nan | - |\n");
    has("where", one, "Every difference is between [0, 0] and [1, 2]. Rows down, columns across:\n\n```text\n\xE2\x96\x88\xC2\xB7\xC2\xB7\xC2\xB7\n\xC2\xB7\xC2\xB7\xE2\x96\x88\xC2\xB7\n\xC2\xB7\xC2\xB7\xC2\xB7\xC2\xB7\n```\n");
    const std::string gpu = page();
    has("a GPU's against NumPy's", gpu, "- **A** `z`: float32 (3, 4), cupy.ndarray on CUDA Device 0\n");
    has("the largest", gpu, "| Absolute difference | 5.5 | [2, 3] | 11.0 | 16.5 |\n| Relative difference | 0.333333333 | [0, 1] | 1.0 | 1.5 |\n");
    check("shapes", page() + why, "their shapes differ: z is float32 (3, 4), numpy.ndarray, bad is float32 (4, 3), numpy.ndarray");
    has("ULPs", page(), "**12 of 12 values differ (100%).**");
    check("no array to compare", page() + why, "plain is no array: list");
    std::string list;
    for (const PyArray& a : py_array_list(got[k])) list += a.name == "gpu" || a.name == "z" ? a.name + " " + a.words + "; " : a.name + "; ";
    check("the arrays there", list, "bad; big; cube; days; flag; gpu float32 (3, 4) on CUDA Device 0; huge; image; lazy; line; none; third; wave; word; z float32 (3, 4); ");
    std::printf(failed ? "%d failed\n" : "pyarrays ok\n", failed);
    return failed != 0;
}
