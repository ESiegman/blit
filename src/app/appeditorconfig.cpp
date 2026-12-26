// .editorconfig in a file's tab (editorconfig.hpp): its indentation (a tab,
// or so many spaces) and its tabs' width taken when it is first shown,
// over the setting and the guess from its text (the status bar's choice
// is still over them); a new, empty file's line ends; the column a line is
// drawn down the text after (max_line_length, over editor.ruler); and, as it is saved,
// trailing white space taken off its lines and a last newline put in.
#include <memory>

#include "appeditorconfig.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "editorconfig.hpp"
#include "patchedit.hpp"
#include "remote.hpp"

namespace blit {

void EditorConfigFeature::load(Doc& d) {
    if (d.ed.path.empty()) return;  // (not yet: once it has a name)
    d.ec_read = true;
    if (is_remote(d.ed.path) || d.drawn_over()) return;
    auto ec = std::make_shared<EditorConfig>(editorconfig_for(d.ed.path));
    if (!ec->any()) return;
    if (ec->tab_width > 0) d.ed.tab_width = static_cast<u32>(ec->tab_width);
    if (d.indent_chosen) {
        // (chosen from the status bar while it had no name, or another: over what the files say)
    } else if (ec->indent_tabs < 0) {
        // (Only how wide: a Makefile, or a text indented with tabs, keeps them.)
        d.indent_width = ec->indent_size > 0 ? static_cast<u32>(ec->indent_size) : 0;
        d.indent_rev = ~0ull;
    } else {
        d.indent_tabs = ec->indent_tabs == 1;
        d.indent_step = d.indent_tabs ? 0 : static_cast<u32>(ec->indent_size > 0 ? ec->indent_size : static_cast<int>(d.ed.tab_width));
        d.indent_chosen = d.ec_indent = true;  // (as if chosen from the status bar: not guessed over)
    }
    if (ec->crlf >= 0 && d.ed.buf.size() == 0) d.ed.set_crlf(ec->crlf == 1);  // (a new file's; one with lines keeps its own)
    d.ec = std::move(ec);
}

u32 EditorConfigFeature::ruler(Doc& d) {
    if (!d.ec_read) load(d);
    return d.ec && d.ec->max_line_length >= 0 ? static_cast<u32>(d.ec->max_line_length) : workspace_.config().ruler;
}

void EditorConfigFeature::renamed(Doc& d) {
    if (d.ec && d.ec->tab_width > 0) d.ed.tab_width = workspace_.config().tab_width;
    if (d.ec_indent) d.indent_chosen = false;
    d.ec_read = d.ec_indent = false;
    d.indent_width = 0;
    d.indent_rev = ~0ull;
    d.ec.reset();
}

void EditorConfigFeature::on_save(Doc& d) {
    if (!d.ec_read) load(d);
    if (d.read_only || d.binary) return;  // (a binary file's bytes are written as they are: no newline put on, nothing trimmed)
    static const EditorConfig kNone;
    const EditorConfig& ec = d.ec ? *d.ec : kNone;
    // (A last newline, as Vim's fixendofline puts one, unless .editorconfig's
    // insert_final_newline or editor.final_newline says not to: a tool
    // reading a list of files, iverilog -f, fails on a last line without one.)
    const bool final_newline = ec.final_newline == 1 || (ec.final_newline == -1 && workspace_.config().final_newline);
    // Trailing white space: by .editorconfig's trim_trailing_whitespace, or
    // editor.trim_trailing where it says nothing. Only on the lines changed
    // since the last commit (or, out of git, since the file was last
    // saved), so that a save does not touch lines nobody edited; every line
    // with editor.trim_whole_file. (Never a patch's: a line's white space
    // there is the file's, which it would no longer apply to.)
    bool trim = !patch_path(d.ed.path) && (ec.trim_trailing == 1 || (ec.trim_trailing == -1 && workspace_.config().trim_trailing));
    if (!trim && !final_newline) return;
    Editor& ed = d.ed;
    bool began = false;
    auto begin = [&] {
        if (!began) ed.begin_group(), began = true;
    };
    std::string base;
    constexpr size_t kMostCompared = 256u << 20;
    bool whole = workspace_.config().trim_whole_file;
    if (trim && !whole) {
        if (d.hunks_base) base = *d.hunks_base;
        else if (d.ed.path.empty() || is_remote(d.ed.path) || !fs_read(d.ed.path, &base, kMostCompared)) whole = true;  // (a new file: all of it is changed)
        // (Larger than is read to compare with: its lines past that would all
        // seem changed, so none is trimmed.)
        if (!whole && base.size() >= kMostCompared) trim = false, base.clear();
    }
    if (trim && !whole) {
        const std::string now = ed.buf.text(0, ed.buf.size());
        std::string trimmed;
        trimmed.reserve(now.size());
        for (size_t i = 0; i < now.size();) {
            const size_t e = now.find('\n', i);
            size_t end = e == std::string::npos ? now.size() : e;
            const bool cr = end > i && now[end - 1] == '\r';
            size_t cut = cr ? end - 1 : end;
            while (cut > i && (now[cut - 1] == ' ' || now[cut - 1] == '\t')) --cut;
            trimmed.append(now, i, cut - i);
            if (cr) trimmed += '\r';
            if (e == std::string::npos) break;
            trimmed += '\n';
            i = e + 1;
        }
        const std::vector<LineEdit> edits = changed_line_edits(base, now, trimmed);
        const Editor::Caret was = ed.caret();
        for (auto x = edits.rbegin(); x != edits.rend(); ++x) {  // (from the end: each edit's place stays as it was)
            begin();
            ed.replace(x->start, x->end, x->text);
        }
        if (!edits.empty()) ed.set_caret(was);
    }
    if (trim && whole)
        for (u64 line = ed.buf.line_count(); line-- > 0;) {  // (from the end: an edit moves nothing before it)
            const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
            u64 at = end;
            while (at > start) {
                char c = 0;
                ed.buf.read(at - 1, &c, 1);
                if (c != ' ' && c != '\t') break;
                --at;
            }
            if (at < end) {
                begin();
                ed.replace(at, end, "");
            }
        }
    if (final_newline && ed.buf.size() > 0) {
        char c = 0;
        ed.buf.read(ed.buf.size() - 1, &c, 1);
        if (c != '\n') {
            begin();
            const Editor::Caret was = ed.caret();  // (the cursor stays where it was: on the last line, not under it)
            ed.replace(ed.buf.size(), ed.buf.size(), ed.crlf() ? "\r\n" : "\n");
            ed.set_caret(was);
        }
    }
    if (began) ed.end_group();
}

std::string EditorConfigFeature::dump() {
    Doc& d = *docs_.front_doc();
    if (!d.ec_read) load(d);
    const std::string line = ruler(d) ? " ruler " + std::to_string(ruler(d)) : "";
    if (!d.ec) return "none" + line;
    const EditorConfig& e = *d.ec;
    std::string out = std::string(e.indent_tabs == 1 ? "tabs" : e.indent_tabs == 0 ? "spaces" : "-") + " " + std::to_string(e.indent_size) +
                      " tab " + std::to_string(e.tab_width) + " eol " + (e.crlf == 1 ? "crlf" : e.crlf == 0 ? "lf" : "-") +
                      " trim " + std::to_string(e.trim_trailing) + " final " + std::to_string(e.final_newline) + line + " |";
    for (const auto& [key, where] : e.from) out += " " + key + "@" + where.substr(where.rfind('/') + 1);
    return out;
}

}  // namespace blit
