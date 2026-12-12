// The small XML tree (xmltree.hpp).
#include "xmltree.hpp"

#include <cctype>

namespace blit {

std::string xml_unescape(std::string_view s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            o += s[i];
            continue;
        }
        static const std::pair<std::string_view, char> kE[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};
        bool took = false;
        for (const auto& [e, c] : kE)
            if (s.substr(i).starts_with(e)) {
                o += c, i += e.size() - 1, took = true;
                break;
            }
        if (!took) o += '&';
    }
    return o;
}

std::unique_ptr<XmlNode> xml_parse(std::string_view s) {
    auto root = std::make_unique<XmlNode>();
    std::vector<XmlNode*> open{root.get()};
    size_t i = 0;
    while (i < s.size()) {
        const size_t lt = s.find('<', i);
        if (lt == std::string_view::npos) break;
        if (lt > i && open.size() > 1) open.back()->text += xml_unescape(s.substr(i, lt - i));
        if (s.substr(lt).starts_with("<!--")) {
            const size_t e = s.find("-->", lt);
            i = e == std::string_view::npos ? s.size() : e + 3;
            continue;
        }
        if (s.substr(lt).starts_with("<?") || s.substr(lt).starts_with("<!")) {
            const size_t e = s.find('>', lt);
            i = e == std::string_view::npos ? s.size() : e + 1;
            continue;
        }
        const size_t gt = s.find('>', lt);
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
            x->attrs.push_back({key, xml_unescape(tag.substr(q + 1, qe - q - 1))});
            a = qe + 1;
        }
        XmlNode* p = x.get();
        open.back()->kids.push_back(std::move(x));
        if (!empty && open.size() <= kXmlMostDepth) open.push_back(p);
    }
    return root;
}

}  // namespace blit
