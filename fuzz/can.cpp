// libFuzzer: CAN (can.hpp): a DBC file, each of its messages' signals
// decoded from the frames of a candump log (the bytes after the first
// NUL, a line each).
#include <cstdint>
#include <string>
#include <vector>

#include "can.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string_view rest = fuzz::bytes(data, size);
    std::vector<std::string> errors;
    const blit::Dbc dbc = blit::dbc_read(fuzz::take(&rest), &errors);
    int lines = 0;
    while (!rest.empty() && lines++ < 256) {
        const size_t nl = rest.find('\n');
        const std::string_view line = rest.substr(0, nl);
        rest = nl == std::string_view::npos ? std::string_view() : rest.substr(nl + 1);
        blit::CanFrame f;
        if (!blit::can_frame_read(line, &f)) continue;
        for (const blit::DbcMessage& m : dbc.messages) {
            (void)blit::can_decode(m, f.data);
            for (const blit::DbcSignal& s : m.signals) (void)blit::can_raw(s, f.data);
        }
    }
    return 0;
}
