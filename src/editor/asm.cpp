#include "asm.hpp"
#include "ir.hpp"

#include <cxxabi.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <map>
#include <unordered_set>

#include "strutil.hpp"
#include "json.hpp"
#include "windowshost.hpp"

namespace blit {

namespace {

int number(std::string_view s) {
    int n = 0;
    std::from_chars(s.data(), s.data() + s.size(), n);
    return n;
}

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// The quoted words of a directive ("dir" "name", or "path"), joined as a path.
std::string quoted_path(std::string_view s) {
    std::vector<std::string> parts;
    for (size_t at = 0; (at = s.find('"', at)) != std::string_view::npos;) {
        const size_t end = s.find('"', at + 1);
        if (end == std::string_view::npos) break;
        parts.emplace_back(s.substr(at + 1, end - at - 1));
        at = end + 1;
    }
    if (parts.empty()) return {};
    if (parts.size() >= 2 && !parts[1].empty() && parts[1][0] != '/') return parts[0] + "/" + parts[1];
    return parts.size() >= 2 && !parts[1].empty() ? parts[1] : parts[0];
}

// A section whose lines are code (and so shown): .text and its kinds, Mach-O's __TEXT.
bool code_section(std::string_view d) {
    if (d.starts_with(".text")) return true;
    if (!d.starts_with(".section")) return false;
    const std::string_view name = trim(d.substr(8));
    return name.starts_with(".text") || name.starts_with("__TEXT,__text") || name.starts_with("__TEXT,__textcoal");
}

bool name_byte(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '$'; }

}  // namespace

std::string demangle_names(std::string_view text) {
    std::string out;
    size_t copied = 0;
    for (size_t i = 0; i + 2 < text.size(); ++i) {
        // A name that starts here: _Z..., or Mach-O's __Z... (an underscore put before each).
        if (text[i] != '_' || (i > 0 && name_byte(text[i - 1]))) continue;
        const size_t z = text[i + 1] == 'Z' ? i : text[i + 1] == '_' && text[i + 2] == 'Z' ? i + 1 : std::string_view::npos;
        if (z == std::string_view::npos) continue;
        size_t end = z;
        while (end < text.size() && name_byte(text[end])) ++end;
        if (end - z < 4 || end - z > 4096) continue;
        std::string name(text.substr(z, end - z));
        // (GCC's local copies and clones: .constprop.0, .isra.0, .cold, kept after the name.)
        std::string tail;
        if (const size_t dot = name.find('.'); dot != std::string::npos) tail = name.substr(dot), name.resize(dot);
        int status = 0;
        char* d = abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status);
        if (d && status == 0) {
            out.append(text.substr(copied, i - copied));
            out += d;
            out += tail;
            copied = end;
        }
        std::free(d);
        i = end - 1;
    }
    if (!copied) return std::string(text);
    out.append(text.substr(copied));
    return out;
}

// The assembler's comment mark, from the first line that is all comment:
// '#' (x86), ';' (Apple's arm64) or "//" (arm64 elsewhere).
std::string_view comment_mark(std::string_view text) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view t = trim(text.substr(at, nl - at));
        at = nl + 1;
        if (t.starts_with("//")) return "//";
        if (t.starts_with(";")) return ";";
        if (t.starts_with("#")) return "#";
    }
    return "#";
}

// Where a .loc's code was inlined, out of the comment after it:
// "# clip.hpp:1:33 @[ sum.cpp:15:27 @[ main.cpp:3:5 ] ]", the innermost first.
static std::vector<LinePlaces::Place> inlined_at(std::string_view note, LinePlaces* places) {
    std::vector<LinePlaces::Place> out;
    for (size_t at = 0; (at = note.find("@[ ", at)) != std::string_view::npos;) {
        at += 3;
        std::string_view p = trim(note.substr(at, std::min(note.find(" @[ ", at), note.find(" ]", at)) - at));
        // (FILE:LINE:COLUMN)
        const size_t col = p.rfind(':'), row = col == std::string_view::npos || col == 0 ? std::string_view::npos : p.rfind(':', col - 1);
        if (row == std::string_view::npos || row == 0) continue;
        if (const int n = number(p.substr(row + 1)); n > 0) out.push_back({places->file(p.substr(0, row)), static_cast<u32>(n)});
    }
    return out;
}

std::vector<std::string> asm_lines_options(std::string_view text) {
    // How each such compiler signs its assembly (.ident), and what it takes to have .loc lines.
    struct Signed {
        std::string_view by;
        std::vector<std::string> options;
    };
    static const Signed kSigned[] = {{"GCC: (", {"-gno-variable-location-views"}}};
    if (text.find("\t.loc") != std::string_view::npos || text.find(".debug_line") == std::string_view::npos) return {};
    const size_t at = text.rfind(".ident");
    if (at == std::string_view::npos) return {};
    const std::string_view ident = text.substr(at, std::min(text.find('\n', at), text.size()) - at);
    for (const Signed& s : kSigned)
        if (ident.find(s.by) != std::string_view::npos) return s.options;
    return {};
}

AsmView read_asm(std::string_view text, std::string_view source, bool demangle) {
    AsmView v;
    const std::string_view mark_of = comment_mark(text);
    const char quote_or_mark[] = {'"', mark_of[0], 0};
    std::map<int, std::string> files;
    std::vector<LinePlaces::Place> calls;  // (where the code there was inlined, the innermost first)
    int file = -1;
    u32 line = 0;
    bool code = true;  // (until a section says otherwise: the start is .text)
    bool metadata = false;
    auto mark = [&](u8 st) {
        const u32 at = static_cast<u32>(v.text.size());
        if (!v.style.empty() && v.style.back() == st) return;
        if (!v.off.empty() && v.off.back() == at) v.style.back() = st;
        else v.off.push_back(at), v.style.push_back(st);
    };
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view raw = text.substr(at, nl - at);
        at = nl + 1;
        // (Outside the code, only what says where the code is: most of it is the debug information.)
        if (!code) {
            size_t k = 0;
            while (k < raw.size() && (raw[k] == ' ' || raw[k] == '\t')) ++k;
            if (k >= raw.size() || raw[k] != '.' || (raw.compare(k, 4, ".sec") != 0 && raw.compare(k, 4, ".tex") != 0 && raw.compare(k, 5, ".file") != 0)) continue;
        }
        // The line without its comment (outside quotes), the comment kept to show.
        std::string_view t = trim(raw), note;
        bool quoted = false;
        for (size_t k = 0; (k = t.find_first_of(quote_or_mark, k)) != std::string_view::npos; ++k) {
            if (t[k] == '"' && (k == 0 || t[k - 1] != '\\')) quoted = !quoted;
            else if (!quoted && t.substr(k).starts_with(mark_of)) {
                note = trim(t.substr(k));
                t = trim(t.substr(0, k));
                break;
            }
        }
        if (t.empty()) continue;
        // (AMDGPU's kernels' metadata, YAML between two directives: none of it code.)
        if (t == ".amdgpu_metadata") {
            metadata = true;
            continue;
        }
        if (metadata) {
            metadata = t != ".end_amdgpu_metadata";
            continue;
        }
        if (t[0] == '.' && t.back() != ':') {  // a directive
            if (t.starts_with(".file")) {
                const std::string_view rest = trim(t.substr(5));
                const int n = number(rest);
                files[n] = quoted_path(rest);
            } else if (t.starts_with(".loc ") || t.starts_with(".loc\t")) {
                const std::string_view rest = trim(t.substr(4));
                file = number(rest);
                const size_t sp = rest.find_first_of(" \t");
                line = sp == std::string_view::npos ? 0 : static_cast<u32>(number(trim(rest.substr(sp))));
                calls = inlined_at(note, &v.places);
            } else if (t.starts_with(".section") || t.starts_with(".text") || t.starts_with(".data") || t.starts_with(".bss") || t.starts_with(".cstring") ||
                       t.starts_with(".const")) {
                code = code_section(t);
            }
            continue;
        }
        if (!code) continue;
        const bool label = t.back() == ':' && t.find_first_of(" \t") == std::string_view::npos;
        if (label) {
            // (The compiler's own labels for the debug information and the unwinding: no place to go.)
            std::string_view name = t;
            if (name.starts_with('.')) name.remove_prefix(1);
            bool debug = (name.starts_with("LBB") || name.starts_with("LBE")) && name.find('_') == std::string_view::npos;  // (GCC's scopes; not Clang's blocks, LBB0_1)
            for (const std::string_view p : {"Ltmp", "Lfunc_begin", "Lfunc_end", "Lcfi", "Ldebug", "Ltext", "Letext", "LVL", "LVU", "LFB", "LFE", "LCFI"}) debug = debug || name.starts_with(p);
            if (debug) continue;
            mark(3);
            v.text += demangle ? demangle_names(t) : std::string(t);
        } else {
            // An instruction: its name, then (from the ninth column) its operands.
            mark(0);
            v.text += "    ";
            const size_t gap = t.find_first_of(" \t");
            const std::string_view name = t.substr(0, gap);
            v.text += name;
            if (gap != std::string_view::npos) {
                v.text.append(name.size() < 8 ? 8 - name.size() : 1, ' ');
                std::string ops(trim(t.substr(gap)));
                std::ranges::replace(ops, '\t', ' ');
                v.text += demangle ? demangle_names(ops) : ops;
            }
        }
        if (!note.empty()) {
            mark(4);
            v.text += "  ";
            v.text += demangle ? demangle_names(note) : std::string(note);
        }
        v.text += '\n';
        const auto f = files.find(file);
        v.line.push_back(!label && f != files.end() && same_source(f->second, source) ? line : 0);
        if (!label && f != files.end()) {
            v.places.add(v.places.file(f->second), line);
            for (const LinePlaces::Place& c : calls) v.places.add(c.file, c.line);
        }
        v.places.line_done();
    }
    if (!v.text.empty()) v.text.pop_back();
    return v;
}

namespace {

// The folder of a database entry, as blit writes it (a Windows machine's C:\x as /C:/x).
std::string entry_dir(json::Value e) { return windows_path(e["directory"].str()); }

// The words of a database entry's command: its arguments, else its
// command as a shell splits it (quotes and backslashes); on Windows a
// backslash is only a path's, but for one before a quote.
std::vector<std::string> entry_words(json::Value e) {
    std::vector<std::string> words;
    if (e["arguments"].is_array()) {
        for (const json::Value a : e["arguments"]) words.emplace_back(a.str());
        return words;
    }
    const std::string_view c = e["command"].str();
    const bool windows = windows_folder(entry_dir(e));
    std::string w;
    bool any = false;
    char quote = 0;
    for (size_t i = 0; i < c.size(); ++i) {
        const char ch = c[i];
        if (windows && (ch == '\'' || (ch == '\\' && !c.substr(i + 1).starts_with('"')))) {
            w += ch;
        } else if (quote) {
            if (ch == quote) quote = 0;
            else if (ch == '\\' && quote == '"' && i + 1 < c.size()) w += c[++i];
            else w += ch;
        } else if (ch == '"' || ch == '\'') {
            quote = ch, any = true;
        } else if (ch == '\\' && i + 1 < c.size()) {
            w += c[++i];
        } else if (ch == ' ' || ch == '\t') {
            if (any || !w.empty()) words.push_back(w);
            w.clear(), any = false;
        } else {
            w += ch;
        }
    }
    if (any || !w.empty()) words.push_back(w);
    return words;
}

std::string entry_file(json::Value e) {
    std::string path = windows_path(e["file"].str());
    if (!path.empty() && path[0] != '/') path = entry_dir(e) + "/" + path;
    return path;
}

}  // namespace

bool compile_entry(std::string_view compile_commands, std::string_view file, std::vector<std::string>* words, std::string* dir) {
    json::Doc doc;
    if (!doc.parse(std::string(compile_commands))) return false;
    for (const json::Value e : doc.root()) {
        if (entry_file(e) != file) continue;
        *words = entry_words(e);
        if (words->empty()) return false;
        *dir = entry_dir(e);
        return true;
    }
    return false;
}

std::vector<CompileCommand> compile_commands_read(std::string_view compile_commands) {
    std::vector<CompileCommand> out;
    json::Doc doc;
    if (!doc.parse(std::string(compile_commands))) return out;
    for (const json::Value e : doc.root())
        if (std::string f = entry_file(e); !f.empty()) out.push_back({std::move(f), entry_dir(e), entry_words(e)});
    return out;
}

CompileDatabase::CompileDatabase(std::string_view compile_commands) {
    for (CompileCommand& c : compile_commands_read(compile_commands))
        if (!c.words.empty() && by_file_.try_emplace(c.file, commands_.size()).second) commands_.push_back(std::move(c));
}

const CompileCommand* CompileDatabase::find(const std::string& file) const {
    const auto it = by_file_.find(file);
    return it == by_file_.end() ? nullptr : &commands_[it->second];
}

std::vector<std::string> compile_files(std::string_view compile_commands) {
    std::vector<std::string> out;
    std::unordered_set<std::string> seen;
    json::Doc doc;
    if (!doc.parse(std::string(compile_commands))) return out;
    for (const json::Value e : doc.root())
        if (std::string f = entry_file(e); !f.empty() && seen.insert(f).second) out.push_back(std::move(f));
    return out;
}

bool msvc_driver(std::string_view program) {
    if (const size_t slash = program.find_last_of("/\\"); slash != std::string_view::npos) program.remove_prefix(slash + 1);
    std::string name(program);
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (name.ends_with(".exe")) name.resize(name.size() - 4);
    return name == "cl" || name == "clang-cl";
}

std::vector<std::string> compile_view_command(std::vector<std::string> words, AsmKind kind, const std::vector<std::string>& extra) {
    // Its object and its dependencies left out; what is asked for, to the standard output.
    std::vector<std::string> argv;
    words = without_launcher(std::move(words));  // (which would take what is put after it for its own)
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        if (w == "-o" || w == "-MF" || w == "-MT" || w == "-MQ") {
            ++i;
            continue;
        }
        if (w == "-c" || w == "-MD" || w == "-MMD" || w.starts_with("-o") || w.starts_with("-flto") || w == "-g0") continue;
        argv.push_back(w);
    }
    if (argv.empty() || kind == AsmKind::kIr) return argv;  // (an IR's: its adapter says the rest)
    if (kind == AsmKind::kPreprocessed) argv.insert(argv.begin() + 1, {"-E", "-o", "-"});
    else argv.insert(argv.begin() + 1, {"-S", "-g", "-fno-asynchronous-unwind-tables", "-o", "-"});
    // (The options asked for last, so that they win: -O3 over the database's -O0.)
    argv.insert(argv.end() - 1, extra.begin(), extra.end());
    return argv;
}

bool asm_command(std::string_view compile_commands, std::string_view file, std::vector<std::string>* argv, std::string* dir, AsmKind kind,
                 const std::vector<std::string>& extra) {
    std::vector<std::string> words;
    if (!compile_entry(compile_commands, file, &words, dir)) return false;
    *argv = compile_view_command(std::move(words), kind, extra);
    return !argv->empty();
}

AsmView read_preprocessed(std::string_view text, std::string_view source) {
    AsmView v;
    bool ours = false;  // (in the file compiled, not a header it includes)
    u32 line = 0;
    bool blank = false;
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        // A line marker: # 12 "file" flags (GCC's and Clang's), or #line 12 "file" (MSVC's form).
        if (l.starts_with("# ") || l.starts_with("#line ")) {
            std::string_view rest = trim(l.substr(l[1] == ' ' ? 2 : 6));
            if (!rest.empty() && rest[0] >= '0' && rest[0] <= '9') {
                line = static_cast<u32>(number(rest));
                const size_t q = rest.find('"'), q2 = q == std::string_view::npos ? q : rest.find('"', q + 1);
                if (q2 != std::string_view::npos) ours = same_source(rest.substr(q + 1, q2 - q - 1), source);
                continue;
            }
        }
        // (Runs of blank lines as one: a header's are many.)
        const bool empty = trim(l).empty();
        if (!(empty && blank)) {
            v.text.append(l);
            v.text += '\n';
            v.line.push_back(ours && !empty ? line : 0);
        }
        blank = empty;
        ++line;
    }
    if (!v.text.empty()) v.text.pop_back();
    return v;
}

std::vector<std::string> analyzer_command(std::vector<std::string> words, bool apple) {
    std::vector<std::string> argv;
    words = without_launcher(std::move(words));
    if (words.empty()) return argv;
    // Which compiler: Clang's analyzer, else GCC's (cc and c++ are Clang on a Mac, GCC elsewhere).
    const std::string& cc = words[0];
    const std::string name = cc.substr(cc.find_last_of('/') + 1);
    const bool clang = name.find("clang") != std::string::npos || (apple && (name == "cc" || name == "c++"));
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        if (w == "-o" || w == "-MF" || w == "-MT" || w == "-MQ") {
            ++i;
            continue;
        }
        if (w == "-c" || w == "-MD" || w == "-MMD" || w.starts_with("-o") || w.starts_with("-flto") || w.starts_with("-fdiagnostics-color") ||
            w.starts_with("-fcolor-diagnostics") || w == "-Werror" || w.starts_with("-Werror="))
            continue;
        argv.push_back(w);
    }
    // Each step of a path the analyzer found told as a note, under its warning.
    if (clang) argv.insert(argv.begin() + 1, {"--analyze", "-Xclang", "-analyzer-output=text", "-fno-color-diagnostics", "-o", "/dev/null"});
    else argv.insert(argv.begin() + 1, {"-fanalyzer", "-fsyntax-only", "-fdiagnostics-path-format=separate-events", "-fdiagnostics-color=never"});
    return argv;
}

}  // namespace blit
