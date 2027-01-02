#include "typecheck.hpp"

#include <algorithm>
#include <vector>

#include "shell.hpp"

namespace blit {

namespace {

struct TypeChecker {
    std::string_view name;
    std::vector<std::string_view> files;  // of its own, that say the project uses it
    std::string_view table;               // its table in pyproject.toml ("tool.ty")
    std::string_view section;             // and in setup.cfg ("": none)
    std::string_view arguments;           // PYTHON: the project's Python
    std::string_view everything;          // said after them where its settings do not name the files to check
};

const std::vector<TypeChecker>& checkers() {
    static const std::vector<TypeChecker> list = {
        {"ty", {"ty.toml"}, "tool.ty", "", "check --output-format concise --python PYTHON", ""},
        {"mypy", {"mypy.ini", ".mypy.ini"}, "tool.mypy", "mypy", "--show-column-numbers --show-error-codes --no-pretty --python-executable PYTHON", "."},
        {"basedpyright", {}, "tool.basedpyright", "", "--pythonpath PYTHON", ""},
        {"pyright", {"pyrightconfig.json"}, "tool.pyright", "", "--pythonpath PYTHON", ""},
    };
    return list;
}

}  // namespace

std::string typecheck_find() {
    std::string s = "b=${1%/*}\n"
                    "at() { if [ -x \"$b/$1\" ]; then echo \"$b/$1\"; else command -v \"$1\" 2>/dev/null; fi; }\n"
                    "in_table() { grep -qF -e \"[$2]\" -e \"[$2.\" \"$1\" 2>/dev/null; }\n"
                    // (Files named in the checker's own table: "[mypy]", "[tool.mypy]".)
                    "own_files() { n=$1; shift; cat \"$@\" pyproject.toml setup.cfg 2>/dev/null | awk -v n=\"$n\" '/^\\[/ { on = ($0 == \"[\" n \"]\" || $0 == \"[tool.\" n \"]\") } on && /^(files|packages|modules)[ =]/ { f = 1 } END { print f + 0 }'; }\n"
                    // (A checker is said once: its file and its table may both be there.)
                    "said=\nsay() { [ \"$said\" = \"$1\" ] && return; said=$1; p=$(at \"$1\"); printf '%s\\t%s\\t%s\\n' \"$1\" \"$p\" \"$(own_files \"$@\")\"; }\n";
    for (const TypeChecker& c : checkers()) {
        std::string say = "say " + std::string(c.name);
        for (const std::string_view f : c.files) say += " " + std::string(f);
        for (const std::string_view f : c.files) s += "[ -e " + std::string(f) + " ] && " + say + "\n";
        s += "in_table pyproject.toml " + std::string(c.table) + " && " + say + "\n";
        if (!c.section.empty()) s += "in_table setup.cfg " + std::string(c.section) + " && " + say + "\n";
    }
    s += "[ -n \"$said\" ] && exit 0\n";
    for (const TypeChecker& c : checkers()) s += "[ -n \"$(at " + std::string(c.name) + ")\" ] && say " + std::string(c.name) + " && exit 0\n";
    return s + "exit 0\n";
}

std::vector<TypecheckFound> typecheck_found(std::string_view said) {
    std::vector<TypecheckFound> out;
    for (size_t at = 0; at < said.size();) {
        const size_t nl = std::min(said.find('\n', at), said.size());
        const std::string_view line = said.substr(at, nl - at);
        at = nl + 1;
        const size_t a = line.find('\t'), b = a == std::string_view::npos ? a : line.find('\t', a + 1);
        if (b == std::string_view::npos || std::ranges::none_of(checkers(), [&](const TypeChecker& c) { return c.name == line.substr(0, a); })) continue;
        out.push_back({std::string(line.substr(0, a)), std::string(line.substr(a + 1, b - a - 1)), line.substr(b + 1) == "1"});
    }
    return out;
}

std::string typecheck_command(const TypecheckFound& found, const std::string& python) {
    for (const TypeChecker& c : checkers()) {
        if (c.name != found.name) continue;
        std::string args(c.arguments);
        if (const size_t at = args.find("PYTHON"); at != std::string::npos) args.replace(at, 6, sh_word(python));
        return sh_word(found.program) + " " + args + (found.own_files || c.everything.empty() ? "" : " " + std::string(c.everything));
    }
    return {};
}

std::string typecheck_commands(const std::vector<TypecheckFound>& found, const std::string& python) {
    if (found.size() == 1) return typecheck_command(found[0], python);
    std::string script = "bad=0";
    for (const TypecheckFound& f : found) script += "; echo " + f.name + ":; " + typecheck_command(f, python) + " || bad=$?";
    return script + "; exit $bad";
}

}  // namespace blit
