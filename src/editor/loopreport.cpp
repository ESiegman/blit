#include "loopreport.hpp"

#include <algorithm>
#include <charconv>
#include <map>
#include <unordered_map>
#include <utility>

#include "addrsrc.hpp"
#include "codetext.hpp"
#include "ir.hpp"
#include "ircompilers.hpp"
#include "irgraph.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

u32 number_at(std::string_view s, size_t at) {
    u32 n = 0;
    if (at < s.size()) std::from_chars(s.data() + at, s.data() + s.size(), n);
    return n;
}
// The number after `key` in s (0: it is not there); past a "[" (GCC's [4,4]:
// four, times the machine's own) or "vscale x ", which *scaled is told.
u32 number_after(std::string_view s, std::string_view key, bool* scaled = nullptr) {
    size_t at = s.find(key);
    if (at == std::string_view::npos) return 0;
    at += key.size();
    for (const std::string_view w : {"[", "vscale x "})
        if (s.substr(at).starts_with(w)) {
            at += w.size();
            if (scaled) *scaled = true;
        }
    return number_at(s, at);
}

// "loop not vectorized: call instruction cannot be vectorized." as its reason alone.
std::string reason(std::string_view m) {
    if (const size_t at = m.find("not vectorized: "); at != std::string_view::npos) m.remove_prefix(at + 16);
    while (!m.empty() && (m.back() == '.' || m.back() == ' ')) m.remove_suffix(1);
    std::string s(m);
    // (Not a name: "Auto-vectorization", but "SLP".)
    if (s.size() > 1 && s[0] >= 'A' && s[0] <= 'Z' && s[1] >= 'a' && s[1] <= 'z') s[0] = static_cast<char>(s[0] + 32);
    return s;
}

SourceLoop loop_at(const Remark& r) {
    SourceLoop l;
    l.file = r.file, l.line = r.line, l.col = r.col, l.function = r.function;
    return l;
}

// The loops of one place as one: the compiler's several copies of it, by the
// worst that any of them does.
std::vector<SourceLoop> merged(std::vector<SourceLoop> all) {
    std::ranges::stable_sort(all, [](const SourceLoop& a, const SourceLoop& b) { return std::tie(a.file, a.line, a.col) < std::tie(b.file, b.line, b.col); });
    std::vector<SourceLoop> out;
    for (SourceLoop& l : all) {
        l.slow = l.vectorized ? 0 : 1;
        if (out.empty() || out.back().file != l.file || out.back().line != l.line || out.back().col != l.col) {
            out.push_back(std::move(l));
            continue;
        }
        SourceLoop& o = out.back();
        ++o.copies;
        o.slow += l.slow;
        if (!l.vectorized) {
            if (o.why.empty()) o.why = std::move(l.why), o.why_line = l.why_line;
            continue;
        }
        if (!o.vectorized) {  // (what it is like where it is vectorized, and why it is not elsewhere)
            l.copies = o.copies, l.slow = o.slow, l.why = std::move(o.why), l.why_line = o.why_line;
            o = std::move(l);
            continue;
        }
        const auto worse = [](const SourceLoop& a, const SourceLoop& b) { return a.tail != b.tail ? a.tail > b.tail : std::max(a.left, a.left_most) > std::max(b.left, b.left_most); };
        if (worse(l, o)) o.tail = l.tail, o.left = l.left, o.left_most = l.left_most, o.tail_steps = l.tail_steps;
        if (l.steps && (!o.steps || l.steps < o.steps)) o.steps = l.steps, o.scaled = l.scaled, o.bytes = l.bytes;
        o.unaligned = std::max(o.unaligned, l.unaligned);
        o.copy = o.copy || l.copy;
    }
    return out;
}

// ---------------------------------------------------------------- GCC

// What its vectorizer said of a loop in one try, for one kind of vector.
struct GccTry {
    u32 steps = 0, unaligned = 0;
    bool scaled = false, tail = false, peeled = false;
    i64 count = -1;  // how many steps the loop has (-1: not known)
};

void gcc_loops(const std::vector<Remark>& all, std::vector<SourceLoop>* out) {
    GccTry now;
    std::map<std::string, GccTry, std::less<>> tries;  // (by the kind of vector: "V8SF")
    std::string whole, rest;                  // which it chose, and for what is left over
    std::string why;                          // said, and not yet a loop's
    u32 why_line = 0;
    size_t loop = ~size_t{0};                 // the one its last result is of
    bool wants_why = false, wants_rest = false;
    for (const Remark& r : all) {
        if (r.pass != "vect" && !r.pass.empty()) continue;
        const std::string_view m = r.message;
        if (r.step || r.kind == "Analysis") {
            if (m.starts_with("=== analyze_loop_nest")) {
                now = {}, tries.clear(), whole.clear(), rest.clear();
            } else if (m.starts_with("vectorization factor = ") || m.starts_with("vectorization_factor = ")) {
                now.steps = number_after(m, "factor = ", &now.scaled);
                now.unaligned = 0;  // (counted from here in each try)
                if (const u32 n = number_after(m, "niters = ")) now.count = n;
            } else if (m.starts_with("Vectorizing an unaligned access")) {
                ++now.unaligned;
            } else if (m.starts_with("epilog loop required")) {
                now.tail = true;
            } else if (m.find("forced using peeling") != std::string_view::npos) {
                now.peeled = true;
            } else if (const size_t mode = m.find(" with vector mode "); m.starts_with("***** Analysis") && mode != std::string_view::npos) {
                if (m.find("succeeded") < mode) tries[std::string(m.substr(mode + 18))] = now;
                now = {};
            } else if (m.starts_with("***** Choosing vector mode ")) {
                whole = m.substr(27);
            } else if (m.starts_with("***** Choosing epilogue vector mode ")) {
                rest = m.substr(36);
            } else if (loop != ~size_t{0} && m.find("versioned for vectorization because of possible aliasing") != std::string_view::npos) {
                (*out)[loop].copy = true;
            }
            continue;
        }
        if (r.kind == "Passed") {
            const bool second = m.starts_with("epilogue loop vectorized");
            if (!second && !m.starts_with("loop vectorized")) {
                if (loop != ~size_t{0} && m.find("because of possible aliasing") != std::string_view::npos) (*out)[loop].copy = true;
                continue;
            }
            // (Before GCC 14 the loop over what is left is said in the same words as the first.)
            const auto same = [&](const SourceLoop& l) { return l.line == r.line && l.col == r.col && l.file == r.file; };
            if (loop != ~size_t{0} && same((*out)[loop]) && (second || wants_rest)) {
                SourceLoop& l = (*out)[loop];
                wants_rest = false;
                const auto it = tries.find(rest);
                const GccTry t = it == tries.end() ? GccTry{number_after(m, "unroll factor "), 0, false, true, true, -1} : it->second;
                l.tail_steps = t.steps;
                l.tail = t.tail ? SourceLoop::kSome : SourceLoop::kNone;
                l.left_most = t.steps > 1 && t.tail && !t.scaled ? t.steps - 1 : 0;
                if (l.left && t.steps) l.left = !t.tail ? 0 : l.left % t.steps ? l.left % t.steps : t.steps;
                continue;
            }
            if (second) continue;
            SourceLoop l = loop_at(r);
            l.vectorized = true;
            l.bytes = number_after(m, "vectorized using ");
            const auto it = tries.find(whole);
            if (it != tries.end()) {
                const GccTry& t = it->second;
                l.steps = t.steps, l.scaled = t.scaled, l.unaligned = t.unaligned;
                l.tail = t.tail ? SourceLoop::kSome : SourceLoop::kNone;
                if (t.tail && t.steps > 1 && !t.scaled) {
                    l.left_most = t.steps - 1;
                    // (All of a last whole vector, where its last step may not be done with the others.)
                    if (t.count > 0 && !t.peeled) l.left = static_cast<u32>(t.count % t.steps ? t.count % t.steps : t.steps);
                }
            } else {
                l.steps = number_after(m, "unroll factor ", &l.scaled);
            }
            wants_rest = !rest.empty();
            wants_why = false, why.clear();
            loop = out->size();
            out->push_back(std::move(l));
        } else if (m.starts_with("couldn't vectorize loop")) {
            SourceLoop l = loop_at(r);
            loop = out->size();
            // (Its record says why before this, its text after.)
            wants_why = why.empty();
            wants_rest = false;
            l.why = std::exchange(why, {}), l.why_line = why_line;
            out->push_back(std::move(l));
        } else if (m.starts_with("not vectorized: ")) {
            if (wants_why && loop != ~size_t{0}) {
                (*out)[loop].why = reason(m), (*out)[loop].why_line = r.line;
                wants_why = false;
            } else {
                why = reason(m), why_line = r.line;
            }
        }
    }
}

std::vector<std::string> with_files(const char* script, std::vector<std::string> words) {
    std::vector<std::string> out{"sh", "-c", std::string("d=$(mktemp -d \"${TMPDIR:-/tmp}/blit-loops.XXXXXX\") || exit 1\ntrap 'rm -rf \"$d\"' EXIT\n") + script, "sh"};
    out.insert(out.end(), std::make_move_iterator(words.begin()), std::make_move_iterator(words.end()));
    return out;
}

std::vector<std::string> gcc_command(std::vector<std::string> compile) {
    // (Before GCC 9 there is no "internals", and nothing said of what is left over.)
    return with_files(
        "for what in vec-all-internals vec-all; do\n"
        "  \"$@\" -w -fno-lto -S -o \"$d/out\" \"-fopt-info-$what=$d/said\" 2>\"$d/err\" </dev/null; s=$?\n"
        "  [ $s != 0 ] || [ ! -s \"$d/said\" ] || break\n"
        "done\n"
        "[ $s = 0 ] || { cat \"$d/err\" >&2; exit $s; }\n"
        "[ ! -f \"$d/said\" ] || cat \"$d/said\"",
        std::move(compile));
}

std::vector<SourceLoop> gcc_read(std::string_view output) { return remark_loops(parse_remarks(output, ~size_t{0}, true)); }

// ---------------------------------------------------------------- Clang

void clang_loops(const std::vector<Remark>& all, std::vector<SourceLoop>* out) {
    std::string why;
    const Remark* of = nullptr;  // where that was said
    const auto alone = [&] {     // (a reason no loop came after: the loop is where it was said)
        if (!of) return;
        SourceLoop l = loop_at(*of);
        l.why = why, l.why_line = l.line;
        out->push_back(std::move(l));
        of = nullptr;
    };
    for (const Remark& r : all) {
        if (r.pass != "loop-vectorize") continue;
        const std::string_view m = r.message;
        if (of && of->function != r.function) alone();
        if (r.kind == "Passed") {
            alone();
            if (!m.starts_with("vectorized ")) continue;
            SourceLoop l = loop_at(r);
            l.vectorized = true;
            l.steps = number_after(m, "vectorization width: ", &l.scaled);
            if (l.steps == 1 && !l.scaled) continue;
            const u32 at_once = std::max<u32>(1, number_after(m, "interleaved count: "));
            // (Several vectors at a time: what is left over is counted from all of them.)
            l.left_most = l.scaled ? 0 : l.steps * at_once - 1;
            out->push_back(std::move(l));
        } else if (r.kind == "Missed") {
            SourceLoop l = loop_at(r);
            if (of) l.why = why, l.why_line = of->line;
            of = nullptr;
            out->push_back(std::move(l));
        } else if (m.starts_with("loop not vectorized") && !of) {
            why = reason(m), of = &r;
        }
    }
    alone();
    for (SourceLoop& l : *out)
        if (!l.vectorized && l.why == "loop not vectorized") l.why.clear();
}

// A place as LLVM's metadata has it: "!26 = !DILocation(line: 3, column: 5, ...)".
struct Place {
    u32 line = 0, col = 0;
    auto operator<=>(const Place&) const = default;
};
struct Meta {
    std::unordered_map<u32, Place> places;
    std::unordered_map<u32, u32> loops;  // (a loop's own node: the first place in it)
};

Meta read_meta(std::string_view ir) {
    Meta out;
    std::vector<std::pair<u32, std::vector<u32>>> nodes;
    for (size_t at = 0; at < ir.size();) {
        const size_t nl = std::min(ir.find('\n', at), ir.size());
        const std::string_view l = ir.substr(at, nl - at);
        at = nl + 1;
        if (!l.starts_with('!')) continue;
        const u32 id = number_at(l, 1);
        if (l.find(" = !DILocation(") != std::string_view::npos) {
            out.places[id] = {number_after(l, "line: "), number_after(l, "column: ")};
        } else if (const size_t d = l.find(" = distinct !{!"); d != std::string_view::npos) {
            std::vector<u32> of;
            for (size_t k = l.find('!', d + 13); k != std::string_view::npos; k = l.find('!', k + 1)) of.push_back(number_at(l, k + 1));
            nodes.emplace_back(id, std::move(of));
        }
    }
    for (const auto& [id, of] : nodes)
        for (const u32 n : of)
            if (n != id && out.places.contains(n)) {
                out.loops[id] = n;
                break;
            }
    return out;
}

// A load or a store of several values at once: "load <8 x float>, ptr %p, align 4".
struct VectorAccess {
    u32 count = 0, bytes = 0, align = 0;  // (bytes: one value's)
    bool scaled = false;
};
bool vector_access(std::string_view l, VectorAccess* v) {
    size_t at = l.find("load <");
    if (at == std::string_view::npos && !str_trim(l, " ").starts_with("store <")) return false;
    at = l.find('<', at == std::string_view::npos ? 0 : at) + 1;
    if (l.substr(at).starts_with("vscale x ")) v->scaled = true, at += 9;
    v->count = number_at(l, at);
    const size_t x = l.find(" x ", at);
    if (x == std::string_view::npos) return false;
    const std::string_view type = l.substr(x + 3, l.find('>', x) - x - 3);
    v->bytes = type == "double" || type.starts_with("ptr") ? 8 : type == "float" ? 4 : type == "half" || type == "bfloat" ? 2 : type.starts_with('i') ? std::max<u32>(1, number_at(type, 1) / 8) : 0;
    v->align = number_after(l, ", align ");
    return v->count && v->bytes;
}
bool scalar_access(std::string_view l) {
    l = str_trim(l, " ");
    return (l.starts_with("store ") && !l.starts_with("store <")) || (l.find(" = load ") != std::string_view::npos && l.find("load <") == std::string_view::npos);
}

// A loop of the IR: its blocks, and what they do.
struct IrLoop {
    u32 head = 0, latch = 0;
    Place at;
    std::vector<bool> in;
    u32 width = 0;           // the most steps an access of it does (0: it has no vectors)
    std::vector<u32> exits;  // blocks it goes on to
};

std::string_view line_of(std::string_view text, size_t from, size_t* next) {
    const size_t nl = std::min(text.find('\n', from), text.size());
    *next = nl + 1;
    return text.substr(from, nl - from);
}
u32 last_number(std::string_view l, std::string_view key) {
    const size_t at = l.rfind(key);
    return at == std::string_view::npos ? ~0u : number_at(l, at + key.size());
}

// What a function's IR says of the loops Clang said it vectorized there.
void clang_function(std::string_view ir, const IrFunction& f, const Meta& meta, const std::vector<Remark>& remarks, const std::vector<SourceLoop*>& said) {
    const size_t n = f.blocks.size();
    std::vector<std::vector<u32>> to(n), from(n);
    for (u32 b = 0; b < n; ++b)
        for (const IrWay& w : f.blocks[b].ways)
            if (w.to < n) to[b].push_back(w.to), from[w.to].push_back(b);
    const std::vector<u32> up = ir_dominators(to, 0);
    const auto dominates = [&](u32 a, u32 b) {
        for (; b < n; b = up[b]) {
            if (a == b) return true;
            if (up[b] == b) break;
        }
        return false;
    };
    std::vector<IrLoop> loops;
    for (u32 b = 0; b < n; ++b)
        for (const u32 head : to[b]) {
            if (!dominates(head, b)) continue;
            IrLoop l;
            l.head = head, l.latch = b;
            // (Where it is, by its own node, else by the jump that goes round.)
            size_t next = 0;
            for (size_t at = f.blocks[b].at; at < f.blocks[b].end; at = next) {
                const std::string_view line = line_of(ir, at, &next);
                if (line.find("br ") == std::string_view::npos && line.find("switch ") == std::string_view::npos) continue;
                const auto node = meta.loops.find(last_number(line, "!llvm.loop !"));
                const auto place = meta.places.find(node != meta.loops.end() ? node->second : last_number(line, "!dbg !"));
                if (place != meta.places.end()) l.at = place->second;
            }
            l.in.assign(n, false);
            l.in[head] = true;
            for (std::vector<u32> todo{b}; !todo.empty();) {
                const u32 x = todo.back();
                todo.pop_back();
                if (l.in[x]) continue;
                l.in[x] = true;
                todo.insert(todo.end(), from[x].begin(), from[x].end());
            }
            for (u32 x = 0; x < n; ++x)
                if (l.in[x])
                    for (const u32 t : to[x])
                        if (!l.in[t]) l.exits.push_back(t);
            loops.push_back(std::move(l));
        }
    // (The innermost only: an outer one has its loops' accesses in it.)
    std::erase_if(loops, [&](const IrLoop& l) { return std::ranges::any_of(loops, [&](const IrLoop& o) { return o.head != l.head && l.in[o.head]; }); });
    struct Access {
        u32 block;
        Place at;
        VectorAccess v;  // (count 0: of one value)
        bool store;
    };
    std::vector<Access> accesses;
    for (u32 b = 0; b < n; ++b) {
        size_t next = 0;
        for (size_t at = f.blocks[b].at; at < f.blocks[b].end; at = next) {
            const std::string_view l = line_of(ir, at, &next);
            Access a{b, {}, {}, str_trim(l, " ").starts_with("store ")};
            if (!vector_access(l, &a.v)) {
                a.v = {};
                if (!scalar_access(l)) continue;
            }
            if (const auto p = meta.places.find(last_number(l, "!dbg !")); p != meta.places.end()) a.at = p->second;
            accesses.push_back(a);
        }
    }
    for (IrLoop& l : loops)
        for (const Access& a : accesses)
            if (l.in[a.block]) l.width = std::max(l.width, a.v.count);
    // From a block on, going round no loop again.
    const auto reached = [&](const std::vector<u32>& starts) {
        std::vector<bool> seen(n, false);
        for (std::vector<u32> todo = starts; !todo.empty();) {
            const u32 x = todo.back();
            todo.pop_back();
            if (seen[x]) continue;
            seen[x] = true;
            for (const u32 t : to[x])
                if (!dominates(t, x)) todo.push_back(t);
        }
        return seen;
    };
    for (SourceLoop* s : said) {
        // The IR's loops of this one: the vectors', what is left over's, a second vectors'.
        const IrLoop *whole = nullptr, *rest = nullptr;
        std::vector<const IrLoop*> one;
        for (const IrLoop& l : loops) {
            if (l.at.line != s->line) continue;
            if (!l.width) one.push_back(&l);
            else if (!whole || l.width > whole->width) rest = whole, whole = &l;
            else if (l.width < whole->width) rest = &l;
        }
        // The places its vectors are read and written from; those not aligned,
        // each place once (several vectors at a time read each several times).
        std::vector<std::pair<Place, bool>> places, off;
        // (With so few steps that the vectors' loop is unrolled away too:
        // those in no loop, on its lines, up to where the next loop is.)
        const auto of_it = [&](const Access& a) {
            if (whole) return static_cast<bool>(whole->in[a.block]);
            return a.v.count >= s->steps && a.at.line >= s->line && std::ranges::none_of(loops, [&](const IrLoop& l) { return l.in[a.block]; }) &&
                   std::ranges::none_of(said, [&](const SourceLoop* o) { return o->line > s->line && o->line <= a.at.line; });
        };
        for (const Access& a : accesses) {
            if (!a.v.count || !of_it(a)) continue;
            places.emplace_back(a.at, a.store);
            s->bytes = std::max(s->bytes, std::min(a.v.count, s->steps ? s->steps : a.v.count) * a.v.bytes);
            // (Of values gathered in groups, more than a vector's worth is read at once.)
            if (!a.v.scaled && a.v.align < std::min(a.v.count, s->steps ? s->steps : a.v.count) * a.v.bytes) off.emplace_back(a.at, a.store);
        }
        std::ranges::sort(off);
        s->unaligned = static_cast<u32>(std::ranges::unique(off).begin() - off.begin());
        // A second vector loop unrolled away: its accesses, narrower, are still there.
        u32 second = rest ? rest->width : 0;
        if (whole && !rest)
            for (const Access& a : accesses)
                if (a.v.count > 1 && a.v.count < whole->width && !whole->in[a.block] && f.blocks[a.block].name.find("vec.epilog") != std::string::npos &&
                    std::ranges::find(places, std::pair(a.at, a.store)) != places.end())
                    second = std::max(second, a.v.count);
        // The loops of it unrolled whole, in the order they were: the vectors'
        // where they are gone, then what was left over's, with its count.
        std::vector<u32> gone;
        for (const Remark& r : remarks)
            if (r.pass == "loop-unroll" && r.name == "FullyUnrolled" && r.line == s->line && r.col == s->col && r.function == s->function) gone.push_back(number_after(r.message, "loop with "));
        const size_t vectors = (whole ? 0 : 1) + (second && !rest ? 1 : 0);
        const std::vector<bool> after = whole ? reached(whole->exits) : std::vector<bool>(n, false);
        const bool loop_left = std::ranges::any_of(one, [&](const IrLoop* l) { return whole && after[l->head]; });
        s->tail_steps = second;
        if (gone.size() > vectors) {
            s->tail = SourceLoop::kSome, s->left = gone.back();
        } else if (loop_left) {
            s->tail = SourceLoop::kSome;
            if (second && !s->scaled) s->left_most = second - 1;
        } else {
            s->tail = SourceLoop::kNone, s->left_most = 0;
        }
        s->copy = !loop_left && !one.empty();
    }
}

constexpr std::string_view kIrMark = "@@ blit: the IR\n";

std::vector<std::string> clang_command(std::vector<std::string> compile) {
    return with_files(
        "\"$@\" -w -fno-lto -gline-tables-only -fno-discard-value-names -S -emit-llvm -o \"$d/ir\" -fsave-optimization-record"
        " \"-foptimization-record-file=$d/said\" '-foptimization-record-passes=loop-vectorize|loop-unroll' 2>\"$d/err\" </dev/null; s=$?\n"
        "[ $s = 0 ] || { cat \"$d/err\" >&2; exit $s; }\n"
        "[ ! -f \"$d/said\" ] || cat \"$d/said\"\n"
        "echo; echo '@@ blit: the IR'; cat \"$d/ir\"",
        std::move(compile));
}

std::vector<SourceLoop> clang_read(std::string_view output) {
    const size_t mark = output.find(kIrMark);
    const std::vector<Remark> remarks = parse_remarks(output.substr(0, mark), ~size_t{0}, true);
    std::vector<SourceLoop> all;
    clang_loops(remarks, &all);
    if (mark == std::string_view::npos || std::ranges::none_of(all, &SourceLoop::vectorized)) return merged(std::move(all));
    const std::string_view ir = output.substr(mark + kIrMark.size());
    const Meta meta = read_meta(ir);
    const IrAdapter* llvm = ir_adapter("llvm-ir");
    IrReader reader(ir);
    if (!llvm) return merged(std::move(all));
    llvm->read(ir, reader);
    const std::shared_ptr<const void> facts = reader.take().facts;
    const IrText& text = *static_cast<const IrText*>(facts.get());
    std::map<std::string, std::vector<SourceLoop*>, std::less<>> by;
    for (SourceLoop& l : all)
        if (l.vectorized) by[l.function].push_back(&l);
    for (const IrFunction& f : text.functions) {
        const auto it = by.find(f.name.starts_with("_Z") ? demangled(f.name) : f.name);
        if (it != by.end() && !f.blocks.empty()) clang_function(ir, f, meta, remarks, it->second);
    }
    return merged(std::move(all));
}

}  // namespace

std::vector<SourceLoop> remark_loops(const std::vector<Remark>& all) {
    std::vector<SourceLoop> out;
    gcc_loops(all, &out);
    clang_loops(all, &out);
    std::erase_if(out, [](const SourceLoop& l) { return !l.line; });
    return merged(std::move(out));
}

const std::vector<LoopReporter>& loop_reporters() {
    static const std::vector<LoopReporter> kAll{
        {"GCC", is_gcc, gcc_command, gcc_read},
        {"Clang", [](std::string_view version) { return version.find("clang") != std::string_view::npos; }, clang_command, clang_read},
    };
    return kAll;
}

const LoopReporter* loop_reporter(std::string_view version) {
    for (const LoopReporter& r : loop_reporters())
        if (r.makes(version)) return &r;
    return nullptr;
}

std::string loop_level(const std::vector<std::string>& compile) {
    std::string level;
    for (const std::string& w : compile)
        if (w.starts_with("-O")) level = w;
    return level.empty() || level == "-O0" || level == "-O1" || level == "-O" || level == "-Og" ? "-O3" : "";
}

namespace {

// The loops written in a text, each from its first word to past its end.
struct LoopFinder {
    std::string_view text;
    std::vector<CodeToken> tokens;
    std::vector<std::pair<u64, u64>> found;

    char sign(size_t i) const { return i < tokens.size() && tokens[i].kind == CodeToken::kSign ? text[tokens[i].s] : 0; }
    std::string_view word(size_t i) const { return i < tokens.size() && tokens[i].kind == CodeToken::kWord ? text.substr(tokens[i].s, tokens[i].e - tokens[i].s) : std::string_view(); }
    // Past the bracket that closes the one at i, what is inside looked at too.
    size_t brackets(size_t i, u32 deep) {
        const char open = sign(i), close = open == '(' ? ')' : open == '[' ? ']' : '}';
        for (++i; i < tokens.size() && sign(i) != close;) {
            if (const char c = sign(i); c == ')' || c == ']' || c == '}') return i;  // (not a pair: an #if's two halves)
            i = open == '{' ? statement(i, deep + 1) : sign(i) == '(' || sign(i) == '[' || sign(i) == '{' ? brackets(i, deep + 1) : i + 1;
        }
        return i + 1;
    }
    size_t statement(size_t i, u32 deep) {
        if (deep > 200 || i >= tokens.size()) return i + 1;
        const size_t from = i;
        if (sign(i) == '{') return brackets(i, deep);
        const std::string_view w = word(i);
        if (w == "for" || w == "while" || w == "if" || w == "switch") {
            for (++i; word(i) == "constexpr" || word(i) == "co_await";) ++i;
            if (sign(i) != '(') return i;
            i = statement(brackets(i, deep), deep + 1);
            if (w == "if" && word(i) == "else") i = statement(i + 1, deep + 1);
            if (w[0] == 'f' || w[0] == 'w') keep(from, i);
            return i;
        }
        if (w == "do") {
            i = statement(i + 1, deep + 1);
            if (word(i) == "while" && sign(i + 1) == '(') i = brackets(i + 1, deep);
            keep(from, i);
            return i;
        }
        for (; i < tokens.size(); ) {
            const char c = sign(i);
            if (c == ';') return i + 1;
            if (c == '}' || c == ')' || c == ']') return std::max(i, from + 1);
            if (c != '(' && c != '[' && c != '{') {
                ++i;
                continue;
            }
            i = brackets(i, deep);
            // (A function's body, a namespace's: it ends there, with no ";".)
            if (c == '{' && sign(i) != ';' && sign(i) != ',' && sign(i) != ')' && sign(i) != '(' && sign(i) != '.') return i;
        }
        return i;
    }
    void keep(size_t from, size_t to) {
        if (to > from && to <= tokens.size()) found.emplace_back(tokens[from].s, tokens[to - 1].e);
    }
    void all() {
        CodeLexer lex(text, code_style("cpp"));
        for (CodeToken k = lex.next(); k.kind != CodeToken::kEnd; k = lex.next())
            if (!k.blank() && !k.comment()) tokens.push_back(k);
        for (size_t i = 0; i < tokens.size();) i = statement(i, 0);
    }
};

// Where each line starts.
std::vector<u64> line_starts(std::string_view text) {
    std::vector<u64> starts{0};
    for (size_t at = text.find('\n'); at != std::string_view::npos; at = text.find('\n', at + 1)) starts.push_back(at + 1);
    return starts;
}

}  // namespace

std::vector<std::pair<u32, u32>> source_loops(std::string_view text) {
    LoopFinder f{text, {}, {}};
    f.all();
    const std::vector<u64> starts = line_starts(text);
    const auto line_of = [&](u64 at) { return static_cast<u32>(std::ranges::upper_bound(starts, at) - starts.begin()); };
    std::vector<std::pair<u32, u32>> out;
    for (const auto& [from, to] : f.found) out.emplace_back(line_of(from), line_of(to > from ? to - 1 : from));
    return out;
}

void drop_outer_loops(std::string_view text, std::vector<SourceLoop>* loops) {
    LoopFinder f{text, {}, {}};
    f.all();
    const std::vector<u64> starts = line_starts(text);
    // Each one's own statement: the smallest around its place.
    std::vector<std::pair<u64, u64>> of;
    for (const SourceLoop& l : *loops) {
        std::pair<u64, u64> own{0, 0};
        if (l.line && l.line <= starts.size()) {
            const u64 at = starts[l.line - 1] + (l.col ? l.col - 1 : 0);
            for (const auto& s : f.found)
                if (s.first <= at && at < s.second && (own.second == own.first || s.second - s.first < own.second - own.first)) own = s;
        }
        of.push_back(own);
    }
    size_t i = 0;
    std::erase_if(*loops, [&](const SourceLoop& l) {
        const auto me = of[i++];
        return !l.vectorized && std::ranges::any_of(of, [&](const auto& o) { return o != me && o.second > o.first && me.first <= o.first && o.second <= me.second; });
    });
}

bool loop_marked(const SourceLoop& l) { return l.slow || l.tail == SourceLoop::kSome || l.unaligned; }

std::string loop_words(const SourceLoop& l) {
    std::string out;
    if (l.vectorized) {
        out = l.steps ? std::to_string(l.steps) + (l.scaled ? " or more" : "") + " at a time" : "vectorized";
        if (l.tail_steps && l.tail != SourceLoop::kNotSaid) out += ", then " + std::to_string(l.tail_steps);
        if (l.tail == SourceLoop::kSome) {
            if (l.left) out += l.left == 1 ? ", the last one alone" : ", the last " + std::to_string(l.left) + " one by one";
            else if (l.left_most == 1) out += ", the last may be alone";
            else if (l.left_most) out += ", up to " + std::to_string(l.left_most) + " left one by one";
            else out += ", the rest one by one";
        }
        if (l.unaligned) out += ", " + std::to_string(l.unaligned) + (l.unaligned == 1 ? " unaligned access" : " unaligned accesses");
        if (l.copy) out += ", one by one if its arrays overlap";
    }
    if (l.slow) {
        out += (out.empty() ? "" : "; ") + std::string("not vectorized");
        if (l.slow < l.copies) out += " in " + std::to_string(l.slow) + " of its " + std::to_string(l.copies) + " copies";
        if (!l.why.empty()) out += ": " + l.why;
    }
    return out;
}

}  // namespace blit
