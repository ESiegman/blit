// LaTeX and Typst (tex.hpp): magic comments, which file is a root, the
// build commands, SyncTeX's answers read; and the build's problems
// (buildscan.cpp): LaTeX's -file-line-error lines and Typst's errors.
// SyncTeX's output here is written by hand in its documented layout.
#include <cstdio>
#include <string>

#include "buildscan.hpp"
#include "tex.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    TexMagic m = tex_magic("% !TEX root = ../main.tex\n%!TEX program = xelatex\n\\section{One}\n% !TEX root = no.tex\n");
    check("the root and the engine", m.root + "|" + m.program, "../main.tex|xelatex");
    m = tex_magic("\\documentclass{article}\n% !TEX root = late.tex\n");
    check("a magic comment after the text: not one", m.root, "");
    check("a root", std::to_string(tex_is_root("%% notes\n\\documentclass[11pt]{article}\n")), "1");
    check("\\documentclass commented out: not a root", std::to_string(tex_is_root("% \\documentclass{article}\n\\section{x}\n")), "0");
    check("latexmk, else pdflatex",
          tex_build_command("main.tex", ""),
          "if command -v latexmk >/dev/null 2>&1; then latexmk -pdf -synctex=1 -interaction=nonstopmode -file-line-error 'main.tex'; else 'pdflatex' "
          "-synctex=1 -interaction=nonstopmode -file-line-error 'main.tex'; fi");
    check("xelatex", tex_build_command("it's.tex", "xelatex").substr(0, 120),
          std::string("if command -v latexmk >/dev/null 2>&1; then latexmk -pdfxe -synctex=1 -interaction=nonstopmode -file-line-error 'it'\\''s.tex'; else 'x").substr(0, 120));
    check("typst", tex_build_command("paper.typ", ""), "typst compile 'paper.typ'");
    check("the PDF", tex_pdf_of("/a/b.c/main.tex") + " " + tex_pdf_of("/a/paper.typ"), "/a/b.c/main.pdf /a/paper.pdf");

    SyncView v;
    const bool viewed = synctex_view_read(
        "This is SyncTeX command line utility, version 1.5\nSyncTeX result begin\nOutput:/w/main.pdf\nPage:2\nx:72.00\ny:144.50\nh:72.00\nv:150.00\nW:300.0\nH:9.0\nbefore:\noffset:0\n"
        "middle:\nafter:\nOutput:/w/main.pdf\nPage:3\nx:1\ny:1\nSyncTeX result end\n",
        &v);
    check("view: the first record's page and place", std::to_string(viewed) + " " + std::to_string(v.page) + " " + std::to_string(static_cast<int>(v.y * 10)), "1 2 1445");
    SyncEdit e;
    const bool edited = synctex_edit_read("SyncTeX result begin\nOutput:/w/main.pdf\nInput:/w/./chapters/one.tex\nLine:17\nColumn:-1\nOffset:0\nContext:\nSyncTeX result end\n", &e);
    check("edit: the file and line", std::to_string(edited) + " " + e.input + ":" + std::to_string(e.line) + ":" + std::to_string(e.column), "1 /w/chapters/one.tex:17:-1");
    check("no result", std::to_string(synctex_edit_read("SyncTeX result begin\nSyncTeX result end\n", &e)), "0");

    BuildScan scan("/w", [](const std::string&) { return true; });
    scan.feed(
        "This is pdfTeX, Version 3.141592653-2.6-1.40.26\n"
        "./chapters/one.tex:12: Undefined control sequence.\n"
        "l.12 \\foo\n"
        "main.tex:3: LaTeX Error: File `missing.sty' not found.\n"
        "Output written on main.pdf (1 page).\n"
        "error: unknown variable: undefined\n"
        "  \xE2\x94\x8C\xE2\x94\x80 paper.typ:4:2\n"
        "  \xE2\x94\x82\n"
        "warning: unused\n"
        "   \xE2\x94\x8C\xE2\x94\x80 /w/lib.typ:9:1\n");
    scan.finish();
    std::string got;
    for (const BuildProblem& p : scan.found()) got += p.path + ":" + std::to_string(p.line) + ":" + std::to_string(p.col) + " " + std::to_string(p.severity) + " " + p.message + "\n";
    check("the problems", got,
          "/w/chapters/one.tex:12:0 1 Undefined control sequence.\n/w/main.tex:3:0 1 LaTeX Error: File `missing.sty' not found.\n"
          "/w/paper.typ:4:2 1 unknown variable: undefined\n/w/lib.typ:9:1 2 unused\n");
    const TexMagic any = tex_magic("% !TeX root = ../main.tex\n% !TeX program = lualatex\nA chapter\n");
    check("!TeX, as TeXstudio and VS Code write it", any.root + " " + any.program, "../main.tex lualatex");
    if (!failed) std::printf("tex: all passed\n");
    return failed ? 1 : 0;
}
