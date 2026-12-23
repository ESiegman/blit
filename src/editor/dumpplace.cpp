#include "dumpplace.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>

namespace blit {

namespace {

bool says_dump(std::string_view text) {
    std::string s;
    for (const char c : text)
        if (std::isalnum(static_cast<unsigned char>(c))) s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s.find("coredump") != std::string::npos;
}

}  // namespace

std::vector<DumpPlace> dump_places(const std::vector<FlashLayout>& layouts, bool in_flash) {
    std::vector<DumpPlace> out;
    for (const FlashLayout& l : layouts)
        for (const FlashSlot& s : l.slots) {
            if (!s.size || (!says_dump(s.name) && !says_dump(s.what))) continue;
            DumpPlace p{s.name, l.source, in_flash || !l.mapped ? s.at : l.base + s.at, s.size, {}};
            if (!in_flash && !l.mapped) p.why = "it is in " + l.name + ", a flash beside the chip that a debugger does not see as memory";
            if (std::ranges::none_of(out, [&](const DumpPlace& o) { return o.at == p.at && o.why == p.why; })) out.push_back(std::move(p));
        }
    return out;
}

}  // namespace blit
