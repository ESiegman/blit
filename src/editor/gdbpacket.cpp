#include "gdbpacket.hpp"

#include <algorithm>
#include <cstdio>

#include "common.hpp"

namespace blit {

std::string gdb_packet(std::string_view body) {
    unsigned sum = 0;
    for (const char c : body) sum += static_cast<u8>(c);
    char b[8];
    std::snprintf(b, sizeof b, "#%02x", sum & 255);
    return "$" + std::string(body) + b;
}

bool gdb_packet_next(std::string* came, std::string* body) {
    const size_t from = came->find('$');
    if (from == std::string::npos) return came->clear(), false;
    const size_t hash = came->find('#', from);
    if (hash == std::string::npos || hash + 2 >= came->size()) return came->erase(0, from), false;
    // (Escapes, and runs: "0* " is 0 four times.)
    body->clear();
    for (size_t i = from + 1; i < hash; ++i) {
        const char c = (*came)[i];
        if (c == '}' && i + 1 < hash) *body += static_cast<char>((*came)[++i] ^ 0x20);
        else if (c == '*' && i + 1 < hash && !body->empty()) body->append(static_cast<size_t>(std::max(0, (*came)[++i] - 29)), body->back());
        else *body += c;
    }
    came->erase(0, hash + 3);
    return true;
}

}  // namespace blit
