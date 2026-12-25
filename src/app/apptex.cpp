// LaTeX and Typst (tex.hpp): "Build the document" builds the root of the
// file in front (latexmk with SyncTeX, or the engine; typst compile) in a
// terminal tab whose problems go to the Problems, and shows the PDF in a
// split beside it (read again when it changes). Once built, saving any of
// the document's files builds it again. With SyncTeX (LaTeX's), "Show the
// place in the PDF" goes from the cursor to its place in the PDF, and
// Cmd+click (Ctrl+click elsewhere) on the PDF goes back to the source.

#include <memory>
#include <sys/stat.h>

#include "apppdf.hpp"
#include "builds.hpp"
#include "doc.hpp"
#include "strutil.hpp"
#include "fsio.hpp"
#include "pdftabs.hpp"
#include "remote.hpp"
#include "tex.hpp"

namespace blit {

namespace {

std::string folder_of(const std::string& p) {
    const size_t slash = p.find_last_of('/');
    return slash == std::string::npos ? std::string(".") : p.substr(0, slash);
}

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

bool exists(const std::string& p) {
    struct stat st;
    return ::stat(p.c_str(), &st) == 0;
}

// (a/b/../c made a/c)
std::string tidied(std::string p) {
    for (size_t at; (at = p.find("/./")) != std::string::npos;) p.erase(at, 2);
    for (size_t at; (at = p.find("/../")) != std::string::npos && at > 0;) {
        const size_t up = p.rfind('/', at - 1);
        if (up == std::string::npos) break;
        p.erase(up, at + 3 - up);
    }
    return p;
}

}  // namespace

// The root of the document the file is part of: its "% !TEX root", else
// itself where it begins a document, else the folder's main.tex or the
// first .tex in it that does (a chapter \input by it). (program: the
// magic comment's engine, the root's own or the file's.)
std::string PdfFeature::tex_root_of(const std::string& full, std::string* program) {
    if (tex_is_typst(full)) return full;
    std::string text;
    fs_read(full, &text, 64 * 1024);
    const TexMagic m = tex_magic(text);
    std::string root;
    if (!m.root.empty()) root = tidied(m.root.starts_with('/') ? m.root : folder_of(full) + "/" + m.root);
    else if (tex_is_root(text)) root = full;
    else {
        const std::string dir = folder_of(full);
        std::string found, head;
        if (fs_read(dir + "/main.tex", &head, 64 * 1024) && tex_is_root(head)) found = dir + "/main.tex";
        for (const FsEntry& e : found.empty() ? fs_list(dir) : std::vector<FsEntry>{})
            if (!e.dir && e.name.ends_with(".tex") && fs_read(dir + "/" + e.name, &head, 64 * 1024) && tex_is_root(head)) {
                found = dir + "/" + e.name;
                break;
            }
        root = found.empty() ? full : found;
    }
    if (program) {
        *program = m.program;
        if (program->empty() && root != full) {
            std::string rt;
            fs_read(root, &rt, 64 * 1024);
            *program = tex_magic(rt).program;
        }
    }
    return root;
}

// "Build the document (LaTeX or Typst)": the file in front's (saved first).
void PdfFeature::tex_build() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || (!tex_is_latex(d.ed.path) && !tex_is_typst(d.ed.path))) return status_.notify("Not a LaTeX or Typst file", 1);
    if (is_remote(d.ed.path)) return status_.notify("LaTeX and Typst are built here: this file is on another machine", 1);
    if (!docs_.front_save()) return;
    tex_build_root(full_path(d.ed.path));
}

void PdfFeature::tex_build_root(const std::string& file) {
    std::string program;
    const std::string root = tex_root_of(file, &program);
    if (root.ends_with(".bib") || root.ends_with(".sty") || root.ends_with(".cls"))  // (a part of a document: nothing to run LaTeX on)
        return status_.notify("No document of " + leaf(root) + "'s in its folder: a .tex with a \\documentclass, or a \"% !TEX root = \" line in it that says which", 1);
    if (tex_building_.contains(root)) {  // (one running: once more when it ends)
        tex_building_[root] = true;
        return;
    }
    tex_building_[root] = false;
    tex_built_.insert(root);
    const std::string cmd = tex_build_command(leaf(root), program);
    layout_.focus_kept([&] {
        tasks_.run_command(folder_of(root), cmd, (tex_is_typst(root) ? "Typst: " : "LaTeX: ") + leaf(root), [this, root](int status) {
            const bool again = tex_building_[root];
            tex_building_.erase(root);
            if (status == TaskRunner::kClosed) status_.redraw();  // (closed, or another run in its place: nothing of its to say)
            else if (status != 0) status_.notify((tex_is_typst(root) ? "Typst" : "LaTeX") + std::string(" could not build ") + leaf(root) + ": its problems are in the Problems", 1);
            else tex_show_pdf(root, true);
            if (again) tex_build_root(root);
        });
    });
}

bool PdfFeature::show_beside(const std::string& pdf) {
    if (const u64 id = layout_.open_id(pdf)) {
        recheck();
        layout_.tab_shown_there(id);
        return true;
    }
    bool shown = false;
    layout_.in_other_split([&] { shown = open(pdf); });
    return shown;
}

// The root's PDF in a split beside the source (read again where it is
// open already), and for LaTeX, the cursor's place in it.
void PdfFeature::tex_show_pdf(const std::string& root, bool built) {
    const std::string pdf = tex_pdf_of(root);
    if (!layout_.open_id(pdf) && !exists(pdf)) return status_.notify("No PDF: " + pdf, 1);
    show_beside(pdf);
    if (built) status_.notify("Built " + leaf(pdf));
    status_.redraw();
}

// A file saved: its document built again, if it was built before and its
// PDF is still open (closing the PDF stops it).
void PdfFeature::tex_saved(const std::string& path) {
    if (tex_built_.empty() || (!tex_is_latex(path) && !tex_is_typst(path)) || is_remote(path)) return;
    const std::string full = full_path(path), root = tex_root_of(full, nullptr);
    if (tex_built_.contains(root) && layout_.open_id(tex_pdf_of(root))) tex_build_root(full);
}

// "Show the place in the PDF (SyncTeX)": the cursor's line in the built PDF.
void PdfFeature::tex_forward() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || !tex_is_latex(d.ed.path)) return status_.notify(tex_is_typst(d.ed.path) ? "SyncTeX is LaTeX's: a Typst PDF has none" : "Not a LaTeX file", 1);
    const std::string full = full_path(d.ed.path);
    const std::string root = tex_root_of(full, nullptr), pdf = tex_pdf_of(root);
    if (!exists(pdf)) return status_.notify("No PDF yet: \"Build the document\" makes " + leaf(pdf), 1);
    const u64 line = d.ed.buf.line_of(d.ed.cursor()) + 1, col = d.ed.cursor() - d.ed.buf.line_start(line - 1) + 1;
    tasks_.host_run("", {"synctex", "view", "-i", std::to_string(line) + ":" + std::to_string(col) + ":" + full, "-o", pdf}, folder_of(root),
             [this, root, pdf](int code, const std::string& out, const std::string& err) {
                 SyncView v;
                 if (code != 0 || !synctex_view_read(out, &v)) {
                     return status_.notify(code == 127 || err.find("not found") != std::string::npos ? "No synctex program on the PATH (TeX Live's)"
                                                                                               : "SyncTeX has no place for this line (built with -synctex=1?)",
                                   1);
                 }
                 tex_show_pdf(root, false);
                 go_point(pdf, v.page - 1, v.y);
             });
}

// Cmd+click on a PDF: the source line at that place (SyncTeX's inverse search).
void PdfFeature::tex_inverse(const std::string& pdf, int page, double x, double y) {
    char at[96];
    std::snprintf(at, sizeof at, "%d:%.2f:%.2f:", page + 1, x, y);
    tasks_.host_run("", {"synctex", "edit", "-o", at + pdf}, folder_of(pdf), [this, pdf](int code, const std::string& out, const std::string&) {
        SyncEdit e;
        if (code != 0 || !synctex_edit_read(out, &e)) return status_.notify("SyncTeX has no source for that place in " + leaf(pdf), 1);
        const std::string src = e.input.starts_with('/') ? tidied(e.input) : tidied(folder_of(pdf) + "/" + e.input);
        if (const u64 id = layout_.open_id(src)) {
            docs_.show_doc(id);
        } else {
            layout_.focus_split_where([](const Doc& front) { return !front.pdf; });  // (beside the PDF, not over it)
            if (!docs_.open_file(src)) return;
        }
        layout_.front_go(static_cast<u64>(e.line - 1), 0);
        status_.redraw();
    });
}

}  // namespace blit
