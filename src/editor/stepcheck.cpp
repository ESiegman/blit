#include "stepcheck.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "addrsrc.hpp"
#include "numformat.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

namespace blit {

namespace {

constexpr std::string_view kSays = "==blit== ";
constexpr size_t kMostValues = 20;

#if BLIT_HAS_EMBED
constexpr char kLibrary[] = {
#embed "stepcheck/blit_steps.c" suffix(, )
    0};
#else
constexpr char kLibrary[] = {
#include "embed/blit_steps.c.inc"
    0};
#endif

u64 number(std::string_view s) {
    u64 v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

std::string counted(u64 n, const std::string& one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

}  // namespace

bool steps_runs_parse(std::string_view typed, u32* runs, std::string* why) {
    const std::string_view t = str_trim(typed);
    u32 n = 0;
    const auto [end, err] = std::from_chars(t.data(), t.data() + t.size(), n);
    if (err != std::errc{} || end != t.data() + t.size() || n < 2 || n > 1000) return *why = "How many runs: a number from 2 to 1000", false;
    *runs = n;
    return true;
}

std::string_view steps_library() { return {kLibrary, sizeof kLibrary - 1}; }

std::string steps_script(const StepsAsk& ask) {
    std::string s = "n=" + std::to_string(ask.runs) + "\ncmd=" + sh_quote(ask.command) + "\n";
    return s + R"sh(d="${XDG_CACHE_HOME:-$HOME/.cache}/blit/steps"
case $d in *[\ :]*) d=${TMPDIR:-/tmp}/blit-steps-$(id -u) ;; esac
say() { printf '\n==blit== %s\n' "$*"; }
[ "$(uname -s)" = Linux ] || { say part error; echo "It needs Linux (this is $(uname -s)): open the project on a Linux machine"; say end; exit 0; }
rm -rf "$d"; mkdir -p "$d" || exit 1
cat >"$d/blit_steps.c"
cc=; for c in cc gcc clang; do [ -n "$cc" ] || cc=$(command -v $c); done
[ -n "$cc" ] || { say part error; echo "It needs a C compiler (cc, gcc or clang) on the program's machine, and there is none"; say end; exit 0; }
"$cc" -shared -fPIC -O2 -o "$d/blit_steps.so" "$d/blit_steps.c" -ldl -lpthread 2>"$d/cc.txt" && "$cc" -O2 -DBLIT_STEPS_DIFFER -o "$d/differ" "$d/blit_steps.c" 2>>"$d/cc.txt" ||
    { say part error; echo "$cc could not build blit's library: $(grep -m1 error "$d/cc.txt")"; say end; exit 0; }
# (Memory at the same addresses in each run, where that is allowed: an address kept in a buffer is not a change.)
still=; setarch "$(uname -m)" -R true 2>/dev/null && still="setarch $(uname -m) -R"

# go NAME MODE [NAME=VALUE...]: the command run once, watched
go() {
    name=$1 mode=$2; shift 2
    env "$@" BLIT_STEPS_MODE=$mode BLIT_STEPS_LOG="$d/$name.log" BLIT_STEPS_SAVE="$d/$name" LD_PRELOAD="$d/blit_steps.so${LD_PRELOAD:+ $LD_PRELOAD}" \
        $still sh -c "$cmd" >"$d/$name.out" 2>"$d/$name.err" </dev/null
    s=$?
}
last() { sed -n 's/^s \([0-9]*\) .*/\1/p' "$1" 2>/dev/null | tail -n 1; }
# compare MODE: all runs of a kind; $found is "RUN STEP WHAT BUFFER...", the earliest step that was not the first run's
compare() {
    say run 1 $n $1; go $1-1 $1; [ $1 = waits ] || first=$s
    steps=$(last "$d/$1-1.log"); [ -n "$steps" ] || return 1
    i=2; : >"$d/$1.found"
    while [ $i -le $n ]; do
        say run $i $n $1; go $1-$i $1 BLIT_STEPS_REF="$d/$1-1.log"
        x=$(sed -n 's/^x //p' "$d/$1-$i.log" 2>/dev/null | head -n 1)
        m=$(last "$d/$1-$i.log")
        [ -n "$x" ] || [ "${m:-0}" -ge "$steps" ] || x="$((${m:-0} + 1)) order"
        [ -z "$x" ] || echo "$i $x" >>"$d/$1.found"
        i=$((i + 1))
    done
    found=$(sort -k2,2n -k1,1n "$d/$1.found" | head -n 1)
    changed=$(grep -c . "$d/$1.found")
    return 0
}
# steps FROM TO FILE: those steps' lines
steps() {
    awk -v a=$1 -v b=$2 'function out() { if (seen) { if (at >= a && at <= b) printf "%s", kept; kept = ""; seen = 0 } }
        /^[nflse] / && seen { out() } { kept = kept $0 "\n" } /^s / { at = $2; seen = 1 } END { out() }' "$3"
}
mode=each found= changed=0
compare each; got=$?
if [ $got = 0 ] && [ -z "$found" ] && [ "$(grep -c '^s [0-9]* k ' "$d/each-1.log")" -gt 1 ]; then
    all=$steps; compare waits && [ -n "$found" ] || { steps=$all; found= changed=0; overlapped=1; }
    [ -z "$found" ] || mode=waits
else
    mode=each
fi
say part head
echo "mode $mode"; echo "status $first"; echo "steps ${steps:-0}"; echo "changed ${changed:-0}"; echo "overlapped ${overlapped:-0}"
[ -z "$(cat "$d"/*.others 2>/dev/null)" ] || echo "others 1"
[ -n "$still" ] || echo "moving 1"
grep -q '^blit_steps: the host holds' "$d/each-1.err" && echo "held 1"
if [ $got != 0 ]; then
    say part err; tail -n 5 "$d/each-1.err"
elif [ -z "$found" ]; then
    i=2
    while [ $i -le $n ]; do
        if ! cmp -s "$d/each-1.out" "$d/each-$i.out"; then
            say part printed; diff "$d/each-1.out" "$d/each-$i.out" | awk '/^</ && !a { a = 1; print } /^>/ && !b { b = 1; print }'
            break
        fi
        i=$((i + 1))
    done
else
    set -- $found; run=$1 step=$2 what=$3; shift 3
    echo "found $step $what"
    say part first; steps $((step - 1)) $step "$d/$mode-1.log"
    say part other; steps $step $step "$d/$mode-$run.log"
    say part lines
    a2l=; for c in addr2line llvm-addr2line eu-addr2line; do [ -n "$a2l" ] || a2l=$(command -v $c); done
    [ -z "$a2l" ] || steps $step $step "$d/$mode-1.log" | sed -n 's/^@ //p' | while IFS= read -r at; do
        "$a2l" -f -C -e "${at%+*}" "${at##*+}" 2>/dev/null | tr '\n' '\t'; echo
    done
    if [ $# -gt 0 ]; then
        # The first run kept no contents: its step again, until it is not what the other run had.
        i=1; differs=
        while [ $i -le $n ] && [ -z "$differs" ]; do
            say run $i $n again; rm -f "$d"/again.*; go again $mode BLIT_STEPS_KEEP="$step $*"
            for o in "$@"; do cmp -s "$d/again.$o" "$d/$mode-$run.$o" || { [ -f "$d/again.$o" ] && differs=1; }; done
            i=$((i + 1))
        done
        for o in "$@"; do
            say part "buffer $o"
            [ -n "$differs" ] && [ -f "$d/again.$o" ] && [ -f "$d/$mode-$run.$o" ] || continue
            mv "$d/again.$o" "$d/buffer-$o-a.bin"; mv "$d/$mode-$run.$o" "$d/buffer-$o-b.bin"
            echo "a $d/buffer-$o-a.bin"; echo "b $d/buffer-$o-b.bin"; "$d/differ" "$d/buffer-$o-a.bin" "$d/buffer-$o-b.bin"
        done
    fi
fi
rm -f "$d"/each-*.[0-9]* "$d"/waits-*.[0-9]*
say end
)sh";
}

// ---- its output

bool StepsReader::line(std::string_view l) {
    if (!l.starts_with(kSays)) {
        if (into_) into_->emplace_back(l);
        return false;
    }
    l.remove_prefix(kSays.size());
    if (into_ && !into_->empty() && into_->back().empty()) into_->pop_back();  // (the line it begins on)
    into_ = nullptr;
    const std::vector<std::string_view> w = str_split(l, ' ');
    if (w[0] == "part") return into_ = &parts_[std::string(l.substr(5))], false;
    if (w[0] == "end") return parts_["end"], false;
    if (w[0] != "run" || w.size() < 4) return false;
    doing_ = "run " + std::string(w[1]) + " of " + std::string(w[2]) + (w[3] == "waits" ? ", with the kernels overlapping" : w[3] == "again" ? " at most, for the step's values" : ", kernel by kernel");
    return true;
}

namespace {

// A step's lines: the last of a part's steps, or the one before it.
struct StepLines {
    u64 step = 0;
    char kind = 'k';
    std::string name;
    std::vector<std::string> launched;
};
std::vector<StepLines> steps_of(const std::vector<std::string>& lines) {
    std::vector<StepLines> out;
    std::vector<std::string> launched;
    for (const std::string& l : lines) {
        if (l.starts_with("l ")) launched.push_back(demangled(l.substr(2)));
        if (!l.starts_with("s ")) continue;
        const std::vector<std::string_view> w = str_split(l, ' ');
        if (w.size() < 4 || w[2].empty()) continue;
        out.push_back({number(w[1]), w[2][0], demangled(w[3]), std::move(launched)});
        launched.clear();
    }
    return out;
}

std::vector<StepPlace> places_of(const std::vector<std::string>& lines) {
    std::vector<StepPlace> out;
    for (const std::string& l : lines) {
        const std::vector<std::string_view> f = str_split(l, '\t');
        if (f.size() < 2) continue;
        const std::string_view at = f[1].substr(0, f[1].find(" (discriminator"));
        const size_t colon = at.rfind(':');
        // (HIP's and CUDA's compilers launch from a function of their own, which stands for the kernel.)
        if (colon == std::string_view::npos || at.starts_with('?') || f[0].find("device_stub") != std::string_view::npos) continue;
        const u64 line = number(at.substr(colon + 1));
        if (line) out.push_back({std::string(f[0]), std::string(at.substr(0, colon)), static_cast<u32>(line)});
    }
    return out;
}

u64 bytes_of(std::string_view hex) {
    u64 v = 0;
    for (size_t i = 0; i + 1 < hex.size() && i < 16; i += 2) {
        u64 b = 0;
        std::from_chars(hex.data() + i, hex.data() + i + 2, b, 16);
        v |= b << (i * 4);
    }
    return v;
}

StepBuffer buffer_of(u64 ordinal, const std::vector<std::string>& lines) {
    StepBuffer b;
    b.ordinal = ordinal;
    for (const std::string& l : lines) {
        const std::vector<std::string_view> w = str_split(l, ' ');
        if (l.starts_with("a ")) b.first_file = l.substr(2);
        if (l.starts_with("b ")) b.other_file = l.substr(2);
        if (w[0] == "z" && w.size() > 4) {
            b.bytes = number(w[1]);
            for (size_t i = 0; i < 3; ++i) b.units[i] = number(w[2 + i]);
        }
        if (w[0] == "v" && w.size() > 3) b.pieces.push_back({number(w[1]), bytes_of(w[2]), bytes_of(w[3])});
    }
    if (b.bytes) steps_read_as(&b, steps_guess(b));
    return b;
}

struct ValueType {
    const char* name;
    u32 bytes;
    int digits;         // that tell two of its values apart (0: a whole number)
    const char* words;
};
constexpr ValueType kTypes[] = {
    {"f4", 4, 9, "f32"}, {"f8", 8, 17, "f64"}, {"f2", 2, 5, "f16"}, {"bf16", 2, 4, "bf16"}, {"i4", 4, 0, "i32"}, {"i8", 8, 0, "i64"},
};
const ValueType& type_of(std::string_view name) {
    for (const ValueType& t : kTypes)
        if (name == t.name) return t;
    return kTypes[0];
}

double value_of(u64 raw, const ValueType& t) {
    NumFormat f;
    std::string why;
    num_format_parse(t.words, &f, &why);
    raw &= f.mask();
    return f.kind == NumFormat::kFloat ? num_value(raw, f) : static_cast<double>(num_signed(raw, f));
}
std::string value_text(u64 raw, const ValueType& t) {
    if (!t.digits) return std::to_string(t.bytes == 4 ? static_cast<i64>(static_cast<i32>(raw)) : static_cast<i64>(raw));
    char b[48];
    std::snprintf(b, sizeof b, "%.*g", t.digits, value_of(raw, t));
    return b;
}

}  // namespace

const std::vector<std::string>& steps_types() {
    static const std::vector<std::string> kNames = [] {
        std::vector<std::string> n;
        for (const ValueType& t : kTypes) n.emplace_back(t.name);
        return n;
    }();
    return kNames;
}

std::string steps_guess(const StepBuffer& b) {
    // The share of the values that are 0 or of a size numbers usually have.
    const auto ordinary = [&](const char* name, double low, double high) {
        const ValueType& t = type_of(name);
        u64 good = 0, all = 0;
        for (const StepBuffer::Piece& p : b.pieces)
            for (const u64 raw : {p.first, p.other})
                for (u32 i = 0; i < 8; i += t.bytes) {
                    const double v = std::fabs(value_of(raw >> (i * 8), t));
                    ++all, good += v == 0 || (v >= low && v <= high) ? 1 : 0;
                }
        return all ? static_cast<double>(good) / static_cast<double>(all) : 0.0;
    };
    // (Doubles read as floats have a half that is all digits: of any size at all, or 0 in every one of a few of them.)
    const bool low_zero = b.pieces.size() > 2 && std::ranges::all_of(b.pieces, [](const StepBuffer::Piece& p) { return !(p.first & 0xffffffff) && !(p.other & 0xffffffff); });
    const bool alone = b.bytes == 4 || b.bytes % 8;
    if (ordinary("f4", 1e-12, 1e12) >= 0.95 && (!low_zero || alone)) return "f4";
    if (!alone && ordinary("f8", 1e-30, 1e30) >= 0.95) return "f8";
    if (ordinary("i4", 0, 1 << 28) >= 0.95) return "i4";
    return "f4";
}

void steps_read_as(StepBuffer* b, const std::string& type) {
    const ValueType& t = type_of(type);
    b->type = t.name, b->values = b->bytes / t.bytes, b->differ = b->units[t.bytes == 2 ? 0 : t.bytes == 4 ? 1 : 2];
    b->some.clear();
    const u64 mask = t.bytes == 8 ? ~0ull : (1ull << (t.bytes * 8)) - 1;
    for (const StepBuffer::Piece& p : b->pieces)
        for (u32 i = 0; i < 8 && b->some.size() < kMostValues; i += t.bytes) {
            const u64 x = p.first >> (i * 8) & mask, y = p.other >> (i * 8) & mask;
            if (x != y) b->some.push_back({(p.at + i) / t.bytes, value_text(x, t), value_text(y, t)});
        }
}

StepsReport StepsReader::report(const StepsAsk& ask) const {
    StepsReport r;
    r.command = ask.command, r.runs = ask.runs;
    const auto part = [&](const std::string& name) {
        const auto at = parts_.find(name);
        return at == parts_.end() ? std::vector<std::string>{} : at->second;
    };
    if (const std::vector<std::string> e = part("error"); !e.empty()) return r.error = e[0], r;
    if (!parts_.contains("end") || !parts_.contains("head")) return r.error = "The runs did not come to their end", r;
    std::map<std::string, std::string> head;
    for (const std::string& l : part("head"))
        if (const size_t sp = l.find(' '); sp != std::string::npos) head[l.substr(0, sp)] = l.substr(sp + 1);
    r.steps = number(head["steps"]), r.changed_runs = static_cast<u32>(number(head["changed"]));
    r.overlapping = head["mode"] == "waits" || head["overlapped"] == "1";
    const std::string status = head["status"];
    if (!r.steps) {
        r.what = StepsReport::kNoSteps;
        std::string said;
        for (const std::string& l : part("err"))
            if (!str_trim(l).empty()) said = str_trim(l);
        if (status != "0") r.error = "The command failed (status " + status + ")" + (said.empty() ? "" : ": " + said);
        return r;
    }
    if (status != "0") r.notes.push_back("The first run ended with status " + status + ".");
    if (head.contains("others")) r.notes.push_back("Other processes of the command used the GPU too. Only the first to do so was watched.");
    if (head.contains("held")) r.notes.push_back("The program holds kernels back with events of its own, so its own waits are the steps.");
    const std::vector<std::string_view> found = str_split(head["found"], ' ');
    if (found.size() < 2) {
        for (const std::string& l : part("printed"))
            if (l.size() > 1) (l[0] == '<' ? r.printed_first : r.printed_other) = str_trim(l.substr(1));
        return r;
    }
    r.step = number(found[0]);
    r.what = found[1] == "in" ? StepsReport::kGiven : found[1] == "out" ? StepsReport::kResult : StepsReport::kOrder;
    if (head.contains("moving")) r.notes.push_back("Memory may lie at other addresses in each run here (setarch -R is not allowed): a buffer that holds addresses changes for that alone.");
    for (StepLines& s : steps_of(part("first"))) {
        if (s.step + 1 == r.step) r.before = s.name;
        if (s.step == r.step) r.name = s.name, r.kind = s.kind, r.launched = std::move(s.launched);
    }
    if (r.what == StepsReport::kOrder)
        for (const StepLines& s : steps_of(part("other"))) r.other_name = s.name;
    r.places = places_of(part("lines"));
    for (const auto& [name, lines] : parts_)
        if (name.starts_with("buffer ")) r.buffers.push_back(buffer_of(number(std::string_view(name).substr(7)), lines));
    std::ranges::sort(r.buffers, {}, &StepBuffer::ordinal);
    return r;
}

// ---- in words

namespace {

std::string at_text(const StepPlace& p) { return std::string(path_base(p.file)) + ":" + std::to_string(p.line); }

std::string in_runs(const StepsReport& r) { return "in " + std::to_string(r.changed_runs) + " of the " + std::to_string(r.runs - 1) + " runs after the first"; }

// "step 3 of 12"
std::string step_text(const StepsReport& r) { return (r.kind == 'w' ? "wait " : "step ") + std::to_string(r.step) + " of " + std::to_string(r.steps); }

// A kernel's name without its parameters.
std::string short_name(const std::string& name) {
    const size_t paren = name.find('(');
    return paren == std::string::npos || paren == 0 ? name : name.substr(0, paren);
}

}  // namespace

std::string steps_headline(const StepsReport& r) {
    if (!r.error.empty()) return r.error;
    const std::string name = short_name(r.name);
    switch (r.what) {
    case StepsReport::kNoSteps: return "No step was seen: the command launched no GPU kernel that blit can watch";
    case StepsReport::kSame: return counted(r.steps, "step") + " gave the same results in all " + std::to_string(r.runs) + " runs" + (r.overlapping ? ", with the kernels overlapping too" : "");
    case StepsReport::kResult:
        if (r.kind == 'w') return "Results changed by the wait " + name + " (" + step_text(r) + ")" + (r.overlapping ? ", only when kernels overlap" : "");
        return "The first result that changes is " + name + "'s (" + step_text(r) + ")";
    case StepsReport::kGiven: return name + " (" + step_text(r) + ") was given other data by the host, before any result changed";
    case StepsReport::kOrder: break;
    }
    return "The steps themselves change, from " + step_text(r) + " (" + name + ")";
}

i64 steps_place(const StepsReport& r, const std::string& root) {
    for (size_t i = 0; i < r.places.size(); ++i)
        if (r.places[i].file.starts_with(root + "/")) return static_cast<i64>(i);
    return r.places.empty() ? -1 : 0;
}

std::vector<BuildProblem> steps_problems(const StepsReport& r, const std::string& root) {
    const i64 at = steps_place(r, root);
    if (!r.error.empty() || r.what == StepsReport::kSame || r.what == StepsReport::kNoSteps || at < 0) return {};
    const StepPlace& p = r.places[static_cast<size_t>(at)];
    BuildProblem b;
    b.path = p.file, b.line = p.line, b.severity = 2, b.code = "repeatability";
    b.message = steps_headline(r) + ", " + in_runs(r);
    for (const StepBuffer& x : r.buffers)
        if (!x.some.empty()) b.notes.push_back({p.file, p.line, 0, "buffer " + std::to_string(x.ordinal) + "[" + std::to_string(x.some[0].index) + "]: " + x.some[0].first + " in one run, " + x.some[0].other + " in another"});
    return {std::move(b)};
}

void steps_text(ViewText* t, std::vector<StepsRow>* rows, const StepsReport& r, const std::string& root) {
    StepsRow now;
    const auto end = [&] { t->end(), rows->push_back(now); };
    t->put("Repeatability", 3), t->put("  " + r.command, 4), end(), end();
    const bool bad = !r.error.empty() || (r.what != StepsReport::kSame && r.what != StepsReport::kNoSteps);
    t->put(steps_headline(r) + ".", bad ? 5 : 0), end();
    if (bad && r.error.empty()) t->put("It was so " + in_runs(r) + "."), end();
    if (r.error.empty() && r.what == StepsReport::kNoSteps) {
        t->put("Watched are HIP, CUDA and OpenCL, by their shared libraries. A CUDA program is linked with"), end();
        t->put("its own copy of the runtime unless it is built with -cudart=shared (in CMake,"), end();
        t->put("CMAKE_CUDA_RUNTIME_LIBRARY Shared). Any other program can name its steps itself, with blit_step()."), end();
    }
    const auto why = [&](const char* s) { t->put(s, 4), end(); };
    if (r.error.empty() && r.what == StepsReport::kResult && r.kind == 'k') why("What it was given was the same: the change comes from inside this kernel.");
    if (r.what == StepsReport::kResult && r.kind == 'w' && r.overlapping) why("Each kernel gives the same when it is waited for, so two of these ran in no fixed order:");
    if (r.what == StepsReport::kGiven) why("The host copied or wrote it since the step before: look there, not in the kernel.");
    if (r.what == StepsReport::kOrder) {
        t->put("In the first run it was " + r.name + ", in another " + (r.other_name.empty() ? "nothing: that run ended" : r.other_name == r.name ? "that too, with other buffers made or freed before it" : r.other_name) + ".", 4), end();
    }
    for (const std::string& l : r.launched) t->put("  " + l), end();
    if (!r.printed_first.empty() || !r.printed_other.empty()) {
        end(), t->put("What it printed differs, though", 3), end();
        t->put("  " + r.printed_first), end(), t->put("  " + r.printed_other), end();
    }
    if (bad && !r.name.empty()) {
        end(), t->put(r.kind == 'w' ? "The wait" : "The step", 3), end();
        t->put("  " + r.name), t->put("  " + step_text(r), 4), end();
        if (!r.before.empty()) t->put("  after " + r.before, 4), end();
    }
    if (!r.places.empty()) {
        end(), t->put("Called from", 3), t->put("  Enter goes there", 4), end();
        for (size_t i = 0; i < r.places.size(); ++i) {
            const StepPlace& p = r.places[i];
            now.place = static_cast<i64>(i);
            t->put("  " + (p.file.starts_with(root + "/") ? p.file.substr(root.size() + 1) + ":" + std::to_string(p.line) : at_text(p))), t->put("  in " + p.function, 4), end();
        }
        now = {};
    }
    for (size_t i = 0; i < r.buffers.size(); ++i) {
        const StepBuffer& b = r.buffers[i];
        end(), now.buffer = static_cast<i64>(i);
        t->put(b.ordinal ? "Buffer " + std::to_string(b.ordinal) : "Its data", 3);
        if (!b.bytes) {
            t->put("  its values were not caught changing again: more runs may", 4), end(), now = {};
            continue;
        }
        t->put("  " + counted(b.bytes, "byte") + ": " + std::to_string(b.differ) + " of " + std::to_string(b.values) + " values differ, read as " + type_of(b.type).words);
        end(), t->put("  t reads them as another type, Enter compares it all", 4), end();
        t->put("  " + std::string(8, ' ') + "at", 4), t->right("one run", 26, 4), t->right("another", 26, 4), end();
        for (const StepValue& v : b.some) t->right(std::to_string(v.index), 12), t->right(v.first, 26), t->right(v.other, 26), end();
        now = {};
    }
    if (!r.notes.empty()) end();
    for (const std::string& n : r.notes) t->put(n, 4), end();
}

}  // namespace blit
