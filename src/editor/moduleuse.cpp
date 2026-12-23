// What each module uses (moduleuse.hpp): the tree and what is asked of it,
// and Vivado's hierarchical utilization report.
#include "moduleuse.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <numeric>

#include "json.hpp"
#include "squarify.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostKept = 4000;

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

double grown(const ModuleNode& n, size_t k) { return n.all[k] - n.all_before[k]; }

// ---------------------------------------------------------------- Vivado

// A column of the report: what it counts and how much one of it is (a
// RAMB18 is half a block RAM, as report_utilization's own sum has it).
struct Column {
    std::string_view heading;
    UseKind kind;
    double each;
};
constexpr Column kColumns[] = {
    {"Total LUTs", UseKind::kLut, 1}, {"FFs", UseKind::kFf, 1},          {"RAMB36", UseKind::kBram, 1},     {"RAMB18", UseKind::kBram, 0.5},
    {"URAM", UseKind::kUram, 1},      {"DSP Blocks", UseKind::kDsp, 1}, {"DSP48 Blocks", UseKind::kDsp, 1}, {"DSP Slices", UseKind::kDsp, 1},
};

std::vector<std::string_view> cells_of(std::string_view line) {
    std::vector<std::string_view> out;
    size_t at = 1;
    while (at < line.size()) {
        const size_t end = line.find('|', at);
        if (end == std::string_view::npos) break;
        out.push_back(line.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

bool vivado_is(std::string_view text) {
    const size_t at = text.find("|  Instance  ");  // (its column is as wide as the longest name)
    if (at != std::string_view::npos) return true;
    return text.find("Utilization by Hierarchy") != std::string_view::npos;
}

bool vivado_read(std::string_view text, ModuleUse* out, std::string* why) {
    std::vector<const Column*> column;  // each of the table's columns' (null: none of those counted)
    bool table = false;
    std::vector<std::pair<size_t, u32>> above;  // the instances a row may be in: how far in each is, and its node
    *out = {};
    out->tool = "Vivado";
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = trim(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
        if (line.starts_with("| Design State")) {
            if (const size_t c = line.find(':'); c != std::string_view::npos) out->stage = trim(line.substr(c + 1));
            continue;
        }
        if (!line.starts_with('|')) {
            if (table && !line.starts_with('+')) break;  // (the table's end)
            continue;
        }
        const std::vector<std::string_view> cells = cells_of(line);
        if (cells.size() < 3) continue;
        if (!table) {
            if (trim(cells[0]) != "Instance" || trim(cells[1]) != "Module") continue;
            table = true;
            for (const std::string_view c : cells) {
                const auto it = std::ranges::find_if(kColumns, [&](const Column& k) { return k.heading == trim(c); });
                column.push_back(it == std::end(kColumns) ? nullptr : &*it);
                if (column.back()) out->has[static_cast<size_t>(column.back()->kind)] = true;
            }
            continue;
        }
        UseCounts n{};
        for (size_t i = 2; i < cells.size() && i < column.size(); ++i)
            if (column[i]) n[static_cast<size_t>(column[i]->kind)] += std::strtod(std::string(trim(cells[i])).c_str(), nullptr) * column[i]->each;
        const std::string_view name = trim(cells[0]);
        std::string_view type = trim(cells[1]);
        const size_t in = cells[0].find_first_not_of(' ');
        if (name.empty() || in == std::string_view::npos) continue;
        while (!above.empty() && above.back().first >= in) above.pop_back();
        // ("(u_fir)" within u_fir: its own, what is in it left out.)
        if (name.starts_with('(') && name.ends_with(')') && !above.empty()) {
            out->nodes[above.back().second].own = n;
            out->nodes[above.back().second].count = 0;  // (marked: said)
            continue;
        }
        if (above.empty() && !out->nodes.empty()) break;  // (a second top: another table's)
        if (type == "(top)") type = name;
        const u32 at = out->add(above.empty() ? 0 : above.back().second, std::string(name), std::string(type));
        out->nodes[at].all = n;
        above.emplace_back(in, at);
    }
    if (out->nodes.empty()) return *why = "no table of utilization by hierarchy in it", false;
    // (Its own where the report did not say: what the modules in it leave.
    // They may add up to more than it, a LUT shared by two counted in both.)
    for (ModuleNode& n : out->nodes) {
        if (!std::exchange(n.count, 1)) continue;
        n.own = n.all;
        for (const u32 k : n.kids)
            for (size_t i = 0; i < kUseKinds; ++i) n.own[i] = std::max(0.0, n.own[i] - out->nodes[k].all[i]);
    }
    const std::string stage = str_lower(out->stage);
    out->rank = stage.find("routed") != std::string::npos ? 6 : stage.find("placed") != std::string::npos ? 5 : 4;
    return true;
}

}  // namespace

std::string_view use_kind_name(UseKind k) {
    static constexpr std::string_view kNames[kUseKinds] = {"LUT", "FF", "BRAM", "URAM", "DSP"};
    return kNames[static_cast<size_t>(k)];
}

std::string ModuleUse::path(u32 n) const {
    if (!n) return nodes.empty() ? std::string() : nodes[0].name;
    std::string p = nodes[n].name;
    for (u32 up = nodes[n].parent; up; up = nodes[up].parent) p.insert(0, nodes[up].name + "/");
    return p;
}

u32 ModuleUse::add(u32 parent, std::string name, std::string type) {
    const u32 at = static_cast<u32>(nodes.size());
    ModuleNode n;
    n.name = std::move(name), n.type = std::move(type), n.parent = parent;
    nodes.push_back(std::move(n));
    if (at) nodes[parent].kids.push_back(at);
    return at;
}

const std::vector<ModuleFormat>& module_formats() {
    static const std::vector<ModuleFormat> kFormats = {
        {"yosys netlist", yosys_netlist_is, yosys_netlist_read},
        {"yosys stat", yosys_stat_is, yosys_stat_read},
        {"Vivado utilization by hierarchy", vivado_is, vivado_read},
    };
    return kFormats;
}

bool module_use_is(std::string_view text) {
    return std::ranges::any_of(module_formats(), [&](const ModuleFormat& f) { return f.is(text); });
}

bool module_use_read(std::string_view text, ModuleUse* out, std::string* why) {
    for (const ModuleFormat& f : module_formats())
        if (f.is(text)) return f.read(text, out, why);
    *why = "not a netlist or a report with each module's utilization";
    return false;
}

void module_use_total(ModuleUse* m) {
    for (ModuleNode& n : m->nodes) n.all = n.own;
    for (size_t i = m->nodes.size(); i-- > 1;)
        for (size_t k = 0; k < kUseKinds; ++k) m->nodes[m->nodes[i].parent].all[k] += m->nodes[i].all[k];
    if (!m->nodes.empty())
        for (size_t k = 0; k < kUseKinds; ++k) m->has[k] = m->has[k] || m->nodes[0].all[k] > 0;
}

void module_use_sort(ModuleUse* m, UseKind by) {
    const size_t k = static_cast<size_t>(by);
    for (ModuleNode& n : m->nodes)
        std::ranges::stable_sort(n.kids, [&](u32 a, u32 b) {
            const ModuleNode &x = m->nodes[a], &y = m->nodes[b];
            if (m->compared)
                if (const double p = std::fabs(grown(x, k)), q = std::fabs(grown(y, k)); p != q) return p > q;
            return x.all[k] != y.all[k] ? x.all[k] > y.all[k] : x.name < y.name;
        });
}

void module_use_compare(ModuleUse* now, const ModuleUse& before) {
    for (ModuleNode& n : now->nodes) n.was = false, n.all_before = {}, n.own_before = {};
    now->compared = true;
    if (before.nodes.empty() || now->nodes.empty()) return;
    // (Each node of `before`'s place in `now`; the tops are the same, by whatever name.)
    std::vector<u32> place(before.nodes.size(), 0);
    std::vector<std::map<std::string, u32>> kids(now->nodes.size());
    for (u32 i = 1; i < now->nodes.size(); ++i) kids[now->nodes[i].parent][now->nodes[i].name] = i;
    for (u32 i = 0; i < before.nodes.size(); ++i) {
        const ModuleNode& b = before.nodes[i];
        if (i) {
            const u32 in = place[b.parent];
            const auto it = kids[in].find(b.name);
            if (it == kids[in].end()) {
                place[i] = now->add(in, b.name, b.type);
                now->nodes[place[i]].file = b.file, now->nodes[place[i]].line = b.line;
                kids.emplace_back();
                kids[in][b.name] = place[i];
            } else {
                place[i] = it->second;
            }
        }
        ModuleNode& n = now->nodes[place[i]];
        n.was = true, n.all_before = b.all, n.own_before = b.own;
    }
    for (size_t k = 0; k < kUseKinds; ++k) now->has[k] = now->has[k] || before.has[k];
}

std::vector<ModuleGrowth> modules_grown(const ModuleUse& compared, UseKind kind) {
    const size_t k = static_cast<size_t>(kind);
    std::vector<ModuleGrowth> out;
    for (u32 i = 0; i < compared.nodes.size(); ++i) {
        const ModuleNode& n = compared.nodes[i];
        if (n.own[k] == n.own_before[k]) continue;
        out.push_back({compared.path(i), n.type, n.own_before[k], n.own[k], !n.was});
    }
    std::ranges::stable_sort(out, [](const ModuleGrowth& a, const ModuleGrowth& b) { return a.now - a.before > b.now - b.before; });
    return out;
}

std::vector<ModuleGrowth> modules_grown(const ModuleUse& now, const ModuleUse& before, UseKind kind) {
    ModuleUse m = now;
    module_use_compare(&m, before);
    return modules_grown(m, kind);
}

std::string modules_grown_words(const std::vector<ModuleGrowth>& g, size_t most) {
    std::string out;
    size_t n = 0, more = 0;
    for (size_t i = 0; i < g.size(); ++i) {
        const ModuleGrowth& x = g[i];
        if (x.now <= x.before) continue;
        // (Three or more of a module, each grown by as much, as a generate
        // loop makes: said once. They come one after another.)
        size_t like = 1;
        while (i + like < g.size() && !x.type.empty() && g[i + like].type == x.type && g[i + like].now - g[i + like].before == x.now - x.before && g[i + like].added == x.added) ++like;
        if (like >= 3) i += like - 1;
        else like = 1;
        if (n++ >= most) {
            more += like;
            continue;
        }
        out += (out.empty() ? "" : ", ") + x.path + (like > 1 ? " and " + std::to_string(like - 1) + " more" : std::string()) + (x.type.empty() || x.type == x.path ? std::string() : " (" + x.type + ")") + " " +
               use_change(x.now - x.before) + (like > 1 ? " each" : "") + (x.added ? " new" : "");
    }
    return more ? out + ", " + std::to_string(more) + " more" : out;
}

namespace {

void boxes_of(const ModuleUse& m, u32 node, size_t kind, float x, float y, float w, float h, int level, int depth, std::vector<ModuleBox>* out) {
    const ModuleNode& n = m.nodes[node];
    auto size = [&](const UseCounts& now, const UseCounts& before) { return m.compared ? std::max(now[kind], before[kind]) : now[kind]; };
    std::vector<double> sizes;
    for (const u32 k : n.kids) sizes.push_back(size(m.nodes[k].all, m.nodes[k].all_before));
    const bool alone = std::ranges::all_of(sizes, [](double s) { return s <= 0; });
    if (alone && level > 1) return;  // (nothing in it but itself: its own box says that)
    sizes.push_back(size(n.own, n.own_before));
    for (const SquareBox& b : squarify(sizes, x, y, w, h)) {
        const bool own = b.item == n.kids.size();
        const u32 at = own ? node : n.kids[b.item];
        out->push_back({at, own, b.x, b.y, b.w, b.h, level});
        // (Within a box: room left at its top for its name.)
        const float in = 3, top = 18;
        if (!own && level < depth && b.w > 4 * in + 20 && b.h > top + 2 * in + 20)
            boxes_of(m, at, kind, b.x + in, b.y + top, b.w - 2 * in, b.h - top - in, level + 1, depth, out);
    }
}

}  // namespace

std::vector<ModuleBox> module_treemap(const ModuleUse& m, u32 node, UseKind kind, float w, float h, int depth) {
    std::vector<ModuleBox> out;
    if (node < m.nodes.size()) boxes_of(m, node, static_cast<size_t>(kind), 0, 0, w, h, 1, depth, &out);
    return out;
}

std::string use_words(double n) {
    char b[48];
    if (n != std::floor(n)) {
        std::snprintf(b, sizeof b, "%.1f", n);
        return b;
    }
    std::snprintf(b, sizeof b, "%.0f", std::fabs(n));
    std::string s = b;
    for (size_t i = s.size(); i > 3; i -= 3) s.insert(i - 3, ",");
    return n < 0 ? "-" + s : s;
}

std::string use_change(double by) { return by < 0 ? "\xE2\x88\x92" + use_words(-by) : "+" + use_words(by); }

std::string module_use_json(const ModuleUse& given) {
    const ModuleUse* m = &given;
    ModuleUse cut;
    if (given.nodes.size() > kMostKept) {
        // The largest kept, each with the modules it is in; the rest's use made their parents' own.
        const size_t total = given.nodes.size();
        std::vector<u32> order(total - 1);
        std::iota(order.begin(), order.end(), 1u);
        auto weight = [&](u32 i) { return std::accumulate(given.nodes[i].all.begin(), given.nodes[i].all.end(), 0.0); };
        std::ranges::stable_sort(order, [&](u32 a, u32 b) { return weight(a) > weight(b); });
        std::vector<char> keep(total, 0);
        keep[0] = 1;
        size_t kept = 1;
        for (const u32 i : order) {
            if (kept >= kMostKept) break;
            for (u32 up = i; !keep[up]; up = given.nodes[up].parent) keep[up] = 1, ++kept;
        }
        cut = given;
        cut.nodes.clear();
        std::vector<u32> place(total, 0);
        for (u32 i = 0; i < total; ++i) {
            const ModuleNode& n = given.nodes[i];
            if (keep[i]) {
                place[i] = cut.add(i ? place[n.parent] : 0, n.name, n.type);
                ModuleNode& c = cut.nodes[place[i]];
                c.count = n.count, c.all = n.all, c.own = n.own, c.file = n.file, c.line = n.line;
            } else {
                place[i] = place[n.parent];
                for (size_t k = 0; k < kUseKinds; ++k) cut.nodes[place[i]].own[k] += n.own[k];
            }
        }
        m = &cut;
    }
    json::Writer w;
    w.begin_object().member("tool", m->tool).member("stage", m->stage).member("rank", static_cast<int>(m->rank)).member("by_type", m->by_type);
    w.key("has").begin_array();
    for (const bool h : m->has) w.value(h);
    w.end_array().key("nodes").begin_array();
    for (const ModuleNode& n : m->nodes) {
        w.begin_array().value(n.name).value(n.type).value(n.parent).value(n.count);
        for (const double v : n.all) w.value(v);
        for (const double v : n.own) w.value(v);
        w.value(n.file).value(n.line).end_array();
    }
    w.end_array().end_object();
    return std::move(w.out);
}

bool module_use_parse(std::string_view text, ModuleUse* m) {
    json::Doc d;
    *m = {};
    if (!d.parse(std::string(text))) return false;
    const json::Value v = d.root();
    m->tool = v["tool"].str(), m->stage = v["stage"].str(), m->rank = static_cast<u8>(v["rank"].integer()), m->by_type = v["by_type"].boolean();
    size_t i = 0;
    for (const json::Value h : v["has"])
        if (i < kUseKinds) m->has[i++] = h.boolean();
    for (const json::Value row : v["nodes"]) {
        std::vector<json::Value> c;
        for (const json::Value x : row) c.push_back(x);
        if (c.size() != 6 + 2 * kUseKinds) return *m = {}, false;
        const u32 parent = static_cast<u32>(c[2].integer());
        if (parent >= m->nodes.size() && !m->nodes.empty()) return *m = {}, false;
        ModuleNode& n = m->nodes[m->add(parent, std::string(c[0].str()), std::string(c[1].str()))];
        n.count = static_cast<u32>(c[3].integer());
        for (size_t k = 0; k < kUseKinds; ++k) n.all[k] = c[4 + k].number(), n.own[k] = c[4 + kUseKinds + k].number();
        n.file = c[4 + 2 * kUseKinds].str(), n.line = static_cast<u32>(c[5 + 2 * kUseKinds].integer());
    }
    return !m->nodes.empty();
}

}  // namespace blit
