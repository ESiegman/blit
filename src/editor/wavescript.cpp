#include "wavescript.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>

#include "json.hpp"
#include "wave.hpp"
#include "wavevirtual.hpp"

namespace blit {

namespace {

constexpr std::pair<std::string_view, WaveLine::Kind> kKinds[] = {
    {"translate", WaveLine::kTranslate},
    {"model", WaveLine::kModel},
    {"timing", WaveLine::kTiming},
    {"run", WaveLine::kRun},
};
// The words each kind takes, and which of them name signals (a '+': any number of them).
struct Word {
    WaveLine::Kind kind;
    std::string_view key;
    bool signal;
    bool must;
};
constexpr Word kWords[] = {
    {WaveLine::kTranslate, "sig", true, true},
    {WaveLine::kModel, "in", true, false},
    {WaveLine::kModel, "out", true, true},
    {WaveLine::kModel, "clk", true, false},
    {WaveLine::kModel, "in_valid", true, false},
    {WaveLine::kModel, "out_valid", true, false},
    {WaveLine::kModel, "format", false, false},
    {WaveLine::kModel, "in_format", false, false},
    {WaveLine::kModel, "delay", false, false},
    {WaveLine::kModel, "tol", false, false},
    {WaveLine::kRun, "out", true, true},
    {WaveLine::kRun, "clk", true, false},
    {WaveLine::kRun, "out_valid", true, false},
    {WaveLine::kRun, "format", false, false},
    {WaveLine::kRun, "delay", false, false},
    {WaveLine::kRun, "tol", false, false},
};

std::string quoted_word(const std::string& s) {
    if (!s.empty() && s.find_first_of(" \t\"") == std::string::npos) return s;
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

// A word of a line: up to a blank outside quotes.
std::string word(std::string_view s, size_t* i) {
    std::string out;
    while (*i < s.size() && (s[*i] == ' ' || s[*i] == '\t')) ++*i;
    for (bool in = false; *i < s.size(); ++*i) {
        const char c = s[*i];
        if (c == '"') in = !in;
        else if (in && c == '\\' && *i + 1 < s.size()) out += s[++*i];
        else if (!in && (c == ' ' || c == '\t')) break;
        else out += c;
    }
    return out;
}

std::vector<std::string> split(const std::string& s, char at) {
    std::vector<std::string> out;
    for (size_t i = 0; i <= s.size();) {
        const size_t e = std::min(s.find(at, i), s.size());
        if (e > i) out.push_back(s.substr(i, e - i));
        i = e + 1;
    }
    return out;
}

// Change i of a lane as a word of a key (none: before its first).
void put_word(const Lane& l, u64 i, std::string* out) {
    char b[40];
    if (i == ~0ull) return void(*out += '-');
    switch (l.kind()) {
        case LaneKind::kReal:
            std::snprintf(b, sizeof b, "r%.17g", l.real(i));
            *out += b;
            return;
        case LaneKind::kText: json::quote(*out, l.text(i)); return;
        case LaneKind::kEvent: *out += '-'; return;
        case LaneKind::kBits: break;
    }
    const u32 w = l.width();
    bool odd = false;
    for (u32 at = 0; at < w && !odd; at += 64) odd = l.xz(i, at, std::min(64u, w - at)) != 0;
    if (odd) {
        *out += 'b';
        for (u32 k = w; k-- > 0;) {
            const Bit bit = l.bit(i, k);
            *out += bit == Bit::k0 ? '0' : bit == Bit::k1 ? '1' : bit == Bit::kZ ? 'z' : 'x';
        }
        return;
    }
    *out += "0x";
    bool begun = false;
    for (u32 k = (w + 63) / 64; k-- > 0;) {
        const u64 v = l.bits(i, k * 64, std::min(64u, w - k * 64));
        if (!begun && v == 0 && k > 0) continue;
        std::snprintf(b, sizeof b, begun ? "%016llx" : "%llx", static_cast<unsigned long long>(v));
        *out += b;
        begun = true;
    }
}

}  // namespace

std::string WaveLine::get(std::string_view key) const {
    for (const auto& [k, v] : args)
        if (k == key) return v;
    return {};
}
void WaveLine::set(std::string_view key, std::string value) {
    for (auto& [k, v] : args)
        if (k == key) return void(v = std::move(value));
    args.emplace_back(key, std::move(value));
}
std::string WaveLine::function() const {
    const size_t c = what.rfind(':');
    return c == std::string::npos || what.find('/', c) != std::string::npos ? std::string() : what.substr(c + 1);
}
std::string WaveLine::file() const {
    const std::string f = function();
    return f.empty() ? what : what.substr(0, what.size() - f.size() - 1);
}

bool wave_line_is(std::string_view text) {
    return std::ranges::any_of(kKinds, [&](const auto& k) { return text.starts_with(k.first) && text.size() > k.first.size() && text[k.first.size()] == ' '; });
}

bool wave_line_parse(std::string_view text, WaveLine* out, std::string* why) {
    *out = {};
    size_t i = 0;
    const std::string first = word(text, &i);
    const auto kind = std::ranges::find(kKinds, first, [](const auto& k) { return std::string(k.first); });
    if (kind == std::end(kKinds)) return *why = "translate, model, timing or run first, not \"" + first + "\"", false;
    out->kind = kind->second;
    out->what = word(text, &i);
    if (out->what.empty() || out->what.find('=') != std::string::npos)
        return *why = out->kind == WaveLine::kTiming ? "timing, then the log's path" : first + ", then the script that is run (its name, or its path)", false;
    if (out->kind == WaveLine::kRun && out->what != "kept") return *why = "run kept, then key=value: the run it is compared with is the one kept", false;
    for (std::string w = word(text, &i); !w.empty(); w = word(text, &i)) {
        const size_t eq = w.find('=');
        const std::string key = w.substr(0, eq);
        if (eq == std::string::npos || eq == 0) return *why = "\"" + w + "\": words after the script are key=value", false;
        if (std::ranges::none_of(kWords, [&](const Word& k) { return k.kind == out->kind && k.key == key; })) {
            std::string all;
            for (const Word& k : kWords)
                if (k.kind == out->kind) all += (all.empty() ? "" : ", ") + std::string(k.key);
            return *why = "No " + key + "= here" + (all.empty() ? std::string() : " (" + all + ")"), false;
        }
        out->set(key, w.substr(eq + 1));
    }
    for (const Word& k : kWords)
        if (k.kind == out->kind && k.must && out->get(k.key).empty()) return *why = std::string(k.key) + "= is missing: the signal " + (k.key == "sig" ? "it reads" : k.kind == WaveLine::kRun ? "compared in the two runs" : "the model is compared with"), false;
    return true;
}

std::string wave_line_text(const WaveLine& l) {
    std::string s;
    for (const auto& [name, kind] : kKinds)
        if (kind == l.kind) s = name;
    s += " " + quoted_word(l.what);
    for (const auto& [k, v] : l.args) s += " " + k + "=" + quoted_word(v);
    return s;
}

bool wave_line_whole(const Wave& w, WaveLine* l, const std::string& scope, std::string* why) {
    for (const Word& k : kWords) {
        if (k.kind != l->kind || !k.signal || l->get(k.key).empty()) continue;
        std::string all;
        for (const std::string& n : split(l->get(k.key), ',')) {
            const i64 var = wave_resolve(w, n, scope);
            if (var < 0) return *why = "No signal " + n + " in the dump", false;
            all += (all.empty() ? "" : ",") + w.path(static_cast<u32>(var));
        }
        l->set(k.key, all);
    }
    return true;
}

bool wave_line_vars(const Wave& w, const WaveLine& l, std::string_view key, std::vector<u32>* out, std::string* why) {
    out->clear();
    for (const std::string& n : split(l.get(key), ',')) {
        const i64 var = wave_resolve(w, n, {});
        if (var < 0) return *why = "No signal " + n + " in the dump", false;
        out->push_back(static_cast<u32>(var));
    }
    return true;
}

// ---------------------------------------------------------------- translators

bool wave_values(const Wave& w, const std::vector<u32>& vars, WaveValues* out, std::string* why) {
    *out = {};
    std::vector<const Lane*> lanes;
    for (const u32 v : vars) {
        lanes.push_back(&w.lanes[w.vars[v].lane]);
        if (lanes.back()->kind() == LaneKind::kEvent) return *why = w.path(v) + " is an event: it has no value", false;
    }
    std::vector<u64> times;
    for (const Lane* l : lanes) {
        const size_t at = times.size();
        times.resize(at + l->size());
        l->times(0, std::span(times).subspan(at));
    }
    if (lanes.size() > 1) {
        std::ranges::sort(times);
        times.erase(std::ranges::unique(times).begin(), times.end());
    }
    std::unordered_map<std::string, u32> seen;
    std::vector<u64> at(lanes.size(), ~0ull);  // (each lane's change in force)
    std::string key;
    out->row.reserve(times.size());
    for (const u64 t : times) {
        key.clear();
        for (size_t k = 0; k < lanes.size(); ++k) {
            while (at[k] + 1 < lanes[k]->size() && (lanes.size() == 1 || lanes[k]->time(at[k] + 1) <= t)) {
                ++at[k];
                if (lanes.size() == 1) break;  // (one lane: a change a time)
            }
            if (k) key += '\t';
            put_word(*lanes[k], at[k], &key);
        }
        const auto [it, fresh] = seen.try_emplace(key, static_cast<u32>(out->keys.size()));
        if (fresh) {
            if (out->keys.size() >= kWaveMostValues) return *why = "more than " + std::to_string(kWaveMostValues) + " different values to translate", false;
            out->keys.push_back(key);
        }
        out->row.emplace_back(t, it->second);
    }
    return true;
}

bool wave_key_unknown(std::string_view key) {
    // (A string's word starts with its quote, and its tabs are escaped.)
    for (size_t i = 0; i < key.size();) {
        if (key[i] == 'b' || key[i] == '-') return true;
        i = std::min(key.find('\t', i), key.size() - 1) + 1;
    }
    return false;
}

Lane wave_said_lane(const WaveValues& v, const std::vector<const WaveSaid*>& said) {
    bool number = false, text = false;
    for (const WaveSaid* s : said) {
        number |= s && s->kind == WaveSaid::kNumber;
        text |= s && s->kind == WaveSaid::kText && s->text != "x";  // (an unknown value: a gap among numbers)
    }
    if (number && !text) {
        Lane l(LaneKind::kReal, 64);
        for (const auto& [t, k] : v.row) l.add_real(t, said[k] && said[k]->kind == WaveSaid::kNumber ? said[k]->number : std::nan(""));
        return l;
    }
    Lane l(LaneKind::kText, 0);
    char b[40];
    for (const auto& [t, k] : v.row) {
        const WaveSaid* s = said[k];
        if (!s || s->kind == WaveSaid::kNothing) l.add_text(t, "");
        else if (s->kind == WaveSaid::kText) l.add_text(t, s->text);
        else std::snprintf(b, sizeof b, "%.12g", s->number), l.add_text(t, b);
    }
    return l;
}

// ---------------------------------------------------------------- Python

// (argv: the script, the function's name; standard input: a line of JSON,
// then a key a line. What it answers goes to a copy of its standard output,
// a line of JSON each, and what the script prints to its standard error.)
const std::string_view kWavePython = R"py(import enum, importlib.util, inspect, json, math, os, sys
sys.dont_write_bytecode = True
out = os.fdopen(os.dup(1), "w", encoding="utf-8")
os.dup2(2, 1)
path, name = sys.argv[1], sys.argv[2]
head = json.loads(sys.stdin.readline())
model = head["kind"] == "model"

def stop(why):
    out.write(json.dumps({"why": why}) + "\n")
    out.flush()
    os._exit(0)

def where(e):
    tb, line = e.__traceback__, None
    while tb:
        if tb.tb_frame.f_code.co_filename == path: line = tb.tb_lineno
        tb = tb.tb_next
    said = "%s: %s" % (type(e).__name__, e) if str(e) else type(e).__name__
    return "%s:%d: %s" % (os.path.basename(path), line, said) if line else said

folder = os.path.dirname(os.path.abspath(path))
sys.path.insert(0, folder)
stem = os.path.splitext(os.path.basename(path))[0]
try:
    spec = importlib.util.spec_from_file_location("blit_" + "".join(c if c.isalnum() else "_" for c in stem), path)
    mod = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
except SyntaxError as e:
    stop("%s:%s: %s" % (os.path.basename(e.filename or path), e.lineno, e.msg))
except BaseException as e:
    stop(where(e))
names = [name] if name else ["model" if model else "translate", stem]
fn = next((f for f in (getattr(mod, n, None) for n in names) if callable(f)), None)
if fn is None:
    stop("%s has no function %s" % (os.path.basename(path), " or ".join(dict.fromkeys(names))))

if model:
    given = [json.loads(l) for l in sys.stdin]
    given = [[math.nan if v is None else v for v in one] for one in given]
    try:
        import numpy
        given = [numpy.array(one) for one in given]
    except ImportError:
        numpy = None
    try:
        y = fn(*given)
        y = numpy.asarray(y).ravel().tolist() if numpy else list(y)
        y = [float(v) for v in y]
    except BaseException as e:
        stop(where(e))
    out.write(json.dumps({"samples": [v if math.isfinite(v) else None for v in y]}) + "\n")
    out.flush()
    os._exit(0)

class Signal:
    def __init__(self, name, width): self.name, self.width = name, width
signals = [Signal(s["name"], s["width"]) for s in head["signals"]]
try: many = len([p for p in inspect.signature(fn).parameters.values() if p.kind in (0, 1, 2)]) > 1
except (TypeError, ValueError): many = False
takes_x = bool(getattr(mod, "takes_x", False))

def value(w):
    if w[0] == "0": return int(w, 16)
    if w[0] == "r": return float(w[1:])
    if w[0] == '"': return json.loads(w)
    return None if w == "-" else w[1:]

for l in sys.stdin:
    words = l.rstrip("\n").split("\t")
    try:
        vs = [value(w) for w in words]
        if not takes_x and any(w[0] in "b-" for w in words): said = "x"
        else:
            v, s = (vs[0], signals[0]) if len(vs) == 1 else (vs, signals)
            said = fn(v, s) if many else fn(v)
        if isinstance(said, enum.Enum): said = said.name
        if said is None or isinstance(said, str): pass
        elif isinstance(said, bool): said = str(said)
        elif hasattr(said, "__float__"):
            f = float(said)
            said = said if isinstance(said, int) and abs(said) < 1 << 53 else f if math.isfinite(f) else str(f)
        else: said = str(said)
        out.write(json.dumps(said) + "\n")
    except Exception as e:
        out.write(json.dumps({"error": where(e), "short": type(e).__name__}) + "\n")
out.flush()
os._exit(0)
)py";

std::string wave_python_input(const WaveScriptAsk& a) {
    json::Writer h;
    h.begin_object().key("kind").value(a.line.kind == WaveLine::kModel ? "model" : "translate").key("signals").begin_array();
    for (const WaveSignalInfo& s : a.signals) h.begin_object().key("name").value(s.name).key("width").value(static_cast<i64>(s.width)).end_object();
    h.end_array().end_object();
    std::string in = h.out + "\n";
    char b[340];  // (a wide bus's whole number: 309 digits at most)
    for (const std::vector<double>& one : a.inputs) {
        in += '[';
        for (size_t i = 0; i < one.size(); ++i) {
            if (i) in += ',';
            if (!std::isfinite(one[i])) {
                in += "null";
                continue;
            }
            std::snprintf(b, sizeof b, a.whole ? "%.0f" : "%.17g", one[i]);
            in += b;
            // (A number with no point or exponent would be an int there.)
            if (!a.whole && std::string_view(b).find_first_of(".e") == std::string_view::npos) in += ".0";
        }
        in += "]\n";
    }
    for (const std::string& k : a.keys) in += k + "\n";
    return in;
}

bool wave_python_output(std::string_view out, const WaveScriptAsk& a, WaveScriptAnswer* answer) {
    size_t failed = 0;
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        const std::string_view l = out.substr(at, nl - at);
        at = nl + 1;
        if (l.empty()) continue;
        json::Doc d;
        if (!d.parse(std::string(l))) break;
        const json::Value v = d.root();
        if (v.is_object() && v["why"].exists()) return answer->why = std::string(v["why"].str()), false;
        if (v.is_object() && v["samples"].exists()) {
            answer->samples.reserve(v["samples"].size());
            for (const json::Value n : v["samples"]) answer->samples.push_back(n.number(std::nan("")));
            return true;
        }
        WaveSaid s;
        if (v.is_object()) {
            s.kind = WaveSaid::kText, s.text = "!" + std::string(v["short"].str());
            if (failed++ == 0) answer->warning = std::string(v["error"].str());
        } else if (v.is_string()) {
            s.kind = WaveSaid::kText, s.text = std::string(v.str());
        } else if (v.is_number()) {
            s.kind = WaveSaid::kNumber, s.number = v.number();
        }
        answer->said.push_back(std::move(s));
    }
    if (failed > 1) answer->warning += " (and " + std::to_string(failed - 1) + (failed == 2 ? " other value)" : " other values)");
    if (a.line.kind == WaveLine::kModel || answer->said.size() != a.keys.size()) return answer->why = "it ended before it had answered", false;
    return true;
}

std::string wave_translator_example() {
    return "# A translator for blit's wave tab: \"Waves: translate with a script\xE2\x80\xA6\" lists\n"
           "# the files of this folder. translate() is called once for each value the signal\n"
           "# takes, and what it returns is shown in its place: text, a number (a row of\n"
           "# numbers can be drawn as a plot), or None for nothing.\n"
           "#\n"
           "# value: an int (a float for a real, a str for a string; a list for several\n"
           "# signals). signal: its name and its width in bits.\n"
           "\n"
           "def translate(value, signal):\n"
           "    if value >> (signal.width - 1) & 1:\n"
           "        return \"%d (top bit set)\" % value\n"
           "    return str(value)\n";
}

}  // namespace blit
