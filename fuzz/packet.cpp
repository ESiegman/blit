// libFuzzer: packets (packet.hpp): a .blit/packets.json, and what a device
// sends back (the bytes after the first NUL), read as each of its packets and
// as the replies its sequences wait for (packetrun.hpp).
#include <cstdint>
#include <string>
#include <vector>

#include "packet.hpp"
#include "packetrun.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string_view rest = fuzz::bytes(data, size);
    std::vector<std::string> errors;
    const blit::PacketBook book = blit::packet_book_read(fuzz::take(&rest), &errors);
    for (const blit::PacketSpec& p : book.packets) {
        blit::PacketRead r;
        std::string why, built;
        if (blit::packet_read(p, rest, &r, &why)) (void)r.words();
        // (What is built out of a packet's own values reads back.)
        if (blit::packet_build(p, {}, {}, &built, &why)) (void)blit::packet_read(p, built, &r, &why);
    }
    for (const blit::PacketSequence& s : book.sequences) {
        blit::PacketRun run(book, s);
        blit::u64 now = 1;
        run.start(now);
        for (int i = 0; i < 64 && !run.over(); ++i, now += 100'000'000) {
            blit::PacketRun::Send out;
            const bool sent = run.next(now, &out);
            if (sent) run.sent(out.number, "", now);
            const size_t n = rest.size() < 32 ? rest.size() : 32;
            for (const blit::PacketLink& l : book.links) run.came(l.name, rest.substr(0, n), out.id, out.extended, now);
            rest.remove_prefix(n);
            run.look(now);
            (void)run.said();
        }
    }
    return 0;
}
