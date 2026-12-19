// The fuzzers that read more than one input: the bytes split where a NUL
// is ("" for those past the last), so that the corpus can grow each.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace fuzz {

inline std::string_view take(std::string_view* rest) {
    const size_t at = rest->find('\0');
    const std::string_view one = rest->substr(0, at);
    *rest = at == std::string_view::npos ? std::string_view() : rest->substr(at + 1);
    return one;
}

inline std::string_view bytes(const uint8_t* data, size_t size) { return {reinterpret_cast<const char*>(data), size}; }

}  // namespace fuzz
