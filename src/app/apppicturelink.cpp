// Pictures pasted and dropped into Markdown (apppicturelink.hpp).
#include "apppicturelink.hpp"

#include <algorithm>
#include <functional>
#include <utility>

#include <SDL3/SDL.h>

#include "../gpu/picture.h"
#include "appnotes.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "notelinks.hpp"
#include "picturelink.hpp"
#include "pngwrite.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostPicture = 256u << 20;

bool picture_file(std::string_view path) { return ImageTabs::is_picture_path(path) || ImageTabs::is_svg_path(path); }

// A BMP as a PNG (SDL reads them on every system).
bool bmp_as_png(std::string* bytes) {
    SDL_Surface* const read = SDL_LoadBMP_IO(SDL_IOFromConstMem(bytes->data(), bytes->size()), true);
    SDL_Surface* const s = read ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : nullptr;
    std::string png;
    if (s && SDL_PremultiplySurfaceAlpha(s, false)) {  // (as png_write has them)
        const size_t row = static_cast<size_t>(s->w) * 4;
        std::string px;
        for (int y = 0; y < s->h; ++y) px.append(static_cast<const char*>(s->pixels) + static_cast<size_t>(y) * static_cast<size_t>(s->pitch), row);
        png = png_write(reinterpret_cast<const u8*>(px.data()), s->w, s->h);
    }
    SDL_DestroySurface(s);
    SDL_DestroySurface(read);
    if (png.empty()) return false;
    *bytes = std::move(png);
    return true;
}

// The bytes as the file they are to be: a TIFF (a Mac's screenshots and
// copied pictures) or a BMP as a PNG, which every Markdown reader shows; a
// TIFF where the system reads none (Linux) as it is.
bool as_file(std::string* bytes, std::string* ending, std::string* why) {
    *ending = picture_kind(*bytes);
    if (*ending == "bmp") return bmp_as_png(bytes) ? (*ending = "png", true) : (*why = "it cannot be read", false);
    if (*ending != "tiff") return !ending->empty() || (*why = "it is no kind of picture blit knows", false);
    BlitPicture p{};
    if (!blit_picture_read(bytes->data(), bytes->size(), 1 << 15, &p, nullptr, 0)) return true;
    *bytes = png_write(p.rgba, p.w, p.h);
    blit_picture_free(&p);
    *ending = "png";
    return true;
}

}  // namespace

bool PictureLinkFeature::markdown(const Doc& d) const { return !d.drawn_over() && !d.loading && docs_.doc_language(d) == "markdown"; }

std::string PictureLinkFeature::note_of(const Doc& d) const {
    const std::string path = d.ed.path.empty() ? std::string() : full_path(d.ed.path);
    return note_file(path) ? notes_.inside(path) : std::string();
}

bool PictureLinkFeature::takes(const Doc& d, const std::string& file) const {
    return markdown(d) && !d.read_only && !is_remote(file) && (picture_file(file) || (!note_of(d).empty() && fs_kind(file) == 1));
}

bool PictureLinkFeature::paste() {
    const Doc* const d = docs_.front_doc();
    if (!d || !markdown(*d) || d->read_only) return false;
    const u64 from = d->ed.has_selection() ? d->ed.sel_min() : d->ed.cursor(), to = d->ed.has_selection() ? d->ed.sel_max() : from;
    // (A file copied in a file manager has its path as text too: the picture is what was meant.)
    if (const std::string file = input_.clip_file(); !file.empty() && takes(*d, file)) {
        put({}, file, from, to);
        return true;
    }
    if (!input_.clip_get().empty()) return false;
    std::string bytes = input_.clip_picture();
    if (bytes.empty()) return false;
    put(std::move(bytes), {}, from, to);
    return true;
}

void PictureLinkFeature::paste_here() {
    const Doc* const d = docs_.front_doc();
    if (!d || !markdown(*d)) return status_.notify("Pictures are pasted into Markdown and notes", 1);
    if (d->read_only) return status_.notify("The file in front is read-only", 1);
    if (!paste()) status_.notify("There is no picture on the clipboard", 1);
}

void PictureLinkFeature::drop(const std::string& file, u64 at) { put({}, file, at, at); }

void PictureLinkFeature::put(std::string bytes, const std::string& file, u64 at, u64 to) {
    const Doc& d = *docs_.front_doc();
    if (d.ed.path.empty()) return status_.notify("Save the document first: a picture goes in a file beside it", 1);
    if (const std::string note = note_of(d); !note.empty()) return put_in_note(std::move(bytes), file, note, at, to);
    const std::string path = full_path(d.ed.path), folder = parent_of(path);
    ++under_way_;
    auto work = [this, bytes = std::move(bytes), file, at, to, path, folder, doc = d.id, rev = d.ed.revision()](std::stop_token stop) mutable -> std::function<void()> {
        std::string name, why, ending;
        const auto taken = [&](const std::string& n) { return fs_kind(folder + "/" + n) != 0; };
        if (!file.empty()) {
            name = path_under(file, folder);  // (in the document's folder already: linked where it is)
            if (name.empty()) {
                name = picture_copy_name(file, taken);
                if (!fs_copy(file, folder + "/" + name, &why, stop)) name.clear();
            }
        } else if (bytes.size() > kMostPicture) {
            why = "it is too large";
        } else if (as_file(&bytes, &ending, &why)) {
            name = picture_new_name(path, ending, taken);
            if (!fs_write(folder + "/" + name, bytes, &why)) name.clear();
        }
        return [this, doc, rev, at, to, name, why] { link(doc, rev, at, to, name, picture_link(name), why); };
    };
    if (!is_remote(path)) return tasks_.job(std::move(work));
    if (!tasks_.remote_errand(std::move(work))) --under_way_;
}

// In a note: a picture into the folder's attachments (one in the notes
// already stays where it is), embedded by its name; any other file linked
// where it is. (The folder the note is in: a picture of another folder of
// notes is copied too, and a file of one is linked to only if it may be.)
void PictureLinkFeature::put_in_note(std::string bytes, const std::string& file, const std::string& note, u64 at, u64 to) {
    const Doc& d = *docs_.front_doc();
    const NoteFolders folders = notes_.folders();
    const size_t own = folders.of(note);
    const bool picture = file.empty() || picture_file(file);
    std::string inside = file.empty() ? std::string() : notes_.inside(file);
    if (const size_t of = folders.of(inside); !inside.empty() && of != own) {
        if (picture) inside.clear();
        else if (!folders.sees(own, of)) return status_.notify(folders.all()[own].name + " may not link to " + folders.all()[of].name + " (Notes folders\xE2\x80\xA6 lets it)", 1);
    }
    ++under_way_;
    tasks_.job([this, bytes = std::move(bytes), file, note, inside, folders, own, picture, at, to, doc = d.id, rev = d.ed.revision()](std::stop_token stop) mutable -> std::function<void()> {
        const auto there = [&](const std::string& p) { return fs_kind(folders.whole(p)) != 0; };
        // (A name no other file has where a link's name is looked for.)
        const auto taken = [&](const std::string& n) {
            NoteLink l;
            l.wiki = true, l.target = n;
            return std::ranges::any_of(note_file_places(l, note, folders), there);
        };
        const std::string into = folders.all()[own].path + "/" + kNoteAttachments;
        std::string name = inside, why, ending;
        if (name.empty() && !picture) {
            name = file;
        } else if (name.empty()) {
            if (!file.empty()) name = picture_copy_name(file, taken);
            else if (bytes.size() > kMostPicture) why = "it is too large";
            else if (as_file(&bytes, &ending, &why)) name = picture_new_name(std::string(folders.inner(note)), ending, taken);
            if (!name.empty() && (!fs_mkdirs(into, &why) || !(file.empty() ? fs_write(into + "/" + name, bytes, &why) : fs_copy(file, into + "/" + name, &why, stop)))) name.clear();
            if (!name.empty()) name = folders.key(own) + kNoteAttachments + "/" + name;
        }
        const std::string said = name.empty() ? std::string() : note_file_link(name, note, picture, folders, there);
        return [this, doc, rev, at, to, name = std::string(path_base(name)), said, why] { link(doc, rev, at, to, name, said, why); };
    });
}

// The picture's file is there: its link put in the text (where it was asked
// for, or, with the text changed meanwhile, where the cursor is).
void PictureLinkFeature::link(u64 doc, u64 rev, u64 at, u64 to, const std::string& name, const std::string& said, const std::string& why) {
    --under_way_;
    if (name.empty()) return status_.notify("The picture was not saved: " + why, 2);
    const Doc* const d = docs_.find_doc(doc);
    if (!d) return status_.notify("Saved the picture as " + name + "; the document it was for is closed", 1);
    docs_.show_doc(doc);
    if (d->ed.revision() != rev) at = to = d->ed.cursor();
    if (!docs_.front_changes({{at, to, said}}, {at + said.size()})) return;
    docs_.cursor_shown();
    status_.notify("Linked " + name);
    status_.redraw();
}

}  // namespace blit
