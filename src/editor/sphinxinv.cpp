#include "sphinxinv.hpp"

#include <utility>

#include <zlib.h>

namespace blit {

bool sphinx_inventory(std::string_view bytes) { return bytes.starts_with("# Sphinx inventory version"); }

std::map<std::string, std::string> sphinx_read(const std::string& bytes) {
    std::map<std::string, std::string> out;
    size_t at = 0;
    for (int header = 0; header < 4 && at < bytes.size(); ++header) at = bytes.find('\n', at) + 1;
    if (at == 0 || at >= bytes.size()) return out;
    std::string text;
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return out;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(bytes.data() + at));
    z.avail_in = static_cast<uInt>(bytes.size() - at);
    char buf[65536];
    int rc = Z_OK;
    while (rc == Z_OK && text.size() < (256u << 20)) {
        z.next_out = reinterpret_cast<Bytef*>(buf);
        z.avail_out = sizeof buf;
        rc = inflate(&z, Z_NO_FLUSH);
        text.append(buf, sizeof buf - z.avail_out);
    }
    inflateEnd(&z);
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
        if (!role.starts_with("py:")) continue;
        const size_t sp4 = l.find(' ', sp3 + 1);
        std::string uri(l.substr(sp3 + 1, sp4 == std::string_view::npos ? std::string_view::npos : sp4 - sp3 - 1));
        if (uri.ends_with('$')) uri = uri.substr(0, uri.size() - 1) + std::string(name);
        out.emplace(std::string(name), std::move(uri));
    }
    return out;
}

}  // namespace blit
