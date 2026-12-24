#include "debuginfo.hpp"

#include <algorithm>
#include <filesystem>
#include <numeric>
#include <unordered_set>

#include "addrsrc.hpp"
#include "debugshare.hpp"
#include "debugsplit.hpp"
#include "dwarfwords.hpp"
#include "strutil.hpp"

namespace blit {

using namespace dwarf;

namespace {

// (An entry of .debug_types is told from one of .debug_info by its top bit.)
constexpr u64 kInTypes = u64{1} << 63;
constexpr u32 kDeep = 24;  // (a type made of types: so many are followed)

enum : u32 {
    tArray = 0x01, tClass = 0x02, tEnum = 0x04, tParameter = 0x05, tMember = 0x0d, tPointer = 0x0f, tReference = 0x10, tStruct = 0x13, tSubroutine = 0x15, tTypedef = 0x16, tUnion = 0x17,
    tUnspecified = 0x18, tInheritance = 0x1c, tPtrToMember = 0x1f, tSubrange = 0x21, tBase = 0x24, tConst = 0x26, tEnumerator = 0x28, tVariable = 0x34, tVolatile = 0x35, tRestrict = 0x37, tInterface = 0x38,
    tNamespace = 0x39, tUnspecifiedType = 0x3b, tRvalue = 0x42, tTemplateAlias = 0x43, tAtomic = 0x47, tVariantPart = 0x33, tVariant = 0x19, tModule = 0x1e, tCallSite = 0x48, tGnuCallSite = 0x4109, tBlock = 0x0b,
};
enum : u32 {
    aSibling = 0x01, aBitOffset = 0x0c, aBitSize = 0x0d, aConstValue = 0x1c, aContaining = 0x1d, aUpperBound = 0x2f, aCount = 0x37, aMemberAt = 0x38, aDeclFile = 0x3a, aDeclLine = 0x3b,
    aArtificial = 0x34, aDeclaration = 0x3c, aExternal = 0x3f, aFrameBase = 0x40, aMacroInfo = 0x43, aType = 0x49, aSignature = 0x69, aDataBitOffset = 0x6b, aMacros = 0x79, aGnuMacros = 0x2119, aStringLength = 0x19, aReturnAddr = 0x2a,
    aStaticLink = 0x48, aUseLocation = 0x4a, aVtableElem = 0x4d, aStartScope = 0x2c, aCallValue = 0x7e, aAlignment = 0x88, aGnuLocviews = 0x2137, aSegment = 0x46, aVirtuality = 0x4c,
};

DebugPart part_of(std::string_view n) {
    if (n == "debug_info" || n == "debug_types" || n == "debug_abbrev") return DebugPart::kEntries;
    if (n == "debug_line") return DebugPart::kLines;
    if (n == "debug_str" || n == "debug_line_str" || n == "debug_str_offsets") return DebugPart::kNames;
    if (n == "debug_loc" || n == "debug_loclists" || n == "debug_ranges" || n == "debug_rnglists" || n == "debug_addr" || n == "debug_aranges" || n == "debug_frame") return DebugPart::kPlaces;
    return DebugPart::kOther;
}

std::string plain_path(std::string_view dir, std::string_view name) {
    if (name.empty() || name.starts_with('<')) return std::string(name);
    return std::filesystem::path(join_path(dir, name)).lexically_normal().generic_string();
}

u64 mix(u64 a, u64 b) {
    a ^= b + 0x9e3779b97f4a7c15ull + (a << 12) + (a >> 4);
    a *= 0xff51afd7ed558ccdull;
    return a ^ a >> 32;
}

u32 small(u64 v) { return static_cast<u32>(std::min<u64>(v, 0xffffffffu)); }

DebugType::Kind kind_of(u64 tag) {
    switch (tag) {
    case tStruct: case tInterface: return DebugType::kStruct;
    case tClass: return DebugType::kClass;
    case tUnion: return DebugType::kUnion;
    case tEnum: return DebugType::kEnum;
    case tTypedef: case tTemplateAlias: return DebugType::kTypedef;
    case tBase: case tUnspecifiedType: return DebugType::kBasic;
    default: return DebugType::kOther;
    }
}

// A linkage name as the source has it ("": it is not one that can be), with
// no hash of the compiler's own at its end.
std::string source_name(std::string_view linkage) {
    if (linkage.empty()) return {};
    std::string n = demangled(linkage);
    if (n == linkage) return {};
    if (n.size() > 19 && n.compare(n.size() - 19, 3, "::h") == 0 && n.find_first_not_of("0123456789abcdef", n.size() - 16) == std::string::npos) n.resize(n.size() - 19);
    return n;
}

}  // namespace

const char* debug_part(DebugPart p) {
    static constexpr const char* kWords[] = {"entries", "lines", "names", "places", "other"};
    return kWords[static_cast<size_t>(p)];
}

const char* debug_kind(DebugType::Kind k) {
    static constexpr const char* kWords[] = {"struct", "class", "union", "enum", "typedef", "basic", "type"};
    return kWords[k];
}

u64 DebugUnit::total() const { return std::accumulate(bytes.begin(), bytes.end(), u64{0}); }
u64 DebugInfo::total() const {
    return std::accumulate(sections_.begin(), sections_.end(), u64{0}, [](u64 n, const DebugSection& s) { return n + s.size; });
}

bool DebugInfo::has(const BinFile& f) {
    return f.parts.empty() && std::ranges::any_of(f.sections, [](const BinSection& s) { return s.size && debug_section(s.name) == "debug_info"; });
}

// ---------------------------------------------------------------- an entry by itself

struct DebugInfo::Entry {
    u64 at = 0, next = 0;  // (its own place; past its attributes)
    u32 unit = 0;
    u64 tag = 0;           // (0: the end of a list of entries)
    bool children = false;
    std::vector<std::pair<u32, Val>> attributes;
};

u32 DebugInfo::unit_of(u64 at) const {
    const auto key = [](const Head& h) { return h.offset | (h.in_types ? kInTypes : 0); };
    const auto it = std::ranges::upper_bound(heads_, at, {}, key);
    if (it == heads_.begin()) return ~0u;
    const Head& h = *(it - 1);
    const u64 off = at & ~kInTypes;
    return h.in_types == !!(at & kInTypes) && off >= h.die && off < h.end ? static_cast<u32>(it - 1 - heads_.begin()) : ~0u;
}

bool DebugInfo::read_entry(u64 at, Entry* e) const {
    e->attributes.clear();
    e->unit = unit_of(at), e->at = at, e->tag = 0, e->children = false;
    if (e->unit == ~0u) return false;
    const Head& h = heads_[e->unit];
    const u64 bit = at & kInTypes;
    Cursor c{r_.bytes_of(h), at & ~kInTypes, r_.little};
    const u64 code = c.uleb();
    if (!code) return e->next = c.at | bit, c.ok;
    const AbbrevTable& ab = r_.abbrev(h.abbrev_off);
    const AbbrevTable::Entry* const a = ab.find(code);
    if (!a) return false;
    e->tag = a->tag, e->children = a->children;
    for (u32 i = 0; i < a->count; ++i) {
        const AbbrevTable::Spec& sp = ab.specs[a->first + i];
        Val v;
        if (!r_.value(c, sp.form, sp.implicit, h, &v)) return false;
        // (A reference as an entry's place, whichever way it is written.)
        if (v.kind == Val::kRef && h.in_types && sp.form != kFormRefAddr) v.u |= kInTypes;
        if (v.kind == Val::kSignature) {
            const auto it = signatures_.find(v.u);
            v = Val{};
            if (it != signatures_.end()) v.kind = Val::kRef, v.u = it->second;
        }
        e->attributes.emplace_back(sp.name, v);
    }
    e->next = c.at | bit;
    return true;
}

Val DebugInfo::attribute(const Entry& e, u32 name, u32* unit) const {
    Entry from;
    const Entry* in = &e;
    for (u32 hop = 0; hop < 8; ++hop) {
        u64 next = kNone;
        for (const auto& [n, v] : in->attributes) {
            if (n == name) {
                if (unit) *unit = in->unit;
                return v;
            }
            if ((n == kAtAbstractOrigin || n == kAtSpecification) && v.kind == Val::kRef) next = v.u;
        }
        Entry other;
        if (next == kNone || !read_entry(next, &other)) break;
        from = std::move(other), in = &from;
    }
    return {};
}

std::string DebugInfo::string(const Entry& e, u32 name) const {
    u32 unit = e.unit;
    const Val v = attribute(e, name, &unit);
    return std::string(r_.string(heads_[unit], v));
}

std::string DebugInfo::function_name(u64 at) const {
    Entry e;
    if (!read_entry(at, &e)) return {};
    for (const u32 link : {kAtLinkageName, kAtMipsLinkageName})
        if (std::string n = source_name(string(e, link)); !n.empty()) return n;
    return string(e, kAtName);
}

// ---------------------------------------------------------------- all of it, once

struct DebugInfo::Walk {
    Walk(DebugInfo& info, DebugUses& u) : d(info), uses(&u) {}
    DebugInfo& d;
    DebugUses* uses;
    // A string many entries of a unit have is told once (nearly always).
    struct Last {
        u64 at = kNone;
        u32 unit = ~0u;
    };
    std::vector<Last> last = std::vector<Last>(size_t{1} << 14);

    // What an entry is in: its name's front part.
    struct Scope {
        u32 parent = ~0u;
        std::string name;
        std::string_view bare;
        u64 hash = 0;
        bool made = false;    // (`name` is)
        u32 function = ~0u;   // (one with code: which)
        bool in_function = false;
    };
    std::vector<Scope> scopes;
    std::unordered_map<u64, u32> known;  // (types by their names and shapes)
    std::unordered_map<u64, u32> named_in;  // (a unit's types that are described elsewhere in it: what each is in)

    void string(u8 pool, u64 at, u32 owner) {
        Last& l = last[(at ^ at >> 14 ^ pool) & (last.size() - 1)];
        const u64 key = at << 1 | (pool == Val::kLineStr);
        if (l.at == key && l.unit == owner) return;
        l = {key, owner};
        (pool == Val::kLineStr ? uses->line_str : uses->str).push_back({at, owner});
    }
    void string(const Head& h, const Val& v, u32 owner) {
        if (v.kind == Val::kStrx) {
            if (const u64 at = d.r_.strx_at(h, v.u); at != kNone) string(Val::kDebugStr, at, owner);
        } else if (v.kind == Val::kStr && (v.pool == Val::kDebugStr || v.pool == Val::kLineStr)) {
            string(v.pool, v.u, owner);
        }
    }

    const std::string& scope_name(u32 i) {
        static const std::string kNothing;
        if (i == ~0u) return kNothing;
        Scope& s = scopes[i];
        if (!s.made) {
            s.made = true;
            if (s.function != ~0u) {
                s.name = d.functions_[s.function].name + "::";
            } else {
                s.name = scope_name(s.parent);
                if (!s.bare.empty()) scopes[i].name += std::string(s.bare) + "::";
            }
        }
        return scopes[i].name;
    }

    void unit(u32 number) {
        const Head& h = d.heads_[number];
        const u32 owner = d.units_[number].owner;
        const u64 bit = h.in_types ? kInTypes : 0;
        const AbbrevTable& ab = d.r_.abbrev(h.abbrev_off);
        uses->abbrev.push_back({h.abbrev_off, owner});
        if (h.stmt_list != kNone) {
            uses->line.push_back({h.stmt_list, owner});
            if (!h.is_type()) d.r_.read_lines(h, nullptr, {}, [&](const Val& v) { string(h, v, owner); });
        }
        if (h.version >= 5 && !d.r_.s.str_offsets.empty()) uses->str_offsets.push_back({h.str_offsets_base, owner});
        if (h.addr_base || !h.split.empty()) uses->addr.push_back({h.addr_base, owner});
        if (h.version < 5 && !h.split.empty()) uses->ranges.push_back({h.split_ranges_base, owner});
        if (h.rnglists_base_set) uses->rnglists.push_back({h.rnglists_base, owner});
        if (h.loclists_base) uses->loclists.push_back({h.loclists_base, owner});

        Cursor c{d.r_.bytes_of(h), h.die, d.r_.little};
        scopes.clear(), named_in.clear();
        std::vector<u32> in;  // (the scope of each depth's entries)
        u32 scope = ~0u;
        while (c.ok && c.at < h.end) {
            const u64 at = c.at, code = c.uleb();
            if (!code) {
                if (in.empty()) return;
                scope = in.back(), in.pop_back();
                if (in.empty()) return;  // (the unit's own entry ended: what is after it is room)
                continue;
            }
            const AbbrevTable::Entry* const e = ab.find(code);
            if (!e) return;  // (damaged: nothing more can be read)
            const u64 tag = e->tag;
            const DebugType::Kind kind = kind_of(tag);
            const bool function = tag == kTagSubprogram, variable = tag == tVariable;
            Val name, link, low, high, ranges, size, location, constant, file, line, type;
            u64 other = kNone;
            bool declared = false, external = false, stands = false;
            for (u32 i = 0; i < e->count; ++i) {
                const AbbrevTable::Spec& sp = ab.specs[e->first + i];
                Val v;
                if (!d.r_.value(c, sp.form, sp.implicit, h, &v)) return;
                if (v.kind == Val::kStr || v.kind == Val::kStrx) string(h, v, owner);
                switch (sp.name) {
                case kAtName: name = v; break;
                case kAtLinkageName:
                case kAtMipsLinkageName: link = v; break;
                case kAtLowPc: low = v; break;
                case kAtHighPc: high = v; break;
                case kAtRanges:
                    ranges = v;
                    [[fallthrough]];
                case aStartScope:
                    if (h.version < 5) {
                        if (const u64 list = d.r_.range_list_at(h, v); list != kNone && (v.kind == Val::kSecOff || h.version < 4)) uses->ranges.push_back({list, owner});
                    } else if (v.kind == Val::kSecOff) {
                        uses->rnglists.push_back({v.u, owner});
                    }
                    break;
                case kAtLocation:
                    location = v;
                    [[fallthrough]];
                case aStringLength: case aMemberAt: case aFrameBase: case aSegment: case aReturnAddr: case aStaticLink: case aUseLocation: case aVtableElem: case aCallValue: case aGnuLocviews:
                    if (h.version >= 5) {
                        if (v.kind == Val::kSecOff) uses->loclists.push_back({v.u, owner});
                    } else if (v.kind == Val::kSecOff || (h.version < 4 && v.kind == Val::kConst && sp.name != aMemberAt)) {
                        uses->loc.push_back({v.u, owner});
                    }
                    break;
                case kAtByteSize: size = v; break;
                case aConstValue: constant = v; break;
                case aDeclFile: file = v; break;
                case aDeclLine: line = v; break;
                case aDeclaration: declared = v.u; break;
                case aExternal: external = v.u; break;
                case aType: type = v; break;
                case kAtAbstractOrigin:
                case kAtSpecification: stands = v.kind == Val::kRef, other = v.u | bit; break;
                case aMacros:
                case aGnuMacros:
                    if (v.kind == Val::kSecOff) uses->macro.push_back({v.u, owner});
                    break;
                case aMacroInfo: uses->macinfo.push_back({v.u, owner}); break;
                default: break;
                }
            }
            if (!c.ok) return;
            const std::string_view called = d.r_.string(h, name);
            u32 has_code = ~0u, in_scope = scope;  // (a type's: of where it was named first)
            if (function && !declared && (low.kind != Val::kNothing || ranges.kind != Val::kNothing)) {
                std::vector<std::pair<u64, u64>> code_of;
                d.r_.pc_ranges(h, low, high, ranges, &code_of);
                DebugFunction f;
                for (const auto& [lo, hi] : code_of) {
                    if (d.section_of(lo, nullptr) == ~0u) continue;  // (what the linker dropped)
                    if (!f.size) f.addr = lo;
                    f.size += hi - lo;
                }
                if (f.size) {
                    f.entry = at | bit, f.unit = number;
                    f.name = source_name(d.r_.string(h, link));
                    if (f.name.empty() && stands) f.name = d.function_name(other);
                    if (f.name.empty()) f.name = (stands ? std::string() : scope_name(scope)) + std::string(called);
                    if (f.name.empty()) f.name = "(no name)";
                    Entry from;
                    if (stands && line.kind == Val::kNothing && d.read_entry(other, &from)) {
                        line = d.attribute(from, aDeclLine), file = d.attribute(from, aDeclFile, &from.unit);
                        f.unit = from.unit;
                    }
                    f.file = small(file.u), f.line = small(line.u);
                    has_code = static_cast<u32>(d.functions_.size());
                    d.functions_.push_back(std::move(f));
                }
            } else if (variable && !declared && location.kind == Val::kBlock) {
                DebugVariable v;
                if (dwarf_address(d.r_, h, location.str, &v.addr, &v.thread) && (v.thread || d.section_of(v.addr, nullptr) != ~0u)) {
                    v.entry = at | bit, v.unit = number, v.exported = external;
                    Entry from;
                    if (stands && d.read_entry(other, &from)) {
                        if (line.kind == Val::kNothing) line = d.attribute(from, aDeclLine), file = d.attribute(from, aDeclFile);
                        v.exported = v.exported || d.attribute(from, aExternal).u;
                    }
                    v.name = source_name(d.r_.string(h, link));
                    if (v.name.empty() && stands) v.name = d.function_name(other);
                    if (v.name.empty() || v.name == called) v.name = scope_name(scope) + std::string(called);
                    v.file = small(file.u), v.line = small(line.u);
                    if (!v.name.empty()) d.variables_.push_back(std::move(v));
                }
            } else if (kind != DebugType::kOther && !called.empty()) {
                if (declared) named_in[at | bit] = scope;
                else if (stands)
                    if (const auto it = named_in.find(other); it != named_in.end()) in_scope = it->second;
                u64 key = mix(in_scope == ~0u ? 0 : scopes[in_scope].hash, std::hash<std::string_view>{}(called));
                key = mix(key, u64{kind} << 1 | declared);
                key = mix(mix(key, size.u), line.u);
                const auto [it, fresh] = known.try_emplace(key, static_cast<u32>(d.types_.size()));
                if (fresh) {
                    DebugType t;
                    t.kind = kind, t.size = size.u, t.entry = at | bit, t.unit = number, t.declared = declared;
                    t.file = small(file.u), t.line = small(line.u);
                    t.name = scope_name(in_scope) + std::string(called);
                    // (C's way to name a struct: a typedef of one with no name.)
                    if (kind == DebugType::kTypedef && (type.kind == Val::kRef || type.kind == Val::kSignature)) {
                        Entry of;
                        const auto elsewhere = [&](u64 signature) { return d.signatures_.contains(signature) && d.read_entry(d.signatures_.at(signature), &of); };
                        bool read = type.kind == Val::kRef ? d.read_entry(type.u | bit, &of) : elsewhere(type.u);
                        // (Kept once, in a unit of its own: this one only leads there.)
                        if (const Val there = read ? d.attribute(of, aSignature) : Val{}; there.kind == Val::kRef) read = d.read_entry(there.u, &of);
                        if (read && kind_of(of.tag) < DebugType::kTypedef && d.attribute(of, kAtName).kind == Val::kNothing)
                            t.kind = kind_of(of.tag), t.size = d.attribute(of, kAtByteSize).u, t.entry = of.at;
                    }
                    d.types_.push_back(std::move(t));
                } else {
                    ++d.types_[it->second].copies;
                }
                d.type_entries_.emplace_back(at | bit, it->second);
            }
            if (!e->children) continue;
            in.push_back(scope);
            const bool space = tag == tNamespace || tag == tModule;
            if (space || function || kind != DebugType::kOther) {
                Scope s;
                s.parent = in_scope, s.bare = called, s.function = has_code;
                if (space && called.empty()) s.bare = "(anonymous namespace)";
                s.hash = mix(in_scope == ~0u ? 0 : scopes[in_scope].hash, std::hash<std::string_view>{}(s.bare));
                scope = static_cast<u32>(scopes.size());
                scopes.push_back(std::move(s));
            }
        }
    }
};

std::shared_ptr<const DebugInfo> DebugInfo::read(std::shared_ptr<const BinFile> f, std::stop_token stop, std::string* why, const DebugSplit& dwo) {
    if (!has(*f)) return *why = "it has no debug information (built without -g, or it was stripped)", nullptr;
    std::shared_ptr<DebugInfo> d(new DebugInfo);
    d->file_ = std::move(f);
    d->load(stop, dwo);
    if (d->units_.empty()) {
        const auto info = std::ranges::find_if(d->sections_, [](const DebugSection& s) { return s.name == "debug_info"; });
        return *why = info == d->sections_.end() || !info->size ? "its debug information is packed in a way blit does not read (zstd): objcopy --decompress-debug-sections unpacks it" : "its debug information is damaged, or of a version blit does not read (DWARF 2 to 5 are)", nullptr;
    }
    return d;
}

// The units' headers and own entries. `named`: the program's, when they are
// read again with their .dwo files'.
void DebugInfo::units(const std::vector<Head>& named) {
    heads_.clear(), units_.clear(), signatures_.clear();
    std::unordered_map<u64, u32> by_lines;  // (a source file's line table to its unit)
    for (const bool types : {false, true}) {
        Cursor c{types ? r_.s.types : r_.s.info, 0, r_.little};
        Head h;
        for (bool fine = false; r_.next_unit(c, types, &h, &fine);) {
            if (!fine) continue;
            DebugUnit u;
            const u32 of = join_ ? join_->place(&h, named) : ~0u;
            // (A .dwo looked at alone: with no word of where its strings start.)
            if (alone_) h.split_part = true, h.str_offsets_base = h.version >= 5 ? 8 : 0, h.rnglists_base = h.dwarf64 ? 20 : 12, h.rnglists_base_set = true;
            r_.own_entry(h, &u.code);
            u.at = h.offset, u.size = h.end - h.offset;
            u.version = h.version, u.types = h.is_type();
            u.dir = h.comp_dir, u.producer = h.producer, u.language = dwarf_language(h.language), u.split = h.split;
            u.name = plain_path(h.comp_dir, h.name);
            u.owner = static_cast<u32>(units_.size());
            u.joined = of != ~0u;
            if (u.types) signatures_.emplace(h.signature, h.type_die | (types ? kInTypes : 0));
            else if (h.stmt_list != kNone && !u.joined) by_lines.try_emplace(h.stmt_list, u.owner);
            if (u.name.empty()) u.name = u.types ? "(types)" : h.type == 3 ? "(entries several files share)" : !u.split.empty() ? u.split : "(no name)";
            if (u.joined && !u.types) {
                // (The file's own, said by its .dwo; its code by the program.)
                DebugUnit& own = units_[of];
                own.name = u.name, own.producer = u.producer, own.language = u.language, u.owner = of, u.code.clear();
            } else if (u.joined) {
                u.owner = of;
            } else if (u.code.empty() && h.stmt_list != kNone && !u.types) {
                // (No ranges said: from its line table.)
                u64 lo = kNone;
                r_.read_lines(h, nullptr, [&](const LineRow& r) {
                    lo = std::min(lo, r.addr);
                    if (!(r.flags & LineRow::kEnd)) return;
                    if (r.addr > lo) u.code.emplace_back(lo, r.addr);
                    lo = kNone;
                });
            }
            std::erase_if(u.code, [&](const auto& x) { return section_of(x.first, nullptr) == ~0u; });  // (what the linker dropped)
            for (const auto& [lo, hi] : u.code) u.code_size += hi - lo;
            heads_.push_back(h);
            units_.push_back(std::move(u));
        }
    }
    // (A type kept once is counted with the file whose line table it uses.)
    for (size_t i = 0; i < units_.size(); ++i)
        if (const auto it = by_lines.find(heads_[i].stmt_list); units_[i].types && !units_[i].joined && it != by_lines.end()) units_[i].owner = it->second;
}

void DebugInfo::load(std::stop_token stop, const DebugSplit& dwo) {
    const BinFile& f = *file_;
    r_.little = f.elf ? f.elf->little() : f.code.little;
    // An object's sections given addresses of their own, one after another.
    const auto loaded = [](const BinSection& s) { return s.loaded && s.size; };
    laid_ = f.kind == "object" && std::ranges::all_of(f.sections, [&](const BinSection& s) { return !s.loaded || !s.addr; });
    u64 at = 0x1000;
    for (const BinSection& s : f.sections) {
        base_.push_back(laid_ && s.loaded ? at : s.addr);
        if (laid_ && loaded(s)) at = (at + s.size + 31) / 16 * 16;
    }
    // The sections, an object's with the linker's numbers written in; those
    // of one name (an object's for each type) as one.
    std::vector<BinFix> fixes = f.fixes ? f.fixes() : std::vector<BinFix>{};
    std::ranges::stable_sort(fixes, {}, &BinFix::section);
    std::unordered_map<std::string, std::string_view> bytes;
    std::unordered_map<std::string, std::vector<u32>> named;
    std::vector<std::string> order;
    for (u32 i = 0; i < f.sections.size(); ++i) {
        const std::string n = debug_section(f.sections[i].name);
        if (n.empty() || !f.sections[i].size) continue;
        if (named[n].empty()) order.push_back(n);
        named[n].push_back(i);
    }
    for (const std::string& n : order) {
        const std::vector<u32>& in = named[n];
        const auto fixed = [&](u32 i) { return std::ranges::binary_search(fixes, i, {}, &BinFix::section); };
        if (in.size() == 1 && !fixed(in[0])) {
            bytes[n] = f.sections[in[0]].bytes;
            continue;
        }
        auto own = std::make_unique<std::string>();
        for (const u32 i : in) {
            const size_t from = own->size();
            *own += f.sections[i].bytes;
            for (const BinFix& x : std::ranges::equal_range(fixes, i, {}, &BinFix::section)) {
                if (from + x.at >= own->size()) continue;
                const u64 value = x.value + (x.target < f.sections.size() && f.sections[x.target].loaded ? base_[x.target] : 0);
                size_t p = from + x.at, count = x.bytes;
                if (!count) {
                    while (p + count < own->size() && static_cast<u8>((*own)[p + count]) & 0x80) ++count;
                    ++count;
                }
                if (count > own->size() - p) continue;
                const u32 each = x.bytes ? 8 : 7;
                const auto digit = [&](size_t k) { return p + (r_.little || !x.bytes ? k : count - 1 - k); };
                u64 was = 0;
                for (size_t k = 0; k < count && k * each < 64; ++k) was |= u64{static_cast<u8>(static_cast<u8>((*own)[digit(k)]) & (x.bytes ? 0xff : 0x7f))} << (k * each);
                const u64 now = x.how == BinFix::kSet ? value : x.how == BinFix::kAdd ? was + value : was - value;
                for (size_t k = 0; k < count; ++k) {
                    const u64 v = k * each < 64 ? now >> (k * each) : 0;
                    (*own)[digit(k)] = static_cast<char>(x.bytes ? v & 0xff : (v & 0x7f) | (k + 1 < count ? 0x80 : 0));
                }
            }
        }
        bytes[n] = *own;
        held_.push_back(std::move(own));
    }
    r_.s = {bytes["debug_info"], bytes["debug_types"], bytes["debug_abbrev"], bytes["debug_str"], bytes["debug_line"], bytes["debug_line_str"], bytes["debug_str_offsets"], bytes["debug_addr"], bytes["debug_ranges"], bytes["debug_rnglists"], bytes["debug_loc"], bytes["debug_loclists"]};

    // The units; then all of them again with those of their .dwo files,
    // where the program has but a few words of each.
    alone_ = std::ranges::any_of(f.sections, [](const BinSection& s) { return s.name == ".debug_info.dwo"; });
    units();
    if (dwo && !alone_) {
        auto join = std::make_unique<DebugJoin>(r_.s);
        bool any = false;
        for (u32 i = 0; i < units_.size() && !stop.stop_requested(); ++i) {
            DebugUnit& u = units_[i];
            if (u.split.empty() || u.types) continue;
            const std::shared_ptr<const BinFile> apart = dwo(u.dir, u.split);
            if (apart && join->add(*apart, i, r_.little)) any = true;
            else u.missing = true;
        }
        if (any) {
            std::vector<bool> missing;
            for (const DebugUnit& u : units_) missing.push_back(u.missing);
            const std::vector<Head> before = heads_;
            join_ = std::move(join), r_.s = join_->sections();
            units(before);
            for (size_t i = 0; i < units_.size() && i < missing.size() && heads_[i].offset == before[i].offset && heads_[i].in_types == before[i].in_types; ++i) units_[i].missing = missing[i];
        }
    }

    DebugUses uses;
    Walk walk(*this, uses);
    DebugUses not_ours;  // (the .dwo files' sections: no part of this file's size)
    for (u32 i = 0; i < units_.size() && !stop.stop_requested(); ++i) walk.uses = units_[i].joined ? &not_ours : &uses, walk.unit(i);
    if (stop.stop_requested()) return;

    // (One that several files have, kept once: GNU ld has each say where it is.)
    std::unordered_set<u64> kept;
    std::erase_if(functions_, [&](const DebugFunction& x) { return !kept.insert(mix(x.addr, std::hash<std::string>{}(x.name))).second; });

    // Whose each address is.
    for (u32 i = 0; i < units_.size(); ++i)
        for (const auto& [lo, hi] : units_[i].code) spans_.push_back({lo, hi, i});
    for (const DebugVariable& v : variables_)
        if (const u64 n = v.thread ? 0 : size_of(v.entry); n) spans_.push_back({v.addr, v.addr + n, v.unit});
    std::ranges::stable_sort(spans_, {}, &Span::lo);
    std::vector<Span> apart;
    for (Span s : spans_) {
        if (!apart.empty()) s.lo = std::max(s.lo, apart.back().hi);
        if (s.lo < s.hi) apart.push_back(s);
    }
    spans_ = std::move(apart);

    // Who added what.
    DebugShare share{r_, uses, heads_, units_, [this](u64 a) { return unit_at(a); }, f.elf ? f.elf->address_size() : f.code.wide ? 8u : 4u};
    if (bytes.contains("debug_macro")) debug_macros(share, bytes["debug_macro"]);
    for (const std::string& n : order) {
        const std::vector<DebugSpan> all = debug_spans(share, n, bytes[n], 0);
        u64 from = 0;
        size_t k = 0;
        for (const u32 i : named[n]) {
            DebugSection s;
            s.section = i, s.name = f.sections[i].name, s.part = part_of(n);
            s.size = f.sections[i].bytes.size(), s.stored = f.sections[i].size;
            for (u64 to = from + s.size, p = from; p < to; ) {
                while (k < all.size() && all[k].at + all[k].size <= p) ++k;
                if (k >= all.size()) break;
                const u64 end = std::min(to, all[k].at + all[k].size);
                const u32 unit = alone_ && !units_.empty() && all[k].unit >= units_.size() ? 0 : all[k].unit;  // (a .dwo is all one source file's)
                s.spans.push_back({p - from, end - p, unit});
                (unit == DebugSpan::kShared ? shared_ : unit == DebugSpan::kNobody ? nobody_ : units_[unit].bytes)[static_cast<size_t>(s.part)] += end - p;
                p = end;
            }
            from += s.size;
            sections_.push_back(std::move(s));
        }
    }
}

// ---------------------------------------------------------------- addresses

u32 DebugInfo::unit_at(u64 addr, u64* end) const {
    auto it = std::ranges::upper_bound(spans_, addr, {}, &Span::lo);
    if (end) *end = it == spans_.end() ? ~0ull : it->lo;
    if (it == spans_.begin() || addr >= (--it)->hi) return ~0u;
    if (end) *end = it->hi;
    return it->unit;
}

u32 DebugInfo::section_of(u64 addr, u64* own) const {
    for (u32 i = 0; i < base_.size(); ++i) {
        const BinSection& s = file_->sections[i];
        if (!s.loaded || addr < base_[i] || addr - base_[i] >= s.size) continue;
        if (own) *own = addr - base_[i] + s.addr;
        return i;
    }
    return ~0u;
}

u64 DebugInfo::address_in(u32 section, u64 own) const { return section < base_.size() ? own - file_->sections[section].addr + base_[section] : own; }

std::string DebugInfo::place(u64 addr) const {
    if (!laid_) return hex_u64(addr, 8);
    u64 own = 0;
    const u32 i = section_of(addr, &own);
    return i == ~0u ? hex_u64(addr, 8) : file_->sections[i].name + " + " + hex_u64(own);
}

// ---------------------------------------------------------------- what one of them holds

std::string DebugInfo::path(u32 unit, u32 file) const {
    if (unit >= heads_.size()) return {};
    const Head& h = heads_[unit];
    if (!file && h.version < 5) return {};
    const auto [it, fresh] = files_.try_emplace(unit);
    if (fresh) {
        r_.read_lines(h, &it->second, {});
        for (std::string& p : it->second) p = plain_path({}, p);
    }
    return file < it->second.size() ? it->second[file] : std::string();
}

const DebugType* DebugInfo::named(u64 entry) const {
    const auto it = std::ranges::lower_bound(type_entries_, entry, {}, &std::pair<u64, u32>::first);
    return it != type_entries_.end() && it->first == entry ? &types_[it->second] : nullptr;
}

std::string DebugInfo::spell(u64 type, std::string inner, u32 deep) const {
    const auto after = [&](const std::string& name) { return inner.empty() || inner[0] == '[' ? name + inner : name + " " + inner; };
    Entry e;
    if (deep > kDeep) return after("\xE2\x80\xA6");
    if (type == kNone) return after("void");
    if (const DebugType* t = named(type)) return after(t->name);
    if (!read_entry(type, &e)) return after("?");
    const Val of = attribute(e, aType);
    const u64 target = of.kind == Val::kRef ? of.u : kNone;
    const auto qualified = [&](const char* word) {
        Entry t;
        const bool read = target != kNone && read_entry(target, &t);
        // (An array's is its elements'; said of both, once.)
        if (Entry one; read && t.tag == tArray)
            if (const Val each = attribute(t, aType); each.kind == Val::kRef && read_entry(each.u, &one) && one.tag == e.tag) return spell(target, inner, deep + 1);
        const bool pointer = read && (t.tag == tPointer || t.tag == tReference || t.tag == tRvalue || t.tag == tPtrToMember);
        return pointer ? spell(target, word + (inner.empty() ? "" : " " + inner), deep + 1) : std::string(word) + " " + spell(target, inner, deep + 1);
    };
    switch (e.tag) {
    case tPointer: return spell(target, "*" + inner, deep + 1);
    case tReference: return spell(target, "&" + inner, deep + 1);
    case tRvalue: return spell(target, "&&" + inner, deep + 1);
    case tConst: return qualified("const");
    case tVolatile: return qualified("volatile");
    case tRestrict: return qualified("restrict");
    case tAtomic: return qualified("_Atomic");
    case tPtrToMember: {
        const Val in = attribute(e, aContaining);
        return spell(target, (in.kind == Val::kRef ? spell(in.u, {}, deep + 1) : "?") + "::*" + inner, deep + 1);
    }
    case tArray: {
        if (!inner.empty() && inner[0] != '[') inner = "(" + inner + ")";
        std::string room;
        Entry k;
        for (u64 at = e.next; e.children && read_entry(at, &k) && k.tag; at = k.next) {
            if (k.tag != tSubrange) continue;
            const Val n = attribute(k, aCount), top = attribute(k, aUpperBound);
            room += "[" + (n.constant() ? std::to_string(n.u) : top.constant() && top.u + 1 ? std::to_string(top.u + 1) : std::string()) + "]";
        }
        return spell(target, inner + (room.empty() ? "[]" : room), deep + 1);
    }
    case tSubroutine: {
        std::string takes;
        Entry k;
        for (u64 at = e.next; e.children && read_entry(at, &k) && k.tag; at = k.next) {
            if (k.children) break;
            if (k.tag != tParameter && k.tag != tUnspecified) continue;
            const Val v = attribute(k, aType);
            takes += (takes.empty() ? "" : ", ") + (k.tag == tUnspecified ? "..." : spell(v.kind == Val::kRef ? v.u : kNone, {}, deep + 1));
        }
        return spell(target, (inner.empty() ? "" : "(" + inner + ")") + "(" + takes + ")", deep + 1);
    }
    default: break;
    }
    if (const Val s = attribute(e, aSignature); s.kind == Val::kRef && s.u != type) return spell(s.u, inner, deep + 1);
    if (std::string n = string(e, kAtName); !n.empty()) return after(n);
    if (e.tag == tSubrange && target != kNone) return spell(target, inner, deep + 1);
    const DebugType::Kind k = kind_of(e.tag);
    return after(k == DebugType::kOther ? "?" : debug_kind(k) + std::string(" {\xE2\x80\xA6}"));
}

std::string DebugInfo::type_of(u64 entry) const {
    Entry e;
    if (!read_entry(entry, &e)) return {};
    const Val t = attribute(e, aType);
    return spell(t.kind == Val::kRef ? t.u : kNone, {}, 0);
}

u64 DebugInfo::bytes_of_type(u64 type, u32 deep) const {
    Entry e;
    if (deep > kDeep || type == kNone || !read_entry(type, &e)) return 0;
    if (const Val n = attribute(e, kAtByteSize); n.constant()) return n.u;
    const Val of = attribute(e, aType);
    const u64 target = of.kind == Val::kRef ? of.u : kNone;
    switch (e.tag) {
    case tPointer: case tReference: case tRvalue: case tPtrToMember: return heads_[e.unit].addr_size;
    case tArray: {
        u64 n = bytes_of_type(target, deep + 1);
        Entry k;
        for (u64 at = e.next; e.children && read_entry(at, &k) && k.tag; at = k.next) {
            if (k.tag != tSubrange) continue;
            const Val count = attribute(k, aCount), top = attribute(k, aUpperBound);
            n *= count.constant() ? count.u : top.constant() ? top.u + 1 : 0;
        }
        return n;
    }
    default: break;
    }
    if (const Val s = attribute(e, aSignature); s.kind == Val::kRef && s.u != type) return bytes_of_type(s.u, deep + 1);
    if (const DebugType* t = named(type); t && t->declared)  // (described elsewhere)
        for (const DebugType& d : types_)
            if (!d.declared && d.kind < DebugType::kTypedef && d.name == t->name) return d.size;
    return bytes_of_type(target, deep + 1);
}

u64 DebugInfo::past(const Entry& e) const {
    if (!e.children) return e.next;
    if (const Val next = attribute(e, aSibling); next.kind == Val::kRef && next.u > e.at) return next.u;
    u64 at = e.next;
    Entry in;
    for (u32 depth = 1; depth && read_entry(at, &in); at = in.next) depth += !in.tag ? ~0u : in.children ? 1u : 0u;
    return at;
}

u64 DebugInfo::align_of_type(u64 type, u32 deep) const {
    Entry e;
    if (deep > kDeep || type == kNone || !read_entry(type, &e)) return 1;
    u64 most = 1;
    if (const Val n = attribute(e, aAlignment); n.constant()) most = std::max<u64>(1, n.u);
    if (e.tag == tStruct || e.tag == tClass || e.tag == tUnion) {
        if (const DebugType* t = named(type); t && t->declared) {  // (described elsewhere)
            for (const DebugType& d : types_)
                if (!d.declared && d.kind < DebugType::kEnum && d.name == t->name) return align_of_type(d.entry, deep + 1);
            return most;
        }
        Entry k;
        for (u64 at = e.next; e.children && read_entry(at, &k) && k.tag; at = past(k)) {
            if ((k.tag != tMember && k.tag != tInheritance) || attribute(k, aExternal).u || attribute(k, aDeclaration).u) continue;
            if (const Val own = attribute(k, aAlignment); own.constant()) most = std::max(most, own.u);
            const Val of = attribute(k, aType);
            most = std::max(most, align_of_type(of.kind == Val::kRef ? of.u : kNone, deep + 1));
        }
        return most;
    }
    const bool whole = e.tag == tBase || e.tag == tEnum || e.tag == tPointer || e.tag == tReference || e.tag == tRvalue || e.tag == tPtrToMember;
    if (whole) return std::max(most, std::min<u64>(std::max<u64>(1, bytes_of_type(type, 0)), 16));
    const Val of = attribute(e, aType);
    return std::max(most, align_of_type(of.kind == Val::kRef ? of.u : kNone, deep + 1));
}

u64 DebugInfo::align_of(const DebugType& t) const { return align_of_type(t.entry, 0); }

u64 DebugInfo::size_of(u64 entry) const {
    Entry e;
    if (!read_entry(entry, &e)) return 0;
    const Val t = attribute(e, aType);
    return bytes_of_type(t.kind == Val::kRef ? t.u : kNone, 0);
}

const DebugType* DebugInfo::type_at(u64 entry) const {
    for (u32 hop = 0; hop < kDeep; ++hop) {
        const DebugType* const t = named(entry);
        if (t && !t->declared && t->kind < DebugType::kTypedef) return t;
        if (t && t->declared)
            for (const DebugType& d : types_)
                if (!d.declared && d.kind < DebugType::kTypedef && d.name == t->name) return &d;
        Entry e;
        if (!read_entry(entry, &e)) return nullptr;
        Val next = attribute(e, aSignature);
        if (next.kind != Val::kRef) next = attribute(e, aType);
        if (next.kind != Val::kRef) return nullptr;
        entry = next.u;
    }
    return nullptr;
}

std::string DebugInfo::where(const DebugVariable& v) const { return v.thread ? "each thread's storage + " + std::to_string(v.addr) : place(v.addr); }

std::vector<DebugMember> DebugInfo::members(const DebugType& t, u32 deep) const {
    std::vector<DebugMember> out;
    Entry e;
    if (!read_entry(t.entry, &e)) return out;
    if (e.tag == tTypedef || e.tag == tTemplateAlias) {
        out.push_back({DebugMember::kMember, {}, type_of(t.entry), 0, size_of(t.entry), 0, 0, attribute(e, aType).u, 0, 0});
        return out;
    }
    // (An enum of several kinds of things, Rust's or Ada's: each kind's
    // members in turn, over one another.)
    const auto within = [&](const auto& self, const Entry& in, const std::string& front, u32 parts) -> void {
        Entry k;
        for (u64 at = in.next; in.children && read_entry(at, &k) && k.tag;) {
            DebugMember m;
            m.name = front + string(k, kAtName);
            const Val type = attribute(k, aType), place = attribute(k, aMemberAt);
            m.of = type.kind == Val::kRef ? type.u : 0;
            m.line = small(attribute(k, aDeclLine).u), m.file = small(attribute(k, aDeclFile).u);
            if (place.constant()) m.at = place.u;
            else if (place.kind == Val::kBlock) {  // (before DWARF 4: an operation that adds it)
                Cursor c{place.str, 0, r_.little};
                if (const u64 op = c.u(1); op == 0x23 || op == 0x10) m.at = c.uleb();
            }
            const auto typed = [&] {
                m.type = spell(m.of ? m.of : kNone, {}, 0);
                m.size = bytes_of_type(m.of ? m.of : kNone, 0);
            };
            if (k.tag == tEnumerator) {
                m.kind = DebugMember::kEnumerator, m.at = attribute(k, aConstValue).u;
                out.push_back(m);
            } else if (k.tag == tInheritance) {
                m.kind = DebugMember::kBase, typed();
                if (attribute(k, aVirtuality).u) {
                    // (Where to read how far it is: what the object starts with, so many bytes back.)
                    m.shared = true;
                    Cursor c{place.kind == Val::kBlock ? place.str : std::string_view(), 0, r_.little};
                    for (u64 op = c.u(1); c.ok && !m.back; op = c.u(1)) m.back = op == 0x10 ? c.uleb() : op == 0x08 ? c.u(1) : op >= 0x30 && op < 0x50 ? op - 0x30 : 0;
                }
                out.push_back(m);
            } else if (k.tag == tVariable || (k.tag == tMember && (attribute(k, aExternal).u || attribute(k, aDeclaration).u))) {
                m.kind = DebugMember::kStatic, typed();
                if (!attribute(k, aArtificial).u) out.push_back(m);  // (else the compiler's own: clang's word of where the vtable is)
            } else if (k.tag == tMember) {
                typed();
                if (const Val bits = attribute(k, aBitSize); bits.constant()) {
                    m.bits = small(bits.u);
                    const Val from = attribute(k, aDataBitOffset), old = attribute(k, aBitOffset);
                    u64 bit = m.at * 8 + from.u;
                    if (from.kind == Val::kNothing && old.constant()) {
                        // (Before DWARF 4: counted from the highest bit of the whole it is in.)
                        const Val whole = attribute(k, kAtByteSize);
                        const u64 n = whole.constant() ? whole.u : m.size;
                        bit = r_.little ? m.at * 8 + n * 8 - old.u - bits.u : m.at * 8 + old.u;
                    }
                    m.at = bit / 8, m.bit = static_cast<u32>(bit % 8);
                }
                out.push_back(m);
            } else if ((k.tag == tVariantPart || k.tag == tVariant) && parts < 4) {
                self(self, k, front, parts + 1);
            }
            at = past(k);
        }
    };
    within(within, e, {}, 0);
    if (t.kind != DebugType::kStruct && t.kind != DebugType::kClass) return out;
    // The room between them, and after the last.
    std::vector<DebugMember> placed, rest;
    for (DebugMember& m : out) (m.kind == DebugMember::kStatic ? rest : placed).push_back(std::move(m));
    std::ranges::stable_sort(placed, [](const DebugMember& a, const DebugMember& b) { return a.at != b.at ? a.at < b.at : a.bit < b.bit; });
    out.clear();
    u64 end = 0;  // (in bits)
    const auto hole = [&](u64 to) {
        if (to <= end || placed.empty()) return;
        DebugMember h;
        h.kind = DebugMember::kHole, h.at = end / 8, h.bit = static_cast<u32>(end % 8);
        if ((to - end) % 8 || h.bit) h.bits = static_cast<u32>(to - end);
        h.size = (to - end) / 8;
        out.push_back(h);
    };
    for (DebugMember& m : placed) {
        const u64 from = m.at * 8 + m.bit;
        // (Members may start in the room at a base's end: that is a hole then.)
        if (from < end && !out.empty() && out.back().kind == DebugMember::kBase && deep < 8)
            if (const DebugType* const base = type_at(out.back().of)) {
                const std::vector<DebugMember> in = members(*base, deep + 1);
                for (size_t i = in.size(); i--;)
                    if (in[i].kind != DebugMember::kStatic) {
                        if (in[i].kind == DebugMember::kHole) end = out.back().at * 8 + in[i].at * 8 + in[i].bit;
                        break;
                    }
                hole(from);
            }
        hole(from);
        // (A base with nothing in it is said to have a byte: the next is where it is.)
        end = std::max(end, from + (m.bits ? m.bits : m.kind == DebugMember::kBase && m.size == 1 ? 0 : m.size * 8));
        out.push_back(std::move(m));
    }
    if (end) hole(t.size * 8);  // (else it has nothing: its one byte is so that it has a place)
    for (DebugMember& m : rest) out.push_back(std::move(m));
    return out;
}

std::vector<DebugMethod> DebugInfo::methods(const DebugType& t) const {
    std::vector<DebugMethod> out;
    Entry e;
    if (!read_entry(t.entry, &e) || !e.children) return out;
    Entry k;
    for (u64 at = e.next; read_entry(at, &k) && k.tag;) {
        if (k.tag == kTagSubprogram) {
            DebugMethod m;
            m.name = string(k, kAtName), m.linkage = string(k, kAtLinkageName);
            u32 unit = k.unit;
            m.file = small(attribute(k, aDeclFile, &unit).u), m.line = small(attribute(k, aDeclLine).u);
            const u64 how = attribute(k, aVirtuality).u;
            m.overrides = how, m.pure = how == 2;
            if (const Val slot = attribute(k, aVtableElem); slot.constant()) m.slot = slot.u;
            else if (slot.kind == Val::kBlock) {
                Cursor c{slot.str, 0, r_.little};
                if (const u64 op = c.u(1); op == 0x10) m.slot = c.uleb();
                else if (op >= 0x30 && op < 0x50) m.slot = op - 0x30;
                else if (op == 0x08) m.slot = c.u(1);
            }
            out.push_back(std::move(m));
        }
        at = k.next;
        if (!k.children) continue;
        if (const Val next = attribute(k, aSibling); next.kind == Val::kRef && next.u > k.at) {
            at = next.u;
            continue;
        }
        Entry in_it;
        for (u32 depth = 1; depth && read_entry(at, &in_it); at = in_it.next) depth += !in_it.tag ? ~0u : in_it.children ? 1u : 0u;
    }
    return out;
}

namespace {
// Where a place's first operation says a register and a distance, and what
// is there is the variable or what it is worked out from.
void from_register(DebugLocal::Place* p, std::string_view expr, bool little) {
    Cursor c{expr, 0, little};
    const u64 op = c.u(1);
    const bool any = op == 0x92;
    if (!any && (op < 0x70 || op >= 0x90)) return;
    const u64 reg = any ? c.uleb() : op - 0x70;
    const i64 from = c.sleb();
    if (!c.ok || (c.left() && c.u(1) != 0x06)) return;
    // (Read from there, and that is its value: the same as being there.)
    p->base = static_cast<u32>(reg), p->from = from, p->itself = !c.left() || (c.left() == 1 && c.u(1) == 0x9f);
}
}  // namespace

std::vector<DebugLocal::Place> DebugInfo::places(const Entry& e, u32 name) const {
    std::vector<DebugLocal::Place> out;
    u32 unit = e.unit;
    const Val v = attribute(e, name, &unit);
    const Head& h = heads_[unit];
    const u16 machine = file_->code.machine;
    if (v.kind == Val::kBlock) {
        out.push_back({0, 0, true, dwarf_where(r_, h, v.str, machine, [this](u64 at) { return place(at); })});
        from_register(&out.back(), v.str, r_.little);
    } else if (v.kind != Val::kNothing) {
        std::vector<LocEntry> list;
        r_.loc_list(h, v, &list);
        for (const LocEntry& l : list) {
            out.push_back({l.lo, l.hi, l.always, dwarf_where(r_, h, l.expr, machine, [this](u64 at) { return place(at); })});
            from_register(&out.back(), l.expr, r_.little);
        }
    }
    return out;
}

std::string DebugInfo::frame(const DebugFunction& f) const {
    Entry e;
    if (!read_entry(f.entry, &e)) return {};
    const std::vector<DebugLocal::Place> p = places(e, aFrameBase);
    std::string where = p.empty() ? std::string() : p[0].where;
    if (where.starts_with('[') && where.ends_with(']')) where = where.substr(1, where.size() - 2);
    return where;
}

std::vector<DebugLocal> DebugInfo::locals(const DebugFunction& f) const {
    std::vector<DebugLocal> out;
    Entry e;
    if (!read_entry(f.entry, &e) || !e.children) return out;
    std::vector<u32> depths{0};  // (what each open entry's own are shown at)
    for (u64 at = e.next; !depths.empty() && out.size() < 20'000;) {
        Entry k;
        if (!read_entry(at, &k)) break;
        at = k.next;
        if (!k.tag) {
            depths.pop_back();
            continue;
        }
        u32 deeper = ~0u;  // (~0: what it holds is not shown)
        DebugLocal l;
        l.depth = depths.back();
        if ((k.tag == tParameter || k.tag == tVariable) && l.depth != ~0u) {
            l.kind = k.tag == tParameter ? DebugLocal::kParameter : DebugLocal::kVariable;
            l.name = string(k, kAtName), l.line = small(attribute(k, aDeclLine).u);
            l.type = type_of(k.at);
            l.places = places(k, kAtLocation);
            if (const Val v = attribute(k, aConstValue); l.places.empty() && v.kind != Val::kNothing) {
                l.kind = DebugLocal::kConstant;
                const std::string words = v.kind == Val::kSigned ? std::to_string(v.s) : v.constant() ? std::to_string(v.u) : v.kind == Val::kBlock ? std::to_string(v.str.size()) + " bytes" : std::string(r_.string(heads_[k.unit], v));
                l.places.push_back({0, 0, true, "always " + words});
            }
            if (!l.name.empty()) out.push_back(std::move(l));
        } else if (k.tag == kTagInlined && l.depth != ~0u) {
            l.kind = DebugLocal::kInlined;
            const Val of = attribute(k, kAtAbstractOrigin);
            l.name = of.kind == Val::kRef ? function_name(of.u) : std::string();
            l.line = small(attribute(k, kAtCallLine).u);
            std::vector<std::pair<u64, u64>> code;
            const auto own = [&](u32 name) {
                const auto it = std::ranges::find(k.attributes, name, &std::pair<u32, Val>::first);
                return it == k.attributes.end() ? Val{} : it->second;
            };
            r_.pc_ranges(heads_[k.unit], own(kAtLowPc), own(kAtHighPc), own(kAtRanges), &code);
            for (const auto& [lo, hi] : code) l.places.push_back({lo, hi, false, {}});
            out.push_back(std::move(l));
            deeper = depths.back() + 1;
        } else if (k.tag == tBlock && l.depth != ~0u) {
            deeper = depths.back();
        }
        if (k.children) depths.push_back(deeper);
    }
    return out;
}

std::vector<DebugLine> DebugInfo::lines(u32 unit) const {
    std::vector<DebugLine> out;
    if (unit >= heads_.size()) return out;
    size_t first = 0;
    r_.read_lines(heads_[unit], nullptr, [&](const LineRow& r) {
        if (out.size() > first) out.back().size = r.addr > out.back().row.addr ? r.addr - out.back().row.addr : 0;
        out.push_back({r, 0});
        if (!(r.flags & LineRow::kEnd)) return;
        if (section_of(out[first].row.addr, nullptr) == ~0u) out.resize(first);  // (what the linker dropped)
        first = out.size();
    });
    return out;
}

// ---------------------------------------------------------------- apart from the program

std::vector<std::string> debug_files_of(const std::string& path, const BinFile& f) {
    std::vector<std::string> out;
    if (path.empty() || f.id.empty()) return out;
    const std::string dir(path_dir(path)), base(path_base(path));
    out.push_back(path + ".dSYM/Contents/Resources/DWARF/" + base);
    out.push_back(path + ".debug");
    out.push_back((dir.empty() ? "" : dir + "/") + ".debug/" + base + ".debug");
    if (f.id.size() > 2 && f.id.find('-') == std::string::npos) out.push_back("/usr/lib/debug/.build-id/" + f.id.substr(0, 2) + "/" + f.id.substr(2) + ".debug");
    return out;
}

}  // namespace blit
