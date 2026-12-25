// Links in documents after a move (doclinks.hpp).
#include "doclinks.hpp"

#include <algorithm>
#include <cctype>

#include "notelinks.hpp"
#include "notemd.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;

using Spans = std::vector<std::pair<u32, u32>>;  // (what is not read: code, comments)

bool space(char c) { return std::isspace(static_cast<unsigned char>(c)); }
bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == ':'; }

// A target as written, from `start` in the text: kept if it names a file.
void take(std::string_view target, u64 start, bool angled, std::vector<DocLink>* out) {
    target = target.substr(0, target.find_first_of("?#"));
    while (!target.empty() && space(target.back())) target.remove_suffix(1);
    NoteLink l;
    l.target = target;
    if (target.empty() || l.outside()) return;
    out->push_back({start, start + target.size(), std::string(target), angled});
}

// "a.png 1x, b.png 2x"
void take_set(std::string_view set, u64 start, std::vector<DocLink>* out) {
    if (set.find("data:") != kNone) return;  // (its commas are its own)
    for (size_t at = 0; at < set.size();) {
        const size_t comma = std::min(set.find(',', at), set.size());
        size_t a = at;
        while (a < comma && space(set[a])) ++a;
        size_t b = a;
        while (b < comma && !space(set[b])) ++b;
        take(set.substr(a, b - a), start + a, false, out);
        at = comma + 1;
    }
}

// The attributes that name files, of every tag: src="...", href='...'.
void html_links(std::string_view text, const Spans& skip, std::vector<DocLink>* out) {
    const std::string low = str_lower(text);
    for (size_t at = text.find('<'); at != kNone; at = text.find('<', at)) {
        const auto in = std::ranges::find_if(skip, [&](const auto& s) { return at >= s.first && at < s.second; });
        if (in != skip.end()) {
            at = in->second;
            continue;
        }
        if (text.substr(at).starts_with("<!--")) {
            if (at = text.find("-->", at + 4); at == kNone) return;
            continue;
        }
        size_t i = ++at;
        if (i >= text.size() || !std::isalpha(static_cast<unsigned char>(text[i]))) continue;
        while (i < text.size() && name_char(text[i])) ++i;
        const std::string_view tag = std::string_view(low).substr(at, i - at);
        std::vector<DocLink> found;
        bool closed = false;
        while (i < text.size()) {
            while (i < text.size() && (space(text[i]) || text[i] == '/')) ++i;
            if (i >= text.size() || text[i] == '<') break;
            if (text[i] == '>') {
                closed = true;
                break;
            }
            const size_t name = i;
            while (i < text.size() && name_char(text[i])) ++i;
            if (i == name) break;  // (no attribute: not a tag)
            const std::string_view attr = std::string_view(low).substr(name, i - name);
            while (i < text.size() && space(text[i])) ++i;
            if (i >= text.size() || text[i] != '=') continue;
            ++i;
            while (i < text.size() && space(text[i])) ++i;
            if (i >= text.size()) break;
            size_t from = i, to = i;
            if (text[i] == '"' || text[i] == '\'') {
                from = i + 1;
                if (to = text.find(text[i], from); to == kNone) break;
                i = to + 1;
            } else {
                while (to < text.size() && !space(text[to]) && text[to] != '>') ++to;
                i = to;
            }
            const std::string_view value = text.substr(from, to - from);
            if (attr == "srcset") take_set(value, from, &found);
            else if (attr == "src" || attr == "href" || attr == "poster" || (attr == "data" && tag == "object")) take(value, from, false, &found);
        }
        if (!closed) continue;
        out->insert(out->end(), found.begin(), found.end());
        at = i;
        if (tag == "script" || tag == "style") {  // (what is in it is no HTML)
            if (at = low.find("</" + std::string(tag), at); at == kNone) return;
        }
    }
}

void markdown_links(std::string_view text, std::vector<DocLink>* out) {
    const Note note = note_read(text);
    for (const NoteLink& l : note.links)
        if (!l.wiki && l.name_to > l.name_from && l.name_to <= text.size())
            take(text.substr(l.name_from, l.name_to - l.name_from), l.name_from, l.name_from > 0 && text[l.name_from - 1] == '<', out);
    Spans skip = note.verbatim;
    for (const NoteCell& c : note.cells) skip.emplace_back(c.from, c.to);
    html_links(text, skip, out);
}

struct Kind {
    std::vector<std::string_view> exts;
    void (*read)(std::string_view text, std::vector<DocLink>* out);
};
const std::vector<Kind>& kinds() {
    static const std::vector<Kind> all = {
        {{".md", ".markdown", ".mdown", ".mkd", ".mdx"}, markdown_links},
        {{".html", ".htm", ".xhtml"}, [](std::string_view text, std::vector<DocLink>* out) { html_links(text, {}, out); }},
    };
    return all;
}

const Kind* kind_of(std::string_view path) {
    const std::string low = str_lower(path.substr(path.rfind('/') + 1));
    for (const Kind& k : kinds())
        if (std::ranges::any_of(k.exts, [&](std::string_view e) { return low.size() > e.size() && low.ends_with(e); })) return &k;
    return nullptr;
}

}  // namespace

bool links_others(std::string_view path) { return kind_of(path) != nullptr; }

std::vector<std::string> doc_link_globs() {
    std::vector<std::string> out;
    for (const Kind& k : kinds())
        for (const std::string_view e : k.exts) out.push_back("*" + std::string(e));
    return out;
}

std::vector<DocLink> doc_links(std::string_view text, std::string_view path) {
    std::vector<DocLink> out;
    const Kind* k = kind_of(path);
    if (!k || text.size() >= (u64{1} << 31)) return out;
    k->read(text, &out);
    std::ranges::stable_sort(out, {}, &DocLink::start);
    size_t end = 0;  // (one both ways of reading it found: once)
    std::erase_if(out, [&](const DocLink& l) { return l.start < end || (end = l.end, false); });
    return out;
}

std::vector<IncludeEdit> doc_link_edits(std::string_view text, const std::string& path, const DocLinkMove& how) {
    std::vector<IncludeEdit> out;
    const std::string was = moved_back(how.moves, path);
    const auto folder = [](const std::string& p) { return p.substr(0, p.rfind('/')); };
    for (const DocLink& l : doc_links(text, path)) {
        const std::string named = note_target_text(l.target);
        const bool top = named.starts_with('/');
        if (top && how.root.empty()) continue;
        const std::string before = path_plain((top ? how.root : folder(was)) + "/" + named);
        const std::string now = moved_to(how.moves, before);
        if (path_plain((top ? how.root : folder(path)) + "/" + named) == now || !how.there(now)) continue;
        std::string to;
        if (top) {
            if (!now.starts_with(how.root + "/")) continue;
            to = now.substr(how.root.size());
        } else {
            // (A folder above the document, or its own: "..", ".")
            const std::string mine = folder(path);
            if (now == mine) to = ".";
            else if (mine.starts_with(now + "/")) to = link_relative(now + "/x", path), to.resize(to.size() - 2);
            else to = link_relative(now, path);
            if (named.starts_with("./") && !to.starts_with('.')) to.insert(0, "./");
        }
        if (named.ends_with('/')) to += '/';
        out.push_back({l.start, l.end, link_encoded(to, l.angled)});
    }
    return out;
}

}  // namespace blit
