#include "htmldoc.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <vector>

#include "strutil.hpp"

#include "lexbor/dom/interfaces/character_data.h"
#include "lexbor/dom/interfaces/element.h"
#include "lexbor/html/html.h"

namespace blit {

namespace {

using Node = lxb_dom_node_t;

std::string_view name_of(Node* n) {
    if (n->type != LXB_DOM_NODE_TYPE_ELEMENT) return {};
    size_t len = 0;
    const lxb_char_t* s = lxb_dom_element_local_name(lxb_dom_interface_element(n), &len);
    return s ? std::string_view(reinterpret_cast<const char*>(s), len) : std::string_view();
}

std::string_view attr(Node* n, std::string_view key) {
    if (n->type != LXB_DOM_NODE_TYPE_ELEMENT) return {};
    size_t len = 0;
    const lxb_char_t* v = lxb_dom_element_get_attribute(lxb_dom_interface_element(n), reinterpret_cast<const lxb_char_t*>(key.data()), key.size(), &len);
    return v ? std::string_view(reinterpret_cast<const char*>(v), len) : std::string_view();
}

bool has_class(Node* n, std::string_view cls) {
    const std::string_view c = attr(n, "class");
    for (size_t at = 0; at < c.size();) {
        while (at < c.size() && std::isspace(static_cast<unsigned char>(c[at]))) ++at;
        size_t e = at;
        while (e < c.size() && !std::isspace(static_cast<unsigned char>(c[e]))) ++e;
        if (c.substr(at, e - at) == cls) return true;
        at = e;
    }
    return false;
}

std::string_view text_of(Node* n) {
    if (n->type != LXB_DOM_NODE_TYPE_TEXT) return {};
    const lxb_dom_character_data_t* cd = lxb_dom_interface_character_data(n);
    return std::string_view(reinterpret_cast<const char*>(cd->data.data), cd->data.length);
}

// All the text under a node, as it is (a <pre>'s).
// Each node under `top` (and it), in the page's order, with no stack: a
// page nested 100,000 deep is walked as one that is not (a walk that
// called itself ran out of stack, and blit with it). `fn` false: not into
// that node's children.
template <class Fn>
void each_node(Node* top, Fn&& fn) {
    for (Node* n = top; n;) {
        if (fn(n) && n->first_child) {
            n = n->first_child;
            continue;
        }
        while (n != top && !n->next) n = n->parent;
        if (n == top) break;
        n = n->next;
    }
}

void raw_text(Node* n, std::string* out) {
    each_node(n, [&](Node* at) {
        if (at->type == LXB_DOM_NODE_TYPE_TEXT) out->append(text_of(at));
        else if (name_of(at) == "br") *out += '\n';
        return true;
    });
}

// Text as a name for what it is of: on one line, one space between words.
std::string on_one_line(std::string_view s) {
    std::string out;
    for (const std::string_view w : str_words(s, kIsSpace)) out += (out.empty() ? "" : " ") + std::string(w);
    return out;
}

// Left out: what is not the page's text. (`copied`: of what was selected and
// copied, only what cannot be read; the rest was chosen.)
bool chrome(Node* n, bool copied = false) {
    static constexpr std::string_view kSkip[] = {"script", "style", "noscript", "template", "button", "svg", "iframe", "select", "input", "textarea", "head", "object", "canvas"};
    static constexpr std::string_view kAround[] = {"nav", "header", "footer", "aside", "form"};
    const std::string_view name = name_of(n);
    if (std::ranges::find(kSkip, name) != std::end(kSkip)) return true;
    if (!copied && std::ranges::find(kAround, name) != std::end(kAround)) return true;
    if (n->type != LXB_DOM_NODE_TYPE_ELEMENT) return false;
    if (lxb_dom_element_has_attribute(lxb_dom_interface_element(n), reinterpret_cast<const lxb_char_t*>("hidden"), 6)) return true;
    if (attr(n, "aria-hidden") == "true" || (!copied && attr(n, "role") == "navigation")) return true;
    std::string style(attr(n, "style"));
    std::erase(style, ' ');
    if (style.find("display:none") != std::string::npos) return true;
    for (const std::string_view c : {"headerlink", "sphinxsidebar", "related", "mw-editsection", "noprint", "navbox", "editsection", "t-navbar", "skip-link"})
        if (has_class(n, c)) return true;
    return false;
}

// The page's main part, where it marks one.
Node* main_part(Node* root) {
    Node* best = nullptr;
    int best_rank = 99;
    each_node(root, [&](Node* n) {
        if (n->type == LXB_DOM_NODE_TYPE_ELEMENT) {
            int rank = 99;
            const std::string_view name = name_of(n), id = attr(n, "id");
            if (name == "main" || attr(n, "role") == "main") rank = 0;
            else if (id == "mw-content-text") rank = 1;
            else if (name == "article") rank = 2;
            else if (name == "div" && (has_class(n, "body") || has_class(n, "contents") || id == "content" || has_class(n, "document"))) rank = 3;
            if (rank < best_rank) best = n, best_rank = rank;
        }
        return true;
    });
    return best;
}

// How deep the writer goes into the page's elements: what is deeper is
// left out (no page that reads is nested this deep; one that is would run
// the stack out).
constexpr int kMostDepth = 200;

struct Writer {
    std::string base;
    bool copied = false;       // (html_copied's: what chrome() leaves out)
    std::string out;
    int depth = 0;             // (how deep in the page's elements this writer, and those that wrote what it is in, are)
    int list = 0;            // how deep in lists
    bool inline_only = false;  // (in a table's cell, a list's item, a heading: no blank lines)
    std::vector<int> numbers;  // each open list's next number (0: bullets)

    bool at_line_start() const { return out.empty() || out.back() == '\n'; }
    void trim_spaces() {
        while (!out.empty() && out.back() == ' ') out.pop_back();
    }
    void block() {
        if (inline_only) {
            if (!out.empty() && out.back() != ' ') out += ' ';
            return;
        }
        trim_spaces();
        if (out.empty()) return;
        while (!out.ends_with("\n\n")) out += '\n';
    }
    void newline() {
        trim_spaces();
        if (inline_only) {
            if (!out.empty() && out.back() != ' ') out += ' ';
            return;
        }
        out += '\n';
    }
    void text(std::string_view t) {
        for (const char c : t) {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!out.empty() && out.back() != ' ' && out.back() != '\n') out += ' ';
            } else {
                if (c == '*' || c == '_' || c == '\\' || c == '<') out += '\\';  // (the text's own, not Markdown's emphasis or a tag)
                out += c;
            }
        }
    }
    // A node's inline text, written on its own (a link's, a cell's): Markdown,
    // which goes into `out` as it is (text() would escape it again).
    std::string inline_of(Node* n) {
        Writer w;
        w.base = base;
        w.copied = copied;
        w.depth = depth;
        w.inline_only = true;
        w.children(n);
        std::string s = w.out;
        while (!s.empty() && s.back() == ' ') s.pop_back();
        while (!s.empty() && s.front() == ' ') s.erase(0, 1);
        return s;
    }
    void children(Node* n) {
        for (Node* c = n->first_child; c; c = c->next) node(c);
    }
    void node(Node* n) {
        if (n->type == LXB_DOM_NODE_TYPE_TEXT) return text(text_of(n));
        if (n->type != LXB_DOM_NODE_TYPE_ELEMENT || chrome(n, copied) || depth >= kMostDepth) return;
        ++depth;
        element(n);
        --depth;
    }
    void element(Node* n) {
        const std::string_view name = name_of(n);
        if (name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6') {
            const std::string t = inline_of(n);
            if (t.empty()) return;
            if (inline_only) {
                block();
                out += t + " ";
                return;
            }
            block();
            out += std::string(static_cast<size_t>(name[1] - '0'), '#') + " " + t;
            block();
            return;
        }
        if (name == "br") return newline();
        if (name == "hr") {
            if (inline_only) return;
            block();
            out += "---";
            block();
            return;
        }
        if (name == "pre") {
            std::string code;
            raw_text(n, &code);
            while (!code.empty() && code.back() == '\n') code.pop_back();
            while (!code.empty() && code.front() == '\n') code.erase(0, 1);
            if (inline_only) return text(code);
            // (its language: the page's class on it or on the block around it, "highlight-python", "language-cpp", "lang-c")
            std::string lang;
            for (Node* at = n; at && lang.empty() && at->type == LXB_DOM_NODE_TYPE_ELEMENT; at = at->parent) {
                const std::string_view c = attr(at, "class");
                for (const std::string_view pre : {"highlight-", "language-", "lang-", "source-"})
                    if (const size_t p = c.find(pre); p != std::string_view::npos) {
                        size_t e = p + pre.size();
                        while (e < c.size() && !std::isspace(static_cast<unsigned char>(c[e]))) ++e;
                        lang = std::string(c.substr(p + pre.size(), e - p - pre.size()));
                        break;
                    }
            }
            if (lang == "default" || lang == "none" || lang == "text") lang.clear();
            block();
            out += "```" + lang + "\n" + code + "\n```";
            block();
            return;
        }
        if (name == "code" || name == "kbd" || name == "samp" || name == "tt") {
            std::string code;
            raw_text(n, &code);
            std::ranges::replace(code, '\n', ' ');
            if (code.find_first_not_of(' ') == std::string::npos) return;
            if (!out.empty() && out.back() != ' ' && out.back() != '\n' && out.back() != '(' && out.back() != '[') out += "";
            out += "`" + code + "`";
            return;
        }
        if (name == "a") {
            const std::string t = inline_of(n);
            const std::string_view href = attr(n, "href");
            if (t.empty()) return;
            if (href.empty() || href.starts_with("javascript:")) {
                out += t;
                return;
            }
            out += "[" + t + "](" + link_address(url_join(base, href)) + ")";
            return;
        }
        if (name == "em" || name == "i" || name == "cite" || name == "var") {
            const std::string t = inline_of(n);
            if (!t.empty()) out += "*" + t + "*";
            return;
        }
        if (name == "b" && attr(n, "style").find("font-weight:normal") != std::string_view::npos) return children(n);  // (what Google Docs puts around all it copies)
        if (name == "strong" || name == "b") {
            const std::string t = inline_of(n);
            if (!t.empty()) out += "**" + t + "**";
            return;
        }
        if (name == "img") {
            if (const std::string_view alt = attr(n, "alt"); !alt.empty()) text("[" + std::string(alt) + "]");
            return;
        }
        if (name == "ul" || name == "ol" || name == "menu") {
            if (inline_only) return children(n);
            block();
            numbers.push_back(name == "ol" ? 1 : 0);
            ++list;
            for (Node* c = n->first_child; c; c = c->next) {
                if (name_of(c) != "li") {
                    if (c->type == LXB_DOM_NODE_TYPE_ELEMENT) node(c);
                    continue;
                }
                trim_spaces();
                if (!at_line_start()) out += '\n';
                out += std::string(static_cast<size_t>(2 * (list - 1)), ' ');
                out += numbers.back() ? std::to_string(numbers.back()++) + ". " : std::string("- ");
                // (an item's text on its line; a list in it under it)
                for (Node* in = c->first_child; in; in = in->next) {
                    const std::string_view inner = name_of(in);
                    if (inner == "ul" || inner == "ol") {
                        node(in);
                    } else {
                        const bool was = inline_only;
                        inline_only = true;
                        node(in);
                        inline_only = was;
                    }
                }
                trim_spaces();
            }
            --list;
            numbers.pop_back();
            block();
            return;
        }
        if (name == "table") return table(n);
        if (name == "blockquote") {
            if (inline_only) return children(n);
            Writer w;
            w.base = base;
            w.copied = copied;
            w.depth = depth;
            w.children(n);
            std::string q = w.out;
            while (!q.empty() && q.back() == '\n') q.pop_back();
            block();
            for (size_t at = 0; at <= q.size();) {
                size_t nl = q.find('\n', at);
                if (nl == std::string::npos) nl = q.size();
                out += "> " + q.substr(at, nl - at) + "\n";
                at = nl + 1;
            }
            block();
            return;
        }
        if (name == "dt") {
            const std::string t = inline_of(n);
            if (t.empty()) return;
            block();
            out += t.starts_with('`') ? t : "**" + t + "**";
            block();
            return;
        }
        if (name == "dd") {
            trim_spaces();
            if (!at_line_start()) out += '\n';
            Writer w;
            w.base = base;
            w.copied = copied;
            w.depth = depth;
            w.children(n);
            std::string d = w.out;
            while (!d.empty() && d.back() == '\n') d.pop_back();
            while (!d.empty() && d.front() == '\n') d.erase(0, 1);
            out += d;
            block();
            return;
        }
        static constexpr std::string_view kBlocks[] = {"p", "div", "section", "article", "main", "figure", "figcaption", "center", "dl", "address",
                                                       "details", "summary", "body", "html", "caption", "header", "footer", "nav", "aside", "form"};
        const bool is_block = std::ranges::find(kBlocks, name) != std::end(kBlocks);
        if (is_block) block();
        children(n);
        if (is_block) block();
    }
    void table(Node* n) {
        std::vector<std::vector<std::string>> rows;
        bool head = false;
        std::function<void(Node*, int)> walk = [&](Node* at, int deep) {
            if (deep > 8) return;  // (a table's bodies in bodies: a few, no more)
            for (Node* c = at->first_child; c; c = c->next) {
                const std::string_view name = name_of(c);
                if (name == "tr") {
                    std::vector<std::string> row;
                    for (Node* cell = c->first_child; cell; cell = cell->next) {
                        const std::string_view cn = name_of(cell);
                        if (cn != "td" && cn != "th") continue;
                        if (cn == "th" && rows.empty()) head = true;
                        row.push_back(inline_of(cell));
                    }
                    if (!row.empty()) rows.push_back(std::move(row));
                } else if (name == "thead" || name == "tbody" || name == "tfoot") {
                    if (name == "thead") head = true;
                    walk(c, deep + 1);
                }
            }
        };
        walk(n, 0);
        if (rows.empty()) return;
        // (cells one after another, as text)
        auto beside = [&](const std::vector<std::string>& r) {
            for (const std::string& c : r)
                if (!c.empty()) out += c + " ";
        };
        if (inline_only) {
            block();
            for (const auto& r : rows) beside(r);
            return;
        }
        size_t cols = 0;
        for (const auto& r : rows) cols = std::max(cols, r.size());
        // (a table of one column, or of one row, as a layout: its text)
        if (cols == 1 || rows.size() == 1) {
            block();
            for (const auto& r : rows) {
                beside(r);
                newline();
            }
            block();
            return;
        }
        block();
        auto line = [&](const std::vector<std::string>& r) {
            out += "|";
            for (size_t k = 0; k < cols; ++k) {
                out += ' ';
                for (const char ch : k < r.size() ? r[k] : std::string()) out += ch == '|' ? "\\|" : std::string(1, ch);
                out += " |";
            }
            out += "\n";
        };
        size_t first = 0;
        if (head) {
            line(rows[0]);
            first = 1;
        } else {
            line(std::vector<std::string>(cols));
        }
        out += "|";
        for (size_t k = 0; k < cols; ++k) out += " --- |";
        out += "\n";
        for (size_t i = first; i < rows.size(); ++i) line(rows[i]);
        block();
    }
};

// Blank lines no more than one at a time, spaces at the ends of lines off.
std::string tidied(const std::string& out) {
    std::string tidy;
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string::npos) nl = out.size();
        std::string l = out.substr(at, nl - at);
        while (!l.empty() && l.back() == ' ') l.pop_back();
        at = nl + 1;
        if (l.empty() && (tidy.empty() || tidy.ends_with("\n\n"))) continue;
        tidy += l + "\n";
    }
    while (tidy.ends_with("\n\n")) tidy.pop_back();
    return tidy;
}

}  // namespace

std::string link_address(std::string url) {
    int depth = 0;
    bool pairs = true;
    for (const char c : url) {
        if (c == '(') ++depth;
        else if (c == ')' && depth-- == 0) pairs = false;
    }
    if (pairs && depth == 0) return url;
    std::string out;
    for (const char c : url) {
        if (c == '(') out += "%28";
        else if (c == ')') out += "%29";
        else out += c;
    }
    return out;
}

std::string url_join(const std::string& base, std::string_view href) {
    std::string h(href);
    while (!h.empty() && std::isspace(static_cast<unsigned char>(h.back()))) h.pop_back();
    while (!h.empty() && std::isspace(static_cast<unsigned char>(h.front()))) h.erase(0, 1);
    // (a scheme: whole already)
    if (const size_t colon = h.find(':'); colon != std::string::npos && colon > 0 &&
                                          std::all_of(h.begin(), h.begin() + static_cast<std::ptrdiff_t>(colon), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '-' || c == '.'; }))
        return h;
    const size_t scheme = base.find("://");
    if (scheme == std::string::npos) return h;
    if (h.starts_with("//")) return base.substr(0, scheme + 1) + h;
    const std::string page = base.substr(0, base.find('#'));
    const size_t path_at = page.find_first_of("/?", scheme + 3);  // (where what comes after the host starts: its path, or a query with none)
    const std::string origin = page.substr(0, path_at);
    if (h.starts_with('#')) return page + h;
    if (h.empty()) return page;
    std::string path;
    if (h.starts_with('/')) {
        path = h;
    } else {
        std::string dir = path_at == std::string::npos || page[path_at] == '?' ? std::string("/") : page.substr(path_at);
        if (const size_t q = dir.find('?'); q != std::string::npos) dir.resize(q);
        dir.resize(dir.rfind('/') + 1);
        path = dir + h;
    }
    // (./ and ../ taken out)
    std::string tail;
    if (const size_t q = path.find_first_of("?#"); q != std::string::npos) tail = path.substr(q), path.resize(q);
    std::vector<std::string> parts;
    for (size_t at = 1; at <= path.size();) {
        size_t e = path.find('/', at);
        if (e == std::string::npos) e = path.size();
        const std::string part = path.substr(at, e - at);
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (part != "." && !(part.empty() && e < path.size())) {
            parts.push_back(part);
        }
        at = e + 1;
    }
    std::string out = origin;
    for (const std::string& p : parts) out += "/" + p;
    if (path.ends_with('/') && !out.ends_with('/')) out += '/';
    return out + tail;
}

HtmlDoc html_read(std::string_view html, const std::string& url) {
    HtmlDoc doc;
    lxb_html_document_t* d = lxb_html_document_create();
    if (!d) return doc;
    if (lxb_html_document_parse(d, reinterpret_cast<const lxb_char_t*>(html.data()), html.size()) != LXB_STATUS_OK) {
        lxb_html_document_destroy(d);
        return doc;
    }
    Node* root = lxb_dom_interface_node(d);
    // Its title.
    Node* title = nullptr;
    each_node(root, [&](Node* n) {
        if (!title && name_of(n) == "title") title = n;
        return !title;
    });
    if (Node* t = title) {
        std::string s;
        raw_text(t, &s);
        doc.title = on_one_line(s);
    }
    Node* body = lxb_dom_interface_node(lxb_html_document_body_element(d));
    Node* start = main_part(root);
    Writer w;
    w.base = url;
    w.node(start ? start : body ? body : root);
    doc.markdown = tidied(w.out);
    if (doc.title.empty())  // (its first heading that says anything)
        each_node(start ? start : body ? body : root, [&](Node* n) {
            if (!doc.title.empty() || chrome(n)) return false;
            const std::string_view name = name_of(n);
            if (name.size() != 2 || name[0] != 'h' || name[1] < '1' || name[1] > '6') return true;
            std::string s;
            each_node(n, [&](Node* at) {
                if (chrome(at)) return false;
                s += text_of(at);
                if (name_of(at) == "br") s += ' ';
                return true;
            });
            doc.title = on_one_line(s);
            return false;
        });
    lxb_html_document_destroy(d);
    return doc;
}

std::string html_copied(std::string_view html) {
    lxb_html_document_t* d = lxb_html_document_create();
    if (!d) return {};
    std::string out;
    if (lxb_html_document_parse(d, reinterpret_cast<const lxb_char_t*>(html.data()), html.size()) == LXB_STATUS_OK) {
        Writer w;
        w.copied = true;
        if (lxb_html_body_element_t* const body = lxb_html_document_body_element(d)) w.node(lxb_dom_interface_node(body));
        out = tidied(w.out);
        while (out.ends_with('\n')) out.pop_back();
    }
    lxb_html_document_destroy(d);
    return out;
}

}  // namespace blit
