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
#include <mutex>
#include <thread>

#include <zlib.h>

#include "app.hpp"
#include "appnotebook.hpp"
#include "appmatlab.hpp"
#include "apppython.hpp"
#include "applibrary.hpp"
#include "appdocsets.hpp"
#include "appdevdocs.hpp"
#include "shell.hpp"
#include "netlog.hpp"
#include "build.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "htmldoc.hpp"
#include "keymap.hpp"
#include "lsp.hpp"
#include "matlab.hpp"
#include "matlabsession.hpp"
#include "remote.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

struct DocsTab {
    struct Page {
        std::string title, text;  // (its text: Markdown, as shown)
        u64 cursor = 0;
        std::string url;  // (a web page's address: its links are from it)
    };
    std::vector<Page> pages;
    size_t at = 0;
};

namespace {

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
                const size_t close = line.find(')', i + 2);
                if (close != std::string::npos) {
                    t += line.substr(i, close - i + 1);
                    i = close;
                    continue;
                }
            }
            if ((c == 'h' || c == 'f') && (std::string_view(line).substr(i).starts_with("https://") || std::string_view(line).substr(i).starts_with("http://") ||
                                           std::string_view(line).substr(i).starts_with("file://"))) {
                size_t e = i;
                while (e < line.size() && !std::isspace(static_cast<unsigned char>(line[e])) && line[e] != ')' && line[e] != '>') ++e;
                t += line.substr(i, e - i);
                i = e - 1;
                continue;
            }
            // (a table's \|: its cell's own, kept so)
            if (c == '\\' && i + 1 < line.size() && line[i + 1] == '|' && line.find_first_not_of(' ') != std::string::npos && line[line.find_first_not_of(' ')] == '|') {
                t += "\\|";
                ++i;
                continue;
            }
            if (c == '&') {
                static const std::pair<std::string_view, std::string_view> kEnt[] = {{"&nbsp;", " "}, {"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}, {"&quot;", "\""}, {"&#39;", "'"}};
                bool took = false;
                for (const auto& [e, ch] : kEnt)
                    if (std::string_view(line).substr(i).starts_with(e)) {
                        t += ch, i += e.size() - 1, took = true;
                        break;
                    }
                if (took) continue;
                // (a character by its number, &#45; or &#x2014;; mandoc's &zwnj;, which is nothing to see)
                if (std::string_view(line).substr(i).starts_with("&zwnj;")) {
                    i += 5;
                    continue;
                }
                if (i + 2 < line.size() && line[i + 1] == '#') {
                    const bool hex = line[i + 2] == 'x' || line[i + 2] == 'X';
                    size_t e = i + (hex ? 3 : 2);
                    u32 cp = 0;
                    while (e < line.size() && e < i + 12 && std::isxdigit(static_cast<unsigned char>(line[e])) && (hex || std::isdigit(static_cast<unsigned char>(line[e]))))
                        cp = cp * (hex ? 16 : 10) + static_cast<u32>(std::isdigit(static_cast<unsigned char>(line[e])) ? line[e] - '0' : (line[e] | 0x20) - 'a' + 10), ++e;
                    if (e < line.size() && line[e] == ';' && e > i + (hex ? 3u : 2u) && cp > 0 && cp <= 0x10FFFF) {
                        if (cp == 0xA0) t += ' ';
                        else append_utf8(&t, cp);
                        i = e;
                        continue;
                    }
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
Doc* App::docs_tab(bool make) {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->docs) {
                if (make) {
                    Pane* const keys = pane_;
                    pane_ = p.get();
                    tab_show(i);
                    pane_ = keys;
                }
                return p->docs[i].get();
            }
    if (!make) return nullptr;
    Pane* const editing = pane_;
    Pane* into = split_pane(editing, kEdgeRight);
    if (!into) into = editing;
    pane_ = into;
    Doc* d = add_doc(pane_->tab + 1);
    d->title = "Docs";
    d->read_only = true;
    d->wrap_choice = 1;
    d->docs = std::make_shared<DocsTab>();
    for (size_t i = 0; i < pane_->docs.size(); ++i)
        if (pane_->docs[i].get() == d) tab_show(i);
    pane_ = editing;
    return d;
}

// Its page shown: the text, the title, the cursor where it was left.
void App::docs_show(Doc& d) {
    DocsTab& t = *d.docs;
    if (t.at >= t.pages.size()) return;
    const DocsTab::Page& p = t.pages[t.at];
    d.measurer = {};
    d.ed.open_bytes({}, p.text);
    d.ed.mark_saved();
    d.ed.move_to(std::min<u64>(p.cursor, d.ed.buf.size()), false);
    d.title = "Docs: " + p.title;
    Pane* where = nullptr;
    size_t at = 0;
    if (find_doc(d.id, &where, &at)) {
        Pane* const keys = pane_;
        pane_ = where;
        if (where->doc == &d) where->scroll_y = 0;
        set_language(d, "markdown");
        pane_ = keys;
    }
    dirty_ = true;
}

// A page opened in the Docs tab, after the one shown (those after it go, as
// a browser's history does); the keyboard there.
void App::docs_open(const std::string& title, std::string markdown, const std::string& url) {
    Doc* d = docs_tab(true);
    DocsTab& t = *d->docs;
    if (!t.pages.empty()) {
        t.pages[t.at].cursor = d->ed.cursor();
        t.pages.resize(t.at + 1);
    }
    t.pages.push_back({title, docs_markdown(markdown), 0, url});
    t.at = t.pages.size() - 1;
    docs_show(*d);
    Pane* where = nullptr;
    size_t at = 0;
    if (find_doc(d->id, &where, &at)) focus_pane(where);
}

// A page of the Docs tab made again where it is open (a run's results,
// read again): its text, kept in its place; shown again, the cursor kept,
// where it is the page on show. Nothing is focused or opened.
void App::docs_replace(const std::string& title, std::string markdown) {
    Doc* d = docs_tab(false);
    if (!d || !d->docs) return;
    DocsTab& t = *d->docs;
    bool shown = false;
    const std::string text = docs_markdown(markdown);
    for (size_t i = 0; i < t.pages.size(); ++i)
        if (t.pages[i].title == title) {
            t.pages[i].text = text;
            shown = shown || i == t.at;
        }
    if (!shown) return;
    t.pages[t.at].cursor = d->ed.cursor();
    docs_show(*d);
}

// Ctrl-O and Ctrl-I in the Docs tab: the page before, the page after.
bool App::docs_key(const SDL_KeyboardEvent& k) {
    Doc* d = pane_->doc;
    if (!d || !d->docs) return false;
    // Enter on a link: a documentation page in the Docs tab; Shift+Enter: in the browser.
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) {
        if (cfg_.modal && vim_->mode() != Vim::kNormal) return false;
        const Buffer& b = d->ed.buf;
        const u64 at = d->ed.cursor(), line = b.line_of(at), start = b.line_start(line);
        const std::string text = b.text(start, d->ed.line_end(line) - start);
        const size_t col = static_cast<size_t>(at - start);
        // ([text](address) the cursor is on, or an address written out)
        std::string url;
        for (size_t o = text.find("]("); o != std::string::npos; o = text.find("](", o + 2)) {
            const size_t open = text.rfind('[', o), close = text.find(')', o + 2);
            if (open == std::string::npos || close == std::string::npos) continue;
            if (col >= open && col <= close) url = text.substr(o + 2, close - o - 2);
        }
        if (url.empty())
            for (const std::string_view scheme : {"https://", "http://", "file://"})
                for (size_t o = text.find(scheme); o != std::string::npos; o = text.find(scheme, o + 1)) {
                    size_t e = o;
                    while (e < text.size() && !std::isspace(static_cast<unsigned char>(text[e])) && text[e] != ')' && text[e] != '>') ++e;
                    if (col >= o && col <= e) url = text.substr(o, e - o);
                }
        if (url.empty()) return false;
        const DocsTab& t = *d->docs;
        if (t.at < t.pages.size() && !t.pages[t.at].url.empty()) url = url_join(t.pages[t.at].url, url);
        if (k.mod & SDL_KMOD_SHIFT) open_url(url);
        else docs_url(url);
        term_drop_text_ = true;
        return true;
    }
    if (!(k.mod & SDL_KMOD_CTRL) || (k.mod & (SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT))) return false;
    DocsTab& t = *d->docs;
    if (k.key != SDLK_O && k.key != SDLK_I && k.key != SDLK_TAB) return false;
    const bool back = k.key == SDLK_O;
    if (back ? t.at == 0 : t.at + 1 >= t.pages.size()) {
        notify(back ? "The first page" : "The last page");
        return true;
    }
    t.pages[t.at].cursor = d->ed.cursor();
    t.at = back ? t.at - 1 : t.at + 1;
    docs_show(*d);
    term_drop_text_ = true;
    return true;
}

// The hover shown, in the Docs tab (a second K or Cmd+I on the same place).
void App::docs_from_hover(const std::string& word) {
    const std::string& md = lsp_->hover_markdown();
    if (md.empty()) return notify("Nothing to show: the language server says nothing here", 1);
    docs_open(word.empty() ? "hover" : word, md);
}

// K in the Docs tab: the man page named under the cursor ("printf(3)", or
// the word alone).
bool App::docs_k() {
    Doc* d = pane_->doc;
    if (!d || !d->docs) return false;
    const Buffer& b = d->ed.buf;
    const u64 at = d->ed.cursor(), line = b.line_of(at), start = b.line_start(line);
    const std::string text = b.text(start, d->ed.line_end(line) - start);
    size_t w0 = static_cast<size_t>(at - start), w1 = w0;
    auto in_name = [](char c) { return word_char(c) || c == '.' || c == '-' || c == ':'; };
    while (w0 > 0 && in_name(text[w0 - 1])) --w0;
    while (w1 < text.size() && in_name(text[w1])) ++w1;
    if (w1 == w0) return notify("No name under the cursor", 1), true;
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

struct App::ManJob {
    std::mutex mu;
    bool done = false;
    std::string name, file;  // (the page's name, and the file found: its section for the title)
    std::string what = "man page";  // (what it is, for "No ... for X")
    std::string title, host, kind, text, why;
    std::jthread th;
    // The thread holds the job too: when its hold is the last (the job let
    // go of while it was finishing, a quit right after it started), the job
    // ends on that thread, which cannot wait for itself: it is let run out.
    ~ManJob() {
        if (th.joinable() && th.get_id() == std::this_thread::get_id()) th.detach();
    }
};

// "Open a man page…" and K on name(3): the page, on the machine the file in
// front (else the working folder) is on, in the Docs tab once it has come.
void App::man_open(const std::string& spec, const std::string& sections) {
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
    std::string where = pane_ && pane_->doc && !pane_->doc->docs ? pane_->doc->ed.path : std::string();
    if (where.empty() && panel_root()) where = *panel_root();
    if (std::string h, t; split_remote(where, &h, &t)) host = h;
    else if (Doc* d = docs_tab(false); d && !d->docs->pages.empty()) host = man_host_;  // (from the Docs tab: where its last page came from)
    man_host_ = host;
    auto job = std::make_shared<ManJob>();
    job->title = name + (section.empty() || section.find(' ') != std::string::npos ? "" : "(" + section + ")");
    job->name = name;
    job->host = host;
    man_jobs_.push_back(job);
    // (set as wide as the Docs tab is, or will be: half the split in front, the text's room less its margin)
    int cols = 80;
    if (font_ && pane_) {
        Pane* in = pane_;
        if (Doc* d = docs_tab(false))
            for (const std::unique_ptr<Pane>& p : panes_)
                if (std::ranges::any_of(p->docs, [&](const std::shared_ptr<Doc>& x) { return x.get() == d; })) in = p.get();
        const int px = in->x1 - in->x0;
        cols = std::clamp(px / std::max(1, font_->cell_w()) / (in == pane_ && !docs_tab(false) ? 2 : 1) - 8, 40, 120);
    }
    docs_run(job, man_script(name, section, cols));
}

void App::docs_run(const std::shared_ptr<ManJob>& job, const std::string& script) {
    job->th = std::jthread([job, script, host = job->host](std::stop_token) {
        EngineSpec es;
        es.host = host;
        es.argv = {"/bin/sh", "-c", script};
        es.timeout_ms = 30'000;
        std::string out, err;
        std::mutex m;
        EngineExit ex;
        auto e = Engine::run(
            std::move(es),
            [&](std::string_view line, Engine::Stream st) {
                std::lock_guard l(m);
                (st == Engine::kErr ? err : out).append(line).push_back('\n');
            },
            [&](const EngineExit& x) {
                std::lock_guard l(m);
                ex = x;
            });
        while (!e->wait(100)) {}
        std::lock_guard l(job->mu);
        if (out.starts_with("blit-man-file:")) {  // (the page's file: its section, for its title)
            const size_t nl = out.find('\n');
            job->file = out.substr(14, nl - 14);
            out.erase(0, nl == std::string::npos ? out.size() : nl + 1);
        }
        const size_t nl = out.find('\n');
        job->kind = out.substr(0, nl);
        job->text = nl == std::string::npos ? std::string() : out.substr(nl + 1);
        if (!ex.started) job->why = ex.error.empty() ? "it could not be asked" : ex.error;
        job->done = true;
        post_wake(Wake::kDocs);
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
// anything else, or with Shift, the system's (the browser).
void App::open_link(const std::string& url, bool shift) {
    if (!shift && doc_library().link(url)) return;  // (DOCID#page=N: the document library's)
    if (!shift && (url.starts_with("http://") || url.starts_with("https://"))) {
        const size_t host_at = url.find("://") + 3;
        std::string host = url.substr(host_at, url.find_first_of("/:?#", host_at) - host_at);
        for (char& c : host) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (docs_host(host, cfg_.docs_hosts) || fs_kind(web_cache(url)) == 1) return docs_url(url);
    }
    open_url(url);
}

// A page in the Docs tab by its address: a file here (file://, or a path),
// as HTML read (htmldoc.hpp) or as Markdown; a web page of a documentation
// host's (or one fetched before: blit's cache), fetched with curl and read.
// Another site's is not fetched: Shift+Enter is the browser's.
void App::docs_url(const std::string& url_in, bool known_host) {
    std::string url = url_in;
    if (url.starts_with("devdocs://")) {  // (a DevDocs set's page: devdocs://SLUG/PATH)
        const size_t slash = url.find('/', 10);
        if (slash == std::string::npos || !dev_docs().open(url.substr(10, slash - 10), url.substr(slash + 1))) notify("Not a DevDocs set downloaded: " + url, 1);
        return;
    }
    std::string path;
    if (url.starts_with("file://")) path = url.substr(7);
    else if (url.starts_with("/")) path = url, url = "file://" + url;
    path = path.substr(0, path.find('#'));
    if (!path.empty()) {
        std::string text;
        if (!fs_read(path, &text, 64u << 20)) return notify("Cannot read " + path, 1);
        if (path.ends_with(".md") || path.ends_with(".markdown")) return docs_open(path.substr(path.rfind('/') + 1), text, url);
        const HtmlDoc h = html_read(text, url);
        return docs_open(h.title.empty() ? path.substr(path.rfind('/') + 1) : h.title, h.markdown, url);
    }
    if (!url.starts_with("http://") && !url.starts_with("https://")) return notify("Not an address: " + url, 1);
    const size_t host_at = url.find("://") + 3;
    std::string host = url.substr(host_at, url.find_first_of("/:?#", host_at) - host_at);
    for (char& c : host) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string cached;
    if (fs_read(web_cache(url), &cached, 64u << 20)) {
        const HtmlDoc h = html_read(cached, url);
        return docs_open(h.title.empty() ? host : h.title, h.markdown, url);
    }
    if (!known_host && !docs_host(host, cfg_.docs_hosts)) return notify(host + " is not a documentation host (docs.hosts in Settings)", 1);
    auto job = std::make_shared<ManJob>();
    job->title = job->name = host;
    job->what = "page";
    job->file = url;  // (the address, for its links)
    man_jobs_.push_back(job);
    notify("Fetching " + url + "\xE2\x80\xA6");
    net_log("documentation page", url);
    docs_run(job, "o=$(curl -fsSL --max-time 30 -A blit " + sh_word(url) + " 2>&1) || { echo none; printf '%s\\n' \"$o\" | tail -n 1 >&2; exit 0; }; echo html; printf '%s\\n' \"$o\"");
}

namespace {

// Python packages whose Sphinx documentation has an inventory (objects.inv)
// at its base: these, and docs.sphinx's ("name=base address").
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

// An inventory's entries, name to its page's address (from the base): its
// zlib part read ("name domain:role priority uri dispname" a line, $ in uri
// standing for the name).
std::map<std::string, std::string> sphinx_read(const std::string& bytes) {
    std::map<std::string, std::string> out;
    size_t at = 0;
    for (int header = 0; header < 4 && at < bytes.size(); ++header) at = bytes.find('\n', at) + 1;
    if (at == 0 || at >= bytes.size()) return out;
    std::string text;
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return out;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(bytes.data() + at));
    z.avail_in = static_cast<uInt>(bytes.size() - at);
    char buf[65536];
    int rc = Z_OK;
    while (rc == Z_OK && text.size() < (256u << 20)) {
        z.next_out = reinterpret_cast<Bytef*>(buf);
        z.avail_out = sizeof buf;
        rc = inflate(&z, Z_NO_FLUSH);
        text.append(buf, sizeof buf - z.avail_out);
    }
    inflateEnd(&z);
    for (size_t p = 0; p < text.size();) {
        size_t nl = text.find('\n', p);
        if (nl == std::string::npos) nl = text.size();
        const std::string_view l(text.data() + p, nl - p);
        p = nl + 1;
        // (name may have spaces in a std:label's: the domain:role is the word after it, then a number)
        const size_t sp1 = l.find(' ');
        if (sp1 == std::string_view::npos) continue;
        const size_t sp2 = l.find(' ', sp1 + 1), sp3 = sp2 == std::string_view::npos ? sp2 : l.find(' ', sp2 + 1);
        if (sp3 == std::string_view::npos) continue;
        const std::string_view name = l.substr(0, sp1), role = l.substr(sp1 + 1, sp2 - sp1 - 1);
        if (!role.starts_with("py:")) continue;
        const size_t sp4 = l.find(' ', sp3 + 1);
        std::string uri(l.substr(sp3 + 1, sp4 == std::string_view::npos ? std::string_view::npos : sp4 - sp3 - 1));
        if (uri.ends_with('$')) uri = uri.substr(0, uri.size() - 1) + std::string(name);
        out.emplace(std::string(name), std::move(uri));
    }
    return out;
}

std::string inv_cache(const std::string& base) { return cache_dir() + "/docs/inv/" + std::to_string(std::hash<std::string>{}(base)) + ".inv"; }

}  // namespace

// K on a Python name whose package has a Sphinx inventory (numpy.array):
// its page in the Docs tab. The inventory is fetched once (curl, then
// kept in blit's cache); its entries are read when first asked.
bool App::sphinx_lookup(const std::string& name) {
    const std::string top = name.substr(0, name.find('.'));
    const std::string base = sphinx_base(top, cfg_.docs_sphinx);
    if (base.empty()) return false;
    std::string bytes;
    if (!fs_read(inv_cache(base), &bytes, 64u << 20)) {
        auto job = std::make_shared<ManJob>();
        job->title = job->name = name;
        job->what = "inventory";
        job->file = base;
        man_jobs_.push_back(job);
        notify("Fetching " + base + "objects.inv\xE2\x80\xA6");
        // (written straight to the cache: it is zlib's bytes, not text)
        std::string err;
        (void)fs_mkdirs(cache_dir() + "/docs/inv", &err);  // (what is made in it says if this failed)
        net_log("documentation index (docs.sphinx)", base + "objects.inv");
        docs_run(job, "curl -fsSL --max-time 30 -A blit -o " + sh_word(inv_cache(base) + ".part") + " " + sh_word(base + "objects.inv") + " && mv " +
                          sh_word(inv_cache(base) + ".part") + " " + sh_word(inv_cache(base)) + " && echo inv || echo none");
        return true;
    }
    auto& inv = sphinx_[base];
    if (inv.empty()) inv = sphinx_read(bytes);
    // (the name as written; else a class's or function's of the package's top: numpy.ndarray.shape, np's aliases not known)
    auto it = inv.find(name);
    if (it == inv.end()) return false;
    docs_url(url_join(base, it->second), true);
    return true;
}

// "Search the documentation": every man page on the machine the file in
// front is on (the files in the folders man looks in), one chosen opened in
// the Docs tab.
void App::docs_search() {
    std::string where = pane_ && pane_->doc && !pane_->doc->docs ? pane_->doc->ed.path : std::string();
    if (where.empty() && panel_root()) where = *panel_root();
    auto job = std::make_shared<ManJob>();
    job->title = job->name = "the documentation";
    job->what = "documentation";
    if (std::string h, t; split_remote(where, &h, &t)) job->host = h;
    man_jobs_.push_back(job);
    // (The list is open at once, saying it is being read, so that what is
    // typed meanwhile is the search's and not keys for the file behind it;
    // the rows come when the pages have been listed.)
    auto choice = std::make_shared<DocsChoice>();
    docs_choice_ = choice;
    find_live_items("Documentation", [](const std::string&) {}, [this, choice](int i) {
        if (i < 0) return;
        const size_t k = static_cast<size_t>(i), sets = choice->sets.size(), docsets = choice->docsets.size();
        if (k < sets) dev_docs().open(choice->sets[k].first, choice->sets[k].second);
        else if (k - sets < docsets) docset_pages().open(choice->docsets[k - sets].first, choice->docsets[k - sets].second);
        else if (k - sets - docsets < choice->names.size()) man_open(choice->names[k - sets - docsets]);
    });
    find_wait("Reading the man pages\xE2\x80\xA6");
    docs_run(job, "p=$(manpath 2>/dev/null); [ -n \"$p\" ] || p=${MANPATH:-/usr/local/share/man:/usr/share/man}; echo index; "
                  "for d in $(echo \"$p\" | tr ':' ' '); do for s in \"$d\"/man*; do [ -d \"$s\" ] && ls \"$s\"; done; done 2>/dev/null");
}

// A Python name's documentation, as pydoc writes it (with the project's
// Python, on the machine the file in front is on), in the Docs tab.
void App::pydoc_open(const std::string& name) {
    if (name.empty()) return;
    std::string where = pane_ && pane_->doc && !pane_->doc->docs ? pane_->doc->ed.path : std::string();
    if (where.empty() && panel_root()) where = *panel_root();
    const std::string folder = where.empty() ? default_workdir() : parent_of(where);
    const std::optional<PyFound> py = python().known(folder);
    auto job = std::make_shared<ManJob>();
    job->title = job->name = name;
    job->what = "Python documentation";
    if (std::string h, t; split_remote(where, &h, &t)) job->host = h;
    man_jobs_.push_back(job);
    const std::string python = py ? py->command : std::string("python3");
    docs_run(job, "o=$(" + python + " -m pydoc " + sh_word(name) + " 2>/dev/null); "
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

// K on a MATLAB name: a function of the project's own, its help block (the
// file of that name in the project); else MATLAB's `help NAME`, asked of the
// MATLAB kept running (started for it if it is not yet). In the Docs tab.
void App::matlab_help(const std::string& name) {
    const std::string where = pane_ && pane_->doc ? pane_->doc->ed.path : std::string();
    if (!is_remote(where)) {
        std::vector<std::string> dirs;
        if (!where.empty()) dirs.push_back(parent_of(full_path(where)));
        if (const std::string* root = panel_root(); root && !is_remote(*root)) dirs.push_back(*root);
        for (const std::string& dir : dirs)
            for (const std::string& f : files_under(dir, {name + ".m"}, 6, 64)) {
                if (f.substr(f.rfind('/') + 1) != name + ".m") continue;
                std::string text;
                if (!fs_read(f, &text, 4u << 20)) continue;
                const std::string help = matlab_help_block(text);
                if (help.empty()) continue;
                docs_open(name, docs_man_text(help));
                return;
            }
    }
    if (matlab_program().empty()) return notify("No help for " + name + ": no file of the project has it, and MATLAB is not installed here to ask", 1);
    notify("Asking MATLAB for help " + name + "\xE2\x80\xA6");
    auto said = std::make_shared<std::string>();
    matlab().eval("help " + name, [this, name, said](const MatlabSaid& e) {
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
            return notify("MATLAB has no help for " + name, 1);
        docs_open(name, docs_man_text(text));
    });
}

// K with nothing from a language server: the word under the cursor looked
// up by the file's language: C's and C++'s in the man pages' sections 3
// and 2, a shell's and a Makefile's in 1 and 8, Python's (its dotted name)
// with pydoc, MATLAB's with its help. False for a language none of these is for.
bool App::docs_lookup(u64 off) {
    Doc& d = *pane_->doc;
    const std::string lang = doc_language(d);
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
    if (word.empty()) return notify("No name under the cursor", 1), true;
    if (ml) return matlab_help(word), true;
    if (c) {  // (C++'s scope, std::vector, kept; DevDocs' C and C++ sets first, then the man pages)
        while (word.starts_with(':')) word.erase(0, 1);
        while (word.ends_with(':')) word.pop_back();
        if (dev_docs().lookup(lang == "c" ? std::vector<std::string>{"c"} : std::vector<std::string>{"cpp", "c"}, word) || docset_pages().lookup(word)) return true;
        const size_t scope = word.rfind("::");
        // (A keyword or a built-in type has no man page: said so, not looked for.)
        static constexpr std::string_view kWords[] = {"int", "double", "float", "char", "bool", "void", "long", "short", "unsigned", "signed", "auto", "const", "constexpr", "static", "struct",
                                                       "class", "enum", "union", "return", "if", "else", "for", "while", "do", "switch", "case", "break", "continue", "namespace", "template",
                                                       "typename", "using", "public", "private", "protected", "virtual", "override", "inline", "nullptr", "true", "false", "this", "new", "delete"};
        if (scope == std::string::npos && std::ranges::find(kWords, std::string_view(word)) != std::end(kWords)) return notify(word + " is a keyword of the language: no documentation of its own", 1), true;
        return man_open(scope == std::string::npos ? word : word.substr(scope + 2), "3 2"), true;
    }
    if (py && notebooks().help_value(d, word)) {  // (a notebook's kernel: the value the name has there)
    } else if (py && sphinx_lookup(word)) {
    } else if (py && docset_pages().lookup(word)) {
    } else if (py) pydoc_open(word);
    else man_open(word, c ? "3 2" : "1 8");
    return true;
}

// (Wake::kDocs) a man page has come: into the Docs tab, or said not there.
void App::man_done() {
    for (auto it = man_jobs_.begin(); it != man_jobs_.end();) {
        std::shared_ptr<ManJob> j = *it;
        {
            std::lock_guard l(j->mu);
            if (!j->done) {
                ++it;
                continue;
            }
        }
        it = man_jobs_.erase(it);
        const std::string where = j->host.empty() ? std::string() : " on " + j->host;
        // (Its section from its file, where it was looked for in several: printf.3.gz is printf(3).)
        if (j->title == j->name && !j->file.empty()) {
            std::string base = j->file.substr(j->file.rfind('/') + 1);
            for (const char* ext : {".gz", ".bz2", ".xz", ".zst"})
                if (base.ends_with(ext)) base.resize(base.size() - std::strlen(ext));
            if (base.starts_with(j->name + ".") && base.size() > j->name.size() + 1) j->title = j->name + "(" + base.substr(j->name.size() + 1) + ")";
        }
        if (j->what == "inventory") {  // (an inventory fetched: the name looked up in it, else pydoc's)
            unnotify("Fetching " + j->file + "objects.inv\xE2\x80\xA6");
            if (j->kind != "inv") notify("Cannot fetch " + j->file + "objects.inv", 1);
            if (j->kind != "inv" || !sphinx_lookup(j->name)) pydoc_open(j->name);
            continue;
        }
        if (j->what == "page") {  // (a web page fetched: kept in the cache, read)
            unnotify("Fetching " + j->file + "\xE2\x80\xA6");
            if (j->kind != "html") {
                notify("Cannot fetch " + j->file + (j->why.empty() ? std::string() : ": " + j->why), 1);
                continue;
            }
            std::string err;
            (void)fs_mkdirs(cache_dir() + "/docs/web", &err);  // (a cache: the page is shown either way)
            (void)fs_write(web_cache(j->file), j->text, &err);
            const HtmlDoc h = html_read(j->text, j->file);
            docs_open(h.title.empty() ? j->title : h.title, h.markdown, j->file);
            continue;
        }
        if (j->kind == "index") {  // (Search the documentation: the pages' names, name(section), to choose from)
            std::vector<std::string> names;
            for (size_t at = 0; at < j->text.size();) {
                size_t nl = j->text.find('\n', at);
                if (nl == std::string::npos) nl = j->text.size();
                std::string f = j->text.substr(at, nl - at);
                at = nl + 1;
                for (const char* ext : {".gz", ".bz2", ".xz", ".zst"})
                    if (f.ends_with(ext)) f.resize(f.size() - std::strlen(ext));
                const size_t dot = f.rfind('.');
                if (dot == std::string::npos || dot == 0 || dot + 1 >= f.size()) continue;
                names.push_back(f.substr(0, dot) + "(" + f.substr(dot + 1) + ")");
            }
            std::ranges::sort(names);
            names.erase(std::unique(names.begin(), names.end()), names.end());
            // (Small letters before capitals, abort(3) before AllPlanes(3):
            // the C library's names before X11's and the like.)
            std::ranges::stable_sort(names, [](const std::string& a, const std::string& b) { return std::islower(static_cast<unsigned char>(a[0])) && !std::islower(static_cast<unsigned char>(b[0])); });
            // (The man pages in the order the file in front would want them:
            // C's library calls (3, then 2) for C and C++, commands (1, 8)
            // for a shell or a Makefile, else commands; a library's own
            // sections (3ssl, 3pm) after those; names that do not start
            // with a letter, 4ccconv(1) and @TSET@(1), last. In each,
            // as the alphabet has them.)
            const std::string lang = pane_ && pane_->doc ? doc_language(*pane_->doc) : std::string();
            const bool c = lang == "c" || lang == "cpp" || lang == "cuda" || lang == "objc" || lang == "objcpp" || lang == "hip";
            const std::string_view order = c ? "321" : "18";
            auto rank = [&](const std::string& n) {
                const size_t open = n.rfind('(');
                const char section = open + 1 < n.size() ? n[open + 1] : '?';
                const size_t at = order.find(section);
                const bool own = open + 3 < n.size();  // (a library's own section, 3ssl, 3pm, 3tcl: after the plain ones)
                return (std::isalpha(static_cast<unsigned char>(n[0])) ? 0 : 100) + (own ? 10 : 0) + static_cast<int>(at == std::string_view::npos ? order.size() : at);
            };
            std::ranges::stable_sort(names, [&](const std::string& a, const std::string& b) { return rank(a) < rank(b); });
            // (The DevDocs sets' entries first, then Dash's and Zeal's
            // docsets': each set installed by choice, for this work.)
            std::vector<std::string> items;
            std::vector<std::pair<std::string, std::string>> sets;
            dev_docs().entries(&items, &sets);
            std::vector<std::pair<size_t, std::string>> docsets;
            docset_pages().entries(&items, &docsets);
            items.insert(items.end(), names.begin(), names.end());
            const bool listing = find_waiting("Documentation");
            if (items.empty()) {
                if (listing) find_close(false);
                notify("No man pages" + where, 1);
                continue;
            }
            if (!listing) continue;  // (the list was closed meanwhile: not opened again)
            if (docs_choice_) *docs_choice_ = DocsChoice{std::move(names), std::move(sets), std::move(docsets)};
            find_set_items(std::move(items));
            continue;
        }
        if (j->what == "documentation" && find_waiting("Documentation")) find_close(false);  // (the pages could not be listed: the list waiting for them goes)
        const std::string no = "No " + j->what + " for " + j->title + where;
        if (!j->why.empty()) notify(no + ": " + j->why, 1);
        else if (j->kind == "md" && j->text.find_first_not_of(" \n") != std::string::npos) docs_open(j->title, j->text);
        else if (j->kind == "text" && j->text.find_first_not_of(" \n") != std::string::npos) docs_open(j->title, docs_man_text(j->text));
        else if (j->kind == "none" || j->kind.empty()) notify(no, 1);
        else notify(no + " (it said nothing)", 1);
    }
    dirty_ = true;
}

bool App::man_busy() const { return !man_jobs_.empty(); }

// gO in Markdown with no outline of a server's: its headings, each as deep as its #s.
bool App::markdown_outline() {
    Doc& d = *pane_->doc;
    const std::string lang = file_language();
    if (lang != "markdown") return false;
    std::vector<LspSymbol> list;
    const Buffer& b = d.ed.buf;
    bool fence = false;
    for (u64 l = 0; l < b.line_count(); ++l) {
        const u64 s = b.line_start(l);
        const std::string t = b.text(s, std::min<u64>(d.ed.line_end(l) - s, 400));
        if (t.starts_with("```") || t.starts_with("~~~")) fence = !fence;
        if (fence || !t.starts_with('#')) continue;
        size_t n = 0;
        while (n < t.size() && t[n] == '#') ++n;
        if (n > 6 || n >= t.size() || t[n] != ' ') continue;
        LspSymbol y;
        y.name = t.substr(n + 1);
        y.kind = 0;  // (a heading has no kind of LSP's own)
        y.depth = static_cast<u32>(n - 1);
        y.line = static_cast<u32>(l);
        y.offset = s + n + 1;
        list.push_back(std::move(y));
    }
    if (list.empty()) return (outline_dock_ask_ ? outline_show({}, ~0ull) : notify("No headings here")), true;
    outline_show(std::move(list), ~0ull);
    return true;
}

}  // namespace blit
