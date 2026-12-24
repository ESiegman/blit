#include "filterread.hpp"

#include <algorithm>
#include <charconv>
#include <complex>
#include <cmath>
#include <map>
#include <optional>
#include <set>

#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// Numbers written one after the other ("NaN" and "Inf" too: refused later,
// when the filter is asked for).
std::vector<double> numbers(std::string_view s) {
    std::vector<double> out;
    for (const std::string_view word : str_split(s, ' ')) {
        if (word.empty()) continue;
        double v = 0;
        const char* const end = word.data() + word.size();
        if (const auto r = std::from_chars(word.data() + (word[0] == '+'), end, v); r.ec != std::errc() || r.ptr != end) return {};
        out.push_back(v);
    }
    return out;
}

std::optional<FilterSection> section(std::vector<double> b, std::vector<double> a) {
    if (b.empty() || a.empty() || a[0] == 0) return {};
    const double by = a[0];
    if (by != 1) {
        for (double& v : b) v /= by;
        for (double& v : a) v /= by;
    }
    a.erase(a.begin());
    return FilterSection{std::move(b), std::move(a)};
}

bool of_sections(const std::vector<double>& sos, const std::vector<double>& g, Filter* f) {
    if (sos.empty() || sos.size() % 6 || g.size() > sos.size() / 6 + 1) return false;
    double by = 1;
    for (const double v : g) by *= v;
    for (size_t i = 0; i < sos.size(); i += 6) {
        const double* const r = sos.data() + i;
        std::optional<FilterSection> s = section({r, r + 3}, {r + 3, r + 6});
        if (!s) return false;
        f->sections.push_back(std::move(*s));
    }
    for (double& v : f->sections[0].b) v *= by;
    return true;
}

std::vector<std::complex<double>> complex_numbers(std::string_view s) {
    const std::vector<double> v = numbers(s);
    std::vector<std::complex<double>> out;
    for (size_t i = 0; i + 1 < v.size(); i += 2) out.emplace_back(v[i], v[i + 1]);
    return out;
}

std::string what_it_is(const Filter& f) {
    if (f.fir() && f.sections.size() == 1) return "FIR, " + std::to_string(f.sections[0].b.size()) + " taps";
    size_t n = 0;
    for (const FilterSection& s : f.sections) {
        const auto last = [](const std::vector<double>& v) {
            size_t k = v.size();
            while (k && v[k - 1] == 0) --k;
            return k;
        };
        n += std::max(last(s.b) ? last(s.b) - 1 : 0, last(s.a));
    }
    std::string s = "order " + std::to_string(n);
    if (f.sections.size() > 1) s += ", " + std::to_string(f.sections.size()) + " sections";
    if (f.fs > 0) {
        const double khz = f.fs / 1000;
        std::string text = std::to_string(khz);
        while (text.ends_with('0')) text.pop_back();
        if (text.ends_with('.')) text.pop_back();
        s += ", " + text + " kHz";
    }
    return s;
}

// The names a denominator goes by, given its numerator's: b and a, b1 and
// a1, b_low and a_low, low_b and low_a; num and den so too.
std::vector<std::string> partners(const std::string& name, std::string_view part, std::string_view mate) {
    std::vector<std::string> out;
    const std::string low = str_lower(name);
    auto edge = [&](size_t i) { return i >= low.size() || !(low[i] >= 'a' && low[i] <= 'z') || (low[i - 1] >= 'a' && low[i - 1] <= 'z' && name[i] >= 'A' && name[i] <= 'Z'); };
    for (size_t at = low.find(part); at != std::string::npos; at = low.find(part, at + 1)) {
        const size_t end = at + part.size();
        const bool starts = at == 0 || !(low[at - 1] >= 'a' && low[at - 1] <= 'z') || (name[at] >= 'A' && name[at] <= 'Z' && name[at - 1] >= 'a' && name[at - 1] <= 'z');
        if (!starts || !edge(end)) continue;
        std::string to(mate);
        for (size_t i = 0; i < to.size() && i < part.size(); ++i)
            if (name[at + i] >= 'A' && name[at + i] <= 'Z') to[i] = static_cast<char>(to[i] - 'a' + 'A');
        out.push_back(name.substr(0, at) + to + name.substr(end));
    }
    return out;
}

}  // namespace

bool filters_read(std::string text, std::vector<FilterFound>* out) {
    json::Doc doc;
    if (!doc.parse(std::move(text)) || !doc.root().is_array()) return false;
    std::map<std::string, std::vector<double>> rows;
    double fs = 0;
    for (const json::Value v : doc.root())
        if (v["kind"].str() == "row") rows[std::string(v["name"].str())] = numbers(v["row"].str());
    for (const char* name : {"sample_rate", "samplerate", "Fs", "FS", "fs"})
        if (const auto it = rows.find(name); it != rows.end() && it->second.size() == 1 && it->second[0] > 0) fs = it->second[0];

    std::set<std::string> used;
    auto add = [&](Filter f, const std::string& of, const std::string& name, double rate) {
        f.fs = rate > 0 ? rate : fs;
        f.name = name;
        std::string what = what_it_is(f);
        out->push_back({std::move(f), of, std::move(what)});
    };
    auto row = [&](const std::string& name) -> const std::vector<double>* {
        const auto it = rows.find(name);
        return it == rows.end() || it->second.empty() ? nullptr : &it->second;
    };
    for (const json::Value v : doc.root()) {
        const std::string name(v["name"].str());
        const std::string_view kind = v["kind"].str();
        const std::vector<double> rate = numbers(v["fs"].str());
        const double own = rate.empty() ? 0 : rate[0];
        Filter f;
        if (kind == "sos") {
            const std::vector<double> sos = numbers(v["sos"].str());
            // ([sos, g] = tf2sos(...): its gain in a variable of its own.)
            std::vector<std::string> gains = {"g", "G"};
            for (const char* g : {"g", "G", "gain"})
                for (std::string& p : partners(name, "sos", g)) gains.insert(gains.begin(), std::move(p));
            if (v["g"].str().empty())
                for (const std::string& g : gains) {
                    const std::vector<double>* const by = row(g);
                    if (Filter scaled; by && of_sections(sos, *by, &scaled)) {
                        used.insert(g);
                        add(std::move(scaled), name + ", " + g, name, own);
                        break;
                    }
                }
            if (of_sections(sos, numbers(v["g"].str()), &f)) add(std::move(f), name, name, own);
        } else if (kind == "tf") {
            if (std::optional<FilterSection> s = section(numbers(v["b"].str()), numbers(v["a"].str()))) {
                f.sections.push_back(std::move(*s));
                add(std::move(f), name, name, own);
            }
        } else if (kind == "zpk") {
            const std::vector<double> k = numbers(v["k"].str());
            if (k.size() == 1 && filter_from_zeros(complex_numbers(v["z"].str()), complex_numbers(v["p"].str()), k[0], &f)) add(std::move(f), name, name, own);
        }
    }
    for (const auto& [name, b] : rows) {
        for (const auto& [part, mate] : {std::pair{"b", "a"}, {"num", "den"}})
            for (const std::string& other : partners(name, part, mate)) {
                const std::vector<double>* const a = row(other);
                if (!a || used.contains(name) || other == name || a->size() + b.size() < 3) continue;
                std::optional<FilterSection> s = section(b, *a);
                if (!s) continue;
                Filter f;
                f.sections.push_back(std::move(*s));
                used.insert(name), used.insert(other);
                std::string called = name.size() == std::string_view(part).size() ? std::string("filter") : name;
                if (called.ends_with(std::string("_") + part)) called.resize(called.size() - std::string_view(part).size() - 1);
                add(std::move(f), name + ", " + other, called, 0);
            }
    }
    // (What is left could be an FIR filter's taps: a signal looks the same.)
    for (const auto& [name, b] : rows) {
        if (used.contains(name) || b.size() < 2 || std::ranges::all_of(b, [](double v) { return v == 0; })) continue;
        Filter f;
        f.sections.push_back({b, {}});
        add(std::move(f), name, name, 0);
    }
    return true;
}

namespace {

constexpr std::string_view kPython = R"py(import json, os, sys
MOST = 4096
how, where, path = sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else ""
source = sys.stdin.buffer.read()

def plain(v):
    # An array, a list or a number as Python's own; None for anything else.
    # (What is too long to be a filter is not looked through.)
    try:
        size = getattr(v, "size", None)
        if isinstance(size, int) and size > MOST * 6: return None
        if isinstance(v, (list, tuple)) and len(v) > MOST: return None
        if hasattr(v, "tolist"): v = v.tolist()
    except Exception:
        return None
    if isinstance(v, bool): return None
    if isinstance(v, (int, float, complex)): return v
    if isinstance(v, (list, tuple)):
        out = [plain(x) for x in v]
        return None if any(x is None for x in out) else out
    return None

def row(v):  # its numbers, if it is a vector of real ones
    v = plain(v)
    if isinstance(v, list) and len(v) == 1 and isinstance(v[0], list): v = v[0]
    return v if isinstance(v, list) and 0 < len(v) <= MOST and all(isinstance(x, (int, float)) for x in v) else None

def say(v): return " ".join(repr(float(x)) for x in v)

def parts(v):  # (complex numbers)
    v = plain(v)
    if not isinstance(v, list) or not all(isinstance(x, (int, float, complex)) for x in v): return None
    return " ".join("%r %r" % (complex(x).real, complex(x).imag) for x in v)

def one(v):
    if hasattr(v, "to_zpk") and hasattr(v, "dt"):  # signal.dlti and its forms
        if not isinstance(v.dt, bool) and not v.dt: return None  # (a continuous one)
        s = v.to_zpk()
        r = zpk(s.zeros, s.poles, s.gain)
        if r and not isinstance(v.dt, bool) and v.dt != 1: r["fs"] = repr(1 / float(v.dt))
        return r
    if type(v) is tuple and len(v) == 3: return zpk(*v)
    if type(v) is tuple and len(v) == 2:
        b, a = row(v[0]), row(v[1])
        return {"kind": "tf", "b": say(b), "a": say(a)} if b and a and a[0] and len(a) <= 64 else None
    p = plain(v)
    if isinstance(p, (int, float)): return {"kind": "row", "row": say([p])}
    if isinstance(p, list) and p and all(isinstance(r, list) and len(r) == 6 and all(isinstance(x, (int, float)) for x in r) and r[3] == 1 for r in p):
        return {"kind": "sos", "sos": say(x for r in p for x in r)}
    r = row(v)
    return {"kind": "row", "row": say(r)} if r else None

def zpk(z, p, k):
    z, p, k = parts(z), parts(p), plain(k)
    if z is None or p is None or isinstance(k, (list, complex)) or k is None: return None
    return {"kind": "zpk", "z": z, "p": p, "k": say([k])}

os.environ.setdefault("MPLBACKEND", "Agg")  # (no windows)
said, sys.stdout = sys.stdout, open(os.devnull, "w")
sys.stdin = open(os.devnull)
space, failed = {"__name__": "__main__", "__builtins__": __builtins__}, None
try:
    if how == "script":
        sys.argv = [path]
        sys.path[0] = os.path.dirname(path) or "."
        space["__file__"] = path
        exec(compile(source, path, "exec"), space)
    else:
        import numpy as np
        from scipy import signal
        space.update(np=np, numpy=np, signal=signal)
        space = {"filter": eval(compile(source.decode().strip(), "expression", "eval"), space)}
except SystemExit:
    pass
except BaseException as e:
    failed = "%s: %s" % (type(e).__name__, e)
found = []
for name, v in list(space.items()):
    if name.startswith("_") or not isinstance(name, str): continue
    try:
        r = one(v)
    except Exception:
        r = None
    if r: found.append(dict(r, name=name))
if all(n in space for n in "zpk"):
    r = zpk(space["z"], space["p"], space["k"])
    if r: found.append(dict(r, name="zpk"))
with open(where, "w") as f: json.dump(found, f)
if failed: print(failed.replace("\n", " "), file=sys.stderr)
sys.stderr.flush()
os._exit(3 if failed else 0)
)py";

}  // namespace

std::string_view filter_python() { return kPython; }

}  // namespace blit
