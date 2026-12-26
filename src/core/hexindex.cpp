#include "hexindex.hpp"

#include <algorithm>
#include <string>

#include "hexrows.hpp"

namespace blit {

u64 HexRowIndex::count(const Buffer& buf, u64 line) {
    ++read_;
    const u64 from = buf.line_start(line), to = line + 1 < buf.line_count() ? buf.line_start(line + 1) - 1 : buf.size();
    std::string bytes;
    hex_parse_row(buf.text(from, to - from), &bytes);  // (one that is not whole: the bytes before what is wrong)
    return bytes.size();
}

void HexRowIndex::made(const Buffer& buf) {
    known_ = even_ = true;
    edited_ = false;
    firsts_.clear();
    lines_ = buf.line_count();
    total_ = (lines_ - 1) * 16 + count(buf, lines_ - 1);
}

void HexRowIndex::on_edit(const TextEdit& e) {
    const i64 grown = static_cast<i64>(e.new_end_row) - static_cast<i64>(e.old_end_row);
    if (!edited_) lo_ = e.start_row, hi_ = e.old_end_row, grown_ = 0;
    edited_ = true;
    lo_ = std::min<u64>(lo_, e.start_row);
    hi_ = static_cast<u64>(static_cast<i64>(std::max<u64>(hi_, e.old_end_row)) + grown);
    grown_ += grown;
}

void HexRowIndex::settle(const Buffer& buf) {
    if (known_ && !edited_) return;
    if (known_ && even_) {
        even_ = false;
        firsts_.resize(lines_ + 1);
        for (u64 l = 0; l < lines_; ++l) firsts_[l] = l * 16;
        firsts_[lines_] = total_;
    }
    const u64 lines = buf.line_count();
    const u64 was = static_cast<u64>(static_cast<i64>(hi_) - grown_);  // (the last row edited, as they were numbered)
    if (!known_ || hi_ >= lines || was + 1 >= firsts_.size() || static_cast<i64>(firsts_.size()) + grown_ != static_cast<i64>(lines) + 1) {
        even_ = false;
        lo_ = 0, hi_ = lines - 1;
        firsts_.assign(1, 0);
        for (u64 l = 0; l < lines; ++l) firsts_.push_back(firsts_.back() + count(buf, l));
    } else {
        const u64 end = firsts_[was + 1];
        if (grown_ > 0) firsts_.insert(firsts_.begin() + static_cast<i64>(was) + 1, static_cast<size_t>(grown_), 0);
        else firsts_.erase(firsts_.begin() + static_cast<i64>(hi_) + 1, firsts_.begin() + static_cast<i64>(was) + 1);
        u64 at = firsts_[lo_];
        for (u64 l = lo_; l <= hi_; ++l) {
            firsts_[l] = at;
            at += count(buf, l);
        }
        if (at != end)
            for (u64 l = hi_ + 1; l < firsts_.size(); ++l) firsts_[l] += at - end;  // (fewer: it wraps round, and back)
    }
    known_ = true;
    edited_ = false;
}

u64 HexRowIndex::first(const Buffer& buf, u64 line) {
    settle(buf);
    if (even_) return line < lines_ ? line * 16 : total_;
    return firsts_[std::min<size_t>(line, firsts_.size() - 1)];
}

u64 HexRowIndex::row_of(const Buffer& buf, u64 byte) {
    const u64 lines = buf.line_count();
    if (byte >= first(buf, lines)) return lines;
    if (even_) return byte / 16;
    return static_cast<u64>(std::ranges::upper_bound(firsts_, byte) - firsts_.begin()) - 1;
}

}  // namespace blit
