#include "dwarf.hpp"

namespace blit::dwarf {

namespace {
constexpr u32 kMaxRanges = 1u << 16;  // a list's entries, at most
}

void AbbrevTable::read(std::string_view d, u64 off, bool little) {
    Cursor c{d, off, little};
    size_t n = 0;
    while (c.ok && c.at < d.size()) {
        const u64 code = c.uleb();
        if (code == 0 || !c.ok) break;
        Entry e;
        e.tag = c.uleb();
        e.children = c.u(1) != 0;
        e.set = true;
        e.first = static_cast<u32>(specs.size());
        for (;;) {
            Spec s;
            const u64 name = c.uleb(), form = c.uleb();
            if (!c.ok) break;
            if (form == kFormImplicitConst) s.implicit = c.sleb();
            if (name == 0 && form == 0) break;
            s.name = static_cast<u32>(std::min<u64>(name, 0xffffffffu));
            s.form = static_cast<u32>(std::min<u64>(form, 0xffffffffu));
            specs.push_back(s);
        }
        e.count = static_cast<u32>(specs.size() - e.first);
        ++n;
        // (Codes are small and dense from a compiler; a vector grows only
        // as far as twice the entries read, the rest go in a map.)
        if (code < 2 * n + 64) {
            if (code >= dense.size()) dense.resize(code + 1);
            if (!dense[code].set) dense[code] = e;
        } else {
            sparse.emplace(code, e);
        }
    }
    end = c.at;
}

// Whether a language's names may be mangled, as binutils decides it
// (bfd's mangle_style): all but C, COBOL, Fortran 77 and 2018, Pascal,
// PL/I, UPC and the assemblers.
bool mangled_language(u64 lang) {
    switch (lang) {
    case 0x01: case 0x02: case 0x05: case 0x06: case 0x07: case 0x09: case 0x0c: case 0x0f: case 0x12: case 0x1d: case 0x2c: case 0x2d:
    case 0x31: case 0x3e: case 0x3f: case 0x8001: case 0x8004: case 0x8006: case 0x8007: case 0x8765: return false;
    default: return true;
    }
}

std::string join_path(std::string_view dir, std::string_view name) {
    const bool whole = name.starts_with('/') || (name.size() > 2 && name[1] == ':' && (name[2] == '/' || name[2] == '\\'));
    if (whole || dir.empty()) return std::string(name);
    std::string out(dir);
    if (!out.ends_with('/') && !out.ends_with('\\')) out += '/';
    out += name;
    return out;
}

const AbbrevTable& Reader::abbrev(u64 off) const {
    auto& slot = abbrevs_[off];
    if (!slot) {
        slot = std::make_unique<AbbrevTable>();
        slot->read(s.abbrev, off, little);
    }
    return *slot;
}

bool Reader::next_unit(Cursor& c, bool in_types, Head* u, bool* fine) const {
    *u = Head{};
    *fine = false;
    if (!c.ok || c.left() < 11) return false;
    u->offset = c.at, u->in_types = in_types;
    u64 len = c.u(4);
    if (len >= 0xfffffff0u) {
        if (len != 0xffffffffu) return false;
        u->dwarf64 = true;
        len = c.u(8);
    }
    if (!c.ok || len > c.left()) return false;
    u->end = c.at + len;
    u->version = static_cast<u16>(c.u(2));
    if (in_types) u->type = 2;
    if (u->version >= 5) {
        u->type = static_cast<u8>(c.u(1));
        u->addr_size = static_cast<u8>(c.u(1));
        u->abbrev_off = offset(c, u->dwarf64);
        if (u->type == 4 || u->type == 5) c.skip(8);  // (a skeleton's or split unit's id)
    } else {
        u->abbrev_off = offset(c, u->dwarf64);
        u->addr_size = static_cast<u8>(c.u(1));
    }
    if (u->is_type()) u->signature = c.u(8), u->type_die = u->offset + offset(c, u->dwarf64);
    u->die = c.at;
    *fine = c.ok && u->version >= 2 && u->version <= 5 && (u->addr_size == 2 || u->addr_size == 4 || u->addr_size == 8) && u->die <= u->end;
    c.ok = true;
    c.at = u->end;
    return true;
}

bool Reader::own_entry(Head& u, std::vector<std::pair<u64, u64>>* code) const {
    const AbbrevTable& ab = abbrev(u.abbrev_off);
    Cursor c{bytes_of(u), u.die, little};
    const AbbrevTable::Entry* e = ab.find(c.uleb());
    if (!e || (e->tag != kTagCompileUnit && e->tag != kTagPartialUnit && e->tag != kTagSkeletonUnit && e->tag != kTagTypeUnit)) return false;
    Val name, dir, low, high, ranges, producer, split;
    for (u32 i = 0; i < e->count; ++i) {
        const AbbrevTable::Spec& sp = ab.specs[e->first + i];
        Val v;
        if (!value(c, sp.form, sp.implicit, u, &v)) return false;
        switch (sp.name) {
        case kAtName: name = v; break;
        case kAtCompDir: dir = v; break;
        case kAtProducer: producer = v; break;
        case kAtDwoName:
        case kAtGnuDwoName: split = v; break;
        case kAtLowPc: low = v; break;
        case kAtHighPc: high = v; break;
        case kAtRanges: ranges = v; break;
        case kAtStmtList: u.stmt_list = u.split_part && u.stmt_list != kNone ? u.stmt_list + v.u : v.u; break;
        case kAtLanguage: u.language = v.u, u.mangled = mangled_language(v.u); break;
        case kAtStrOffsetsBase: u.str_offsets_base = v.u; break;
        case kAtAddrBase:
        case kAtGnuAddrBase: u.addr_base = v.u; break;
        case kAtGnuRangesBase: u.split_ranges_base = v.u; break;
        case kAtRnglistsBase: u.rnglists_base = v.u, u.rnglists_base_set = true; break;
        case kAtLoclistsBase: u.loclists_base = v.u; break;
        default: break;
        }
    }
    // (The bases may come after what they are needed for: the values
    // are made into strings and addresses once all are read.)
    u.name = string(u, name), u.comp_dir = string(u, dir), u.producer = string(u, producer), u.split = string(u, split);
    if (low.kind != Val::kNothing) u.low_pc = address(u, low);
    if (code) pc_ranges(u, low, high, ranges, code);
    return true;
}

bool Reader::value(Cursor& c, u32 form, i64 implicit, const Head& u, Val* v) const {
    *v = Val{};
    const auto block = [&](u64 n) {
        const u64 from = c.at;
        c.skip(n);
        if (c.ok) v->kind = Val::kBlock, v->str = c.d.substr(from, n);
        return c.ok;
    };
    for (int indirect = 0; indirect < 4; ++indirect) {
        switch (form) {
        case kFormAddr: v->kind = Val::kAddr, v->u = c.u(u.addr_size); return c.ok;
        case kFormData1: v->kind = Val::kConst, v->u = c.u(1); return c.ok;
        case kFormData2: v->kind = Val::kConst, v->u = c.u(2); return c.ok;
        case kFormData4: v->kind = Val::kConst, v->u = c.u(4); return c.ok;
        case kFormData8: v->kind = Val::kConst, v->u = c.u(8); return c.ok;
        case kFormData16: return block(16);
        case kFormSdata: v->kind = Val::kSigned, v->s = c.sleb(), v->u = static_cast<u64>(v->s); return c.ok;
        case kFormUdata: v->kind = Val::kConst, v->u = c.uleb(); return c.ok;
        case kFormImplicitConst: v->kind = Val::kSigned, v->s = implicit, v->u = static_cast<u64>(implicit); return true;
        case kFormFlag: v->kind = Val::kFlag, v->u = c.u(1); return c.ok;
        case kFormFlagPresent: v->kind = Val::kFlag, v->u = 1; return true;
        case kFormString: v->kind = Val::kStr, v->str = c.cstr(); return c.ok;
        case kFormStrp: v->kind = Val::kStr, v->pool = Val::kDebugStr, v->u = offset(c, u.dwarf64), v->str = str_at(s.str, v->u); return c.ok;
        case kFormLineStrp: v->kind = Val::kStr, v->pool = Val::kLineStr, v->u = offset(c, u.dwarf64), v->str = str_at(s.line_str, v->u); return c.ok;
        case kFormStrpSup:
        case kFormGnuStrpAlt: offset(c, u.dwarf64); return c.ok;  // (in another file: no string)
        case kFormStrx:
        case kFormGnuStrIndex: v->kind = Val::kStrx, v->u = c.uleb(); return c.ok;
        case kFormStrx1: v->kind = Val::kStrx, v->u = c.u(1); return c.ok;
        case kFormStrx2: v->kind = Val::kStrx, v->u = c.u(2); return c.ok;
        case kFormStrx3: v->kind = Val::kStrx, v->u = c.u(3); return c.ok;
        case kFormStrx4: v->kind = Val::kStrx, v->u = c.u(4); return c.ok;
        case kFormAddrx:
        case kFormGnuAddrIndex: v->kind = Val::kAddrx, v->u = c.uleb(); return c.ok;
        case kFormAddrx1: v->kind = Val::kAddrx, v->u = c.u(1); return c.ok;
        case kFormAddrx2: v->kind = Val::kAddrx, v->u = c.u(2); return c.ok;
        case kFormAddrx3: v->kind = Val::kAddrx, v->u = c.u(3); return c.ok;
        case kFormAddrx4: v->kind = Val::kAddrx, v->u = c.u(4); return c.ok;
        case kFormRef1: v->kind = Val::kRef, v->u = u.offset + c.u(1); return c.ok;
        case kFormRef2: v->kind = Val::kRef, v->u = u.offset + c.u(2); return c.ok;
        case kFormRef4: v->kind = Val::kRef, v->u = u.offset + c.u(4); return c.ok;
        case kFormRef8: v->kind = Val::kRef, v->u = u.offset + c.u(8); return c.ok;
        case kFormRefUdata: v->kind = Val::kRef, v->u = u.offset + c.uleb(); return c.ok;
        case kFormRefAddr: v->kind = Val::kRef, v->u = u.version <= 2 ? c.u(u.addr_size) : offset(c, u.dwarf64); return c.ok;
        case kFormRefSig8: v->kind = Val::kSignature, v->u = c.u(8); return c.ok;
        case kFormRefSup4: c.skip(4); return c.ok;
        case kFormRefSup8: c.skip(8); return c.ok;
        case kFormGnuRefAlt: offset(c, u.dwarf64); return c.ok;
        case kFormSecOffset: v->kind = Val::kSecOff, v->u = offset(c, u.dwarf64); return c.ok;
        case kFormRnglistx: v->kind = Val::kRnglistx, v->u = c.uleb(); return c.ok;
        case kFormLoclistx: v->kind = Val::kLoclistx, v->u = c.uleb(); return c.ok;
        case kFormExprloc:
        case kFormBlock: return block(c.uleb());
        case kFormBlock1: return block(c.u(1));
        case kFormBlock2: return block(c.u(2));
        case kFormBlock4: return block(c.u(4));
        case kFormIndirect: form = static_cast<u32>(std::min<u64>(c.uleb(), 0xffffffffu)); continue;
        default: c.fail(); return false;
        }
    }
    c.fail();
    return false;
}

u64 Reader::strx_at(const Head& u, u64 index) const {
    const u64 size = u.dwarf64 ? 8 : 4;
    if (index > s.str_offsets.size() / size) return kNone;
    Cursor c{s.str_offsets, u.str_offsets_base + index * size, little};
    const u64 off = c.u(static_cast<u32>(size));
    return c.ok ? off : kNone;
}

std::string_view Reader::strx(const Head& u, u64 index) const {
    const u64 off = strx_at(u, index);
    return off == kNone ? std::string_view() : str_at(s.str, off);
}

u64 Reader::addrx(const Head& u, u64 index) const {
    if (index > s.addr.size() / u.addr_size) return 0;
    Cursor c{s.addr, u.addr_base + index * u.addr_size, little};
    return c.u(u.addr_size);
}

namespace {

// A list by its number in its unit's table of them, else by its place.
u64 list_at(const Reader& r, const Head& u, const Val& v, std::string_view lists, Val::Kind by_number, u64 base) {
    if (v.kind == Val::kSecOff || (u.version < 4 && v.kind == Val::kConst)) return v.u;
    if (v.kind != by_number) return kNone;
    const u64 size = u.dwarf64 ? 8 : 4;
    if (v.u > lists.size() / size) return kNone;
    Cursor c{lists, base + v.u * size, r.little};
    const u64 at = base + c.u(static_cast<u32>(size));
    return c.ok ? at : kNone;
}

}  // namespace

u64 Reader::range_list_at(const Head& u, const Val& v) const {
    if (u.version < 5) return v.kind == Val::kSecOff || v.kind == Val::kConst ? v.u + u.ranges_base : kNone;
    if (v.kind == Val::kRnglistx && !u.rnglists_base_set) return kNone;
    return list_at(*this, u, v, s.rnglists, Val::kRnglistx, u.rnglists_base);
}

u64 Reader::loc_list_at(const Head& u, const Val& v) const {
    // (A split unit's table starts after its list's header, with no base said.)
    const u64 base = u.loclists_base ? u.loclists_base : u.dwarf64 ? 20 : 12;
    const u64 at = list_at(*this, u, v, s.loclists, Val::kLoclistx, base);
    return at != kNone && v.kind != Val::kLoclistx ? at + u.loc_base : at;
}

void Reader::range_list(const Head& u, const Val& v, u64 base, std::vector<std::pair<u64, u64>>* out) const {
    const u64 top = u.addr_size >= 8 ? ~0ull : (1ull << (8 * u.addr_size)) - 1;
    if (u.version < 5) {
        if (v.kind != Val::kSecOff && v.kind != Val::kConst) return;
        Cursor c{s.ranges, v.u + u.ranges_base, little};
        for (u32 n = 0; n < kMaxRanges && c.ok; ++n) {
            const u64 lo = c.u(u.addr_size), hi = c.u(u.addr_size);
            if (!c.ok || (lo == 0 && hi == 0)) break;
            if (lo == top) {
                base = hi;
                continue;
            }
            if (hi > lo) out->emplace_back(base + lo, base + hi);
        }
        return;
    }
    const u64 at = range_list_at(u, v);
    if (at == kNone) return;
    Cursor c{s.rnglists, at, little};
    for (u32 n = 0; n < kMaxRanges && c.ok; ++n) {
        const u64 kind = c.u(1);
        u64 lo = 0, hi = 0;
        switch (kind) {
        case 0: return;  // (DW_RLE_end_of_list)
        case 1: base = addrx(u, c.uleb()); continue;
        case 2: lo = addrx(u, c.uleb()), hi = addrx(u, c.uleb()); break;
        case 3: lo = addrx(u, c.uleb()), hi = lo + c.uleb(); break;
        case 4: lo = base + c.uleb(), hi = base + c.uleb(); break;
        case 5: base = c.u(u.addr_size); continue;
        case 6: lo = c.u(u.addr_size), hi = c.u(u.addr_size); break;
        case 7: lo = c.u(u.addr_size), hi = lo + c.uleb(); break;
        default: return;
        }
        if (c.ok && hi > lo) out->emplace_back(lo, hi);
    }
}

void Reader::pc_ranges(const Head& u, const Val& low, const Val& high, const Val& ranges, std::vector<std::pair<u64, u64>>* out) const {
    if (ranges.kind != Val::kNothing) {
        range_list(u, ranges, u.low_pc, out);
        return;
    }
    if (low.kind != Val::kAddr && low.kind != Val::kAddrx) return;
    const u64 lo = address(u, low);
    u64 hi = 0;
    if (high.constant()) hi = lo + high.u;
    else if (high.kind == Val::kAddr || high.kind == Val::kAddrx) hi = address(u, high);
    if (hi > lo) out->emplace_back(lo, hi);
}

void Reader::loc_list(const Head& u, const Val& v, std::vector<LocEntry>* out) const {
    const u64 at = loc_list_at(u, v);
    if (at == kNone) return;
    u64 base = u.low_pc;
    if (u.version < 5) {
        const u64 top = u.addr_size >= 8 ? ~0ull : (1ull << (8 * u.addr_size)) - 1;
        Cursor c{s.loc, at, little};
        for (u32 n = 0; u.split_part && n < kMaxRanges && c.ok; ++n) {  // (GNU's, before DWARF 5 had its own)
            u64 lo = 0, hi = 0;
            switch (c.u(1)) {
            case 1: base = addrx(u, c.uleb()); continue;
            case 2: lo = addrx(u, c.uleb()), hi = addrx(u, c.uleb()); break;
            case 3: lo = addrx(u, c.uleb()), hi = lo + c.u(4); break;
            case 4: lo = base + c.u(4), hi = base + c.u(4); break;
            default: return;
            }
            const u64 len = c.u(2), from = c.at;
            c.skip(len);
            if (c.ok && hi > lo) out->push_back({lo, hi, false, s.loc.substr(from, len)});
        }
        if (u.split_part) return;
        for (u32 n = 0; n < kMaxRanges && c.ok; ++n) {
            const u64 lo = c.u(u.addr_size), hi = c.u(u.addr_size);
            if (!c.ok || (lo == 0 && hi == 0)) return;
            if (lo == top) {
                base = hi;
                continue;
            }
            const u64 len = c.u(2), from = c.at;
            c.skip(len);
            if (c.ok && hi > lo) out->push_back({base + lo, base + hi, false, s.loc.substr(from, len)});
        }
        return;
    }
    Cursor c{s.loclists, at, little};
    for (u32 n = 0; n < kMaxRanges && c.ok; ++n) {
        LocEntry e;
        switch (c.u(1)) {
        case 0: return;  // (DW_LLE_end_of_list)
        case 1: base = addrx(u, c.uleb()); continue;
        case 2: e.lo = addrx(u, c.uleb()), e.hi = addrx(u, c.uleb()); break;
        case 3: e.lo = addrx(u, c.uleb()), e.hi = e.lo + c.uleb(); break;
        case 4: e.lo = base + c.uleb(), e.hi = base + c.uleb(); break;
        case 5: e.always = true; break;
        case 6: base = c.u(u.addr_size); continue;
        case 7: e.lo = c.u(u.addr_size), e.hi = c.u(u.addr_size); break;
        case 8: e.lo = c.u(u.addr_size), e.hi = e.lo + c.uleb(); break;
        case 9: c.uleb(), c.uleb(); continue;  // (GNU's: which of the places at one address)
        default: return;
        }
        const u64 len = c.uleb(), from = c.at;
        c.skip(len);
        if (c.ok && (e.always || e.hi > e.lo)) e.expr = s.loclists.substr(from, len), out->push_back(e);
    }
}

void Reader::read_lines(const Head& u, std::vector<std::string>* files, const std::function<void(const LineRow&)>& row, const std::function<void(const Val&)>& strings) const {
    const auto file = [&](std::string_view dir, std::string_view name) {
        if (files) files->push_back(join_path(dir, name));
    };
    if (u.stmt_list == kNone) return;
    Cursor c{s.line, u.stmt_list, little};
    bool d64 = false;
    u64 len = c.u(4);
    if (len >= 0xfffffff0u) {
        if (len != 0xffffffffu) return;
        d64 = true;
        len = c.u(8);
    }
    if (!c.ok || len > c.left()) return;
    const u64 end = c.at + len;
    c.d = c.d.substr(0, end);
    const u16 version = static_cast<u16>(c.u(2));
    if (version < 2 || version > 5) return;
    if (version >= 5) c.skip(2);  // (address and segment selector sizes)
    const u64 header = offset(c, d64);
    if (!c.ok || header > c.left()) return;
    const u64 program = c.at + header;
    const u32 min_inst = static_cast<u32>(c.u(1));
    const u32 max_ops = version >= 4 ? static_cast<u32>(c.u(1)) : 1;
    const bool default_stmt = c.u(1) != 0;
    const i32 line_base = static_cast<std::int8_t>(c.u(1));
    const u32 line_range = static_cast<u32>(c.u(1));
    const u32 opcode_base = static_cast<u32>(c.u(1));
    if (!c.ok || line_range == 0 || opcode_base == 0) return;
    u8 lengths[256] = {};
    for (u32 i = 1; i < opcode_base; ++i) lengths[i] = static_cast<u8>(c.u(1));

    // Its folders and files, made full from the unit's folder.
    std::vector<std::string> dirs;
    if (version >= 5) {
        Head lu = u;  // (the forms' sizes are the line table's)
        lu.dwarf64 = d64;
        auto entries = [&](auto&& take) {
            const u32 nformats = static_cast<u32>(c.u(1));
            std::vector<std::pair<u32, u32>> formats;
            for (u32 i = 0; i < nformats && c.ok; ++i) {
                const u64 kind = c.uleb(), form = c.uleb();
                formats.emplace_back(static_cast<u32>(std::min<u64>(kind, 0xffffffffu)), static_cast<u32>(std::min<u64>(form, 0xffffffffu)));
            }
            const u64 count = c.uleb();
            for (u64 i = 0; i < count && c.ok && c.at < program; ++i) {
                std::string_view path;
                u64 dir = 0;
                for (const auto& [kind, form] : formats) {
                    Val v;
                    if (!value(c, form, 0, lu, &v)) return;
                    if (strings && (v.kind == Val::kStrx || v.pool != Val::kInline)) strings(v);
                    if (kind == kLnctPath) path = string(lu, v);
                    else if (kind == kLnctDirectoryIndex) dir = v.u;
                }
                take(path, dir);
            }
        };
        entries([&](std::string_view path, u64) { dirs.push_back(dirs.empty() ? std::string(path) : join_path(dirs.front(), path)); });
        if (dirs.empty()) dirs.emplace_back(u.comp_dir);
        entries([&](std::string_view path, u64 dir) { file(dir < dirs.size() ? std::string_view(dirs[dir]) : std::string_view(), path); });
    } else {
        dirs.emplace_back(u.comp_dir);
        for (;;) {
            const std::string_view d = c.cstr();
            if (!c.ok || d.empty()) break;
            dirs.push_back(join_path(u.comp_dir, d));
        }
        file(u.comp_dir, u.name);  // (0: the unit's own)
        for (;;) {
            const std::string_view f = c.cstr();
            if (!c.ok || f.empty()) break;
            const u64 dir = c.uleb();
            c.uleb(), c.uleb();  // (its time and size)
            file(dir < dirs.size() ? std::string_view(dirs[dir]) : std::string_view(), f);
        }
    }
    if (!c.ok) return;

    if (!row) return;

    // The program.
    c.at = program;
    LineRow r;
    u32 op_index = 0;
    const auto reset = [&] { r = LineRow{}, r.flags = static_cast<u8>(default_stmt ? LineRow::kStatement : 0), op_index = 0; };
    const auto tell = [&] {
        row(r);
        r.discriminator = 0, r.flags &= LineRow::kStatement;
    };
    const auto advance = [&](u64 ops) {
        if (max_ops <= 1) {
            r.addr += min_inst * ops;
        } else {
            r.addr += min_inst * ((op_index + ops) / max_ops);
            op_index = static_cast<u32>((op_index + ops) % max_ops);
        }
    };
    reset();
    while (c.ok && c.at < end) {
        const u32 op = static_cast<u32>(c.u(1));
        if (op >= opcode_base) {  // a special opcode
            const u32 adj = op - opcode_base;
            advance(adj / line_range);
            r.line = static_cast<u32>(static_cast<i64>(r.line) + line_base + static_cast<i32>(adj % line_range));
            tell();
            continue;
        }
        switch (op) {
        case 0: {  // extended
            const u64 n = c.uleb();
            if (!c.ok || n == 0 || n > c.left()) return;
            const u64 next = c.at + n;
            const u32 ext = static_cast<u32>(c.u(1));
            if (ext == 1) {
                r.flags |= LineRow::kEnd;
                tell();
                reset();
            } else if (ext == 2) {
                r.addr = c.u(static_cast<u32>(std::min<u64>(n - 1, 8)));
                op_index = 0;
            } else if (ext == 4) {
                r.discriminator = static_cast<u32>(std::min<u64>(c.uleb(), 0xffffffffu));
            }
            c.at = next;
            break;
        }
        case 1: tell(); break;  // copy
        case 2: advance(c.uleb()); break;
        case 3: r.line = static_cast<u32>(static_cast<i64>(r.line) + c.sleb()); break;
        case 4: r.file = static_cast<u32>(std::min<u64>(c.uleb(), 0xffffffffu)); break;
        case 5: r.col = static_cast<u32>(std::min<u64>(c.uleb(), 0xffffffffu)); break;
        case 6: r.flags ^= LineRow::kStatement; break;
        case 7: r.flags |= LineRow::kBlock; break;
        case 8: advance((255 - opcode_base) / line_range); break;
        case 9: r.addr += c.u(2), op_index = 0; break;
        case 10: r.flags |= LineRow::kPrologueEnd; break;
        case 11: r.flags |= LineRow::kEpilogue; break;
        case 12: c.uleb(); break;  // (the ISA)
        default:
            for (u32 i = 0; i < lengths[op] && c.ok; ++i) c.uleb();
            break;
        }
    }
}

}  // namespace blit::dwarf
