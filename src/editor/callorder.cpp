#include "callorder.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <functional>
#include <numeric>
#include <unordered_set>

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// Where body calls name: the place of the name, or npos.
size_t call_at(std::string_view body, std::string_view name) {
    if (name.empty()) return std::string_view::npos;
    for (size_t at = body.find(name); at != std::string_view::npos; at = body.find(name, at + 1)) {
        if (at > 0 && (word_char(body[at - 1]) || body[at - 1] == '$')) continue;
        size_t i = at + name.size();
        if (i < body.size() && word_char(body[i])) continue;
        while (i < body.size() && (body[i] == ' ' || body[i] == '\t')) ++i;
        if (i < body.size() && body[i] == '(') return at;
        // (An HDL's instance: "fifo u_fifo (" or "fifo #(...)".)
        if (i < body.size() && body[i] == '#') return at;
        size_t j = i;
        while (j < body.size() && word_char(body[j])) ++j;
        if (j > i && !std::isdigit(static_cast<unsigned char>(body[i]))) {
            while (j < body.size() && (body[j] == ' ' || body[j] == '\t')) ++j;
            if (j < body.size() && body[j] == '(') return at;
        }
    }
    return std::string_view::npos;
}

// A line that declares a function rather than calling it: "int helper(void);",
// "static int helper(int x) {": only a type's words before the name, whose
// own scope (json:: in "json::dump(x)") is no type.
bool declares(std::string_view line, size_t at) {
    std::string_view before = line.substr(0, at), scope;  // (scope: the name's nearest)
    for (const size_t whole = before.size(); before.ends_with("::");) {
        size_t i = before.size() - 2;
        if (i > 0 && before[i - 1] == '>') {  // (a template's: vec<int>::)
            int depth = 0;
            while (i > 0) {
                --i;
                if (before[i] == '>') ++depth;
                else if (before[i] == '<' && --depth == 0) break;
            }
        }
        const size_t end = i;
        while (i > 0 && word_char(before[i - 1])) --i;
        if (before.size() == whole) scope = before.substr(i, end - i);
        before = before.substr(0, i);
    }
    while (!before.empty() && (before.front() == ' ' || before.front() == '\t')) before.remove_prefix(1);
    while (!before.empty() && (before.back() == ' ' || before.back() == '\t')) before.remove_suffix(1);
    if (before.empty()) {
        if (scope.empty()) return false;
        // (With no type: "Json::Json(int x)" makes one, and "Json::dump(int x) {" is a definition with its type on the line above.)
        size_t end = at;
        while (end < line.size() && word_char(line[end])) ++end;
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.remove_suffix(1);
        return line.substr(at, end - at) == scope || (line.ends_with('{') && std::ranges::count(line, '(') == std::ranges::count(line, ')'));
    }
    for (const char c : before)
        if (!word_char(c) && c != ' ' && c != '\t' && c != '*' && c != '&' && c != ':' && c != '<' && c != '>' && c != ',') return false;
    // (A statement's word before a call is no type.)
    size_t i = 0;
    while (i < before.size()) {
        while (i < before.size() && !word_char(before[i])) ++i;
        size_t j = i;
        while (j < before.size() && word_char(before[j])) ++j;
        const std::string_view w = before.substr(i, j - i);
        for (const char* k : {"return", "else", "do", "case", "goto", "co_return", "co_await", "await", "yield", "not", "and", "or", "new", "throw", "assert", "in", "if", "elif", "while", "print"})
            if (w == k) return false;
        i = j;
    }
    return true;
}

}  // namespace

std::map<std::string, std::set<u32>> diff_changed_lines(std::string_view diff) {
    std::map<std::string, std::set<u32>> out;
    std::string path;
    size_t at = 0;
    while (at < diff.size()) {
        size_t nl = diff.find('\n', at);
        if (nl == std::string_view::npos) nl = diff.size();
        const std::string_view line = diff.substr(at, nl - at);
        at = nl + 1;
        if (line.starts_with("+++ ")) {
            path = line.starts_with("+++ b/") ? std::string(line.substr(6)) : std::string();
            while (!path.empty() && (path.back() == '\r' || path.back() == '\t')) path.pop_back();
            continue;
        }
        if (!line.starts_with("@@ ") || path.empty()) continue;
        const size_t plus = line.find(" +");
        if (plus == std::string_view::npos) continue;
        unsigned long c = 0, d = 1;
        const std::string spec(line.substr(plus + 2, line.find(' ', plus + 2) - plus - 2));
        if (std::sscanf(spec.c_str(), "%lu,%lu", &c, &d) < 1) continue;
        std::set<u32>& lines = out[path];
        if (d == 0) lines.insert(static_cast<u32>(std::max<unsigned long>(c, 1)));
        for (unsigned long k = 0; k < d && k < 100000; ++k) lines.insert(static_cast<u32>(c + k));
    }
    return out;
}

bool co_test_path(std::string_view path) {
    std::string p(path);
    for (char& c : p) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::string name = p.substr(p.rfind('/') == std::string::npos ? 0 : p.rfind('/') + 1);
    if (p.starts_with("test/") || p.starts_with("tests/") || p.find("/test/") != std::string::npos || p.find("/tests/") != std::string::npos || p.starts_with("spec/") ||
        p.find("/spec/") != std::string::npos || p.find("/__tests__/") != std::string::npos)
        return true;
    if (name.starts_with("test_") || name.starts_with("tb_")) return true;
    const size_t dot = name.find('.');
    const std::string stem = name.substr(0, dot);
    // (ParserTest.java, ParserTests.cs: as written, so that latest.cpp and apptest.cpp are none.)
    const std::string_view written = path.substr(path.size() - name.size(), stem.size());
    return stem == "test" || stem == "tests" || stem.ends_with("_test") || stem.ends_with("_tests") || stem.ends_with("-test") || stem.ends_with("_spec") || stem.ends_with("_tb") ||
           written.ends_with("Test") || written.ends_with("Tests") ||
           (dot != std::string::npos && (name.find(".test.") != std::string::npos || name.find(".spec.") != std::string::npos));
}

std::vector<CoPart> call_order(const std::vector<CoFunc>& fns, std::vector<std::vector<size_t>>* calls_out) {
    const size_t n = fns.size();
    // Each function's calls of the others, in the order its body makes them.
    std::vector<std::vector<size_t>> calls(n);
    for (size_t i = 0; i < n; ++i) {
        std::vector<std::pair<size_t, size_t>> at;
        for (size_t j = 0; j < n; ++j) {
            if (j == i || fns[j].name == fns[i].name) continue;
            if (const size_t p = call_at(fns[i].body, fns[j].name); p != std::string_view::npos) at.emplace_back(p, j);
        }
        std::ranges::sort(at);
        for (const auto& [p, j] : at) calls[i].push_back(j);
    }
    std::vector<u32> callers(n, 0);  // (by code, not tests)
    for (size_t i = 0; i < n; ++i)
        if (!fns[i].test)
            for (const size_t j : calls[i]) ++callers[j];
    // The chains: from each function no changed code calls, down its calls.
    std::vector<CoRow> rows;
    std::vector<char> seen(n, 0);
    std::function<void(size_t, u32)> visit = [&](size_t i, u32 depth) {
        if (seen[i]) return;
        seen[i] = 1;
        rows.push_back({i, depth, false});
        for (const size_t j : calls[i])
            if (!fns[j].test) visit(j, depth + 1);
    };
    for (size_t i = 0; i < n; ++i)
        if (!fns[i].test && callers[i] == 0) visit(i, 0);
    for (size_t i = 0; i < n; ++i)  // (calls in a ring: from its first)
        if (!fns[i].test) visit(i, 0);
    // Each test after the first changed function it calls.
    std::vector<size_t> loose;
    for (size_t t = 0; t < n; ++t) {
        if (!fns[t].test) continue;
        size_t target = n;
        for (const size_t j : calls[t])
            if (!fns[j].test) {
                target = j;
                break;
            }
        if (target == n) {
            loose.push_back(t);
            continue;
        }
        auto it = std::ranges::find_if(rows, [&](const CoRow& r) { return r.fn == target && !r.test; });
        const u32 depth = it->depth + 1;
        ++it;
        while (it != rows.end() && it->test && it->depth == depth) ++it;
        rows.insert(it, {t, depth, true});
    }
    for (const size_t t : loose) rows.push_back({t, 0, true});
    // Parts: the functions joined by calls, either way.
    std::vector<size_t> up(n);
    std::iota(up.begin(), up.end(), size_t{0});
    std::function<size_t(size_t)> root = [&](size_t i) { return up[i] == i ? i : up[i] = root(up[i]); };
    for (size_t i = 0; i < n; ++i)
        for (const size_t j : calls[i]) up[root(i)] = root(j);
    std::vector<CoPart> parts;
    std::map<size_t, size_t> part_of;  // (a part's root: its place in parts)
    for (const CoRow& r : rows) {
        const size_t k = root(r.fn);
        auto [it, fresh] = part_of.try_emplace(k, parts.size());
        if (fresh) parts.emplace_back();
        parts[it->second].rows.push_back(r);
    }
    if (calls_out) *calls_out = std::move(calls);
    return parts;
}

std::vector<CoReach> co_outside(const std::vector<CoFunc>& fns, std::string_view grep, size_t most) {
    std::vector<CoReach> out(fns.size());
    std::unordered_set<std::string_view> seen;  // (a line that names functions looked for apart is found by each)
    size_t at = 0;
    while (at < grep.size()) {
        size_t nl = grep.find('\n', at);
        if (nl == std::string_view::npos) nl = grep.size();
        const std::string_view line = grep.substr(at, nl - at);
        at = nl + 1;
        if (!seen.insert(line).second) continue;
        // ("path:line:text": the first ':' with digits and another ':' after it.)
        size_t c = 0;
        u32 num = 0;
        std::string_view path, text;
        for (c = line.find(':'); c != std::string_view::npos; c = line.find(':', c + 1)) {
            size_t d = c + 1;
            num = 0;
            while (d < line.size() && std::isdigit(static_cast<unsigned char>(line[d]))) num = num * 10 + static_cast<u32>(line[d++] - '0');
            if (d > c + 1 && d < line.size() && line[d] == ':') {
                path = line.substr(0, c), text = line.substr(d + 1);
                break;
            }
        }
        if (path.empty()) continue;
        // (A place in a function of the change is the change's own.)
        bool inside = false;
        for (const CoFunc& f : fns)
            if (f.path == path && num >= f.line && num <= f.end) inside = true;
        if (inside) continue;
        for (size_t i = 0; i < fns.size(); ++i) {
            const size_t p = call_at(text, fns[i].name);
            if (p == std::string_view::npos || declares(text, p)) continue;
            CoReach& r = out[i];
            ++r.count;
            if (co_test_path(path)) ++r.tests;
            if (r.places.size() < most) r.places.push_back(std::string(path) + ":" + std::to_string(num));
        }
    }
    return out;
}

std::string co_base(std::string_view refs, std::string_view branch) {
    constexpr std::string_view kHeads = "refs/heads/", kOrigin = "refs/remotes/origin/";
    std::set<std::string, std::less<>> here, there;
    std::string def;
    while (!refs.empty()) {
        const size_t nl = std::min(refs.find('\n'), refs.size());
        const std::string_view line = refs.substr(0, nl);
        refs.remove_prefix(std::min(nl + 1, refs.size()));
        const size_t sp = std::min(line.find(' '), line.size());
        const std::string_view name = line.substr(0, sp), to = line.substr(std::min(sp + 1, line.size()));
        if (name == "refs/remotes/origin/HEAD") {
            if (to.starts_with(kOrigin)) def = to.substr(kOrigin.size());
        } else if (name.starts_with(kHeads)) {
            here.emplace(name.substr(kHeads.size()));
        } else if (name.starts_with(kOrigin)) {
            there.emplace(name.substr(kOrigin.size()));
        }
    }
    if (branch.empty() || branch == def) return "HEAD";
    if (here.contains(def)) return def;
    if (there.contains(def)) return "origin/" + def;
    if (def.empty() && (branch == "main" || branch == "master")) return "HEAD";
    for (const std::string_view usual : {"main", "master", "develop", "trunk"}) {
        if (usual == branch) return "HEAD";
        if (here.contains(usual)) return std::string(usual);
        if (there.contains(usual)) return "origin/" + std::string(usual);
    }
    return "HEAD";
}

bool co_operator(std::string_view name) {
    constexpr std::string_view kWord = "operator";
    if (const size_t scope = name.rfind("::" + std::string(kWord)); scope != std::string_view::npos) name.remove_prefix(scope + 2);
    return name.starts_with(kWord) && name.size() > kWord.size() && !word_char(name[kWord.size()]);
}

std::string co_hash(std::string_view s) {
    u64 h = 1469598103934665603ull;
    for (const char c : s) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    char b[20];
    std::snprintf(b, sizeof b, "%012llx", static_cast<unsigned long long>(h & 0xffffffffffffull));
    return b;
}

}  // namespace blit
