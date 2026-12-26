// The small XML tree (xmltree.hpp).
#include "xmltree.hpp"

#include <algorithm>
#include <cctype>

#include "entities.hpp"

namespace blit {

namespace {

// Where the tag (or the <! declaration, [ ... ] in it too) that opens at
// `lt` ends: at a '>' that is in no quoted value.
size_t tag_end(std::string_view s, size_t lt) {
    char quote = 0;
    int within = 0;
    const bool declares = s.substr(lt).starts_with("<!");
    for (size_t i = lt + 1; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) quote = c == quote ? 0 : quote;
        else if (c == '"' || c == '\'') quote = c;
        else if (declares && c == '[') ++within;
        else if (declares && c == ']') --within;
        else if (c == '>' && within <= 0) return i;
    }
    return s.find('>', lt);  // (a quote left open: no XML, read as far as it goes)
}

}  // namespace

std::unique_ptr<XmlNode> xml_parse(std::string_view s) {
    auto root = std::make_unique<XmlNode>();
    std::vector<XmlNode*> open{root.get()};
    size_t i = 0;
    while (i < s.size()) {
        const size_t lt = s.find('<', i);
        if (lt == std::string_view::npos) break;
        if (lt > i && open.size() > 1) open.back()->text += entities_read(s.substr(i, lt - i));
        if (s.substr(lt).starts_with("<!--")) {
            const size_t e = s.find("-->", lt);
            i = e == std::string_view::npos ? s.size() : e + 3;
            continue;
        }
        if (s.substr(lt).starts_with("<![CDATA[")) {  // (text as it is, its < and & too)
            const size_t from = lt + 9, e = std::min(s.find("]]>", from), s.size());
            if (open.size() > 1) open.back()->text += s.substr(from, e - from);
            i = std::min(e + 3, s.size());
            continue;
        }
        if (s.substr(lt).starts_with("<?") || s.substr(lt).starts_with("<!")) {
            const size_t e = s[lt + 1] == '?' ? s.find("?>", lt) == std::string_view::npos ? std::string_view::npos : s.find("?>", lt) + 1 : tag_end(s, lt);
            i = e == std::string_view::npos ? s.size() : e + 1;
            continue;
        }
        const size_t gt = tag_end(s, lt);
        if (gt == std::string_view::npos) break;
        std::string_view tag = s.substr(lt + 1, gt - lt - 1);
        i = gt + 1;
        if (tag.starts_with('/')) {
            if (open.size() > 1) open.pop_back();
            continue;
        }
        const bool empty = tag.ends_with('/');
        if (empty) tag.remove_suffix(1);
        size_t e = 0;
        while (e < tag.size() && !std::isspace(static_cast<unsigned char>(tag[e]))) ++e;
        auto x = std::make_unique<XmlNode>();
        x->name = std::string(tag.substr(0, e));
        if (const size_t colon = x->name.find(':'); colon != std::string::npos) x->name.erase(0, colon + 1);  // (a namespace's prefix)
        for (size_t a = e; a < tag.size();) {  // (attributes: name="value")
            while (a < tag.size() && std::isspace(static_cast<unsigned char>(tag[a]))) ++a;
            const size_t eq = tag.find('=', a);
            if (eq == std::string_view::npos) break;
            const size_t q = tag.find_first_of("\"'", eq);
            if (q == std::string_view::npos) break;
            const size_t qe = tag.find(tag[q], q + 1);
            if (qe == std::string_view::npos) break;
            std::string key(tag.substr(a, eq - a));
            while (!key.empty() && key.back() == ' ') key.pop_back();
            x->attrs.push_back({key, entities_read(tag.substr(q + 1, qe - q - 1))});
            a = qe + 1;
        }
        XmlNode* p = x.get();
        open.back()->kids.push_back(std::move(x));
        if (!empty && open.size() <= kXmlMostDepth) open.push_back(p);
    }
    return root;
}

}  // namespace blit
