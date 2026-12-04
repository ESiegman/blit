#pragma once
// A Wave as bytes, the same on every machine, and back: what blit's agent
// sends of a dump it has read where the dump is (protocol.hpp's kWave), so
// that only the lanes cross (a VCD's are a third to a fifth of its text),
// and an FST is read there by libfst rather than fetched whole. Knows no
// window, as wave.hpp does not.
#include <functional>
#include <string>
#include <string_view>

#include "wave.hpp"

namespace blit {

// Its first bytes (as dump_kind is asked: kDumpHead of them are enough).
inline constexpr std::string_view kWaveWireMagic = "BLITWAV1";
inline bool is_wave_wire(std::string_view head) { return head.starts_with(kWaveWireMagic); }

// The Wave read to its end (its scopes, variables, lanes, times, notes and
// error), handed to `put` a piece at a time (a lane at most, or about a
// megabyte of small ones); false once put says so.
bool wave_encode(const Wave& w, const std::function<bool(std::string_view)>& put);
// Into an empty Wave (its lock held, or nobody else holding it), done; false
// and why if the bytes are not a Wave, or are damaged (what was there is
// left as it was found: empty).
bool wave_decode(std::string_view in, Wave* into, std::string* why);

}  // namespace blit
