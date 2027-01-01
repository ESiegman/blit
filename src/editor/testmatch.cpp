#include "testmatch.hpp"

#include <algorithm>
#include <filesystem>

#include "cpptests.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "tests.hpp"

namespace blit {

OutcomeNames::OutcomeNames(const std::vector<TestCase>& tests) {
    by_.reserve(tests.size());
    for (size_t i = 0; i < tests.size(); ++i) add(tests[i], i);
}

// (pytest's, whose report names its class apart from its file, by their last
// part; Catch2's up to a slash, as a section's name has the rest.)
void OutcomeNames::add(const TestCase& t, size_t i) {
    const CppTests* const f = t.runner == TestCase::kFramework ? cpp_tests(t.framework) : nullptr;
    const bool whole = !t.adapter && (t.runner == TestCase::kCTest || t.runner == TestCase::kHdl || (f && f->suites));
    by_.emplace(whole ? t.id : f && !t.adapter ? t.id.substr(0, t.id.find('/')) : t.name, i);
    if (t.adapter && t.id != t.name) by_.emplace(t.id, i);
}

void OutcomeNames::of(const TestOutcome& o, std::vector<size_t>* out) const {
    out->clear();
    const auto add = [&](const std::string& key) {
        for (auto [a, b] = by_.equal_range(key); a != b; ++a) out->push_back(a->second);
    };
    add(o.name);
    if (!o.classname.empty()) add(o.classname + "." + o.name);  // (GoogleTest's suite.name, VUnit's lib.tb.test)
    if (const size_t given = o.name.find('('); !o.classname.empty() && given != std::string::npos) add(o.classname + "." + o.name.substr(0, given));  // (matlab.unittest's "area(side=1)")
    if (const size_t slash = o.name.find('/'); slash != std::string::npos) add(o.name.substr(0, slash));  // (Catch2's "name/section")
    std::ranges::sort(*out);
    out->erase(std::ranges::unique(*out).begin(), out->end());
}

void best_first(const std::vector<TestCase>& tests, const TestOutcome& o, std::vector<size_t>* which) {
    if (which->size() > 1) std::ranges::stable_sort(*which, std::ranges::greater{}, [&](size_t i) { return outcome_fit(o, tests[i]); });
}

std::vector<size_t> outcome_tests(const std::vector<TestCase>& tests, const OutcomeNames& names, const TestOutcome& o) {
    std::vector<size_t> out;
    names.of(o, &out);
    std::erase_if(out, [&](size_t i) { return tests[i].runner == TestCase::kOutput || tests[i].runner == TestCase::kHardware || !outcome_is(o, tests[i]); });
    if (out.size() < 2) return out;
    best_first(tests, o, &out);
    // (The first, and the same test in the other build folders: not another
    // program's, or another runner's, that has one of that name too.)
    const TestCase& first = tests[out.front()];
    const auto program = [](const TestCase& t) { return t.runner != TestCase::kFramework || t.command.empty() ? std::string_view() : path_base(t.command.front()); };
    const bool folders = first.runner == TestCase::kCTest || first.runner == TestCase::kFramework;
    std::erase_if(out, [&](size_t i) {
        const TestCase& t = tests[i];
        return &t != &first && (!folders || t.runner != first.runner || t.dir == first.dir || program(t) != program(first));
    });
    if (o.from.empty()) return out;
    const std::string from = "/" + o.from;
    std::vector<size_t> own;
    for (const size_t i : out)
        if (o.from.starts_with(tests[i].dir + "/")) own.push_back(i);
    if (own.empty())
        for (const size_t i : out)
            if (from.contains("/" + std::string(path_base(tests[i].dir)) + "/")) own.push_back(i);
    return own.empty() ? out : own;
}

std::string command_test_dir(std::string_view cmd, const std::string& cwd, const std::vector<std::string>& dirs) {
    std::string found;
    for (const std::string& w : sh_words(cmd)) {
        if (w.empty() || w.starts_with('-')) continue;
        std::string path = std::filesystem::path(w.starts_with('/') ? w : cwd + "/" + w).lexically_normal().string();
        if (path.size() > 1 && path.ends_with('/')) path.pop_back();
        std::string in;  // (the innermost)
        for (const std::string& d : dirs)
            if (d.size() > in.size() && (path == d || path.starts_with(d + "/"))) in = d;
        if (in.empty() || in == found) continue;
        if (!found.empty()) return {};
        found = in;
    }
    return found;
}

std::string pytest_junit_name(std::string_view id) {
    const size_t sep = id.find("::"), params = std::min(id.find('[', sep), id.size());
    if (sep == std::string_view::npos) return std::string(id);
    std::string out(id.substr(0, sep));
    if (out.ends_with(".py")) out.resize(out.size() - 3);
    std::ranges::replace(out, '/', '.');
    for (size_t at = sep; at < params;) {
        const size_t next = std::min(id.find("::", at + 2), params);
        out += "." + std::string(id.substr(at + 2, next - at - 2));
        at = next;
    }
    return out + std::string(id.substr(params));
}

bool pytest_file_is(const std::string& root, std::string_view group, std::string_view full) {
    if (group.empty() || !full.ends_with(group)) return false;
    if (full.size() == group.size()) return true;
    std::string_view from = full.substr(0, full.size() - group.size());
    if (!from.ends_with('/')) return false;
    from.remove_suffix(1);
    return root == from || (root.starts_with(from) && root[from.size()] == '/');
}

std::vector<size_t> pytest_tests_in(const std::vector<TestCase>& tests, const std::string& root, const std::string& full, std::string* cls) {
    std::vector<size_t> out;
    for (size_t i = 0; i < tests.size(); ++i)
        if (const TestCase& t = tests[i]; !t.adapter && t.runner == TestCase::kPytest && pytest_file_is(root, t.group, full)) out.push_back(i);
    if (!cls) return out;
    for (; !cls->empty(); cls->resize(cls->rfind("::") == std::string::npos ? 0 : cls->rfind("::"))) {
        std::vector<size_t> its;
        for (const size_t i : out)
            if (tests[i].id.starts_with(tests[i].group + "::" + *cls + "::")) its.push_back(i);
        if (!its.empty()) return its;
    }
    return {};
}

void match_defs(const std::vector<TestCase>& tests, const std::string& root, const std::string& full, const std::vector<std::pair<u32, std::string>>& defs, std::vector<std::pair<u32, int>>* at) {
    if (defs.empty()) return;
    std::vector<size_t> adapted;  // (each with its own way of saying so)
    std::unordered_map<std::string_view, std::vector<size_t>> here;  // (pytest's of this file, by what is after the file's name)
    for (size_t i = 0; i < tests.size(); ++i) {
        const TestCase& t = tests[i];
        if (t.adapter) {
            adapted.push_back(i);
        } else if (t.runner == TestCase::kPytest && pytest_file_is(root, t.group, full)) {
            std::string_view id = t.id;
            if (!id.starts_with(t.group) || id.substr(t.group.size(), 2) != "::") continue;
            id.remove_prefix(t.group.size() + 2);
            if (id.ends_with(']')) id = id.substr(0, id.find('['));
            here[id].push_back(i);
        }
    }
    for (const auto& [line, name] : defs) {
        const size_t before = at->size();
        std::vector<size_t> its;
        for (const size_t i : adapted)
            if (tests[i].adapter->defined(tests[i], full, name)) its.push_back(i);
        if (const auto h = here.find(name); h != here.end()) its.insert(its.end(), h->second.begin(), h->second.end());
        std::ranges::sort(its);
        for (const size_t i : its) at->emplace_back(line, static_cast<int>(i));
        if (at->size() == before) at->emplace_back(line, -1);
    }
}

}  // namespace blit
