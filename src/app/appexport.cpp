// Markdown exported as a PDF (appexport.hpp).
#include "appexport.hpp"

#include <algorithm>
#include <ctime>
#include <functional>
#include <utility>

#include "../gpu/picture.h"
#include "appcite.hpp"
#include "appmarkdown.hpp"
#include "appnotelinks.hpp"
#include "appnotes.hpp"
#include "apppdf.hpp"
#include "diagram.hpp"
#include "doc.hpp"
#include "docpdf.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "noteembed.hpp"
#include "notefiles.hpp"
#include "notequeryrun.hpp"
#include "noteoutput.hpp"
#include "noteresult.hpp"
#include "noteresultread.hpp"
#include "picturelink.hpp"
#include "picturestore.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostPicture = 128u << 20;  // a picture's file larger than this is left out
constexpr int kMostSide = 2400;           // and one that goes in as pixels is made this size at most (300 to the inch over a page)

bool picture_of(const std::string& bytes, DocPicture* out) {
    if (int w = 0, h = 0, channels = 0; jpeg_as_is(bytes, &w, &h, &channels)) {
        out->jpeg = bytes, out->w = w, out->h = h, out->channels = channels;
        return true;
    }
    BlitPicture p{};
    char err[200] = "";
    if (!blit_picture_read(bytes.data(), bytes.size(), kMostSide, &p, err, sizeof err)) return false;
    if (p.vector && p.w > 0 && p.h > 0) {  // (shapes: drawn large enough to be sharp in print)
        const double k = std::min(4.0, static_cast<double>(kMostSide) / std::max(p.w, p.h));
        BlitPicture larger{};
        if (k > 1 && blit_picture_draw(bytes.data(), bytes.size(), static_cast<int>(p.w * k), static_cast<int>(p.h * k), &larger, err, sizeof err)) {
            larger.full_w = p.full_w, larger.full_h = p.full_h;
            blit_picture_free(&p);
            p = larger;
        }
    }
    out->rgba.assign(p.rgba, p.rgba + static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4);
    out->w = p.w, out->h = p.h, out->full_w = p.full_w, out->full_h = p.full_h;
    blit_picture_free(&p);
    return true;
}

// The time now as a PDF has it: "D:20261222183000Z".
std::string made_now() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    ::gmtime_r(&t, &tm);
    char s[32];
    return std::strftime(s, sizeof s, "D:%Y%m%d%H%M%SZ", &tm) ? s : "";
}

}  // namespace

struct ExportFeature::Work {
    std::string text, path, pdf, folder;
    std::string note;    // a note's path from the notes folder ("": it is none), and what it embeds is found with
    NoteSources notes;
    CiteAsk cites;
    BibStyle style{};
    std::string font, code_font;
    int code_index = 0;
    std::string paper;
    bool web = false, colour = false;
    SyntaxOptions syntax;
    std::vector<GrammarSource> grammars;
};
struct ExportFeature::Made {
    size_t pages = 0;
    std::vector<std::string> wrong;
    std::string failed;
};

void ExportFeature::on_worker(const std::string& path, std::function<std::function<void()>(std::stop_token)> work) {
    if (!is_remote(path)) tasks_.job(std::move(work));
    else if (!tasks_.remote_errand(std::move(work))) under_way_ = false;
}

void ExportFeature::to_pdf() {
    const Doc* d = docs_.front_doc();
    if (d && d->md)  // (a preview: the file it shows)
        if (const u64 source = previews_.source_of(*d)) d = docs_.find_doc(source);
    if (!d || d->drawn_over() || docs_.doc_language(*d) != "markdown") return status_.notify("Markdown files and notes are exported to PDF: this is neither", 1);
    if (d->loading) return status_.notify("The file is still being read", 1);
    if (d->ed.path.empty()) return status_.notify("Save the document first: its PDF goes beside it", 1);
    if (under_way_) return status_.notify("A document is still being exported", 1);
    auto w = std::make_shared<Work>();
    const Config& cfg = workspace_.config();
    w->text = d->ed.buf.text(0, d->ed.buf.size());
    w->path = full_path(d->ed.path), w->folder = parent_of(w->path);
    w->pdf = w->path.substr(0, w->path.rfind('.')) + ".pdf";
    w->cites = cites_.ask_of(*d, &w->style);
    w->font = cfg.markdown_pdf_font, w->paper = cfg.markdown_paper;
    w->code_font = frame_.font().path(), w->code_index = frame_.font().index();
    w->web = cfg.markdown_web_pictures, w->colour = cfg.syntax;
    w->syntax.parser_dirs = cfg.parser_dirs, w->syntax.query_dirs = cfg.query_dirs;
    w->syntax.parsers = grammar_parsers(grammar_list(cfg.grammars));
    w->grammars = cfg.grammars;
    under_way_ = true;
    // (A note's: once the notes it may embed have been read.)
    if (notes_.inside(w->path).empty()) return ask(w);
    links_.with_names([this, w] {
        if (!links_.showing(w->path, nullptr, false, &w->notes, &w->note)) w->note.clear();
        ask(w);
    });
}

// A PDF there that blit did not write is asked about first.
void ExportFeature::ask(const std::shared_ptr<Work>& w) {
    on_worker(w->path, [this, w](std::stop_token stop) -> std::function<void()> {
        std::string head, why;
        const int kind = fs_kind(w->pdf);
        const bool other = kind == 1 && !(fs_read_range(w->pdf, 0, 64 * 1024, 64 * 1024, &head, &why, stop) && head.contains("/Producer (blit)"));
        return [this, w, kind, other] {
            const std::string name(path_base(w->pdf));
            if (kind == 2 || (other && !status_.confirm(name + " is there already, and blit did not write it. Write over it?", "Write over it"))) {
                under_way_ = false;
                if (kind == 2) status_.notify("Not exported: " + name + " is a folder", 2);
                return;
            }
            write(w);
        };
    });
}

void ExportFeature::write(const std::shared_ptr<Work>& w) {
    on_worker(w->path, [this, w](std::stop_token stop) -> std::function<void()> {
        Made made;
        std::string text = w->text;
        if (!w->note.empty()) {
            NoteLookup at = note_lookup(w->notes);
            at.links = false;  // (nothing on a page opens a note)
            at.result = [&](const std::string& block, i64) {
                if (block.starts_with(kNoteQueryFence))
                    return note_query_page({block.substr(std::string_view(kNoteQueryFence).size()), w->note, std::make_shared<const std::map<std::string, std::string>>(w->notes.open), note_today()}, w->notes.folders, cache_dir(), false);
                return note_result_markdown(note_result_get(block, note_result_home_of(w->notes.folders, w->note), true, stop), -1);
            };
            NoteShown shown = note_shown(w->text, w->note, at);
            text = std::move(shown.text), made.wrong = std::move(shown.wrong);
        } else {
            text = note_outputs_marked(text);
        }
        std::string stamp;
        if (text.contains('@'))
            if (const std::shared_ptr<const CiteBook> book = cite_load(w->cites, &stamp, stop)) {
                CitedText cited;
                if (citations_write(text, *book, w->style, &cited)) text = std::move(cited.text);
                for (const std::string& k : cited.unknown) made.wrong.push_back("[@" + k + "] is in none of its .bib files");
                for (const std::string& k : book->wrong) made.wrong.push_back(k);
            }
        DocPdfLook look;
        if (!paper_size(w->paper, &look.page_w, &look.page_h)) paper_size("letter", &look.page_w, &look.page_h);
        look.faces = print_faces(w->font);
        if (look.faces.regular.path.empty() && !w->font.empty()) {
            made.wrong.push_back("there is no font \"" + w->font + "\" (markdown.pdf_font): the system's is used");
            look.faces = print_faces("");
        }
        look.code = {w->code_font, w->code_index};
        look.fallbacks = font_fallbacks();
        look.made = made_now();
        look.today = diagram_today();
        look.stop = stop;
        if (w->colour) look.colour = [&](std::string_view word, std::string_view code, std::vector<u8>* inks) { return markdown_code_colours(word, code, w->grammars, w->syntax, inks); };
        look.picture = [&](const std::string& src, DocPicture* out) {
            std::string path = picture_source(w->folder, src, w->web), bytes, why;
            if (path.empty()) return false;
            if (path.starts_with("http://") || path.starts_with("https://")) return picture_web_read(path, &bytes, &why, stop) && picture_of(bytes, out);
            return fs_read_whole(path, &bytes, &why, kMostPicture, stop) && picture_of(bytes, out);
        };
        DocPdfMade pdf;
        std::string why;
        if (!doc_pdf(text, look, &pdf)) made.failed = stop.stop_requested() ? "stopped" : "no font to set its text in was found (markdown.pdf_font names one)";
        else if (!fs_write(w->pdf, pdf.bytes, &why)) made.failed = why;
        made.pages = pdf.pages;
        made.wrong.insert(made.wrong.end(), pdf.wrong.begin(), pdf.wrong.end());
        return [this, pdf_path = w->pdf, made = std::move(made)] { done(pdf_path, made); };
    });
}

void ExportFeature::done(const std::string& pdf, const Made& made) {
    under_way_ = false;
    const std::string name(path_base(pdf));
    if (!made.failed.empty()) return status_.notify("Not exported: " + made.failed, 2);
    std::string said = "Exported " + name + ", " + std::to_string(made.pages) + (made.pages == 1 ? " page" : " pages");
    std::string all = said;
    for (const std::string& w : made.wrong) all += "\n" + w;
    if (!made.wrong.empty()) said += ": " + made.wrong[0] + (made.wrong.size() > 1 ? " (and " + std::to_string(made.wrong.size() - 1) + " more: see the messages)" : "");
    pdfs_.show_beside(pdf);
    status_.notify(said, made.wrong.empty() ? 0 : 1, all);
    status_.redraw();
}

}  // namespace blit
