#include "debugsplit.hpp"

#include <algorithm>

namespace blit {

using namespace dwarf;

namespace {

// A number in place, `by` more.
void shift(std::string* s, u64 at, u32 bytes, u64 by, bool little) {
    if (at + bytes > s->size()) return;
    const auto digit = [&](u32 k) -> char& { return (*s)[static_cast<size_t>(at + (little ? k : bytes - 1 - k))]; };
    u64 v = 0;
    for (u32 k = 0; k < bytes; ++k) v |= u64{static_cast<u8>(digit(k))} << (8 * k);
    v += by;
    for (u32 k = 0; k < bytes; ++k) digit(k) = static_cast<char>(v >> (8 * k) & 0xff);
}

}  // namespace

std::string debug_section(std::string_view n) {
    if (const size_t comma = n.find(','); comma != std::string_view::npos) n.remove_prefix(comma + 1);
    for (const std::string_view mark : {".z", "__", "."})
        if (n.starts_with(mark) && n.substr(mark.size()).starts_with("debug_")) {
            n.remove_prefix(mark.size());
            break;
        }
    if (!n.starts_with("debug_")) return {};
    if (n.ends_with(".dwo")) n.remove_suffix(4);
    // (A Mach-O's names are of 16 letters at most.)
    if (n == "debug_str_offs") return "debug_str_offsets";
    return std::string(n);
}

DebugJoin::DebugJoin(const Sections& own) : own_(own) {
    const std::string_view from[] = {own.info, own.types, own.abbrev, own.str, own.str_offsets, own.line, own.loc, own.loclists, own.rnglists};
    static_assert(std::size(from) == kKinds);
    for (u32 k = 0; k < kKinds; ++k) all_[k] = from[k];
}

bool DebugJoin::add(const BinFile& dwo, u32 unit, bool little) {
    std::string own[kKinds];
    static constexpr const char* kNames[] = {"debug_info", "debug_types", "debug_abbrev", "debug_str", "debug_str_offsets", "debug_line", "debug_loc", "debug_loclists", "debug_rnglists"};
    for (const BinSection& s : dwo.sections)
        for (u32 k = 0; k < kKinds; ++k)
            if (s.name.ends_with(".dwo") && debug_section(s.name) == kNames[k]) own[k] += s.bytes;
    if (own[kInfo].empty() || own[kAbbrev].empty()) return false;
    Part p;
    p.unit = unit;
    for (u32 k = 0; k < kKinds; ++k) p.from[k] = all_[k].size();

    // Where each unit's abbreviations are, and each string.
    Reader r;
    r.little = little;
    r.s.info = own[kInfo], r.s.types = own[kTypes];
    u16 version = 0;
    std::vector<std::pair<u64, u32>> abbrevs[2];  // (where, and of how many bytes)
    for (const bool types : {false, true}) {
        Cursor c{types ? r.s.types : r.s.info, 0, little};
        Head h;
        for (bool fine = false; r.next_unit(c, types, &h, &fine);)
            if (fine) version = h.version, abbrevs[types].emplace_back(h.offset + (h.dwarf64 ? 12 : 4) + (h.version >= 5 ? 4 : 2), h.dwarf64 ? 8 : 4);
    }
    for (const bool types : {false, true})
        for (const auto& [at, bytes] : abbrevs[types]) shift(&own[types ? kTypes : kInfo], at, bytes, p.from[kAbbrev], little);
    // (From DWARF 5 the strings' places have a header.)
    for (u64 at = version >= 5 ? 8 : 0; at + 4 <= own[kStrOffsets].size(); at += 4) shift(&own[kStrOffsets], at, 4, p.from[kStr], little);
    for (u32 k = 0; k < kKinds; ++k) all_[k] += own[k];
    parts_.push_back(p);
    return true;
}

Sections DebugJoin::sections() const {
    Sections s = own_;
    s.info = all_[kInfo], s.types = all_[kTypes], s.abbrev = all_[kAbbrev], s.str = all_[kStr], s.str_offsets = all_[kStrOffsets];
    s.line = all_[kLine], s.loc = all_[kLoc], s.loclists = all_[kLoclists], s.rnglists = all_[kRnglists];
    return s;
}

u32 DebugJoin::place(Head* h, const std::vector<Head>& named) const {
    const u32 k = h->in_types ? kTypes : kInfo;
    const auto after = std::ranges::partition_point(parts_, [&](const Part& p) { return p.from[k] <= h->offset; });
    if (after == parts_.begin()) return ~0u;
    const Part& p = *(after - 1);
    if (p.unit >= named.size()) return ~0u;
    const Head& from = named[p.unit];
    const u64 header = h->dwarf64 ? 20 : 12;
    h->str_offsets_base = p.from[kStrOffsets] + (h->version >= 5 ? 8 : 0);
    h->loclists_base = p.from[kLoclists] + header, h->rnglists_base = p.from[kRnglists] + header, h->rnglists_base_set = true;
    h->loc_base = h->version >= 5 ? p.from[kLoclists] : p.from[kLoc], h->ranges_base = from.split_ranges_base;
    h->addr_base = from.addr_base, h->low_pc = from.low_pc;
    h->split_part = true;
    // (Its files are in the program's own line table; a type's in the .dwo's.)
    h->stmt_list = h->is_type() ? p.from[kLine] : from.stmt_list;
    return p.unit;
}

}  // namespace blit
