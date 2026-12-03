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
#include <memory>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "engine.hpp"
#include "keymap.hpp"
#include "lsp.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct DocsTab {
    struct Page {
        std::string title, text;  // (its text: Markdown, as shown)
        u64 cursor = 0;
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

// A man page's plain text (man's, or groff's) as Markdown: its sections'
// names (lines at the left edge) headings, what is under each kept as it
// is set out, in a block of its own.
std::string docs_man_text(std::string_view text) {
    std::string out, body;
    auto flush = [&] {
        while (body.ends_with("\n\n")) body.pop_back();
        if (body.find_first_not_of('\n') != std::string::npos) out += "```\n" + body.substr(body.find_first_not_of('\n')) + (body.ends_with('\n') ? "" : "\n") + "```\n\n";
        body.clear();
    };
    // (a line set across the page, its parts apart: those parts, the page's name again at its end left out)
    std::string name;  // (NAME(1), from its first line)
    auto set_across = [&name](const std::string& l) {
        std::vector<std::string> parts;
        for (size_t i = l.find_first_not_of(' '); i != std::string::npos;) {
            size_t e = l.find("  ", i);
            parts.push_back(l.substr(i, e == std::string::npos ? std::string::npos : e - i));
            i = e == std::string::npos ? e : l.find_first_not_of(' ', e);
        }
        if (name.empty() && !parts.empty()) name = parts.front();
        if (parts.size() > 1 && parts.back() == name) parts.pop_back();
        std::string o;
        for (const std::string& part : parts) o += (o.empty() ? "" : " \xC2\xB7 ") + part;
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
        if (first && clean.find_first_not_of(' ') != std::string::npos) {  // (its first line: NAME(1) ... NAME(1), the page's title)
            first = false;
            out += "# " + set_across(clean) + "\n\n";
            continue;
        }
        if (nl >= last && !clean.empty() && clean[0] != ' ' && clean.find("  ") != std::string::npos) {  // (its last line: where it is from, its date, NAME(1) again)
            flush();
            out += "*" + set_across(clean) + "*\n\n";
            break;
        }
        if (!clean.empty() && clean[0] != ' ' && clean[0] != '\t') {
            flush();
            out += "## " + clean + "\n\n";
            continue;
        }
        // (the body set in by its usual seven columns: those taken off)
        size_t cut = 0;
        while (cut < 7 && cut < clean.size() && clean[cut] == ' ') ++cut;
        body += clean.substr(cut) + "\n";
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
void App::docs_open(const std::string& title, std::string markdown) {
    Doc* d = docs_tab(true);
    DocsTab& t = *d->docs;
    if (!t.pages.empty()) {
        t.pages[t.at].cursor = d->ed.cursor();
        t.pages.resize(t.at + 1);
    }
    t.pages.push_back({title, docs_markdown(markdown), 0});
    t.at = t.pages.size() - 1;
    docs_show(*d);
    Pane* where = nullptr;
    size_t at = 0;
    if (find_doc(d->id, &where, &at)) focus_pane(where);
}

// Ctrl-O and Ctrl-I in the Docs tab: the page before, the page after.
bool App::docs_key(const SDL_KeyboardEvent& k) {
    Doc* d = pane_->doc;
    if (!d || !d->docs || !(k.mod & SDL_KMOD_CTRL) || (k.mod & (SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT))) return false;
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
    const std::string& md = lsp_.hover_markdown();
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
    auto q = [](const std::string& s) {
        std::string o = "'";
        for (char c : s) o += c == '\'' ? std::string("'\\''") : std::string(1, c);
        return o + "'";
    };
    const std::string n = q(name), s = section.empty() ? std::string("''") : q(section), w = std::to_string(cols);
    return "n=" + n + "; s=" + s + "; "
           "f=$(man -w $s \"$n\" 2>/dev/null | head -n 1); "
           "if [ -z \"$f\" ]; then for d in $(echo \"${MANPATH:-/usr/local/share/man:/usr/share/man}\" | tr ':' ' '); do "
           "for g in \"$d\"/man${s:-*}/\"$n\".${s:-*}*; do [ -f \"$g\" ] && f=$g && break 2; done; done; fi; "
           "if [ -z \"$f\" ]; then echo none; exit 0; fi; "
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
    std::string title, host, kind, text, why;
    std::jthread th;
};

// "Open a man page…" and K on name(3): the page, on the machine the file in
// front (else the working folder) is on, in the Docs tab once it has come.
void App::man_open(const std::string& spec) {
    std::string name = spec, section;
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
    job->title = name + (section.empty() ? "" : "(" + section + ")");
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
    const std::string script = man_script(name, section, cols);
    job->th = std::jthread([job, script, host](std::stop_token) {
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
        const size_t nl = out.find('\n');
        job->kind = out.substr(0, nl);
        job->text = nl == std::string::npos ? std::string() : out.substr(nl + 1);
        if (!ex.started) job->why = ex.error.empty() ? "it could not be asked" : ex.error;
        job->done = true;
        post_wake(Wake::kDocs);
    });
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
        if (!j->why.empty()) notify("No man page for " + j->title + where + ": " + j->why, 1);
        else if (j->kind == "md" && j->text.find_first_not_of(" \n") != std::string::npos) docs_open(j->title, j->text);
        else if (j->kind == "text" && j->text.find_first_not_of(" \n") != std::string::npos) docs_open(j->title, docs_man_text(j->text));
        else if (j->kind == "none" || j->kind.empty()) notify("No man page for " + j->title + where, 1);
        else notify("No man page for " + j->title + where + " (man and mandoc said nothing)", 1);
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
    if (list.empty()) return notify("No headings here"), true;
    outline_show(std::move(list), ~0ull);
    return true;
}

}  // namespace blit
