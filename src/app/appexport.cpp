// Markdown exported as a PDF or as HTML (appexport.hpp).
#include "appexport.hpp"

#include <algorithm>
#include <ctime>
#include <functional>
#include <utility>

#include "../gpu/picture.h"
#include "appcite.hpp"
#include "appmarkdown.hpp"
#include "appnotebook.hpp"
#include "appnotelinks.hpp"
#include "appnotes.hpp"
#include "apppdf.hpp"
#include "diagram.hpp"
#include "doc.hpp"
#include "dochtml.hpp"
#include "docpdf.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "notebookhtml.hpp"
#include "noteembed.hpp"
#include "notefiles.hpp"
#include "notequeryrun.hpp"
#include "noteoutput.hpp"
#include "noteresult.hpp"
#include "noteresultread.hpp"
#include "picturelink.hpp"
#include "picturestore.hpp"
#include "pngwrite.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "uri.hpp"
#include "vfs.hpp"
#include "webplots.hpp"

namespace blit {

namespace {

constexpr u64 kMostPicture = 128u << 20;  // a picture's file larger than this is left out
constexpr u64 kMostTemplate = 4u << 20;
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

// A picture as a browser takes it: as its file is, if it is of a kind they
// all know, else as a PNG.
bool picture_for_web(std::string bytes, std::string* out, std::string* mime) {
    for (const auto& [kind, as] : {std::pair<const char*, const char*>{"png", "image/png"}, {"jpg", "image/jpeg"}, {"gif", "image/gif"}, {"webp", "image/webp"}, {"bmp", "image/bmp"}})
        if (picture_kind(bytes) == kind) return *mime = as, *out = std::move(bytes), true;
    if (std::string_view(bytes).substr(0, 4096).contains("<svg")) return *mime = "image/svg+xml", *out = std::move(bytes), true;  // (in an <img>, where it runs nothing)
    BlitPicture p{};
    char err[200] = "";
    if (!blit_picture_read(bytes.data(), bytes.size(), kMostSide, &p, err, sizeof err)) return false;
    *mime = "image/png", *out = png_write(p.rgba, p.w, p.h);
    blit_picture_free(&p);
    return true;
}

// A profile as a list of them has it: "handout: PDF, without code, in report.md".
std::string profile_said(const ExportProfile& p) {
    std::string out = p.name + (p.format == "pdf" ? ": PDF" : ": HTML");
    for (size_t i = 0; i < p.leave_out.size(); ++i) out += (i ? ", " : ", without ") + p.leave_out[i];
    return out + (p.from.empty() ? "" : ", in " + p.from);
}

bool web_template(const std::string& from) {
    const std::string name = str_lower(from);
    return name.ends_with(".html") || name.ends_with(".htm");
}

// One that makes a page, for a PDF: what it leaves out, in its template if
// that is Markdown, beside the document (its `to` is the page's).
ExportProfile profile_as_pdf(ExportProfile p) {
    if (p.format == "pdf") return p;
    p.format = "pdf", p.to.clear();
    if (web_template(p.from)) p.from.clear();
    return p;
}

// The file beside the document with its name and this ending.
std::string beside(const std::string& path, const char* ending) {
    const std::string_view name = path_base(path);
    return path.substr(0, path.size() - name.size()) + std::string(name.substr(0, name.rfind('.'))) + ending;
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
    std::string text, path, to, folder;
    FileWrite out;                        // (`to`, once it may be written)
    ExportProfile profile;                // (of no name: all of it, "Export to PDF" and "Export to HTML")
    std::vector<std::string> templates;   // the folders its template is looked for in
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
    std::shared_ptr<NotebookPage> cells;  // (a notebook's, in place of the text)
    std::string python_in, python;        // and the project's Python with its folder, which makes the plots in it live ("": there are none)
};
struct ExportFeature::Made {
    size_t pages = 0;  // (a PDF's)
    std::vector<std::string> wrong;
    std::string failed;
};

void ExportFeature::on_worker(const std::string& path, std::function<std::function<void()>(std::stop_token)> work) {
    if (!tasks_.job_at(is_remote(path), std::move(work))) queue_.clear(), under_way_ = false;
}

// The Markdown in front, or the file a preview shows. Null, and why said.
Doc* ExportFeature::front() {
    Doc* d = docs_.front_doc();
    if (d && d->md)
        if (const u64 source = previews_.source_of(*d)) d = docs_.find_doc(source);
    if (!d || d->drawn_over() || docs_.doc_language(*d) != "markdown") return status_.notify("Markdown files and notes are exported: this is neither", 1), nullptr;
    if (d->loading) return status_.notify("The file is still being read", 1), nullptr;
    if (d->ed.path.empty()) return status_.notify("Save the document first: what is made of it goes beside it", 1), nullptr;
    if (under_way_) return status_.notify("A document is still being exported", 1), nullptr;
    return d;
}

std::vector<std::string> ExportFeature::template_folders(const std::string& path) const {
    const std::string own = parent_of(path);
    std::vector<std::string> out = {own, own + "/templates"};
    const NoteFolders& notes = notes_.folders();
    if (const std::string place = notes.place(path); !place.empty()) out.push_back(notes.all()[notes.of(place)].path + "/templates");
    return out;
}

std::shared_ptr<ExportFeature::Work> ExportFeature::work_of(const Doc& d) {
    auto w = std::make_shared<Work>();
    const Config& cfg = workspace_.config();
    w->text = d.ed.buf.text(0, d.ed.buf.size());
    w->path = full_path(d.ed.path), w->folder = parent_of(w->path);
    w->to = beside(w->path, ".pdf");
    w->cites = cites_.ask_of(d, &w->style);
    w->font = cfg.markdown_pdf_font, w->paper = cfg.markdown_paper;
    w->code_font = frame_.font().path(), w->code_index = frame_.font().index();
    w->web = cfg.markdown_web_pictures, w->colour = cfg.syntax;
    w->syntax = syntax_options(cfg);
    w->grammars = cfg.grammars;
    return w;
}

std::shared_ptr<ExportFeature::Work> ExportFeature::work_of(const Doc& d, const ExportProfile& p) {
    std::shared_ptr<Work> w = work_of(d);
    w->profile = p, w->to = export_file(w->path, p), w->templates = template_folders(w->path);
    return w;
}

void ExportFeature::to_pdf() {
    const Doc* const d = front();
    if (!d) return;
    std::vector<ExportProfile> all;
    if (!profiles_of(*d, &all) && all.empty()) return go({work_of(*d)});
    std::vector<std::string> rows, notes;
    for (ExportProfile& p : all) {
        p = profile_as_pdf(std::move(p));
        rows.push_back(profile_said(p));
        notes.emplace_back(path_base(export_file(d->ed.path, p)));
    }
    rows.emplace_back("Plain PDF: all of it"), notes.emplace_back(path_base(beside(d->ed.path, ".pdf")));
    status_.choose("Export " + std::string(path_base(d->ed.path)) + " to PDF", std::move(rows), [this, all, id = d->id](int i) {
        const Doc* const doc = docs_.find_doc(id);
        if (i < 0 || !doc) return;
        const size_t at = static_cast<size_t>(i);
        go({at < all.size() ? work_of(*doc, all[at]) : work_of(*doc)});
    });
    status_.find_notes(std::move(notes));
}

// All of it, as a page beside it: in one step, whatever profiles it has.
void ExportFeature::to_html() {
    const Doc* const d = front();
    if (!d) return;
    const std::shared_ptr<Work> w = work_of(*d);
    w->profile.format = "html", w->to = beside(w->path, ".html");
    go({w});
}

// The notebook in front (or whose view is), or a script's "# %%" cells: all
// of them, with what they gave.
void ExportFeature::notebook() {
    Doc* d = docs_.front_doc();
    if (d)
        if (Doc* const nb = views_.nb_of(*d)) d = nb;
    if (d && d->loading) return status_.notify("The file is still being read", 1);
    auto page = std::make_shared<NotebookPage>();
    if (!d || !notebooks_.page_of(*d, page.get())) return status_.notify("Not a notebook, nor a script with # %% cells", 1);
    if (d->ed.path.empty()) return status_.notify("Save the notebook first: its page goes beside it", 1);
    if (under_way_) return status_.notify("A document is still being exported", 1);
    const std::shared_ptr<Work> w = work_of(*d);
    w->text.clear();
    w->to = beside(w->path, ".html");
    w->profile.format = "html";
    w->cells = std::move(page);
    if (std::ranges::none_of(w->cells->cells, [](const NotebookCell& c) { return c.outputs && web_plots_in(*c.outputs); })) return go({w});
    notebooks_.with_python(*d, [this, w](const std::string& folder, const std::string& python) {
        w->python_in = folder, w->python = python;
        if (under_way_) return status_.notify("A document is still being exported", 1);
        go({w});
    });
}

void ExportFeature::go(std::vector<std::shared_ptr<Work>> all) {
    if (all.empty() || under_way_) return;
    under_way_ = true;
    queue_ = std::move(all);
    // (A note's: once the notes it may embed have been read.)
    const std::string path = queue_[0]->path;
    if (notes_.inside(path).empty()) return next();
    links_.with_names([this, path] {
        for (const std::shared_ptr<Work>& w : queue_)
            if (!links_.showing(path, nullptr, false, &w->notes, &w->note)) w->note.clear();
        next();
    });
}

void ExportFeature::next() {
    under_way_ = !queue_.empty();
    if (!under_way_) return;
    const std::shared_ptr<Work> w = queue_.front();
    queue_.erase(queue_.begin());
    ask(w);
}

// A file there that is not as blit wrote it is asked about first.
void ExportFeature::ask(const std::shared_ptr<Work>& w) {
    const bool pdf = w->profile.format == "pdf";
    w->out = FileWrite(w->to, pdf ? "the PDF exported" : "the page exported", FileWrite::kChanged);
    w->out.marked = [pdf](std::string_view text) { return text.contains(pdf ? std::string_view("/Producer (blit)") : kDocHtmlMark); };
    std::string why;
    if (writes_.write_ask(w->out, &why)) return write(w);
    if (!why.empty()) status_.notify("Not exported: " + why, 2);
    next();
}

void ExportFeature::write(const std::shared_ptr<Work>& w) {
    on_worker(w->path, [this, w](std::stop_token stop) -> std::function<void()> {
        Made made;
        make(*w, &made, stop);
        return [this, w, made = std::move(made)] {
            if (made.failed.empty()) writes_.write_kept(std::move(w->out));
            done(*w, made);
        };
    });
}

// The document made what its profile says, and written (on a worker).
void ExportFeature::make(Work& w, Made* made, std::stop_token stop) {
    const ExportProfile& p = w.profile;
    const bool pdf = p.format == "pdf";
    // Its template, and what that says of the page.
    std::string from, from_folder, why;
    if (!p.from.empty()) {
        std::string file = p.from[0] == '/' ? p.from : std::string();
        for (const std::string& f : w.templates)
            if (file.empty() && fs_kind(f + "/" + p.from) == 1) file = f + "/" + p.from;
        if (file.empty()) return void(made->failed = "its template " + p.from + " is not beside the document, nor in a folder templates there" + (w.templates.size() > 2 ? " or in the notes' folder" : ""));
        if (!fs_read_whole(file, &from, &why, kMostTemplate, stop)) return void(made->failed = "its template " + p.from + " cannot be read: " + why);
        from_folder = parent_of(file);
    }
    const bool web_page = web_template(p.from);
    if (web_page && pdf) return void(made->failed = "its template " + p.from + " is a web page, which a PDF is not made from: one in Markdown is");
    const FrontMatter set = web_page ? FrontMatter() : front_matter(from);
    const auto setting = [&](std::string_view key) {
        const auto it = set.find(key);
        return it == set.end() || it->second.empty() ? std::string() : it->second[0];
    };

    // The text: without what is left out, its embeds and citations written out, in its template.
    std::string text = export_leave_out(w.text, p.leave_out, &made->wrong);
    if (!w.note.empty()) {
        NoteLookup at = note_lookup(w.notes);
        at.links = false;  // (nothing on a page opens a note)
        at.result = [&](const std::string& block, i64) {
            if (block.starts_with(kNoteQueryFence))
                return note_query_page({block.substr(std::string_view(kNoteQueryFence).size()), w.note, std::make_shared<const std::map<std::string, std::string>>(w.notes.open), note_today()}, w.notes.folders, cache_dir(), false);
            return note_result_markdown(note_result_get(block, note_result_home_of(w.notes.folders, w.note), true, stop), -1);
        };
        NoteShown shown = note_shown(text, w.note, at);
        made->wrong.insert(made->wrong.end(), shown.wrong.begin(), shown.wrong.end());
        text = export_leave_out(shown.text, p.leave_out);  // (and what the notes in it brought)
    } else {
        text = note_outputs_marked(text);
    }
    std::string stamp;
    if (text.contains('@'))
        if (const std::shared_ptr<const CiteBook> book = cite_load(w.cites, &stamp, stop)) {
            CitedText cited;
            if (citations_write(text, *book, w.style, &cited)) text = std::move(cited.text);
            for (const std::string& k : cited.unknown) made->wrong.push_back("[@" + k + "] is in none of its .bib files");
            for (const std::string& k : book->wrong) made->wrong.push_back(k);
        }
    std::map<std::string, std::string, std::less<>> values = {{"author", ""}, {"date", note_today()}};
    for (const auto& [key, all] : front_matter(text)) {
        if (key == "export") continue;
        std::string& v = values[key];
        v.clear();
        for (const std::string& one : all) v += (v.empty() ? "" : ", ") + one;
    }
    std::string& title = values["title"];
    if (title.empty()) title = export_first_heading(text);
    if (title.empty()) title = note_title(path_base(w.path));
    values["file"] = path_base(w.path);
    std::vector<std::string> asked, unknown;
    export_fill(from, {}, &asked);
    const bool titled = std::ranges::find(asked, std::string("title")) != asked.end() || std::ranges::any_of(p.leave_out, [](const std::string& l) { return str_lower(str_trim(l)) == "title"; });
    if (!from.empty() && !web_page) text = export_in_template(text, from, values, &unknown);
    for (const std::string& u : unknown) made->wrong.push_back("the template asks for {{" + u + "}}, which the document does not say");
    const std::string header = export_fill(setting("header"), values), footer = export_fill(setting("footer"), values);

    // What it is set in, and its pictures: from its own folder, or the template's.
    const std::string font = setting("font").empty() ? w.font : setting("font");
    PrintFaces faces = print_faces(font);
    if (faces.regular.path.empty() && !font.empty()) {
        made->wrong.push_back("there is no font \"" + font + "\" (" + (setting("font").empty() ? "markdown.pdf_font" : "the template's") + "): the system's is used");
        faces = print_faces("");
    }
    MdCodeFn colour;
    if (w.colour) colour = [&](std::string_view word, std::string_view code, std::vector<u8>* inks) { return markdown_code_colours(word, code, w.grammars, w.syntax, inks); };
    const auto picture_bytes = [&](const std::string& src, std::string* bytes) {
        for (const std::string& folder : {w.folder, from_folder}) {
            const std::string path = folder.empty() ? std::string() : picture_source(folder, src, w.web);
            if (path.empty()) continue;
            std::string said;
            if (path.starts_with("http://") || path.starts_with("https://")) return picture_web_read(path, bytes, &said, stop);
            if (fs_read_whole(path, bytes, &said, kMostPicture, stop)) return true;
        }
        return false;
    };
    const auto output = [&](const std::string& bytes, std::vector<std::string>& wrong) {
        made->wrong.insert(made->wrong.end(), wrong.begin(), wrong.end());
        if (!w.out.put(bytes, &why)) made->failed = why;
    };
    if (!pdf) {
        DiagramFont shapes;
        DocHtmlLook look;
        look.font = !faces.regular.path.empty() && shapes.open(faces.regular.path, faces.regular.index, font_fallbacks()) ? &shapes : nullptr;
        look.colour = colour, look.today = diagram_today(), look.stop = stop;
        look.title = !titled, look.name = title, look.family = font;
        look.header = header, look.footer = footer, look.values = values;
        if (web_page) look.page = from;
        if (const std::string css = setting("css"); !css.empty() && !fs_read_whole(from_folder + "/" + css, &look.css, &why, kMostTemplate, stop)) made->wrong.push_back("the template's style " + css + " cannot be read: " + why);
        look.picture = [&](const std::string& src, std::string* out, std::string* mime) {
            std::string bytes;
            return picture_bytes(src, &bytes) && picture_for_web(std::move(bytes), out, mime);
        };
        DocHtmlMade page;
        if (w.cells && !w.python.empty()) {
            const std::string live = NotebookFeature::live_outputs(w.python_in, w.python, notebook_outputs_joined(w.cells->cells), stop, &made->wrong, &why);
            if (!live.empty()) (void)notebook_outputs_parted(live, &w.cells->cells);
            else if (!why.empty()) made->wrong.push_back("the plots are pictures: " + why);
            why.clear();
        }
        if (!(w.cells ? notebook_html(*w.cells, look, &page) : doc_html(text, look, &page))) made->failed = "stopped";
        else output(page.bytes, page.wrong);
        return;
    }
    DocPdfLook look;
    const std::string paper = !p.paper.empty() ? p.paper : !setting("paper").empty() ? str_lower(setting("paper")) : w.paper;
    if (!paper_size(paper, &look.page_w, &look.page_h)) {
        if (!paper_size(w.paper, &look.page_w, &look.page_h)) paper_size("letter", &look.page_w, &look.page_h);
        if (paper != w.paper) made->wrong.push_back("the paper \"" + paper + "\" is not letter or a4");
    }
    if (const std::string m = setting("margin"); !m.empty() && !export_length(m, &look.margin)) made->wrong.push_back("the template's margin \"" + m + "\" is not a length (2cm, 1in, 72pt)");
    if (set.contains("header")) look.header = header;
    if (set.contains("footer")) look.footer = footer;
    look.title = !titled;
    look.faces = faces;
    look.code = {w.code_font, w.code_index};
    look.fallbacks = font_fallbacks();
    look.made = made_now();
    look.today = diagram_today();
    look.stop = stop;
    look.colour = colour;
    look.picture = [&](const std::string& src, DocPicture* out) {
        std::string bytes;
        return picture_bytes(src, &bytes) && picture_of(bytes, out);
    };
    DocPdfMade pages;
    if (!doc_pdf(text, look, &pages)) made->failed = stop.stop_requested() ? "stopped" : "no font to set its text in was found (markdown.pdf_font names one)";
    else output(pages.bytes, pages.wrong);
    made->pages = pages.pages;
}

void ExportFeature::done(const Work& w, const Made& made) {
    const std::string name(path_base(w.to));
    const bool pdf = w.profile.format == "pdf";
    if (!made.failed.empty()) {
        status_.notify((w.profile.name.empty() ? "Not exported: " : "\"" + w.profile.name + "\" is not exported: ") + made.failed, 2);
        return next();
    }
    std::string said = "Exported " + name + (pdf ? ", " + std::to_string(made.pages) + (made.pages == 1 ? " page" : " pages") : std::string());
    std::string all = said;
    for (const std::string& l : made.wrong) all += "\n" + l;
    if (!made.wrong.empty()) said += ": " + made.wrong[0] + (made.wrong.size() > 1 ? " (and " + std::to_string(made.wrong.size() - 1) + " more: see the messages)" : "");
    if (pdf) pdfs_.show_beside(w.to);
    if (pdf || is_remote(w.to) || !made.wrong.empty()) status_.notify(said, made.wrong.empty() ? 0 : 1, all);
    if (!pdf && !is_remote(w.to)) status_.notify_act(made.wrong.empty() ? said : name + " is written", 0, "Open in the browser", [this, to = w.to] { panels_.open_url(file_uri(to)); });
    status_.redraw();
    next();
}

// ---------------------------------------------------------------- the document's profiles

// Those it has. True: some of what it says of them is wrong, which is said.
bool ExportFeature::profiles_of(const Doc& d, std::vector<ExportProfile>* all) {
    std::vector<std::string> wrong;
    *all = export_profiles(d.ed.buf.text(0, d.ed.buf.size()), &wrong);
    if (wrong.empty()) return false;
    std::string lines = wrong[0];
    for (size_t k = 1; k < wrong.size(); ++k) lines += "\n" + wrong[k];
    status_.notify(wrong[0] + (wrong.size() > 1 ? " (and " + std::to_string(wrong.size() - 1) + " more: see the messages)" : ""), 1, lines);
    return true;
}

void ExportFeature::with_profile() {
    const Doc* const d = front();
    if (!d) return;
    const std::string path = full_path(d->ed.path);
    std::vector<ExportProfile> all;
    if (!profiles_of(*d, &all) && all.empty()) return profile_new(d->id);
    std::vector<std::string> rows, notes;
    for (const ExportProfile& p : all) {
        rows.push_back(profile_said(p));
        notes.emplace_back(path_base(export_file(path, p)));
    }
    if (all.size() > 1) rows.push_back("Every profile, " + std::to_string(all.size()) + " files"), notes.emplace_back();
    rows.emplace_back("New profile\xE2\x80\xA6"), notes.emplace_back();
    status_.choose("Export " + std::string(path_base(path)) + " with a profile", std::move(rows), [this, all, id = d->id](int i) {
        const Doc* const doc = docs_.find_doc(id);
        if (i < 0 || !doc) return;
        const size_t at = static_cast<size_t>(i), every = all.size() > 1 ? all.size() : ~size_t{0};
        if (at >= all.size() && at != every) return profile_new(id);
        std::vector<std::shared_ptr<Work>> work;
        for (size_t k = 0; k < all.size(); ++k)
            if (k == at || at == every) work.push_back(work_of(*doc, all[k]));
        go(std::move(work));
    });
    status_.find_notes(std::move(notes));
}

// A new one: its name, format, what it leaves out and its template asked in
// turn, then written into the document, saved and exported.
void ExportFeature::profile_new(u64 doc) {
    const Doc* const d = docs_.find_doc(doc);
    if (!d) return;
    if (d->read_only) return status_.notify("A profile is kept in the document, which cannot be changed here", 1);
    status_.ask("New export profile: its name (handout, web)", {}, [this, doc](const std::string& typed) -> std::string {
        const Doc* const there = docs_.find_doc(doc);
        ExportProfile p;
        p.name = str_trim(typed);
        if (!there || p.name.empty()) return {};
        if (const std::string why = export_name_wrong(p.name); !why.empty()) return "Not a name for a profile: " + why;
        std::vector<std::string> wrong;
        for (const ExportProfile& o : export_profiles(there->ed.buf.text(0, there->ed.buf.size()), &wrong))
            if (str_lower(o.name) == str_lower(p.name)) return "The document has a profile \"" + o.name + "\" already: it is in its front matter";
        profile_format(doc, p);
        return {};
    });
}

void ExportFeature::profile_format(u64 doc, ExportProfile p) {
    status_.choose("Export \"" + p.name + "\" as", {"PDF, set on pages", "HTML, one file with everything in it"}, [this, doc, p](int i) mutable {
        if (i < 0) return;
        p.format = i == 0 ? "pdf" : "html";
        profile_parts(doc, p);
    });
}

void ExportFeature::profile_parts(u64 doc, ExportProfile p) {
    const Doc* const d = docs_.find_doc(doc);
    if (!d) return;
    std::vector<std::string> rows = {"Nothing: all of it is exported"}, parts = {""};
    for (const ExportPart& part : export_parts()) rows.push_back(std::string(part.name) + ": " + part.what), parts.emplace_back(part.name);
    for (const std::string& h : export_headings(d->ed.buf.text(0, d->ed.buf.size()))) rows.push_back(h), parts.push_back(h);
    status_.choose_some("Leave out what? (Tab marks several)", std::move(rows), [this, doc, p, parts](const std::vector<int>& some) mutable {
        for (const int i : some)
            if (i > 0 && static_cast<size_t>(i) < parts.size()) p.leave_out.push_back(parts[static_cast<size_t>(i)]);
        profile_template(doc, p);
    });
}

void ExportFeature::profile_template(u64 doc, ExportProfile p) {
    const Doc* const d = docs_.find_doc(doc);
    if (!d) return;
    const std::string path = full_path(d->ed.path);
    on_worker(path, [this, doc, p, folders = template_folders(path)](std::stop_token) -> std::function<void()> {
        std::vector<std::string> names;
        for (size_t k = 1; k < folders.size(); ++k)  // (those beside the document are any files: only a folder templates is listed)
            for (const FsEntry& e : fs_list(folders[k])) {
                const std::string name = str_lower(e.name);
                if (!e.dir && !name.starts_with('.') && (name.ends_with(".md") || (p.format == "html" && name.ends_with(".html"))) && std::ranges::find(names, e.name) == names.end()) names.push_back(e.name);
            }
        std::ranges::sort(names);
        return [this, doc, p, names]() mutable {
            if (names.empty()) return profile_put(doc, p);
            std::vector<std::string> rows = {"No template"};
            rows.insert(rows.end(), names.begin(), names.end());
            status_.choose("Put \"" + p.name + "\" into a template?", std::move(rows), [this, doc, p, names](int i) mutable {
                if (i < 0) return;
                if (i > 0) p.from = names[static_cast<size_t>(i) - 1];
                profile_put(doc, p);
            });
        };
    });
}

void ExportFeature::profile_put(u64 doc, const ExportProfile& p) {
    Doc* const d = docs_.find_doc(doc);
    if (!d) return;
    if (!d->ed.become(export_profile_put(d->ed.buf.text(0, d->ed.buf.size()), p))) return status_.notify("The profile could not be written into the document", 2);
    session_.save_docs({doc});
    if (under_way_) return status_.notify("The profile \"" + p.name + "\" is kept; another document is still being exported", 1);
    go({work_of(*d, p)});
}

}  // namespace blit
