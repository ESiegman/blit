// libFuzzer: CAN (can.hpp): a DBC or KCD file, each of its messages' signals
// decoded from the frames of a candump log (the bytes after the first
// NUL, a line each), J1939's messages joined from them (j1939.hpp).
#include <cstdint>
#include <string>
#include <vector>

#include "can.hpp"
#include "j1939.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string_view rest = fuzz::bytes(data, size);
    std::vector<std::string> errors;
    const std::vector<blit::CanNetwork> networks = blit::can_networks(fuzz::take(&rest), &errors);
    blit::J1939Join join;
    int lines = 0;
    while (!rest.empty() && lines++ < 256) {
        const size_t nl = rest.find('\n');
        const std::string_view line = rest.substr(0, nl);
        rest = nl == std::string_view::npos ? std::string_view() : rest.substr(nl + 1);
        blit::CanFrame f, whole;
        if (!blit::can_frame_read(line, &f)) continue;
        if (join.feed(f, &whole)) f = whole;
        for (const blit::CanNetwork& n : networks) {
            (void)n.dbc.find(f.id, f.extended);
            for (const blit::DbcMessage& m : n.dbc.messages) {
                (void)blit::can_decode(m, f.data, lines & 1);
                for (const blit::DbcSignal& s : m.signals) (void)blit::can_raw(s, f.data);
            }
        }
    }
    return 0;
}
