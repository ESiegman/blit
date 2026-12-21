// A file's text as it opens (textscan.hpp finds it): a large one (past
// editor.large_file_mb, or with a line past editor.long_line, as minified
// code has) gets no language server and does not wrap until "Use the
// language server and soft wrap in this large file"; invisible characters
// (zero width ones, bidi controls) and line ends of both kinds are said,
// once, with the commands that find or fix them.
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "app.hpp"
#include "appcommands.hpp"
#include "applsp.hpp"
#include "textscan.hpp"

namespace blit {

namespace {

constexpr u64 kScanMost = 16u << 20;  // (bytes read as a file opens: past them, what was found so far is said)
constexpr u64 kPiece = 64u << 10;

// The buffer from a byte on, until the first invisible character (stop) or
// as far as `most` bytes.
TextScan scan_buffer(const Buffer& buf, u64 from, u64 most, bool stop) {
    TextScanner scan(from == 0);
    char piece[kPiece];
    const u64 end = from + std::min(most, buf.size() - std::min(from, buf.size()));
    for (u64 at = from; at < end;) {
        const u64 n = buf.read(at, piece, std::min(kPiece, end - at));
        if (!n) break;
        scan.feed(std::string_view(piece, static_cast<size_t>(n)));
        at += n;
        if (stop) {
            TextScanner probe = scan;
            if (probe.finish().invisible) break;
        }
    }
    return scan.finish();
}

std::string mb_text(u64 bytes) {
    char t[32];
    const double mb = static_cast<double>(bytes) / 1048576.0;
    std::snprintf(t, sizeof t, mb < 10 ? "%.1f MB" : "%.0f MB", mb);
    return t;
}

}  // namespace

// A file just opened (or read again, or come from another machine): what
// its text is like, and said once.
void App::text_note(Doc& d) {
    if (d.loading || d.drawn_over() || d.nb || d.mlx) return;
    const u64 size = d.ed.buf.size();
    const TextScan s = scan_buffer(d.ed.buf, 0, kScanMost, false);
    const bool by_size = cfg_.large_file_mb > 0 && static_cast<double>(size) > static_cast<double>(cfg_.large_file_mb) * 1048576.0;
    const bool by_line = cfg_.long_line > 0 && s.longest > cfg_.long_line;
    d.large = by_size || by_line;
    if (d.text_noted) return;
    d.text_noted = true;
    std::string say;
    const std::string name = d.ed.path.empty() ? std::string("This file") : d.ed.path.substr(d.ed.path.rfind('/') + 1);
    if (d.large && !d.large_allowed) {
        say = name + " is large (" + (by_size ? mb_text(size) : "line " + std::to_string(s.longest_line + 1) + " is " + std::to_string(s.longest) + " bytes long") +
              "): no language server and no soft wrap. \"Use the language server and soft wrap in this large file\" turns them on.";
    }
    // (Bytes, not text: an object file's NULs. The file opened as blit
    // starts is not checked by binary_note, so its head is looked at here.)
    char head[8192];
    const bool binary = d.binary || std::memchr(head, '\0', static_cast<size_t>(d.ed.buf.read(0, head, sizeof head))) != nullptr;
    const std::string part = size > s.bytes ? " in its first " + mb_text(s.bytes) : std::string();
    if (s.invisible && !binary) {
        if (!say.empty()) say += ' ';
        say += std::to_string(s.invisible) + (s.invisible == 1 ? " invisible character" : " invisible characters") + part + ", the first a " +
               invisible_name(s.first_cp) + " on line " + std::to_string(s.first_line + 1) +
               (s.bidi ? " (bidi controls can make code read other than it runs)" : "") + ". \"Go to the next invisible character\" finds them.";
    }
    if (s.mixed() && !binary) {
        if (!say.empty()) say += ' ';
        say += "Mixed line ends" + part + ": " + std::to_string(s.crlf) + " CRLF, " + std::to_string(s.lf) +
               " LF. \"Make the line ends LF\" (or CRLF) makes them one kind.";
    }
    if (!say.empty()) notify(say, 1);
}

// "Use the language server and soft wrap in this large file".
void App::large_allow() {
    Doc& d = *pane_->doc;
    if (!d.large) return notify("This file is not large: it has its language server and wraps as the settings say");
    if (d.large_allowed) return notify("Its language server and soft wrap are on already");
    d.large_allowed = true;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->doc == &d) p->cache_rev = ~0ull;
    lsp().stop_lsp(true);
    lsp_pending_ = true;
    notify(d.ed.buf.size() > (16u << 20) ? "The language server is on for this file (a file larger than 16 MB does not wrap)" : "The language server and soft wrap are on for this file");
    dirty_ = true;
}

// "Go to the next invisible character": after the cursor, else from the top.
void App::invisible_next() {
    Doc& d = *pane_->doc;
    if (d.drawn_over()) return;
    const Buffer& buf = d.ed.buf;
    const u64 from = std::min(d.ed.cursor() + 1, buf.size());
    u64 at = ~0ull;
    u32 cp = 0;
    if (const TextScan s = scan_buffer(buf, from, ~0ull, true); s.invisible) at = from + s.first_at, cp = s.first_cp;
    else if (const TextScan t = scan_buffer(buf, 0, from, true); t.invisible) at = t.first_at, cp = t.first_cp;
    if (at == ~0ull) return notify("No invisible characters in this file");
    d.ed.move_to(at, false);
    vim_mouse();
    scroll_to_cursor();
    notify("A " + invisible_name(cp) + " on line " + std::to_string(buf.line_of(at) + 1));
    dirty_ = true;
}

BLIT_COMMANDS(BigFile, 692) {
    cmds.own("Use the language server and soft wrap in this large file", {}, [this] { large_allow(); });
    cmds.own("Go to the next invisible character", {}, [this] { invisible_next(); });
    cmds.own("Make the line ends LF", {}, [this] {
        if (pane_->doc->read_only) return notify("This file is read-only");
        set_line_ends(*pane_->doc, false);
    });
    cmds.own("Make the line ends CRLF", {}, [this] {
        if (pane_->doc->read_only) return notify("This file is read-only");
        set_line_ends(*pane_->doc, true);
    });
}

}  // namespace blit
