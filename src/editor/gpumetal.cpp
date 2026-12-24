// Metal's GPU code (gpucode.hpp's adapter): its AIR, the LLVM IR Apple's
// compiler writes for a shader and a .metallib carries. It is the last form
// there is to read: what an Apple GPU runs is made from it by the driver,
// and no tool of Apple's lists that.
//
// The compiler's text (`metal -S -emit-llvm`) and a library's (each of its
// functions is a bitcode file, read by llvm-dis) are the same, and which
// line each instruction is of is the IR viewer's to say (ir.hpp's "llvm-ir").
#include <algorithm>
#include <charconv>

#include "gpucode.hpp"
#include "ir.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

template <typename F>
void each_line(std::string_view text, F f) {
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        f(text.substr(at, nl - at));
        at = nl + 1;
    }
}

const std::vector<CountShown> kCounts = {
    {"threadgroup", "{shared:b}", CountShown::kNotZero},
    {"buffers", "{buffers}", CountShown::kNotZero},
    {"textures", "{textures}", CountShown::kNotZero},
    {"samplers", "{samplers}", CountShown::kNotZero},
};

std::string_view base_name(std::string_view p) { return p.substr(p.find_last_of('/') + 1); }

// ---------------------------------------------------------------- the command

bool metal_command(const std::vector<std::string>& argv) {
    if (argv.empty()) return false;
    if (base_name(argv[0]) == "metal") return true;
    return base_name(argv[0]) == "xcrun" && std::ranges::find(argv, std::string("metal")) != argv.end();
}

// The compiler is Xcode's, found by xcrun; it is asked to write to a file, as its own guide has it.
constexpr const char* kCompiled = R"sh(command -v "$1" > /dev/null || exit 127
d=$(mktemp -d) || exit 1
trap 'rm -rf "$d"' EXIT
"$@" -o "$d/k.ll" || exit $?
cat "$d/k.ll"
)sh";

// A library's functions: each is an LLVM bitcode file in its wrapper (the
// bytes DE C0 17 0B, then at 8 where the bitcode starts and how long it is).
// (Looked for with od and awk: a Mac's grep does not find bytes that are no text.)
constexpr const char* kLibrary = R"sh(if ! command -v llvm-dis > /dev/null; then
  for v in 25 24 23 22 21 20 19 18; do
    if command -v llvm-dis-$v > /dev/null; then dis=llvm-dis-$v; break; fi
  done
else
  dis=llvm-dis
fi
[ -n "$dis" ] || { echo 'blit-gpu-missing: llvm-dis' >&2; exit 127; }
d=$(mktemp -d) || exit 1
trap 'rm -rf "$d"' EXIT
none=1
for at in $(od -An -v -tx1 "$p" | awk '{
  gsub(/ +/, " "); sub(/ $/, "")
  s = last $0; from = (NR - 1) * 16 - length(last) / 3
  for (skip = 0; (i = index(substr(s, skip + 1), " de c0 17 0b")); skip += i + 11) print from + (skip + i - 1) / 3
  last = substr(s, length(s) - 8)
}'); do
  set -- $(od -An -tu4 -j $((at + 8)) -N 8 "$p")
  tail -c +$((at + 1)) "$p" | head -c $(($1 + $2)) > "$d/k.bc"
  $dis -o - "$d/k.bc" && none=
done
[ -z "$none" ] || { echo 'blit-gpu-why: it has no AIR in it' >&2; exit 4; }
)sh";

GpuMake metal_make(const GpuAsk& ask) {
    GpuMake m;
    if (ask.file.ends_with(".metallib")) {
        m.argv = {"sh", "-c", "p=$1; dis=\n" + std::string(kLibrary), "sh", ask.file};
        return m;
    }
    std::vector<std::string> argv = metal_command(ask.argv) ? compile_view_command(ask.argv, AsmKind::kIr) : std::vector<std::string>{"xcrun", "-sdk", "macosx", "metal", ask.file};
    argv.insert(argv.end() - 1, {"-S", "-emit-llvm", "-gline-tables-only"});
    argv.insert(argv.end() - 1, ask.extra.begin(), ask.extra.end());
    m.argv = {"sh", "-c", kCompiled, "sh"};
    m.argv.insert(m.argv.end(), argv.begin(), argv.end());
    return m;
}

// ---------------------------------------------------------------- LLVM's text

bool name_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '$' || c == '-'; }

// The name at the sign (@ or %) at `at`, without its quotes.
std::string_view name_at(std::string_view l, size_t at) {
    if (at + 1 >= l.size()) return {};
    if (l[at + 1] == '"') return l.substr(at + 2, l.find('"', at + 2) - at - 2);
    size_t e = at + 1;
    while (e < l.size() && name_char(l[e])) ++e;
    return l.substr(at + 1, e - at - 1);
}

i64 number(std::string_view s) {
    i64 n = 0;
    std::from_chars(s.data(), s.data() + s.size(), n);
    return n;
}

struct Extent {
    i64 bytes = 0, align = 1;
};
using Types = std::map<std::string, std::string, std::less<>>;  // "%struct.Cell", and what it is

// What a type takes, from the front of *s ("[256 x float]", "<3 x half>", "%struct.Cell").
Extent extent(std::string_view* s, const Types& types, int deep = 0) {
    *s = trim(*s);
    if (s->empty() || deep > 32) return {};
    auto skip = [&](char c) {
        *s = trim(*s);
        if (s->starts_with(c)) s->remove_prefix(1);
    };
    const char c = s->front();
    if (c == '[' || (c == '<' && s->substr(1).find_first_not_of(' ') != std::string_view::npos && s->at(1) != '{')) {
        s->remove_prefix(1);
        const i64 n = number(*s);
        s->remove_prefix(std::min(s->find(" x ") == std::string_view::npos ? s->size() : s->find(" x ") + 3, s->size()));
        const Extent of = extent(s, types, deep + 1);
        skip(c == '[' ? ']' : '>');
        if (c == '[') return {of.bytes * n, of.align};
        i64 whole = 1;
        while (whole < of.bytes * n) whole *= 2;  // (a vector of three takes the room of four)
        return {whole, whole};
    }
    if (c == '{' || c == '<') {
        const bool packed = c == '<';
        s->remove_prefix(packed ? 2 : 1);
        Extent all;
        while (!s->empty() && !trim(*s).starts_with('}')) {
            const size_t was = s->size();
            const Extent of = extent(s, types, deep + 1);
            const i64 align = packed ? 1 : std::max<i64>(1, of.align);
            all.bytes = (all.bytes + align - 1) / align * align + of.bytes;
            all.align = std::max(all.align, align);
            skip(',');
            if (s->size() == was) return all;
        }
        skip('}');
        if (packed) skip('>');
        all.bytes = (all.bytes + all.align - 1) / all.align * all.align;
        return all;
    }
    if (c == '%') {
        const std::string_view name = name_at(*s, 0);
        const auto it = types.find(name);
        s->remove_prefix(static_cast<size_t>(name.data() - s->data()) + name.size());
        skip('"');
        if (it == types.end()) return {};
        std::string_view is = it->second;
        return extent(&is, types, deep + 1);
    }
    size_t e = 0;
    while (e < s->size() && name_char((*s)[e])) ++e;
    const std::string_view w = s->substr(0, e);
    s->remove_prefix(std::max<size_t>(e, 1));
    i64 bytes = 0;
    if (w == "half" || w == "bfloat") bytes = 2;
    else if (w == "float") bytes = 4;
    else if (w == "double" || w == "ptr") bytes = 8;
    else if (w.starts_with('i')) bytes = (number(w.substr(1)) + 7) / 8;
    if (w == "ptr" && trim(*s).starts_with("addrspace(")) s->remove_prefix(std::min(s->find(')'), s->size() - 1) + 1);
    return {bytes, std::max<i64>(1, bytes)};
}

// An instruction without what only the optimizer reads: its metadata ("!tbaa !25") and its attributes' number ("#1").
std::string_view plain(std::string_view l) {
    for (size_t at = l.rfind(", !"); at != std::string_view::npos && l.find('"', at) == std::string_view::npos && l.find(')', at) == std::string_view::npos; at = l.rfind(", !")) l = l.substr(0, at);
    l = trim(l);
    if (const size_t hash = l.rfind(" #"); hash != std::string_view::npos && l.find_first_not_of("0123456789", hash + 2) == std::string_view::npos) l = trim(l.substr(0, hash));
    return l;
}

// What the module's metadata says of a function: what it is for ("kernel"), and what it is given.
struct Stage {
    std::string kind;
    std::string given;  // "%1 cells, %2 atlas"
    i64 buffers = 0, textures = 0, samplers = 0;
};
std::map<std::string, Stage, std::less<>> stages(std::string_view text) {
    std::map<std::string, Stage, std::less<>> out;
    std::map<i64, std::string_view> nodes;
    std::vector<std::pair<std::string, i64>> of;  // a kind and a node of its
    auto named = [](std::string_view l, auto&& f) {
        for (size_t at = l.find('!'); at != std::string_view::npos; at = l.find('!', at + 1))
            if (at + 1 < l.size() && l[at + 1] >= '0' && l[at + 1] <= '9') f(number(l.substr(at + 1)));
    };
    each_line(text, [&](std::string_view l) {
        if (!l.starts_with('!')) return;
        const size_t eq = l.find(" = ");
        if (eq == std::string_view::npos) return;
        if (l[1] >= '0' && l[1] <= '9') {
            nodes[number(l.substr(1))] = l.substr(eq + 3);
            return;
        }
        for (const char* kind : {"kernel", "vertex", "fragment", "mesh", "object", "visible", "intersection"})
            if (l.substr(0, eq) == std::string("!air.") + kind) named(l.substr(eq), [&](i64 n) { of.emplace_back(kind, n); });
    });
    for (const auto& [kind, id] : of) {
        const std::string_view node = nodes[id];
        const size_t at = node.find('@');
        if (at == std::string_view::npos) continue;
        Stage& s = out[std::string(name_at(node, at))];
        s.kind = kind;
        // (Its own name, what it gives, what it is given: the last of them.)
        i64 args = -1;
        named(node, [&](i64 n) { args = n; });
        if (const auto it = nodes.find(args); it != nodes.end())
            named(it->second, [&](i64 n) {
                const std::string_view arg = nodes[n];
                if (!arg.starts_with("!{i32 ")) return;
                const i64 which = number(arg.substr(6));
                s.buffers += arg.find("!\"air.buffer\"") != std::string_view::npos;
                s.textures += arg.find("!\"air.texture\"") != std::string_view::npos;
                s.samplers += arg.find("!\"air.sampler\"") != std::string_view::npos;
                constexpr std::string_view kName = "!\"air.arg_name\", !\"";
                if (const size_t in = arg.find(kName); in != std::string_view::npos) {
                    const std::string_view name = arg.substr(in + kName.size());
                    s.given += (s.given.empty() ? "%" : ", %") + std::to_string(which) + " " + std::string(name.substr(0, name.find('"')));
                }
            });
    }
    return out;
}

GpuListing metal_read(const GpuOutput& o) {
    GpuListing l;
    GpuText out(o.source, false);
    const IrAdapter* const ir = ir_adapter("llvm-ir");
    // (Several modules one after another: each its own numbers for its metadata.)
    std::vector<std::string_view> modules;
    for (size_t at = 0; at < o.out.size();) {
        const size_t next = std::min(o.out.find("\n; ModuleID = ", at + 1), o.out.size());
        modules.push_back(o.out.substr(at, next - at));
        at = next;
    }
    for (const std::string_view module : modules) {
        const std::map<std::string, Stage, std::less<>> known = stages(module);
        const IrShown shown = ir && ir->show ? ir->show(module, o.source, false) : IrShown{std::string(module), {}, {}, {}};
        Types types;
        GpuShared shared;
        std::vector<std::string_view> globals;
        each_line(shown.text, [&](std::string_view line) {
            const size_t eq = line.find(" = ");
            if (line.starts_with('%') && line.substr(std::min(eq, line.size())).starts_with(" = type ")) types[std::string(name_at(line, 0))] = line.substr(eq + 8);
            if (line.starts_with('@') && eq != std::string_view::npos) globals.push_back(line);
        });
        for (const std::string_view g : globals) {
            // "@tile = internal addrspace(3) global [256 x float] undef, align 4": 3 is the memory a threadgroup shares.
            const size_t is = std::min(g.find(" global "), g.find(" constant "));
            if (g.find("addrspace(3)") > is || is == std::string_view::npos) continue;
            std::string_view type = trim(g.substr(is + 1));
            type.remove_prefix(std::min(type.find(' '), type.size()));
            shared.bytes[std::string(name_at(g, 0))] = extent(&type, types).bytes;
        }
        if (!globals.empty()) {
            out.label(".module");
            for (const std::string_view g : globals) out.insn(plain(g));
        }
        std::string in, joined;
        std::vector<GpuText::Place> at;
        size_t row = 0;
        each_line(shown.text, [&](std::string_view line) {
            const auto places = shown.places.of(row++);
            if (line.starts_with("define ")) {
                const size_t sign = line.find('@');
                in = name_at(line, sign == std::string_view::npos ? line.size() : sign);
                const auto it = known.find(in);
                std::string note;
                KernelResources r;
                r.name = in, r.shown = &kCounts;
                if (it != known.end()) {
                    const Stage& s = it->second;
                    note = s.kind + (s.given.empty() ? "" : ": " + s.given);
                    r.counts = {{"buffers", s.buffers}, {"textures", s.textures}, {"samplers", s.samplers}};
                }
                l.res.push_back(std::move(r));
                out.function(in, note);
                return;
            }
            if (in.empty()) return;
            if (line.starts_with('}')) {
                in.clear();
                return;
            }
            const std::string_view t = trim(line);
            if (t.empty() || t.starts_with(';')) return;
            if (line[0] != ' ') {
                const std::string_view name = line[0] == '"' ? line.substr(1, line.find('"', 1) - 1) : line.substr(0, line.find(':'));
                out.label("%" + std::string(name));
                return;
            }
            for (size_t s = t.find('@'); s != std::string_view::npos; s = t.find('@', s + 1)) shared.names[in].emplace_back(name_at(t, s));
            if (joined.empty()) {
                at.clear();
                for (const LinePlaces::Place& p : places) at.push_back({shown.places.files[p.file], p.line});
            }
            // (A switch's list of cases goes on over lines.)
            joined += (joined.empty() ? "" : " ") + std::string(t);
            if (std::ranges::count(joined, '[') > std::ranges::count(joined, ']')) return;
            out.place(at);
            out.insn(plain(joined));
            joined.clear();
        });
        for (KernelResources& r : l.res)
            if (shared.names.contains(r.name)) r.counts["shared"] = shared.of(r.name);
    }
    l.code = out.done();
    return l;
}

// ---------------------------------------------------------------- instructions

// AIR's own functions first (its instructions are named by them), then LLVM's instructions.
constexpr InsnFamily kFamilies[] = {
    {"air.sample_", "Reads a texture, filtered by a sampler."},
    {"air.read_texture", "Reads a texture's own value, unfiltered."},
    {"air.write_texture", "Writes a texture's value."},
    {"air.gather_", "Reads four neighbouring values of a texture."},
    {"air.get_", "Asks a texture's size, or which lane or threadgroup this is."},
    {"air.fast_", "A maths function, the quick version: less exact, no NaNs."},
    {"air.wg.barrier", "Waits for all of the threadgroup's threads."},
    {"air.simdgroup.barrier", "Waits for all of the SIMD-group's threads."},
    {"air.atomic", "Changes a value in memory in one step."},
    {"air.simd_", "Works on the values of all of the SIMD-group's lanes."},
    {"air.quad_", "Works on the values of a quad's four lanes."},
    {"air.convert", "Converts between types."},
    {"air.discard_fragment", "Ends the fragment without a result."},
    {"air.dot", "Dot product of two vectors."},
    {"air.fma", "Multiplies and adds, rounded once."},
    {"air.min", "The smaller of two."},
    {"air.max", "The greater of two."},
    {"air.clamp", "A value kept between two others."},
    {"air.dfdx", "How much a value changes to the next pixel across."},
    {"air.dfdy", "How much a value changes to the next pixel down."},
    {"air.", "One of Metal's own functions."},
    {"load", "Loads from memory: addrspace(1) is the device's, 2 constants and arguments, 3 what a threadgroup shares."},
    {"store", "Stores to memory: addrspace(1) is the device's, 3 what a threadgroup shares."},
    {"getelementptr", "Works out an address: a field's, or an array's at an index. Loads nothing."},
    {"alloca", "Takes some of the thread's own memory."},
    {"call", "Calls a function."},
    {"br", "Jumps, or on a condition to one of two places."},
    {"switch", "Jumps to one of several places by a value."},
    {"ret", "Returns; from a kernel, ends the thread."},
    {"unreachable", "Never comes here."},
    {"phi", "Takes the value for the way it came by."},
    {"select", "Picks one of two values by a condition."},
    {"icmp", "Compares integers."},
    {"fcmp", "Compares floats."},
    {"fadd", "Adds floats."},
    {"fsub", "Subtracts floats."},
    {"fmul", "Multiplies floats."},
    {"fdiv", "Divides floats."},
    {"frem", "The remainder of a float division."},
    {"fneg", "Changes a float's sign."},
    {"add", "Adds integers."},
    {"sub", "Subtracts integers."},
    {"mul", "Multiplies integers."},
    {"udiv", "Divides unsigned integers."},
    {"sdiv", "Divides signed integers."},
    {"urem", "The remainder of an unsigned division."},
    {"srem", "The remainder of a signed division."},
    {"shl", "Shifts left."},
    {"lshr", "Shifts right, zeros coming in."},
    {"ashr", "Shifts right, the sign kept."},
    {"and", "Bitwise and."},
    {"or", "Bitwise or."},
    {"xor", "Bitwise exclusive or."},
    {"extractelement", "Takes one value out of a vector."},
    {"insertelement", "Puts one value into a vector."},
    {"shufflevector", "Makes a vector of the values of two, in the order given."},
    {"extractvalue", "Takes one field out of a struct."},
    {"insertvalue", "Puts one field into a struct."},
    {"zext", "Makes an integer wider with zeros."},
    {"sext", "Makes an integer wider with its sign."},
    {"trunc", "Makes an integer narrower."},
    {"fptrunc", "Makes a float narrower."},
    {"fpext", "Makes a float wider."},
    {"fptosi", "Converts a float to a signed integer."},
    {"fptoui", "Converts a float to an unsigned integer."},
    {"sitofp", "Converts a signed integer to a float."},
    {"uitofp", "Converts an unsigned integer to a float."},
    {"bitcast", "The same bits as another type."},
    {"addrspacecast", "An address as one of another memory."},
    {"inttoptr", "An integer as an address."},
    {"ptrtoint", "An address as an integer."},
    {"freeze", "Makes an undefined value some fixed one."},
};

// A call by what it calls ("air.fast_floor.v2f32"); any other instruction by its name.
std::string_view metal_insn(std::string_view line) {
    std::string_view n = insn_name(line);
    if (n == "tail" || n == "musttail" || n == "notail" || n == "call") {
        const size_t at = line.find("@air.");
        return at == std::string_view::npos ? line.substr(line.find("call"), 4) : name_at(line, at);
    }
    return n;
}

InsnKind metal_kind(std::string_view insn) {
    const std::string_view n = metal_insn(insn);
    if (n.empty()) return InsnKind::kOther;
    auto of = [&](std::initializer_list<std::string_view> all) { return std::ranges::any_of(all, [&](std::string_view p) { return n.starts_with(p); }); };
    const bool shared = insn.find("addrspace(3)") != std::string_view::npos, constant = insn.find("addrspace(2)") != std::string_view::npos;
    if (n == "load") return constant ? InsnKind::kSmem : shared ? InsnKind::kLds : InsnKind::kVmem;
    if (n == "store" || of({"air.atomic"})) return shared || of({"air.atomic.local"}) ? InsnKind::kLds : InsnKind::kVmem;
    if (of({"air.sample_", "air.read_texture", "air.write_texture", "air.gather_"})) return InsnKind::kVmem;
    if (of({"air.wg.barrier", "air.simdgroup.barrier"})) return InsnKind::kWait;
    if (n == "br" || n == "switch" || n == "ret" || n == "call" || n == "unreachable" || of({"air.discard"})) return InsnKind::kBranch;
    return InsnKind::kValu;
}

}  // namespace

BLIT_GPU(metal, 300, {
    .name = "Metal",
    .forms = {"AIR"},
    .files = {".metal", ".metallib"},
    .command = metal_command,
    .path = ":/opt/homebrew/opt/llvm/bin:/usr/local/opt/llvm/bin",
    .path_said = "it comes with Xcode, on a Mac",
    .maker = "xcrun",
    .make = metal_make,
    .read = metal_read,
    .program_is = R"sh([ "$(LC_ALL=C head -c 4 "$p" 2> /dev/null)" = MTLB ])sh",
    .program = [](size_t) { return "dis=\n" + std::string(kLibrary); },
    .program_read = metal_read,
    .insn = metal_insn,
    .doc = [](std::string_view m) { return std::string(insn_family(m, kFamilies, std::size(kFamilies))); },
    .kind = metal_kind,
    .kinds = "each lane's work, constants, device memory, threadgroup memory, jumps and waits each its own colour",
    .registers = {{"%"}, false, {}},
})

}  // namespace blit
