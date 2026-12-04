#include "tests.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <map>

#include "json.hpp"

namespace blit {

namespace {

std::string last_part(std::string_view id, std::string_view sep) {
    const size_t at = id.rfind(sep);
    return std::string(at == std::string_view::npos ? id : id.substr(at + sep.size()));
}

std::string unescape(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        static constexpr std::pair<std::string_view, char> kNamed[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};
        bool done = false;
        for (const auto& [name, c] : kNamed)
            if (s.substr(i, name.size()) == name) {
                out += c;
                i += name.size() - 1;
                done = true;
                break;
            }
        if (!done && s.substr(i, 2) == "&#") {
            const size_t semi = s.find(';', i);
            if (semi != std::string_view::npos) {
                const std::string num(s.substr(i + 2, semi - i - 2));
                const long cp = num.starts_with("x") ? std::strtol(num.c_str() + 1, nullptr, 16) : std::strtol(num.c_str(), nullptr, 10);
                if (cp > 0 && cp < 0x80) out += static_cast<char>(cp);
                i = semi;
                done = true;
            }
        }
        if (!done) out += '&';
    }
    return out;
}

// An attribute of an element whose text is `tag` (from its "<" to its ">").
std::string attribute(std::string_view tag, std::string_view name) {
    for (size_t at = 0; (at = tag.find(name, at)) != std::string_view::npos; at += name.size()) {
        if (at == 0 || !std::isspace(static_cast<unsigned char>(tag[at - 1]))) continue;
        size_t i = at + name.size();
        while (i < tag.size() && std::isspace(static_cast<unsigned char>(tag[i]))) ++i;
        if (i >= tag.size() || tag[i] != '=') continue;
        ++i;
        while (i < tag.size() && std::isspace(static_cast<unsigned char>(tag[i]))) ++i;
        if (i >= tag.size() || (tag[i] != '"' && tag[i] != '\'')) continue;
        const char q = tag[i];
        const size_t end = tag.find(q, i + 1);
        if (end == std::string_view::npos) return {};
        return unescape(tag.substr(i + 1, end - i - 1));
    }
    return {};
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

}  // namespace

std::vector<TestCase> parse_ctest_json(std::string_view text, const std::string& dir) {
    std::vector<TestCase> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value t : doc.root()["tests"]) {
        TestCase c;
        c.runner = TestCase::kCTest;
        c.id = std::string(t["name"].str());
        if (c.id.empty()) continue;
        c.name = c.id;
        c.dir = dir;
        c.group = last_part(dir, "/");
        for (const json::Value w : t["command"]) c.command.emplace_back(w.str());
        for (const json::Value p : t["properties"])
            if (p["name"].str() == "WORKING_DIRECTORY") c.cwd = std::string(p["value"].str());
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<TestCase> parse_pytest_collect(std::string_view text) {
    std::vector<TestCase> out;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        const size_t sep = line.find("::");
        if (sep == std::string_view::npos || line.find(' ') != std::string_view::npos) continue;  // (the summary, a warning)
        TestCase c;
        c.runner = TestCase::kPytest;
        c.id = std::string(line);
        c.name = last_part(line, "::");
        c.group = std::string(line.substr(0, sep));
        out.push_back(std::move(c));
    }
    return out;
}

const std::vector<TestRunner>& builtin_test_runners() {
    static const std::vector<TestRunner> runners = {
        {"VUnit", {"run.py"}, "vunit", "{python} run.py --list", "{python} run.py --xunit-xml {junit}", "{python} run.py --xunit-xml {junit} {tests}", ""},
        // (SVUnit's tests: each *_unit_test.sv's `SVTEST(name)s, under its
        // module's name less _unit_test, with _ut, as its report names them.)
        {"SVUnit",
         {"*_unit_test.sv"},
         "",
         "for f in *_unit_test.sv; do m=$(sed -n 's/^[[:space:]]*module[[:space:]]*\\([A-Za-z0-9_]*\\)_unit_test.*/\\1/p' \"$f\" | head -1); "
         "sed -n 's/.*`SVTEST(\\([A-Za-z0-9_]*\\)).*/\\1/p' \"$f\" | sed \"s/^/${m}_ut./\"; done",
         "runSVUnit",
         "runSVUnit --filter {tests::}",
         "tests.xml"},
    };
    return runners;
}

std::vector<std::string> parse_test_list(std::string_view text) {
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        if (line.empty() || line.find_first_of(" \t") != std::string_view::npos) continue;
        if (std::ranges::find(out, line) == out.end()) out.emplace_back(line);
    }
    return out;
}

namespace {
std::string sh_quoted(std::string_view w) {
    std::string out = "'";
    for (const char c : w) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}
}  // namespace

std::string test_runner_command(const TestRunner& r, const std::vector<std::string>& ids, const std::string& junit, const std::string& python) {
    std::string cmd = ids.empty() || r.some.empty() ? r.run : r.some;
    std::string out;
    for (size_t at = 0; at < cmd.size();) {
        const size_t open = cmd.find('{', at);
        if (open == std::string::npos) {
            out += cmd.substr(at);
            break;
        }
        out += cmd.substr(at, open - at);
        const size_t close = cmd.find('}', open + 1);
        if (close == std::string::npos) {
            out += cmd.substr(open);
            break;
        }
        const std::string what = cmd.substr(open + 1, close - open - 1);
        if (what == "junit") out += sh_quoted(junit);
        else if (what == "python") out += python.empty() ? std::string("python3") : python;
        else if (what == "tests") {
            for (size_t i = 0; i < ids.size(); ++i) out += (i ? " " : "") + sh_quoted(ids[i]);
        } else if (what.starts_with("tests:")) {
            std::string joined;
            for (size_t i = 0; i < ids.size(); ++i) joined += (i ? what.substr(6) : "") + ids[i];
            out += sh_quoted(joined);
        } else {
            out += cmd.substr(open, close - open + 1);  // (not one of these: as it is, a shell's ${...} say)
        }
        at = close + 1;
    }
    // (Run with none chosen and no `some`: the ids after it, as most runners take them.)
    if (!ids.empty() && r.some.empty() && cmd.find("{tests") == std::string::npos)
        for (const std::string& id : ids) out += " " + sh_quoted(id);
    return out;
}

std::vector<TestOutcome> parse_junit(std::string_view xml) {
    std::vector<TestOutcome> out;
    for (size_t at = 0; (at = xml.find("<testcase", at)) != std::string_view::npos;) {
        const size_t close = xml.find('>', at);
        if (close == std::string_view::npos) break;
        const std::string_view tag = xml.substr(at, close - at);
        TestOutcome o;
        o.name = attribute(tag, "name");
        o.classname = attribute(tag, "classname");
        o.seconds = std::strtod(attribute(tag, "time").c_str(), nullptr);
        const bool alone = close > at && xml[close - 1] == '/';
        size_t end = close + 1;
        if (!alone) {
            const size_t done = xml.find("</testcase>", close);
            end = done == std::string_view::npos ? xml.size() : done + 11;
            const std::string_view body = xml.substr(close + 1, end - close - 1);
            if (size_t f = body.find("<failure"); f != std::string_view::npos || (f = body.find("<error")) != std::string_view::npos) {
                o.result = TestCase::kFailed;
                const size_t fc = body.find('>', f);
                o.message = attribute(body.substr(f, fc == std::string_view::npos ? std::string_view::npos : fc - f), "message");
                // (pytest's for a module it could not collect says only that:
                // why is the last of the "E   " lines its text ends with.)
                if (o.message == "collection failure")
                    for (size_t l = 0; l < body.size();) {
                        size_t nl = body.find('\n', l);
                        if (nl == std::string_view::npos) nl = body.size();
                        std::string_view line = body.substr(l, nl - l);
                        if (const size_t lt = line.find('<'); lt != std::string_view::npos) line = line.substr(0, lt);  // ("...</error>")
                        if (line.starts_with("E ") && line.find_first_not_of(' ', 1) != std::string_view::npos)
                            o.message = unescape(line.substr(line.find_first_not_of(' ', 1)));
                        l = nl + 1;
                    }
            } else if (body.find("<skipped") != std::string_view::npos) {
                o.result = TestCase::kSkipped;
            }
        }
        if (attribute(tag, "status") == "notrun") o.result = TestCase::kSkipped;
        out.push_back(std::move(o));
        at = end;
    }
    return out;
}

bool outcome_is(const TestOutcome& o, const TestCase& t) {
    if (t.runner == TestCase::kCTest) return o.name == t.id;
    // (VUnit's "lib.tb.test" is classname "lib.tb", name "test"; SVUnit's "counter_ut.test" the same.)
    if (t.runner == TestCase::kHdl) return o.name == t.id || (!o.classname.empty() && o.classname + "." + o.name == t.id);
    if (t.runner == TestCase::kFormal) return false;
    // pytest: "tests/test_a.py::TestK::test_y" is classname "tests.test_a.TestK", name "test_y".
    const size_t sep = t.id.find("::");
    if (sep == std::string::npos || o.name != t.name) return false;
    std::string module = t.id.substr(0, sep);
    if (module.ends_with(".py")) module.resize(module.size() - 3);
    for (char& c : module)
        if (c == '/' || c == '\\') c = '.';
    std::string mid = t.id.substr(sep + 2);
    mid.resize(mid.size() - std::min(mid.size(), t.name.size()));
    for (size_t at = 0; (at = mid.find("::", at)) != std::string::npos;) mid.replace(at, 2, ".");
    std::string cls = module + (mid.empty() ? "" : "." + mid);
    while (!cls.empty() && cls.back() == '.') cls.pop_back();
    return o.classname == cls || o.classname.ends_with("." + cls) || cls.ends_with("." + o.classname);
}

namespace {

std::string whole(const std::string& path, const std::string& dir) {
    if (path.empty()) return path;
    return std::filesystem::path(path[0] == '/' ? path : dir + "/" + path).lexically_normal().string();  // (as a document's path is: no ".." in it)
}

void finish(FileCoverage& c) {
    std::ranges::sort(c.hit);
    std::ranges::sort(c.missed);
    const size_t all = c.hit.size() + c.missed.size();
    c.percent = all ? 100.0 * static_cast<double>(c.hit.size()) / static_cast<double>(all) : 0;
}

}  // namespace

std::vector<std::pair<std::string, FileCoverage>> parse_gcov_json(std::string_view text, const std::string& dir) {
    std::vector<std::pair<std::string, FileCoverage>> out;
    auto file_of = [&](const std::string& path) -> FileCoverage& {
        for (auto& [p, c] : out)
            if (p == path) return c;
        out.emplace_back(path, FileCoverage{});
        return out.back().second;
    };
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = text.substr(at, end - at);
        at = end + 1;
        if (line.find('{') == std::string_view::npos) continue;
        json::Doc doc;
        if (!doc.parse(std::string(line))) continue;
        const std::string cwd(doc.root()["current_working_directory"].str());
        for (const json::Value f : doc.root()["files"]) {
            const std::string path = whole(std::string(f["file"].str()), cwd.empty() ? dir : cwd);
            if (path.empty() || path.starts_with("/usr/") || path.find("/include/c++/") != std::string::npos) continue;  // (the system's headers)
            FileCoverage& c = file_of(path);
            for (const json::Value l : f["lines"]) {
                const u32 n = static_cast<u32>(l["line_number"].number());
                if (!n) continue;
                // (A line in several functions, an inline one's say: run if any ran it.)
                const bool ran = l["count"].number() > 0;
                std::erase(c.missed, n);
                if (ran) {
                    if (std::ranges::find(c.hit, n) == c.hit.end()) c.hit.push_back(n);
                } else if (std::ranges::find(c.hit, n) == c.hit.end()) {
                    c.missed.push_back(n);
                }
            }
        }
    }
    for (auto& [p, c] : out) finish(c);
    return out;
}

std::vector<std::pair<std::string, FileCoverage>> parse_coverage_py(std::string_view text, const std::string& dir) {
    std::vector<std::pair<std::string, FileCoverage>> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value f : doc.root()["files"]) {
        FileCoverage c;
        for (const json::Value n : f["executed_lines"]) c.hit.push_back(static_cast<u32>(n.number()));
        for (const json::Value n : f["missing_lines"]) c.missed.push_back(static_cast<u32>(n.number()));
        finish(c);
        out.emplace_back(whole(std::string(f.key()), dir), std::move(c));
    }
    return out;
}

std::vector<std::pair<std::string, FileCoverage>> parse_lcov(std::string_view text, const std::string& dir) {
    std::vector<std::pair<std::string, FileCoverage>> out;
    std::string file;
    std::map<u32, u64> lines;  // (a line twice, as from two runs merged: its counts added)
    auto done = [&] {
        if (file.empty()) return;
        FileCoverage c;
        for (const auto& [n, count] : lines) (count ? c.hit : c.missed).push_back(n);
        finish(c);
        out.emplace_back(whole(file, dir), std::move(c));
        file.clear(), lines.clear();
    };
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view l = text.substr(at, end - at);
        at = end + 1;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        if (l.starts_with("SF:")) {
            done();
            file = std::string(l.substr(3));
        } else if (l.starts_with("DA:") && !file.empty()) {  // DA:line,count[,checksum]
            u32 n = 0;
            u64 count = 0;
            const auto [p, ec] = std::from_chars(l.data() + 3, l.data() + l.size(), n);
            if (ec != std::errc() || p == l.data() + l.size() || *p != ',' || !n) continue;
            std::from_chars(p + 1, l.data() + l.size(), count);
            lines[n] += count;
        } else if (l == "end_of_record") {
            done();
        }
    }
    done();
    return out;
}

std::vector<std::pair<u32, std::string>> find_test_defs(std::string_view text, bool python) {
    std::vector<std::pair<u32, std::string>> out;
    std::string cls;      // (Python: the Test class the lines are in)
    size_t cls_indent = 0;
    u32 line = 0;
    for (size_t at = 0; at < text.size(); ++line) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view l = text.substr(at, end - at);
        at = end + 1;
        size_t i = 0;
        while (i < l.size() && (l[i] == ' ' || l[i] == '\t')) ++i;
        const std::string_view s = l.substr(i);
        auto ident = [&](std::string_view from, size_t* pos) {
            while (*pos < from.size() && from[*pos] == ' ') ++*pos;
            const size_t b = *pos;
            while (*pos < from.size() && word_char(from[*pos])) ++*pos;
            return std::string(from.substr(b, *pos - b));
        };
        if (python) {
            if (!s.empty() && i <= cls_indent && !cls.empty() && !s.starts_with("#")) cls.clear();
            if (s.starts_with("class ")) {
                size_t p = 6;
                const std::string name = ident(s, &p);
                if (name.starts_with("Test")) cls = name, cls_indent = i;
                continue;
            }
            std::string_view d = s;
            if (d.starts_with("async ")) d.remove_prefix(6);
            if (!d.starts_with("def ")) continue;
            size_t p = 4;
            const std::string name = ident(d, &p);
            if (name.starts_with("test")) out.emplace_back(line, (!cls.empty() && i > cls_indent ? cls + "::" : "") + name);
            continue;
        }
        auto macro = [&](std::string_view m) { return s.starts_with(m) && s.size() > m.size() && (s[m.size()] == '(' || s[m.size()] == ' '); };
        auto quoted_after = [&](size_t from) -> std::string {  // the first string literal from there
            const size_t q = s.find('"', from);
            if (q == std::string_view::npos) return {};
            std::string out_s;
            for (size_t k = q + 1; k < s.size() && s[k] != '"'; ++k) {
                if (s[k] == '\\' && k + 1 < s.size()) ++k;
                out_s += s[k];
            }
            return out_s;
        };
        if (macro("TEST") || macro("TEST_F") || macro("TEST_P") || macro("TYPED_TEST")) {
            size_t p = s.find('(') + 1;
            const std::string a = ident(s, &p);
            while (p < s.size() && (s[p] == ' ' || s[p] == ',')) ++p;
            const std::string b = ident(s, &p);
            if (!a.empty() && !b.empty()) out.emplace_back(line, a + "." + b);
        } else if (macro("TEST_CASE") || macro("TEST_CASE_METHOD") || macro("TEST_CASE_FIXTURE")) {
            const std::string name = quoted_after(s.find('('));
            if (!name.empty()) out.emplace_back(line, name);
        } else if (macro("SCENARIO")) {
            const std::string name = quoted_after(s.find('('));
            if (!name.empty()) out.emplace_back(line, "Scenario: " + name);
        }
    }
    return out;
}

}  // namespace blit
