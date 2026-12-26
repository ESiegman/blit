// Markdown as a page of HTML (dochtml.hpp).
#include "dochtml.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <utility>

#include "base64.hpp"
#include "celloutput.hpp"
#include "citations.hpp"
#include "diagram.hpp"
#include "diagramlang.hpp"
#include "diagramsave.hpp"
#include "docink.hpp"
#include "docpdf.hpp"
#include "entities.hpp"
#include "exportprofile.hpp"
#include "mathdraw.hpp"
#include "mdparse.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr float kWide = 720;  // the text's width, and a diagram's room (pixels)

constexpr std::string_view kStyle = R"(:root{color-scheme:light}
body{margin:0;background:#fff;color:#1f2328;font:16px/1.6 FAMILY;overflow-wrap:break-word}
main,body>header,body>footer{box-sizing:border-box;max-width:768px;margin:0 auto;padding:0 24px}
main{padding-top:32px;padding-bottom:48px}
body>header,body>footer{display:flex;justify-content:space-between;gap:16px;color:#636c76;font-size:13px;padding-top:16px;padding-bottom:16px}
h1,h2,h3,h4,h5,h6{line-height:1.28;margin:1.5em 0 .6em;color:#0f1720}
h1{font-size:1.8em;border-bottom:1.5px solid #cbd0d6;padding-bottom:.2em}
h2{font-size:1.42em;border-bottom:1px solid #cbd0d6;padding-bottom:.2em}
h3{font-size:1.2em}h4{font-size:1.05em}h5,h6{font-size:1em}h6{color:#636c76}
.title{text-align:center;margin-bottom:2.2em}.title h1{border:0;margin:0 0 .3em}.title p{margin:.2em;color:#636c76}
a{color:#0b57a4;text-decoration:none}a:hover{text-decoration:underline}
p,ul,ol,dl,table,pre,blockquote,figure,.callout,.output{margin:.8em 0}
ul,ol{padding-left:1.7em}li>ul,li>ol{margin:.15em 0}li.task{list-style:none}li.task>input{margin:0 .5em 0 -1.4em}li.done{color:#636c76}
dt{font-weight:600}dd{margin:.2em 0 .2em 1.6em}
code{font:.88em/1.5 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;background:#f3f4f6;border-radius:4px;padding:.12em .3em}
pre{background:#f3f4f6;border-radius:6px;padding:12px 14px;overflow-x:auto}pre code{background:none;padding:0}
blockquote{border-left:3px solid #cbd0d6;padding:0 0 0 14px;color:#47525d}
.callout{border-left:4px solid;padding:2px 0 2px 14px}.callout>.name{font-weight:600;margin:.2em 0}
.callout>:not(.name){color:#1f2328}
.output,.embed{border-left:2px solid #cbd0d6;padding-left:14px}.stale{color:#636c76}img.stale{opacity:.45}
table{border-collapse:collapse;display:block;max-width:100%;overflow-x:auto}
th,td{border:1px solid #cbd0d6;padding:5px 11px;vertical-align:top}th{background:#ebeef2}
hr{border:0;border-top:1px solid #cbd0d6;margin:1.6em 0}
img{max-width:100%;height:auto}.alone,.diagram,.math{text-align:center}.diagram svg{max-width:100%;height:auto}.math{overflow-x:auto}
.diagram figcaption{color:#636c76;font-size:.9em}
svg.tex{overflow:visible}
kbd{border:1px solid #cbd0d6;border-radius:4px;padding:0 .3em;font-size:.88em}mark{background:#fff1a8}sup,sub{line-height:0;font-size:.72em}
.centre{text-align:center}.refs{padding-left:20px;text-indent:-20px}
.notes{border-top:1px solid #cbd0d6;margin-top:2.4em;font-size:.92em}.contents ul{list-style:none;padding-left:1.2em}.contents>ul{padding-left:0}
@page{margin:2cm}@media print{main,body>header,body>footer{max-width:none;padding-left:0;padding-right:0}pre,table{white-space:pre-wrap;overflow:visible}h1,h2,h3,h4{break-after:avoid}pre,.diagram,img{break-inside:avoid}}
)";

std::string html(std::string_view s) {
    std::string out = entities_written(s);
    std::erase_if(out, [](char c) { return static_cast<u8>(c) < 0x20 && c != '\n' && c != '\t'; });  // (no HTML has them)
    return out;
}

std::string hex_of(u8 ink) {
    char s[8];
    std::snprintf(s, sizeof s, "#%06x", static_cast<unsigned>(paper_ink(ink)));
    return s;
}

std::string number(float v) {
    char s[32];
    std::snprintf(s, sizeof s, "%.3f", static_cast<double>(v));
    std::string out = s;
    while (out.ends_with('0')) out.pop_back();
    if (out.ends_with('.')) out.pop_back();
    return out;
}

// Whether an address may be a link: relative, or of a kind that opens a page or a letter.
bool safe_link(std::string_view to) {
    std::string t;
    for (const char c : to)
        if (static_cast<u8>(c) > 0x20) t += c;  // (a browser looks past these)
    const size_t colon = t.find(':'), other = t.find_first_of("/?#");
    if (colon == std::string::npos || (other != std::string::npos && other < colon)) return true;
    const std::string scheme = str_lower(t.substr(0, colon));
    for (const char* ok : {"http", "https", "mailto", "tel", "ftp", "sftp", "doi"})
        if (scheme == ok) return true;
    return false;
}

class Writer {
public:
    Writer(const DocHtmlLook& look, DocHtmlMade* out) : look_(look), out_(*out) {}

    bool write(std::string_view text) {
        refs_.scripts_apart = true;
        const FrontMatter front = front_matter(text);
        const auto said = [&](std::string_view key) {
            std::string v;
            if (const auto it = front.find(key); it != front.end())
                for (const std::string& one : it->second) v += (v.empty() ? "" : ", ") + one;
            return v;
        };
        const std::string title = said("title");
        if (look_.title && !title.empty()) {
            body_ += "<header class=\"title\"><h1>" + html(title) + "</h1>";
            for (const char* key : {"author", "date"})
                if (const std::string v = said(key); !v.empty()) body_ += "<p>" + html(v) + "</p>";
            body_ += "</header>\n";
        }
        const std::vector<MdBlock> all = md_blocks(text, refs_);
        blocks(all, false);
        std::vector<const MdBlock*> notes;
        md_notes(all, notes);
        footnotes(notes);
        if (look_.stop.stop_requested()) return false;
        for (const std::string& l : wanted_)
            if (!places_.contains(l)) wrong("a link to #" + l + ", which is not in it");
        page(title.empty() ? look_.name : title);
        return true;
    }

    bool write(const std::vector<DocHtmlPart>& parts) {
        dashed_ = true;
        for (size_t k = 0; k < parts.size(); ++k) {
            if (look_.stop.stop_requested()) return false;
            if (!parts[k].raw.empty()) {
                body_ += parts[k].raw;
                continue;
            }
            refs_ = {};
            refs_.scripts_apart = true;
            part_ = &parts[k], notes_at_ = "c" + std::to_string(k) + "-";
            const std::vector<MdBlock> all = md_blocks(parts[k].text, refs_);
            blocks(all, false);
            std::vector<const MdBlock*> notes;
            md_notes(all, notes);
            footnotes(notes);
        }
        part_ = nullptr;
        if (look_.stop.stop_requested()) return false;
        for (const std::string& l : wanted_)
            if (!places_.contains(l)) wrong("a link to #" + l + ", which is not in it");
        page(look_.name);
        return true;
    }

private:
    void wrong(std::string what) {
        if (std::ranges::find(out_.wrong, what) == out_.wrong.end()) out_.wrong.push_back(std::move(what));
    }

    // ------------------------------------------------ the page

    static std::string edge(const char* tag, const std::string& said) {
        std::string out;
        bool any = false;
        for (const std::string& part : doc_edge(said)) {
            const bool numbered = part.contains("{{page");  // (a web page has none)
            any = any || (!numbered && !part.empty());
            out += "<span>" + (numbered ? std::string() : html(part)) + "</span>";
        }
        return any ? std::string("<") + tag + ">" + out + "</" + tag + ">\n" : std::string();
    }

    void page(const std::string& title) {
        std::string style(kStyle);
        std::string family;
        for (const char c : look_.family)
            if (static_cast<u8>(c) >= 0x20 && !std::string_view("\"\\<>{};").contains(c)) family += c;
        style.replace(style.find("FAMILY"), 6, (family.empty() ? std::string() : "\"" + family + "\",") + "system-ui,-apple-system,\"Segoe UI\",Roboto,\"Helvetica Neue\",Arial,sans-serif");
        if (str_lower(look_.css).contains("</style")) wrong("the template's style is left out: it has </style in it");
        else style += look_.css;
        const std::string mark = std::string(kDocHtmlMark) + "\n";
        if (look_.page.empty()) {
            out_.bytes = "<!DOCTYPE html>\n" + mark + "<html>\n<head>\n<meta charset=\"utf-8\">\n<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<meta name=\"generator\" content=\"blit\">\n<title>" + html(title) + "</title>\n<style>\n" + style + "</style>\n</head>\n<body>\n" +
                         edge("header", look_.header) + "<main>\n" + body_ + "</main>\n" + edge("footer", look_.footer) + "</body>\n</html>\n";
            return;
        }
        std::map<std::string, std::string, std::less<>> values;
        for (const auto& [k, v] : look_.values) values[k] = html(v);
        values["title"] = html(title), values["style"] = style, values["contents"] = contents(), values["body"] = body_;
        std::vector<std::string> unknown;
        std::string all = look_.page;
        if (std::vector<std::string> not_there; export_fill(all, {}, &not_there), std::ranges::find(not_there, std::string("body")) == not_there.end()) {
            const size_t end = str_lower(all).rfind("</body");
            all.insert(end == std::string::npos ? all.size() : end, "{{body}}");
        }
        all = export_fill(all, values, &unknown);
        for (const std::string& u : unknown) wrong("the template asks for {{" + u + "}}, which the document does not say");
        size_t at = all.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
        if (at == std::string::npos || str_lower(all.substr(at, 9)) != "<!doctype") at = 0;
        else at = all.find('>', at) == std::string::npos ? 0 : all.find('>', at) + 1;
        out_.bytes = all.substr(0, at) + (at ? "\n" : "") + mark + all.substr(at);
    }

    struct Heading {
        int level;
        std::string title, name;
    };
    std::string contents() const {
        std::string out = "<nav class=\"contents\">\n";
        int least = 6, deep = 0;
        for (const Heading& h : headings_) least = std::min(least, h.level);
        for (const Heading& h : headings_) {
            const int want = h.level - least + 1;
            if (want > 3) continue;
            if (want <= deep) out += "</li>";
            for (; deep > want; --deep) out += "</ul></li>";
            for (; deep < want; ++deep) out += deep + 1 < want ? "<ul><li>" : "<ul>";
            out += "\n<li><a href=\"#" + html(h.name) + "\">" + html(h.title) + "</a>";
        }
        for (; deep > 0; --deep) out += "</li></ul>";
        return out + "\n</nav>\n";
    }

    // ------------------------------------------------ text

    std::string id(const std::string& name) {
        return places_.insert(name).second ? " id=\"" + html(name) + "\"" : std::string();
    }

    std::string inline_of(std::string_view text) {
        std::vector<MdSpan> spans;
        md_inline(text, {}, refs_, spans);
        return spans_html(spans);
    }

    std::string spans_html(const std::vector<MdSpan>& spans) {
        std::string out;
        for (const MdSpan& s : spans) {
            if (!s.id.empty()) out += "<a" + id(s.id) + "></a>";
            if (s.brk) {
                out += "<br>\n";
                continue;
            }
            std::string in, link = s.link, on_link;
            if (!s.image.empty()) {
                if (link == s.image) link.clear();  // (the preview's: a click opens it)
                in = picture(s);
            } else if (!s.tex.empty()) {
                in = math(s.tex, false, s.text);
            } else {
                in = html(s.text);
                if (in.empty()) continue;
                if (s.tone == kMdCodeTone) in = "<code>" + in + "</code>";
                if (s.tone == kMdMarkTone) in = "<mark>" + in + "</mark>";
                if (s.style & kMdBold) in = "<strong>" + in + "</strong>";
                if (s.style & kMdItalic) in = "<em>" + in + "</em>";
                if (s.style & kMdStrike) in = "<s>" + in + "</s>";
                if (s.style & kMdUnderline) in = "<u>" + in + "</u>";
                if (s.raise) in = (s.raise > 0 ? "<sup>" : "<sub>") + in + (s.raise > 0 ? "</sup>" : "</sub>");
            }
            if (link.starts_with("#fn-")) {  // (a footnote goes back to its first mark)
                on_link = id("fnref-" + notes_at_ + link.substr(4));
                link.insert(4, notes_at_);
            }
            if (!link.empty() && link[0] == '#') wanted_.insert(link.substr(1));
            if (!link.empty() && !safe_link(link)) {
                wrong("the link to " + link.substr(0, 60) + " is written as text");
                link.clear();
            }
            out += link.empty() ? in : "<a href=\"" + html(link) + "\"" + on_link + ">" + in + "</a>";
        }
        return out;
    }

    std::string picture(const MdSpan& s) {
        std::string alt = s.text;
        if (alt.starts_with("\xE2\x96\xA3 ")) alt.erase(0, 4);
        std::string own, kind;
        const bool kept = part_ && part_->picture && part_->picture(s.image, &own, &kind) && !own.empty();
        auto [it, fresh] = pictures_.try_emplace((kept ? notes_at_ : std::string()) + s.image);
        if (kept && fresh) it->second = "data:" + html(kind) + ";base64," + to_base64(own), fresh = false;
        if (fresh && look_.picture && !look_.stop.stop_requested()) {
            std::string bytes, mime;
            if (look_.picture(s.image, &bytes, &mime) && !bytes.empty()) it->second = "data:" + mime + ";base64," + to_base64(bytes);
        }
        if (it->second.empty()) {
            wrong("the picture " + s.image + " could not be read");
            return "<span class=\"stale\">" + html(alt.empty() ? s.image : alt) + "</span>";
        }
        std::string out = "<img src=\"" + it->second + "\" alt=\"" + html(alt) + "\"";
        if (s.image_w) out += " width=\"" + std::to_string(s.image_w) + "\"";
        if (s.image_h) out += " height=\"" + std::to_string(s.image_h) + "\"";
        if (s.text.ends_with(kStalePicture)) out += " class=\"stale\"";
        return out + ">";
    }

    std::string math(const std::string& tex, bool display, const std::string& said) {
        MathShape shape;
        std::string why;
        if (!math_shape(tex, display, &shape, &why)) {
            wrong("the formula $" + std::string(str_trim(tex)).substr(0, 60) + "$ is written as text: " + why);
            return "<em>" + html(said) + "</em>";
        }
        const float h = shape.ascent + shape.descent;
        std::string out = "<svg class=\"tex\" role=\"img\" aria-label=\"" + html(said) + "\" xmlns=\"http://www.w3.org/2000/svg\" style=\"width:" + number(shape.width) + "em;height:" + number(h) + "em;vertical-align:" + number(-shape.descent) +
                          "em\" viewBox=\"0 " + number(-shape.ascent * 1000) + " " + number(shape.width * 1000) + " " + number(h * 1000) + "\" fill=\"currentColor\">";
        for (const MathShape::Piece& p : shape.pieces) {
            std::string ink = "currentColor", faint;
            if (p.own_colour) {
                char c[8];
                std::snprintf(c, sizeof c, "#%02x%02x%02x", static_cast<unsigned>(std::lround(std::clamp(p.rgba[0], 0.0f, 1.0f) * 255)), static_cast<unsigned>(std::lround(std::clamp(p.rgba[1], 0.0f, 1.0f) * 255)),
                              static_cast<unsigned>(std::lround(std::clamp(p.rgba[2], 0.0f, 1.0f) * 255)));
                ink = c;
                if (p.rgba[3] < 1) faint = " opacity=\"" + number(p.rgba[3]) + "\"";
            }
            if (p.rule) out += "<rect x=\"" + number(p.box[0] * 1000) + "\" y=\"" + number(p.box[1] * 1000) + "\" width=\"" + number(p.box[2] * 1000) + "\" height=\"" + number(p.box[3] * 1000) + "\" fill=\"" + ink + "\"" + faint + "/>";
            else if (p.stroke > 0) out += "<path d=\"" + svg_path(p.path, 1000) + "\" fill=\"none\" stroke=\"" + ink + "\" stroke-width=\"" + number(p.stroke * 1000) + "\"" + faint + "/>";
            else out += "<path d=\"" + svg_path(p.path, 1000) + "\" fill=\"" + ink + "\"" + faint + "/>";
        }
        return out + "</svg>";
    }

    // ------------------------------------------------ blocks

    void blocks(const std::vector<MdBlock>& all, bool tight) {
        const size_t had = open_.size(), outer = std::exchange(base_, had);
        for (const MdBlock& b : all)
            if (b.kind != MdBlock::kNote && !look_.stop.stop_requested()) block(b, tight);
        while (open_.size() > had) body_ += "</" + open_.back().second + ">\n", open_.pop_back();  // (HTML left open: to its part's end)
        base_ = outer;
    }

    void block(const MdBlock& b, bool tight) {
        switch (b.kind) {
            case MdBlock::kPara: paragraph(b, tight); break;
            case MdBlock::kHeading: heading(b.level, md_joined(b.text)); break;
            case MdBlock::kCode: code(b); break;
            case MdBlock::kQuote: quote(b); break;
            case MdBlock::kList: list(b); break;
            case MdBlock::kItem: blocks(b.kids, tight); break;
            case MdBlock::kTable: table(b); break;
            case MdBlock::kRule: body_ += "<hr>\n"; break;
            case MdBlock::kHtml: raw(b); break;
            case MdBlock::kNote: break;
            case MdBlock::kMath: {
                std::string tex;
                for (const std::string& l : b.text) tex += l + "\n";
                body_ += "<div class=\"math\">" + math(tex, true, md_math_text(tex)) + "</div>\n";
                break;
            }
            case MdBlock::kTerm:
                body_ += "<dl><dt>" + inline_of(md_joined(b.text)) + "</dt>\n";
                for (const MdBlock& k : b.kids) body_ += "<dd>", blocks(k.kids, true), body_ += "</dd>\n";
                body_ += "</dl>\n";
                break;
        }
    }

    void paragraph(const MdBlock& b, bool tight) {
        std::vector<MdSpan> spans;
        md_inline(md_joined(b.text), {}, refs_, spans);
        const auto shown = [](const MdSpan& s) { return !s.image.empty() || s.brk || s.text.find_first_not_of(" \t") != std::string::npos; };
        const bool alone = std::ranges::count_if(spans, shown) == 1 && std::ranges::any_of(spans, [](const MdSpan& s) { return !s.image.empty(); });
        const bool entry = !spans.empty() && spans[0].id.starts_with("ref-");
        const std::string in = spans_html(spans);
        if (tight && !alone && !entry) body_ += in + "\n";
        else body_ += std::string("<p") + (alone ? " class=\"alone\"" : entry ? " class=\"refs\"" : "") + ">" + in + "</p>\n";
    }

    void heading(int level, const std::string& text) {
        std::vector<MdSpan> spans;
        md_inline(text, {}, refs_, spans);
        std::string title;
        for (const MdSpan& s : spans) title += s.brk ? " " : s.text;
        if (title.empty()) return;
        const std::string name = slugs_.of(title), n = std::to_string(std::clamp(level, 1, 6));
        headings_.push_back({std::clamp(level, 1, 6), title, name});
        const std::string at = id(name);
        if (dashed_) {
            std::string other(str_trim(title));
            std::ranges::replace(other, ' ', '-');
            if (!places_.contains(other)) body_ += "<a" + id(other) + "></a>";
        }
        body_ += "<h" + n + at + ">" + spans_html(spans) + "</h" + n + ">\n";
    }

    void list(const MdBlock& b) {
        const char* const tag = b.ordered ? "ol" : "ul";
        body_ += std::string("<") + tag + (b.ordered && b.start != 1 ? " start=\"" + std::to_string(b.start) + "\"" : "") + ">\n";
        for (const MdBlock& item : b.kids) {
            if (item.task >= 0) body_ += item.task == 1 ? "<li class=\"task done\"><input type=\"checkbox\" checked disabled>" : "<li class=\"task\"><input type=\"checkbox\" disabled>";
            else body_ += "<li>";
            blocks(item.kids, !b.loose);
            body_ += "</li>\n";
        }
        body_ += std::string("</") + tag + ">\n";
    }

    void quote(const MdBlock& b) {
        CellOutput of;
        const bool output = b.level == kMdOutput && cell_output(b.info, &of);
        if (output || b.level == kMdEmbedded) {
            body_ += output ? (of.stale ? "<div class=\"output stale\">\n" : "<div class=\"output\">\n") : "<div class=\"embed\">\n";
            blocks(b.kids, false);
            body_ += "</div>\n";
            return;
        }
        MdAlert alert = md_alert(b.level);
        std::string title = alert.title ? alert.title : "";
        std::vector<MdBlock> kids = b.kids;
        if (!alert.title && md_callout(&kids, &title)) alert.ink = kMdAnsiBlue;
        if (title.empty()) body_ += "<blockquote>\n";
        else body_ += "<div class=\"callout\" style=\"color:" + hex_of(alert.ink) + "\"><p class=\"name\">" + inline_of(title) + "</p>\n";
        blocks(kids, false);
        body_ += title.empty() ? "</blockquote>\n" : "</div>\n";
    }

    void code(const MdBlock& b) {
        const std::string info = b.info.substr(0, b.info.find(' ')), kind = str_lower(info);
        if (const DiagramLanguage* language = diagram_fence(kind); language && look_.font && look_.font->ok())
            if (diagrams(b, *language, kind)) return;
        std::string all;
        for (const std::string& l : b.text) all += l + "\n";
        std::vector<u8> inks;
        CellOutput of;
        const bool output = cell_output(b.info, &of);
        if (output) {
            inks.assign(all.size(), of.stale ? kMdMuted : of.error ? kMdError : kMdCodePlain);
        } else if (kind == "diff" || kind == "patch") {
            for (const std::string& l : b.text) inks.insert(inks.end(), l.size() + 1, l.starts_with("@@") ? kMdAccent : l.starts_with('+') ? kMdAdded : l.starts_with('-') ? kMdError : kMdCodePlain);
        } else if (look_.colour && !info.empty() && (!look_.colour(info, all, &inks) || inks.size() != all.size())) {
            inks.clear();
        }
        body_ += output ? "<pre class=\"output\"><code>" : "<pre><code>";
        for (size_t i = 0; i < all.size();) {
            size_t end = i + 1;
            while (end < all.size() && (inks.empty() || inks[end] == inks[i])) ++end;
            const std::string run = html(std::string_view(all).substr(i, end - i));
            if (inks.empty() || paper_ink(inks[i]) == paper_ink(kMdCodePlain) || str_trim(run).empty()) body_ += run;
            else body_ += "<span style=\"color:" + hex_of(inks[i]) + "\">" + run + "</span>";
            i = end;
        }
        body_ += "</code></pre>\n";
    }

    bool diagrams(const MdBlock& b, const DiagramLanguage& language, const std::string& kind) {
        std::string src;
        for (const std::string& l : b.text) src += l + "\n";
        DiagramStyle st;
        st.font = look_.font, st.size = 13, st.room = kWide, st.stop = look_.stop, st.today = look_.today;
        paper_palette(&st.palette);
        bool drawn = false;
        const std::vector<DiagramSaid> all = language.read(src);
        for (const DiagramSaid& d : all) {
            Drawing made;
            std::string why = d.why;
            if (d.mermaid.empty() || diagram_make(d.mermaid, st, &made, &why) != kDiagramDrawn || made.w <= 0 || made.h <= 0) {
                wrong(kind + ": " + (d.mermaid.empty() ? why : diagram_mistake(d.mermaid, d.lines, why)));
                continue;
            }
            drawn = true;
            std::string words;  // (what is in it, for who cannot see it: its letters are shapes)
            for (const DiagramItem& it : made.items)
                if (it.kind == DiagramItem::kText) words += (words.empty() ? "" : ", ") + it.text;
            body_ += "<figure class=\"diagram\" role=\"img\" aria-label=\"" + html(words) + "\">";
            if (all.size() > 1 && !d.name.empty()) body_ += "<figcaption>" + html(d.name) + "</figcaption>";
            body_ += svg_text(made, *look_.font, st.palette) + "</figure>\n";
            for (const std::string& left : d.left_out) wrong(kind + ": " + left);
        }
        return drawn;
    }

    void table(const MdBlock& b) {
        body_ += "<table>\n";
        for (size_t r = 0; r < b.table.size(); ++r) {
            const char* const cell = r == 0 ? "th" : "td";
            body_ += r == 0 ? "<thead><tr>" : r == 1 ? "<tbody>\n<tr>" : "<tr>";
            for (size_t c = 0; c < b.align.size(); ++c)
                body_ += std::string("<") + cell + " style=\"text-align:" + (b.align[c] == 1 ? "right" : b.align[c] == 0 ? "center" : "left") + "\">" + (c < b.table[r].size() ? inline_of(b.table[r][c]) : std::string()) + "</" + cell + ">";
            body_ += r == 0 ? "</tr></thead>\n" : "</tr>\n";
        }
        body_ += b.table.size() > 1 ? "</tbody></table>\n" : "</table>\n";
    }

    // HTML in blocks: the elements that lay text out, each closed where its
    // part of the text ends, with no attribute but where it is and whether
    // it is in the middle.
    void raw(const MdBlock& b) {
        const std::string all = md_html_text(b);
        std::string text, head;
        const auto flush = [&] {
            const std::string t(str_trim(text));
            text.clear();
            if (t.empty()) return;
            if (!head.empty()) return heading(head[1] - '0', t);
            body_ += inline_of(t) + "\n";
        };
        for (size_t i = 0; i < all.size();) {
            const size_t gt = all[i] == '<' ? all.find('>', i) : std::string::npos;
            if (gt == std::string::npos) {
                text += all[i] == '\n' ? ' ' : all[i];
                ++i;
                continue;
            }
            const std::string_view tag = std::string_view(all).substr(i + 1, gt - i - 1);
            const bool closing = tag.starts_with('/');
            size_t e = closing ? 1 : 0;
            while (e < tag.size() && std::isalnum(static_cast<unsigned char>(tag[e]))) ++e;
            const std::string name = str_lower(tag.substr(closing ? 1 : 0, e - (closing ? 1 : 0)));
            static constexpr std::string_view kKept[] = {"p", "div", "center", "details", "summary", "table", "thead", "tbody", "tr", "td", "th", "ul", "ol", "li", "dl", "dt", "dd", "section", "article", "header", "footer", "figure", "figcaption", "blockquote", "pre"};
            if (name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6') {
                flush();
                head = closing ? std::string() : name;
            } else if (name == "hr") {
                flush();
                body_ += "<hr>\n";
            } else if (std::ranges::find(kKept, name) != std::end(kKept)) {
                flush();
                // (A paragraph as a <div>: it can hold what this text puts in it.)
                const std::string as = name == "p" || name == "center" || name == "header" || name == "footer" ? "div" : name;
                if (!closing) {
                    const std::string at = md_attribute(tag, "id");
                    const bool centre = name == "center" || str_lower(md_attribute(tag, "align")) == "center";
                    body_ += "<" + as + (at.empty() ? std::string() : id(at)) + (centre ? " class=\"centre\"" : "") + (name == "details" && str_lower(tag).contains(" open") ? " open" : "") + ">";
                    open_.emplace_back(name, as);
                } else if (std::ranges::find(open_.begin() + static_cast<std::ptrdiff_t>(base_), open_.end(), name, &std::pair<std::string, std::string>::first) != open_.end()) {
                    while (open_.back().first != name) body_ += "</" + open_.back().second + ">", open_.pop_back();
                    body_ += "</" + as + ">\n", open_.pop_back();
                }
            } else {
                text += all.substr(i, gt + 1 - i);
            }
            i = gt + 1;
        }
        flush();
    }

    void footnotes(const std::vector<const MdBlock*>& defs) {
        std::map<std::string, const MdBlock*> by_label;
        for (const MdBlock* b : defs) by_label.emplace(b->info, b);
        if (by_label.empty() || refs_.noted.empty()) return;
        body_ += "<section class=\"notes\">\n<ol>\n";
        for (size_t done = 0; done < refs_.noted.size(); ++done) {  // (a note's text can refer to another)
            const std::string n = std::to_string(done + 1);
            body_ += "<li" + id("fn-" + notes_at_ + n) + ">";
            if (const auto it = by_label.find(refs_.noted[done]); it != by_label.end()) blocks(it->second->kids, it->second->kids.size() == 1);
            body_ += " <a href=\"#fnref-" + notes_at_ + n + "\">\xE2\x86\xA9</a></li>\n";
        }
        body_ += "</ol>\n</section>\n";
    }

    const DocHtmlLook& look_;
    DocHtmlMade& out_;
    const DocHtmlPart* part_ = nullptr;  // (of a page in parts: the one being written)
    std::string notes_at_;               // and what its footnotes' names begin with
    bool dashed_ = false;                // headings have the names Jupyter gives them too
    MdRefs refs_;
    MdSlugs slugs_;
    std::string body_;
    std::vector<std::pair<std::string, std::string>> open_;  // HTML's own elements: as the text has them, and as they are written
    size_t base_ = 0;  // how many of those were open where this part began: not its to close
    std::vector<Heading> headings_;
    std::set<std::string> places_, wanted_;
    std::map<std::string, std::string> pictures_;  // as data: addresses ("": it could not be read)
};

}  // namespace

bool doc_html(std::string_view text, const DocHtmlLook& look, DocHtmlMade* out) {
    *out = {};
    return Writer(look, out).write(text);
}

bool doc_html_parts(const std::vector<DocHtmlPart>& parts, const DocHtmlLook& look, DocHtmlMade* out) {
    *out = {};
    return Writer(look, out).write(parts);
}

}  // namespace blit
