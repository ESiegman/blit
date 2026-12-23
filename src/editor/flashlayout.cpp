// A flash's plan checked, and drawn as a memory map (flashlayout.hpp).
#include "flashlayout.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <optional>
#include <set>

#include "memmap.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// (An address or a size past the end of 64 bits is the end.)
u64 end_of(u64 at, u64 size) { return size > ~u64{0} - at ? ~u64{0} : at + size; }

std::string said_of(const FlashPiece& p) {
    const std::string leaf(path_base(p.path));
    return leaf.empty() || leaf == p.name ? p.name : p.name + " (" + leaf + ")";
}

const FlashErase* erase_at(const FlashLayout& l, u64 at) {
    for (const FlashErase& e : l.erase)
        if (e.size && at >= e.at && (at - e.at) / e.size < e.count) return &e;
    return nullptr;
}
u64 sector_start(const FlashErase& e, u64 at) { return e.at + (at - e.at) / e.size * e.size; }

// The first sector that starts at `at` or after it.
u64 next_sector(const FlashLayout& l, u64 at) {
    const FlashErase* e = erase_at(l, at);
    if (!e) return at;
    const u64 from = sector_start(*e, at);
    return from == at ? at : from + e->size;
}

const FlashSlot* slot_at(const FlashLayout& l, u64 at) {
    for (const FlashSlot& s : l.slots)
        if (at >= s.at && at - s.at < s.size) return &s;
    return nullptr;
}

std::string percent(u64 part, u64 whole) { return std::format("{:.0f}%", std::floor(100.0 * static_cast<double>(part) / static_cast<double>(whole))); }

}  // namespace

std::vector<FlashIssue> flash_check(const FlashLayout& l, int full) {
    std::vector<FlashIssue> out = l.found;
    std::vector<const FlashPiece*> pieces;
    for (const FlashPiece& p : l.pieces)
        if (p.size) pieces.push_back(&p);
    std::ranges::stable_sort(pieces, {}, [](const FlashPiece* p) { return p->at; });
    std::vector<const FlashSlot*> slots;
    for (const FlashSlot& s : l.slots)
        if (s.size) slots.push_back(&s);
    std::ranges::stable_sort(slots, {}, [](const FlashSlot* s) { return s->at; });

    // Two things written over each other.
    for (size_t i = 0; i < pieces.size(); ++i) {
        const FlashPiece& a = *pieces[i];
        const u64 end = end_of(a.at, a.size);
        for (size_t j = i + 1; j < pieces.size(); ++j) {
            const FlashPiece& b = *pieces[j];
            if (b.at < end) {
                const u64 over = std::min(end, end_of(b.at, b.size)) - b.at, room = next_sector(l, end);
                out.push_back({1,
                               std::format("{} and {} overlap: {} from {}. {} ends at {}, and {} starts at {}{}", said_of(a), said_of(b), mem_words(over), mem_hex(b.at), a.name, mem_hex(end - 1), b.name,
                                           mem_hex(b.at), l.size && end_of(room, b.size) > l.size ? std::string() : ": the first free place after it is " + mem_hex(room)),
                               b.file, b.line, {a.name, b.name}});
                continue;
            }
            // (Not over each other, but in one erase sector: the later write takes the other's bytes in it.)
            const FlashErase* e = l.together ? nullptr : erase_at(l, b.at);
            if (j == i + 1 && e && b.at > sector_start(*e, b.at) && end > sector_start(*e, b.at))
                out.push_back({2,
                               std::format("{} and {} share an erase sector ({} at {}): writing one erases a part of the other. {} is the next sector", said_of(a), said_of(b), mem_words(e->size),
                                           mem_hex(sector_start(*e, b.at)), mem_hex(next_sector(l, b.at))),
                               b.file, b.line, {a.name, b.name}});
        }
    }

    // The table by itself.
    for (size_t i = 0; i < slots.size(); ++i) {
        const FlashSlot& a = *slots[i];
        for (size_t j = i + 1; j < slots.size() && slots[j]->at < end_of(a.at, a.size); ++j) {
            const FlashSlot& b = *slots[j];
            out.push_back({1, std::format("The partitions {} and {} overlap: {} from {}", a.name, b.name, mem_words(std::min(end_of(a.at, a.size), end_of(b.at, b.size)) - b.at), mem_hex(b.at)), b.file, b.line, {a.name, b.name}});
        }
        if (l.size && end_of(a.at, a.size) > l.size)
            out.push_back({1, std::format("The partition {} ends at {}, past the end of the flash ({})", a.name, mem_hex(end_of(a.at, a.size) - 1), mem_words(l.size)), a.file, a.line, {a.name}});
        if (a.program && l.update && l.update > a.size - std::min(a.size, a.tail) && std::ranges::none_of(pieces, [&](const FlashPiece* p) { return p->program && p->at == a.at; }))
            out.push_back({2, std::format("{} ({}) does not fit {} ({}): an update cannot be written there", l.update_name, mem_words(l.update), a.name, mem_words(a.size)), a.file, a.line, {a.name}});
    }

    // Each thing written, in the room kept for it.
    for (const FlashPiece* piece : pieces) {
        const FlashPiece& p = *piece;
        const u64 end = end_of(p.at, p.size);
        if (l.size && end > l.size)
            out.push_back({1, std::format("{} ends at {}, past the end of the flash ({}): {} too much", said_of(p), mem_hex(end - 1), mem_words(l.size), mem_words(end - std::max(l.size, p.at))), p.file, p.line, {p.name}});
        if (p.linked_known && l.mapped && p.linked != end_of(l.base, p.at))
            out.push_back({1,
                           std::format("{} is linked to run from {}, and is written where the processor reads {}", said_of(p), mem_hex(p.linked), mem_hex(end_of(l.base, p.at))), p.file, p.line, {p.name}});
        const FlashSlot* const s = slot_at(l, p.at);
        if (!s) {
            for (const FlashSlot* next : slots)
                if (next->at > p.at && next->at < end) {
                    // (Over what is written there: said already.)
                    if (std::ranges::any_of(pieces, [&](const FlashPiece* q) { return q->size && q->at >= next->at && q->at < end; })) break;
                    out.push_back({1, std::format("{} runs into {}: it ends at {}, and {} starts at {}", said_of(p), next->name, mem_hex(end - 1), next->name, mem_hex(next->at)), p.file, p.line, {p.name, next->name}});
                    break;
                }
            continue;
        }
        if (s->program && p.at != s->at)
            out.push_back({1, std::format("{} is written at {}, inside {} and not at its start ({}): it is not looked for there", said_of(p), mem_hex(p.at), s->name, mem_hex(s->at)), p.file, p.line, {p.name, s->name}});
        const u64 last = end_of(s->at, s->size), room = last - std::min(s->size, s->tail) - p.at;
        if (p.size > last - p.at) {
            out.push_back({1, std::format("{} does not fit {}: {} in {}, {} too much", said_of(p), s->name, mem_words(p.size), mem_words(last - p.at), mem_words(p.size - (last - p.at))), p.file, p.line, {p.name, s->name}});
        } else if (p.size > room) {
            out.push_back({1, std::format("{} runs into the last {} of {}, which are the bootloader's own", said_of(p), mem_words(s->tail), s->name), p.file, p.line, {p.name, s->name}});
        } else if (full && p.program && static_cast<double>(p.size) * 100 >= static_cast<double>(room) * full) {
            out.push_back({2, std::format("{} fills {} of {}: {} left of {}", said_of(p), percent(p.size, room), s->name, mem_words(room - p.size), mem_words(s->size)), p.file, p.line, {p.name, s->name}});
        }
    }

    // What the linker lets the program fill, against the room it has.
    if (l.mapped)
        for (const FlashRegion& r : l.regions) {
            if (!r.length || r.origin < l.base || (l.size && r.origin - l.base >= l.size)) continue;
            const u64 from = r.origin - l.base, end = end_of(from, r.length);
            // (One that holds none of what is written is another program's, or a part of memory that is not this flash.)
            if (std::ranges::none_of(pieces, [&](const FlashPiece* p) { return p->program && p->at < end && end_of(p->at, p->size) > from; })) continue;
            const FlashSlot* const s = slot_at(l, from);
            u64 stop = s ? end_of(s->at, s->size) : 0;
            std::string into = s ? "the end of " + s->name : std::string();
            if (!s)
                for (const FlashSlot* next : slots)
                    if (next->at >= from) {
                        stop = next->at, into = "where " + next->name + " starts";
                        break;
                    }
            if (!into.empty() && end > stop)
                out.push_back({2,
                               std::format("The linker script gives {} {} from {}, past {} ({}): a program that grows too big is linked all the same", r.name, mem_words(r.length), mem_hex(r.origin), into,
                                           mem_hex(end_of(l.base, stop))),
                               r.file, r.line, s ? std::vector<std::string>{s->name} : std::vector<std::string>{}});
            else if (into.empty() && l.size && end > l.size)
                out.push_back({2, std::format("The linker script gives {} {} from {}, more than the flash has ({})", r.name, mem_words(r.length), mem_hex(r.origin), mem_words(l.size)), r.file, r.line, {}});
        }
    std::ranges::stable_sort(out, {}, &FlashIssue::severity);
    return out;
}

// ---------------------------------------------------------------- drawn

namespace {

// A name as one word of the map's text.
std::string word_of(std::string s, std::set<std::string>* used) {
    for (char& c : s)
        if (static_cast<u8>(c) <= ' ' || c == '"' || c == '{' || c == '}' || c == '#' || c == '=') c = '_';
    if (s.empty()) s = "file";
    std::string w = s;
    for (int n = 2; !used->insert(w).second; ++n) w = s + "_" + std::to_string(n);
    return w;
}
std::string quoted(std::string s) {
    for (char& c : s)
        if (c == '"') c = '\'';
        else if (static_cast<u8>(c) < ' ') c = ' ';
    return '"' + s + '"';
}

// The map's text, and what each of its lines is: a slot (its number), or a piece (its number, from the slots' count).
struct Text {
    std::string text;
    std::map<u32, size_t> of;
};
Text drawn(const FlashLayout& l, const std::vector<FlashIssue>& issues) {
    Text t;
    u32 line = 1;
    auto put = [&](const std::string& s) { t.text += s + "\n", ++line; };
    put("memmap " + quoted(l.name + (l.size ? ", " + mem_words(l.size) : "")));
    put("says");  // (only what is said here is said under the picture)
    for (const FlashIssue& i : issues) put("says " + std::to_string(i.severity) + " " + quoted(i.text));
    std::set<std::string> used, inside;
    struct Region {
        std::string name;
        u64 at = 0, size = 0;
    };
    std::vector<Region> regions;
    auto region = [&](const std::string& name, u64 at, u64 size, const std::string& note, std::optional<size_t> of) {
        regions.push_back({word_of(name, &used), at, size});
        if (of) t.of[line] = *of;
        put("region " + regions.back().name + " at " + mem_hex(at) + " size " + mem_hex(size) + (note.empty() ? "" : " " + quoted(note)));
        return regions.size() - 1;
    };
    std::vector<size_t> by_slot;
    for (size_t k = 0; k < l.slots.size(); ++k) by_slot.push_back(region(l.slots[k].name, l.slots[k].at, l.slots[k].size, l.slots[k].what, k));
    u64 whole = l.size;
    for (const FlashPiece& p : l.pieces)
        if (!l.size) whole = std::max(whole, next_sector(l, end_of(p.at, p.size)));
    std::optional<size_t> all;
    if (l.slots.empty()) all = region("flash", 0, std::max<u64>(whole, 1), l.size ? "" : "its size is not known", {});
    for (size_t k = 0; k < l.pieces.size(); ++k) {
        const FlashPiece& p = l.pieces[k];
        size_t in = 0;
        if (all) {
            in = *all;
        } else if (const FlashSlot* s = slot_at(l, p.at)) {
            in = by_slot[static_cast<size_t>(s - l.slots.data())];
        } else {  // (in no partition: a stretch of its own, as far as the next)
            u64 stop = whole > p.at ? whole : end_of(p.at, std::max<u64>(p.size, 1));
            for (const FlashSlot& s2 : l.slots)
                if (s2.at > p.at) stop = std::min(stop, s2.at);
            in = region("no_partition", p.at, stop - p.at, "", {});
        }
        t.of[line] = l.slots.size() + k;
        const std::string leaf(path_base(p.path));
        std::string note = p.what;
        if (!leaf.empty() && leaf != p.name) note = leaf + (note.empty() ? "" : ", " + note);
        put("section " + word_of(p.name, &inside) + " in " + regions[in].name + " at " + mem_hex(p.at) + " size " + mem_hex(p.size) + (note.empty() ? "" : " " + quoted(note)) + " { }");
    }
    return t;
}

std::string cell(std::string s) {
    for (size_t at = s.find('|'); at != std::string::npos; at = s.find('|', at + 2)) s.insert(at, "\\");
    return s;
}

}  // namespace

std::string flash_memmap(const FlashLayout& l, const std::vector<FlashIssue>& issues) { return drawn(l, issues).text; }

DiagramPage flash_page(const std::vector<FlashLayout>& all, int full, const std::string& root) {
    DiagramPage page;
    page.title = "Flash layout";
    auto from_root = [&](const std::string& p) { return !root.empty() && p.starts_with(root + "/") ? p.substr(root.size() + 1) : p; };
    auto link = [&](const std::string& name, const std::string& file, u32 line) { return file.empty() ? cell(name) : "[" + cell(name) + "](" + file + (line ? "#L" + std::to_string(line) : "") + ")"; };
    size_t errors = 0, warnings = 0;
    for (const FlashLayout& l : all) {
        const std::vector<FlashIssue> issues = flash_check(l, full);
        for (const FlashIssue& i : issues) ++(i.severity == 1 ? errors : warnings);
        const Text t = drawn(l, issues);
        const size_t nth = page.diagrams.size();
        page.diagrams.push_back({l.name, t.text, "", "From " + l.source});
        const MemMap m = memmap_parse(t.text);
        for (DiagramNode n : memmap_page(m, t.text, "").nodes) {
            n.diagram = nth;
            // (What is over another thing goes where that thing does.)
            const int item = memmap_node_item(m, n.id.starts_with("x:") ? "s:" + n.id.substr(2) : n.id);
            if (const auto of = item < 0 ? t.of.end() : t.of.find(m.items[static_cast<size_t>(item)].line); of != t.of.end()) {
                const bool slot = of->second < l.slots.size();
                const size_t k = slot ? of->second : of->second - l.slots.size();
                n.file = slot ? l.slots[k].file : l.pieces[k].file, n.line = slot ? l.slots[k].line : l.pieces[k].line;
                if (!slot && !l.pieces[k].path.empty()) n.about += " \xC2\xB7 " + from_root(l.pieces[k].path);
                if (l.mapped) n.about += " \xC2\xB7 read at " + mem_hex(end_of(l.base, slot ? l.slots[k].at : l.pieces[k].at));
            }
            page.nodes.push_back(std::move(n));
        }
        std::string& d = page.details;
        d += "## " + l.name + (l.size ? ", " + mem_words(l.size) : "") + "\n\nFrom " + l.source + (l.mapped ? "; the processor reads it at " + mem_hex(l.base) : "") + ".\n\n";
        if (!issues.empty()) {
            for (const FlashIssue& i : issues) d += "- **" + std::string(i.severity == 1 ? "Cannot work" : "Warning") + ":** " + link(i.text, i.file, i.line) + "\n";
            d += "\n";
        }
        if (!l.pieces.empty()) {
            d += "| Written | From | To | Size | File | |\n|---|---|---|---|---|---|\n";
            for (const FlashPiece& p : l.pieces)
                d += "| " + link(p.name, p.file, p.line) + " | " + mem_hex(p.at) + " | " + (p.size ? mem_hex(end_of(p.at, p.size) - 1) : "") + " | " + mem_words(p.size) + " | " + cell(from_root(p.path)) + " | " + cell(p.what) + " |\n";
            d += "\n";
        }
        if (!l.slots.empty()) {
            d += "| Partition | From | To | Size | |\n|---|---|---|---|---|\n";
            for (const FlashSlot& s : l.slots) d += "| " + link(s.name, s.file, s.line) + " | " + mem_hex(s.at) + " | " + mem_hex(end_of(s.at, std::max<u64>(s.size, 1)) - 1) + " | " + mem_words(s.size) + " | " + cell(s.what) + " |\n";
            d += "\n";
        }
        if (!l.regions.empty()) {
            d += "| Linker's region | From | Size | Used |\n|---|---|---|---|\n";
            for (const FlashRegion& r : l.regions) d += "| " + link(r.name, r.file, r.line) + " | " + mem_hex(r.origin) + " | " + mem_words(r.length) + " | " + mem_words(r.used) + (r.length ? " (" + percent(r.used, r.length) + ")" : "") + " |\n";
            d += "\n";
        }
        for (const std::string& n : l.notes) d += "- " + n + "\n";
        if (!l.notes.empty()) d += "\n";
    }
    auto count = [](size_t n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); };
    page.heading = "Flash layout: " + (errors ? count(errors, "thing") + " that cannot work" + (warnings ? ", " + count(warnings, "warning") : "") : warnings ? count(warnings, "warning") : std::string("nothing wrong found"));
    return page;
}

}  // namespace blit
