// A precision report in words (precision.hpp): the note after a line, the
// Problems tab's rows, and the report's own tab.
#include <algorithm>
#include <cmath>
#include <set>

#include "precision.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

namespace blit {

namespace {

std::string bits_text(double b) {
    if (b < 1) return "under 1 bit";
    const long n = std::lround(b);
    return std::to_string(n) + (n == 1 ? " bit" : " bits");
}

std::string times_text(u64 n) { return n == 1 ? "once" : std::to_string(n) + " times"; }

std::string input_text(const PrecisionInput& in) {
    if (in.low.empty()) return in.example.empty() ? std::string() : in.name + " = " + in.example;
    return in.low == in.high ? in.name + " = " + in.low : in.name + " from " + in.low + " to " + in.high;
}

std::string inputs_text(const PrecisionLoss& l, bool example) {
    std::string s, e;
    for (const PrecisionInput& in : l.inputs) {
        const std::string t = input_text(in);
        if (t.empty()) continue;
        s += (s.empty() ? "" : ", ") + t;
        if (!in.example.empty() && in.low != in.high) e += (e.empty() ? "" : ", ") + in.name + " = " + in.example;
    }
    if (example && !e.empty()) s += " (for example " + e + ")";
    return s;
}

bool here(const PrecisionPlace& p, const std::string& path, u32 line) { return p.line == line && p.file == path; }

}  // namespace

std::string precision_named(const PrecisionResult& x) {
    if (x.kind == PrecisionResult::kBranch) return "a comparison";
    if (x.kind == PrecisionResult::kInteger) return "a conversion to an integer";
    if (x.kind == PrecisionResult::kOther) return x.at.line ? "a result" : "how many numbers are printed";
    if (!x.value.empty()) return "number " + std::to_string(x.nth) + " printed, " + x.value;
    return x.nth > 1 ? "number " + std::to_string(x.nth) + " passed out" : "the number passed out";
}

std::string precision_at(const PrecisionPlace& p) {
    if (p.file.empty()) return p.function.empty() ? "an unknown line" : p.function;
    return std::string(path_base(p.file)) + ":" + std::to_string(p.line);
}

std::string precision_words(const PrecisionLoss& l) {
    switch (l.kind) {
        case PrecisionLoss::kCancels: return l.to_zero ? "every bit cancels: the result is 0" : "at least " + bits_text(l.bits) + " cancel";
        case PrecisionLoss::kRounds: {
            const std::string what = l.called.empty() ? "its rounding alone" : "how " + l.called + "() rounds";
            return l.bits > 0 ? what + " costs a result " + bits_text(l.bits) : what + " changes a result";
        }
        case PrecisionLoss::kError: break;
    }
    if (l.most > l.bits + 0.5) return bits_text(l.bits) + " wrong on average, " + bits_text(l.most) + " at worst";
    return bits_text(l.bits) + " wrong";
}

std::string precision_words(const PrecisionResult& x) {
    if (x.digits > 0) return x.digits_hold <= 0 ? "none of its " + std::to_string(x.digits) + (x.digits == 1 ? " digits holds" : " digits hold") : std::to_string(x.digits_hold) + " of its " + std::to_string(x.digits) + " digits hold";
    if (x.wrong) return "wrong " + (x.times ? std::to_string(x.wrong) + " of " + times_text(x.times) : times_text(x.wrong));
    if (x.kind == PrecisionResult::kOther) return "changes with the rounding";
    if (x.most > x.bits + 0.5) return bits_text(x.bits) + " wrong on average, " + bits_text(x.most) + " at worst";
    return bits_text(x.bits) + " wrong";
}

std::string precision_headline(const PrecisionReport& r) {
    std::set<std::pair<std::string, u32>> lines;
    for (const PrecisionLoss& l : r.losses) lines.emplace(l.at.file, l.at.line);
    const size_t n = lines.size(), m = r.results.size();
    if (!n && !m) return r.checker + " found no line that loses precision";
    return r.checker + ": " + std::to_string(n) + (n == 1 ? " line loses" : " lines lose") + " precision, " + std::to_string(m) + (m == 1 ? " result is" : " results are") + " spoiled";
}

// ---- where the lines are

std::vector<std::string> precision_files(const PrecisionReport& r) {
    std::set<std::string> names;
    const auto add = [&](const PrecisionPlace& p) {
        if (!p.file.empty() && p.file[0] != '/') names.emplace(path_base(p.file));
    };
    for (const PrecisionLoss& l : r.losses) add(l.at);
    for (const PrecisionResult& x : r.results) add(x.at);
    return {names.begin(), names.end()};
}

std::string precision_find(const std::vector<std::string>& names) {
    std::string any;
    for (const std::string& n : names) {
        std::string glob;  // (find's -name takes a pattern)
        for (const char c : n) {
            if (c == '*' || c == '?' || c == '[' || c == '\\') glob += '\\';
            glob += c;
        }
        any += (any.empty() ? "" : " -o ") + ("-name " + sh_word(glob));
    }
    return "find . -name .git -prune -o -type f \\( " + any + " \\) -print 2>/dev/null | head -n 2000";
}

void precision_places(PrecisionReport* r, std::string_view listed, const std::string& prefix, const std::function<std::string(const std::string&)>& read) {
    std::map<std::string, std::vector<std::string>> by_name;
    for (const std::string_view l : str_split(listed, '\n'))
        if (!l.empty()) by_name[std::string(path_base(l))].push_back(prefix + std::string(l));
    std::map<std::string, std::string> texts;
    // How many lines before its own a function is last named (none: far).
    const auto far = [&](const std::string& path, const PrecisionPlace& p) -> u64 {
        const auto [at, fresh] = texts.try_emplace(path);
        if (fresh) at->second = read(path);
        const std::vector<std::string_view> lines = str_split(at->second, '\n');
        std::string_view name = std::string_view(p.function).substr(0, p.function.find('('));
        if (const size_t c = name.rfind("::"); c != std::string_view::npos) name.remove_prefix(c + 2);
        if (p.line > lines.size() || name.empty()) return ~0ull;
        for (u32 i = p.line; i > 0; --i)
            if (lines[i - 1].find(name) != std::string_view::npos) return p.line - i;
        return ~0ull - 1;
    };
    const auto put = [&](PrecisionPlace& p) {
        if (p.file.empty()) return;
        if (p.file[0] == '/') return void(p.file.insert(0, prefix));
        const auto at = by_name.find(std::string(path_base(p.file)));
        if (at == by_name.end()) return;
        const std::vector<std::string>& all = at->second;
        p.file = all.size() == 1 ? all[0] : *std::ranges::min_element(all, {}, [&](const std::string& path) { return far(path, p); });
    };
    for (PrecisionLoss& l : r->losses) put(l.at);
    for (PrecisionResult& x : r->results) put(x.at);
}

// ---- the lines

std::vector<u32> precision_lines(const PrecisionReport& r, const std::string& path) {
    std::set<u32> lines;
    for (const PrecisionLoss& l : r.losses)
        if (l.at.file == path && l.at.line) lines.insert(l.at.line);
    for (const PrecisionResult& x : r.results)
        if (x.at.file == path && x.at.line) lines.insert(x.at.line);
    return {lines.begin(), lines.end()};
}

std::string precision_note(const PrecisionReport& r, const std::string& path, u32 line) {
    std::string s, inputs;
    std::set<std::string> said;  // (a line's two operations may say the same)
    const auto add = [&](const std::string& t) {
        if (said.insert(t).second) s += (s.empty() ? "" : " \xC2\xB7 ") + t;
    };
    for (const PrecisionLoss& l : r.losses) {
        if (!here(l.at, path, line)) continue;
        add(precision_words(l));
        if (inputs.empty()) inputs = inputs_text(l, false);  // (the worst one's)
    }
    if (!inputs.empty()) add("with " + inputs);
    for (const PrecisionResult& x : r.results) {
        if (!here(x.at, path, line)) continue;
        std::string from;
        std::set<std::string> places;
        for (const size_t c : x.causes)
            if (const std::string at = precision_at(r.losses[c].at); !here(r.losses[c].at, path, line) && places.insert(at).second) from += (from.empty() ? " \xE2\x86\x90 " : ", ") + at;
        add(precision_named(x) + ": " + precision_words(x) + from);
    }
    return s;
}

std::vector<BuildProblem> precision_problems(const PrecisionReport& r) {
    std::vector<BuildProblem> out;
    for (size_t i = 0; i < r.losses.size(); ++i) {
        const PrecisionLoss& l = r.losses[i];
        if (l.at.file.find('/') == std::string::npos || !l.at.line) continue;  // (a library's, not in the project)
        BuildProblem b;
        b.path = l.at.file, b.line = l.at.line, b.severity = 2, b.code = "precision";
        b.message = "Loses precision: " + precision_words(l);
        if (const std::string in = inputs_text(l, false); !in.empty()) b.message += ", with " + in;
        for (const PrecisionResult& x : r.results)
            if (std::ranges::find(x.causes, i) != x.causes.end() && x.at.line && x.at.file.find('/') != std::string::npos)
                b.notes.push_back({x.at.file, x.at.line, 0, "spoils " + precision_named(x) + ": " + precision_words(x)});
        out.push_back(std::move(b));
    }
    return out;
}

// ---- the tab

void precision_text(ViewText* t, std::vector<PrecisionRow>* rows, const PrecisionReport& r, const std::string& root, const std::function<std::string(const PrecisionPlace&)>& source) {
    PrecisionRow now;
    const auto end = [&] { t->end(), rows->push_back(now); };
    const auto place = [&](const PrecisionPlace& p) {
        std::string f = p.file;
        if (f.starts_with(root + "/")) f.erase(0, root.size() + 1);
        return f.empty() ? precision_at(p) : f + ":" + std::to_string(p.line);
    };
    t->put("Precision", 3), t->put("  " + std::string(path_base(r.program)) + " under " + r.checker, 4), end(), end();
    if (r.losses.empty() && r.results.empty()) t->put("No line was found to lose precision."), end();
    if (!r.results.empty()) {
        t->put("Results that lost precision", 3), t->put("  Enter goes to the operation that caused one", 4), end();
        for (size_t i = 0; i < r.results.size(); ++i) {
            const PrecisionResult& x = r.results[i];
            now = {-1, static_cast<i64>(i)};
            std::string name = precision_named(x);
            name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
            t->put("  " + name), t->put(": "), t->put(precision_words(x), 5);
            if (x.at.line || !x.at.function.empty()) t->put("  " + place(x.at), 4);
            end();
            std::set<std::string> said;
            for (const size_t c : x.causes) {
                now = {static_cast<i64>(c), static_cast<i64>(i)};
                if (const std::string at = place(r.losses[c].at); said.insert(at).second) t->put("    \xE2\x86\x90 " + at), t->put("  " + precision_words(r.losses[c]), 4), end();
            }
            if (x.causes.empty()) t->put("    \xE2\x86\x90 no single operation was found to cause it", 4), end();
        }
        now = {}, end();
    }
    if (!r.losses.empty()) {
        t->put("Operations that lose precision", 3), t->put("  the worst first", 4), end();
        for (size_t i = 0; i < r.losses.size(); ++i) {
            const PrecisionLoss& l = r.losses[i];
            now = {static_cast<i64>(i), -1};
            t->put("  " + place(l.at)), t->put("  "), t->put(precision_words(l), 5);
            std::string more;
            if (!l.at.function.empty() && !l.at.file.empty()) more = "  in " + l.at.function;
            if (l.times) more += "  ran " + times_text(l.times);
            t->put(more, 4), end();
            if (const std::string s = source(l.at); !s.empty()) t->put("      " + s), end();
            if (!l.expression.empty()) t->put("      computes ", 4), t->put(l.expression), end();
            if (const std::string in = inputs_text(l, true); !in.empty()) t->put("      with ", 4), t->put(in), end();
        }
        now = {}, end();
    }
    for (const std::string& n : r.notes) t->put(n, 4), end();
}

}  // namespace blit
