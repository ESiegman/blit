#pragma once
// Protocol Buffers' wire format, read a field at a time where the bytes are
// (no libprotobuf, no .proto file): what the readers of formats made of it
// share (traceperfetto.cpp, ncureport.cpp). A file of any messages shown as
// a tree is msgproto.cpp's.
#include <cstring>
#include <string_view>

#include "common.hpp"

namespace blit {

// One field of a message as read: its number, its wire type, and its value
// (a varint's or a fixed's as a number; a length-delimited one's bytes).
struct WireField {
    u32 num = 0;
    u8 wire = 0;
    u64 v = 0;
    std::string_view bytes;

    double real() const {  // (a double's bits, or a float's)
        if (wire == 5) {
            const u32 b = static_cast<u32>(v);
            float f;
            std::memcpy(&f, &b, sizeof f);
            return static_cast<double>(f);
        }
        double d;
        std::memcpy(&d, &v, sizeof d);
        return d;
    }
};

class WireReader {
public:
    explicit WireReader(std::string_view b) : b_(b) {}
    bool next(WireField* f) {
        if (at_ >= b_.size() || bad_) return false;
        u64 key = 0;
        if (!varint(&key)) return bad_ = true, false;
        f->num = static_cast<u32>(key >> 3);
        f->wire = static_cast<u8>(key & 7);
        f->bytes = {};
        switch (f->wire) {
            case 0:
                if (!varint(&f->v)) return bad_ = true, false;
                return true;
            case 1: return fixed(8, &f->v);
            case 5: return fixed(4, &f->v);
            case 2: {
                u64 n = 0;
                if (!varint(&n) || n > b_.size() - at_) return bad_ = true, false;
                f->bytes = b_.substr(at_, n);
                at_ += n;
                return true;
            }
            default: return bad_ = true, false;
        }
    }
    bool bad() const { return bad_; }

private:
    bool fixed(size_t n, u64* out) {
        if (b_.size() - at_ < n) return bad_ = true, false;
        *out = 0;
        for (size_t i = n; i-- > 0;) *out = (*out << 8) | static_cast<u8>(b_[at_ + i]);
        at_ += n;
        return true;
    }
    bool varint(u64* out) {
        u64 r = 0;
        for (int shift = 0; shift < 64 && at_ < b_.size(); shift += 7) {
            const u8 c = static_cast<u8>(b_[at_++]);
            r |= static_cast<u64>(c & 0x7f) << shift;
            if (c < 0x80) return *out = r, true;
        }
        return false;
    }
    std::string_view b_;
    size_t at_ = 0;
    bool bad_ = false;
};

}  // namespace blit
