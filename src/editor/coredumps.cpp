#include "coredumps.hpp"

#include "json.hpp"

namespace blit {

bool coredumps_read(std::string_view text, std::vector<CoreDump>* out) {
    out->clear();
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_array()) return false;
    for (const json::Value c : doc.root())
        if (c["corefile"].str() == "present") out->push_back({c["pid"].integer(), std::string(c["exe"].str()), static_cast<u64>(c["time"].integer())});
    return true;
}

}  // namespace blit
