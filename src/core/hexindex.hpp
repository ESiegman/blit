#pragma once
// Which byte of the file each row of a hex view starts at, kept as the rows
// are edited: what an edit touched is counted again, not the whole file.
// A row holds sixteen bytes until one is added to it or taken out.
#include <vector>

#include "editor.hpp"

namespace blit {

class HexRowIndex final : public EditListener {
public:
    // The buffer now holds hex_rows' own text: sixteen bytes to each row but the last.
    void made(const Buffer& buf);

    // The first byte of a row (a line past the last: how many bytes there are).
    u64 first(const Buffer& buf, u64 line);
    // The row a byte is on (how many lines there are: no such byte).
    u64 row_of(const Buffer& buf, u64 byte);

    void on_edit(const TextEdit& e) override;
    void replaced(const Buffer&) override { known_ = false; }

    u64 rows_read() const { return read_; }  // (the tests': rows read so far)

private:
    void settle(const Buffer& buf);
    u64 count(const Buffer& buf, u64 line);

    bool known_ = false;       // (false: every row is to be read)
    bool even_ = false;        // sixteen bytes to a row, and `firsts_` not made
    u64 lines_ = 0, total_ = 0;  // (even_: the rows and bytes there are)
    std::vector<u64> firsts_;  // each row's first byte, then how many bytes there are
    // The rows edited since: [lo_, hi_] as they are now, `grown_` more than they were.
    bool edited_ = false;
    u64 lo_ = 0, hi_ = 0;
    i64 grown_ = 0;
    u64 read_ = 0;
};

}  // namespace blit
