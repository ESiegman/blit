#include "layoutplan.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

u64 up_to(u64 at, u64 align) { return align > 1 ? (at + align - 1) / align * align : at; }

// `order` with the fields of each part sorted by `before`, a part's own
// places kept (a field never leaves its public: or private:).
template <class F>
std::vector<size_t> sorted(const LayoutStruct& s, F before) {
    std::map<u32, std::vector<size_t>> parts;
    for (size_t i = 0; i < s.fields.size(); ++i) parts[s.fields[i].part].push_back(i);
    std::vector<size_t> out(s.fields.size());
    for (auto& [part, own] : parts) {
        std::vector<size_t> now = own;
        std::ranges::stable_sort(now, before);
        for (size_t i = 0; i < own.size(); ++i) out[own[i]] = now[i];
    }
    return out;
}

std::string number(double v) {
    char b[32];
    const bool part = v < 10 && std::abs(v - std::round(v)) > 0.05;
    std::snprintf(b, sizeof b, part ? "%.1f" : "%.0f", part ? v : std::round(v));
    std::string s = b;
    if (const size_t dot = s.find('.'); dot == std::string::npos)
        for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s;
}

std::string cell_text(std::string s) {  // (in a table of Markdown)
    std::string out;
    for (const char c : s) {
        if (c == '|' || c == '*' || c == '_' || c == '<' || c == '[' || c == ']' || c == '\\' || c == '`') out += '\\';
        out += c;
    }
    return out;
}

const char* short_title(DataLayout::Kind k) {  // (a column's: half a window holds five)
    switch (k) {
    case DataLayout::kWritten: return "Now";
    case DataLayout::kSmallest: return "Largest first";
    case DataLayout::kUsedFirst: return "Used first";
    case DataLayout::kSplit: return "Used apart";
    case DataLayout::kArrays: return "Arrays";
    }
    return "";
}

// One group's bytes drawn 32 to a row, each field's name over the bytes it
// has, and under them which of them the loops use.
std::string drawn(const LayoutStruct& s, const LayoutGroup& g, const std::vector<bool>& used, u32 line) {
    constexpr u64 kRow = 32, kRows = 12;
    std::string out;
    const u64 rows = (g.size + kRow - 1) / kRow;
    for (u64 r = 0; r < std::min(rows, kRows); ++r) {
        const u64 from = r * kRow, to = std::min<u64>(from + kRow, g.size);
        std::string names(to - from, '.'), under(to - from, ' ');
        for (size_t f = 0; f < g.fields.size(); ++f) {
            const std::string name = s.field(g.fields[f]);
            for (u64 at = std::max(g.at[f], from); at < std::min(g.at[f] + s.fields[g.fields[f]].size, to); ++at) {
                const u64 c = at - g.at[f];
                names[at - from] = c == 0 ? '|' : c - 1 < name.size() ? name[c - 1] : ' ';
                if (used[g.fields[f]]) under[at - from] = '^';
            }
        }
        char head[24];
        if (from % line == 0) std::snprintf(head, sizeof head, "%5llu ", static_cast<unsigned long long>(from));
        else std::snprintf(head, sizeof head, "      ");
        out += head + names + "|\n";
        while (under.ends_with(' ')) under.pop_back();
        if (!under.empty()) out += "      " + under + "\n";
    }
    if (rows > kRows) out += "      and " + std::to_string(g.size - kRows * kRow) + " bytes more\n";
    return out;
}

std::string named(const LayoutStruct& s, const std::vector<size_t>& fields) {
    std::string out;
    for (const size_t f : fields) out += (out.empty() ? "" : ", ") + s.field(f);
    return out;
}

}  // namespace

std::string LayoutStruct::field(size_t i) const {
    std::string out;
    for (const std::string& n : fields[i].names) out += (out.empty() ? "" : ",") + n;
    return out.empty() ? "(unnamed)" : out;
}

u64 DataLayout::bytes() const {
    u64 n = 0;
    for (const LayoutGroup& g : groups) n += g.size;
    return n;
}

const char* layout_title(DataLayout::Kind k) {
    switch (k) {
    case DataLayout::kWritten: return "As written";
    case DataLayout::kSmallest: return "Largest fields first";
    case DataLayout::kUsedFirst: return "Used fields first";
    case DataLayout::kSplit: return "Used fields apart";
    case DataLayout::kArrays: return "An array for each field";
    }
    return "";
}

void layout_aligned(LayoutStruct* s) {
    if (s->align && s->size % s->align) s->align = s->size & (~s->size + 1);  // (packed)
    u64 end = s->start;
    for (LayoutField& f : s->fields) {
        f.align = std::max<u64>(1, f.align);
        while (f.align > 1 && (f.at % f.align || f.align > s->align)) f.align /= 2;
        // (Further on than it had to be: it asks for more than its type does.)
        while (up_to(end, f.align) < f.at && f.align < s->align && f.at % (f.align * 2) == 0) f.align *= 2;
        end = std::max(end, f.at + f.size);
    }
    // (The struct asks for more than any field seen to: the first field does, or all of it.)
}

LayoutGroup layout_place(const LayoutStruct& s, std::vector<size_t> order, u64 start) {
    LayoutGroup g;
    u64 at = start;
    for (const size_t i : order) {
        const LayoutField& f = s.fields[i];
        at = up_to(at, f.align);
        g.at.push_back(at);
        at += f.size;
        g.align = std::max(g.align, f.align);
    }
    g.fields = std::move(order);
    g.size = std::max<u64>(1, up_to(at, g.align));
    return g;
}

std::vector<DataLayout> data_layouts(const LayoutStruct& s, const std::vector<LayoutLoop>& loops) {
    std::vector<DataLayout> out;
    std::vector<size_t> all(s.fields.size());
    std::iota(all.begin(), all.end(), size_t{0});
    DataLayout now;  // (as the compiler laid it)
    LayoutGroup g;
    g.fields = all, g.size = s.size, g.align = s.align;
    for (const LayoutField& f : s.fields) g.at.push_back(f.at);
    now.groups.push_back(std::move(g));
    out.push_back(std::move(now));
    if (s.fields.size() < 2) return out;

    std::vector<size_t> uses(s.fields.size(), 0);
    for (const LayoutLoop& l : loops)
        for (const size_t f : l.used) ++uses[f];
    const auto reordered = [&](DataLayout::Kind kind, std::vector<size_t> order) {
        if (order == all) return;
        DataLayout d;
        d.kind = kind;
        d.groups.push_back(layout_place(s, std::move(order), s.start));
        d.groups[0].align = std::max(d.groups[0].align, s.align);
        d.groups[0].size = up_to(d.groups[0].size, s.align);
        for (const DataLayout& o : out)
            if (o.groups[0].fields == d.groups[0].fields) return;
        if (kind == DataLayout::kSmallest && d.groups[0].size >= s.size) return;
        out.push_back(std::move(d));
    };
    reordered(DataLayout::kSmallest, sorted(s, [&](size_t a, size_t b) { return s.fields[a].align > s.fields[b].align; }));
    if (std::ranges::any_of(uses, [](size_t n) { return n > 0; }))
        reordered(DataLayout::kUsedFirst, sorted(s, [&](size_t a, size_t b) { return std::pair((uses[a] > 0), s.fields[a].align) > std::pair((uses[b] > 0), s.fields[b].align); }));

    const auto by_align = [&](std::vector<size_t> f) {
        std::ranges::stable_sort(f, [&](size_t a, size_t b) { return s.fields[a].align > s.fields[b].align; });
        return f;
    };
    std::vector<size_t> hot, cold;
    for (const size_t f : all) (uses[f] ? hot : cold).push_back(f);
    if (!hot.empty() && !cold.empty() && s.fields.size() > 2) {
        DataLayout d;
        d.kind = DataLayout::kSplit;
        d.groups = {layout_place(s, by_align(hot), 0), layout_place(s, by_align(cold), 0)};
        out.push_back(std::move(d));
    }
    DataLayout d;
    d.kind = DataLayout::kArrays;
    for (const size_t f : all) d.groups.push_back(layout_place(s, {f}, 0));
    out.push_back(std::move(d));
    return out;
}

double layout_lines(const LayoutStruct& s, const DataLayout& how, const LayoutLoop& loop, u32 line) {
    if (!line) return 0;
    double all = 0;
    for (const LayoutGroup& g : how.groups) {
        std::vector<std::pair<u64, u64>> touched;  // bytes of an element, [from, to)
        for (size_t f = 0; f < g.fields.size(); ++f)
            if (std::ranges::find(loop.used, g.fields[f]) != loop.used.end() && s.fields[g.fields[f]].size) touched.emplace_back(g.at[f], g.at[f] + s.fields[g.fields[f]].size);
        if (touched.empty()) continue;
        std::ranges::sort(touched);
        // Where an array begins: anywhere its type may, though none that is
        // large begins at less than 16 bytes.
        const u64 begin = std::min<u64>(line, std::max<u64>(g.align, 16));
        const u64 stride = g.size * std::max<u64>(1, loop.step);
        // The places repeat after so many elements.
        const u64 period = line / std::gcd<u64>(stride, line);
        double sum = 0;
        u32 starts = 0;
        for (u64 b = 0; b < line; b += begin, ++starts) {
            u64 lines = 0;
            if (loop.in_order) {
                // The new lines of the second period: the first's are what it begins with.
                std::set<u64> seen;
                for (u64 i = 0; i < 2 * period; ++i) {
                    if (i == period) lines = seen.size();
                    for (const auto& [x, y] : touched)
                        for (u64 l = (b + i * stride + x) / line; l <= (b + i * stride + y - 1) / line; ++l) seen.insert(l);
                }
                lines = seen.size() - lines;
            } else {
                for (u64 i = 0; i < period; ++i) {
                    u64 next = 0;
                    for (const auto& [x, y] : touched) {
                        const u64 at = b + i * g.size, from = std::max(next, (at + x) / line), to = (at + y - 1) / line + 1;
                        if (to > from) lines += to - from, next = to;
                    }
                }
            }
            sum += static_cast<double>(lines) / static_cast<double>(period);
        }
        all += sum / starts;
    }
    return all;
}

double layout_lines(const LayoutStruct& s, const DataLayout& how, const std::vector<LayoutLoop>& loops, u32 line) {
    double n = 0;
    for (const LayoutLoop& l : loops) n += layout_lines(s, how, l, line);
    return n;
}

size_t layout_best(const LayoutStruct& s, const std::vector<DataLayout>& all, const std::vector<LayoutLoop>& loops, u32 line) {
    size_t best = 0;
    double least = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        const double n = layout_lines(s, all[i], loops, line);
        if (!i || n < least - 1e-9) best = i, least = n;
    }
    return best;
}

std::string layout_offer(const LayoutStruct& s, const std::vector<DataLayout>& all, const std::vector<LayoutLoop>& loops, size_t i, u32 line) {
    const auto lines = [&](size_t k) { return number(1000 * layout_lines(s, all[k], loops, line)); };
    std::string out = std::string(layout_title(all[i].kind)) + ": ";
    if (!loops.empty()) out += lines(i) + " cache lines, now " + lines(0) + "; ";
    return out + std::to_string(all[i].bytes()) + " bytes, now " + std::to_string(all[0].bytes());
}

std::string layout_page(const LayoutStruct& s, const std::vector<DataLayout>& all, const std::vector<LayoutLoop>& loops, const LayoutPage& page) {
    const auto short_path = [&](const std::string& p) { return !page.root.empty() && p.starts_with(page.root + "/") ? p.substr(page.root.size() + 1) : p.substr(p.rfind('/') + 1); };
    const auto link = [](const std::string& p, u32 line) {
        std::string to;
        for (const char c : p) to += c == ' ' ? "%20" : c == '(' ? "%28" : c == ')' ? "%29" : c == '%' ? "%25" : std::string(1, c);
        return to + "#L" + std::to_string(line);
    };
    const auto bytes = [](u64 n) { return std::to_string(n) + (n == 1 ? " byte" : " bytes"); };
    u64 room = s.size - std::min(s.size, s.start);
    for (const LayoutField& f : s.fields) room -= std::min(room, f.size);
    std::string out = "# Data layout: " + cell_text(s.name) + "\n\n";
    out += "[" + cell_text(short_path(page.path)) + ":" + std::to_string(page.at) + "](" + link(page.path, page.at) + "): " + bytes(s.size) + ", " + bytes(room) + " of them padding.\n\n";
    if (loops.empty()) {
        out += "No loop that goes through an array of it was found in the project's C and C++ files, so only the sizes can be compared.\n\n";
    } else {
        const size_t best = layout_best(s, all, loops, page.line);
        const double was = layout_lines(s, all[0], loops, page.line), now = layout_lines(s, all[best], loops, page.line);
        if (!best) out += "**As it is written, its loops bring in the fewest cache lines** of the layouts here.\n\n";
        else {
            char times[32];
            std::snprintf(times, sizeof times, "%.1f", now > 0 ? was / now : 1);
            out += "**" + std::string(layout_title(all[best].kind)) + "** brings in the fewest cache lines: " + times + " times fewer than now, over all its loops.\n\n";
        }
        out += "## Cache lines brought in for 1,000 elements\n\n| Loop |";
        for (const DataLayout& d : all) out += " " + std::string(short_title(d.kind)) + " |";
        out += "\n|---|";
        for (size_t i = 0; i < all.size(); ++i) out += "---:|";
        out += "\n";
        const auto row = [&](const std::string& head, const auto& of, u32 line) {
            std::vector<double> n;
            for (const DataLayout& d : all) n.push_back(1000 * layout_lines(s, d, of, line));
            const double least = *std::ranges::min_element(n);
            out += "| " + head + " |";
            for (const double x : n) out += x <= least + 0.05 ? " **" + number(x) + "** |" : " " + number(x) + " |";
            out += "\n";
        };
        const auto called = [&](const LayoutLoop& l) { return "[" + cell_text(l.function.empty() ? short_path(l.path) : l.function + "()") + ":" + std::to_string(l.line) + "](" + link(l.path, l.line) + ")"; };
        for (const LayoutLoop& l : loops) row(called(l), l, page.line);
        std::vector<u32> sizes{page.line};
        for (const u32 n : {64u, 128u})
            if (n != page.line) sizes.push_back(n);
        for (const u32 n : sizes) row("**All, " + std::to_string(n) + "-byte lines**", loops, n);
        out += "\nEach loop is counted for lines of " + std::to_string(page.line) + " bytes.\n\n## What the loops use\n\n";
        for (const LayoutLoop& l : loops) {
            std::vector<size_t> reads;
            std::ranges::set_difference(l.used, l.written, std::back_inserter(reads));
            std::string uses = l.used.size() == s.fields.size() && s.fields.size() > 4 ? "uses all of it" : reads.empty() ? "" : "reads " + named(s, reads);
            if (!l.written.empty() && uses != "uses all of it") uses += (uses.empty() ? "" : "; ") + std::string("writes ") + named(s, l.written);
            out += "- " + called(l) + " in " + cell_text(short_path(l.path)) + " goes through " + cell_text(l.over) + (l.in_order ? l.step > 1 ? ", one element in " + std::to_string(l.step) : "" : " in no order") + ": " + cell_text(uses) + "\n";
        }
        out += "\n";
    }
    out += "## Where the bytes go\n\n";
    out += "A row is 32 bytes, with a number where a cache line of " + std::to_string(page.line) + " begins, if the array begins on one. Dots are padding" + (loops.empty() ? "" : "; `^` is under what the loops use") + ".\n\n";
    std::vector<bool> used(s.fields.size(), false);
    for (const LayoutLoop& l : loops)
        for (const size_t f : l.used) used[f] = true;
    for (const DataLayout& d : all) {
        out += "**" + std::string(layout_title(d.kind)) + "**: " + bytes(d.bytes()) + " an element";
        if (d.groups.size() > 1) out += ", in " + std::to_string(d.groups.size()) + " arrays";
        for (const auto& [kind, said] : page.about)
            if (kind == d.kind) out += ". " + cell_text(said);
        out += "\n\n";
        if (d.kind == DataLayout::kArrays) continue;
        out += "```\n";
        for (size_t g = 0; g < d.groups.size(); ++g) out += (g ? "\n" : "") + drawn(s, d.groups[g], used, page.line);
        out += "```\n\n";
    }
    out += "To change the code to one of them, run **Convert the struct to another layout**: every change is shown before it is made.\n\n";
    out += "This is a count from the code, not a measurement. It holds for arrays larger than the caches, takes every loop to go through as many elements as the others, and leaves out what the processor fetches ahead by itself.\n";
    if (!page.notes.empty()) {
        out += "\n## Not counted, or to look at\n\n";
        for (const std::string& n : page.notes) out += "- " + cell_text(n) + "\n";
    }
    return out;
}

}  // namespace blit
