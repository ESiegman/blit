#include "binbreak.hpp"

#include <algorithm>
#include <unordered_map>

#include "debuginfo.hpp"

namespace blit {

bool bin_breaks(const BinFile& f) { return f.bytes && !f.extents.empty(); }

namespace {

// The sources by their numbers.
struct Sources {
    BinSpans& out;
    std::unordered_map<std::string, u32> at{{"", 0}};
    u32 of(const std::string& name) {
        const auto [it, fresh] = at.try_emplace(name, static_cast<u32>(out.sources.size()));
        if (fresh) out.sources.push_back(name);
        return it->second;
    }
};

// What a section's bytes are: runs of them, in order, [from, to) in it.
struct Run {
    u64 from = 0, to = 0;
    u32 symbol = ~0u, source = 0;
};

}  // namespace

BinSpans bin_spans(const BinFile& f, const DebugInfo* info, const std::vector<std::string>& objects) {
    BinSpans out;
    Sources sources{out};
    const u64 whole = f.bytes ? f.bytes->size() : 0;
    const bool same = info && &info->file() == &f;

    // An object is one source file's; more, of a program linked in parts.
    u32 only = 0;
    if (same && f.kind == "object") {
        std::string name;
        bool one = true;
        for (u32 i = 0; i < info->units().size(); ++i)
            if (const DebugUnit& u = info->units()[i]; !u.types && u.owner == i) one = one && (name.empty() || name == u.name), name = u.name;
        if (one) only = sources.of(name);
    } else if (f.kind == "object" && f.parts.empty()) {
        // (Without: the one its own symbols name.)
        u32 place = 0;
        bool one = true;
        for (const BinSymbol& s : f.symbols)
            if (s.source) one = one && (!place || place == s.source), place = s.source;
        if (one) only = sources.of(f.places[place]);
    }
    std::vector<u32> unit_source;
    const auto of_unit = [&](u32 unit) -> u32 {
        if (!info || unit >= info->units().size()) return only;
        if (unit_source.empty()) unit_source.assign(info->units().size(), ~0u);
        if (unit_source[unit] == ~0u) unit_source[unit] = sources.of(info->units()[info->units()[unit].owner].name);
        return unit_source[unit];
    };
    const auto of_symbol = [&](u32 i) -> u32 {
        const BinSymbol& s = f.symbols[i];
        if (only) return only;
        if (info && s.section < f.sections.size() && f.sections[s.section].loaded)
            if (const u32 u = info->unit_at(same ? info->address_in(s.section, s.addr) : s.addr); u != ~0u) return of_unit(u);
        if (i < objects.size() && !objects[i].empty()) return sources.of(objects[i]);
        return sources.of(f.places[s.source ? s.source : s.from]);
    };

    std::vector<std::vector<u32>> in(f.sections.size());
    for (u32 i = 0; i < f.symbols.size(); ++i)
        if (const BinSymbol& s = f.symbols[i]; !s.needed && s.size && s.section < in.size() && f.sections[s.section].loaded) in[s.section].push_back(i);

    const auto runs_of = [&](u32 number) {
        const BinSection& s = f.sections[number];
        std::vector<Run> runs;
        u64 at = 0;
        const auto put = [&](u64 from, u64 to, u32 symbol, u32 source) {
            from = std::max(from, at), to = std::min(to, s.size);
            if (to <= from) return;
            runs.push_back({from, to, symbol, source});
            at = to;
        };
        const u32 member = s.part < f.parts.size() ? sources.of(f.parts[s.part].name) : only;
        // Between symbols: whose code or variables, where that is known.
        const auto between = [&](u64 to) {
            while (at < to) {
                u64 end = to;
                u32 source = member;
                if (info && !member && s.loaded) {
                    const u64 here = same ? info->address_in(number, s.addr + at) : s.addr + at;
                    u64 until = 0;
                    if (const u32 u = info->unit_at(here, &until); u != ~0u) source = of_unit(u);
                    end = std::min(to, until - here > to - at ? to : at + (until - here));
                }
                put(at, std::max(end, at + 1), ~0u, source);
            }
        };
        // The debug information: by the file that added it.
        if (same && !member)
            for (const DebugSection& d : info->sections()) {
                if (d.section != number || !d.size) continue;
                // (Packed, each part's share of what it takes: they add up to it.)
                const auto scaled = [&](u64 x) { return d.size == s.size ? x : static_cast<u64>(static_cast<double>(x) / static_cast<double>(d.size) * static_cast<double>(s.size)); };
                for (const DebugSpan& x : d.spans) {
                    const u32 source = x.unit == DebugSpan::kNobody ? 0 : x.unit == DebugSpan::kShared ? sources.of("(debug information several files use)") : of_unit(x.unit);
                    put(scaled(x.at), x.at + x.size == d.size ? s.size : scaled(x.at + x.size), ~0u, source);
                }
                return runs;
            }
        // How to unwind from each function: with the function.
        if (s.loaded && s.name.ends_with("eh_frame") && f.kind != "object" && !s.bytes.empty()) {
            for (const FrameSpan& x : frame_spans(s.bytes, s.addr, true, f.code.little, f.code.wide ? 8 : 4)) {
                const BinSymbol* const y = x.addr == ~0ull ? nullptr : f.symbol_at(x.addr);
                const u32 symbol = y ? static_cast<u32>(y - f.symbols.data()) : ~0u;
                between(x.at);
                put(x.at, x.at + x.size, symbol, y ? of_symbol(symbol) : member);
            }
            between(s.size);
            return runs;
        }
        for (const u32 i : in[number]) {
            const BinSymbol& y = f.symbols[i];
            const u64 from = y.addr - s.addr;
            if (y.addr < s.addr || from >= s.size || from < at) continue;  // (another name of what the last one is, or in it)
            between(from);
            put(from, from + std::min(y.size, s.size - from), i, member ? member : of_symbol(i));
        }
        between(s.size);
        return runs;
    };

    // The file in order: its sections and the rest, what overlaps told once.
    struct Piece {
        u64 at, size;
        u32 section, extent;
    };
    std::vector<Piece> pieces;
    for (u32 i = 0; i < f.sections.size(); ++i) {
        const BinSection& s = f.sections[i];
        const bool stored = s.size && s.offset && s.use != BinSection::kZeroed && s.offset < whole && s.size <= whole - s.offset;
        // (A Mach-O whose bytes are another file's, a section past the end: in memory alone.)
        if (stored && !(s.bytes.empty() && s.loaded)) pieces.push_back({s.offset, s.size, i, ~0u});
        else if (s.loaded)
            for (const Run& r : runs_of(i)) out.spans.push_back({0, r.to - r.from, i, ~0u, r.symbol, r.source});
    }
    for (u32 i = 0; i < f.extents.size(); ++i)
        if (const BinExtent& x = f.extents[i]; x.size && x.offset < whole) pieces.push_back({x.offset, std::min(x.size, whole - x.offset), ~0u, i});
    std::ranges::stable_sort(pieces, {}, &Piece::at);
    u64 at = 0;
    for (const Piece& p : pieces) {
        if (p.at > at) out.spans.push_back({p.at - at, 0, ~0u, ~0u, ~0u, 0}), at = p.at;
        const u64 before = std::min(at - p.at, p.size);  // (told already, with what it overlaps)
        if (p.section == ~0u) {
            if (p.size == before) continue;
            const u32 part = f.extents[p.extent].part;
            out.spans.push_back({p.size - before, 0, ~0u, p.extent, ~0u, part < f.parts.size() ? sources.of(f.parts[part].name) : only});
        } else {
            const bool loaded = f.sections[p.section].loaded;
            for (const Run& r : runs_of(p.section)) out.spans.push_back({r.to - std::clamp(before, r.from, r.to), loaded ? r.to - r.from : 0, p.section, ~0u, r.symbol, r.source});
        }
        at = std::max(at, p.at + p.size);
    }
    if (at < whole) out.spans.push_back({whole - at, 0, ~0u, ~0u, ~0u, 0});
    return out;
}

// ---------------------------------------------------------------- templates

namespace {

bool word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$' || static_cast<signed char>(c) < 0; }

// The sign an operator is, after "operator" (0: it is a word's, a conversion).
size_t operator_sign(std::string_view s) {
    for (const std::string_view o : {"<=>", "<<=", ">>=", "->*", "<<", ">>", "<=", ">=", "->", "()", "[]", "<", ">"})
        if (s.starts_with(o)) return o.size();
    return 0;
}

// A name with what is in each pair of <> after a word left out; `first`: up
// to the first such. `cut`: where its parameters start and where, before
// those, its own name does (after a type it returns).
struct Bare {
    std::string text, first;
    bool any = false;
};
Bare bare(std::string_view s) {
    // Its parts: the return type, the name, the parameters.
    size_t from = 0, to = s.size();
    std::vector<char> open;
    size_t group = std::string_view::npos, last_open = 0, last_close = 0;
    bool named_operator = false;
    size_t space = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s.substr(i).starts_with("operator") && (!i || !word(s[i - 1])) && (i + 8 >= s.size() || !word(s[i + 8]))) {
            if (open.empty()) named_operator = true;
            i += 8;
            i += operator_sign(s.substr(i));
            --i;
            continue;
        }
        const char c = s[i];
        if (c == '(' || c == '<' || c == '[' || c == '{') {
            if (c == '(' && open.empty()) group = i;
            open.push_back(c);
        } else if (c == ')' || c == ']' || c == '}' || (c == '>' && (!i || s[i - 1] != '-'))) {
            const char want = c == ')' ? '(' : c == ']' ? '[' : c == '}' ? '{' : '<';
            if (!open.empty() && open.back() == want) open.pop_back();
            if (c == ')' && open.empty() && group != std::string_view::npos) last_open = group, last_close = i + 1;
        } else if (c == ' ' && open.empty() && !named_operator && !last_close) {
            space = i + 1;
        }
    }
    // (Parameters are the last thing in parentheses, with only words of a
    // method's or the compiler's after them.)
    if (last_close) {
        const std::string_view after = s.substr(last_close);
        if (after.empty() || after[0] == ' ' || after[0] == '[') to = last_open;
    }
    if (space < to) from = space;
    Bare out;
    size_t depth = 0, within = 0;
    for (size_t i = from; i < to; ++i) {
        if (!depth && s.substr(i, to - i).starts_with("operator") && (i == from || !word(s[i - 1])) && (i + 8 >= to || !word(s[i + 8]))) {
            const size_t n = 8 + operator_sign(s.substr(i + 8, to - i - 8));
            out.text += s.substr(i, n), i += n - 1;
            if (i + 2 < to && s[i + 1] == ' ' && s[i + 2] == '<') ++i;
            // (Its own arguments follow a sign: they are ones too.)
            if (i + 1 < to && s[i + 1] == '<') {
                size_t k = i + 1;
                int deep = 0;
                do deep += s[k] == '<' ? 1 : s[k] == '>' && s[k - 1] != '-' ? -1 : 0, ++k;
                while (k < to && deep > 0);
                out.text += "<\xE2\x80\xA6>", i = k - 1;
                if (!out.any) out.any = true, out.first = out.text;
            }
            continue;
        }
        const char c = s[i];
        if (depth) {
            // (In parentheses one may be a sign: "A<(1 > 0)>".)
            if (c == '(') ++within;
            else if (c == ')' && within) --within;
            else if (within) continue;
            else if (c == '<') ++depth;
            else if (c == '>' && s[i - 1] != '-') --depth;
            if (!depth) {
                out.text += "<\xE2\x80\xA6>";
                if (!out.any) out.any = true, out.first = out.text;
            }
            continue;
        }
        // (Rust's are "f::<T>"; GCC's "<lambda(int)>" is a name.)
        const bool after = !out.text.empty() && (word(out.text.back()) || (out.text.ends_with("::") && !s.substr(i).starts_with("<lambda") && !s.substr(i).starts_with("<unnamed")));
        if (c == '<' && after) ++depth;
        else out.text += c;
    }
    return out;
}

// A hash a compiler puts at the end of each copy's name (Rust's).
std::string_view without_hash(std::string_view s) {
    if (s.size() < 20 || s.substr(s.size() - 19, 3) != "::h" || s.substr(s.size() - 16).find_first_not_of("0123456789abcdef") != std::string_view::npos) return {};
    return s.substr(0, s.size() - 19);
}

}  // namespace

bool bin_template(std::string_view s, std::string* of, std::string* name) {
    // ("vtable for std::vector<int>": the vector's.)
    if (const size_t at = s.rfind(" for ", s.find('<')); at != std::string_view::npos && s.substr(0, at).find_first_of("(<") == std::string_view::npos) {
        std::string own;
        if (!bin_template(s.substr(at + 5), of, &own)) return false;
        *name = std::string(s.substr(0, at + 5)) + own;
        return true;
    }
    if (s.find('<') == std::string_view::npos) return false;
    Bare b = bare(s);
    if (!b.any) return false;
    // (Rust's "<Vec<T> as Drop>::drop": Vec's; "<Bare as From<T>>::from": its own.)
    if (b.first.starts_with('<')) b.first = b.first.contains(" as ") ? b.text : b.first.substr(b.first.find_first_not_of("<&[(*"));
    *of = std::move(b.first), *name = std::move(b.text);
    return true;
}

// ---------------------------------------------------------------- added up

namespace {

struct Adder {
    BinTotals t;
    std::vector<std::unordered_map<std::string, u32>> kids;  // (by node)
    std::vector<u32> path;

    Adder() {
        t.file = std::make_shared<SizeTree>(), t.memory = std::make_shared<SizeTree>();
        t.file->nodes.emplace_back(), t.memory->nodes.emplace_back();
        t.symbol.push_back(~0u), kids.emplace_back();
    }
    void start() { path.assign(1, 0); }
    void into(const std::string& name, SizeNode::Kind kind, u32 symbol = ~0u, u64 addr = 0) {
        const u32 parent = path.back();
        const auto [it, fresh] = kids[parent].try_emplace(name, static_cast<u32>(t.file->nodes.size()));
        const u32 at = it->second;
        if (fresh) {
            SizeNode n;
            n.name = name, n.kind = kind, n.addr = addr;
            t.memory->add(parent, n), t.file->add(parent, std::move(n));
            t.symbol.push_back(symbol), kids.emplace_back();
        }
        path.push_back(at);
    }
    void count(const BinSpan& s) {
        for (const u32 n : path) t.file->nodes[n].size += s.file, t.memory->nodes[n].size += s.memory;
    }
};

}  // namespace

BinTotals bin_totals(const BinFile& f, const BinSpans& s, BinBy by) {
    Adder a;
    a.t.file->from = a.t.memory->from = f.format;
    // A symbol in more than one section (its code, and how to unwind from it)
    // is opened to them; one in one is not.
    std::unordered_map<std::string_view, u32> one;
    // A name with a hash is a template's when others have it with another.
    std::unordered_map<std::string_view, std::pair<u32, bool>> copies;
    for (const BinSpan& x : s.spans) {
        if (x.symbol == ~0u) continue;
        const std::string_view name = f.name_of(x.symbol);
        if (by == BinBy::kSymbol)
            if (const auto [it, fresh] = one.try_emplace(name, x.section); !fresh && it->second != x.section) it->second = ~0u;
        if (by == BinBy::kTemplate)
            if (const std::string_view h = without_hash(name); !h.empty())
                if (const auto [it, fresh] = copies.try_emplace(h, x.symbol, false); !fresh && f.name_of(it->second.first) != name) it->second.second = true;
    }
    const auto section = [&](const BinSpan& x) {
        if (x.section != ~0u) a.into(f.sections[x.section].name, SizeNode::kSection);
        else a.into(x.extent != ~0u ? "(" + f.extents[x.extent].name + ")" : "(between sections)", SizeNode::kFill);
    };
    const auto source = [&](const BinSpan& x) {
        if (x.source) a.into(s.sources[x.source], SizeNode::kObject);
    };
    const auto symbol = [&](const BinSpan& x) {
        if (x.symbol != ~0u) a.into(std::string(f.name_of(x.symbol)), SizeNode::kSymbol, x.symbol, f.symbols[x.symbol].addr);
    };
    for (const BinSpan& x : s.spans) {
        a.start();
        switch (by) {
            case BinBy::kRegion:
            case BinBy::kSection: section(x), source(x), symbol(x); break;
            case BinBy::kSource:
                if (x.source) source(x);
                else a.into("(no source file known)", SizeNode::kFill);
                section(x), symbol(x);
                break;
            case BinBy::kSymbol:
                if (x.symbol == ~0u) a.into("(no symbol)", SizeNode::kFill), section(x), source(x);
                else if (symbol(x); one[f.name_of(x.symbol)] == ~0u) section(x);
                break;
            case BinBy::kTemplate: {
                std::string of, name;
                const std::string_view shown = x.symbol == ~0u ? std::string_view() : f.name_of(x.symbol);
                const std::string_view hashed = without_hash(shown);
                const bool copied = !hashed.empty() && copies[hashed].second;
                if (copied || bin_template(shown, &of, &name)) {
                    a.into(copied ? std::string(hashed) : of, SizeNode::kObject);
                    if (!copied && name != of) a.into(name, SizeNode::kInput);
                    symbol(x);
                } else {
                    a.into("(from no template)", SizeNode::kFill), section(x);
                }
                break;
            }
        }
        a.count(x);
    }
    return std::move(a.t);
}

}  // namespace blit
