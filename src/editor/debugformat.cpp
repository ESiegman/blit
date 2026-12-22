#include "debugformat.hpp"

#include "json.hpp"
#include "shell.hpp"

namespace blit {

namespace {

constexpr std::string_view kSays = "blit-formatters: ";  // (then the language and, after a tab, the folder; no tab: not found)

// Rust's for gdb: its toolchain's printers, registered for the whole
// program (its own loader wants an object file being read), and its enums,
// which they leave to gdb and gdb's protocol then shows with no value:
// "Some(5)", "Rect {w: 1, name: "n"}", "None", each with its members under it.
constexpr std::string_view kRustGdb = R"PY(import sys
sys.path.insert(0, '{dir}')
import gdb, gdb_lookup
class BlitRustEnum:
    def __init__(self, value, field):
        self.name = field.name
        self.value = value[field]
        struct = self.value.type.code == gdb.TYPE_CODE_STRUCT
        self.fields = [f for f in self.value.type.fields() if not f.artificial] if struct else []
    def to_string(self):
        said = [(f.name, blit_rust_text(self.value[f])) for f in self.fields]
        if not said:
            return self.name
        if said[0][0].startswith('__'):
            return self.name + '(' + ', '.join(v for n, v in said) + ')'
        return self.name + ' {' + ', '.join(n + ': ' + v for n, v in said) + '}'
    def children(self):
        for f in self.fields:
            yield f.name[2:] if f.name.startswith('__') else f.name, self.value[f]
def blit_rust_enum(value):
    t = value.type.strip_typedefs()
    if t.code != gdb.TYPE_CODE_STRUCT or not t.name:
        return None
    for f in t.fields():
        if f.name and not f.artificial and f.type.name == t.name + '::' + f.name:
            return BlitRustEnum(value, f)
def blit_rust_text(value):
    e = blit_rust_enum(value)
    return e.to_string() if e else value.format_string(max_depth=2, max_elements=16)
space = gdb.current_progspace()
gdb_lookup.register_printers(space)
space.pretty_printers.insert(0, blit_rust_enum)
)PY";

std::string filled(std::string text, std::string_view dir) {
    for (size_t at = 0; (at = text.find("{dir}", at)) != std::string::npos; at += dir.size()) text.replace(at, 5, dir);
    return text;
}

}  // namespace

const std::vector<DebugFormatter>& debug_formatters() {
    static const std::vector<DebugFormatter> list = {
        // (As rust-lldb loads them. A release's program stripped of its
        // debug information still names /rustc/ in its panics' places.)
        {"Rust",
         "-e /rustc/ -e 'rustc version'",
         "s=$(rustc --print sysroot) && printf %s \"$s/lib/rustlib/etc\"",
         "gdb_lookup.py",
         "rustc",
         {"command script import \"{dir}/lldb_lookup.py\"", "command source -s true \"{dir}/lldb_commands\""},
         // (gdb takes a command on one line: the script as one Python string.)
         {"python exec(" + json::quoted(kRustGdb) + ")"}},
        // (Go's own script; it has none for lldb.)
        {"Go", "-e 'Go build ID' -e go.buildid", "s=$(go env GOROOT) && printf %s \"$s/src/runtime\"", "runtime-gdb.py", "go", {}, {"source {dir}/runtime-gdb.py"}},
    };
    return list;
}

std::string formatter_probe() {
    std::string sh = "if [ -f \"$BLIT_DEBUG_PROGRAM\" ]; then ";
    for (const DebugFormatter& f : debug_formatters()) {
        const std::string say = "printf '%s\\n' ";
        sh += "if grep -a -q -m1 " + std::string(f.marks) + " \"$BLIT_DEBUG_PROGRAM\" 2>/dev/null; then "
              "d=$(cd \"$(dirname \"$BLIT_DEBUG_PROGRAM\")\" && " + f.folder + ") 2>/dev/null; "
              "if [ -f \"$d/" + f.file + "\" ]; then printf '%s\\t%s\\n' " + sh_quote(std::string(kSays) + f.name) + " \"$d\" >&2; "
              "else " + say + sh_quote(std::string(kSays) + f.name) + " >&2; fi; fi; ";
    }
    return sh + "fi; ";
}

std::vector<std::string> formatter_commands(std::string_view said, bool gdb, std::string* missing) {
    std::vector<std::string> out;
    for (size_t at = 0; (at = said.find(kSays, at)) != std::string_view::npos;) {
        const std::string_view line = said.substr(at + kSays.size(), said.substr(at + kSays.size()).find('\n'));
        at += kSays.size() + line.size();
        const size_t tab = line.find('\t');
        for (const DebugFormatter& f : debug_formatters()) {
            if (line.substr(0, tab) != f.name) continue;
            const std::vector<std::string>& commands = gdb ? f.gdb : f.lldb;
            if (tab == std::string_view::npos) {
                if (missing && !commands.empty())
                    *missing += std::string(f.name) + "'s formatters were not found (" + f.tool + " says where they are): its values are shown as they are in memory\n";
                continue;
            }
            for (const std::string& c : commands) out.push_back(filled(c, line.substr(tab + 1)));
        }
    }
    return out;
}

std::string without_formatter_lines(std::string text) {
    for (size_t at; (at = text.find(kSays)) != std::string::npos;) {
        const size_t nl = text.find('\n', at);
        text.erase(at, nl == std::string::npos ? std::string::npos : nl + 1 - at);
    }
    return text;
}

}  // namespace blit
