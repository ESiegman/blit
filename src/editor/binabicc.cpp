// abi-compliance-checker as a checker (binabi.hpp): abi-dumper writes a
// library's functions and types down as a Perl table, the checker compares
// two of those and writes its report as XML. It judges each problem itself
// (High and Medium break a program already built, Low may, Safe does not).
// Its report has two parts, for programs already built (binary) and for
// those built again (source): the first is the one read.
#include <algorithm>
#include <cstdlib>
#include <utility>

#include "addrsrc.hpp"
#include "binabi.hpp"
#include "strutil.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

void walk(const XmlNode& n, std::string_view name, const auto& each) {
    for (const auto& k : n.kids) {
        if (k->name == name) each(*k);
        else walk(*k, name, each);
    }
}

// Its sentence with the names its attributes give ("Field @target has been
// added to this type."), and the sizes, which it has in bits, in bytes.
std::string sentence(const XmlNode& change) {
    std::string s = change.text;
    std::vector<std::pair<std::string, std::string>> by = change.attrs;
    std::ranges::sort(by, std::greater<>(), [](const auto& a) { return a.first.size(); });
    for (auto& [name, value] : by) {
        if (name.ends_with("size")) {
            const unsigned long bits = std::strtoul(value.c_str(), nullptr, 10);
            value = bits % 8 ? value + " bits" : std::to_string(bits / 8) + (bits == 8 ? " byte" : " bytes");
        }
        const std::string mark = "@" + name;
        for (size_t at = s.find(mark); at != std::string::npos; at = s.find(mark, at + value.size())) s.replace(at, mark.size(), value);
    }
    s = str_trim(s);
    if (s.ends_with('.') && !s.ends_with("..")) s.pop_back();
    return s;
}

std::string nice(const std::string& symbol) { return symbol.starts_with("_Z") ? demangled(symbol) : symbol; }

bool read_report(std::string_view text, AbiReport* out, std::string* why) {
    const std::unique_ptr<XmlNode> doc = xml_parse(text);
    const XmlNode* binary = nullptr;
    walk(*doc, "report", [&](const XmlNode& r) {
        if (r.attr("kind") == "binary" || (!binary && r.attr("kind").empty())) binary = &r;
    });
    if (!binary || !binary->kid("test_results")) return *why = "abi-compliance-checker's report is not one blit reads", false;
    for (const auto& part : binary->kids) {
        const bool added = part->name == "added_symbols", removed = part->name == "removed_symbols";
        if (added || removed) {
            walk(*part, "name", [&](const XmlNode& n) {
                AbiChange& c = abi_change_of(out, AbiChange::kFunction, nice(n.text), n.text);
                c.how = added ? AbiChange::kAdded : AbiChange::kRemoved;
                c.verdict = added ? AbiVerdict::kHarmless : AbiVerdict::kBreaks;
            });
            continue;
        }
        if (!part->name.starts_with("problems_with_")) continue;
        const std::string severity = part->attr("severity");
        const AbiVerdict v = severity == "High" || severity == "Medium" ? AbiVerdict::kBreaks : severity == "Safe" ? AbiVerdict::kHarmless : AbiVerdict::kMayBreak;
        const auto take = [&](const XmlNode& n, bool type) {
            const std::string name = n.attr("name");
            AbiChange* c = nullptr;
            for (const auto& p : n.kids) {
                if (p->name != "problem") continue;
                const std::string id = p->attr("id");
                const bool data = id.starts_with("Global_Data");
                // (A function with other parameters is another symbol: it is among those removed too.)
                if (!c) c = &abi_change_of(out, type ? AbiChange::kType : data ? AbiChange::kVariable : AbiChange::kFunction, type ? name : nice(name), type ? std::string() : name);
                c->verdict = std::min(c->verdict, v);
                if (const XmlNode* change = p->kid("change"))
                    if (std::string s = sentence(*change); std::ranges::find(c->details, s) == c->details.end()) c->details.push_back(std::move(s));
            }
            if (!c || !type) return;
            walk(n, "symbol", [&](const XmlNode& s) {
                std::string user = nice(s.attr("name"));
                if (std::ranges::find(c->users, user) == c->users.end()) c->users.push_back(std::move(user));
            });
        };
        walk(*part, "type", [&](const XmlNode& n) { take(n, true); });
        if (part->name == "problems_with_symbols") walk(*part, "symbol", [&](const XmlNode& n) { take(n, false); });
        // (A constant is a macro's value: seen where the headers are compared, not two dumps.)
    }
    return true;
}

// ---------------------------------------------------------------- abi-dumper's table

// "'Name' => 'struct Point'," as its two words, or one that opens a table
// (its value "").
bool pair_of(std::string_view line, std::string_view* key, std::string_view* value, bool* opens) {
    line = str_trim(line);
    if (!line.starts_with('\'')) return false;
    const size_t end = line.find("' => ");
    if (end == std::string_view::npos) return false;
    *key = line.substr(1, end - 1);
    std::string_view v = line.substr(end + 5);
    *opens = v == "{" || v == "[";
    if (v.ends_with(',')) v.remove_suffix(1);
    if (v.size() >= 2 && v.front() == '\'' && v.back() == '\'') v = v.substr(1, v.size() - 2);
    *value = v;
    return true;
}

void read_places(std::string_view dump, AbiPlaces* out) {
    enum In : u8 { kNowhere, kSymbols, kTypes } in = kNowhere;
    int depth = 0;  // (1 the whole table, 2 SymbolInfo's, 3 one symbol's own lines)
    std::unordered_map<std::string_view, std::string_view> has;
    const auto entry_done = [&] {
        const auto get = [&](std::string_view k) {
            const auto it = has.find(k);
            return std::string(it == has.end() ? std::string_view() : it->second);
        };
        const auto number = [&](std::string_view k) { return static_cast<u32>(std::strtoul(get(k).c_str(), nullptr, 10)); };
        AbiPlace p;
        // (A function where it is defined; a variable, as a type, where it is declared.)
        if (has.contains("SourceLine") && has.contains("Source") && !(has.contains("Data") && has.contains("Header") && has.contains("Line"))) p = {get("Source"), number("SourceLine")};
        else p = {has.contains("Header") ? get("Header") : get("Source"), number("Line")};
        if (!p.file.empty() && p.line) {
            if (in == kTypes) {
                std::string name = get("Name");
                for (size_t at = name.find("\\'"); at != std::string::npos; at = name.find("\\'", at)) name.erase(at, 1);
                out->types.try_emplace(std::string(abi_bare_type(name)), std::move(p));
            } else {
                out->symbols.try_emplace(has.contains("MnglName") ? get("MnglName") : get("ShortName"), std::move(p));
            }
        }
        has.clear();
    };
    for (size_t at = 0; at < dump.size();) {
        const size_t nl = std::min(dump.find('\n', at), dump.size());
        const std::string_view line = str_trim(dump.substr(at, nl - at));
        at = nl + 1;
        std::string_view key, value;
        bool opens = false;
        if (line.starts_with('}') || line.starts_with(']')) {
            if (depth == 3 && in != kNowhere) entry_done();
            if (--depth == 1) in = kNowhere;
            continue;
        }
        if (line.ends_with("= {")) {
            depth = 1;
        } else if (pair_of(line, &key, &value, &opens)) {
            if (depth == 1 && opens) in = key == "SymbolInfo" ? kSymbols : key == "TypeInfo" ? kTypes : kNowhere;
            if (depth == 3 && !opens && in != kNowhere) has[key] = value;
            depth += opens;
        } else if (line == "{" || line == "[") {
            ++depth;
        }
    }
}

}  // namespace

AbiChecker abi_compliance_checker() {
    return {.name = "abi-compliance-checker",
            .programs = {"abi-dumper", "abi-compliance-checker"},
            .install = "apt install abi-dumper abi-compliance-checker",
            .wants_debug = true,
            .dump = [](const std::string& file, const std::string& out) { return std::vector<std::string>{"abi-dumper", file, "-o", out, "-lver", std::string(path_base(out))}; },
            .compare = [](const std::string& was, const std::string& now, const std::string& out) {
                return std::vector<std::string>{"abi-compliance-checker", "-l", "library", "-old", was, "-new", now, "-xml", "-report-path", out};
            },
            .says = false,
            .worked = [](int status) { return status == 0 || status == 1; },  // (1: they are not compatible; 2 and up, it failed)
            .read = read_report,
            .places = read_places};
}

}  // namespace blit
