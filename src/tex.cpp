// LaTeX and Typst documents: their roots, their builds, SyncTeX read (tex.hpp).

#include "tex.hpp"

#include <cstdlib>

namespace blit {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

std::string quoted(const std::string& s) {
    std::string out = "'";
    for (const char c : s) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

// A "Key:value" line's value, of the first record (before a second "Output:" or the end).
bool field(std::string_view out, std::string_view key, std::string* value) {
    size_t at = 0;
    while (at < out.size()) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        const std::string_view l = trim(out.substr(at, nl - at));
        at = nl + 1;
        if (l.size() > key.size() && l.starts_with(key) && l[key.size()] == ':') {
            *value = std::string(l.substr(key.size() + 1));
            return true;
        }
    }
    return false;
}

}  // namespace

bool tex_is_typst(std::string_view path) { return path.ends_with(".typ"); }

bool tex_is_latex(std::string_view path) {
    for (const char* e : {".tex", ".sty", ".cls", ".ltx", ".dtx", ".bib"})
        if (path.ends_with(e)) return true;
    return false;
}

TexMagic tex_magic(std::string_view text) {
    TexMagic m;
    for (int n = 0; n < 20 && !text.empty(); ++n) {
        const size_t nl = text.find('\n');
        std::string_view l = trim(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (!l.starts_with('%')) {
            if (l.empty()) continue;
            break;  // (the magic comments come first)
        }
        while (!l.empty() && (l.front() == '%' || l.front() == ' ')) l.remove_prefix(1);
        if (!l.starts_with("!TEX ") && !l.starts_with("!tex ")) continue;
        l = trim(l.substr(5));
        const size_t eq = l.find('=');
        if (eq == std::string_view::npos) continue;
        std::string key(trim(l.substr(0, eq)));
        for (char& c : key) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        const std::string_view value = trim(l.substr(eq + 1));
        if (key == "root") m.root = std::string(value);
        else if (key == "program" || key == "ts-program") m.program = std::string(value);
    }
    return m;
}

bool tex_is_root(std::string_view text) {
    for (size_t at = 0; (at = text.find("\\documentclass", at)) != std::string_view::npos; ++at) {
        const size_t start = text.rfind('\n', at);
        const std::string_view before = text.substr(start == std::string_view::npos ? 0 : start + 1, at - (start == std::string_view::npos ? 0 : start + 1));
        if (before.find('%') == std::string_view::npos) return true;
    }
    return false;
}

std::string tex_build_command(const std::string& root_leaf, const std::string& program) {
    if (tex_is_typst(root_leaf)) return "typst compile " + quoted(root_leaf);
    const std::string engine = program.empty() ? "pdflatex" : program;
    const char* flag = engine == "xelatex" ? "-pdfxe" : engine == "lualatex" ? "-pdflua" : "-pdf";
    const std::string opts = " -synctex=1 -interaction=nonstopmode -file-line-error ";
    return "if command -v latexmk >/dev/null 2>&1; then latexmk " + std::string(flag) + opts + quoted(root_leaf) + "; else " + quoted(engine) + opts +
           quoted(root_leaf) + "; fi";
}

std::string tex_pdf_of(const std::string& root) {
    const size_t slash = root.find_last_of('/'), dot = root.find_last_of('.');
    return (dot == std::string::npos || (slash != std::string::npos && dot < slash) ? root : root.substr(0, dot)) + ".pdf";
}

bool synctex_view_read(std::string_view out, SyncView* got) {
    std::string page, x, y;
    if (!field(out, "Page", &page) || !field(out, "y", &y)) return false;
    field(out, "x", &x);
    got->page = std::atoi(page.c_str());
    got->x = std::atof(x.c_str());
    got->y = std::atof(y.c_str());
    return got->page > 0;
}

bool synctex_edit_read(std::string_view out, SyncEdit* got) {
    std::string input, line, column;
    if (!field(out, "Input", &input) || !field(out, "Line", &line)) return false;
    for (size_t at; (at = input.find("/./")) != std::string::npos;) input.erase(at, 2);
    got->input = input;
    got->line = std::atoi(line.c_str());
    got->column = field(out, "Column", &column) ? std::atoi(column.c_str()) : -1;
    return !got->input.empty() && got->line > 0;
}

}  // namespace blit
