#pragma once
// A small XML tree: elements, their text and attributes, as an SVD file and
// a CMSIS-Pack's index and description need (svd.cpp, packs.cpp). No DTDs,
// no entities but the five XML has; a namespace's prefix left off a name.
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace blit {

struct XmlNode {
    std::string name, text;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<std::unique_ptr<XmlNode>> kids;
    const XmlNode* kid(std::string_view n) const {
        for (const auto& k : kids)
            if (k->name == n) return k.get();
        return nullptr;
    }
    std::string get(std::string_view n) const {
        const XmlNode* k = kid(n);
        return k ? k->text : std::string();
    }
    std::string attr(std::string_view n) const {
        for (const auto& [k, v] : attrs)
            if (k == n) return v;
        return {};
    }
};

std::string xml_unescape(std::string_view s);
// The document as a tree under a root of no name (its elements its kids).
std::unique_ptr<XmlNode> xml_parse(std::string_view s);

}  // namespace blit
