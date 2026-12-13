// (testpick.hpp)
#include "testpick.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace blit {

namespace {

bool source_ext(const std::string& e) { return e == ".c" || e == ".cc" || e == ".cpp" || e == ".cxx" || e == ".cu" || e == ".hip" || e == ".m" || e == ".mm"; }
bool header_ext(const std::string& e) { return e == ".h" || e == ".hh" || e == ".hpp" || e == ".hxx" || e == ".cuh" || e == ".inl"; }

std::string ext_of(const std::string& p) {
    const size_t slash = p.rfind('/'), dot = p.rfind('.');
    return dot == std::string::npos || (slash != std::string::npos && dot < slash) ? std::string() : p.substr(dot);
}

}  // namespace

std::vector<std::string> files_touched(const std::vector<std::string>& changed, const std::vector<ArchDep>& deps) {
    std::map<std::string, std::vector<std::string>> users;  // a file: those that depend on it
    std::set<std::string> known;
    for (const ArchDep& d : deps) {
        users[d.to].push_back(d.from);
        known.insert(d.to), known.insert(d.from);
    }
    std::set<std::string> seen;
    std::vector<std::string> todo;
    auto reach = [&](const std::string& f) {
        if (seen.insert(f).second) todo.push_back(f);
    };
    for (const std::string& c : changed) {
        reach(c);
        // (A source changed: its header, in the same folder or any, by name.)
        const std::string e = ext_of(c);
        if (!source_ext(e)) continue;
        const std::string stem = c.substr(0, c.size() - e.size());
        const std::string base = stem.substr(stem.rfind('/') == std::string::npos ? 0 : stem.rfind('/') + 1);
        for (const std::string& k : known) {
            const std::string ke = ext_of(k);
            if (!header_ext(ke)) continue;
            const std::string ks = k.substr(0, k.size() - ke.size());
            if (ks == stem || (ks.size() > base.size() && ks.ends_with("/" + base)) || ks == base) reach(k);
        }
    }
    while (!todo.empty()) {
        const std::string f = todo.back();
        todo.pop_back();
        if (const auto it = users.find(f); it != users.end())
            for (const std::string& u : it->second) reach(u);
    }
    return {seen.begin(), seen.end()};
}

}  // namespace blit
