#pragma once
// A gzipped file unpacked in memory, whole.
#include <stop_token>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// Whether bytes start as a gzipped file does.
inline bool is_gzip(std::string_view bytes) { return bytes.size() > 2 && bytes[0] == '\x1f' && bytes[1] == '\x8b'; }

// `in` unpacked onto the end of *out, each of its gzip members in turn.
// False, and why: it is damaged, or *out would be over `most` bytes.
bool gunzip(const std::string& in, std::string* out, u64 most, std::string* why, std::stop_token stop = {});

}  // namespace blit
