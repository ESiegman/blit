// The regions' use read, and what is said of it (regionuse.hpp).
#include "regionuse.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <format>
#include <initializer_list>
#include <memory>

#include "buildscan.hpp"
#include "elf.hpp"
#include "embcheck.hpp"
#include "fsio.hpp"
#include "memmap.hpp"
#include "remote.hpp"
#include "sizemap.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// A region with no name of its own (sizemap.cpp names it by its address: a map that lists none).
bool guessed(const SizeRegion& r) { return r.name.starts_with("0x"); }

// Sections that are a heap or a stack: many scripts give them all that is
// left. And room kept ("reserved"), which has a region of just its size: an
// ESP32-S3's rtc_reserved_seg, 24 or 40 bytes of .rtc_reserved, is always full.
void keep_room(const SizeTree& t, RegionUse* u) {
    for (const SizeNode& n : t.nodes) {
        if (n.kind != SizeNode::kSection || n.addr < u->origin || n.addr - u->origin >= u->length) continue;
        const std::string name = str_lower(n.name);
        if (name.find("heap") != std::string::npos || name.find("stack") != std::string::npos || name.find("reserved") != std::string::npos) u->room += n.size;
    }
    u->room = std::min(u->room, u->used);
}

}  // namespace

std::vector<RegionUse> regions_of_map(const SizeTree& t) {
    std::vector<RegionUse> out;
    for (const SizeRegion& r : t.regions) {
        if (!r.length || guessed(r)) continue;
        RegionUse u;
        u.name = r.name, u.origin = r.origin, u.length = r.length, u.used = r.used, u.over = r.used > r.length ? r.used - r.length : 0;
        keep_room(t, &u);
        out.push_back(std::move(u));
    }
    return out;
}

std::vector<RegionUse> regions_of_script(const SizeTree& t, std::string_view script) {
    std::vector<RegionUse> out;
    for (const LdItem& it : ldscript_items(script)) {
        if (it.kind != 'r' || !it.known || !it.length_v) continue;
        RegionUse u;
        u.name = it.name, u.origin = it.origin_v, u.length = it.length_v, u.line = it.line + 1;
        out.push_back(std::move(u));
    }
    for (const SizeNode& n : t.nodes) {
        if ((n.kind != SizeNode::kSection && n.kind != SizeNode::kLoadCopy) || !n.size) continue;
        const auto u = std::ranges::find_if(out, [&](const RegionUse& r) { return n.addr >= r.origin && n.addr - r.origin < r.length; });
        if (u == out.end()) return {};  // (not the script it was linked with)
        u->used += n.size;
    }
    for (RegionUse& u : out) {
        u.over = u.used > u.length ? u.used - u.length : 0;
        keep_room(t, &u);
    }
    return out;
}

std::vector<RegionUse> regions_of_output(std::string_view log) {
    std::vector<RegionUse> out;
    auto of = [&](std::string_view name) -> RegionUse& {
        for (RegionUse& u : out)
            if (u.name == name) return u;
        RegionUse u;
        u.name = std::string(name);
        out.push_back(std::move(u));
        return out.back();
    };
    if (log.find("Memory region") != std::string_view::npos) {
        BuildScan scan("/");
        scan.feed(log);
        for (const BuildScan::SizeUsed& s : scan.outcome().sizes) {
            if (!s.total) continue;
            RegionUse& u = of(s.name);
            u.used = s.used, u.length = s.total, u.over = s.used > s.total ? s.used - s.total : 0;
            // (Full to its last byte is a heap or a stack given all that is left, as a script does: the map says how much, where there is one.)
            if (s.used == s.total) u.room = s.used;
        }
    }
    // GNU ld's "region `FLASH' overflowed by 312 bytes"; LLD's "section
    // '.text' will not fit in region 'FLASH': overflowed by 312 bytes", one
    // for each section past the end: the last is the farthest.
    static constexpr std::string_view kBy = "overflowed by ";
    for (size_t at = log.find(kBy); at != std::string_view::npos; at = log.find(kBy, at + 1)) {
        const size_t line = log.rfind('\n', at) + 1;  // (npos + 1: the first)
        const std::string_view before = log.substr(line, at - line);
        const size_t r = before.rfind("region ");
        if (r == std::string_view::npos || r + 8 >= before.size() || (before[r + 7] != '`' && before[r + 7] != '\'')) continue;
        const size_t end = before.find('\'', r + 8);
        if (end == std::string_view::npos) continue;
        u64 n = 0;
        size_t d = at + kBy.size();
        while (d < log.size() && log[d] >= '0' && log[d] <= '9' && n < (~u64{0} / 10 - 9)) n = n * 10 + static_cast<u64>(log[d++] - '0');
        RegionUse& u = of(before.substr(r + 8, end - r - 8));
        u.over = std::max(u.over, n);
    }
    return out;
}

std::vector<RegionUse> regions_joined(std::vector<RegionUse> map, const std::vector<RegionUse>& output) {
    for (const RegionUse& o : output) {
        const auto it = std::ranges::find(map, o.name, &RegionUse::name);
        if (it == map.end()) {
            map.push_back(o);
            continue;
        }
        if (!it->length) it->length = o.length;
        if (o.used > it->used) it->used = o.used, it->room = o.room;
        it->over = std::max(it->over, o.over);
    }
    for (RegionUse& u : map)
        if (u.over && u.length) u.used = std::max(u.used, u.length + u.over);
    return map;
}

std::vector<RegionWarning> region_warnings(const std::vector<RegionUse>& regions, int full) {
    std::vector<RegionWarning> out;
    for (const RegionUse& u : regions) {
        RegionWarning w;
        w.name = u.name, w.file = u.file, w.line = u.line;
        if (u.over) {
            w.text = u.name + " is too small by " + mem_words(u.over) + (u.length ? ": the program needs " + mem_words(u.length + u.over) + ", and it has " + mem_words(u.length) : "");
            out.push_back(std::move(w));
            continue;
        }
        const u64 filled = u.used - std::min(u.used, u.room);
        if (!full || !u.length || static_cast<double>(filled) * 100 < static_cast<double>(u.length) * full) continue;
        w.severity = 2;
        const u64 left = u.length - std::min(u.length, filled);
        w.text = std::format("{} is {}% full: {} left of {}", u.name, static_cast<int>(100.0 * static_cast<double>(filled) / static_cast<double>(u.length)), mem_words(left), mem_words(u.length)) +
                 (u.room ? " with the heap and the stack" : "");
        out.push_back(std::move(w));
    }
    std::ranges::stable_sort(out, {}, &RegionWarning::severity);
    return out;
}

namespace {

// A web page's source map ("app.js.map") is another kind of map.
bool linker_map(std::string_view name) {
    if (!name.ends_with(".map")) return false;
    const std::string_view stem = name.substr(0, name.size() - 4);
    return std::ranges::none_of(std::initializer_list<std::string_view>{".js", ".mjs", ".cjs", ".ts", ".css"}, [&](std::string_view e) { return stem.ends_with(e); });
}

}  // namespace

RegionRead regions_read(const std::string& root, const std::string& elf, std::string_view log, i64 since, std::stop_token stop) {
    RegionRead out;
    const std::vector<RegionUse> said = regions_of_output(log);
    std::vector<std::string> maps;
    const std::string program = path_in(root, elf);
    if (!program.empty()) {
        const std::string dir = parent_of(program), leaf(path_base(program));
        const std::string stem = leaf.substr(0, leaf.rfind('.'));
        for (const std::string& own : {stem + ".map", leaf + ".map"})  // (its own, by its name: not another program's beside it)
            if (maps.empty() && fs_kind(dir + "/" + own) == 1) maps.push_back(dir + "/" + own);
        if (maps.empty())
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir && linker_map(e.name)) maps.push_back(dir + "/" + e.name);
    }
    if (maps.empty() && !root.empty() && !is_remote(root))
        for (std::string& m : built_under(root, {".map"}, 5, 200))
            if (linker_map(m)) maps.push_back(std::move(m));
    const i64 from = is_remote(root) ? 0 : since * 1'000'000'000;  // (another machine's clock is its own)
    i64 when = -1;
    for (const std::string& m : maps)
        if (const i64 t = fs_stamp(m); t > when && t >= from) when = t, out.map = m;
    std::string text, why;
    SizeTree tree;
    // (The program made with it: which of its sections take no room where they are loaded from. One that did not link has none, and its regions' use is not known from the map.)
    std::shared_ptr<const Elf> made;
    std::string bytes;
    const std::string stem = out.map.substr(0, out.map.size() - std::min<size_t>(out.map.size(), 4));
    for (const std::string& p : {program, stem, stem + ".elf"})
        if (!made && !p.empty() && fs_kind(p) == 1 && fs_stamp(p) >= from && fs_read_whole(p, &bytes, &why, Elf::kMaxFile, stop)) made = Elf::read(std::move(bytes), &why);
    const bool read = !out.map.empty() && fs_read_whole(out.map, &text, &why, u64{256} << 20, stop) && size_from_map(text, made.get(), &tree, &why);
    if (!read) out.map.clear();
    else out.regions = regions_of_map(tree);
    // (No map: the program's own sections, in the script's regions.)
    if (!read && (!made || !size_from_elf(*made, &tree, &why))) tree = {};
    if (!made)
        for (RegionUse& u : out.regions) u.used = u.room = u.over = 0;
    const std::vector<std::string> scripts = root.empty() || is_remote(root) ? std::vector<std::string>() : files_under(root, {".ld", ".lds", ".ldscript", ".x"}, 5, 200);
    // (A map that lists no regions, as LLD's: the script's that has room for all that is in it.)
    if (made && out.regions.empty() && !tree.nodes.empty())
        for (const std::string& script : scripts) {
            std::string ld;
            if (!out.regions.empty() || stop.stop_requested() || !fs_read(script, &ld)) continue;
            out.regions = regions_of_script(tree, ld);
            for (RegionUse& u : out.regions) u.file = script;
        }
    out.regions = regions_joined(std::move(out.regions), said);
    if (out.regions.empty() || stop.stop_requested()) return out;
    // Where each is said: the script whose region has its name (and its length, where both are known).
    size_t left = static_cast<size_t>(std::ranges::count_if(out.regions, [](const RegionUse& u) { return u.file.empty(); }));
    for (const std::string& script : scripts) {
        if (!left || stop.stop_requested()) break;
        std::string ld;
        if (!fs_read(script, &ld)) continue;
        for (const LdItem& it : ldscript_items(ld)) {
            if (it.kind != 'r') continue;
            const auto u = std::ranges::find(out.regions, it.name, &RegionUse::name);
            if (u == out.regions.end() || !u->file.empty() || (it.known && u->length && it.length_v != u->length)) continue;
            u->file = script, u->line = it.line + 1;
            --left;
        }
    }
    return out;
}

}  // namespace blit
