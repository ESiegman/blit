#include "inflate.hpp"

#include <algorithm>

#include <zlib.h>

namespace blit {

namespace {

// The most deflate packs: 258 bytes in two bits.
constexpr u64 kDeflateMost = 1032;

int window_bits(Packed how) {
    switch (how) {
        case Packed::kZlib: return MAX_WBITS;
        case Packed::kRaw: return -MAX_WBITS;
        case Packed::kAny: return 32 + MAX_WBITS;
        default: return 16 + MAX_WBITS;
    }
}

// The one loop: room() says where to and how much there is (never none),
// took(n) that n bytes were put there, false when they are too many.
template <class Room, class Took>
Unpacked run(std::string_view in, Packed how, const std::stop_token& stop, u64* used, Room&& room, Took&& took) {
    z_stream z{};
    if (inflateInit2(&z, window_bits(how)) != Z_OK) return Unpacked::kDamaged;
    const bool members = (how == Packed::kGzip || how == Packed::kAny) && is_gzip(in);
    size_t given = 0;
    Unpacked end = Unpacked::kStopped;
    while (!stop.stop_requested()) {
        if (!z.avail_in && given < in.size()) {  // (its counts are 32 bits wide: fed in parts)
            const size_t n = std::min<size_t>(in.size() - given, 1u << 30);
            z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data() + given));
            z.avail_in = static_cast<uInt>(n), given += n;
        }
        const auto [to, n] = room();
        z.next_out = reinterpret_cast<Bytef*>(to);
        z.avail_out = static_cast<uInt>(n);
        const int r = inflate(&z, Z_NO_FLUSH);
        if (!took(n - z.avail_out)) {
            end = Unpacked::kLarge;
            break;
        }
        if (r == Z_OK) continue;
        if (r == Z_STREAM_END) {
            if (members && is_gzip(in.substr(given - z.avail_in)) && inflateReset(&z) == Z_OK) continue;
            end = Unpacked::kWhole;
        } else {
            end = r == Z_BUF_ERROR ? Unpacked::kShort : Unpacked::kDamaged;
        }
        break;
    }
    if (used) *used = given - z.avail_in;
    inflateEnd(&z);
    return end;
}

}  // namespace

Unpacked inflate_to(std::string_view in, Packed how, u64 most, std::string* out, std::stop_token stop, u64* used) {
    char buf[1 << 16];
    u64 left = most;
    return run(in, how, stop, used, [&] { return std::pair<char*, size_t>(buf, sizeof buf); },
               [&](size_t n) {
                   const size_t keep = static_cast<size_t>(std::min<u64>(n, left));
                   out->append(buf, keep);
                   left -= keep;
                   return keep == n;
               });
}

const char* unpacked_why(Unpacked u) {
    switch (u) {
        case Unpacked::kWhole: return "";
        case Unpacked::kShort: return "cut short";
        case Unpacked::kLarge: return "larger than blit unpacks";
        case Unpacked::kStopped: return "Stopped";
        case Unpacked::kDamaged: break;
    }
    return "damaged";
}

bool inflate_exact(std::string_view in, Packed how, u64 size, std::string* out) {
    out->clear();
    if (size / kDeflateMost > in.size()) return false;  // (a lie: no room is made for it)
    out->reserve(static_cast<size_t>(size));
    if (inflate_to(in, how, size, out) == Unpacked::kWhole && out->size() == size) return true;
    out->clear();
    return false;
}

bool inflate_exact(std::string_view in, Packed how, char* out, size_t size) {
    size_t at = 0;
    char past;  // (once it is full, only the stream's end may come)
    return run(in, how, {}, nullptr,
               [&] { return at < size ? std::pair<char*, size_t>(out + at, std::min<size_t>(size - at, 1u << 30)) : std::pair<char*, size_t>(&past, 1); },
               [&](size_t n) { return at < size ? (at += n, true) : n == 0; }) == Unpacked::kWhole &&
           at == size;
}

bool gunzip(std::string_view in, std::string* out, u64 most, std::string* why, std::stop_token stop) {
    const Unpacked u = inflate_to(in, Packed::kGzip, most, out, std::move(stop));
    if (u == Unpacked::kWhole) return true;
    *why = u == Unpacked::kLarge || u == Unpacked::kStopped ? unpacked_why(u) : std::string("its gzip is ") + unpacked_why(u);
    return false;
}

}  // namespace blit
