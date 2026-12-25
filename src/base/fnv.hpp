#pragma once
// FNV-1a: one hash of bytes, or of numbers, that is the same on every
// machine and in every version of blit, for the names of files kept on disk
// and for the keys that say whether something drawn has changed. Not one
// that holds against somebody who wants two texts to have the same (sha256.hpp).
#include <string_view>
#include <type_traits>

#include "common.hpp"

namespace blit {

constexpr u64 kFnvStart = 14695981039346656037ull;
// A digit short of it, as blit wrote it for a long time: what the names of
// files already on disk, and of agents on other machines, are made with.
// Those keep it, or what is there would not be found; a new name takes
// kFnvStart.
constexpr u64 kFnvShortStart = 1469598103934665603ull;
constexpr u64 kFnvPrime = 1099511628211ull;

// One number, as one step: for keys of numbers, which only this run of blit compares.
constexpr u64 fnv1a_step(u64 h, u64 v) { return (h ^ v) * kFnvPrime; }

// Bytes, each a step. A text in parts: fnv1a(b, fnv1a(a)) is fnv1a(a + b).
constexpr u64 fnv1a(std::string_view bytes, u64 h = kFnvStart) {
    for (const char c : bytes) h = fnv1a_step(h, static_cast<u8>(c));
    return h;
}

// The same of a value's own bytes (a float's, a table of colours').
template <class T>
    requires std::is_trivially_copyable_v<T> && (!std::is_pointer_v<T>)
u64 fnv1a_value(const T& v, u64 h) {
    return fnv1a(std::string_view(reinterpret_cast<const char*>(&v), sizeof v), h);
}

// The 32-bit one.
constexpr u32 kFnv32Start = 2166136261u;
constexpr u32 fnv1a32(std::string_view bytes, u32 h = kFnv32Start) {
    for (const char c : bytes) h = (h ^ static_cast<u8>(c)) * 16777619u;
    return h;
}

}  // namespace blit
