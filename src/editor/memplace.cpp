// (memplace.hpp)
#include "memplace.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <format>
#include <tuple>

#include "markdown.hpp"
#include "profile.hpp"
#include "shell.hpp"

namespace blit {

namespace {

constexpr size_t kSitesMost = 60, kBlocksMost = 12, kMovesMost = 40;

template <class Fn>
void each_line(std::string_view text, const Fn& fn) {
    for (size_t p = 0; p < text.size();) {
        const size_t nl = std::min(text.find('\n', p), text.size());
        fn(text.substr(p, nl - p));
        p = nl + 1;
    }
}

std::vector<std::string> words(std::string_view l) {
    std::vector<std::string> out;
    for (size_t p = 0; (p = l.find_first_not_of(" \t", p)) != std::string_view::npos;) {
        const size_t e = std::min(l.find_first_of(" \t", p), l.size());
        out.emplace_back(l.substr(p, e - p));
        p = e;
    }
    return out;
}
u64 number(const std::string& s) { return std::strtoull(s.c_str(), nullptr, 10); }
int whole(const std::string& s) { return static_cast<int>(std::strtol(s.c_str(), nullptr, 10)); }

std::string size_words(double b) {
    if (b >= 1024.0 * 1048576) return std::format("{:.3g} GB", b / (1024.0 * 1048576));
    if (b >= 1048576) return std::format("{:.3g} MB", b / 1048576);
    return b >= 1024 ? std::format("{:.3g} KB", b / 1024) : std::format("{:.0f} bytes", b);
}
std::string leaf(const std::string& path) { return path.substr(path.rfind('/') + 1); }

// "all on node 0", "75% on node 0, 25% on node 1".
template <class N>
std::string shares(const std::map<int, N>& by, const char* before = "node ") {
    double all = 0;
    for (const auto& [n, b] : by) all += static_cast<double>(b);
    if (all <= 0) return "";
    std::string s;
    for (const auto& [n, b] : by)
        if (b > N{}) s += (s.empty() ? "" : ", ") + (by.size() == 1 ? std::string() : std::format("{:.0f}% ", 100 * static_cast<double>(b) / all)) + before + std::to_string(n);
    return s;
}

std::string site_link(const MemPlaceSite& s) {
    const std::string name = "`" + (s.function.empty() ? leaf(s.module) : s.function) + "`";
    return s.file.empty() ? name : name + " [" + md_escape(leaf(s.file)) + ":" + std::to_string(s.line) + "](" + s.file + "#L" + std::to_string(s.line) + ")";
}

bool systems(const std::string& file) { return file.empty() || (file.starts_with("/usr/") && !file.starts_with("/usr/local/") && !file.starts_with("/usr/src/")) || file.find("/include/c++/") != std::string::npos; }

}  // namespace

std::string mem_place_script(const std::string& library, const std::string& program, const std::string& args, const std::vector<std::string>& env, int every_ms) {
    std::string s = "for n in /sys/devices/system/node/node[0-9]*; do [ -d \"$n\" ] && echo \"blit: node ${n##*node} $(sed -n 's/.*MemTotal: *\\([0-9]*\\) kB/\\1/p' \"$n/meminfo\") $(cat \"$n/cpulist\") ; $(cat \"$n/distance\")\"; done; "
                    "echo \"blit: balancing $(cat /proc/sys/kernel/numa_balancing 2>/dev/null)\"; f=$(mktemp) && e=$(mktemp) && env";
    for (const std::string& e : env) s += " " + sh_word(e);
    s += " " + sh_word("LD_PRELOAD=" + library) + " \"BLIT_ALLOC_OUT=$f\" BLIT_ALLOC_PLACE_MS=" + std::to_string(every_ms) + " " + program + (args.empty() ? "" : " " + args) +
         " >/dev/null 2>\"$e\"; echo \"blit: status $?\"; head -n 4 \"$e\" | sed 's/^/blit: err /'; cat \"$f\"; rm -f \"$f\" \"$e\"";
    return s;
}

std::string_view mem_place_log(std::string_view text) {
    const size_t at = text.starts_with("blit-alloc ") ? 0 : text.find("\nblit-alloc ");
    return at == std::string_view::npos ? std::string_view() : text.substr(at ? at + 1 : 0);
}

std::map<int, double> MemPlaces::landed() const {
    std::map<int, double> out;
    for (const MemPlaceSite& s : sites)
        for (const auto& [n, b] : s.landed) out[n] += b;
    return out;
}

MemPlaces mem_places(std::string_view text, const std::unordered_map<u64, AllocName>& names) {
    MemPlaces m;
    const std::string_view log = mem_place_log(text);
    std::string said;
    int status = 0;
    each_line(text.substr(0, text.size() - log.size()), [&](std::string_view l) {
        const std::vector<std::string> w = words(l);
        if (l.starts_with("blit: node ") && w.size() > 3) {
            MemNode n;
            n.id = whole(w[2]);
            n.memory = number(w[3]) * 1024;
            const size_t semi = l.find(" ; ");
            if (w.size() > 4 && w[4] != ";") n.cpus = w[4];  // (memory with no CPUs: none)
            if (semi != std::string_view::npos) n.distances = l.substr(semi + 3);
            m.nodes.push_back(std::move(n));
        } else if (l.starts_with("blit: balancing ")) {
            m.balancing = l.ends_with(" 1") || l.ends_with(" 2");
        } else if (l.starts_with("blit: status ")) {
            status = whole(w[2]);
        } else if (l.starts_with("blit: err ") && said.empty()) {
            said = l.substr(10);
        }
    });
    std::ranges::sort(m.nodes, {}, &MemNode::id);
    if (log.empty()) {
        m.error = !said.empty() ? said : status ? "the program ended with status " + std::to_string(status) + " and wrote nothing" : "the program wrote nothing (one with privileges of its own, or linked whole, cannot be given blit's sampler)";
        return m;
    }

    const std::unordered_map<u64, AllocPlace> places = alloc_places(log);
    std::map<std::tuple<std::string, std::string, u32>, size_t> by;
    bool placed = false;
    int refused = 0;
    each_line(log, [&](std::string_view l) {
        const std::vector<std::string> w = words(l);
        if (l.starts_with("total ") && w.size() == 3) {
            m.allocated = number(w[1]), m.count = number(w[2]);
        } else if (l.starts_with("place ") && w.size() == 5) {
            placed = true;
            m.every = number(w[2]) / 1e3, m.seconds = number(w[3]) / 1e3, refused = whole(w[4]);
        } else if (l.starts_with("s ") && w.size() >= 4) {
            // The line it is of: the nearest of the program's own code, else the nearest outside the allocator.
            const AllocName* own = nullptr;
            AllocName near;
            for (size_t i = 4; i < w.size() && !own; ++i) {
                const u64 addr = std::strtoull(w[i].c_str(), nullptr, 16);
                if (const auto it = names.find(addr); it != names.end() && !it->second.name.empty()) {
                    if (allocator_frame(it->second.name)) continue;
                    if (near.name.empty()) near = it->second;
                    if (!systems(it->second.file)) own = &it->second;
                } else if (const auto p = places.find(addr); p != places.end() && near.name.empty() && !allocator_frame(p->second.symbol)) {
                    near = {p->second.symbol, p->second.image, "", 0};
                    if (near.name.empty()) near.name = leaf(near.module);
                }
            }
            const AllocName& at = own ? *own : near;
            const auto [it, fresh] = by.try_emplace({at.name, at.file, at.line}, m.sites.size());
            if (fresh) m.sites.push_back({at.name, at.file, at.module, at.line, 0, 0, 0, 0, {}});
            MemPlaceBlock b;
            b.site = it->second, b.weight = number(w[1]), b.size = number(w[2]), b.held = w[3] == "1";
            ++m.sites[b.site].blocks;
            m.sites[b.site].bytes += static_cast<double>(b.weight);
            m.blocks.push_back(std::move(b));
        } else if (l.starts_with("n ") && w.size() >= 6 && number(w[1]) < m.blocks.size()) {
            MemPlaceBlock& b = m.blocks[number(w[1])];
            MemPlaceSite& s = m.sites[b.site];
            b.ran = whole(w[2]), b.pages = whole(w[3]), b.untouched = whole(w[4]), b.unread = whole(w[5]);
            const double each = b.pages > 0 ? static_cast<double>(b.weight) / b.pages : 0;
            s.untouched += each * b.untouched;
            for (size_t i = 6; i < w.size(); ++i) {
                const size_t c = w[i].find(':');
                if (c == std::string::npos) continue;
                const int node = whole(w[i]), n = whole(w[i].substr(c + 1));
                b.landed[node] = b.now[node] = n;
                s.landed[node] += each * n;
                if (b.ran >= 0 && node != b.ran) s.away += each * n;
            }
        } else if (l.starts_with("m ") && w.size() == 6 && number(w[1]) < m.blocks.size()) {
            MemPlaceBlock& b = m.blocks[number(w[1])];
            MemPlaceMove v{b.site, number(w[2]) / 1e3, whole(w[3]), whole(w[4]), 0};
            const int n = whole(w[5]);
            v.bytes = b.pages > 0 ? static_cast<double>(b.weight) * n / b.pages : 0;
            b.moved += n;
            b.now[v.from] -= n, b.now[v.to] += n;
            if (b.now[v.from] <= 0) b.now.erase(v.from);
            const auto same = std::ranges::find_if(m.moves, [&](const MemPlaceMove& o) { return o.site == v.site && o.from == v.from && o.to == v.to && v.at - o.at < std::max(0.001, m.every); });
            if (same != m.moves.end()) same->bytes += v.bytes;
            else m.moves.push_back(v);
        }
    });
    if (!placed) m.error = "this system does not say which node a page is on (Linux does)";
    else if (refused == ENOSYS) m.error = "this kernel does not say which node a page is on: it was built without memory nodes (CONFIG_NUMA, move_pages)";
    else if (refused) m.error = "the kernel would not say which node a page is on (move_pages: error " + std::to_string(refused) + ")";
    else if (m.blocks.empty()) m.error = "no allocation was sampled (" + std::to_string(m.count) + " allocations, " + size_words(static_cast<double>(m.allocated)) + ")";
    std::ranges::stable_sort(m.moves, {}, &MemPlaceMove::at);

    // The largest first, whoever points to them following.
    std::vector<size_t> order(m.sites.size()), to(m.sites.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::stable_sort(order, [&](size_t a, size_t b) { return m.sites[a].bytes > m.sites[b].bytes; });
    std::vector<MemPlaceSite> sorted;
    for (const size_t i : order) to[i] = sorted.size(), sorted.push_back(std::move(m.sites[i]));
    m.sites = std::move(sorted);
    for (MemPlaceBlock& b : m.blocks) b.site = to[b.site];
    for (MemPlaceMove& v : m.moves) v.site = to[v.site];
    return m;
}

std::string mem_place_said(const MemPlaces& m) {
    if (!m.error.empty()) return m.error;
    const std::map<int, double> landed = m.landed();
    double all = 0, away = 0, moved = 0;
    for (const auto& [n, b] : landed) all += b;
    for (const MemPlaceSite& s : m.sites) away += s.away;
    for (const MemPlaceMove& v : m.moves) moved += v.bytes;
    if (all <= 0) return "none of what it allocated was touched";
    std::string s = size_words(all) + " landed: " + shares(landed);
    if (m.nodes.size() < 2 && landed.size() < 2) return s + " (the machine has only that one)";
    if (away > 0) s += std::format("; {:.0f}% on another node than the thread that allocated it", 100 * away / all);
    return s + (moved > 0 ? "; " + size_words(moved) + " moved later" : "; none moved later");
}

std::string mem_place_markdown(const MemPlaces& m, const std::string& program) {
    std::string md = "# Memory nodes: " + program + "\n\n";
    if (!m.error.empty()) return md + "Not known: " + m.error + ".\n";
    md += "What it allocated in " + std::format("{:.3g} s", m.seconds) + " (" + std::to_string(m.count) + (m.count == 1 ? " allocation, " : " allocations, ") + size_words(static_cast<double>(m.allocated)) + "): " + mem_place_said(m) + ".\n\n";
    md += "A page lands on a node when it is first written or read, on the node of the CPU that does so (unless `numactl` or the program says otherwise): not when it is allocated.\n\n";
    const std::map<int, double> landed = m.landed();
    if (!m.nodes.empty()) {
        md += "| Node | CPUs | Memory | Distances | Landed there |\n|---:|---|---:|---|---:|\n";
        for (const MemNode& n : m.nodes) md += "| " + std::to_string(n.id) + " | " + (n.cpus.empty() ? "none" : n.cpus) + " | " + size_words(static_cast<double>(n.memory)) + " | " + n.distances + " | " + size_words(landed.contains(n.id) ? landed.at(n.id) : 0) + " |\n";
        md += "\n";
    }
    md += "## By the line that allocated it\n\n| Allocated by | Blocks sampled | Bytes | Landed on | Not its thread's node | Never touched |\n|---|---:|---:|---|---:|---:|\n";
    for (size_t i = 0; i < std::min(m.sites.size(), kSitesMost); ++i) {
        const MemPlaceSite& s = m.sites[i];
        double all = 0;
        for (const auto& [n, b] : s.landed) all += b;
        md += "| " + site_link(s) + " | " + std::to_string(s.blocks) + " | " + size_words(s.bytes) + " | " + (all > 0 ? shares(s.landed) : "nowhere") + " | " + (all > 0 && s.away > 0 ? std::format("{:.0f}%", 100 * s.away / all) : "") + " | " +
              (s.untouched > 0 ? std::format("{:.0f}%", 100 * s.untouched / s.bytes) : "") + " |\n";
    }
    if (m.sites.size() > kSitesMost) md += "\nAnd " + std::to_string(m.sites.size() - kSitesMost) + " places that allocated less.\n";

    md += "\n## Moved later\n\n";
    if (m.moves.empty()) {
        md += std::string("No page was seen on another node than it landed on (looked at every ") + std::format("{:.0f} ms", m.every * 1e3) + ", and as each block was freed)." + (m.balancing ? "" : " The kernel does not move them by itself here: `kernel.numa_balancing` is off.") + "\n";
    } else {
        md += "| At | Allocated by | From | To | Bytes |\n|---:|---|---:|---:|---:|\n";
        for (size_t i = 0; i < std::min(m.moves.size(), kMovesMost); ++i) {
            const MemPlaceMove& v = m.moves[i];
            md += "| " + std::format("{:.3g} s", v.at) + " | " + site_link(m.sites[v.site]) + " | " + std::to_string(v.from) + " | " + std::to_string(v.to) + " | " + size_words(v.bytes) + " |\n";
        }
        if (m.moves.size() > kMovesMost) md += "\nAnd " + std::to_string(m.moves.size() - kMovesMost) + " more moves.\n";
        md += std::string("\n") + (m.balancing ? "The kernel moves pages to the node that uses them here (`kernel.numa_balancing` is on), and stops the program for each." : "The kernel does not move pages by itself here (`kernel.numa_balancing` is off): the program, or someone, asked for these.") + "\n";
    }

    std::vector<const MemPlaceBlock*> large;
    for (const MemPlaceBlock& b : m.blocks) large.push_back(&b);
    std::ranges::stable_sort(large, std::greater<>(), &MemPlaceBlock::size);
    if (large.size() > kBlocksMost) large.resize(kBlocksMost);
    md += "\n## The largest blocks\n\n| Bytes | Allocated by | On node | Landed on | At the end |\n|---:|---|---:|---|---|\n";
    for (const MemPlaceBlock* b : large) {
        const std::string on = shares(b->landed), now = shares(b->now);
        md += "| " + size_words(static_cast<double>(b->size)) + " | " + site_link(m.sites[b->site]) + " | " + (b->ran < 0 ? "" : std::to_string(b->ran)) + " | " + (on.empty() ? "nowhere" : on) + (b->untouched && !on.empty() ? std::format(" ({:.0f}% never touched)", 100.0 * b->untouched / b->pages) : "") +
              " | " + (now == on ? "" : now) + (b->held ? "" : now == on ? "freed" : ", freed") + " |\n";
    }
    return md;
}

}  // namespace blit
