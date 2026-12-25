#include "gpulinks.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "graphfold.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "traceview.hpp"

namespace blit {

namespace {

constexpr const char* kDot = " \xC2\xB7 ";
constexpr const char* kTo = " \xE2\x86\x92 ";
constexpr const char* kTimes = " \xC3\x97";
constexpr size_t kPairsMost = 24;  // drawn; the rest are in the table

std::string figure(double v) {
    char b[32];
    std::snprintf(b, sizeof b, v >= 99.5 ? "%.0f" : v >= 9.95 ? "%.1f" : "%.2f", v);
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (s.ends_with('0')) s.pop_back();
        if (s.ends_with('.')) s.pop_back();
    }
    return s;
}
std::string rate_text(double gbps) { return gbps > 0 && gbps < 0.01 ? figure(gbps * 1000) + " MB/s" : figure(gbps) + " GB/s"; }
std::string bytes_text(u64 n) {
    static constexpr const char* kUnits[] = {"KB", "MB", "GB", "TB"};
    if (n < 1024) return std::to_string(n) + " B";
    double d = static_cast<double>(n) / 1024;
    size_t u = 0;
    while (d >= 1023.95 && u + 1 < std::size(kUnits)) d /= 1024, ++u;
    return figure(d) + " " + kUnits[u];
}
std::string share(double part) { return part > 0 && part < 0.005 ? "under 1%" : std::to_string(std::lround(part * 100)) + "%"; }

// A track's name: the names' column is narrow, so with one machine's GPUs
// the numbers alone ("0 → 1").
std::string way_name(const GpuTraffic& t, u32 from, u32 to) {
    const GpuTraffic::Gpu &a = t.gpus[from], &b = t.gpus[to];
    const std::string x = std::to_string(a.index), y = std::to_string(b.index);
    return a.label == "GPU " + x && b.label == "GPU " + y ? x + kTo + y : a.label + kTo + b.label;
}

std::vector<std::string_view> words_of(std::string_view line) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < line.size();) {
        while (at < line.size() && static_cast<u8>(line[at]) <= ' ') ++at;
        const size_t from = at;
        while (at < line.size() && static_cast<u8>(line[at]) > ' ') ++at;
        if (at > from) out.push_back(line.substr(from, at - from));
    }
    return out;
}
bool number(std::string_view s, u32* out) {
    const auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), *out);
    return err == std::errc() && end == s.data() + s.size();
}
bool numbered(std::string_view word, std::string_view before, u32* out) { return word.starts_with(before) && number(word.substr(before.size()), out); }

// GB/s that a PCIe slot of a generation carries one way, a lane.
double pcie_lane(u32 gen) {
    static constexpr double kLane[] = {0, 0.25, 0.5, 0.985, 1.969, 3.938, 7.563};
    return gen < std::size(kLane) ? kLane[gen] : 0;
}

// What nvidia-smi's matrix says of two GPUs that no NVLink joins.
constexpr std::pair<std::string_view, const char*> kPaths[] = {
    {"PIX", "PCIe through one switch"}, {"PXB", "PCIe through several switches"}, {"PHB", "PCIe through the CPU"}, {"NODE", "PCIe through the CPU"}, {"SYS", "PCIe between CPU sockets"},
};

// Text without a terminal's colours (nvidia-smi underlines its matrix's head).
std::string uncoloured(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
            i += 2;
            while (i < s.size() && !(s[i] >= '@' && s[i] <= '~')) ++i;
        } else {
            out += s[i];
        }
    }
    return out;
}

std::string cell(std::string_view s) {
    std::string out;
    for (const char c : s) out += c == '|' ? std::string("\\|") : std::string(1, c);
    return out;
}

}  // namespace

std::string GpuTraffic::Link::text() const { return kind + (count ? kTimes + std::to_string(count) : std::string()) + (shared ? " through a switch" : ""); }

u32 GpuTraffic::gpu(const std::string& host, u32 index) {
    for (u32 i = 0; i < gpus.size(); ++i)
        if (gpus[i].index == index && gpus[i].host == host) return i;
    gpus.push_back({host, index, {}, {}, "GPU " + std::to_string(index)});
    return static_cast<u32>(gpus.size() - 1);
}
const GpuTraffic::Link* GpuTraffic::link(u32 a, u32 b) const {
    if (a > b) std::swap(a, b);
    const auto l = std::ranges::find_if(links, [&](const Link& x) { return x.a == a && x.b == b; });
    return l == links.end() ? nullptr : &*l;
}
void GpuTraffic::add_link(Link l) {
    if (l.a > l.b) std::swap(l.a, l.b);
    if (l.a != l.b && !link(l.a, l.b)) links.push_back(std::move(l));
}

std::string gpu_bus(std::string_view address) {
    const size_t c = address.find(':');
    if (c == std::string_view::npos || address.find(':', c + 1) == std::string_view::npos) return {};
    std::string out;
    std::string_view domain = address.substr(0, c);
    while (domain.size() > 1 && domain.front() == '0') domain.remove_prefix(1);
    for (const std::string_view part : {domain, address.substr(c)})
        for (const char ch : part) out += ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
    return out;
}

size_t gpu_links_read(std::string_view given, const std::string& host, GpuTraffic* t) {
    const std::string text = uncoloured(given);
    // The GPUs as the tools number them, joined to the trace's: by their
    // PCI addresses where both have them, else by their numbers (NVIDIA's
    // two agree); AMD's trace counts the machine's processors in, so its are
    // joined in order, where both know of as many.
    struct Slot {
        std::string bus;
        double gbps = 0;
    };
    std::map<u32, Slot> slots;
    struct Pair {
        u32 a, b;
        std::string kind;
        u32 count;
        double gbps;
    };
    std::vector<Pair> pairs;
    std::map<u32, std::vector<double>> nvlinks;  // each GPU's links that are up: GB/s
    bool amd = false;

    std::string rest;
    // JSON's part first, wherever it is.
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        if (text[at] != '[' && text[at] != '{') {
            rest.append(text, at, nl - at + 1);
            at = nl + 1;
            continue;
        }
        size_t end = at;
        int depth = 0;
        for (bool quoted = false; end < text.size(); ++end) {
            const char c = text[end];
            if (quoted) {
                if (c == '\\') ++end;
                else if (c == '"') quoted = false;
            } else if (c == '"') {
                quoted = true;
            } else if (c == '[' || c == '{') {
                ++depth;
            } else if ((c == ']' || c == '}') && --depth == 0) {
                ++end;
                break;
            }
        }
        json::Doc doc;
        end = std::min(end, text.size());
        if (doc.parse(text.substr(at, end - at))) {
            // (amd-smi's: a list of its GPUs, or the list under a name.)
            json::Value list = doc.root();
            if (list.is_object())
                for (const json::Value m : doc.root())
                    if (m.is_array()) list = m;
            if (list.is_array())
                for (const json::Value g : list) {
                    if (!g["links"].is_array()) continue;
                    amd = true;
                    const u32 own = static_cast<u32>(g["gpu"].integer());
                    slots[own].bus = gpu_bus(g["bdf"].str());
                    for (const json::Value l : g["links"]) {
                        const std::string_view type = l["link_type"].str();
                        if (type != "XGMI" && type != "PCIE") continue;
                        const u32 to = static_cast<u32>(l["gpu"].integer());
                        // "2000-36000", MB/s: the least and the most.
                        const std::string band(l["bandwidth"].str());
                        const size_t dash = band.find('-');
                        const double most = dash == std::string::npos ? 0 : std::strtod(band.c_str() + dash + 1, nullptr) / 1000;
                        slots[to].bus = gpu_bus(l["bdf"].str());
                        pairs.push_back({own, to, type == "XGMI" ? "XGMI" : "PCIe", 0, most});
                    }
                }
        }
        at = std::max(end, at + 1);
    }

    std::vector<std::pair<size_t, u32>> columns;  // (the matrix's: which cell is which GPU's)
    i64 of = -1;
    for (size_t at = 0; at < rest.size();) {
        const size_t nl = std::min(rest.find('\n', at), rest.size());
        const std::string_view line = std::string_view(rest).substr(at, nl - at);
        at = nl + 1;
        const std::vector<std::string_view> w = words_of(line);
        if (w.empty()) continue;
        u32 n = 0, m = 0;
        if (numbered(w[0], "GPU", &n)) {
            if (w.size() == 1 || numbered(w[1], "GPU", &m)) {  // the head: GPU0 GPU1 ... NIC0 CPU Affinity
                columns.clear();
                for (size_t k = 0; k < w.size() && w[k] != "CPU"; ++k)
                    if (numbered(w[k], "GPU", &m)) columns.push_back({k, m});
                continue;
            }
            for (const auto& [k, other] : columns) {
                if (k + 1 >= w.size() || other == n) continue;
                const std::string_view cell_word = w[k + 1];
                if (u32 count = 0; numbered(cell_word, "NV", &count)) pairs.push_back({n, other, "NVLink", count, 0});
                else if (const auto* p = std::ranges::find(kPaths, cell_word, [](const auto& x) { return x.first; }); p != std::end(kPaths)) pairs.push_back({n, other, p->second, 0, 0});
            }
        } else if (w[0] == "GPU" && w.size() > 1 && w[1].ends_with(':') && number(w[1].substr(0, w[1].size() - 1), &n)) {
            of = n;
        } else if (of >= 0 && w[0] == "Link" && w.size() >= 4 && w[1].ends_with(':') && w[3] == "GB/s") {  // "Link 0: 26.562 GB/s"
            if (const double v = std::strtod(std::string(w[2]).c_str(), nullptr); v > 0) nvlinks[static_cast<u32>(of)].push_back(v);
        } else if (w.size() >= 2 && w[0].ends_with(',') && number(w[0].substr(0, w[0].size() - 1), &n) && line.find(':') != std::string_view::npos) {  // "0, 00000000:07:00.0, 4, 16"
            auto bare = [](std::string_view x) { return x.ends_with(',') ? x.substr(0, x.size() - 1) : x; };
            slots[n].bus = gpu_bus(bare(w[1]));
            u32 gen = 0, lanes = 0;
            if (w.size() >= 4 && number(bare(w[2]), &gen) && number(w[3], &lanes)) slots[n].gbps = pcie_lane(gen) * lanes;
        }
    }
    if (pairs.empty()) return 0;

    std::vector<u32> here;  // (the trace's GPUs of this machine, in order)
    for (u32 i = 0; i < t->gpus.size(); ++i)
        if (t->gpus[i].host == host) here.push_back(i);
    std::ranges::sort(here, {}, [&](u32 i) { return t->gpus[i].index; });
    std::set<u32> theirs;
    for (const Pair& p : pairs) theirs.insert(p.a), theirs.insert(p.b);
    const bool buses = std::ranges::all_of(here, [&](u32 i) { return !t->gpus[i].bus.empty(); }) && std::ranges::all_of(theirs, [&](u32 n) { return !slots[n].bus.empty(); });
    std::map<u32, u32> is;
    size_t k = 0;
    for (const u32 n : theirs) {
        for (const u32 i : here)
            if (buses ? t->gpus[i].bus == slots[n].bus : !amd && t->gpus[i].index == n) is[n] = i;
        if (!buses && amd && theirs.size() == here.size()) is[n] = here[k];
        ++k;
    }
    // (More links to its peers than it has: they go to a switch, and each pair's are the same ones.)
    std::map<u32, u32> asked;
    for (const Pair& p : pairs) asked[p.a] += p.count;
    size_t taken = 0;
    for (const Pair& p : pairs) {
        const auto a = is.find(p.a), b = is.find(p.b);
        if (a == is.end() || b == is.end() || t->link(a->second, b->second)) continue;
        GpuTraffic::Link l{a->second, b->second, p.kind, p.count, p.gbps, false};
        if (const auto own = nvlinks.find(p.a); p.count && own != nvlinks.end() && !own->second.empty()) {
            double all = 0;
            for (const double v : own->second) all += v;
            l.gbps = all / static_cast<double>(own->second.size()) * p.count;
            l.shared = asked[p.a] > own->second.size();
        }
        if (!p.count && l.gbps <= 0 && slots[p.a].gbps > 0 && slots[p.b].gbps > 0) l.gbps = std::min(slots[p.a].gbps, slots[p.b].gbps);
        t->add_link(std::move(l));
        ++taken;
    }
    return taken;
}

std::string gpu_links_script(const std::string& host) {
    return "h=" + sh_quote(host) + "\n"
           "n=$(uname -n)\n"
           "[ \"${n%%.*}\" = \"${h%%.*}\" ] || exit 0\n"
           "if command -v nvidia-smi >/dev/null; then\n"
           "  nvidia-smi --query-gpu=index,pci.bus_id,pcie.link.gen.max,pcie.link.width.max --format=csv,noheader\n"
           "  nvidia-smi topo -m\n"
           "  nvidia-smi nvlink -s\n"
           "fi </dev/null 2>/dev/null\n"
           "if command -v amd-smi >/dev/null; then amd-smi topology --json; fi </dev/null 2>/dev/null\n"
           "exit 0\n";
}

void gpu_traffic_tracks(GpuTraffic* t, const GpuLinksAsk& ask, TraceIndex* out) {
    if (t->copies.empty()) return;
    std::set<std::string> hosts;
    for (const GpuTraffic::Copy& c : t->copies)
        if (!t->link(c.from, c.to)) hosts.insert(t->gpus[c.from].host);
    if (ask)
        for (const std::string& h : hosts) {
            std::string from;
            const std::string text = ask(h, &from);
            if (gpu_links_read(text, h, t) && t->links_from.find(from) == std::string::npos) t->links_from += (t->links_from.empty() ? "" : ", ") + from;
        }
    std::set<std::string> all_hosts;
    for (const GpuTraffic::Gpu& g : t->gpus) all_hosts.insert(g.host);
    if (all_hosts.size() > 1)
        for (GpuTraffic::Gpu& g : t->gpus) g.label = "GPU " + std::to_string(g.index) + (g.host.empty() ? "" : " of " + g.host);

    std::ranges::stable_sort(t->copies, {}, &GpuTraffic::Copy::t0);
    std::map<std::pair<u32, u32>, std::vector<const GpuTraffic::Copy*>> pairs;
    for (const GpuTraffic::Copy& c : t->copies) pairs[{c.from, c.to}].push_back(&c);
    if (t->group < 0) t->group = static_cast<i32>(out->track("GPU links", -1, TraceKind::kGroup, 1900));
    u32 order = 0;
    for (const auto& [pair, copies] : pairs) {
        const GpuTraffic::Link* l = t->link(pair.first, pair.second);
        const std::string name = t->gpus[pair.first].label + kTo + t->gpus[pair.second].label;
        const std::string way = way_name(*t, pair.first, pair.second);
        const u32 track = out->track(way + (l ? kDot + l->text() : std::string()), t->group, TraceKind::kCopy, order++);
        std::vector<std::pair<u64, double>> changes;
        for (const GpuTraffic::Copy* c : copies) {
            const double ns = static_cast<double>(c->t1 - c->t0), gbps = ns > 0 ? static_cast<double>(c->bytes) / ns : 0;
            const std::string what = c->what.empty() ? "Copy" : c->what;
            std::string words = name;
            if (c->bytes) words += kDot + bytes_text(c->bytes);
            if (gbps > 0) words += kDot + rate_text(gbps);
            if (l) words += kDot + l->text();
            if (l && l->gbps > 0 && gbps > 0) words += ", " + share(gbps / l->gbps) + " of its " + rate_text(l->gbps) + " one way";
            out->span(track, c->t0, c->t1, what + (c->bytes ? " of " + bytes_text(c->bytes) : std::string()) + " to " + t->gpus[pair.second].label, c->corr, std::move(words));
            if (gbps > 0) changes.push_back({c->t0, gbps}), changes.push_back({c->t1, -gbps});
        }
        if (changes.empty()) continue;
        const u32 counter = out->track(way + " (GB/s)", t->group, TraceKind::kCounter, order++);
        std::ranges::stable_sort(changes, {}, &std::pair<u64, double>::first);
        double now = 0;
        i64 under_way = 0;
        for (size_t k = 0; k < changes.size(); ++k) {
            now += changes[k].second, under_way += changes[k].second > 0 ? 1 : -1;
            if (!under_way) now = 0;
            if (k + 1 == changes.size() || changes[k + 1].first != changes[k].first) out->counter(counter, changes[k].first, now);
        }
    }
}

std::vector<GpuPairSent> gpu_flows(const GpuTraffic& t, u64 start, double a, double b) {
    std::map<std::pair<u32, u32>, GpuPairSent> flows;
    std::map<std::pair<u32, u32>, std::vector<std::pair<double, double>>> changes;
    for (size_t k = 0; k < t.copies.size(); ++k) {
        const GpuTraffic::Copy& c = t.copies[k];
        const double t0 = static_cast<double>(c.t0 - std::min(start, c.t0)), t1 = static_cast<double>(c.t1 - std::min(start, c.t1));
        const double from = std::max(t0, a), to = std::min(t1, b);
        if (to < from || (to == from && t1 > t0)) continue;
        const auto [f, fresh] = flows.try_emplace({c.from, c.to});
        GpuPairSent& g = f->second;
        if (fresh) g.from = c.from, g.to = c.to, g.largest = k;
        g.bytes += t1 > t0 ? static_cast<u64>(std::llround(static_cast<double>(c.bytes) * (to - from) / (t1 - t0))) : c.bytes;
        ++g.copies;
        if (std::pair(c.bytes, c.t1 - c.t0) > std::pair(t.copies[g.largest].bytes, t.copies[g.largest].t1 - t.copies[g.largest].t0)) g.largest = k;
        if (t1 > t0) {
            const double gbps = static_cast<double>(c.bytes) / (t1 - t0);
            changes[{c.from, c.to}].push_back({from, gbps}), changes[{c.from, c.to}].push_back({to, -gbps - 1e-300});
        }
    }
    for (auto& [pair, v] : changes) {
        // (An end before a start at the same time.)
        std::ranges::sort(v);
        GpuPairSent& g = flows[pair];
        double now = 0, last = 0;
        i64 under_way = 0;
        for (const auto& [at, by] : v) {
            if (under_way > 0) g.busy += at - last;
            last = at;
            under_way += by < 0 ? -1 : 1;
            now = under_way ? now + by : 0;
            g.peak = std::max(g.peak, now);
        }
    }
    std::vector<GpuPairSent> out;
    for (const auto& [pair, f] : flows) out.push_back(f);
    std::ranges::stable_sort(out, [](const GpuPairSent& x, const GpuPairSent& y) { return std::pair(x.bytes, x.busy) > std::pair(y.bytes, y.busy); });
    return out;
}

DiagramPage gpu_traffic_page(const TraceIndex& ix, const GpuTraffic& t, u64 tab, const std::string& name, double a, double b) {
    DiagramPage page;
    page.title = "GPU links: " + name;
    page.heading = "What the GPUs sent each other: " + name;
    DiagramPart& part = page.diagrams.emplace_back();
    const std::vector<GpuPairSent> flows = gpu_flows(t, ix.start(), a, b);
    const double length = std::max(1.0, b - a);
    const bool whole = a <= 0 && b >= static_cast<double>(ix.length());
    std::string& md = page.details;
    md = "# " + page.heading + "\n\n";
    if (!whole) md += "Of " + trace_time(a) + " to " + trace_time(b) + " in the trace.\n\n";

    // The pairs, the most used first.
    struct Both {
        u32 a, b;
        const GpuPairSent* ways[2] = {};
        u64 bytes = 0;
    };
    std::vector<Both> pairs;
    u64 all = 0;
    for (const GpuPairSent& f : flows) {
        const u32 x = std::min(f.from, f.to), y = std::max(f.from, f.to);
        auto p = std::ranges::find_if(pairs, [&](const Both& v) { return v.a == x && v.b == y; });
        if (p == pairs.end()) p = pairs.insert(pairs.end(), {x, y, {}, 0});
        p->ways[f.from == x ? 0 : 1] = &f, p->bytes += f.bytes, all += f.bytes;
    }
    std::ranges::stable_sort(pairs, std::greater{}, &Both::bytes);

    // The span a copy is in the trace, on the pair's own track.
    auto span_of = [&](const GpuTraffic::Copy& c) -> i64 {
        const auto& spans = ix.spans();
        const u64 t0 = c.t0 - std::min(ix.start(), c.t0), t1 = c.t1 - std::min(ix.start(), c.t1);
        const std::string way = way_name(t, c.from, c.to);
        for (size_t k = 0; k < spans.size(); ++k) {
            const TraceTrack& tr = ix.tracks()[spans[k].track];
            if (spans[k].t0 == t0 && spans[k].t1 == t1 && tr.parent == t.group && (tr.name == way || tr.name.starts_with(way + kDot))) return static_cast<i64>(k);
        }
        return -1;
    };
    auto of_link = [&](const GpuTraffic::Link* l, double gbps) { return l && l->gbps > 0 && gbps > 0 ? " (" + share(gbps / l->gbps) + ")" : std::string(); };

    if (pairs.empty()) {
        part.why = !t.copies.empty() ? "No copy from one GPU to another in this part of the trace." : "No copy from one GPU to another in this trace.";
    } else {
        std::string s = "flowchart LR\n    classDef gpu stroke:#3fb950,stroke-width:2px\n    classDef full stroke:#e5484d,stroke-width:3px\n";
        std::set<u32> drawn;
        const size_t shown = std::min(kPairsMost, pairs.size());
        std::map<u32, std::pair<u64, u64>> sums;  // (sent, received)
        for (const GpuPairSent& f : flows) sums[f.from].first += f.bytes, sums[f.to].second += f.bytes;
        for (size_t k = 0; k < shown; ++k) drawn.insert(pairs[k].a), drawn.insert(pairs[k].b);
        for (const u32 g : drawn) {
            const GpuTraffic::Gpu& gpu = t.gpus[g];
            s += "    g" + std::to_string(g) + "[\"" + fold_label(gpu.label) + (gpu.name.empty() ? "" : "<br>" + fold_label(fold_cut(gpu.name, 40))) + "\"]:::gpu\n";
            DiagramNode n;
            n.id = "g" + std::to_string(g);
            n.about = gpu.label + (gpu.name.empty() ? "" : kDot + gpu.name) + (all ? kDot + ("sent " + bytes_text(sums[g].first)) + ", received " + bytes_text(sums[g].second) : std::string());
            page.nodes.push_back(std::move(n));
        }
        for (size_t k = 0; k < shown; ++k) {
            const Both& p = pairs[k];
            const GpuTraffic::Link* l = t.link(p.a, p.b);
            std::string words = l ? l->text() + (l->gbps > 0 ? ", " + rate_text(l->gbps) + " one way" : "") : "link not known", about = words;
            const GpuPairSent* most = nullptr;
            bool full = false;
            for (const GpuPairSent* f : p.ways) {
                if (!f) continue;
                if (!most || f->bytes > most->bytes) most = f;
                std::string way = t.gpus[f->from].label + kTo + t.gpus[f->to].label + ": ";
                way += f->bytes ? bytes_text(f->bytes) + " at " + rate_text(f->mean()) + of_link(l, f->mean()) : fold_counted(f->copies, "copy", "copies");
                words += "\n" + way;
                about += kDot + way + ", in " + fold_counted(f->copies, "copy", "copies") + ", busy " + share(f->busy / length) + " of the time";
                full = full || (l && l->gbps > 0 && f->mean() >= 0.8 * l->gbps);
            }
            std::string label;  // (each line apart: fold_label makes a line's end a blank)
            for (size_t at = 0; at <= words.size();) {
                const size_t nl = std::min(words.find('\n', at), words.size());
                label += (label.empty() ? "" : "<br>") + fold_label(std::string_view(words).substr(at, nl - at));
                at = nl + 1;
            }
            const std::string id = "p" + std::to_string(k);
            s += "    " + id + "([\"" + label + "\"])" + (full ? ":::full" : "") + "\n";
            const std::string ends[] = {"g" + std::to_string(p.a), "g" + std::to_string(p.b)};
            const char* arrow = p.ways[0] && p.ways[1] ? " <--> " : " --> ";
            const size_t first = p.ways[0] ? 0 : 1;
            s += "    " + ends[first] + arrow + id + "\n    " + id + arrow + ends[1 - first] + "\n";
            DiagramNode n;
            n.id = id, n.about = std::move(about);
            if (const i64 span = span_of(t.copies[most->largest]); span >= 0) n.lines.push_back({tab, 0, 0, span});
            page.nodes.push_back(std::move(n));
        }
        part.source = std::move(s);
        part.about = (all ? bytes_text(all) + " in " : std::string()) + fold_counted(pairs.size(), "pair", "pairs") + " of GPUs" + (whole ? "" : ", " + trace_time(a) + " to " + trace_time(b)) + ".";
        if (shown < pairs.size()) part.about += " The " + std::to_string(shown) + " that sent most; the rest are in the table (t).";
        if (std::ranges::any_of(pairs, [&](const Both& p) { const GpuTraffic::Link* l = t.link(p.a, p.b); return l && l->gbps > 0; })) part.about += " Percent: of what the link carries one way, while a copy was under way; red from 80%.";
        part.about += " Enter on a pair goes to its largest copy in the trace.";
        if (!all) part.about += " This trace does not say how large its copies were.";

        md += "| From | To | Link | One way | Sent | Copies | Busy | While busy | Peak | Largest |\n|---|---|---|--:|--:|--:|--:|--:|--:|--:|\n";
        for (const GpuPairSent& f : flows) {
            const GpuTraffic::Link* l = t.link(f.from, f.to);
            md += "| " + cell(t.gpus[f.from].label) + " | " + cell(t.gpus[f.to].label) + " | " + (l ? cell(l->text()) : "not known") + " | " + (l && l->gbps > 0 ? rate_text(l->gbps) : "") + " | " + (f.bytes ? bytes_text(f.bytes) : "") + " | " + std::to_string(f.copies) + " | " +
                  share(f.busy / length) + " | " + (f.bytes ? rate_text(f.mean()) + of_link(l, f.mean()) : "") + " | " + (f.bytes ? rate_text(f.peak) + of_link(l, f.peak) : "") + " | " + (f.bytes ? bytes_text(t.copies[f.largest].bytes) : "") + " |\n";
        }
        md += "\n";
    }
    std::string known;
    if (!t.links_from.empty()) known = "The links are from " + t.links_from + ".";
    if (std::ranges::any_of(pairs, [&](const Both& p) { return !t.link(p.a, p.b); }))
        known += std::string(known.empty() ? "" : " ") + "Which link joins " + (t.links.empty() ? "them" : "some of them") + " is not known: save what `nvidia-smi topo -m` and `nvidia-smi nvlink -s`, or `amd-smi topology --json`, print on the machine it ran on as `gpu-links.txt` beside the trace, and open it again.";
    if (!known.empty()) md += known + "\n\n";
    if (std::ranges::any_of(pairs, [&](const Both& p) { return !t.link(p.a, p.b); }) && !pairs.empty()) part.about += t.links.empty() ? " Which links join them is not known: t says how to tell blit." : "";

    // The links' own counters: all that went over them.
    std::string rows;
    for (const GpuTraffic::Counter& c : t.counters) {
        double sum = 0, peak = 0;
        size_t n = 0;
        for (const auto& [at, v] : ix.samples(c.track)) {
            if (static_cast<double>(at) < a || static_cast<double>(at) >= b) continue;
            sum += v, peak = std::max(peak, v), ++n;
        }
        if (n) rows += "| " + cell(t.gpus[c.gpu].label) + " | " + cell(c.name) + " | " + figure(sum / static_cast<double>(n)) + " | " + figure(peak) + " |\n";
    }
    if (!rows.empty()) md += "## The links' own counters\n\nAll that went over them, what kernels sent themselves with it, in the unit each is recorded in.\n\n| GPU | Counter | Mean | Peak |\n|---|---|--:|--:|\n" + rows + "\n";
    else md += "A collective whose kernels read another GPU's memory themselves (NCCL's and RCCL's, on one machine) makes no copies: only a link's own counters show it, and this trace has none (nsys profile --gpu-metrics-devices=all, or rocprof-sys with its XGMI metrics).\n";
    return page;
}

}  // namespace blit
