// LaTeX and Typst (tex.hpp): "Build the document" builds the root of the
// file in front (latexmk with SyncTeX, or the engine; typst compile) in a
// terminal tab whose problems go to the Problems, and shows the PDF in a
// split beside it (read again when it changes). Once built, saving any of
// the document's files builds it again. With SyncTeX (LaTeX's), "Show the
// place in the PDF" goes from the cursor to its place in the PDF, and
// Cmd+click (Ctrl+click elsewhere) on the PDF goes back to the source.
// A document on another machine is built there, and its places asked there.

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include "apppdf.hpp"
#include "builds.hpp"
#include "doc.hpp"
#include "strutil.hpp"
#include "fsio.hpp"
#include "hops.hpp"
#include "missing.hpp"
#include "pdftabs.hpp"
#include "remote.hpp"
#include "tex.hpp"

namespace blit {

namespace {

std::string folder_of(const std::string& p) { return path_dir(p).empty() ? "." : std::string(path_dir(p)); }

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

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

namespace {

// The root of the document the file is part of: its "% !TEX root", else
// itself where it begins a document, else the folder's main.tex or the
// first .tex in it that does (a chapter \input by it). Its program: the
// magic comment's engine, the file's own or the root's. (Another machine's
// file: a worker's call.)
TexRoot root_of(const std::string& full) {
    TexRoot r{full, {}};
    if (tex_is_typst(full)) return r;
    std::string text;
    fs_read(full, &text, 64 * 1024);
    const TexMagic m = tex_magic(text);
    if (!m.root.empty()) r.file = tidied(path_in(folder_of(full), m.root));
    else if (!tex_is_root(text)) {
        const std::string dir = folder_of(full);
        std::string found, head;
        if (fs_read(dir + "/main.tex", &head, 64 * 1024) && tex_is_root(head)) found = dir + "/main.tex";
        for (const FsEntry& e : found.empty() ? fs_list(dir) : std::vector<FsEntry>{})
            if (!e.dir && e.name.ends_with(".tex") && fs_read(dir + "/" + e.name, &head, 64 * 1024) && tex_is_root(head)) {
                found = dir + "/" + e.name;
                break;
            }
        if (!found.empty()) r.file = found;
    }
    r.program = m.program;
    if (r.program.empty() && r.file != full) {
        fs_read(r.file, &text, 64 * 1024);
        r.program = tex_magic(text).program;
    }
    return r;
}

// Whether the PDF is there, and whether SyncTeX has its places (the file it wrote beside it).
struct PdfThere {
    bool pdf = false, synctex = false;
};
PdfThere look_at(const std::string& pdf) {
    const std::string stem = pdf.substr(0, pdf.size() - 4);
    return {fs_kind(pdf) == 1, fs_kind(stem + ".synctex.gz") == 1 || fs_kind(stem + ".synctex") == 1};
}

std::string host_of(const std::string& path) {
    std::string host, there;
    split_remote(path, &host, &there);
    return host;
}

// (" on box", for a file on another machine)
std::string on_host(const std::string& path) { return is_remote(path) ? " on " + hop_label(host_of(path)) : std::string(); }

}  // namespace

// What is read of the files, then what is done with it: here at once, of
// another machine's on the worker that waits for it.
template <class Got>
void PdfFeature::tex_read(const std::string& path, std::function<Got()> read, std::function<void(const Got&)> then) {
    if (!is_remote(path)) return then(read());
    tasks_.remote_errand([read = std::move(read), then = std::move(then)](std::stop_token) -> std::function<void()> { return [then, got = read()] { then(got); }; });
}

void PdfFeature::tex_with_root(const std::string& full, std::function<void(const TexRoot&)> then) {
    tex_read<TexRoot>(full, [full] { return root_of(full); }, std::move(then));
}

void PdfFeature::tex_with_pdf(const std::string& pdf, std::function<void(bool there)> then) {
    tex_read<PdfThere>(pdf, [pdf] { return look_at(pdf); }, [this, pdf, then = std::move(then)](const PdfThere& is) {
        if (is.synctex) tex_synced_.insert(pdf);
        else tex_synced_.erase(pdf);
        then(is.pdf);
    });
}

// Whether SyncTeX has the PDF's places. (Another machine's: as it was when
// it was built, or last asked about, from here.)
bool PdfFeature::tex_synced(const std::string& pdf) const { return is_remote(pdf) ? tex_synced_.contains(pdf) : pdf.size() > 4 && look_at(pdf).synctex; }

// "Build the document (LaTeX or Typst)": the file in front's (saved first).
void PdfFeature::tex_build() {
    const Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || (!tex_is_latex(d.ed.path) && !tex_is_typst(d.ed.path))) return status_.notify("Not a LaTeX or Typst file", 1);
    const std::string full = full_path(d.ed.path);
    tex_waits_.clear();
    if (!docs_.front_save()) return;
    if (is_remote(full) && docs_.front_modified()) tex_waits_ = full;  // (on its way there: built once it is written, tex_saved)
    else tex_build_root(full);
}

void PdfFeature::tex_build_root(const std::string& file) {
    tex_with_root(file, [this](const TexRoot& r) { tex_run(r); });
}

void PdfFeature::tex_run(const TexRoot& r) {
    const std::string& root = r.file;
    if (root.ends_with(".bib") || root.ends_with(".sty") || root.ends_with(".cls"))  // (a part of a document: nothing to run LaTeX on)
        return status_.notify("No document of " + leaf(root) + "'s in its folder: a .tex with a \\documentclass, or a \"% !TEX root = \" line in it that says which", 1);
    if (tex_building_.contains(root)) {  // (one running: once more when it ends)
        tex_building_[root] = true;
        return;
    }
    tex_building_[root] = false;
    tex_built_.insert(root);
    const std::string cmd = tex_build_command(leaf(root), r.program);
    layout_.focus_kept([&] {
        tasks_.run_command(folder_of(root), cmd, (tex_is_typst(root) ? "Typst: " : "LaTeX: ") + leaf(root), [this, root](int status) {
            const bool again = tex_building_[root];
            tex_building_.erase(root);
            if (status == TaskRunner::kClosed) status_.redraw();  // (closed, or another run in its place: nothing of its to say)
            else if (status != 0) status_.notify((tex_is_typst(root) ? "Typst" : "LaTeX") + std::string(" could not build ") + leaf(root) + on_host(root) + ": its problems are in the Problems", 1);
            else tex_with_pdf(tex_pdf_of(root), [this, root](bool there) { tex_show_pdf(root, there, true); });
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
void PdfFeature::tex_show_pdf(const std::string& root, bool there, bool built) {
    const std::string pdf = tex_pdf_of(root);
    if (!layout_.open_id(pdf) && !there) return status_.notify("No PDF: " + pdf, 1);
    show_beside(pdf);
    if (built) status_.notify("Built " + leaf(pdf) + on_host(pdf));
    status_.redraw();
}

// A file saved: its document built again, if it was built before and its
// PDF is still open (closing the PDF stops it). Another machine's, once it
// is written there: then a build asked for meanwhile starts too.
void PdfFeature::tex_saved(const std::string& path) {
    if (!tex_is_latex(path) && !tex_is_typst(path)) return;
    const std::string full = full_path(path);
    if (!tex_waits_.empty() && tex_waits_ == full) {
        tex_waits_.clear();
        return tex_build_root(full);
    }
    const std::string host = host_of(full);
    if (std::ranges::none_of(tex_built_, [&](const std::string& root) { return host_of(root) == host; })) return;
    tex_with_root(full, [this](const TexRoot& r) {
        if (tex_built_.contains(r.file) && layout_.open_id(tex_pdf_of(r.file))) tex_run(r);
    });
}

// "Show the place in the PDF (SyncTeX)": the cursor's line in the built PDF.
void PdfFeature::tex_forward() {
    const Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || !tex_is_latex(d.ed.path)) return status_.notify(tex_is_typst(d.ed.path) ? "SyncTeX is LaTeX's: a Typst PDF has none" : "Not a LaTeX file", 1);
    const std::string full = full_path(d.ed.path);
    const u64 line = d.ed.buf.line_of(d.ed.cursor()) + 1, col = d.ed.cursor() - d.ed.buf.line_start(line - 1) + 1;
    const std::string place = std::to_string(line) + ":" + std::to_string(col) + ":" + path_there(full);
    tex_with_root(full, [this, place](const TexRoot& r) {
        tex_with_pdf(tex_pdf_of(r.file), [this, place, root = r.file](bool there) { tex_forward_in(root, place, there); });
    });
}

void PdfFeature::tex_forward_in(const std::string& root, const std::string& place, bool there) {
    const std::string pdf = tex_pdf_of(root);
    if (!there) return status_.notify("No PDF yet: \"Build the document\" makes " + leaf(pdf), 1);
    tasks_.host_run(host_of(root), {"synctex", "view", "-i", place, "-o", path_there(pdf)}, path_there(folder_of(root)),
             [this, root, pdf](int code, const std::string& out, const std::string& err) {
                 SyncView v;
                 if (code != 0 || !synctex_view_read(out, &v)) {
                     return status_.notify(code == 127 || err.find("not found") != std::string::npos ? not_installed("synctex", host_of(root)) + " (TeX Live's)"
                                                                                               : "SyncTeX has no place for this line (built with -synctex=1?)",
                                   1);
                 }
                 tex_show_pdf(root, true, false);
                 go_point(pdf, v.page - 1, v.y);
             });
}

// Cmd+click on a PDF: the source line at that place (SyncTeX's inverse search).
void PdfFeature::tex_inverse(const std::string& pdf, int page, double x, double y) {
    char at[96];
    std::snprintf(at, sizeof at, "%d:%.2f:%.2f:", page + 1, x, y);
    tasks_.host_run(host_of(pdf), {"synctex", "edit", "-o", at + path_there(pdf)}, path_there(folder_of(pdf)), [this, pdf](int code, const std::string& out, const std::string&) {
        SyncEdit e;
        if (code != 0 || !synctex_edit_read(out, &e)) return status_.notify("SyncTeX has no source for that place in " + leaf(pdf), 1);
        const std::string src = tidied(path_in(folder_of(pdf), e.input));
        const u64 line = static_cast<u64>(e.line - 1);
        if (const u64 id = layout_.open_id(src)) {
            docs_.show_doc(id);
            layout_.front_go(line, 0);
        } else {
            layout_.focus_split_where([](const Doc& front) { return !front.pdf; });  // (beside the PDF, not over it)
            docs_.open_at(src, line, 0);
        }
        status_.redraw();
    });
}

}  // namespace blit
