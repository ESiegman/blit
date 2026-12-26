// A file's encoding (encoding.hpp). A file whose bytes are not UTF-8 is
// read as what they look like (a BOM's say; UTF-16 without one; else
// Latin-1, or Windows-1252 with its curly quotes), shown as UTF-8 in the editor, and written back in that same
// encoding: the status bar says which, beside the line endings, and is
// never changed without being asked. A click there (or "Change the file's
// encoding…") lists the encodings: "Save as" one writes the text in it at
// the next save; "Reopen as" one reads the file's bytes again as that.
// Latin-1 and Windows-1252 cannot hold every character, nor UTF-16 a byte that is no
// character: a save that would lose one is refused, and says so. UTF-16
// read without a BOM is written without one.
#include <algorithm>

#include "appencoding.hpp"
#include "doc.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "encoding.hpp"
#include "fsio.hpp"

namespace blit {

namespace {

constexpr u64 kDecodeMost = 512u << 20;  // (a file larger than this stays as its bytes are)

}  // namespace

void EncodingFeature::detect(Doc& d) {
    Editor& ed = d.ed;
    const u64 size = ed.buf.size();
    if (size == 0 || size > kDecodeMost) return;
    std::string head(static_cast<size_t>(std::min<u64>(size, 64u << 10)), '\0');
    ed.buf.read(0, head.data(), head.size());
    Encoding e = encoding_guess(head, head.size() == size);
    if (e == Encoding::kUtf8) {
        if (const size_t stray = utf8_stray_bytes(head, head.size() == size); stray && head.find('\0') == std::string::npos)
            status_.notify(std::string(base_name(ed.path)) + " is UTF-8 with " + std::to_string(stray) + (stray == 1 ? " byte that is not" : " bytes that are not") + ": read as UTF-8, and written back with them as they are");
        return;
    }
    const std::string bytes = ed.buf.text(0, size);
    if (encoding_one_byte(e)) e = encoding_of(bytes);  // (which of them: by all of it)
    std::string text;
    if (!encoding_decode(bytes, e, &text)) return;  // (not that after all: as its bytes are)
    if (encoding_one_byte(e)) {
        // (A file with UTF-8 past ASCII in it, and a stray byte or two, is
        // UTF-8 instead: encoding_guess.)
        status_.notify(std::string(base_name(ed.path)) + " is not UTF-8: read as " + encoding_name(e) + ", and saved so (the status bar changes it)");
    }
    const std::string path = ed.path;
    ed.open_bytes(path, text);
    d.encoding = static_cast<u8>(e);
}

bool EncodingFeature::bytes(const Doc& d, std::string* out, std::string* err) const {
    const Encoding e = static_cast<Encoding>(d.encoding);
    size_t lost = 0;
    *out = d.ed.buf.text(0, d.ed.buf.size());
    if (e == Encoding::kUtf8) return true;
    *out = encoding_encode(*out, e, &lost);
    if (lost) {
        *err = std::to_string(lost) + (lost == 1 ? " character" : " characters") + " in " + std::string(base_name(d.ed.path)) + " cannot be written in " + encoding_name(e) +
               ": not saved. Change its encoding (in the status bar) to UTF-8, or take them out.";
        return false;
    }
    return true;
}

bool EncodingFeature::write(Doc& d, std::string* err, unsigned flags) {
    std::string text;
    if (!bytes(d, &text, err)) return false;
    if (!fs_write(d.ed.path, text, err, flags)) {
        if (!is_remote(d.ed.path)) *err = "cannot save: " + d.ed.path + " (" + *err + ")";
        return false;
    }
    d.ed.mark_saved();
    return true;
}

void EncodingFeature::pick() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() && d.ed.buf.size() == 0) return status_.notify("The tab in front has no file");
    if (d.read_only || d.drawn_over() || d.hex) return status_.notify("The tab in front is not a text file");
    std::vector<std::string> rows;
    for (const Encoding e : kEncodings) rows.push_back(std::string("Save as ") + encoding_name(e) + (static_cast<u8>(e) == d.encoding ? "  (now)" : ""));
    const bool on_disk = !d.ed.path.empty() && (is_remote(d.ed.path) ? d.disk_stamp != 0 : fs_kind(d.ed.path) == 1);
    if (on_disk)
        for (const Encoding e : kEncodings) rows.push_back(std::string("Reopen as ") + encoding_name(e));
    const u64 id = d.id;
    const size_t chosen = static_cast<size_t>(std::ranges::find(kEncodings, static_cast<Encoding>(d.encoding)) - std::begin(kEncodings));
    status_.find_preview_item("Encoding", std::move(rows), chosen, nullptr, [this, id](int i) {
        Doc* doc = docs_.find_doc(id);
        if (!doc || i < 0) return;
        const size_t n = std::size(kEncodings);
        const Encoding e = kEncodings[static_cast<size_t>(i) % n];
        if (static_cast<size_t>(i) < n) {
            if (static_cast<u8>(e) == doc->encoding) return;
            doc->encoding = static_cast<u8>(e);
            doc->ed.mark_saved_at(~0ull);  // (changed: the next save writes it so)
            status_.notify(std::string(base_name(doc->ed.path.empty() ? std::string("untitled") : doc->ed.path)) + " will be saved as " + encoding_name(e));
        } else {
            if (doc->ed.modified()) return status_.notify("Save it, or undo the changes, before reading it again as another encoding", 1);
            if (is_remote(doc->ed.path)) {  // (read on a thread)
                const bool taken = tasks_.remote_errand([this, id, e, path = doc->ed.path](std::stop_token stop) -> std::function<void()> {
                    std::string bytes, why;
                    const bool ok = fs_read_whole(path, &bytes, &why, kDecodeMost, stop);
                    return [this, id, e, path, ok, bytes = std::move(bytes), why] {
                        const Doc* now = docs_.find_doc(id);
                        if (!now || now->ed.path != path) return;
                        if (!ok) return status_.notify("Cannot read " + path + ": " + why, 1);
                        if (now->ed.modified()) return status_.notify("Not read again as " + std::string(encoding_name(e)) + ": it has been changed since", 1);
                        reopen(id, bytes, static_cast<u8>(e));
                    };
                });
                if (!taken) status_.notify("Cannot read " + doc->ed.path, 1);
                return;
            }
            std::string bytes, why;
            if (!fs_read_whole(doc->ed.path, &bytes, &why, kDecodeMost, {})) return status_.notify("Cannot read " + doc->ed.path + (why.empty() ? "" : ": " + why), 1);
            reopen(id, bytes, static_cast<u8>(e));
        }
        status_.redraw();
    }, nullptr);
}

// Its file's bytes read as another encoding, in place of its text.
void EncodingFeature::reopen(u64 doc, const std::string& bytes, u8 encoding) {
    std::string text;
    if (!encoding_decode(bytes, static_cast<Encoding>(encoding), &text)) return status_.notify(std::string("Its bytes are not ") + encoding_name(static_cast<Encoding>(encoding)), 1);
    if (!docs_.reread_text(doc, text)) return;
    if (Doc* d = docs_.find_doc(doc)) d->encoding = static_cast<u8>(encoding_as_read(bytes, static_cast<Encoding>(encoding)));
    status_.redraw();
}

}  // namespace blit
