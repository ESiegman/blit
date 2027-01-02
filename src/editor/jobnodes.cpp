#include "jobnodes.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <span>

#include "common.hpp"
#include "hops.hpp"

namespace blit {

namespace {

// A batch system, whose list (hops.cpp) is a line a running job of the
// user's, its fields between bars (the name last, as it may hold one).
struct Queue {
    std::string_view scheme;  // hops.hpp's
    const char* name;
    // The line's fields, read.
    void (*read)(std::span<const std::string> f, std::vector<JobNode>* out);
};

void slurm_line(std::span<const std::string> f, std::vector<JobNode>* out) { *out = job_nodes_of("slurm", f[0], f[4], f[1], f[3] + (f[2].empty() ? "" : " " + f[2])); }

void condor_line(std::span<const std::string> f, std::vector<JobNode>* out) { *out = job_nodes_of("condor", f[0], f[4], f[1]); }

constexpr size_t kFields = 5;
constexpr Queue kQueues[] = {
    {"slurm", "Slurm", slurm_line},
    {"condor", "HTCondor", condor_line},
};

bool digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); }

}  // namespace

JobNodes job_nodes_read(std::string_view scheme, int code, std::string_view out, std::string_view err) {
    JobNodes all;
    const auto* q = std::ranges::find(kQueues, scheme, &Queue::scheme);
    if (q == std::end(kQueues) || out.starts_with(kHopNone)) return all.missing = true, all;
    std::string said;  // (the last line that was no job)
    const auto each = [&](std::string_view text, bool rows) {
        while (!text.empty()) {
            const size_t nl = text.find('\n');
            const std::string_view line = text.substr(0, nl);
            text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
            if (line.empty()) continue;
            std::vector<std::string> f;
            std::string_view rest = line;
            while (rows && f.size() + 1 < kFields) {
                const size_t bar = rest.find('|');
                if (bar == std::string_view::npos) break;
                f.emplace_back(rest.substr(0, bar));
                rest.remove_prefix(bar + 1);
            }
            f.emplace_back(rest);
            if (f.size() < kFields || f[0].empty() || f[0].front() < '0' || f[0].front() > '9') said = std::string(line);
            else {
                std::vector<JobNode> of;
                q->read(f, &of);
                all.nodes.insert(all.nodes.end(), of.begin(), of.end());
            }
        }
    };
    each(out, true);
    each(err, false);
    if (code != 0) all.why = said.empty() ? std::string(q->name) + " gave no list" : said;
    return all;
}

std::vector<JobNode> job_nodes_of(std::string_view scheme, const std::string& id, const std::string& name, const std::string& nodes, const std::string& note) {
    const std::string at = std::string(scheme) + "://" + id;
    if (nodes.empty()) return {};
    if (scheme == "condor") return {{id, name, nodes.substr(nodes.rfind('@') + 1), note, at}};  // (RemoteHost is SLOT@NODE)
    std::vector<JobNode> out;
    const std::vector<std::string> names = node_names(nodes);
    for (const std::string& n : names) out.push_back({id, name, n, note, names.size() > 1 ? at + "+" + n : at});
    return out;
}

std::string job_systems() {
    std::string s;
    for (const Queue& q : kQueues) s += (s.empty() ? "" : ", ") + std::string(q.name);
    return s;
}

std::vector<std::string> node_names(std::string_view list, size_t most) {
    std::vector<std::string> names;
    while (!list.empty() && names.size() < most) {
        // One item, up to a comma that is in no brackets.
        size_t end = 0;
        for (bool in = false; end < list.size() && (in || list[end] != ','); ++end) in = list[end] == '[' || (in && list[end] != ']');
        std::string_view item = list.substr(0, end);
        list.remove_prefix(std::min(list.size(), end + 1));
        // Its brackets, each multiplying the names so far ("r[1-2]n[1-4]").
        std::vector<std::string> made = {""};
        while (!item.empty()) {
            const size_t open = item.find('['), close = open == std::string_view::npos ? open : item.find(']', open);
            const std::string_view plain = item.substr(0, close == std::string_view::npos ? item.size() : open);
            for (std::string& m : made) m += plain;
            if (close == std::string_view::npos) break;
            std::string_view in = item.substr(open + 1, close - open - 1);
            item.remove_prefix(close + 1);
            std::vector<std::string> next;
            while (!in.empty()) {
                const std::string_view part = in.substr(0, in.find(','));
                in.remove_prefix(std::min(in.size(), part.size() + 1));
                const size_t dash = part.find('-');
                const std::string_view lo = part.substr(0, dash), hi = dash == std::string_view::npos ? lo : part.substr(dash + 1);
                if (!digits(lo) || !digits(hi) || lo.size() > 9 || hi.size() > 9) {  // (not a range of numbers: as it is)
                    for (const std::string& m : made)
                        if (next.size() < most) next.push_back(m + std::string(part));
                    continue;
                }
                const u32 a = static_cast<u32>(std::atoi(std::string(lo).c_str())), b = static_cast<u32>(std::atoi(std::string(hi).c_str()));
                for (const std::string& m : made)
                    for (u32 i = a; i <= b && next.size() < most; ++i) {
                        std::string n = std::to_string(i);
                        if (n.size() < lo.size()) n.insert(0, lo.size() - n.size(), '0');  // (as wide as the first is written)
                        next.push_back(m + n);
                    }
            }
            made = std::move(next);
        }
        for (std::string& m : made)
            if (!m.empty() && names.size() < most) names.push_back(std::move(m));
    }
    return names;
}

}  // namespace blit
