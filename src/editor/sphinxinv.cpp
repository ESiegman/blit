#include "sphinxinv.hpp"

#include <utility>

#include "inflate.hpp"


namespace blit {

bool sphinx_inventory(std::string_view bytes) { return bytes.starts_with("# Sphinx inventory version"); }

const std::string* SphinxNames::find(std::string_view domain, std::string_view name) const {
    const auto d = domains.find(domain);
    if (d == domains.end()) return nullptr;
    const auto it = d->second.find(name);
    return it == d->second.end() ? nullptr : &it->second;
}

SphinxNames sphinx_read(const std::string& bytes) {
    SphinxNames out;
    size_t at = 0;
    for (int header = 0; header < 4 && at < bytes.size(); ++header) at = bytes.find('\n', at) + 1;
    if (at == 0 || at >= bytes.size()) return out;
    std::string text;
    inflate_to(std::string_view(bytes).substr(at), Packed::kZlib, 256u << 20, &text);  // (cut short: what came is read)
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
        out.read = true;
        const std::string_view domain = role.substr(0, role.find(':'));
        if ((domain != "py" && domain != "c" && domain != "cpp") || role.ends_with("Param")) continue;  // (c:functionParam, cpp:templateParam)
        const size_t sp4 = l.find(' ', sp3 + 1);
        std::string uri(l.substr(sp3 + 1, sp4 == std::string_view::npos ? std::string_view::npos : sp4 - sp3 - 1));
        if (uri.ends_with('$')) uri = uri.substr(0, uri.size() - 1) + std::string(name);
        out.domains[std::string(domain)].emplace(std::string(name), std::move(uri));
    }
    return out;
}

}  // namespace blit
