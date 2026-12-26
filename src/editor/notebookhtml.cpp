// A whole notebook as one HTML file (notebookhtml.hpp).
#include "notebookhtml.hpp"

#include <algorithm>
#include <utility>

#include "base64.hpp"
#include "entities.hpp"
#include "exportprofile.hpp"
#include "json.hpp"
#include "nbview.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kCell = "blit_cell";  // (what stands between two cells' outputs in one list)

constexpr std::string_view kStyle = R"(.cell{position:relative;margin:1em 0}.cell>pre{margin:.3em 0}
.prompt{color:#636c76;font:12px/1.6 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace}
@media(min-width:1000px){.prompt{position:absolute;left:-100px;width:88px;text-align:right;padding-top:13px}}
.gave{margin:.5em 0;overflow-x:auto}.gave>pre{background:none;padding:2px 14px;margin:0;font:.88em/1.5 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;white-space:pre-wrap}
.gave>pre.stderr{background:#fdecea}.gave>pre.error{color:#a4161a}.gave .none{color:#636c76}
.gave table{font-size:.88em;border:0}.gave td,.gave th{text-align:right}.gave img,.gave svg{max-width:100%;height:auto}
pre.raw{background:none;border:1px dashed #cbd0d6}
)";

// Code as a Markdown block of it: a fence longer than any in the code.
std::string fenced(const std::string& code, const std::string& lang) {
    size_t longest = 2, run = 0;
    for (const char c : code) {
        run = c == '`' ? run + 1 : 0;
        longest = std::max(longest, run);
    }
    const std::string fence(longest + 1, '`');
    return fence + lang + "\n" + code + "\n" + fence + "\n";
}

// A picture a Markdown cell keeps, by its name ("attachment:plot.png").
bool attached(const std::string& all, std::string_view name, std::string* bytes, std::string* mime) {
    json::Doc d;
    if (all.empty() || !d.parse(all)) return false;
    for (const json::Value kind : d.root()[name]) {
        if (!kind.key().starts_with("image/")) continue;
        std::string b64;
        if (kind.is_string()) b64 = kind.str();
        else
            for (const json::Value line : kind) b64 += line.str();
        std::erase(b64, '\n');
        *bytes = from_base64(b64), *mime = kind.key();
        return !bytes->empty();
    }
    return false;
}

// %20 and the like in a name.
std::string plain_name(std::string_view s) {
    std::string out;
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && digit(s[i + 1]) >= 0 && digit(s[i + 2]) >= 0) out += static_cast<char>(digit(s[i + 1]) * 16 + digit(s[i + 2])), i += 2;
        else out += s[i];
    }
    return out;
}

}  // namespace

bool notebook_html(const NotebookPage& page, const DocHtmlLook& look, DocHtmlMade* out) {
    std::vector<DocHtmlPart> parts;
    const auto raw = [&](std::string s) {
        parts.emplace_back();
        parts.back().raw = std::move(s);
    };
    std::string title;
    for (size_t k = 0; k < page.cells.size(); ++k) {
        const NotebookCell& c = page.cells[k];
        const bool blank = str_trim(c.source).empty();
        if (c.kind == "markdown") {
            if (blank) continue;
            if (title.empty()) title = export_first_heading(c.source);
            raw("<div class=\"cell text\">\n");
            parts.push_back({c.source, {}, {}});
            if (k < page.attachments.size() && !page.attachments[k].empty())
                parts.back().picture = [&all = page.attachments[k]](const std::string& src, std::string* bytes, std::string* mime) {
                    constexpr std::string_view kKept = "attachment:";
                    return src.starts_with(kKept) && (attached(all, std::string_view(src).substr(kKept.size()), bytes, mime) || attached(all, plain_name(std::string_view(src).substr(kKept.size())), bytes, mime));
                };
            raw("</div>\n");
            continue;
        }
        if (c.kind != "code") {
            if (!blank) raw("<div class=\"cell\"><pre class=\"raw\">" + entities_written(c.source) + "</pre></div>\n");
            continue;
        }
        const std::vector<NotebookShown> gave = c.outputs ? notebook_outputs_shown(*c.outputs, page.widgets.get(), nb_latex) : std::vector<NotebookShown>();
        if (blank && gave.empty()) continue;
        raw("<div class=\"cell code\"><div class=\"prompt\">In [" + (c.count >= 0 ? std::to_string(c.count) : std::string(" ")) + "]:</div>\n");
        if (!blank) parts.push_back({fenced(c.source, page.lang), {}, {}});
        for (const NotebookShown& g : gave) {
            raw("<div class=\"gave\">");
            if (g.markdown) parts.push_back({g.text, {}, {}});
            else raw(g.text);
            raw("</div>\n");
        }
        raw("</div>\n");
    }
    DocHtmlLook now = look;
    now.css = std::string(kStyle) + look.css;
    if (!title.empty()) now.name = title;
    return doc_html_parts(parts, now, out);
}

std::string notebook_outputs_joined(const std::vector<NotebookCell>& cells) {
    std::string out = "[";
    for (const NotebookCell& c : cells) {
        out += (out.size() > 1 ? ",{\"output_type\":\"" : "{\"output_type\":\"") + std::string(kCell) + "\"}";
        json::Doc d;
        if (!c.outputs || !d.parse(*c.outputs) || !d.root().is_array()) continue;
        for (const json::Value o : d.root()) {
            out += ",";
            json::dump(out, o);
        }
    }
    return out + "]";
}

bool notebook_outputs_parted(std::string_view joined, std::vector<NotebookCell>* cells) {
    json::Doc d;
    if (!d.parse(std::string(joined)) || !d.root().is_array()) return false;
    std::vector<std::string> lists;
    for (const json::Value o : d.root()) {
        if (o["output_type"].str() == kCell) {
            lists.emplace_back();
            continue;
        }
        if (lists.empty()) return false;
        lists.back() += lists.back().empty() ? "" : ",";
        json::dump(lists.back(), o);
    }
    if (lists.size() != cells->size()) return false;
    for (size_t k = 0; k < lists.size(); ++k)
        if (!lists[k].empty()) (*cells)[k].outputs = std::make_shared<const std::string>("[" + lists[k] + "]");
    return true;
}

}  // namespace blit
