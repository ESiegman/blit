#include "misra.hpp"
#include "json.hpp"
#include "shell.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <set>


namespace blit {

namespace {

// A word for sh: as it is when it is plain (= + , too), else quoted (shell.hpp).
std::string qw(std::string_view w) { return sh_word(w, "=+,"); }

// "10.4" before "10.10", "2.1" before "10.1".
bool rule_less(const std::string& a, const std::string& b) {
    auto parts = [](const std::string& s) {
        std::vector<long> v;
        size_t i = 0;
        while (i < s.size()) {
            if (s[i] >= '0' && s[i] <= '9') {
                long n = 0;
                while (i < s.size() && s[i] >= '0' && s[i] <= '9') n = n * 10 + (s[i++] - '0');
                v.push_back(n);
            } else {
                ++i;
            }
        }
        return v;
    };
    const auto pa = parts(a), pb = parts(b);
    if (pa.empty() != pb.empty()) return !pa.empty();  // (MISRA's rules before cppcheck's own checks)
    if (pa != pb) return pa < pb;
    return a < b;
}

}  // namespace

std::vector<std::string> misra_vendor_dirs(const std::vector<std::string>& entries, bool (*is_dir)(const std::string&, const void*), const void* ctx) {
    static const std::set<std::string> kVendor = {"Drivers", "Middlewares", "managed_components", "pico-sdk", "CMSIS", "third_party", "ThirdParty", "thirdparty",
                                                  "vendor", "external", "extern", "esp-idf", ".pio", ".git"};
    std::vector<std::string> out;
    for (const std::string& e : entries) {
        const bool build = e == "build" || e.starts_with("build-") || e.starts_with("build_") || e.starts_with("cmake-build-");
        if ((build || kVendor.contains(e)) && is_dir(e, ctx)) out.push_back(e);
    }
    std::ranges::sort(out);
    return out;
}

std::string misra_addon_json(const std::string& rule_texts) {
    std::string j = "{\"script\": \"misra.py\"";
    if (!rule_texts.empty()) j += ", \"args\": [" + json::quoted("--rule-texts=" + rule_texts) + "]";
    return j + "}\n";
}

// What is run before cppcheck for its folder of what it has read (misra.hpp).
// The lock is the shell's, and so every program's it starts: it goes when the
// last of them has ended, however it did. (python3: the addon needs it too.)
static std::string cache_begin(const MisraInputs& in) {
    const std::string d = qw(in.cache);
    std::string s = "mkdir -p " + d + " || exit 1; exec 9>" + qw(in.cache + "/lock") +
                    "; python3 -c 'import fcntl; fcntl.flock(9, fcntl.LOCK_EX | fcntl.LOCK_NB)' 2>/dev/null || { echo 'Waiting for another MISRA check of this project to end'; python3 -c 'import fcntl; fcntl.flock(9, fcntl.LOCK_EX)'; } || exit 1; "
                    "{ cppcheck --version; echo " + qw(in.db_dir);
    std::string files;
    for (const std::string& f : {in.addon_json, in.rule_texts, in.suppressions, in.db_dir.empty() ? std::string() : in.db_dir + "/compile_commands.json"})
        if (!f.empty() && (f != in.addon_json || !in.rule_texts.empty())) files += " " + qw(f);
    if (!files.empty()) s += "; cat" + files;
    // (The names of the headers; with no database, of the sources as well.)
    s += "; find " + qw(in.root) + " -name .git -prune -o -type f \\( -name '*.[hH]' -o -name '*.[hH][hHpPxX]*' -o -name '*.inc'" +
         (in.db_dir.empty() ? " -o -name '*.[cC]' -o -name '*.[cC][cCpPxX+]*'" : "") + " \\) -print | LC_ALL=C sort; } > " + qw(in.cache + "/key.new") + " 2>/dev/null; ";
    const std::string build = qw(in.cache + "/build");
    if (!in.only.empty()) s += "cmp -s " + qw(in.cache + "/key.new") + " " + qw(in.cache + "/key") + " || ";
    return s + "rm -rf " + build + "; rm -f " + qw(in.cache + "/key") + "; mkdir -p " + build + " || exit 1; ";
}

std::string misra_command(const MisraInputs& in) {
    const bool cached = !in.cache.empty() && !in.alone;
    // (Its exit status kept in a file beside the findings, and given back at
    // the end: a pipeline's is tee's.)
    std::string c = "command -v cppcheck >/dev/null 2>&1 || { echo 'cppcheck is not installed' >&2; exit 127; }; " + (cached ? cache_begin(in) : std::string()) +
                    "{ cppcheck --addon=" + qw(in.rule_texts.empty() ? std::string("misra") : in.addon_json) +
                    " --enable=style,information --inline-suppr --quiet -j " + std::to_string(std::max(1, in.jobs)) +
                    " --template='{file}:{line}:{column}: {severity}: {message} [{id}]'";
    if (cached) c += " --cppcheck-build-dir=" + qw(in.cache + "/build");
    if (!in.suppressions.empty()) c += " --suppressions-list=" + qw(in.suppressions);
    for (const std::string& s : in.skip) {
        if (in.alone) break;
        c += " -i " + qw(in.root + "/" + s);
        if (in.only.starts_with(in.root + "/" + s + "/")) continue;  // (a vendor's header, asked for by name)
        c += " --suppress=" + qw("*:" + in.root + "/" + s + "/*");
    }
    // (A header outside the project, the toolchain's or a vendor's, isn't the project's to fix.)
    c += " --suppress=missingIncludeSystem";
    if (!in.db_dir.empty())
        c += " --project=" + qw(in.db_dir + "/compile_commands.json") + (in.alone ? " --file-filter=" + qw(in.only) : std::string());
    else
        c += " " + qw(in.alone ? in.only : in.root);
    const std::string status = qw(in.out + ".status");
    std::string only, env;
    if (!in.only.empty()) {
        env = " BLIT_ONLY=" + qw(in.only);
        only = "/:[0-9]+:[0-9]+: [a-z]+: / && index($0, ENVIRON[\"BLIT_ONLY\"] \":\") != 1 { next } ";
        // (Of a file read alone, whether another uses what it has is not known.)
        if (in.alone) only += "/\\[misra-c[0-9]+-(2\\.3|2\\.4|2\\.5|8\\.7)\\]$/ { next } ";
    }
    // (Its findings of any severity are warnings here; what it says besides
    // them, which suppressions matched nothing among it, goes to a file of its own.)
    // (The addon gives every rule the severity "style", which cppcheck keeps
    // to itself unless asked for; what it says of its own in that, or as a
    // warning, is no MISRA rule. An error in the code stays.)
    c += " 2>&1; echo $? > " + status + "; } | BLIT_INFO=" + qw(in.out + ".info") + env +
         " awk 'index($0, \": information: \") { print > (ENVIRON[\"BLIT_INFO\"]); next } "
         "/:[0-9]+:[0-9]+: (style|warning|performance|portability): / && !/\\[misra-[^]]*\\]$/ { next } " + only +
         "{ if (match($0, /:[0-9]+: (error|style|performance|portability|debug): /)) { i = index(substr($0, RSTART), \": \"); $0 = substr($0, 1, RSTART + i) \"warning: \" substr($0, RSTART + RLENGTH) } print; fflush() }' | tee " + qw(in.out) + "; ";
    if (cached) c += "[ \"$(cat " + status + ")\" = 0 ] && mv -f " + qw(in.cache + "/key.new") + " " + qw(in.cache + "/key") + "; ";
    return c + "exit $(cat " + status + ")";
}

std::string misra_failure(std::string_view out) {
    std::string last;
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        const std::string_view line = out.substr(at, nl - at);
        at = nl + 1;
        if (line.starts_with("cppcheck: error: ")) return std::string(line.substr(17));
        if (line.find_first_not_of(" \t\r") != std::string_view::npos && !line.ends_with(']')) last = line;
    }
    return last;
}

MisraTally misra_tally(std::string_view out, const std::string& root) {
    MisraTally t;
    std::map<std::string, MisraRule> by;
    std::set<std::string> files;
    size_t at = 0;
    while (at < out.size()) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        std::string_view line = out.substr(at, nl - at);
        at = nl + 1;
        if (line.find("--rule-texts") != std::string_view::npos) t.no_texts = true;
        const size_t lb = line.rfind(" ["), w = line.find(": warning: ");
        if (lb == std::string_view::npos || w == std::string_view::npos || line.back() != ']' || lb < w) continue;
        std::string id(line.substr(lb + 2, line.size() - lb - 3));
        if (id == "missingIncludeSystem" || id == "checkersReport") continue;
        std::string rule = id;
        if (const size_t m = id.find("misra-c20"); m == 0) {
            const size_t dash = id.find('-', 6);
            rule = dash == std::string::npos ? id : id.substr(dash + 1);
        }
        std::string where(line.substr(0, w));  // file:line:col
        if (const size_t c = where.rfind(':'); c != std::string::npos) where.resize(c);
        if (!root.empty() && where.starts_with(root + "/")) where = where.substr(root.size() + 1);
        const std::string file = where.substr(0, where.rfind(':'));
        MisraRule& r = by[rule];
        if (r.count++ == 0) {
            r.rule = rule;
            r.first = where;
            r.message = std::string(line.substr(w + 11, lb - w - 11));
        }
        if (std::ranges::find(r.files, file) == r.files.end()) r.files.push_back(file);
        files.insert(file);
        ++t.total;
    }
    for (auto& [k, r] : by) t.rules.push_back(std::move(r));
    std::ranges::sort(t.rules, [](const MisraRule& a, const MisraRule& b) { return rule_less(a.rule, b.rule); });
    t.files = files.size();
    return t;
}

std::string misra_markdown(const MisraTally& t, const MisraInputs& in) {
    const std::string file = in.only.starts_with(in.root + "/") ? in.only.substr(in.root.size() + 1) : in.only;
    std::string md = "# MISRA C" + (file.empty() ? std::string() : ": " + file.substr(file.rfind('/') + 1)) + "\n\n";
    char buf[160];
    if (in.status) {
        md += "**cppcheck failed** (exit status " + std::to_string(in.status) + ")" + (in.failure.empty() ? std::string() : ": " + in.failure) + "\n\nThe code was not checked, or not all of it.\n\n";
    }
    if (t.total == 0) {
        md += in.status ? "No findings before it stopped" : "cppcheck's misra addon found nothing";
    } else if (!file.empty()) {
        md += std::to_string(t.total) + (t.total == 1 ? " finding of " : " findings of ") + std::to_string(t.rules.size()) + (t.rules.size() == 1 ? " rule" : " rules");
    } else {
        std::snprintf(buf, sizeof buf, "%llu findings of %zu rules in %llu files", static_cast<unsigned long long>(t.total), t.rules.size(),
                      static_cast<unsigned long long>(t.files));
        md += buf;
    }
    if (!file.empty()) md += " in " + file + (in.alone ? "" : ", the whole project read");
    if (in.alone) md += ", read alone" + (in.why.empty() ? std::string() : ": " + in.why) + ".";
    else md += in.db_dir.empty() ? std::string(", the project's folder checked (no compile_commands.json found).") : ", from " + in.db_dir + "/compile_commands.json.";
    if (!in.skip.empty() && !in.alone) {
        md += " Left out:";
        for (size_t i = 0; i < in.skip.size(); ++i) md += (i ? ", " : " ") + in.skip[i];
        md += ".";
    }
    md += "\n\n";
    if (!t.rules.empty()) {
        md += "| Rule | Findings | First | Files | What it says |\n|---|---:|---|---:|---|\n";
        for (const MisraRule& r : t.rules) {
            std::string msg = r.message;
            for (char& c : msg)
                if (c == '|') c = '/';
            md += "| " + r.rule + " | " + std::to_string(r.count) + " | " + r.first + " | " + std::to_string(r.files.size()) + " | " + msg + " |\n";
        }
        md += "\n";
    }
    if (in.alone)
        md += "The rules that hold a project's files against each other could not be judged for it: types, tags and macros nothing uses (2.3, 2.4, 2.5), "
              "names that are not unique between files (5.6 to 5.9, 8.5, 8.6), and functions and objects one file alone uses (8.7).\n\n";
    else if (!file.empty())
        md += "Every rule is judged, those that hold the project's files against each other too." +
              std::string(in.cache.empty() ? "" : " cppcheck keeps what it has read: the first check takes as long as the project's, a later one of any file reads only what has changed.") + "\n\n";
    if (in.rule_texts.empty() || t.no_texts)
        md += "Without MISRA's rule texts, cppcheck can only give each rule's number. Put the rule texts (from the MISRA C:2012 or :2023 PDF, as cppcheck's "
              "misra.py reads them) in misra.txt in the project, or name the file in BLIT_MISRA_RULES.\n\n";
    md += "Each finding is in the Problems tab. A deviation is kept with the code as `// cppcheck-suppress misra-c2012-R.N` on the line before it, or in "
          "cppcheck-suppressions.txt in the project.\n";
    return md;
}

}  // namespace blit
