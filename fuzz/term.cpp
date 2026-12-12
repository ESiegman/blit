// libFuzzer: what programs write to a terminal (term.hpp), from anywhere: a
// remote host's output, a file cat'ed. The bytes are fed in pieces, with
// the screen resized and the answers and news taken now and then, as
// blit's terminal tabs do.
#include <cstdint>
#include <string>
#include <string_view>

#include "term.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 3) return 0;
    blit::Term t(1 + data[0] % 120, 1 + data[1] % 40, 200);
    const std::string_view bytes(reinterpret_cast<const char*>(data + 2), size - 2);
    for (size_t at = 0; at < bytes.size();) {
        const uint8_t step = static_cast<uint8_t>(bytes[at]);
        const size_t n = 1 + step % 64;
        t.feed(bytes.substr(at, n));
        at += n;
        if (step % 17 == 0) t.resize(1 + step % 97, 1 + step % 31);
        if (step % 5 == 0) {
            (void)t.take_reply();
            std::string clip;
            (void)t.take_clipboard(&clip);
            (void)t.take_notes();
        }
    }
    for (blit::u32 r = 0; r < t.rows(); ++r) (void)t.row_text(r);
    for (size_t i = 0; i < t.history(); ++i) (void)blit::Term::line_text(t.history_line(i).data(), static_cast<blit::u32>(t.history_line(i).size()));
    if (t.cursor_row() >= t.rows() || t.cursor_col() >= t.cols()) __builtin_trap();
    return 0;
}
