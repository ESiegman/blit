#include "sqldb.hpp"
#include "uri.hpp"

namespace blit {

std::span<const SqlKind* const> sql_kinds() {
    static constexpr const SqlKind* kAll[] = {&kPostgresKind, &kSqliteKind};  // (SQLite last: a file may have any name)
    return kAll;
}

const SqlKind* sql_kind_of(std::string_view address) {
    for (const SqlKind* k : sql_kinds())
        if (k->owns(address)) return k;
    return nullptr;
}

std::string sql_address_bare(std::string_view address, std::string* password) {
    password->clear();
    std::string out(address);
    if (const size_t scheme = out.find("://"); scheme != std::string::npos) {
        // user:password@host, up to the first / or ?; and ?password=...
        const size_t from = scheme + 3, end = std::min(out.find_first_of("/?", from), out.size());
        if (const size_t at = out.rfind('@', end); at != std::string::npos && at > from && at < end)
            if (const size_t colon = out.find(':', from); colon < at) {
                *password = percent_decoded(std::string_view(out).substr(colon + 1, at - colon - 1));
                out.erase(colon, at - colon);
            }
        for (const char* key : {"?password=", "&password="})
            if (const size_t p = out.find(key); p != std::string::npos) {
                const size_t v = p + 10, e = std::min(out.find('&', v), out.size());
                *password = percent_decoded(std::string_view(out).substr(v, e - v));
                if (e < out.size()) out.erase(p + 1, e - p);
                else out.erase(p);
            }
        return out;
    }
    // (host=db.lan password='a b' dbname=shop)
    for (size_t p = out.find("password"); p != std::string::npos; p = out.find("password", p + 1)) {
        if (p > 0 && out[p - 1] != ' ') continue;
        size_t v = p + 8;
        while (v < out.size() && out[v] == ' ') ++v;
        if (v >= out.size() || out[v] != '=') continue;
        ++v;
        while (v < out.size() && out[v] == ' ') ++v;
        size_t e = v;
        const bool quoted = v < out.size() && out[v] == '\'';
        if (quoted) ++e;
        for (; e < out.size() && out[e] != (quoted ? '\'' : ' '); ++e) {
            if (out[e] == '\\' && e + 1 < out.size()) ++e;
            *password += out[e];
        }
        if (quoted && e < out.size()) ++e;
        while (e < out.size() && out[e] == ' ') ++e;
        out.erase(p, e - p);
        while (!out.empty() && out.back() == ' ') out.pop_back();
        break;
    }
    return out;
}

}  // namespace blit
