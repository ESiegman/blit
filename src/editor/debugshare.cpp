#include "debugshare.hpp"

#include <algorithm>

namespace blit {

using namespace dwarf;

namespace {

constexpr u32 kShared = DebugSpan::kShared, kNobody = DebugSpan::kNobody;
using At = DebugUses::At;

u32 both(u32 a, u32 b) { return a == b || b == kNobody ? a : a == kNobody ? b : kShared; }

void in_order(std::vector<At>& v) {
    std::ranges::sort(v, [](const At& a, const At& b) { return a.at != b.at ? a.at < b.at : a.unit < b.unit; });
    const auto twice = std::ranges::unique(v, [](const At& a, const At& b) { return a.at == b.at && a.unit == b.unit; });
    v.erase(twice.begin(), twice.end());
}

// The spans as they are found, each after the last; what is between them is nobody's.
struct Cut {
    std::vector<DebugSpan> out;
    u64 at = 0, end = 0;
    void put(u64 from, u64 to, u32 unit) {
        to = std::min(to, end);
        if (from > at) add(from, kNobody);
        if (to > at) add(to, unit);
    }
    void add(u64 to, u32 unit) {
        to = std::min(to, end);
        if (to <= at) return;
        if (!out.empty() && out.back().unit == unit) out.back().size += to - at;
        else out.push_back({at, to - at, unit});
        at = to;
    }
    std::vector<DebugSpan> done() {
        add(end, kNobody);
        return std::move(out);
    }
};

// Strings: each up to its NUL. One that ends as another does may be kept as
// that one's tail: the bytes both use are both's.
void strings(Cut& cut, std::string_view b, std::vector<At>& uses) {
    in_order(uses);
    u64 until = 0;       // (past the NUL of the string being cut)
    u32 whose = kNobody;
    for (size_t i = 0; i < uses.size(); ++i) {
        const At& u = uses[i];
        if (u.at >= b.size()) break;
        if (u.at >= until) {
            whose = u.unit;
            const size_t nul = b.find('\0', static_cast<size_t>(u.at));
            until = nul == std::string_view::npos ? b.size() : nul + 1;
        } else {
            whose = both(whose, u.unit);
        }
        const u64 next = i + 1 < uses.size() ? uses[i + 1].at : ~0ull;
        if (next != u.at) cut.put(u.at, std::min(until, next), whose);
    }
}

// Things that say only where they start: each up to the next.
void runs(Cut& cut, std::vector<At>& uses) {
    in_order(uses);
    for (size_t i = 0; i < uses.size();) {
        u32 whose = uses[i].unit;
        size_t k = i + 1;
        while (k < uses.size() && uses[k].at == uses[i].at) whose = both(whose, uses[k++].unit);
        cut.put(uses[i].at, k < uses.size() ? uses[k].at : cut.end, whose);
        i = k;
    }
}

// A section of parts that start with their length: `whose` says each one's,
// from its bytes and where they start.
template <class Whose>
void parts(Cut& cut, std::string_view b, bool little, Whose&& whose) {
    Cursor c{b, 0, little};
    while (c.ok && c.left() >= 4) {
        const u64 from = c.at;
        bool wide = false;
        u64 len = c.u(4);
        if (len == 0xffffffffu) wide = true, len = c.u(8);
        if (!c.ok || len > c.left()) return;
        Cursor in{b.substr(0, static_cast<size_t>(c.at + len)), c.at, little};
        c.skip(len);
        cut.put(from, c.at, len ? whose(from, c.at, in, wide) : kNobody);
    }
}

// Those that what is used of them says whose they are.
void parts_used(Cut& cut, std::string_view b, bool little, std::vector<At>& uses) {
    in_order(uses);
    parts(cut, b, little, [&](u64 from, u64 to, Cursor&, bool) {
        u32 whose = kNobody;
        for (auto it = std::ranges::lower_bound(uses, from, {}, &At::at); it != uses.end() && it->at <= to; ++it)
            if (it->at < to || to == b.size()) whose = both(whose, it->unit);
        return whose;
    });
}

// A macro table from `at` read to its end; the strings it takes and the
// tables it takes in told.
template <class String, class Table>
u64 macros(const Reader& r, std::string_view b, u64 at, String&& string, Table&& table) {
    Cursor c{b, at, r.little};
    const u64 version = c.u(2), flags = c.u(1);
    const bool wide = flags & 1;
    if (version < 4 || version > 5) return at;
    if (flags & 2) r.offset(c, wide);
    if (flags & 4) return b.size();  // (operations of a compiler's own: not read)
    while (c.ok) {
        switch (c.u(1)) {
        case 0: return c.at;
        case 1: case 2: c.uleb(), c.cstr(); break;
        case 3: c.uleb(), c.uleb(); break;
        case 4: break;
        case 5: case 6: c.uleb(), string(Val::kStr, r.offset(c, wide)); break;
        case 7: table(r.offset(c, wide)); break;
        case 8: case 9: c.uleb(), r.offset(c, wide); break;
        case 0xa: r.offset(c, wide); break;
        case 0xb: case 0xc: c.uleb(), string(Val::kStrx, c.uleb()); break;
        default: return c.at;
        }
    }
    return b.size();
}

}  // namespace

void debug_macros(DebugShare& s, std::string_view b) {
    // (A table of a header's macros is taken in by each file that has it.)
    std::vector<At>& all = s.uses.macro;
    std::vector<std::pair<u64, u32>> seen;
    for (size_t i = 0; i < all.size() && i < (size_t{1} << 22); ++i) {
        const At u = all[i];
        macros(
            s.r, b, u.at,
            [&](Val::Kind k, u64 v) {
                const u64 at = k == Val::kStr ? v : u.unit < s.heads.size() ? s.r.strx_at(s.heads[u.unit], v) : kNone;
                if (at != kNone) s.uses.str.push_back({at, u.unit});
            },
            [&](u64 at) {
                const auto key = std::pair{at, u.unit};
                if (const auto it = std::ranges::lower_bound(seen, key); it == seen.end() || *it != key) seen.insert(it, key), all.push_back({at, u.unit});
            });
    }
}

std::vector<DebugSpan> debug_spans(const DebugShare& s, std::string_view name, std::string_view b, u64 addr) {
    Cut cut;
    cut.end = b.size();
    const bool little = s.r.little;
    const auto unit_at = [&](u64 off, bool types) {
        // (In order: .debug_info's, then .debug_types'.)
        const auto it = std::ranges::partition_point(s.heads, [&](const Head& h) { return h.in_types != types ? types : h.offset < off; });
        return it == s.heads.end() || it->in_types != types || it->offset != off ? kNobody : s.units[static_cast<size_t>(it - s.heads.begin())].owner;
    };
    if (name == "debug_info" || name == "debug_types") {
        for (size_t i = 0; i < s.heads.size(); ++i)
            if (s.heads[i].in_types == (name == "debug_types")) cut.put(s.heads[i].offset, s.heads[i].end, s.units[i].owner);
    } else if (name == "debug_abbrev") {
        in_order(s.uses.abbrev);
        for (size_t i = 0; i < s.uses.abbrev.size();) {
            const u64 at = s.uses.abbrev[i].at;
            u32 whose = kNobody;
            for (; i < s.uses.abbrev.size() && s.uses.abbrev[i].at == at; ++i) whose = both(whose, s.uses.abbrev[i].unit);
            cut.put(at, s.r.abbrev(at).end, whose);
        }
    } else if (name == "debug_str") {
        strings(cut, b, s.uses.str);
    } else if (name == "debug_line_str") {
        strings(cut, b, s.uses.line_str);
    } else if (name == "debug_line") {
        parts_used(cut, b, little, s.uses.line);
    } else if (name == "debug_str_offsets") {
        parts_used(cut, b, little, s.uses.str_offsets);
    } else if (name == "debug_addr") {
        // (Before DWARF 5, GNU's: with no header.)
        if (std::ranges::any_of(s.heads, [](const Head& h) { return h.version >= 5; })) parts_used(cut, b, little, s.uses.addr);
        else runs(cut, s.uses.addr);
    } else if (name == "debug_rnglists") {
        parts_used(cut, b, little, s.uses.rnglists);
    } else if (name == "debug_loclists") {
        parts_used(cut, b, little, s.uses.loclists);
    } else if (name == "debug_ranges") {
        runs(cut, s.uses.ranges);
    } else if (name == "debug_loc") {
        runs(cut, s.uses.loc);
    } else if (name == "debug_macinfo") {
        runs(cut, s.uses.macinfo);
    } else if (name == "debug_macro") {
        in_order(s.uses.macro);
        for (size_t i = 0; i < s.uses.macro.size();) {
            const u64 at = s.uses.macro[i].at;
            u32 whose = kNobody;
            for (; i < s.uses.macro.size() && s.uses.macro[i].at == at; ++i) whose = both(whose, s.uses.macro[i].unit);
            cut.put(at, macros(s.r, b, at, [](Val::Kind, u64) {}, [](u64) {}), whose);
        }
    } else if (name == "debug_aranges" || name.starts_with("debug_pub") || name.starts_with("debug_gnu_pub")) {
        parts(cut, b, little, [&](u64, u64, Cursor& in, bool wide) {
            in.u(2);
            return unit_at(s.r.offset(in, wide), false);
        });
    } else if (name == "debug_names") {
        parts(cut, b, little, [&](u64, u64, Cursor& in, bool wide) {
            in.u(4);  // (its version, and room)
            const u64 units = in.u(4), local = in.u(4), foreign = in.u(4);
            in.skip(16);
            in.skip((in.u(4) + 3) / 4 * 4);
            return units == 1 && !local && !foreign ? unit_at(s.r.offset(in, wide), false) : units > 1 ? kShared : kNobody;
        });
    } else if (name == "debug_frame") {
        for (const FrameSpan& f : frame_spans(b, addr, false, little, s.address_size)) cut.put(f.at, f.at + f.size, f.addr == ~0ull ? kShared : s.at_code(f.addr));
    }
    return cut.done();
}

std::vector<FrameSpan> frame_spans(std::string_view b, u64 addr, bool eh, bool little, u32 word) {
    std::vector<FrameSpan> out;
    struct Common {
        u64 at;
        u8 encoding;
        u32 word;
    };
    std::vector<Common> commons;  // (by where they are)
    // A pointer as .eh_frame writes it: how wide, and what it is from.
    const auto pointer = [&](Cursor& c, u8 encoding, u32 wide, bool* ok) -> u64 {
        const u64 here = addr + c.at;
        u64 v = 0;
        switch (encoding & 15) {
        case 0: v = c.u(wide); break;
        case 1: v = c.uleb(); break;
        case 2: v = c.u(2); break;
        case 3: v = c.u(4); break;
        case 4: case 12: v = c.u(8); break;
        case 9: v = static_cast<u64>(c.sleb()); break;
        case 10: v = static_cast<u64>(static_cast<i64>(static_cast<std::int16_t>(c.u(2)))); break;
        case 11: v = static_cast<u64>(static_cast<i64>(static_cast<i32>(c.u(4)))); break;
        default: *ok = false;
        }
        if ((encoding & 0x70) == 0x10) v += here;
        else if (encoding & 0x70) *ok = false;  // (from the start of some section: not known here)
        return wide == 4 ? v & 0xffffffff : v;
    };
    Cursor c{b, 0, little};
    while (c.ok && c.left() >= 4) {
        FrameSpan f;
        f.at = c.at;
        bool wide = false;
        u64 len = c.u(4);
        if (len == 0xffffffffu) wide = true, len = c.u(8);
        if (!c.ok || len > c.left()) break;
        Cursor in{b.substr(0, static_cast<size_t>(c.at + len)), c.at, little};
        c.skip(len);
        f.size = c.at - f.at;
        if (len) {
            const u64 here = in.at, id = in.u(wide ? 8 : 4);
            if (id == (eh ? 0 : wide ? ~0ull : 0xffffffffu)) {
                Common m{f.at, 0, word};
                const u64 version = in.u(1);
                const std::string_view more = in.cstr();
                if (version >= 4) m.word = static_cast<u32>(in.u(1)), in.u(1);
                in.uleb(), in.sleb();
                version == 1 ? void(in.u(1)) : void(in.uleb());
                if (more.starts_with('z')) {
                    in.uleb();
                    bool ok = true;
                    for (const char k : more.substr(1)) {
                        if (k == 'R') m.encoding = static_cast<u8>(in.u(1));
                        else if (k == 'L') in.u(1);
                        else if (k == 'P') {
                            const u8 e = static_cast<u8>(in.u(1));
                            pointer(in, e & 15, m.word, &ok);
                        }
                    }
                }
                commons.push_back(m);
            } else {
                const auto m = std::ranges::lower_bound(commons, eh ? here - id : id, {}, &Common::at);
                if (m != commons.end() && m->at == (eh ? here - id : id)) {
                    bool ok = true;
                    const u64 at = pointer(in, eh ? m->encoding : 0, m->word, &ok);
                    if (ok && in.ok) f.addr = at;
                }
            }
        }
        out.push_back(f);
    }
    return out;
}

}  // namespace blit
