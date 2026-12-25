#pragma once
// BufferAccess: the documents open in tabs (doc.hpp) and the file in
// front. Found by their tabs' numbers, made, shown, closed and saved;
// the one in front's path, text, cursor, selection and language, edits
// made to it (a snippet, a paste, a change of bytes) and modal editing
// told; a file opened, at a place if one is given.
// One of the narrow interfaces AppCore is made of (appcore.hpp): a
// feature that needs no more than these takes them, not the whole of
// AppCore. App lends it (App::Lent, appcore.cpp); calls are from the
// main thread.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "textchange.hpp"

namespace blit {

struct LspCell;
struct SyntaxStructure;
struct Doc;

class BufferAccess {
public:
    virtual ~BufferAccess() = default;

    // The documents (doc.hpp), a tab's each, to read or change: the one in
    // front (null: none), one by its tab's number (null: it is closed),
    // every one open; a document's language, as the status bar says it.
    virtual Doc* front_doc() = 0;
    virtual Doc* find_doc(u64 id) = 0;
    virtual std::vector<Doc*> open_docs() = 0;
    virtual std::string doc_language(const Doc& d) = 0;
    // A file's bytes as the text a document of it shows (in its encoding;
    // an App Designer app's: the code in it).
    virtual std::string text_of_file(const Doc& d, const std::string& bytes) = 0;
    // The code in a Markdown file's cells (its fenced blocks), as its text
    // is now, each by blit's name for its language (notecells.hpp); none in
    // any other file. The one the front document's cursor is in (null: none).
    virtual const std::vector<LspCell>& doc_cells(Doc& d) = 0;
    virtual const LspCell* front_cell() = 0;
    // A new tab beside the one in front, its document filled in before it
    // is shown; a tab brought to the front (its split focused); the view in
    // front scrolled to its cursor.
    virtual Doc* new_doc() = 0;
    virtual void show_doc(u64 id) = 0;
    virtual void cursor_shown() = 0;
    // A new empty tab in front (as New Tab opens one), its document.
    virtual Doc* new_tab() = 0;
    // The language of the file in front ("" for none known); whether keys
    // typed there are text (Vim inserting, or no modal editing); a
    // snippet's body (as a language server writes one) put in place of
    // bytes `from` to `to` there, its tab stops stepped through.
    virtual std::string front_language() = 0;
    // The language of the code at the cursor: its cell's in a Markdown file
    // ("text" for a cell of none known), else the file's.
    virtual std::string code_language() = 0;
    // The bytes of the file in front that are one text of code with the one
    // at `at`: its cell's in a note, else all of them (false).
    virtual bool code_around(u64 at, u64* lo, u64* hi) = 0;
    virtual bool inserting() = 0;
    // (own: a script's, by its number, whose functions fill it in; 0: none)
    virtual void snippet(std::string_view body, u64 from, u64 to, const std::string& selected, u64 own = 0) = 0;

    // The file in front: its full path ("" for none, or a tab that is no
    // file); saved if it has changes (false: it was not, and the user was
    // told).
    virtual std::string front_path() = 0;
    // Its path only if the tab shows the file itself ("" for a page or a
    // version of it, which have titles of their own).
    virtual std::string front_file() = 0;
    // Its tab's number (0 for none); a tab closed by its number, without
    // asking (its file is to be opened again).
    virtual u64 front_id() = 0;
    virtual void close_tab(u64 id) = 0;
    virtual bool front_save() = 0;
    // Its text, and the line the cursor is on ("" for none).
    virtual std::string front_text() = 0;
    virtual std::string front_line() = 0;
    // The cursor's line in it, from 0.
    virtual u64 front_cursor_line() = 0;
    // Whether it has changes not saved; a change made to its text (bytes
    // from `at` to `to` replaced), as typing makes one.
    virtual bool front_modified() = 0;
    // The selection in it (Vim's, in modal editing), else the line the
    // cursor is on, the cursor then moved down a line if `step` (code sent
    // to a console or an instrument a line at a time).
    virtual std::string front_selection(bool step) = 0;
    // The selection's text (*selected true), else the whole text, at most
    // `most` bytes of it; *first_line: the line it starts on (from 0).
    virtual std::string front_chosen(u64 most, u64* first_line, bool* selected) = 0;
    virtual void front_edit(u64 at, u64 to, const std::string& with) = 0;
    // What is chosen in it, in the order of the text: what each caret has
    // selected, a line's part each of Vim's Visual Block; an empty one
    // where a caret has nothing selected. ({}: no file.)
    virtual std::vector<std::pair<u64, u64>> front_chosen() = 0;
    // Several changes made to it as one undo step (in the order of the
    // text, none overlapping), what was selected let go of and a caret put
    // at each of `carets` (places in the text once changed; the view at the
    // first). False: it cannot be changed, and the user was told.
    virtual bool front_changes(const std::vector<TextChange>& changes, const std::vector<u64>& carets) = 0;
    // Whether a change to a document is refused as it is vendored, generated
    // or binary, until editing it is allowed (then the user was told): asked
    // by whatever changes a text of the user's by itself.
    virtual bool vendor_refuse(Doc& d) = 0;
    // Whether a file is open in a tab; an open file's text, its language
    // and its definitions as its syntax tree has them (false: not open, or
    // no grammar for it).
    virtual bool is_open(const std::string& path) = 0;
    virtual bool syntax_of(const std::string& path, std::string* lang, std::string* text, SyntaxStructure* defs) = 0;

    // A file opened in a tab (must_exist: not made if it is not there;
    // false: it was not, and the user was told).
    virtual bool open_file(const std::string& path, bool must_exist = false) = 0;

    // A file opened with the cursor at a line and a byte in it (from 0),
    // there once it has loaded; a file at a line and column (from 1; 0:
    // none) in a split with text, a path printed elsewhere mapped to one
    // here (false: none).
    virtual void open_at(const std::string& path, u64 line, u64 col) = 0;
    virtual bool go_to(const std::string& path, u32 line, u32 col) = 0;

    // A file opened at a line and a column (from 1; 0: none given), as
    // `blit file:line` opens one (false: it was not).
    virtual bool open_place(const std::string& path, u64 line, u64 col) = 0;

    // An open document's text put in place as if its file were read again
    // (false: it is not open).
    virtual bool reread_text(u64 id, const std::string& text) = 0;
    // The text of a tab that was `loading` is in it: what opening a file
    // starts (its colours, the place it was opened to go to, the scripts told).
    virtual void doc_arrived(u64 id) = 0;
    // The document in front changed or its cursor moved by a feature: modal
    // editing told so; text put in at its cursor as a paste puts it (after it
    // in Vim's Normal mode).
    virtual void vim_attach() = 0;
    virtual void paste(const std::string& text) = 0;
};

}  // namespace blit
