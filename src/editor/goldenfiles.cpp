#include "goldenfiles.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// How a file a test wrote is named after the expected one: `got` in its
// name, `want` in its place. `fresh`: such a file is a test's even with no
// expected one there yet.
struct Naming {
    std::string_view got, want;
    bool fresh = false;
};
constexpr Naming kNamings[] = {
    {".received.", ".approved.", true},  // (ApprovalTests)
    {".received.", ".verified."},        // (Verify)
    {".received", ".approved", true},
    {".snap.new", ".snap", true},        // (insta)
    {".actual.", ".expected."}, {".actual.", ".golden."}, {".actual.", "."},
    {".actual", ".expected"},   {".actual", ".golden"},   {".actual", ""},
    {"-actual.", "-expected."}, {"-actual.", "-golden."}, {"-actual.", "."},
    {"_actual.", "_expected."}, {"_actual.", "_golden."}, {"_actual.", "."},
    {".got", ".expected"},      {".got", ".golden"},      {".got", ".want"},     {".got", ""},
    {".out", ".expected"},      {".out", ".golden"},      {".out", ".exp"},      {".out", ".ok"},
};
constexpr std::string_view kGotFolders[] = {"actual", "received"};
constexpr std::string_view kWantFolders[] = {"expected", "golden", "goldens", "approved"};

// The folders and names expected files have.
constexpr const char* kGoldenFolders[] = {"golden",   "goldens",  "golden_files", "__snapshots__", "snapshots", "__snapshot__", "snapshot", "expected", "testdata",
                                          "test_data", "approved", "baseline",     "baselines",     "reference", "references",   "fixtures"};
constexpr const char* kGoldenNames[] = {"*.golden", "*.golden.*", "*_golden.*", "*-golden.*", "*.expected", "*.expected.*", "*_expected.*", "*-expected.*", "*.exp", "*.snap", "*.ambr", "*.approved.*", "*.verified.*"};
constexpr std::string_view kSkipped =
    "-type d \\( -name .git -o -name .hg -o -name .svn -o -name node_modules -o -name .venv -o -name venv -o -name __pycache__ -o -name '.*_cache' -o -name .tox -o -name .nox -o -name .hypothesis "
    "-o -name target -o -name build -o -name 'build-*' -o -name 'cmake-build-*' -o -name _deps \\) -prune -o ";

// A line that starts one of a file's snapshots, and the snapshot's name:
// syrupy's, Jest's and Vitest's, snapshottest's.
bool heading(std::string_view l, std::string* name) {
    for (const auto& [lead, end] : {std::pair<std::string_view, std::string_view>{"# name: ", ""}, {"exports[`", "`]"}, {"snapshots['", "']"}}) {
        if (!l.starts_with(lead)) continue;
        l.remove_prefix(lead.size());
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.remove_suffix(1);
        if (!end.empty()) l = l.substr(0, l.rfind(end));
        *name = std::string(l);
        return true;
    }
    return false;
}

// A name with a verb and what it is done to, in capitals or not:
// UPDATE_GOLDEN, REGENERATE_SNAPSHOTS, --update-expected.
bool says_update(std::string_view name) {
    std::string n(name);
    for (char& c : n) c = c == '-' ? '_' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (n == "FORCE_REGEN" || n == "REGEN_ALL" || n == "BLESS" || n == "REGEN_GOLDEN") return true;
    bool verb = false, noun = false;
    for (const std::string_view w : str_split(n, '_')) {
        for (const std::string_view v : {"UPDATE", "REGEN", "REGENERATE", "OVERWRITE", "ACCEPT", "REWRITE", "BLESS", "REBASELINE", "GENERATE", "WRITE"}) verb = verb || w == v;
        for (const std::string_view v : {"GOLDEN", "SNAPSHOT", "EXPECTED", "EXPECT", "BASELINE", "REFERENCE", "APPROVED", "FIXTURE"}) noun = noun || w == v || (w.size() == v.size() + 1 && w.starts_with(v) && w.back() == 'S');
    }
    return verb && noun;
}

void add_new(std::vector<std::string>* to, std::string_view s) {
    if (std::ranges::find(*to, s) == to->end()) to->emplace_back(s);
}

}  // namespace

std::vector<std::string> golden_expected_of(const std::string& path, int* fresh) {
    *fresh = -1;
    std::vector<std::string> out;
    const size_t slash = path.rfind('/') + 1;
    const std::string dir = path.substr(0, slash), name = path.substr(slash);
    for (const Naming& n : kNamings) {
        const size_t at = name.rfind(n.got);
        if (at == std::string::npos || at == 0 || (n.got.back() != '.' && at + n.got.size() != name.size())) continue;
        if (n.fresh && *fresh < 0) *fresh = static_cast<int>(out.size());
        out.push_back(dir + name.substr(0, at) + std::string(n.want) + name.substr(at + n.got.size()));
    }
    for (const std::string_view got : kGotFolders) {
        const std::string part = "/" + std::string(got) + "/";
        const size_t at = ("/" + dir).rfind(part);
        if (at == std::string::npos) continue;
        for (const std::string_view want : kWantFolders) out.push_back(path.substr(0, at) + std::string(want) + path.substr(at + got.size()));
    }
    return out;
}

std::string golden_received_text(const std::string& path, std::string text) {
    if (!path.ends_with(".snap.new") || !text.starts_with("---\n")) return text;
    const size_t end = text.find("\n---\n", 3);
    const size_t at = text.find("\nassertion_line: ");
    if (end == std::string::npos || at == std::string::npos || at > end) return text;
    text.erase(at, text.find('\n', at + 1) - at);
    return text;
}

std::string golden_received_sh() {
    std::string names;
    for (const Naming& n : kNamings) {
        const std::string one = " -name '*" + std::string(n.got) + (n.got.back() == '.' ? "*'" : "'");
        if (names.find(one + " ") == std::string::npos) names += (names.empty() ? "" : "-o") + one + " ";
    }
    for (const std::string_view f : kGotFolders) names += "-o -path '*/" + std::string(f) + "/*' ";
    return "find . " + std::string(kSkipped) + "-type f \\(" + names + "\\) -print 2>/dev/null | head -2000";
}

std::vector<std::string> golden_options(std::string_view help) {
    std::vector<std::string> out;
    for (size_t at = 0; (at = help.find("--", at)) != std::string_view::npos;) {
        const bool starts = at == 0 || help[at - 1] == ' ' || help[at - 1] == '\n' || help[at - 1] == ',' || help[at - 1] == '\t';
        size_t end = at + 2;
        while (end < help.size() && (std::isalnum(static_cast<unsigned char>(help[end])) || help[end] == '-' || help[end] == '_')) ++end;
        const std::string_view word = help.substr(at, end - at);
        // (Where it is listed: first on its line, or after its short form.)
        const size_t line = at == 0 ? 0 : help.rfind('\n', at - 1) + 1;
        const std::string_view before = help.substr(line, at - line);
        const bool listed = std::ranges::all_of(before, [](char c) { return c == ' ' || c == '\t'; }) || (before.find_first_not_of(' ') != std::string_view::npos && before[before.find_first_not_of(' ')] == '-');
        if (starts && listed && (end == help.size() || (help[end] != '=' && help[end] != '[')) && says_update(word.substr(2))) add_new(&out, word);
        at = end;
    }
    // (syrupy's --snapshot-update-new-only is another wish than --snapshot-update.)
    const std::vector<std::string> all = out;
    std::erase_if(out, [&](const std::string& o) { return std::ranges::any_of(all, [&](const std::string& s) { return o.starts_with(s + "-"); }); });
    return out;
}

std::vector<std::string> golden_variables(std::string_view lines) {
    std::vector<std::string> out;
    for (const std::string_view l : str_split(lines, '\n')) {
        if (l.find("env") == std::string_view::npos && l.find("ENV") == std::string_view::npos) continue;
        for (size_t i = 0; i < l.size();) {
            if (!std::isupper(static_cast<unsigned char>(l[i])) || (i && (std::isalnum(static_cast<unsigned char>(l[i - 1])) || l[i - 1] == '_'))) {
                ++i;
                continue;
            }
            size_t end = i;
            while (end < l.size() && (std::isupper(static_cast<unsigned char>(l[end])) || std::isdigit(static_cast<unsigned char>(l[end])) || l[end] == '_')) ++end;
            // (A name of its own: in quotes, or process.env's, ENV's.)
            const char lead = i ? l[i - 1] : ' ';
            if ((lead == '"' || lead == '\'' || lead == '.' || lead == ':') && says_update(l.substr(i, end - i))) add_new(&out, l.substr(i, end - i));
            i = std::max(end, i + 1);
        }
    }
    return out;
}

std::string golden_variables_sh() {
    std::string skip;
    for (const char* d : {".git", "node_modules", ".venv", "venv", "target", "build", "build-*", "cmake-build-*", "_deps", "site-packages", "third_party", ".tox"}) skip += " --exclude-dir=" + sh_word(d);
    std::string only;
    for (const char* e : {"c", "cc", "cpp", "cxx", "h", "hh", "hpp", "py", "js", "ts", "jsx", "tsx", "mjs", "rs", "go", "sh"}) only += " --include='*." + std::string(e) + "'";
    return "grep -rIhE" + skip + only + " 'getenv|environ|env::var|process\\.env|Getenv' . 2>/dev/null | head -c 4000000";
}

GoldenWords golden_words(std::string_view typed) {
    GoldenWords out;
    for (const std::string_view w : str_split(typed, ' ')) {
        if (w.empty()) continue;
        const size_t eq = w.find('=');
        const bool name = eq != std::string_view::npos && eq > 0 && std::ranges::all_of(w.substr(0, eq), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
        (name ? out.env : out.args).emplace_back(w);
    }
    return out;
}

std::string golden_trial_sh(const std::string& root, const std::string& work, const std::vector<std::string>& globs, const std::string& run) {
    std::string which;
    auto add = [&](const std::string& test) { which += (which.empty() ? "" : " -o ") + test; };
    for (const char* f : kGoldenFolders) add("-path '*/" + std::string(f) + "/*'");
    for (const char* n : kGoldenNames) add("-name '" + std::string(n) + "'");
    add("-path '*/test_*/*' ! -name '*.py'");  // (pytest-regressions': a folder named after its test file)
    for (const std::string& g : globs) add((g.find('/') == std::string::npos ? "-name " : "-path ") + sh_quote(g.find('/') == std::string::npos || g.starts_with("./") || g.starts_with("*") ? g : "./" + g));
    // (Kept first: each expected file there, and those git has with changes
    // of their own. One git has as it was committed comes back from git.
    // The kept ones are compared by what is in them, the rest by their time.)
    const std::string script = R"SH(cd ROOT || exit 1
d=WORK
g='git -c core.quotepath=off'
golden() { find . SKIP-type f \( WHICH \) -print; }
sorted() { LC_ALL=C sort -u; }
sums() { tr '\n' '\0' <"$d/before" | xargs -0 cksum 2>/dev/null | sorted; }
rm -rf "$d"; mkdir -p "$d/old" "$d/new" || exit 1
golden | sorted >"$d/before"
: >"$d/tracked"
if $g rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    $g ls-files | sed 's|^|./|' | sorted >"$d/tracked"
    $g diff --name-only --relative | sed 's|^|./|' | while IFS= read -r f; do [ ! -f "$f" ] || printf '%s\n' "$f"; done >"$d/dirty"
    cat "$d/dirty" >>"$d/before"
    sorted <"$d/before" >"$d/kept" && mv "$d/kept" "$d/before"
fi
if [ "$(wc -l <"$d/before")" -gt 50000 ]; then echo "blit: more than 50,000 files here may be expected ones: nothing was run"; exit 1; fi
if [ -s "$d/before" ]; then
    tar -cf "$d/old.tar" -T "$d/before" && (cd "$d/old" && tar -xf ../old.tar) || { echo "blit: the expected files could not be kept first: nothing was run"; exit 1; }
    rm -f "$d/old.tar"
fi
keep() { mkdir -p "$d/new/$(dirname "$1")" && cp "$1" "$d/new/$1"; }
back() {
    trap - EXIT; trap '' HUP INT TERM
    cd ROOT || exit 1
    find . SKIP-type f -newer "$d/stamp" -print | sorted >"$d/touched"
    golden | sorted >"$d/after"
    while IFS= read -r f; do
        [ ! -f "$f" ] || continue
        mkdir -p "$(dirname "$f")" && cp -p "$d/old/$f" "$f" && printf 'D\t%s\n' "$f"
    done <"$d/before" >"$d/changes"
    sums >"$d/sums.after"
    LC_ALL=C comm -13 "$d/sums" "$d/sums.after" | cut -d' ' -f3- | sorted | while IFS= read -r f; do
        cmp -s "$d/old/$f" "$f" && continue
        keep "$f" && cat "$d/old/$f" >"$f" && touch -r "$d/old/$f" "$f" && printf 'M\t%s\n' "$f"
    done >>"$d/changes"
    LC_ALL=C comm -13 "$d/before" "$d/touched" >"$d/others"
    LC_ALL=C comm -12 "$d/others" "$d/tracked" | while IFS= read -r f; do
        mkdir -p "$d/old/$(dirname "$f")" && $g cat-file --filters ":$f" >"$d/old/$f" 2>/dev/null || { rm -f "$d/old/$f"; continue; }
        cmp -s "$d/old/$f" "$f" && continue
        keep "$f" && cat "$d/old/$f" >"$f" && printf 'M\t%s\n' "$f"
    done >>"$d/changes"
    LC_ALL=C comm -23 "$d/others" "$d/tracked" >"$d/fresh"
    LC_ALL=C comm -12 "$d/fresh" "$d/after" | while IFS= read -r f; do
        keep "$f" && rm -f "$f" && printf 'A\t%s\n' "$f"
        rmdir "$(dirname "$f")" 2>/dev/null
    done >>"$d/changes"
    : >"$d/done"
}
sums >"$d/sums"
: >"$d/stamp"
n=0  # (a file written in the same tick of the clock would not be newer)
while : >"$d/tick"; [ -z "$(find "$d/tick" -newer "$d/stamp")" ] && [ $n -lt 40 ]; do sleep 0.05; n=$((n + 1)); done
trap back EXIT; trap 'exit 129' HUP; trap 'exit 130' INT; trap 'exit 143' TERM
echo "blit: the tests run once to see what they would write; the expected files are then put back"
{ RUN
}
exit $?)SH";
    std::string out;
    for (size_t at = 0; at < script.size();) {  // (its four words, each once put in not looked through again)
        size_t next = script.size();
        std::string_view word;
        for (const std::string_view w : {"ROOT", "WORK", "SKIP", "WHICH", "RUN"})
            if (const size_t p = script.find(w, at); p < next) next = p, word = w;
        out += script.substr(at, next - at);
        if (word.empty()) break;
        out += word == "ROOT" ? sh_word(root) : word == "WORK" ? sh_word(work) : word == "SKIP" ? std::string(kSkipped) : word == "WHICH" ? which : run;
        at = next + word.size();
    }
    return "sh -c " + sh_quote(out);
}

std::vector<GoldenTouched> golden_touched(std::string_view changes) {
    std::vector<GoldenTouched> out;
    for (const std::string_view l : str_split(changes, '\n'))
        if (l.size() > 4 && l[1] == '\t' && l.substr(2, 2) == "./" && (l[0] == 'M' || l[0] == 'A' || l[0] == 'D')) out.push_back({l[0], std::string(l.substr(4))});
    std::ranges::sort(out, {}, &GoldenTouched::path);
    return out;
}

GoldenFile golden_file(std::string path, std::string received, const std::string* before, const std::string* after) {
    GoldenFile f = pick_file(std::move(path), before, after, heading);
    f.received = std::move(received);
    return f;
}

PickPage golden_page(const std::vector<GoldenFile>& files, const std::string& keys, const std::function<std::string(const std::string&)>& shown) {
    return pick_page(files, {"expected file", "Reject", "rejected", "new", "no longer written", keys, heading}, shown);
}

}  // namespace blit
