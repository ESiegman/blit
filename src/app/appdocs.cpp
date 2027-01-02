// The Docs tab: documentation read in blit, as Markdown in a tab of its own
// to the right (one for the window): a language server's hover, which a
// second K (or Cmd+I) on the same place opens there, and man pages
// (mandoc's Markdown, else man's text), read on the machine the file in
// front is on. It is an ordinary read-only tab, so that /, Visual mode
// and its yank, gO (the headings) and the rest are the editor's own; its
// pages are a history, Ctrl-O back and Ctrl-I forward, a page keeping its
// cursor. K on `name(3)` in a page opens that man page in it.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <memory>

#include <zlib.h>

#include "appdocs.hpp"
#include "apppython.hpp"
#include "doc.hpp"
#include "entities.hpp"
#include "font.hpp"
#include "hops.hpp"
#include "look.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "celloutline.hpp"
#include "mdcontents.hpp"
#include "mdparse.hpp"
#include "build.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "htmldoc.hpp"
#include "keymap.hpp"
#include "lsp.hpp"
#include "matlab.hpp"
#include "matlabsession.hpp"
#include "remote.hpp"
#include "rowtable.hpp"
#include "scripthooks.hpp"
#include "uri.hpp"
#include "webget.hpp"

namespace blit {

struct DocsTab {
    struct Page {
        std::string title, text;  // (its text: Markdown, as shown)
        u64 cursor = 0;
        std::string url;  // (a web page's address: its links are from it)
        PageTables tables;
    };
    std::vector<Page> pages;
    size_t at = 0;
};

namespace {

// A page's text; one whose tables open as tables says so under its title.
std::string page_text(const std::string& markdown, const PageTables& tables) {
    std::string text = docs_markdown(markdown);
    if (const size_t at = text.find("\n\n"); tables && !tables->empty() && at != std::string::npos) text.insert(at + 2, std::string(text.contains("](fpga:") ? "*Enter on a link opens what it names; elsewhere on a table it opens the table" : "*Enter on a table opens it") + ", to sort, filter and plot.*\n\n");
    return text;
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// A line that is a block of its own in Markdown (it is not joined to the
// line before it): a heading, a list's item, a quote, a table's row, a rule,
// an indented one.
bool block_line(std::string_view l) {
    const size_t lead = l.find_first_not_of(' ');
    if (lead == std::string_view::npos) return true;
    if (lead >= 4) return true;
    const std::string_view t = l.substr(lead);
    if (t.starts_with('#') || t.starts_with('>') || t.starts_with('|') || t.starts_with("---") || t.starts_with("***") || t.starts_with("___")) return true;
    if ((t.starts_with("- ") || t.starts_with("* ") || t.starts_with("+ "))) return true;
    size_t d = 0;
    while (d < t.size() && std::isdigit(static_cast<unsigned char>(t[d]))) ++d;
    return d > 0 && d + 1 < t.size() && (t[d] == '.' || t[d] == ')') && t[d + 1] == ' ';
}

}  // namespace

// Markdown made easier to read as it is: a paragraph's lines joined (mandoc
// writes a word to a line), HTML's entities and Markdown's escapes as the
// characters they stand for, emphasis's marks left out; code (fenced or in
// backquotes) as it is.
std::string docs_markdown(std::string_view md) {
    std::string out;
    bool fence = false, joining = false;
    size_t at = 0;
    while (at <= md.size()) {
        const size_t nl = std::min(md.find('\n', at), md.size());
        std::string line(md.substr(at, nl - at));
        at = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string_view lead = std::string_view(line).substr(std::min(line.size(), line.find_first_not_of(' ')));
        if (lead.starts_with("```") || lead.starts_with("~~~")) {
            fence = !fence;
            out += (joining ? "\n" : "") + line + "\n";
            joining = false;
            continue;
        }
        if (fence) {
            out += line + "\n";
            continue;
        }
        // (inline: entities, escapes, emphasis; code spans kept as they are)
        std::string t;
        bool code = false;
        for (size_t i = 0; i < line.size(); ++i) {
            const char c = line[i];
            if (c == '`') {
                code = !code;
                t += c;
                continue;
            }
            if (code) {
                t += c;
                continue;
            }
            // (a link's address, and one written out, as they are)
            if (c == ']' && i + 1 < line.size() && line[i + 1] == '(') {
                const size_t close = link_close(line, i + 1);
                if (close != std::string::npos) {
                    t += line.substr(i, close - i + 1);
                    i = close;
                    continue;
                }
            }
            if (const std::string_view uri = c == 'h' || c == 'f' ? web_uri_at(line, i) : std::string_view{}; !uri.empty()) {
                t += uri;
                i += uri.size() - 1;
                continue;
            }
            // (a table's \|: its cell's own, kept so)
            if (c == '\\' && i + 1 < line.size() && line[i + 1] == '|' && line.find_first_not_of(' ') != std::string::npos && line[line.find_first_not_of(' ')] == '|') {
                t += "\\|";
                ++i;
                continue;
            }
            if (c == '&') {
                // (mandoc's &zwnj; is nothing to see)
                const std::string_view rest = std::string_view(line).substr(i);
                if (const size_t n = rest.starts_with("&zwnj;") ? 6 : entity_at(rest, &t, " ")) {
                    i += n - 1;
                    continue;
                }
            }
            if (c == '\\' && i + 1 < line.size() && std::ispunct(static_cast<unsigned char>(line[i + 1]))) {
                t += line[++i];
                continue;
            }
            // (emphasis's marks: ** and __ anywhere, * and _ at a word's edge; a list's "* " at the line's start kept)
            if ((c == '*' || c == '_') && i + 1 < line.size() && line[i + 1] == c) {
                ++i;
                continue;
            }
            if (c == '*' && !(i == line.find_first_not_of(' ') && i + 1 < line.size() && line[i + 1] == ' ')) {
                // (kept between two letters, a*b, or standing alone, a * b; else a mark of emphasis)
                const bool before = i > 0 && !std::isspace(static_cast<unsigned char>(line[i - 1]));
                const bool after = i + 1 < line.size() && !std::isspace(static_cast<unsigned char>(line[i + 1]));
                const bool between = before && after && std::isalnum(static_cast<unsigned char>(line[i - 1])) && std::isalnum(static_cast<unsigned char>(line[i + 1]));
                if (!between && (before || after)) continue;
            }
            if (c == '_' && (i == 0 || !word_char(line[i - 1]) || i + 1 >= line.size() || !word_char(line[i + 1]))) continue;
            t += c;
        }
        const bool blank = t.find_first_not_of(' ') == std::string::npos;
        if (blank) {
            out += (joining ? "\n" : "") + std::string("\n");
            joining = false;
            continue;
        }
        if (block_line(t)) {
            out += (joining ? "\n" : "") + t;
            // (a list's item goes on in the lines after it; a heading, a rule, a table's row or a quote does not)
            const std::string_view tl = std::string_view(t).substr(t.find_first_not_of(' '));
            joining = t.find_first_not_of(' ') < 4 && (tl.starts_with("- ") || tl.starts_with("* ") || tl.starts_with("+ ") || std::isdigit(static_cast<unsigned char>(tl[0])));
            if (!joining) out += "\n";
            continue;
        }
        if (joining) {
            const size_t first = t.find_first_not_of(' ');
            const bool tight = !out.empty() && (out.back() == '(' || out.back() == '[') ;
            out += (tight ? "" : " ") + t.substr(first);
        } else {
            out += t;
            joining = true;
        }
    }
    while (out.ends_with('\n')) out.pop_back();
    return out;
}

// A man page's plain text (man's, or groff's) as Markdown, in the form
// mandoc's has (its title line, its sections' names headings): what is
// under a section as paragraphs, a line of its own above an indented one
// (an option, and what it does) a paragraph of its own; SYNOPSIS, EXAMPLES
// and anything set out in columns kept as it is set out, in a block.
std::string docs_man_text(std::string_view text) {
    std::string out, section;
    std::vector<std::string> body;  // (the section's lines, its usual seven columns of indent taken off)
    auto indent = [](const std::string& l) { return l.find_first_not_of(' '); };
    auto plain = [](std::string_view words) {  // (written so that Markdown shows it as it is)
        std::string o;
        for (const char c : words) {
            if (std::strchr("\\*_`[]<", c)) o += '\\';
            o += c;
        }
        if (!o.empty() && (o[0] == '#' || o[0] == '>' || o[0] == '+' || (o[0] == '-' && o.size() > 1 && o[1] == ' '))) o.insert(0, "\\");
        return o;
    };
    auto joined = [&](size_t from, size_t to) {
        std::string o;
        for (size_t i = from; i < to; ++i) {
            const std::string& l = body[i];
            const size_t at = l.find_first_not_of(' ');
            if (at == std::string::npos) continue;
            o += (o.empty() ? "" : " ") + l.substr(at);
        }
        return plain(o);
    };
    auto flush = [&] {
        while (!body.empty() && body.back().find_first_not_of(' ') == std::string::npos) body.pop_back();
        size_t first = 0;
        while (first < body.size() && body[first].find_first_not_of(' ') == std::string::npos) ++first;
        if (first < body.size()) {
            auto fenced = [&](size_t a, size_t b) {
                out += "```\n";
                for (size_t i = a; i < b; ++i) out += body[i] + "\n";
                out += "```\n\n";
            };
            const bool as_set = section == "SYNOPSIS" || section.starts_with("EXAMPLE");
            if (as_set) {
                fenced(first, body.size());
            } else {
                // Its blocks, between blank lines.
                for (size_t a = first; a < body.size();) {
                    size_t b = a;
                    while (b < body.size() && body[b].find_first_not_of(' ') != std::string::npos) ++b;
                    const size_t base = indent(body[a]);
                    bool flat = true, columns = false;
                    for (size_t i = a; i < b; ++i) {
                        flat = flat && indent(body[i]) == base;
                        columns = columns || body[i].find("   ", indent(body[i])) != std::string::npos;  // (a table's, or a list's columns)
                    }
                    bool term = !flat && b - a >= 2 && indent(body[a + 1]) > base;
                    for (size_t i = a + 2; term && i < b; ++i) term = indent(body[i]) == indent(body[a + 1]);
                    if (columns && !term) fenced(a, b);
                    else if (flat) out += joined(a, b) + "\n\n";
                    else if (term) out += "**" + joined(a, a + 1) + "**\n\n" + joined(a + 1, b) + "\n\n";
                    else fenced(a, b);
                    a = b;
                    while (a < body.size() && body[a].find_first_not_of(' ') == std::string::npos) ++a;
                }
            }
        }
        body.clear();
    };
    // (a line set across the page, its parts apart: those parts, the page's name again at its end left out)
    std::string name;  // (NAME(1), from its first line)
    auto set_across = [&name](const std::string& l, const char* between) {
        std::vector<std::string> parts;
        for (size_t i = l.find_first_not_of(' '); i != std::string::npos;) {
            size_t e = l.find("  ", i);
            parts.push_back(l.substr(i, e == std::string::npos ? std::string::npos : e - i));
            i = e == std::string::npos ? e : l.find_first_not_of(' ', e);
        }
        if (name.empty() && !parts.empty()) name = parts.front();
        if (parts.size() > 1 && parts.back() == name) parts.pop_back();
        std::string o;
        for (const std::string& part : parts) o += (o.empty() ? "" : between) + part;
        return o;
    };
    size_t last = text.find_last_not_of(" \n");  // (the end of its last line with something on it)
    last = last == std::string_view::npos ? 0 : std::min(text.find('\n', last), text.size());
    size_t at = 0;
    bool first = true;
    while (at <= text.size()) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string line(text.substr(at, nl - at));
        at = nl + 1;
        // (overstrikes: a character, a backspace, the same one, for bold; _ and a backspace for underlining)
        std::string clean;
        for (size_t i = 0; i < line.size(); ++i) {
            if (i + 1 < line.size() && line[i + 1] == '\b') {
                ++i;
                continue;
            }
            clean += line[i];
        }
        if (first && clean.find_first_not_of(' ') != std::string::npos) {  // (its first line: NAME(1) ... NAME(1), the page's title, as mandoc writes it)
            first = false;
            out += set_across(clean, " - ") + "\n\n";
            continue;
        }
        if (nl >= last && !clean.empty() && clean[0] != ' ' && clean.find("  ") != std::string::npos) {  // (its last line: where it is from, its date, NAME(1) again)
            flush();
            out += "*" + set_across(clean, " \xC2\xB7 ") + "*\n\n";
            break;
        }
        if (!clean.empty() && clean[0] != ' ' && clean[0] != '\t') {
            flush();
            section = clean;
            out += "# " + clean + "\n\n";
            continue;
        }
        // (the body set in by its usual seven columns: those taken off)
        size_t cut = 0;
        while (cut < 7 && cut < clean.size() && clean[cut] == ' ') ++cut;
        body.push_back(clean.substr(cut));
    }
    flush();
    while (out.ends_with('\n')) out.pop_back();
    return out;
}

// The Docs tab (its pane and place), made to the right of the split in front
// when there is none.
Doc* DocsFeature::tab(bool make) {
    Doc* found = nullptr;
    layout_.each_tab([&](Doc& t, bool) {
        if (!found && t.docs) found = &t;
    });
    if (found && !(make && layout_.preview_here())) {
        if (make) layout_.tab_revealed(found->id);  // (in front of its split, the keyboard staying where it is)
        return found;
    }
    if (!make) return nullptr;
    Pane* const editing = input_.keys_split();
    Pane* into = layout_.split_beside(editing);
    if (!into) into = editing;
    layout_.split_lend(into);
    Doc* d = docs_.new_doc();
    d->title = "Docs";
    d->read_only = true;
    d->wrap_choice = 1;
    d->docs = std::make_shared<DocsTab>();
    layout_.tab_revealed(d->id);
    layout_.split_lend(editing);
    return d;
}

// Its page shown: the text, the title, the cursor where it was left.
void DocsFeature::show(Doc& d) {
    DocsTab& t = *d.docs;
    if (t.at >= t.pages.size()) return;
    const DocsTab::Page& p = t.pages[t.at];
    d.measurer = {};
    d.ed.open_bytes({}, p.text);
    d.ed.mark_saved();
    d.ed.move_to(std::min<u64>(p.cursor, d.ed.buf.size()), false);
    d.title = "Docs: " + p.title;
    pages_.page_language(d, "markdown");
    status_.redraw();
}

// A page opened in the Docs tab, after the one shown (those after it go, as
// a browser's history does); the keyboard there.
void DocsFeature::open(const std::string& title, std::string markdown, const std::string& url, PageTables tables) {
    Doc* d = tab(true);
    DocsTab& t = *d->docs;
    if (!t.pages.empty()) {
        t.pages[t.at].cursor = d->ed.cursor();
        t.pages.resize(t.at + 1);
    }
    t.pages.push_back({title, page_text(markdown, tables), 0, url, tables});
    t.at = t.pages.size() - 1;
    show(*d);
    if (Pane* where = layout_.tab_split(d->id)) input_.keys_back(where);
}

// A page of the Docs tab made again where it is open (a run's results,
// read again): its text, kept in its place; shown again, the cursor kept,
// where it is the page on show. Nothing is focused or opened.
void DocsFeature::replace(const std::string& title, std::string markdown, PageTables tables) {
    Doc* d = tab(false);
    if (!d || !d->docs) return;
    DocsTab& t = *d->docs;
    bool shown = false;
    const std::string text = page_text(markdown, tables);
    for (size_t i = 0; i < t.pages.size(); ++i)
        if (t.pages[i].title == title) {
            t.pages[i].text = text;
            t.pages[i].tables = tables;
            shown = shown || i == t.at;
        }
    if (!shown) return;
    t.pages[t.at].cursor = d->ed.cursor();
    show(*d);
}

void DocsFeature::follow(const Doc& tab, const std::string& link, bool outside) {
    if (!tab.docs) return;
    const DocsTab& t = *tab.docs;
    if (link.starts_with("fpga:")) return t.at < t.pages.size() ? pages_.results_link(t.pages[t.at].title, link) : void();  // (an entry of a run's results: no address)
    const std::string whole = t.at < t.pages.size() && !t.pages[t.at].url.empty() ? url_join(t.pages[t.at].url, link) : link;
    if (outside) panels_.open_link_outside(whole);
    else url(whole);
}

bool DocsFeature::open_table(const Doc& d, u64 line) {
    const DocsTab& t = *d.docs;
    const PageTables tables = t.at < t.pages.size() ? t.pages[t.at].tables : nullptr;
    if (!tables) return false;
    const Buffer& b = d.ed.buf;
    size_t n = 0;  // (the tables down to that line)
    bool in = false;
    for (u64 l = 0; l <= line; ++l) {
        const u64 start = b.line_start(l);
        const bool row = start < b.size() && b.text(start, 1) == "|";
        n += row && !in;
        in = row;
    }
    if (!in || n > tables->size()) return false;
    panels_.table_show_rows((*tables)[n - 1]);
    return true;
}

// Ctrl-O and Ctrl-I in the Docs tab: the page before, the page after.
bool DocsFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->docs) return false;
    // Enter on a link: a documentation page in the Docs tab; Shift+Enter: in the browser.
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) {
        if (!panels_.view_keys()) return false;
        const Buffer& b = d->ed.buf;
        const u64 at = d->ed.cursor(), line = b.line_of(at), start = b.line_start(line);
        const std::string text = b.text(start, d->ed.line_end(line) - start);
        const size_t col = static_cast<size_t>(at - start);
        // ([text](address) the cursor is on, or an address written out)
        std::string url;
        // (An address may have parentheses of its own, in pairs:
        // "…/Lisp_(programming_language)". Where it ends: at the first ")" that
        // none of them opened, or at the text's end.)
        const auto address_end = [&text](size_t o) {
            int depth = 0;
            for (; o < text.size() && !std::isspace(static_cast<unsigned char>(text[o])); ++o) {
                if (text[o] == '(') ++depth;
                else if (text[o] == ')' && depth-- == 0) break;
            }
            return o;
        };
        for (size_t o = text.find("]("); o != std::string::npos; o = text.find("](", o + 2)) {
            size_t close = address_end(o + 2);
            if (close >= text.size() || text[close] != ')') close = text.find(')', o + 2);  // (a "(" that nothing closes)
            const size_t open = text.rfind('[', o);
            if (open == std::string::npos || close == std::string::npos) continue;
            if (col >= open && col <= close) url = text.substr(o + 2, close - o - 2);
        }
        if (url.empty())
            for (const std::string_view scheme : {"https://", "http://", "file://"})
                for (size_t o = text.find(scheme); o != std::string::npos; o = text.find(scheme, o + 1)) {
                    const size_t e = std::min(address_end(o), text.find('>', o));
                    if (col >= o && col <= e) url = text.substr(o, e - o);
                }
        if (url.empty()) {
            if (!open_table(*d, line)) return false;
            panels_.key_taken();
            return true;
        }
        follow(*d, url, (k.mod & SDL_KMOD_SHIFT) != 0);
        panels_.key_taken();
        return true;
    }
    if (!(k.mod & SDL_KMOD_CTRL) || (k.mod & (SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT))) return false;
    DocsTab& t = *d->docs;
    if (k.key != SDLK_O && k.key != SDLK_I && k.key != SDLK_TAB) return false;
    const bool back = k.key == SDLK_O;
    if (back ? t.at == 0 : t.at + 1 >= t.pages.size()) {
        status_.notify(back ? "The first page" : "The last page");
        return true;
    }
    t.pages[t.at].cursor = d->ed.cursor();
    t.at = back ? t.at - 1 : t.at + 1;
    show(*d);
    panels_.key_taken();
    return true;
}

// The hover shown, in the Docs tab (a second K or Cmd+I on the same place).
void DocsFeature::from_hover(const std::string& word, const std::string& md) {
    if (md.empty()) return status_.notify("Nothing to show: the language server says nothing here", 1);
    open(word.empty() ? "hover" : word, md);
}

// K in the Docs tab: the man page named under the cursor ("printf(3)", or
// the word alone).
bool DocsFeature::k() {
    Doc* d = docs_.front_doc();
    if (!d || !d->docs) return false;
    const Buffer& b = d->ed.buf;
    const u64 at = d->ed.cursor(), line = b.line_of(at), start = b.line_start(line);
    const std::string text = b.text(start, d->ed.line_end(line) - start);
    size_t w0 = static_cast<size_t>(at - start), w1 = w0;
    auto in_name = [](char c) { return word_char(c) || c == '.' || c == '-' || c == ':'; };
    while (w0 > 0 && in_name(text[w0 - 1])) --w0;
    while (w1 < text.size() && in_name(text[w1])) ++w1;
    if (w1 == w0) return status_.notify("No name under the cursor", 1), true;
    std::string name = text.substr(w0, w1 - w0), section;
    if (w1 < text.size() && text[w1] == '(') {
        const size_t close = text.find(')', w1);
        if (close != std::string::npos && close - w1 <= 6) section = text.substr(w1 + 1, close - w1 - 1);
    }
    man_open(section.empty() ? name : name + "(" + section + ")");
    return true;
}

namespace {

// What finds and writes a man page there, as Markdown when it can: mandoc's
// (macOS's man is mandoc's), else man's text, else groff's of the page's
// file. Its first line says which: "md", "text", or "none".
std::string man_script(const std::string& name, const std::string& section, int cols) {
    const auto q = [](const std::string& s) { return sh_quote(s); };
    // (Sections: one, or several to look in in turn, a space between: "3 2"; none, any.)
    std::string ss;  // (each a word: letters and digits, as man's sections are)
    for (const char c : section) ss += std::isalnum(static_cast<unsigned char>(c)) || c == ' ' ? c : ' ';
    if (ss.find_first_not_of(' ') == std::string::npos) ss = "_";
    const std::string n = q(name), w = std::to_string(cols);
    return "n=" + n + "; f=; "
           "for s in " + ss + "; do [ \"$s\" = _ ] && s=; f=$(man -w $s \"$n\" 2>/dev/null | head -n 1); [ -n \"$f\" ] && break; done; "
           "if [ -z \"$f\" ]; then for s in " + ss + "; do [ \"$s\" = _ ] && s=; for d in $(echo \"${MANPATH:-/usr/local/share/man:/usr/share/man}\" | tr ':' ' '); do "
           "for g in \"$d\"/man${s:-*}/\"$n\".${s:-*}*; do [ -f \"$g\" ] && f=$g && break 3; done; done; done; fi; "
           "if [ -z \"$f\" ]; then echo none; exit 0; fi; "
           "printf 'blit-man-file:%s\\n' \"$f\"; "
           "cat_page() { case \"$f\" in *.gz) gzip -dc \"$f\" ;; *.bz2) bzip2 -dc \"$f\" ;; *.xz) xz -dc \"$f\" ;; *.zst) zstd -dc \"$f\" ;; *) cat \"$f\" ;; esac; }; "
           "md=; command -v mandoc >/dev/null 2>&1 && md=$(cat_page | mandoc -T markdown 2>/dev/null); "
           "if [ -n \"$md\" ]; then echo md; printf '%s\\n' \"$md\"; "
           "elif command -v man >/dev/null 2>&1; then echo text; MANWIDTH=" + w + " MANPAGER=cat MANROFFOPT='-rHY=0 -dAD=l -rLT=200n' man $s \"$n\" 2>/dev/null; "
           "elif command -v groff >/dev/null 2>&1; then echo text; cat_page | (cd \"${f%/*}/..\" && groff -s -t -mandoc -Tutf8 -P-c -P-b -P-u -rLL=" + w + "n -rLT=200n -rHY=0 -dAD=l 2>/dev/null); "
           "else echo none; fi";
}

}  // namespace

// A page asked for, and what came of it.
struct DocsFeature::ManJob {
    std::string name, file;  // (the page's name, and the file found: its section for the title)
    std::string what = "man page";  // (what it is, for "No ... for X")
    std::string title, host, kind, text, why;
    std::string said;  // (what its script said of a "none": its first line of errors)
    std::string lang = "python";  // (an inventory's: the language of the name looked up in it)
};

// "Open a man page…" and K on name(3): the page, on the machine the file in
// front (else the working folder) is on, in the Docs tab once it has come.
// (With the Docs tab only open beside: not where its last page came from.)
void DocsFeature::man_open(const std::string& spec, const std::string& sections) {
    std::string name = spec, section = sections;
    if (const size_t open = spec.find('('); open != std::string::npos && spec.ends_with(')')) {
        name = spec.substr(0, open);
        section = spec.substr(open + 1, spec.size() - open - 2);
    } else if (const size_t sp = spec.find(' '); sp != std::string::npos && std::isdigit(static_cast<unsigned char>(spec[0]))) {
        section = spec.substr(0, sp);  // ("3 printf", as man takes it)
        name = spec.substr(sp + 1);
    }
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (name.empty()) return;
    std::string host;
    const Doc* const front = docs_.front_doc();
    std::string where = front && !front->docs ? front->ed.path : std::string();
    if (where.empty() && workspace_.open_folder()) where = *workspace_.open_folder();
    if (std::string h, t; split_remote(where, &h, &t)) host = h;
    else if (front && front->docs && !front->docs->pages.empty()) host = man_host_;  // (from the Docs tab: where its last page came from)
    man_host_ = host;
    auto job = std::make_shared<ManJob>();
    job->title = name + (section.empty() || section.find(' ') != std::string::npos ? "" : "(" + section + ")");
    job->name = name;
    job->host = host;
    man_jobs_.push_back(job);
    // (set as wide as the Docs tab is, or will be: half the split in front, the text's room less its margin)
    int cols = 80;
    Font* const font = panels_.tab_looks().font;
    Pane* const keys = input_.keys_split();
    if (font && keys) {
        Pane* in = keys;
        if (Doc* d = tab(false))
            if (Pane* p = layout_.tab_split(d->id)) in = p;
        const SplitBox box = layout_.split_box(in);
        const int px = box.x1 - box.x0;
        cols = std::clamp(px / std::max(1, font->cell_w()) / (in == keys && !tab(false) ? 2 : 1) - 8, 40, 120);
    }
    run(job, man_script(name, section, cols));
}

void DocsFeature::run(const std::shared_ptr<ManJob>& job, const std::string& script) {
    tasks_.job([this, job, script, host = job->host](std::stop_token stop) -> std::function<void()> {
        EngineSpec es;
        es.host = host;
        es.argv = {"/bin/sh", "-c", script};
        es.timeout_ms = 30'000;
        const EngineSaid said = engine_say(std::move(es), stop);
        return [this, job, said] {
            std::erase(man_jobs_, job);
            std::string_view out = said.out;
            if (out.starts_with("blit-man-file:")) {  // (the page's file: its section, for its title)
                const size_t nl = std::min(out.find('\n'), out.size());
                job->file = out.substr(14, nl - 14);
                out.remove_prefix(std::min(nl + 1, out.size()));
            }
            const size_t nl = std::min(out.find('\n'), out.size());
            job->kind = out.substr(0, nl);
            job->text = out.substr(std::min(nl + 1, out.size()));
            if (job->kind == "none") job->said = str_trim(std::string_view(said.err).substr(0, said.err.find('\n')));
            if (!said.exit.started) job->why = said.exit.error.empty() ? "it could not be asked" : said.exit.error;
            man_done(*job);
            status_.redraw();
        };
    });
}

// The same for what is fetched from the web: `get`, on a worker, says in the job what came of it.
void DocsFeature::fetch(const std::shared_ptr<ManJob>& job, std::function<void(ManJob& j, const std::stop_token& stop)> get) {
    tasks_.job([this, job, get = std::move(get)](std::stop_token stop) -> std::function<void()> {
        auto got = std::make_shared<ManJob>();  // (one of its own: the window looks at `job` meanwhile)
        got->kind = "none";
        get(*got, stop);
        return [this, job, got] {
            std::erase(man_jobs_, job);
            job->kind = got->kind, job->text = std::move(got->text), job->said = got->said;
            man_done(*job);
            status_.redraw();
        };
    });
}

namespace {

// A host whose pages are documentation (opened in the Docs tab): these, and docs.hosts's.
bool docs_host(const std::string& host, const std::vector<std::string>& more) {
    static constexpr std::string_view kHosts[] = {"cppreference.com", "docs.python.org", "numpy.org", "pytorch.org", "docs.scipy.org", "pandas.pydata.org",
                                                  "matplotlib.org", "rocm.docs.amd.com", "docs.espressif.com", "registry.khronos.org", "docs.vulkan.org",
                                                  "man7.org", "devdocs.io", "docs.rs", "doc.rust-lang.org", "cmake.org", "gcc.gnu.org", "clang.llvm.org",
                                                  "llvm.org", "docs.nvidia.com", "readthedocs.io", "docs.micropython.org", "docs.platformio.org",
                                                  "www.lua.org", "en.cppreference.com", "docs.zephyrproject.org", "pybind11.readthedocs.io"};
    auto under = [&](std::string_view h) { return host == h || (host.size() > h.size() && host.ends_with(h) && host[host.size() - h.size() - 1] == '.'); };
    return std::ranges::any_of(kHosts, under) || std::ranges::any_of(more, [&](const std::string& h) { return under(h); });
}

std::string web_cache(const std::string& url) {
    return cache_dir() + "/docs/web/" + std::to_string(std::hash<std::string>{}(url.substr(0, url.find('#')))) + ".html";
}

}  // namespace

// A link followed from anywhere (the Markdown preview, a PDF, a server's
// link, gx): a documentation page, or one fetched before, in the Docs tab;
// anything else, or with Shift, the system's (the browser), one that is not
// a web page's asked about first.
void DocsFeature::open_link(const std::string& url, bool shift) {
    if (!shift && pages_.library_link(url)) return;  // (DOCID#page=N: the document library's)
    if (!shift && (url.starts_with("http://") || url.starts_with("https://"))) {
        const size_t host_at = url.find("://") + 3;
        std::string host = url.substr(host_at, url.find_first_of("/:?#", host_at) - host_at);
        for (char& c : host) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (docs_host(host, workspace_.config().docs_hosts) || fs_kind(web_cache(url)) == 1) return this->url(url);
    }
    panels_.open_link_outside(url);
}

// A page in the Docs tab by its address: a file here (file://, or a path),
// as HTML read (htmldoc.hpp) or as Markdown; a web page of a documentation
// host's (or one fetched before: blit's cache), fetched with curl and read.
// Another site's is not fetched: Shift+Enter is the browser's.
void DocsFeature::url(const std::string& url_in, bool known_host) {
    std::string url = url_in;
    if (url.starts_with("devdocs://")) {  // (a DevDocs set's page: devdocs://SLUG/PATH)
        const size_t slash = url.find('/', 10);
        if (slash == std::string::npos || !pages_.devdocs_open(url.substr(10, slash - 10), url.substr(slash + 1))) status_.notify("Not a DevDocs set downloaded: " + url, 1);
        return;
    }
    std::string path;
    const size_t hash = std::min(url.find('#'), url.size());
    if (url.starts_with("/")) path = url.substr(0, hash), url = file_uri(path) + url.substr(hash);
    else path = file_uri_path(std::string_view(url).substr(0, hash));
    if (!path.empty()) {
        std::string text;
        // (A link's address may have its odd characters as %20 or %29: the file's name has them as they are.)
        bool read = fs_read(path, &text, 64u << 20);
        if (const std::string plain = Lsp::uri_path("file://" + path); !read && plain != path && fs_read(plain, &text, 64u << 20)) read = true, path = plain;
        if (!read) return status_.notify("Cannot read " + path, 1);
        if (path.ends_with(".md") || path.ends_with(".markdown")) return open(path.substr(path.rfind('/') + 1), text, url);
        const HtmlDoc h = html_read(text, url);
        return open(h.title.empty() ? path.substr(path.rfind('/') + 1) : h.title, h.markdown, url);
    }
    if (!url.starts_with("http://") && !url.starts_with("https://")) return status_.notify("Not an address: " + url, 1);
    const size_t host_at = url.find("://") + 3;
    std::string host = url.substr(host_at, url.find_first_of("/:?#", host_at) - host_at);
    for (char& c : host) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string cached;
    if (fs_read(web_cache(url), &cached, 64u << 20)) {
        const HtmlDoc h = html_read(cached, url);
        return open(h.title.empty() ? host : h.title, h.markdown, url);
    }
    if (!known_host && !docs_host(host, workspace_.config().docs_hosts)) return status_.notify(host + " is not a documentation host (docs.hosts in Settings)", 1);
    auto job = std::make_shared<ManJob>();
    job->title = job->name = host;
    job->what = "page";
    job->file = url;  // (the address, for its links)
    man_jobs_.push_back(job);
    status_.notify("Fetching " + url + "\xE2\x80\xA6");
    fetch(job, [url](ManJob& j, const std::stop_token& stop) {
        if (web_text({.what = "documentation page", .url = url}, &j.text, &j.said, stop)) j.kind = "html";
    });
}

namespace {

// A Python package's Sphinx documentation with an inventory (objects.inv) at
// its base: these, and docs.sphinx's ("name=base address").
std::string sphinx_base(const std::string& top, const std::vector<std::string>& more) {
    for (const std::string& m : more)
        if (const size_t eq = m.find('='); eq != std::string::npos && m.substr(0, eq) == top) return m.substr(eq + 1);
    static constexpr std::pair<std::string_view, std::string_view> kKnown[] = {
        {"numpy", "https://numpy.org/doc/stable/"}, {"scipy", "https://docs.scipy.org/doc/scipy/"}, {"pandas", "https://pandas.pydata.org/docs/"},
        {"matplotlib", "https://matplotlib.org/stable/"}, {"torch", "https://docs.pytorch.org/docs/stable/"}};
    for (const auto& [name, base] : kKnown)
        if (name == top) return std::string(base);
    return {};
}

std::string inv_cache(const std::string& base) { return cache_dir() + "/docs/inv/" + std::to_string(std::hash<std::string>{}(base)) + ".inv"; }

}  // namespace

// A name looked up in the inventory at `base`, its page opened in the Docs
// tab. The inventory is fetched once (curl, then kept in blit's cache); its
// entries are read when first asked.
DocsFeature::Sphinx DocsFeature::sphinx_in(const std::string& base, const std::string& name, const std::string& lang) {
    SphinxNames& inv = sphinx_[base];
    if (!inv.read) {
        std::string bytes;
        if (!fs_read(inv_cache(base), &bytes, 64u << 20) || !sphinx_inventory(bytes)) {
            for (const std::shared_ptr<ManJob>& j : man_jobs_)
                if (j->what == "inventory" && j->file == base) return j->title = j->name = name, j->lang = lang, Sphinx::kComing;  // (being fetched: the name asked last is looked up in it)
            auto job = std::make_shared<ManJob>();
            job->title = job->name = name;
            job->lang = lang;
            job->what = "inventory";
            job->file = base;
            man_jobs_.push_back(job);
            status_.notify("Fetching " + base + "objects.inv\xE2\x80\xA6");
            fetch(job, [url = base + "objects.inv", to = inv_cache(base)](ManJob& j, const std::stop_token& stop) {
                if (web_get({.what = "documentation index (docs.sphinx)", .url = url}, to, &j.said, stop, [](const std::string& path, std::string* why) {
                        std::string head;
                        if (fs_read(path, &head, 64u << 20) && sphinx_inventory(head)) return true;
                        return *why = "what it sent is not an inventory", false;
                    }))
                    j.kind = "inv";
            });
            return Sphinx::kComing;
        }
        inv = sphinx_read(bytes);
        if (!inv.read) {  // (cut short, or damaged: fetched again the next time)
            std::remove(inv_cache(base).c_str());
            return Sphinx::kFailed;
        }
    }
    // (C++ has C's names too, and a C header may be documented as C++.)
    for (const char* domain : lang == "python" ? std::initializer_list<const char*>{"py"} : lang == "c" ? std::initializer_list<const char*>{"c", "cpp"} : std::initializer_list<const char*>{"cpp", "c"})
        if (const std::string* const uri = inv.find(domain, name)) {
            url(url_join(base, *uri), true);
            return Sphinx::kFound;
        }
    return Sphinx::kNone;
}

// K on a Python name whose package has a Sphinx inventory (numpy.array): its page.
bool DocsFeature::sphinx_lookup(const std::string& name) {
    const std::string base = sphinx_base(name.substr(0, name.find('.')), workspace_.config().docs_sphinx);
    if (base.empty()) return false;
    const Sphinx got = sphinx_in(base, name, "python");
    return got == Sphinx::kFound || got == Sphinx::kComing;
}

// K on a C or C++ name no DevDocs set or docset has: its page in the
// documentation docs.sphinx names (a C name does not say whose it is: each
// is looked in, in their order), else its man page.
void DocsFeature::c_lookup(const std::string& name, const std::string& lang) {
    constexpr u64 kAgain = 600'000'000'000ull;  // (ten minutes: a site that does not answer holds up no other name's man page)
    for (const std::string& m : workspace_.config().docs_sphinx) {
        const size_t eq = m.find('=');
        const std::string base = eq == std::string::npos ? std::string() : m.substr(eq + 1);
        if (base.empty()) continue;
        if (const auto f = sphinx_failed_.find(base); f != sphinx_failed_.end() && now_ns() - f->second < kAgain) continue;
        const Sphinx got = sphinx_in(base, name, lang);
        if (got == Sphinx::kFound || got == Sphinx::kComing) return;
        if (got == Sphinx::kFailed) sphinx_failed_[base] = now_ns();
    }
    const size_t scope = name.rfind("::");
    man_open(scope == std::string::npos ? name : name.substr(scope + 2), "3 2");
}

// A Python name's documentation, as pydoc writes it (with the project's
// Python, on the machine the file in front is on), in the Docs tab.
void DocsFeature::pydoc_open(const std::string& name) {
    if (name.empty()) return;
    const Doc* const front = docs_.front_doc();
    std::string where = front && !front->docs ? front->ed.path : std::string();
    if (where.empty() && workspace_.open_folder()) where = *workspace_.open_folder();
    const std::string folder = where.empty() ? workspace_.default_workdir() : parent_of(where);
    const std::optional<PyFound> py = python_.python_known(folder);
    auto job = std::make_shared<ManJob>();
    job->title = job->name = name;
    job->what = "Python documentation";
    if (std::string h, t; split_remote(where, &h, &t)) job->host = h;
    man_jobs_.push_back(job);
    const std::string python = py ? py->command : std::string("python3");
    run(job, "o=$(" + python + " -m pydoc " + sh_word(name) + " 2>/dev/null); "
             "case \"$o\" in ''|'No Python documentation found'*) echo none ;; *) echo text; printf '%s\\n' \"$o\" ;; esac");
}

// A MATLAB file's help: the comment block after its function (or
// classdef) line, or at its top, its H1 line first, as MATLAB's help reads
// it. Empty: it has none.
static std::string matlab_help_block(std::string_view text) {
    std::string out;
    bool in_block = false, past_head = false;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view t = text.substr(at, nl - at);
        at = nl + 1;
        while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.remove_prefix(1);
        while (!t.empty() && (t.back() == ' ' || t.back() == '\t' || t.back() == '\r')) t.remove_suffix(1);
        if (t.starts_with('%') && !t.starts_with("%{") && !t.starts_with("%%")) {
            std::string_view c = t.substr(1);
            if (c.starts_with(' ')) c.remove_prefix(1);
            out += std::string(c) + "\n";
            in_block = true;
            continue;
        }
        if (in_block || (past_head && !t.empty())) break;  // (the block has ended; or code, with no help before it)
        if (!t.empty()) past_head = true;  // (its function or classdef line)
        if (!t.empty() && !t.starts_with("function") && !t.starts_with("classdef")) break;
    }
    return out;
}

// Help as a page: its first line, then its paragraphs. What it says is set in
// as a man page's text is, by its least indented line: a line with no indent
// of its own is not a section's name.
static std::string matlab_help_page(std::string_view help) {
    const std::vector<std::string_view> lines = str_split(help, '\n');
    const auto blank = [](std::string_view l) { return l.find_first_not_of(" \t\r") == std::string_view::npos; };
    size_t first = 0;
    while (first < lines.size() && blank(lines[first])) ++first;
    if (first == lines.size()) return {};
    size_t least = std::string_view::npos;
    for (size_t i = first + 1; i < lines.size(); ++i)
        if (!blank(lines[i])) least = std::min(least, lines[i].find_first_not_of(' '));
    std::string text(lines[first]);
    for (size_t i = first + 1; i < lines.size(); ++i) text += "\n" + (blank(lines[i]) ? std::string() : std::string(7, ' ') + std::string(lines[i].substr(least)));
    return docs_man_text(text);
}

// K on a MATLAB name: a function of the project's own, its help block (the
// file of that name in the project); else MATLAB's `help NAME`, asked of the
// MATLAB kept running (started for it if it is not yet). In the Docs tab.
void DocsFeature::matlab_help(const std::string& name) {
    const Doc* const front = docs_.front_doc();
    const std::string where = front ? front->ed.path : std::string();
    if (!is_remote(where)) {
        std::vector<std::string> dirs;
        if (!where.empty()) dirs.push_back(parent_of(full_path(where)));
        if (const std::string* root = workspace_.open_folder(); root && !is_remote(*root)) dirs.push_back(*root);
        for (const std::string& dir : dirs)
            for (const std::string& f : files_under(dir, {name + ".m"}, 6, 64)) {
                if (f.substr(f.rfind('/') + 1) != name + ".m") continue;
                std::string text;
                if (!fs_read(f, &text, 4u << 20)) continue;
                const std::string help = matlab_help_block(text);
                if (help.empty()) continue;
                open(name, matlab_help_page(help));
                return;
            }
    }
    if (matlab_runner().program.empty()) return status_.notify("No help for " + name + ": no file of the project has it, and neither MATLAB nor Octave is installed here to ask", 1);
    status_.notify(std::string("Asking ") + matlab_runner().name() + " for help " + name + "\xE2\x80\xA6");
    auto said = std::make_shared<std::string>();
    matlab_.matlab_eval("help " + name, [this, name, said](const MatlabSaid& e) {
        if (e.kind == MatlabSaid::kText) *said += e.text;
        if (e.kind != MatlabSaid::kEnd) return;
        // (Its links, <a href="matlab:...">x</a>, as their text.)
        std::string text;
        for (size_t at = 0; at < said->size();) {
            const size_t a = said->find("<a href=", at);
            if (a == std::string::npos) {
                text += said->substr(at);
                break;
            }
            text += said->substr(at, a - at);
            const size_t gt = said->find('>', a), end = gt == std::string::npos ? gt : said->find("</a>", gt);
            if (end == std::string::npos) {
                text += said->substr(a);
                break;
            }
            text += said->substr(gt + 1, end - gt - 1);
            at = end + 4;
        }
        if (e.status != 0 || text.find_first_not_of(" \n") == std::string::npos || text.find(name + " not found") != std::string::npos)
            return status_.notify("MATLAB has no help for " + name, 1);
        open(name, matlab_help_page(text));
    });
}

// K with nothing from a language server: the word under the cursor looked
// up by the file's language: C's and C++'s in the projects' own
// documentation (c_lookup), then the man pages' sections 3 and 2, a shell's
// and a Makefile's in 1 and 8, Python's (its dotted name) with pydoc,
// MATLAB's with its help. False for a language none of these is for.
bool DocsFeature::lookup(u64 off) {
    Doc& d = *docs_.front_doc();
    const std::string lang = docs_.doc_language(d);
    const bool c = lang == "c" || lang == "cpp" || lang == "cuda" || lang == "objc" || lang == "objcpp" || lang == "hip";
    const bool sh = lang == "bash" || lang == "sh" || lang == "zsh" || lang == "make" || lang == "fish";
    const bool py = lang == "python";
    const bool ml = lang == "matlab";
    if (!c && !sh && !py && !ml) return false;
    const Buffer& b = d.ed.buf;
    const u64 line = b.line_of(off), start = b.line_start(line);
    const std::string text = b.text(start, d.ed.line_end(line) - start);
    size_t w0 = static_cast<size_t>(off - start), w1 = w0;
    auto part = [&](char ch) { return word_char(ch) || (py && ch == '.') || (sh && ch == '-') || (c && ch == ':'); };
    while (w0 > 0 && part(text[w0 - 1])) --w0;
    while (w1 < text.size() && part(text[w1])) ++w1;
    std::string word = text.substr(w0, w1 - w0);
    while (!word.empty() && word.back() == '.') word.pop_back();
    if (word.empty()) return status_.notify("No name under the cursor", 1), true;
    if (ml) return matlab_help(word), true;
    if (c) {  // (C++'s scope, std::vector, kept; DevDocs' C and C++ sets first, then the man pages)
        while (word.starts_with(':')) word.erase(0, 1);
        while (word.ends_with(':')) word.pop_back();
        if (pages_.devdocs_lookup(lang == "c" ? std::vector<std::string>{"c"} : std::vector<std::string>{"cpp", "c"}, word) || pages_.docset_lookup(word)) return true;
        const size_t scope = word.rfind("::");
        // (A keyword or a built-in type has no man page: said so, not looked for.)
        static constexpr std::string_view kWords[] = {"int", "double", "float", "char", "bool", "void", "long", "short", "unsigned", "signed", "auto", "const", "constexpr", "static", "struct",
                                                       "class", "enum", "union", "return", "if", "else", "for", "while", "do", "switch", "case", "break", "continue", "namespace", "template",
                                                       "typename", "using", "public", "private", "protected", "virtual", "override", "inline", "nullptr", "true", "false", "this", "new", "delete"};
        if (scope == std::string::npos && std::ranges::find(kWords, std::string_view(word)) != std::end(kWords)) return status_.notify(word + " is a keyword of the language: no documentation of its own", 1), true;
        return c_lookup(word, lang == "c" ? "c" : "cpp"), true;
    }
    if (py && pages_.nb_help_value(d, word)) {  // (a notebook's kernel: the value the name has there)
    } else if (py && sphinx_lookup(word)) {
    } else if (py && pages_.docset_lookup(word)) {
    } else if (py) pydoc_open(word);
    else man_open(word, c ? "3 2" : "1 8");
    return true;
}

// A page has come: into the Docs tab, or said not there.
void DocsFeature::man_done(ManJob& j) {
    const std::string where = j.host.empty() ? std::string() : " on " + hop_label(j.host);
    // (Its section from its file, where it was looked for in several: printf.3.gz is printf(3).)
    if (j.title == j.name && !j.file.empty()) {
        std::string base = j.file.substr(j.file.rfind('/') + 1);
        for (const char* ext : {".gz", ".bz2", ".xz", ".zst"})
            if (base.ends_with(ext)) base.resize(base.size() - std::strlen(ext));
        if (base.starts_with(j.name + ".") && base.size() > j.name.size() + 1) j.title = j.name + "(" + base.substr(j.name.size() + 1) + ")";
    }
    const std::string because = !j.why.empty() ? ": " + j.why : !j.said.empty() ? ": " + j.said : std::string();  // (what curl said)
    if (j.what == "inventory") {  // (an inventory fetched: the name looked up in it, else pydoc's or the man pages')
        status_.unnotify("Fetching " + j.file + "objects.inv\xE2\x80\xA6");
        if (j.kind != "inv") status_.notify("Cannot fetch " + j.file + "objects.inv" + because, 1);
        if (j.lang != "python") {  // (the next inventory, or the man page, if this one has not the name)
            if (j.kind == "inv") sphinx_failed_.erase(j.file);
            else sphinx_failed_[j.file] = now_ns();
            c_lookup(j.name, j.lang);
        } else if (j.kind != "inv" || !sphinx_lookup(j.name)) pydoc_open(j.name);
        return;
    }
    if (j.what == "page") {  // (a web page fetched: kept in the cache, read)
        status_.unnotify("Fetching " + j.file + "\xE2\x80\xA6");
        if (j.kind != "html") {
            status_.notify("Cannot fetch " + j.file + because, 1);
            return;
        }
        std::string err;
        (void)fs_mkdirs(cache_dir() + "/docs/web", &err);  // (a cache: the page is shown either way)
        (void)fs_write(web_cache(j.file), j.text, &err);
        const HtmlDoc h = html_read(j.text, j.file);
        open(h.title.empty() ? j.title : h.title, h.markdown, j.file);
        return;
    }
    const std::string no = "No " + j.what + " for " + j.title + where;
    if (!j.why.empty()) status_.notify(no + ": " + j.why, 1);
    else if (j.kind == "md" && j.text.find_first_not_of(" \n") != std::string::npos) open(j.title, j.text);
    else if (j.kind == "text" && j.text.find_first_not_of(" \n") != std::string::npos) open(j.title, docs_man_text(j.text));
    else if (j.kind == "none" || j.kind.empty()) status_.notify(no, 1);
    else status_.notify(no + " (it said nothing)", 1);
}

// gO in Markdown with no outline of a server's: its headings, as the preview
// reads them (underlined ones too, none in a fenced block), each as deep as it is.
bool DocsFeature::markdown_outline() {
    Doc& d = *docs_.front_doc();
    const std::string lang = docs_.front_language();
    if (lang != "markdown") return false;
    std::vector<LspSymbol> list;
    const Buffer& b = d.ed.buf;
    MdRefs refs;
    for (const MdBlock& h : md_blocks(b.text(0, b.size()), refs)) {
        if (h.kind != MdBlock::kHeading || h.line >= b.line_count()) continue;
        const u64 s = b.line_start(h.line);
        const std::string t = b.text(s, std::min<u64>(d.ed.line_end(h.line) - s, 400));
        LspSymbol y;
        y.name = md_joined(h.text);
        y.kind = 0;  // (a heading has no kind of LSP's own)
        y.depth = static_cast<u32>(h.level - 1);
        y.line = h.line;
        const size_t at = t.find_first_not_of(" \t");  // (past the #s, if it has them)
        const size_t words = at != std::string::npos && t[at] == '#' ? t.find_first_not_of("# \t", at) : at;
        y.offset = s + (words == std::string::npos ? 0 : words);
        list.push_back(std::move(y));
    }
    if (list.empty()) {
        if (code_.outline_docked()) code_.outline_show({}, ~0ull);
        else if (!input_.find_none("No headings here")) status_.notify("No headings here");  // (in Go to file's list, asked for there with "@")
        return true;
    }
    code_.outline_show(std::move(list), ~0ull);
    return true;
}

void DocsFeature::cells_outline() {
    Doc& d = *docs_.front_doc();
    if (d.term || d.loading) return;
    const Buffer& b = d.ed.buf;
    std::vector<LspSymbol> list;
    for (CellEntry& c : cell_outline(b.text(0, b.size()))) {
        LspSymbol y;
        y.name = std::move(c.name);
        y.kind = 0;
        y.depth = c.depth;
        y.line = static_cast<u32>(c.line);
        y.offset = b.line_start(std::min(c.line, b.line_count() - 1));
        list.push_back(std::move(y));
    }
    if (list.empty()) return status_.notify("The file has no # %% cells");
    code_.outline_show(std::move(list), ~0ull);
}

Doc* DocsFeature::markdown_front() {
    Doc* const d = docs_.front_doc();
    if (d && !d->loading && docs_.front_language() == "markdown") return d;
    return status_.notify("Not a Markdown file", 1), nullptr;
}

void DocsFeature::contents_put() {
    Doc* const d = markdown_front();
    if (!d) return;
    const u64 cur = d->ed.cursor();
    TextChange c;
    std::string why;
    if (!md_contents_change(d->ed.buf.text(0, d->ed.buf.size()), d->ed.buf.line_of(cur), &c, &why)) return status_.notify(why, 1);
    // (The cursor stays on what it was on; of what is written again, at its start.)
    const u64 stays = cur < c.at ? cur : cur < c.to ? c.at : cur - (c.to - c.at) + c.with.size();
    if (docs_.front_changes({c}, {stays})) status_.notify(c.at == c.to ? "Put in the table of contents" : "Updated the table of contents");
}

void DocsFeature::heading_link() {
    const Doc* const d = markdown_front();
    if (!d) return;
    const std::string link = md_heading_link(d->ed.buf.text(0, d->ed.buf.size()), d->ed.buf.line_of(d->ed.cursor()));
    if (link.empty()) return status_.notify("There is no heading at the cursor or above it", 1);
    input_.clip_set(link);
    status_.notify("Copied " + link);
}

}  // namespace blit
