#pragma once
// A Wave as bytes, the same on every machine, and back: what blit's agent
// sends of a dump it has read where the dump is (protocol.hpp's kWave), so
// that only the lanes cross (a VCD's are a third to a fifth of its text),
// and an FST is read there by libfst rather than fetched whole. Knows no
// window, as wave.hpp does not.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "wave.hpp"

namespace blit {

// Its first bytes (as dump_kind is asked: kDumpHead of them are enough).
// 2 says what an FST says of its variables too (their values' names, where
// the source declares them); 1, an older agent's, is read without them.
inline constexpr std::string_view kWaveWireMagic = "BLITWAV2", kWaveWireMagic1 = "BLITWAV1";
inline bool is_wave_wire(std::string_view head) { return head.starts_with(kWaveWireMagic) || head.starts_with(kWaveWireMagic1); }

// The Wave read to its end (its scopes, variables, lanes, times, notes and
// error), handed to `put` a piece at a time (a lane at most, or about a
// megabyte of small ones); false once put says so.
bool wave_encode(const Wave& w, const std::function<bool(std::string_view)>& put);
// Into an empty Wave (its lock held, or nobody else holding it), done; false
// and why if the bytes are not a Wave, or are damaged (what was there is
// left as it was found: empty).
bool wave_decode(std::string_view in, Wave* into, std::string* why);

// A dump read elsewhere and its lanes asked for as they are wanted (the
// agent's kWaveOpen and kWaveLanes): its header alone, the bytes above
// with every lane empty (taken by wave_decode, and the lanes marked absent
// by wave_decode_header); then, for each (lane, from) asked, its changes
// from `from` up to where the dump is read to (all of them once it is done:
// a dump still being written sends what is settled, the rest at the next
// asking), after how far it is read. Encoded up to about `most` bytes (at
// least one lane): those left out are asked for again.
inline constexpr std::string_view kWaveLanesMagic = "BLITWLN1";
bool wave_encode_header(const Wave& w, std::string* out);
bool wave_decode_header(std::string_view in, Wave* into, std::string* why);
void wave_encode_lanes(const Wave& w, const std::vector<std::pair<u32, u64>>& ask, size_t most, std::string* out);
// Put into `into` (its lock held): each lane whole where it was absent, or
// its changes after those it has (a lane sent from elsewhere than where it
// is here is left out). `got`: the lanes taken; `there`: how far the dump
// is read there (start, end, reached, changes, done, settled, writing,
// error, notes, triggers, windows, off), for the caller to take as the
// lanes here allow. False and why if the bytes are not lanes, or damaged.
bool wave_decode_lanes(std::string_view in, Wave* into, std::vector<u32>* got, Wave* there, std::string* why);

}  // namespace blit
