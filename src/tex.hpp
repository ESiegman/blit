#pragma once

// LaTeX and Typst documents (apptex.cpp): which file is the document's
// root, the command that builds it, and SyncTeX's answers read. Nothing
// here runs anything.

#include <string>
#include <string_view>

namespace blit {

bool tex_is_typst(std::string_view path);           // .typ
bool tex_is_latex(std::string_view path);           // .tex .sty .cls .ltx .dtx .bib
// The magic comments in a LaTeX file's first lines: "% !TEX root = main.tex"
// (as written: relative to the file's folder) and "% !TEX program = xelatex".
struct TexMagic {
    std::string root, program;
};
TexMagic tex_magic(std::string_view text);
// Whether the text begins a document: \documentclass outside a comment.
bool tex_is_root(std::string_view text);
// The command that builds the root (its name, from its folder): latexmk
// with SyncTeX on and errors as "file:line: ..." where latexmk is on the
// PATH, else the engine once; `typst compile` for Typst.
std::string tex_build_command(const std::string& root_leaf, const std::string& program);
// The PDF a root makes: its name with .pdf.
std::string tex_pdf_of(const std::string& root);

// `synctex view -i LINE:COL:FILE -o PDF`'s first record: the page (from 1)
// and the place on it, in points from its top left.
struct SyncView {
    int page = 0;
    double x = 0, y = 0;
};
bool synctex_view_read(std::string_view out, SyncView* got);
// `synctex edit -o PAGE:X:Y:PDF`'s: the source file and line (from 1).
struct SyncEdit {
    std::string input;
    int line = 0, column = -1;
};
bool synctex_edit_read(std::string_view out, SyncEdit* got);

}  // namespace blit
