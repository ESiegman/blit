#include "regexengines.hpp"

#include <algorithm>
#include <map>

#include "utf8.hpp"

namespace blit {

namespace {

const std::string& most() {
    static const std::string s = std::to_string(kRegexMost);
    return s;
}

// ECMAScript, by whichever of Node.js, Bun and Deno is here. It counts in
// UTF-16 units, given here as bytes. It has no (?ims) for a whole pattern:
// one at the start is given as the flags a program would write instead.
std::string ecmascript(bool unicode) {
    return "import fs from 'node:fs';\n"
           "import process from 'node:process';\n"
           "const out = [], say = s => out.push(s);\n"
           "const done = () => fs.writeSync(1, out.join('\\n') + '\\n');\n"
           "const v = process.versions;\n"
           "say('v ' + (v.bun ? 'Bun ' + v.bun : v.deno ? 'Deno ' + v.deno : 'Node.js ' + v.node));\n"
           "const [patternFile, textFile] = process.argv.slice(2);\n"
           "let pattern = fs.readFileSync(patternFile, 'utf8'), flags = 'dg" + std::string(unicode ? "u" : "") + "';\n"
           "const bytes = fs.readFileSync(textFile), text = bytes.toString('utf8');\n"
           "const lead = /^\\(\\?([ims]+)\\)/.exec(pattern);\n"
           "if (lead) {\n"
           "    const f = [...new Set(lead[1])].join('');\n"
           "    pattern = pattern.slice(lead[0].length), flags += f;\n"
           "    say('w ' + lead[0] + ' given as the flags ' + f);\n"
           "}\n"
           "let rx = null;\n"
           "try {\n"
           "    rx = new RegExp(pattern, flags);\n"
           "} catch (e) {\n"
           "    const m = e.message, at = m.lastIndexOf('/: ');\n"
           "    const u = m.lastIndexOf(': ');\n"
           "    say('e -1 ' + (at >= 0 ? m.slice(at + 3) : u >= 0 ? m.slice(u + 2) : m).replaceAll('\\n', ' '));\n"
           "}\n"
           "if (rx && !Buffer.from(text, 'utf8').equals(bytes)) say('x the text is not UTF-8'), rx = null;\n"
           "if (rx) {\n"
           "    const at = new Uint32Array(text.length + 1);\n"
           "    for (let i = 0, b = 0; i < text.length; ) {\n"
           "        const c = text.codePointAt(i), n = c > 0xFFFF ? 2 : 1;\n"
           "        for (let k = 0; k < n; ++k) at[i + k] = b;\n"
           "        b += c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4, i += n, at[i] = b;\n"
           "    }\n"
           "    const names = [];\n"
           "    for (let i = 0, g = 0, set = false; i < pattern.length; ++i) {\n"
           "        const c = pattern[i];\n"
           "        if (c === '\\\\') ++i;\n"
           "        else if (set) set = c !== ']';\n"
           "        else if (c === '[') set = true;\n"
           "        else if (c === '(' && pattern[i + 1] !== '?') ++g;\n"
           "        else if (c === '(' && /^<[^=!]/.test(pattern.slice(i + 2, i + 4))) names[++g] = pattern.slice(i + 3, pattern.indexOf('>', i));\n"
           "    }\n"
           "    let n = 0;\n"
           "    for (const m of text.matchAll(rx)) {\n"
           "        if (n++ === " + most() + ") { say('more'); break; }\n"
           "        say(`m ${at[m.indices[0][0]]} ${at[m.indices[0][1]]}`);\n"
           "        for (let g = 1; g < m.length; ++g) say(m.indices[g] ? `g ${names[g] ?? '-'} ${at[m.indices[g][0]]} ${at[m.indices[g][1]]}` : 'g - -1 -1');\n"
           "    }\n"
           "}\n"
           "done();\n";
}

constexpr const char* kEcmaRun =
    "for p in node bun; do command -v \"$p\" >/dev/null 2>&1 && exec \"$p\" run.mjs \"$@\"; done\n"
    "command -v deno >/dev/null 2>&1 && exec deno run --quiet --allow-read run.mjs \"$@\"\n"
    "echo 'n node, bun or deno'\n";

// RE2 through its own C++, built once; else through its Python package
// (google-re2). Both go from match to match as RE2's GlobalReplace does.
std::string re2_cpp() {
    return "#include <re2/re2.h>\n"
           "#include <cstdio>\n"
           "#include <fstream>\n"
           "#include <iterator>\n"
           "#include <string>\n"
           "#include <vector>\n"
           "static std::string all(const char* path) {\n"
           "    std::ifstream in(path, std::ios::binary);\n"
           "    return {std::istreambuf_iterator<char>(in), {}};\n"
           "}\n"
           "int main(int argc, char** argv) {\n"
           "    if (argc < 3) return 0;\n"
           "    const std::string pattern = all(argv[1]), text = all(argv[2]);\n"
           "    RE2::Options o;\n"
           "    o.set_log_errors(false);\n"
           "    const RE2 re(pattern, o);\n"
           "    if (!re.ok()) return std::printf(\"e -1 %s\\n\", re.error().c_str()), 0;\n"
           "    const int groups = re.NumberOfCapturingGroups();\n"
           "    std::vector<re2::StringPiece> g(static_cast<size_t>(groups) + 1);\n"
           "    const auto& names = re.CapturingGroupNames();\n"
           "    size_t from = 0, last = std::string::npos, n = 0;\n"
           "    while (from <= text.size() && re.Match(text, from, text.size(), RE2::UNANCHORED, g.data(), groups + 1)) {\n"
           "        const size_t s = static_cast<size_t>(g[0].data() - text.data()), e = s + g[0].size();\n"
           "        if (s == e && s == last) {\n"
           "            for (++from; from < text.size() && (text[from] & 0xC0) == 0x80;) ++from;\n"
           "            continue;\n"
           "        }\n"
           "        if (n++ == " + most() + ") return std::printf(\"more\\n\"), 0;\n"
           "        std::printf(\"m %zu %zu\\n\", s, e);\n"
           "        for (int i = 1; i <= groups; ++i) {\n"
           "            const auto name = names.find(i);\n"
           "            const auto& p = g[static_cast<size_t>(i)];\n"
           "            const long long at = p.data() ? p.data() - text.data() : -1;\n"
           "            std::printf(\"g %s %lld %lld\\n\", name == names.end() ? \"-\" : name->second.c_str(), at, at < 0 ? -1 : at + static_cast<long long>(p.size()));\n"
           "        }\n"
           "        from = last = e;\n"
           "    }\n"
           "}\n";
}

std::string re2_python() {
    return "import sys\n"
           "import re2\n"
           "from importlib import metadata\n"
           "print('v RE2 (google-re2 ' + metadata.version('google-re2') + ')')\n"
           "pat = open(sys.argv[1], 'rb').read()\n"
           "s = open(sys.argv[2], 'rb').read()\n"
           "try:\n"
           "    o = re2.Options()\n"
           "    o.log_errors = False\n"
           "    rx = re2.compile(pat, o)\n"
           "except re2.error as e:\n"
           "    m = e.args[0] if e.args else ''\n"
           "    print('e -1', m.decode('utf-8', 'replace') if isinstance(m, bytes) else m)\n"
           "    sys.exit(0)\n"
           "names = {v: k if isinstance(k, str) else k.decode() for k, v in rx.groupindex.items()}\n"
           "at, last, n = 0, -1, 0\n"
           "while at <= len(s):\n"
           "    m = rx.search(s, at)\n"
           "    if not m:\n"
           "        break\n"
           "    if m.start() == m.end() == last:\n"
           "        at += 1\n"
           "        while at < len(s) and s[at] & 0xC0 == 0x80:\n"
           "            at += 1\n"
           "        continue\n"
           "    if n == " + most() + ":\n"
           "        print('more')\n"
           "        break\n"
           "    n += 1\n"
           "    print('m', m.start(), m.end())\n"
           "    for g in range(1, rx.groups + 1):\n"
           "        print('g', names.get(g, '-'), m.start(g), m.end(g))\n"
           "    at = last = m.end()\n";
}

constexpr const char* kRe2Build =
    "[ run -nt run.cpp ] && ./run 2>/dev/null && exit 0\n"
    "rm -f run\n"
    "cxx=$(command -v c++ || command -v g++ || command -v clang++)\n"
    "if [ -n \"$cxx\" ]; then\n"
    "  for flags in \"$(pkg-config --cflags --libs re2 2>/dev/null)\" -lre2 '-I/opt/homebrew/include -L/opt/homebrew/lib -lre2' '-I/usr/local/include -L/usr/local/lib -lre2'; do\n"
    "    [ -n \"$flags\" ] && \"$cxx\" -std=c++17 -O1 run.cpp -o \"run.$$\" $flags >/dev/null 2>&1 && mv \"run.$$\" run && exit 0\n"
    "  done\n"
    "fi\n"
    "\"$PY\" -c 'import re2; re2.Options' >/dev/null 2>&1 && exit 0\n"
    "echo 'n the RE2 library and a C++ compiler, or the Python package google-re2'\n";
constexpr const char* kRe2Run =
    "[ -x run ] || exec \"$PY\" run.py \"$@\"\n"
    "v=$(pkg-config --modversion re2 2>/dev/null); echo \"v RE2${v:+ }$v\"\n"
    "exec ./run \"$@\"\n";

std::string rust_main() {
    return "use std::io::Write;\n"
           "macro_rules! run {\n"
           "    ($re:ident, $text:expr, $out:ident) => {{\n"
           "        let names: Vec<_> = $re.capture_names().collect();\n"
           "        for (n, c) in $re.captures_iter($text).enumerate() {\n"
           "            if n == " + most() + " {\n"
           "                writeln!($out, \"more\").unwrap();\n"
           "                break;\n"
           "            }\n"
           "            let m = c.get(0).unwrap();\n"
           "            writeln!($out, \"m {} {}\", m.start(), m.end()).unwrap();\n"
           "            for g in 1..c.len() {\n"
           "                let name = names[g].unwrap_or(\"-\");\n"
           "                match c.get(g) {\n"
           "                    Some(m) => writeln!($out, \"g {} {} {}\", name, m.start(), m.end()).unwrap(),\n"
           "                    None => writeln!($out, \"g {} -1 -1\", name).unwrap(),\n"
           "                }\n"
           "            }\n"
           "        }\n"
           "    }};\n"
           "}\n"
           "fn main() {\n"
           "    let args: Vec<String> = std::env::args().collect();\n"
           "    let pattern = std::fs::read_to_string(&args[1]).unwrap();\n"
           "    let bytes = std::fs::read(&args[2]).unwrap();\n"
           "    let mut out = std::io::BufWriter::new(std::io::stdout());\n"
           "    let bad = |e: regex::Error| {\n"
           "        let s = e.to_string();\n"
           "        let last = s.lines().last().unwrap_or(\"\");\n"
           "        println!(\"e -1 {}\", last.strip_prefix(\"error: \").unwrap_or(last));\n"
           "    };\n"
           "    match std::str::from_utf8(&bytes) {\n"
           "        Ok(text) => match regex::Regex::new(&pattern) {\n"
           "            Ok(re) => run!(re, text, out),\n"
           "            Err(e) => bad(e),\n"
           "        },\n"
           "        Err(_) => match regex::bytes::Regex::new(&pattern) {\n"
           "            Ok(re) => run!(re, &bytes, out),\n"
           "            Err(e) => bad(e),\n"
           "        },\n"
           "    }\n"
           "}\n";
}

constexpr const char* kRustBuild =
    "command -v cargo >/dev/null 2>&1 || { echo 'n cargo'; exit 0; }\n"
    "[ target/release/run -nt src/main.rs ] && exit 0\n"
    "cargo build --release --quiet --target-dir target 2>err && exit 0\n"
    "echo \"x cargo could not build it: $(sed -n 's/^error: //p' err | head -n 1)\"\n";
constexpr const char* kRustRun =
    "sed -n '/^name = \"regex\"$/{n;s/^version = \"\\(.*\\)\"$/v regex \\1/p;}' Cargo.lock 2>/dev/null\n"
    "exec target/release/run \"$@\"\n";

}  // namespace

std::span<const RegexEngine> regex_engines() {
    static const std::vector<RegexEngine> kEngines = {
        {"python", "Python", {{"run.py", "import sys\nprint('v Python ' + sys.version.split()[0])\n" + regex_script()}}, nullptr,
         "command -v \"$PY\" >/dev/null 2>&1 || { echo 'n python3'; exit 0; }\nexec \"$PY\" run.py \"$@\"\n"},
        {"pcre2", "PCRE2", {}, nullptr, "exec \"$BLIT\" --regex-pcre2 \"$@\"\n"},
        {"ecmascript", "ECMAScript", {{"run.mjs", ecmascript(false)}}, nullptr, kEcmaRun},
        {"ecmascript-u", "ECMAScript /u", {{"run.mjs", ecmascript(true)}}, nullptr, kEcmaRun},
        {"re2", "RE2", {{"run.cpp", re2_cpp()}, {"run.py", re2_python()}}, kRe2Build, kRe2Run},
        {"rust", "Rust", {{"Cargo.toml", "[package]\nname = \"run\"\nversion = \"0.0.0\"\nedition = \"2021\"\n\n[dependencies]\nregex = \"1\"\n\n[workspace]\n"}, {"src/main.rs", rust_main()}}, kRustBuild, kRustRun},
    };
    return kEngines;
}

RegexOutcome regex_outcome(std::string_view out) {
    RegexOutcome o;
    o.state = RegexOutcome::kRan;
    o.run = regex_parse(out);
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        const std::string_view l = out.substr(at, nl - at);
        at = nl + 1;
        if (l.size() < 3 || l[1] != ' ') continue;
        const std::string rest(l.substr(2));
        switch (l[0]) {
            case 'v': o.version = rest; break;
            case 'w': o.note = rest; break;
            case 'n': o.state = RegexOutcome::kMissing, o.why = rest; break;
            case 'x': o.state = RegexOutcome::kStopped, o.why = rest; break;
            default: break;
        }
    }
    return o;
}

// ---------------------------------------------------------------- the page

namespace {

using Groups = std::vector<std::vector<size_t>>;  // the engines (their numbers) that gave each answer

bool same_match(const PyReMatch& a, const PyReMatch& b) {
    return a.start == b.start && a.end == b.end &&
           std::ranges::equal(a.groups, b.groups, [](const PyReGroup& x, const PyReGroup& y) { return x.start == y.start && x.end == y.end; });
}

bool same_answer(const PyReRun& a, const PyReRun& b) {
    if (a.error.empty() != b.error.empty()) return false;
    return !a.error.empty() || (a.more == b.more && std::ranges::equal(a.matches, b.matches, same_match));  // (each says an error in its own words)
}

Groups answers(std::span<const RegexOutcome> o) {
    Groups g;
    for (size_t i = 0; i < o.size(); ++i) {
        if (o[i].state != RegexOutcome::kRan) continue;
        const auto it = std::ranges::find_if(g, [&](const std::vector<size_t>& s) { return same_answer(o[s[0]].run, o[i].run); });
        if (it == g.end()) g.push_back({i});
        else it->push_back(i);
    }
    return g;
}

std::string names(const std::vector<size_t>& engines) {
    std::string s;
    for (const size_t i : engines) s += (s.empty() ? "" : ", ") + std::string(regex_engines()[i].name);
    return s;
}

std::string count(const PyReRun& r) {
    const size_t n = r.matches.size();
    return n == 0 ? "no match" : std::to_string(n) + (r.more ? "+" : "") + (n == 1 ? " match" : " matches");
}

// Each table's cells filled with spaces to its columns' widths: the page is
// read as text in the Docs tab.
std::string lined_up(std::string_view md) {
    std::string out;
    std::vector<std::vector<std::string_view>> rows;
    auto cells = [](std::string_view s) {
        size_t n = 0;
        for (size_t at = 0; at < s.size();) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at);
            n += cp_width(d.cp), at += d.len;
        }
        return n;
    };
    auto flush = [&] {
        std::vector<size_t> wide;
        for (const auto& r : rows)
            for (size_t c = 0; c < r.size(); ++c) {
                if (c == wide.size()) wide.push_back(3);
                if (c + 1 < r.size()) wide[c] = std::max(wide[c], cells(r[c]));  // (the last one ends where it ends)
            }
        for (size_t i = 0; i < rows.size(); ++i) {
            out += '|';
            for (size_t c = 0; c < rows[i].size(); ++c) {
                const std::string_view s = rows[i][c];
                if (i == 1) out += " " + std::string(wide[c], '-') + " |";  // (the row of dashes)
                else out += " " + std::string(s) + std::string(wide[c] > cells(s) && c + 1 < rows[i].size() ? wide[c] - cells(s) : 0, ' ') + " |";
            }
            out += '\n';
        }
        rows.clear();
    };
    for (size_t at = 0; at < md.size();) {
        const size_t nl = std::min(md.find('\n', at), md.size());
        const std::string_view l = md.substr(at, nl - at);
        at = nl + 1;
        if (!l.starts_with('|')) {
            flush();
            (out += l) += '\n';
            continue;
        }
        std::vector<std::string_view>& row = rows.emplace_back();
        size_t from = 1;
        for (size_t k = 1; k < l.size(); ++k) {
            if (l[k] == '\\') {
                ++k;
            } else if (l[k] == '|') {
                std::string_view c = l.substr(from, k - from);
                while (c.starts_with(' ')) c.remove_prefix(1);
                while (c.ends_with(' ')) c.remove_suffix(1);
                row.push_back(c), from = k + 1;
            }
        }
    }
    flush();
    return out;
}

std::string_view part(std::string_view text, long a, long b) {
    if (a < 0 || b < a || static_cast<size_t>(b) > text.size()) return {};
    return text.substr(static_cast<size_t>(a), static_cast<size_t>(b - a));
}

// Where the answers with matches differ: a row for each place a match
// starts in some and not, or not the same, in others.
std::string differences(std::span<const RegexOutcome> o, const Groups& all, std::string_view text, const std::string& path, u32 first_line) {
    Groups g;
    for (const std::vector<size_t>& s : all)
        if (o[s[0]].run.error.empty()) g.push_back(s);
    if (g.size() < 2) return {};
    long until = -1;  // (past where a list was cut short, nothing can be said)
    std::map<long, std::vector<std::vector<const PyReMatch*>>> at;
    for (size_t k = 0; k < g.size(); ++k) {
        const PyReRun& r = o[g[k][0]].run;
        for (const PyReMatch& m : r.matches) {
            std::vector<std::vector<const PyReMatch*>>& row = at[m.start];
            row.resize(g.size());
            row[k].push_back(&m);
        }
        if (r.more && !r.matches.empty()) until = until < 0 ? r.matches.back().start : std::min(until, r.matches.back().start);
    }
    std::string md = "## Where they differ\n\n|", sep = "|";
    for (const std::vector<size_t>& s : g) md += " " + names(s) + " |", sep += "---|";
    md += " line:column |\n" + sep + "---|\n";
    constexpr size_t kRows = 100;
    size_t rows = 0, counted = 0, line_at = 0;
    u32 line = first_line;
    for (const auto& [start, found] : at) {
        if (start < 0 || static_cast<size_t>(start) > text.size() || (until >= 0 && start > until)) continue;
        for (; counted < static_cast<size_t>(start); ++counted)
            if (text[counted] == '\n') ++line, line_at = counted + 1;
        const bool same = std::ranges::all_of(found, [&](const auto& f) { return std::ranges::equal(f, found[0], [](const PyReMatch* a, const PyReMatch* b) { return same_match(*a, *b); }); });
        if (same) continue;
        if (++rows > kRows) continue;
        // (the same text matched by all: it is the groups that differ)
        const bool groups = std::ranges::all_of(found, [&](const auto& f) { return std::ranges::equal(f, found[0], [](const PyReMatch* a, const PyReMatch* b) { return a->start == b->start && a->end == b->end; }); });
        const std::string l = std::to_string(line);
        const auto column = std::ranges::count_if(text.substr(line_at, static_cast<size_t>(start) - line_at), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }) + 1;
        md += "|";
        for (const auto& f : found) {
            std::string c;
            for (const PyReMatch* m : f) {
                c += (c.empty() ? "" : ", then ") + regex_cell(part(text, m->start, m->end));
                if (!groups) continue;
                for (size_t k = 0; k < m->groups.size(); ++k)
                    c += (k ? ", " : " with ") + std::to_string(k + 1) + ": " + (m->groups[k].start < 0 ? std::string("\xE2\x80\x94") : regex_cell(part(text, m->groups[k].start, m->groups[k].end)));
            }
            md += " " + (c.empty() ? std::string("\xE2\x80\x94") : c) + " |";
        }
        const std::string place = l + ":" + std::to_string(column);
        md += " " + (path.empty() ? place : "[" + place + "](" + path + "#L" + l + ")") + " |\n";
    }
    if (!rows) return "## Where they differ\n\nOnly after the first " + most() + " matches, which is as far as each is listed.\n\n";
    if (rows > kRows) md += "\nAnd " + std::to_string(rows - kRows) + " more places.\n";
    return md + "\n";
}

}  // namespace

std::string regex_engines_summary(std::span<const RegexOutcome> o) {
    const Groups g = answers(o);
    size_t ran = 0;
    for (const std::vector<size_t>& s : g) ran += s.size();
    if (ran == 0) return "no engine answered";
    if (g.size() == 1) {
        const PyReRun& r = o[g[0][0]].run;
        return (ran == 1 ? std::string("one engine answered: ") : "all " + std::to_string(ran) + " engines that answered agree: ") + (r.error.empty() ? count(r) : "it does not compile");
    }
    return "the engines differ: " + std::to_string(g.size()) + " answers from " + std::to_string(ran) + " engines";
}

std::string regex_engines_markdown(std::span<const RegexOutcome> o, std::string_view pattern, std::string_view text, const std::string& path, u32 first_line) {
    std::string md = "# Regular expression in each engine\n\n`` " + std::string(pattern) + " ``\n\n";
    const size_t waiting = static_cast<size_t>(std::ranges::count(o, RegexOutcome::kRunning, &RegexOutcome::state));
    if (waiting) md += "Still trying " + std::to_string(waiting) + (waiting == 1 ? " engine" : " engines") + ".\n\n";
    else if (std::string s = regex_engines_summary(o); !s.empty()) s[0] = static_cast<char>(s[0] - 'a' + 'A'), md += "**" + s + "**, on " + std::to_string(text.size()) + " bytes" + (path.empty() ? std::string() : " of " + path.substr(path.rfind('/') + 1)) + ".\n\n";
    md += "| engine | run by | answer |\n|---|---|---|\n";
    for (size_t i = 0; i < o.size(); ++i) {
        const RegexOutcome& x = o[i];
        std::string a;
        switch (x.state) {
            case RegexOutcome::kRunning: a = "\xE2\x80\xA6"; break;
            case RegexOutcome::kMissing: a = "not tried: it needs " + regex_escaped(x.why); break;
            case RegexOutcome::kStopped: a = "stopped: " + regex_escaped(x.why); break;
            case RegexOutcome::kRan:
                a = x.run.error.empty() ? count(x.run) : "does not compile: " + regex_escaped(x.run.error) + (x.run.error_at >= 0 ? " (at " + std::to_string(x.run.error_at + 1) + ")" : "");
                break;
        }
        if (!x.note.empty()) a += "; " + regex_escaped(x.note);
        md += "| " + std::string(regex_engines()[i].name) + " | " + regex_escaped(x.version) + " | " + a + " |\n";
    }
    md += "\n";
    const Groups g = answers(o);
    md += differences(o, g, text, path, first_line);
    for (const std::vector<size_t>& s : g)
        if (const PyReRun& r = o[s[0]].run; !r.matches.empty()) {
            md += "## Matches (" + names(s) + ")\n\n" + regex_matches_table(r, text, path, first_line);
            break;
        }
    return lined_up(md);
}

}  // namespace blit
