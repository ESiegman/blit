// What was read (contracts.hpp), as a page and as problems.
#include "contracts.hpp"

#include <algorithm>

namespace blit {

namespace {

constexpr size_t kMostRows = 2000;  // of the table: a page any longer is slow to draw and to read

std::string counted(size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

std::string escaped(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '|' || c == '*' || c == '_' || c == '[' || c == ']' || c == '<' || c == '`' || c == '\\' || c == '$' || c == '#') out += '\\';
        out += c == '\n' ? ' ' : c;
    }
    return out;
}
// Code in a table's cell (one that has a ` or a | in it is escaped text instead).
std::string code(const std::string& s) { return s.find_first_of("`|\n") == std::string::npos ? "`" + s + "`" : escaped(s); }

std::string short_from(ContractRule::From f) {
    switch (f) {
        case ContractRule::kContract: return "contract";
        case ContractRule::kAnnotation: return "annotation";
        case ContractRule::kAttribute: return "attribute";
        case ContractRule::kAssertion: return "assertion";
        default: return "comment";
    }
}

}  // namespace

const char* contract_from(ContractRule::From f) {
    switch (f) {
        case ContractRule::kContract: return "C++26 contract";
        case ContractRule::kAnnotation: return "thread annotation";
        case ContractRule::kAttribute: return "attribute";
        case ContractRule::kAssertion: return "assertion";
        default: return "comment";
    }
}

std::string contract_page(const ContractReport& r, const std::string& root, const std::string& only) {
    const auto link = [&](size_t file, u32 line, const std::string& text) { return "[" + text + "](<" + root + "/" + r.paths[file] + "#L" + std::to_string(line) + ">)"; };
    const auto place = [&](size_t file, u32 line) { return link(file, line, escaped(r.paths[file]) + ":" + std::to_string(line)); };
    const auto shown = [&](size_t file) { return only.empty() || r.paths[file] == only; };

    std::string md = "# Contracts and thread rules" + (only.empty() ? std::string() : ": " + escaped(only)) + "\n\n";
    std::vector<const ContractBreach*> broken;
    for (const ContractBreach& b : r.breaches)
        if (shown(b.file)) broken.push_back(&b);
    std::vector<const ContractFunction*> functions;
    for (const ContractFunction& f : r.functions)
        if (shown(f.file) || std::ranges::any_of(f.rules, [&](const ContractRule& x) { return shown(x.file); })) functions.push_back(&f);
    std::vector<const ContractData*> data;
    for (const ContractData& d : r.data)
        if (shown(d.file)) data.push_back(&d);

    md += "What " + (only.empty() ? "the functions of " + counted(r.paths.size(), "file", "files") : "this file's functions") + " ask of their callers, as C++26 contracts, annotations, attributes, assertions and comments say it, and the calls that break it. "
          "The code is read by its words, not compiled: a call that can't be told is left alone.\n\n";
    if (functions.empty() && data.empty()) return md + "No function here says a precondition, an error or a thread rule.\n";

    md += "## Broken\n\n";
    if (broken.empty()) md += "No call was seen to break a rule.\n\n";
    for (const ContractBreach* b : broken)
        md += "- " + std::string(b->unsure ? "(worth a look) " : "") + escaped(b->what) + ". " + place(b->file, b->line) + (b->rule_line ? ", " + link(b->rule_file, b->rule_line, "the rule") : std::string()) + "\n";
    if (only.empty()) {
        md += (broken.empty() ? "" : "\n") + counted(r.checked, "call", "calls") + " to functions with rules looked at, in " + counted(r.read, "function", "functions") + ".";
        if (r.unseen) md += " " + counted(r.unseen, "call that may be to one was", "calls that may be to one were") + " left alone: the type of what " + (r.unseen == 1 ? "it is" : "they are") + " called on isn't seen.";
        md += "\n\n";
    } else if (!broken.empty()) {
        md += "\n";
    }

    if (!functions.empty()) {
        // Columns that nothing is in are left out.
        static constexpr struct {
            ContractRule::Column column;
            const char* title;
        } kColumns[] = {{ContractRule::kBefore, "Preconditions"}, {ContractRule::kAfter, "Postconditions"}, {ContractRule::kErrors, "Errors"}, {ContractRule::kThreads, "Threads"}};
        std::vector<ContractRule::Column> columns;
        md += "## The rules\n\n| Function |";
        for (const auto& [column, title] : kColumns)
            if (std::ranges::any_of(functions, [&](const ContractFunction* f) { return std::ranges::any_of(f->rules, [&](const ContractRule& x) { return x.column == column; }); })) columns.push_back(column), md += " " + std::string(title) + " |";
        md += "\n|---|";
        for (size_t i = 0; i < columns.size(); ++i) md += "---|";
        md += "\n";
        for (size_t n = 0; n < std::min(functions.size(), kMostRows); ++n) {
            const ContractFunction& f = *functions[n];
            md += "| **" + escaped(f.label()) + "** " + place(f.file, f.line) + " |";
            for (const ContractRule::Column c : columns) {
                std::string cell;
                for (const ContractRule& x : f.rules) {
                    if (x.column != c) continue;
                    // (A comment's sentence as it is, code as code.)
                    const bool words = x.from == ContractRule::kComment && !(x.what == ContractRule::kCondition && !x.args.empty() && x.args[0] == x.text);
                    const bool plain = words || x.column == ContractRule::kThreads || x.what == ContractRule::kSaid || x.what == ContractRule::kMustUse;
                    cell += (cell.empty() ? " " : "; ") + (plain && x.from != ContractRule::kContract ? escaped(x.text) : code(x.text)) + " (" + short_from(x.from) + ")";
                }
                md += cell + " |";
            }
            md += "\n";
        }
        if (functions.size() > kMostRows) md += "\nThe first " + std::to_string(kMostRows) + " of " + std::to_string(functions.size()) + " functions: \"Show this file's contracts and thread rules\" has all of a file's.\n";
        md += "\n";
    }
    if (!data.empty()) {
        md += "## Data and its locks\n\n| Data | Guarded by | Said by |\n|---|---|---|\n";
        for (size_t n = 0; n < std::min(data.size(), kMostRows); ++n) {
            const ContractData& d = *data[n];
            md += "| **" + escaped((d.cls.empty() ? "" : d.cls + "::") + d.name) + "** " + place(d.file, d.line) + " | " + code(d.lock) + (d.pointee ? ", what it points to" : "") + " | " + contract_from(d.from) + " |\n";
        }
        md += "\n";
    }
    if (!broken.empty()) md += "Each broken rule is in the Problems tab too. One that is right as it is: `// NOLINT(contracts)` on its line, or `NOLINTNEXTLINE(contracts)` before it.\n";
    return md;
}

std::vector<BuildProblem> contract_problems(const ContractReport& r, const std::string& root) {
    static constexpr const char* kCodes[] = {"contract-precondition", "contract-lock", "contract-thread", "contract-error"};
    std::vector<BuildProblem> out;
    for (const ContractBreach& b : r.breaches) {
        BuildProblem p;
        p.path = root + "/" + r.paths[b.file], p.line = b.line, p.col = b.col;
        p.severity = b.unsure ? 3 : 2;
        p.message = b.what, p.code = kCodes[b.kind];
        if (b.rule_line) p.notes.push_back({root + "/" + r.paths[b.rule_file], b.rule_line, 0, "the rule: " + b.rule});
        out.push_back(std::move(p));
    }
    return out;
}

}  // namespace blit
