// Documentation comments from a function's signature (docstub.hpp): `/**`
// then Enter above a C or C++ function writes its Doxygen block, above a
// JavaScript or TypeScript one its JSDoc and above a Java method its
// Javadoc; `///` then Enter above a Rust fn its rustdoc; `"""` then
// Enter on the first line of a Python def its docstring (in the style
// blit.opt.docstring.style names), `%` then Enter after a MATLAB function
// line its help block; each as a snippet, Tab going from one place to type
// to the next. "Document the function (Doxygen, docstring or help block)" does the
// same for the function at the cursor (or after it, where the comment goes above).
#include <algorithm>

#include "appdoccomment.hpp"
#include "config.hpp"
#include "cxxtext.hpp"
#include "doc.hpp"
#include "strutil.hpp"
#include "docstub.hpp"
#include "vim.hpp"

namespace blit {

namespace {

std::string trimmed(std::string_view s) { return std::string(str_trim(s, " \t\r")); }

std::string line_text(const Editor& ed, u64 l) { return ed.buf.text(ed.buf.line_start(l), ed.line_end(l) - ed.buf.line_start(l)); }

std::string indent_of(const std::string& s) { return s.substr(0, s.find_first_not_of(" \t") == std::string::npos ? s.size() : s.find_first_not_of(" \t")); }

bool c_like(const std::string& lang) { return lang == "c" || lang == "cpp" || lang == "cuda" || lang == "objc" || lang == "hip"; }

// The languages whose functions are read with their body (JavaScript's, for
// what it returns) and documented above: docstub_text()'s name for each ("" none).
std::string_view documented_above(const std::string& lang) {
    if (lang == "javascript" || lang == "jsx") return "javascript";
    if (lang == "typescript" || lang == "tsx") return "typescript";
    if (lang == "java" || lang == "rust") return lang == "java" ? "java" : "rust";
    return {};
}

// The comment for the function whose text starts at line `l` ("" none does).
std::string comment_above(const Editor& ed, u64 l, std::string_view kind) {
    constexpr u64 kLines = 400, kBytes = 64 << 10;
    const u64 from = ed.buf.line_start(l), end = l + kLines < ed.buf.line_count() ? ed.buf.line_start(l + kLines) : ed.buf.size();
    const std::string text = ed.buf.text(from, std::min(end - from, kBytes));
    DocSig sig;
    const bool found = kind == "java" ? docstub_java(text, &sig) : kind == "rust" ? docstub_rust(text, &sig) : docstub_js(text, kind == "typescript", &sig);
    return found ? docstub_text(kind, sig, "") : std::string();
}

// A C declaration from line `l` on: its lines to its { or ; (ten at most).
std::string c_decl_from(const Editor& ed, u64 l) {
    std::string out;
    for (u64 k = l; k < ed.buf.line_count() && k < l + 10; ++k) {
        const std::string t = line_text(ed, k);
        out += t + " ";
        if (t.find('{') != std::string::npos || t.find(';') != std::string::npos) break;
    }
    return out;
}

// The function declared from line `l` on, a constructor known by the struct or class it is in.
bool c_function_at(const Editor& ed, u64 l, DocSig* sig) {
    constexpr u64 kBefore = 1 << 20;  // (as far back as that record's start is looked for)
    const u64 at = ed.buf.line_start(l), from = at > kBefore ? at - kBefore : 0;
    const std::string decl = c_decl_from(ed, l);
    if (docstub_c(decl, sig)) return true;
    const std::string text = ed.buf.text(from, at - from);
    return docstub_c(decl, sig, enclosing_record(text, text.size()));
}

// The Python def that starts on line `l`, if one does.
bool python_def_at(const Editor& ed, u64 l, PyDefSpan* def) {
    constexpr u64 kLines = 1000, kBytes = 256 << 10;
    const std::string t = trimmed(line_text(ed, l));
    if (!t.starts_with("def ") && !t.starts_with("async def ")) return false;
    const u64 from = ed.buf.line_start(l), end = l + kLines < ed.buf.line_count() ? ed.buf.line_start(l + kLines) : ed.buf.size();
    return docstub_python_def(ed.buf.text(from, std::min(end - from, kBytes)), def);
}

// The one whose colon is on line `end`: its text, and the line it starts on.
bool python_def_ending(const Editor& ed, u64 end, std::string* def, u64* first) {
    for (u64 k = end + 1; k-- > 0 && k + 40 > end;)
        if (PyDefSpan s; python_def_at(ed, k, &s) && k + s.colon == end) {
            *def = std::move(s.def);
            *first = k;
            return true;
        }
    return false;
}

// Whether a line is in the def that starts on line `l`, its first and the
// blank ones right after its body too.
bool in_python_def(const Editor& ed, u64 l, const PyDefSpan& def, u64 line) {
    for (u64 k = l + def.end; k <= line; ++k)
        if (!trimmed(line_text(ed, k)).empty()) return false;
    return true;
}

// Its body's text (the lines after `from` further in than `indent`).
std::string python_body(const Editor& ed, u64 from, size_t indent) {
    std::string body;
    for (u64 k = from; k < ed.buf.line_count() && k < from + 400; ++k) {
        const std::string t = line_text(ed, k);
        if (trimmed(t).empty()) continue;
        if (indent_of(t).size() <= indent) break;
        body += trimmed(t) + "\n";
    }
    return body;
}

}  // namespace

// (blit has no grammar for Java: its files are known by their name here.)
std::string DocCommentFeature::language_here() {
    std::string lang = docs_.code_language();
    return lang.empty() && docs_.front_path().ends_with(".java") ? "java" : lang;
}

bool DocCommentFeature::key(const SDL_KeyboardEvent& k) {
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (!docs_.inserting()) return false;
    Doc& d = *docs_.front_doc();
    Editor& ed = d.ed;
    if (d.read_only || d.vendor_locked() || d.drawn_over() || ed.has_selection() || ed.multi()) return false;
    const u64 cur = ed.cursor(), line = ed.buf.line_of(cur), start = ed.buf.line_start(line), end = ed.line_end(line);
    const std::string before = ed.buf.text(start, cur - start), after = trimmed(ed.buf.text(cur, end - cur)), what = trimmed(before);
    if (what != "/**" && what != "///" && what != "\"\"\"" && what != "'''" && what != "%") return false;
    const std::string lang = language_here();
    const std::string ind = indent_of(before);
    DocSig sig;
    std::string body;
    if (what == "/**" && c_like(lang) && (after.empty() || after == "*/")) {
        u64 next = line + 1;
        while (next < ed.buf.line_count() && trimmed(line_text(ed, next)).empty()) ++next;
        if (next >= ed.buf.line_count() || !c_function_at(ed, next, &sig)) return false;
        body = docstub_text("c", sig, "");
    } else if (const std::string_view kind = documented_above(lang); !kind.empty() && what == (kind == "rust" ? "///" : "/**") && (after.empty() || (after == "*/" && kind != "rust"))) {
        if (kind == "rust" && line > 0 && trimmed(line_text(ed, line - 1)).starts_with("///")) return false;  // (a comment there already, going on)
        u64 next = line + 1;
        while (next < ed.buf.line_count() && trimmed(line_text(ed, next)).empty()) ++next;
        if (next >= ed.buf.line_count()) return false;
        body = comment_above(ed, next, kind);
        if (body.empty()) return false;
    } else if ((what == "\"\"\"" || what == "'''") && lang == "python" && after.find_first_not_of(what[0]) == std::string::npos && line > 0) {  // (the quotes a pair put after it too)
        u64 above = line - 1;
        while (above > 0 && trimmed(line_text(ed, above)).empty()) --above;
        std::string def;
        u64 first = 0;
        if (!python_def_ending(ed, above, &def, &first) || ind.size() <= indent_of(line_text(ed, first)).size()) return false;
        if (!docstub_python(def, python_body(ed, line + 1, indent_of(line_text(ed, first)).size()), &sig)) return false;
        body = docstub_text("python", sig, workspace_.config().docstring_style);
        if (what == "'''") std::ranges::replace(body, '"', '\'');
    } else if (what == "%" && lang == "matlab" && after.empty() && line > 0) {
        u64 above = line - 1;
        while (above > 0 && trimmed(line_text(ed, above)).empty()) --above;
        if (!docstub_matlab(line_text(ed, above), &sig)) return false;
        body = docstub_text("matlab", sig, "");
    } else {
        return false;
    }
    docs_.snippet(body, start + ind.size(), end, {});
    status_.redraw();
    return true;
}

void DocCommentFeature::insert() {
    Doc& d = *docs_.front_doc();
    Editor& ed = d.ed;
    if (d.read_only || d.drawn_over()) return status_.notify("Not in a file of code", 1);
    if (docs_.vendor_refuse(d)) return;
    const std::string lang = language_here();
    const u64 line = ed.buf.line_of(ed.cursor());
    DocSig sig;
    u64 at_line = 0;  // (the comment goes on a new line before this one)
    std::string ind, body;
    if (c_like(lang)) {
        // (the function declared on the cursor's line or the next few)
        for (u64 l = line; l < ed.buf.line_count() && l < line + 6 && body.empty(); ++l) {
            const std::string t = trimmed(line_text(ed, l));
            if (t.empty() || t.starts_with("//") || t.starts_with("*") || t.starts_with("/*") || t.starts_with("#")) continue;
            if (c_function_at(ed, l, &sig)) at_line = l, ind = indent_of(line_text(ed, l)), body = docstub_text("c", sig, "");
        }
        if (body.empty()) return status_.notify("No function declared at the cursor", 1);
    } else if (const std::string_view kind = documented_above(lang); !kind.empty()) {
        for (u64 l = line; l < ed.buf.line_count() && l < line + 6 && body.empty(); ++l) {
            const std::string t = trimmed(line_text(ed, l));
            if (t.empty() || t.starts_with("//") || t.starts_with("*") || t.starts_with("/*")) continue;
            body = comment_above(ed, l, kind), at_line = l;
        }
        if (body.empty()) return status_.notify("No function declared at the cursor", 1);
        // (Above its annotations and attributes too.)
        while (at_line > 0 && trimmed(line_text(ed, at_line - 1)).starts_with(kind == "rust" ? "#[" : "@")) --at_line;
        ind = indent_of(line_text(ed, at_line));
    } else if (lang == "python") {
        // (the def the cursor is in or on)
        for (u64 l = line + 1; l-- > 0 && l + 400 > line && body.empty();) {
            PyDefSpan def;
            if (!python_def_at(ed, l, &def) || !in_python_def(ed, l, def, line)) continue;
            const u64 colon = l + def.colon;
            const std::string def_ind = indent_of(line_text(ed, l));
            at_line = colon + 1;
            ind = def_ind + (d.indent_tabs ? std::string("\t") : std::string(4, ' '));
            for (u64 b = colon + 1; b < ed.buf.line_count() && b < colon + 20; ++b)  // (the body's own indent)
                if (const std::string bt = line_text(ed, b); !trimmed(bt).empty()) {
                    if (indent_of(bt).size() > def_ind.size()) ind = indent_of(bt);
                    break;
                }
            if (docstub_python(def.def, python_body(ed, colon + 1, def_ind.size()), &sig)) body = docstub_text("python", sig, workspace_.config().docstring_style);
        }
        if (body.empty()) return status_.notify("The cursor is in no def", 1);
    } else if (lang == "matlab") {
        for (u64 l = line + 1; l-- > 0 && l + 400 > line && body.empty();)
            if (docstub_matlab(line_text(ed, l), &sig)) {
                at_line = l + 1;
                ind = indent_of(line_text(ed, l));
                if (at_line < ed.buf.line_count() && !trimmed(line_text(ed, at_line)).empty()) ind = indent_of(line_text(ed, at_line));
                body = docstub_text("matlab", sig, "");
            }
        if (body.empty()) return status_.notify("The cursor is in no function", 1);
    } else {
        return status_.notify("Documentation comments are written for C, C++, JavaScript, TypeScript, Java, Rust, Python and MATLAB", 1);
    }
    // (a line of its own: the comment's indent on it, the snippet after that)
    const bool past_end = at_line >= ed.buf.line_count();
    const u64 at = past_end ? ed.buf.size() : ed.buf.line_start(at_line);
    const std::string nl = ed.crlf() ? "\r\n" : "\n";
    ed.replace(at, at, past_end ? nl + ind : ind + nl);
    const u64 from = at + (past_end ? nl.size() : 0) + ind.size();
    ed.move_to(from, false);
    docs_.snippet(body, from, from, {});
    status_.redraw();
}

}  // namespace blit
