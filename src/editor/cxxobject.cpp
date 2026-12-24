// What a compiler made of a C++ file (cxxobject.hpp).
#include "cxxobject.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>

#include "base64.hpp"
#include "coroframe.hpp"
#include "cxxtext.hpp"
#include "debuginfo.hpp"
#include "excost.hpp"
#include "ir.hpp"
#include "objcode.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "vtables.hpp"

namespace blit {

namespace {

std::string leaf(std::string_view path) { return std::string(path.substr(path.find_last_of('/') + 1)); }
std::string counted(u64 n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
std::string bytes_of(u64 n) { return counted(n, "byte", "bytes"); }

// A command with what it makes, and the file it makes it of, left out.
std::vector<std::string> options_of(const CxxAsk& ask) {
    std::vector<std::string> out, words = without_launcher(ask.command);
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        static constexpr std::string_view kTwo[] = {"-o", "-MF", "-MT", "-MQ", "-MJ"};
        static constexpr std::string_view kOne[] = {"-c", "-S", "-E", "-MD", "-MMD", "-MP", "-MG", "-M", "-MM", "-g0", "-gsplit-dwarf", "-save-temps", "--", "-s"};
        if (std::ranges::find(kTwo, w) != std::end(kTwo)) {
            ++i;
            continue;
        }
        if (std::ranges::find(kOne, w) != std::end(kOne) || w.starts_with("-o") || w.starts_with("-flto") || w.starts_with("-save-temps=")) continue;
        if (i && !w.starts_with('-') && (w == ask.source || leaf(w) == leaf(ask.source))) continue;
        out.push_back(w);
    }
    return out;
}

// The objdumps that may read the object, the compiler's own first.
std::vector<std::string> objdumps(const std::string& compiler) {
    std::vector<std::string> out;
    const std::string name = leaf(compiler), dir = compiler.substr(0, compiler.size() - name.size());
    const auto add = [&](const std::string& s) {
        if (std::ranges::find(out, s) == out.end()) out.push_back(s);
    };
    if (const size_t at = name.find("clang"); at != std::string::npos) {
        size_t end = name.find_first_of("0123456789", at);
        const std::string version = end == std::string::npos ? std::string() : name.substr(end);
        for (const std::string& d : {dir, std::string()}) {
            if (!version.empty()) add(d + "llvm-objdump-" + version);
            add(d + "llvm-objdump");
        }
    } else if (const size_t gnu = std::min(name.rfind("g++"), name.rfind("gcc")); gnu != std::string::npos && gnu) {
        add(dir + name.substr(0, gnu) + "objdump");
    }
    for (const char* s : {"objdump", "llvm-objdump"}) add(s);
    return out;
}

const char* kBegin = "blit-part ";

struct Tsv {
    std::string text;
    explicit Tsv(const char* head) : text(std::string(head) + "\n") {}
    void row(std::initializer_list<std::string> cells) {
        bool first = true;
        for (const std::string& c : cells) {
            if (!std::exchange(first, false)) text += '\t';
            for (const char ch : c) text += ch == '\t' || ch == '\n' || ch == '\r' ? ' ' : ch;
        }
        text += '\n';
    }
};
std::string number(u64 n) { return n ? std::to_string(n) : std::string(); }
std::string line_cell(u32 line) { return number(line); }

// ---------------------------------------------------------------- coroutines

CxxTable frame_table(const CoroFrame& c) {
    CxxTable t;
    t.title = "Frame: " + c.name;
    Tsv v("Offset\tSize\tWhat\tName\tType\tWhy it is kept\tLine");
    u64 padding = 0, idle = 0;
    u32 variables = 0;
    for (const CoroItem& x : c.items) {
        const std::string at = std::to_string(x.at);
        v.row({at, std::to_string(x.size), coro_kind(x.kind), x.name, x.type, x.why, line_cell(x.line)});
        t.go.push_back({at, c.path, x.line ? x.line : c.line});
        if (x.kind == CoroItem::kPadding) padding += x.size;
        if (x.kind == CoroItem::kVariable) ++variables;
        if (!x.needed) idle += x.size;
    }
    t.tsv = std::move(v.text);
    t.said = c.name + ": a frame of " + bytes_of(c.size) + (c.asked ? "" : " (as its debug information has it)") + ", " + counted(variables, "variable", "variables") + ", " + bytes_of(padding) + " of padding";
    if (idle) t.said += ", " + bytes_of(idle) + " not used after a suspension";
    return t;
}

CxxShown frames(const CxxAsk& ask, const BinFile& f, const DebugInfo& info, const ObjectCode& code, std::string_view text, u32 line) {
    CxxShown out;
    const std::vector<CoroFrame> all = coro_frames(f, info, code, text, ask.file);
    if (all.empty()) return out.table.none = "No coroutine in " + leaf(ask.file) + ": nothing in it (nor a template used there) has a co_await, co_yield or co_return", out;
    const CoroFrame* here = nullptr;
    Tsv v("Coroutine\tFrame\tSuspensions\tVariables\tAwaited and temporary\tPadding\tNot used after one\tLine");
    u64 total = 0;
    for (const CoroFrame& c : all) {
        out.each.push_back(frame_table(c));
        u64 variables = 0, waited = 0, padding = 0, idle = 0;
        for (const CoroItem& x : c.items) {
            if (x.kind == CoroItem::kVariable || x.kind == CoroItem::kParameter) variables += x.size;
            if (x.kind == CoroItem::kAwaiter || x.kind == CoroItem::kTemporary) waited += x.size;
            if (x.kind == CoroItem::kPadding) padding += x.size;
            if (!x.needed) idle += x.size;
        }
        total += c.size;
        v.row({c.name, std::to_string(c.size), number(c.suspends), number(variables), number(waited), number(padding), number(idle), line_cell(c.last_line ? c.line : 0)});
        out.table.go.push_back({c.name, c.path, c.line});
        // (The cursor's: the smallest one around it.)
        if (c.last_line && line >= c.line && line <= c.last_line && (!here || c.last_line - c.line < here->last_line - here->line)) here = &c;
    }
    if (here) {
        out.table = out.each[static_cast<size_t>(here - all.data())];
        return out;
    }
    out.table.title = "Coroutine frames: " + leaf(ask.file);
    out.table.tsv = std::move(v.text);
    out.table.said = counted(all.size(), "coroutine", "coroutines") + ", " + bytes_of(total) + " for a frame of each. Enter shows what is in one";
    return out;
}

// ---------------------------------------------------------------- virtual tables

CxxTable class_table(const ClassVtables& c) {
    CxxTable t;
    t.title = "Virtual tables: " + c.name;
    Tsv v("Offset\tSlot\tFunction\tWhich\tFirst declared in\tBefore it\tLine");
    u32 functions = 0, own = 0;
    for (const VtablePart& p : c.parts) {
        const std::string whose = p.base.empty() ? "the object" : p.base + (p.offset ? ", " + std::to_string(p.offset) + " bytes into the object" : "");
        for (const VtableWord& w : p.words) {
            const std::string at = std::to_string(w.at);
            std::string name = w.name;
            if (w.kind == VtableWord::kDistance) name = (w.name.empty() ? "what a virtual base's function adds to this: " : "how far on the virtual base " + w.name + " is: ") + std::to_string(w.value);
            else if (w.kind == VtableWord::kTop) name = "table of " + whose + ": the object starts at " + std::to_string(w.value);
            else if (w.kind == VtableWord::kType) name = "type information of " + w.name;
            v.row({at, w.function() ? std::to_string(w.slot) : std::string(), name, w.function() ? vtable_word(w.kind) : "", w.first, w.adjusts, line_cell(w.line)});
            t.go.push_back({at, w.path, w.line});
            functions += w.function(), own += w.kind == VtableWord::kOwn || w.kind == VtableWord::kNew || w.kind == VtableWord::kOverride;
        }
    }
    t.tsv = std::move(v.text);
    t.said = c.name + ": " + counted(c.parts.size(), "virtual table", "virtual tables") + ", " + bytes_of(c.size) + ", " + counted(functions, "slot", "slots") + ", " + std::to_string(own) + " its own";
    if (c.pointers) t.said += ", and " + bytes_of(c.pointers) + " to build one with";
    if (c.object) t.said += ". An object has " + counted(c.vptrs, "pointer", "pointers") + " to them in its " + bytes_of(c.object);
    return t;
}

CxxShown tables(const CxxAsk& ask, const BinFile& f, const DebugInfo* info) {
    CxxShown out;
    const std::vector<std::string> all = vtable_classes(f);
    if (!ask.type.empty()) {
        if (const ClassVtables c = class_vtables(f, info, ask.type); !c.parts.empty()) return out.table = class_table(c), out;
        // (A template's: those of it the file makes.)
        for (const std::string& n : all)
            if (n.starts_with(ask.type + "<")) out.each.push_back(class_table(class_vtables(f, info, n)));
        if (out.each.size() == 1) return out.table = std::move(out.each[0]), out.each.clear(), out;
    }
    if (out.each.empty())
        for (const std::string& n : all)
            if (!n.starts_with("std::") && !n.starts_with("__")) out.each.push_back(class_table(class_vtables(f, info, n)));
    if (out.each.empty()) return out.table.none = (ask.type.empty() ? leaf(ask.file) : ask.type) + " has no virtual table: it has no virtual function, nor has a base of it", out;
    Tsv v("Class\tBytes\tTables\tSlots");
    for (const std::string& n : all) {
        const auto shown = std::ranges::find(out.each, "Virtual tables: " + n, &CxxTable::title);
        if (shown == out.each.end()) continue;
        const ClassVtables c = class_vtables(f, info, n);
        u64 slots = 0;
        for (const VtablePart& p : c.parts) slots += static_cast<u64>(std::ranges::count_if(p.words, &VtableWord::function));
        v.row({n, std::to_string(c.size), std::to_string(c.parts.size()), std::to_string(slots)});
        out.table.go.push_back({n, {}, 0});
    }
    out.table.title = "Virtual tables: " + leaf(ask.file);
    out.table.tsv = std::move(v.text);
    out.table.said = counted(out.each.size(), "class", "classes") + " with virtual tables here. Enter shows one's";
    return out;
}

// ---------------------------------------------------------------- exceptions

CxxShown exceptions(const CxxAsk& ask, const BinFile& f, const DebugInfo* info, const ObjectCode& code, bool stays) {
    CxxShown out;
    ExceptionCost all = exception_cost(f, code, info);
    if (all.functions.empty()) return out.table.none = "No function in what " + leaf(ask.file) + " compiles to", out;
    std::ranges::stable_sort(all.functions, std::ranges::greater{}, [&](const FunctionCost& c) { return c.added(stays); });
    Tsv v("Function\tAdded\tHandling\tThrowing\tTables\tUnwinding\tCode\tWhy\tWhere");
    u64 added = 0, total = 0, unwind = all.shared;
    u32 with = 0;
    for (FunctionCost& c : all.functions) {
        c.name = short_type_names(c.name);
        const u64 n = c.added(stays);
        added += n, total += c.code, unwind += c.unwind, with += n > 0;
        v.row({c.name, std::to_string(n), number(c.landing), number(c.throwing), number(c.table), number(c.unwind), std::to_string(c.code), short_type_names(exception_words(c)), c.line ? leaf(c.path) + ":" + std::to_string(c.line) : std::string()});
        out.table.go.push_back({c.name, c.path, c.line});
    }
    out.table.title = "Exceptions: " + leaf(ask.file);
    out.table.tsv = std::move(v.text);
    out.table.said = "Exceptions add " + bytes_of(added) + " to " + std::to_string(with) + " of " + counted(all.functions.size(), "function", "functions") + " (" + bytes_of(total) + " of code)";
    if (!all.unwinder.empty() && stays) out.table.said += ". The " + bytes_of(unwind) + " of unwinding entries are there without them too";
    if (!all.no_code.empty()) out.table.said += ". The code is not told apart: " + all.no_code;
    return out;
}

}  // namespace

std::vector<std::string> cxx_object_command(const CxxAsk& ask) {
    const std::vector<std::string> options = options_of(ask);
    if (options.empty()) return {};
    static const std::vector<std::string> kLast = {"-g", "-fno-lto", "-gno-split-dwarf", "-Wno-error", "-c", "-o"};
    const auto with = [&](std::vector<std::string> words, std::initializer_list<std::string> more) {
        words.insert(words.end(), kLast.begin(), kLast.end() - 2);
        words.insert(words.end(), more);
        return sh_join(words);
    };
    // (What it prints is parts: a line with each one's name, its bytes as
    // base64 in lines, since what runs it passes lines on, and a ".".)
    std::string s = "d=$(mktemp -d \"${TMPDIR:-/tmp}/blit-cxx.XXXXXX\") || exit 1\ntrap 'rm -rf \"$d\"' EXIT\n"
                    "if command -v base64 >/dev/null 2>&1; then lines() { base64 | fold -w 4096; }; else lines() { openssl base64; }; fi\n"
                    "part() { [ -s \"$2\" ] || return 0; echo \"" + std::string(kBegin) + "$1\"; lines <\"$2\"; echo; echo .; }\n";
    // (Where a table starts is told by its type information: made even where the file goes without.)
    const std::string own = with(options, {}) + (ask.what == CxxLayout::kTables ? " -frtti $more" : "") + " -c -o \"$d/o\" " + (ask.source.starts_with('-') ? "./" : "") + sh_word(ask.source) + " 2>\"$d/said\"";
    std::vector<std::string> bare;  // (the options, without the files they have included first)
    for (size_t i = 0; i < options.size(); ++i) {
        if (options[i] == "-include" || options[i] == "-include-pch" || options[i] == "-imacros") ++i;
        else bare.push_back(options[i]);
    }
    if (ask.what == CxxLayout::kTables) s += "more=\nfor w in " + sh_join(vtable_maybe_flags()) + "; do " + sh_join(bare) + " \"$w\" -Werror -x c++ -E /dev/null >/dev/null 2>&1 && more=\"$more $w\"; done\n";
    if (ask.what == CxxLayout::kTables && !ask.type.empty()) {
        std::vector<std::string> words = options;
        for (std::string& w : vtable_flags()) words.push_back(std::move(w));
        s += "if printf '%s' " + sh_quote(vtable_probe(ask.file, ask.type)) + " | " + with(words, {}) + " $more -x c++ -c -o \"$d/o\" - 2>\"$d/asked\"; then echo 1 >\"$d/yes\"; else rm -f \"$d/o\"; " + own + "; fi\n";
        s += "part asked \"$d/yes\"\n";
    } else {
        s += own + "\n";
    }
    if (ask.what == CxxLayout::kExceptions) {
        s += "printf 'void a();int b(){a();return 1;}' | " + with(bare, {"-fno-exceptions", "-x", "c++", "-c", "-o"}) + " \"$d/plain\" - 2>/dev/null\npart plain \"$d/plain\"\n";
    }
    if (ask.what != CxxLayout::kTables) {
        s += "if [ -s \"$d/o\" ]; then for w in " + sh_join(objdumps(options[0])) + "; do command -v \"$w\" >/dev/null 2>&1 || continue; \"$w\" -d --no-show-raw-insn \"$d/o\" >\"$d/list\" 2>/dev/null; "
             "grep -q '^Disassembly of' \"$d/list\" && break; : >\"$d/list\"; done; fi\n";
        s += "part list \"$d/list\"\n";
    }
    s += "part text " + sh_quote(ask.file) + "\npart object \"$d/o\"\npart said \"$d/said\"\npart why \"$d/asked\"\n[ -s \"$d/o\" ]\n";
    return {"sh", "-c", s};
}

CxxObject cxx_object_read(std::string_view out) {
    CxxObject o;
    std::string why;
    const std::string_view begin(kBegin);
    // (A shell's own words may come before one; one that was cut short has no end.)
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        const std::string_view line = out.substr(at, nl - at);
        at = nl + 1;
        if (!line.starts_with(begin)) continue;
        const std::string_view name = line.substr(begin.size());
        const size_t end = out.find("\n.\n", nl);
        if (end == std::string_view::npos) break;
        std::string bytes = from_base64(out.substr(nl, end - nl));
        at = end + 3;
        if (name == "object") o.bytes = std::move(bytes);
        else if (name == "list") o.listing = std::move(bytes);
        else if (name == "said") o.errors = std::move(bytes);
        else if (name == "text") o.text = std::move(bytes);
        else if (name == "why") why = std::move(bytes);
        else if (name == "asked") o.asked = true;
        else if (name == "plain") {
            std::string no;
            const auto f = bin_read({"", "plain.o", std::make_shared<const std::string>(std::move(bytes)), {}}, &no);
            o.plain_unwinds = !f || object_unwinds(*f);
        }
    }
    if (o.errors.empty()) o.errors = std::move(why);
    return o;
}

std::string cxx_first_error(std::string_view said) {
    std::string any;
    for (const std::string_view l : str_split(said, '\n')) {
        if (const size_t at = l.find("error: "); at != std::string_view::npos) return std::string(str_trim(l.substr(at + 7)));
        if (any.empty()) any = str_trim(l);
    }
    return any;
}

CxxShown cxx_layout(const CxxAsk& ask, CxxObject object, u32 line, std::stop_token stop) {
    CxxShown out;
    if (object.bytes.empty()) {
        const std::string why = cxx_first_error(object.errors);
        out.table.none = leaf(ask.source) + " does not compile" + (why.empty() ? std::string() : ": " + why);
        return out;
    }
    std::string why;
    const std::shared_ptr<const BinFile> f = bin_read({"", leaf(ask.source) + ".o", std::make_shared<const std::string>(std::move(object.bytes)), {}}, &why);
    if (!f) return out.table.none = "The compiler's object is not one blit reads: " + why, out;
    const std::shared_ptr<const DebugInfo> info = DebugInfo::read(f, stop, &why);
    if (stop.stop_requested()) return out;
    if (ask.what == CxxLayout::kTables) return tables(ask, *f, info.get());
    const ObjectCode code = ObjectCode::read(*f, std::move(object.listing));
    if (ask.what == CxxLayout::kExceptions) return exceptions(ask, *f, info.get(), code, object.plain_unwinds);
    if (!info) return out.table.none = "The compiler gave no debug information, which has the frames: " + why, out;
    return frames(ask, *f, *info, code, object.text, line);
}

}  // namespace blit
