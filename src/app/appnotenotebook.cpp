// Jupyter notebooks taken in as notes, and notes given out as notebooks (appnotenotebook.hpp).
#include "appnotenotebook.hpp"

#include <cstdlib>
#include <utility>

#include "appnotes.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "notebook.hpp"
#include "notebooknote.hpp"
#include "picturelink.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMost = 512u << 20;  // (a notebook's pictures are in it)

NoteLinkFn links(bool wiki) {
    return [wiki](const std::string& name, u32 width) { return wiki ? "![[" + name + (width ? "|" + std::to_string(width) : "") + "]]" : picture_link(name); };
}

std::string counted(size_t n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

// A file's path as it is typed: from the home folder, or from `folder`.
std::string typed_file(const std::string& typed, const std::string& folder) {
    const char* const home = std::getenv("HOME");
    if (typed.starts_with("~/") && home) return home + typed.substr(1);
    return typed.starts_with('/') || is_remote(typed) ? typed : folder + "/" + typed;
}

}  // namespace

// A note on its way out.
struct NoteNotebookFeature::Work {
    std::string text, path;            // the note's
    std::string kept, pictures;        // the notebook it was made of, and the folder that and its pictures are in
    bool wiki = false;
    std::string to, made;              // the notebook's file, and what is to be in it
    std::vector<std::string> lost;     // the pictures that are not there
    size_t cells = 0;
};

void NoteNotebookFeature::on_worker(bool far, std::function<std::function<void()>(std::stop_token)> work) {
    under_way_ = true;
    if (!far) tasks_.job(std::move(work));
    else if (!tasks_.remote_errand(std::move(work))) under_way_ = false;
}

void NoteNotebookFeature::take_in() {
    if (under_way_) return status_.notify("A notebook is still being written", 1);
    const Doc* const d = docs_.front_doc();
    if (d && d->nb && is_notebook_path(d->ed.path)) {
        if (d->ed.modified()) return status_.notify("Save the notebook first: what is in its file is imported", 1);
        return take_in(full_path(d->ed.path));
    }
    const std::string start = d && !d->ed.path.empty() ? parent_of(full_path(d->ed.path)) : workspace_.build_root();
    status_.ask_file("Jupyter notebook to import (.ipynb)", start + "/", [this, start](const std::string& typed) {
        if (!typed.empty()) take_in(typed_file(typed, start));
    });
}

void NoteNotebookFeature::take_in(const std::string& path) {
    std::string why, name(path_base(path));
    if (name.ends_with(".ipynb")) name.resize(name.size() - 6);
    // (With no notes folder, beside the notebook.)
    const std::string notes = notes_.folder().empty() ? parent_of(path) : notes_.made_folder(&why);
    if (notes.empty()) return status_.notify(why, 1);
    bool wiki = false;
    const std::string pictures = notes_.pictures_folder(notes + "/" + name + ".md", &wiki);
    on_worker(is_remote(path) || is_remote(notes), [this, path, name, notes, pictures, wiki](std::stop_token stop) -> std::function<void()> {
        const auto failed = [this](std::string said) {
            return [this, said = std::move(said)] {
                under_way_ = false;
                status_.notify(said, 2);
            };
        };
        std::string text, err;
        if (!fs_read_whole(path, &text, &err, kMost, stop)) return failed("Not imported: " + err);
        // Its copy: by its own name, unless another notebook has that there.
        std::string kept = name + ".ipynb", same;
        const bool beside = pictures + "/" + kept == path;
        for (int n = 2; !beside && fs_kind(pictures + "/" + kept) != 0; ++n) {
            if (fs_read_whole(pictures + "/" + kept, &same, &err, kMost, stop) && same == text) break;
            kept = name + " " + std::to_string(n) + ".ipynb";
        }
        NotebookNote note;
        if (!note_of_notebook(text, kept, links(wiki), &note)) return failed("Not imported: " + std::string(path_base(path)) + " is not a Jupyter notebook");
        std::string file = notes + "/" + name + ".md";
        for (int n = 2; fs_kind(file) != 0; ++n) file = notes + "/" + name + " " + std::to_string(n) + ".md";
        if (!fs_mkdirs(pictures, &err)) return failed("Not imported: " + err);
        if (!beside && !fs_write(pictures + "/" + kept, text, &err)) return failed("Not imported: " + err);
        for (const NotebookNote::Picture& p : note.pictures)
            if (!fs_write(pictures + "/" + p.name, p.bytes, &err)) return failed("Not imported: " + err);
        if (!fs_write(file, note.text, &err)) return failed("Not imported: " + err);
        return [this, file, cells = note.cells] {
            under_way_ = false;
            notes_.saved(file);
            if (docs_.open_file(file)) status_.notify("Imported " + counted(cells, "cell") + " into " + std::string(path_base(file)));
        };
    });
}

void NoteNotebookFeature::give_out() {
    if (under_way_) return status_.notify("A notebook is still being written", 1);
    const Doc* const d = docs_.front_doc();
    if (!d || d->nb || d->drawn_over() || docs_.doc_language(*d) != "markdown") return status_.notify("Notes and Markdown files are exported as notebooks: this is neither", 1);
    if (d->loading) return status_.notify("The file is still being read", 1);
    if (d->ed.path.empty()) return status_.notify("Save the note first: the notebook goes beside it", 1);
    auto w = std::make_shared<Work>();
    w->text = d->ed.buf.text(0, d->ed.buf.size());
    w->path = full_path(d->ed.path);
    w->pictures = notes_.pictures_folder(w->path, &w->wiki);
    w->kept = note_notebook(w->text);
    if (w->kept.find('/') != std::string::npos) w->kept.clear();
    status_.ask("Export as a Jupyter notebook (.ipynb)", w->path.substr(0, w->path.rfind('.')) + ".ipynb", [this, w](const std::string& typed) {
        if (typed.empty()) return;
        w->to = typed_file(typed, parent_of(w->path));
        if (!is_notebook_path(w->to)) w->to += ".ipynb";
        give_out(w);
    });
}

void NoteNotebookFeature::give_out(const std::shared_ptr<Work>& w) {
    on_worker(is_remote(w->path) || is_remote(w->to), [this, w](std::stop_token stop) -> std::function<void()> {
        std::string original, err;
        // (Gone, or not to be read: the note says enough by itself.)
        if (!w->kept.empty() && !fs_read_whole(w->pictures + "/" + w->kept, &original, &err, kMost, stop)) original.clear();
        const auto picture = [&](const std::string& name, std::string* bytes) {
            std::string why;
            for (const std::string& at : {w->pictures + "/" + std::string(path_base(name)), parent_of(w->path) + "/" + name, name})
                if (fs_kind(at) == 1 && fs_read_whole(at, bytes, &why, kMost, stop)) return true;
            return false;
        };
        w->made = notebook_of_note(w->text, original, w->kept, links(w->wiki), picture, &w->lost);
        std::vector<NotebookCell> cells;
        std::string script;
        if (notebook_read(w->made, &cells, &script)) w->cells = cells.size();
        return [this, w, kind = fs_kind(w->to)] {
            const std::string name(path_base(w->to));
            under_way_ = false;
            if (kind == 2) return status_.notify("Not exported: " + name + " is a folder", 2);
            if (kind == 1 && !status_.confirm(name + " is there already. Write over it?", "Write over it", "Cancel", false)) return;
            write(w);
        };
    });
}

void NoteNotebookFeature::write(const std::shared_ptr<Work>& w) {
    on_worker(is_remote(w->to), [this, w](std::stop_token) -> std::function<void()> {
        std::string err;
        const bool ok = fs_write(w->to, w->made, &err);
        return [this, w, ok, err] {
            under_way_ = false;
            if (!ok) return status_.notify("Not exported: " + err, 2);
            std::string said = "Exported " + counted(w->cells, "cell") + " to " + std::string(path_base(w->to));
            if (!w->lost.empty()) said += ", without " + w->lost[0] + (w->lost.size() > 1 ? " and " + counted(w->lost.size() - 1, "other picture") : "") + ", which is not there";
            status_.notify(said, w->lost.empty() ? 0 : 1);
        };
    });
}

}  // namespace blit
