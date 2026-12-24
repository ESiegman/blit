#include "mlx.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>

#include "archive.hpp"
#include "json.hpp"
#include "mlxedit.hpp"

namespace blit {

namespace {

bool ends_nocase(std::string_view s, std::string_view end) {
    if (s.size() < end.size()) return false;
    for (size_t i = 0; i < end.size(); ++i) {
        char c = s[s.size() - end.size() + i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != end[i]) return false;
    }
    return true;
}

void utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x110000) {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Text between tags, its entities read (the five, and &#N; &#xN;).
void unescape_into(std::string& out, std::string_view s) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        const size_t semi = s.find(';', i);
        if (semi == std::string_view::npos || semi - i > 10) {
            out += '&';
            continue;
        }
        const std::string_view e = s.substr(i + 1, semi - i - 1);
        if (e == "lt") out += '<';
        else if (e == "gt") out += '>';
        else if (e == "amp") out += '&';
        else if (e == "quot") out += '"';
        else if (e == "apos") out += '\'';
        else if (e.starts_with('#')) {
            uint32_t cp = 0;
            const bool hex = e.size() > 1 && (e[1] == 'x' || e[1] == 'X');
            for (size_t k = hex ? 2 : 1; k < e.size(); ++k) {
                const char c = e[k];
                const int d = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : hex && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (d < 0) break;
                cp = cp * (hex ? 16 : 10) + static_cast<uint32_t>(d);
            }
            utf8(out, cp);
        } else {
            out.append(s.substr(i, semi - i + 1));
        }
        i = semi;
    }
}

// A tag's name, its namespace's prefix left off ("w:pStyle": "pStyle").
std::string_view local_name(std::string_view tag) {
    size_t e = 0;
    while (e < tag.size() && tag[e] != ' ' && tag[e] != '\t' && tag[e] != '\n' && tag[e] != '\r' && tag[e] != '/') ++e;
    std::string_view n = tag.substr(0, e);
    if (const size_t colon = n.find(':'); colon != std::string_view::npos) n.remove_prefix(colon + 1);
    return n;
}

// An attribute's value in a tag, by its name with its prefix ("w:val") or without.
std::string_view attr(std::string_view tag, std::string_view name) {
    for (size_t at = 0; (at = tag.find(name, at)) != std::string_view::npos; ++at) {
        const bool starts = at > 0 && (tag[at - 1] == ' ' || tag[at - 1] == ':');
        const size_t eq = at + name.size();
        if (!starts || eq + 1 >= tag.size() || tag[eq] != '=' || (tag[eq + 1] != '"' && tag[eq + 1] != '\'')) continue;
        const size_t end = tag.find(tag[eq + 1], eq + 2);
        if (end == std::string_view::npos) return {};
        return tag.substr(eq + 2, end - eq - 2);
    }
    return {};
}

}  // namespace

bool is_mlx_path(std::string_view path) { return ends_nocase(path, ".mlx"); }
bool is_mlapp_path(std::string_view path) { return ends_nocase(path, ".mlapp"); }

namespace {

// Each paragraph of a document.xml, in order: its style ("code", "text",
// "title", "heading", ...) and its text.
void paragraphs(std::string_view xml, const std::function<void(const std::string& style, const std::string& text)>& each) {
    std::string para, style;
    bool in_para = false, in_text = false;
    auto close = [&] {
        if (!in_para) return;
        in_para = false;
        each(style, para);
    };
    size_t i = 0;
    while (i < xml.size()) {
        const size_t lt = xml.find('<', i);
        if (lt == std::string_view::npos) break;
        if (in_text && lt > i) unescape_into(para, xml.substr(i, lt - i));
        if (xml.substr(lt).starts_with("<![CDATA[")) {
            const size_t end = xml.find("]]>", lt + 9);
            const size_t stop = end == std::string_view::npos ? xml.size() : end;
            if (in_text) para.append(xml.substr(lt + 9, stop - lt - 9));
            i = end == std::string_view::npos ? xml.size() : end + 3;
            continue;
        }
        if (xml.substr(lt).starts_with("<!--")) {
            const size_t end = xml.find("-->", lt + 4);
            i = end == std::string_view::npos ? xml.size() : end + 3;
            continue;
        }
        const size_t gt = xml.find('>', lt);
        if (gt == std::string_view::npos) break;
        const std::string_view tag = xml.substr(lt + 1, gt - lt - 1);
        i = gt + 1;
        if (tag.starts_with('?') || tag.starts_with('!')) continue;
        const bool closing = tag.starts_with('/');
        const std::string_view name = local_name(closing ? tag.substr(1) : tag);
        if (name == "p") {
            if (closing) {
                close();
            } else {
                close();
                in_para = true;
                para.clear();
                style = "text";
                if (tag.ends_with('/')) close();
            }
        } else if (name == "pStyle" && in_para && !closing) {
            style = std::string(attr(tag, "val"));
        } else if (name == "t") {
            in_text = !closing && !tag.ends_with('/');
        } else if ((name == "br" || name == "cr") && in_para && !closing) {
            para += '\n';
        } else if (name == "tab" && in_para && !closing) {
            para += '\t';
        }
    }
    close();
}

bool heading_style(const std::string& style) { return style == "heading" || style == "title" || style.starts_with("heading"); }

}  // namespace

std::string mlx_document_script(std::string_view xml) {
    std::string out;
    paragraphs(xml, [&](const std::string& style, const std::string& para) {
        if (style == "code") {
            out += para;
            out += '\n';
            return;
        }
        if (heading_style(style)) {
            out += "%% " + para + "\n";
            return;
        }
        // Text: each of its lines a comment.
        size_t at = 0;
        do {
            const size_t nl = para.find('\n', at);
            const std::string_view line = std::string_view(para).substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            out += line.empty() ? "%\n" : "% " + std::string(line) + "\n";
            at = nl == std::string::npos ? para.size() + 1 : nl + 1;
        } while (at <= para.size());
    });
    return out;
}

std::string mlx_document_live(std::string_view xml) { return mlx_live_of_text(mlx_edit_text(xml)); }

bool mlx_live_m(std::string bytes, std::string* out, std::string* why) {
    Archive a;
    if (!archive_read(std::move(bytes), "live.zip", &a, why)) {
        *why = "not a live script (" + *why + ")";
        return false;
    }
    for (const ArchiveEntry& e : a.entries) {
        if (e.dir || e.path != "matlab/document.xml") continue;
        std::string xml;
        if (!archive_take(a, e, &xml, why)) return false;
        *out = mlx_document_live(xml);
        return true;
    }
    *why = "not a live script (no matlab/document.xml in it)";
    return false;
}

bool mlx_script(std::string bytes, std::string* out, std::string* why) {
    Archive a;
    if (!archive_read(std::move(bytes), "live.zip", &a, why)) {
        *why = "not a live script (" + *why + ")";
        return false;
    }
    for (const ArchiveEntry& e : a.entries) {
        if (e.dir || e.path != "matlab/document.xml") continue;
        std::string xml;
        if (!archive_take(a, e, &xml, why)) return false;
        *out = mlx_document_script(xml);
        // (An app's code in a CDATA of no paragraph read as one: taken as it is.)
        if (out->find_first_not_of(" \n%") == std::string::npos) {
            const size_t c = xml.find("<![CDATA[");
            const size_t end = c == std::string::npos ? c : xml.find("]]>", c);
            if (end != std::string::npos) *out = xml.substr(c + 9, end - c - 9) + "\n";
        }
        return true;
    }
    *why = "not a live script (no matlab/document.xml in it)";
    return false;
}

std::vector<std::string> mlx_outputs(std::string_view xml) {
    std::vector<std::string> out;
    // An element's text (entities read, a CDATA as it is), "" with none.
    auto text_of = [](std::string_view in, std::string_view name) {
        std::string t;
        const std::string open = "<" + std::string(name), close = "</" + std::string(name) + ">";
        for (size_t at = 0; (at = in.find(open, at)) != std::string_view::npos; ++at) {
            const char after = at + open.size() < in.size() ? in[at + open.size()] : '\0';
            if (after != '>' && after != ' ') continue;
            const size_t gt = in.find('>', at), end = gt == std::string_view::npos ? gt : in.find(close, gt);
            if (end == std::string_view::npos || in[gt - 1] == '/') break;
            const std::string_view body = in.substr(gt + 1, end - gt - 1);
            if (body.starts_with("<![CDATA[")) t = std::string(body.substr(9, body.size() >= 12 ? body.size() - 12 : 0));
            else unescape_into(t, body);
            break;
        }
        return t;
    };
    auto put = [&out](std::string said) {
        while (!said.empty() && (said.back() == '\n' || said.back() == ' ')) said.pop_back();
        if (!said.empty()) out.push_back(std::move(said));
    };
    // (Each output's <outputData>: its text, or a variable's name and its
    // value; or, in some, a <data> of the same as JSON.)
    for (size_t at = 0; at < xml.size();) {
        const size_t json_at = xml.find("<data", at), own_at = xml.find("<outputData>", at);
        const size_t next = std::min(json_at, own_at);
        if (next == std::string_view::npos) break;
        const std::string_view close = next == own_at ? "</outputData>" : "</data>";
        const size_t end = xml.find(close, next);
        if (end == std::string_view::npos) break;
        const std::string_view body = xml.substr(next, end + close.size() - next);
        at = end + close.size();
        std::string text, name, value;
        if (next == own_at) {
            text = text_of(body, "text"), name = text_of(body, "name"), value = text_of(body, "value");
        } else {
            json::Doc doc;
            if (!doc.parse(text_of(body, "data"))) continue;
            const json::Value o = doc.root()["outputData"];
            text = std::string(o["text"].str()), name = std::string(o["name"].str()), value = std::string(o["value"].str());
        }
        put(!text.empty() || name.empty() ? text : name + " = " + value);
    }
    return out;
}

bool mlx_import(std::string bytes, std::string* out, std::string* why) {
    Archive a;
    if (!archive_read(std::move(bytes), "live.zip", &a, why)) {
        *why = "not a live script (" + *why + ")";
        return false;
    }
    std::string document, outputs;
    for (const ArchiveEntry& e : a.entries) {
        if (e.dir) continue;
        if (e.path == "matlab/document.xml" && !archive_take(a, e, &document, why)) return false;
        if (e.path == "matlab/output.xml" && !archive_take(a, e, &outputs, why)) return false;
    }
    if (document.empty()) {
        *why = "not a live script (no matlab/document.xml in it)";
        return false;
    }
    *out = mlx_document_script(document);
    const std::vector<std::string> said = mlx_outputs(outputs);
    if (!said.empty()) {
        *out += "\n%% Outputs saved with the live script\n";
        for (const std::string& s : said) {
            for (size_t at = 0; at <= s.size();) {
                size_t nl = s.find('\n', at);
                if (nl == std::string::npos) nl = s.size();
                *out += "% " + s.substr(at, nl - at) + "\n";
                at = nl + 1;
            }
            *out += "%\n";
        }
    }
    return true;
}

}  // namespace blit
