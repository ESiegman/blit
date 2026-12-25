#include "gunzip.hpp"

#include <algorithm>

#include <zlib.h>

namespace blit {

bool gunzip(const std::string& in, std::string* out, u64 most, std::string* why, std::stop_token stop) {
    z_stream z{};
    if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) return *why = "zlib could not start", false;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in = static_cast<uInt>(std::min<size_t>(in.size(), 0xFFFFFFFFu));
    char buf[1 << 16];
    int r = Z_OK;
    while (r != Z_STREAM_END) {
        z.next_out = reinterpret_cast<Bytef*>(buf);
        z.avail_out = sizeof buf;
        r = inflate(&z, Z_NO_FLUSH);
        if (r != Z_OK && r != Z_STREAM_END) break;
        out->append(buf, sizeof buf - z.avail_out);
        if (stop.stop_requested()) {
            inflateEnd(&z);
            return *why = "Stopped", false;
        }
        if (out->size() > most) {
            inflateEnd(&z);
            return *why = "larger than blit unpacks", false;
        }
        if (r == Z_STREAM_END && z.avail_in > 0) {  // (gzip members one after another: each in turn)
            inflateReset(&z);
            r = Z_OK;
        }
    }
    inflateEnd(&z);
    if (r != Z_STREAM_END) return *why = "its gzip is damaged", false;
    return true;
}

}  // namespace blit
