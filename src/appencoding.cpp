// A file's encoding (encoding.hpp). A file whose bytes are not UTF-8 is
// read as what they look like (a BOM's say; UTF-16 without one; else
// Latin-1), shown as UTF-8 in the editor, and written back in that same
// encoding: the status bar says which, beside the line endings, and is
// never changed without being asked. A click there (or "Change the file's
// encoding…") lists the encodings: "Save as" one writes the text in it at
// the next save; "Reopen as" one reads the file's bytes again as that.
// Latin-1 cannot hold every character: a save that would lose one is
// refused, and says so.
#include "app.hpp"
#include "applua.hpp"
#include "encoding.hpp"
#include "fsio.hpp"

namespace blit {

namespace {

constexpr u64 kDecodeMost = 512u << 20;  // (a file larger than this stays as its bytes are)

}  // namespace

void App::encoding_detect(Doc& d) {
    Editor& ed = d.ed;
    const u64 size = ed.buf.size();
    if (size == 0 || size > kDecodeMost) return;
    std::string head(static_cast<size_t>(std::min<u64>(size, 64u << 10)), '\0');
    ed.buf.read(0, head.data(), head.size());
    const Encoding e = encoding_guess(head, head.size() == size);
    if (e == Encoding::kUtf8) return;
    std::string text;
    if (!encoding_decode(ed.buf.text(0, size), e, &text)) return;  // (not that after all: as its bytes are)
    if (e == Encoding::kLatin1) {
        // (The whole file, if its start was UTF-8 enough: Latin-1 only where it is not.)
        notify(std::string(base_name(ed.path)) + " is not UTF-8: read as Latin-1, and saved so (the status bar changes it)");
    }
    const std::string path = ed.path;
    ed.open_bytes(path, text);
    d.encoding = static_cast<u8>(e);
}

bool App::encoding_write(Doc& d, std::string* err) {
    const Encoding e = static_cast<Encoding>(d.encoding);
    size_t lost = 0;
    const std::string bytes = encoding_encode(d.ed.buf.text(0, d.ed.buf.size()), e, &lost);
    if (lost) {
        *err = std::to_string(lost) + (lost == 1 ? " character" : " characters") + " in " + std::string(base_name(d.ed.path)) + " cannot be written in " + encoding_name(e) +
               ": not saved. Change its encoding (in the status bar) to UTF-8, or take them out.";
        return false;
    }
    if (!fs_write(d.ed.path, bytes, err)) return false;
    d.ed.mark_saved();
    return true;
}

void App::encoding_pick() {
    Doc& d = *pane_->doc;
    if (d.ed.path.empty() && d.ed.buf.size() == 0) return notify("The tab in front has no file");
    if (d.read_only || d.term || d.image || d.pdf || d.table || d.hex) return notify("The tab in front is not a text file");
    std::vector<std::string> rows;
    for (const Encoding e : kEncodings) rows.push_back(std::string("Save as ") + encoding_name(e) + (static_cast<u8>(e) == d.encoding ? "  (now)" : ""));
    const bool on_disk = !d.ed.path.empty() && !is_remote(d.ed.path) && fs_kind(d.ed.path) == 1;
    if (on_disk)
        for (const Encoding e : kEncodings) rows.push_back(std::string("Reopen as ") + encoding_name(e));
    const u64 id = d.id;
    find_preview_item("Encoding", std::move(rows), d.encoding, nullptr, [this, id](int i) {
        Doc* doc = find_doc(id);
        if (!doc || i < 0) return;
        const size_t n = std::size(kEncodings);
        const Encoding e = kEncodings[static_cast<size_t>(i) % n];
        if (static_cast<size_t>(i) < n) {
            if (static_cast<u8>(e) == doc->encoding) return;
            doc->encoding = static_cast<u8>(e);
            doc->ed.mark_saved_at(~0ull);  // (changed: the next save writes it so)
            notify(std::string(base_name(doc->ed.path.empty() ? std::string("untitled") : doc->ed.path)) + " will be saved as " + encoding_name(e));
        } else {
            if (doc->ed.modified()) return notify("Save it, or undo the changes, before reading it again as another encoding", 1);
            std::string bytes, why;
            if (!fs_read_whole(doc->ed.path, &bytes, &why, kDecodeMost, {})) return notify("Cannot read " + doc->ed.path + (why.empty() ? "" : ": " + why), 1);
            std::string text;
            if (!encoding_decode(bytes, e, &text)) return notify(std::string("Its bytes are not ") + encoding_name(e), 1);
            Pane* where = nullptr;
            if (!find_doc(id, &where) || !where) return;
            reread(*where, *doc, &text);
            doc->encoding = static_cast<u8>(e);
            if (cfg_.modal && pane_->doc == doc) vim_attach();
        }
        dirty_ = true;
    }, nullptr);
}

}  // namespace blit
