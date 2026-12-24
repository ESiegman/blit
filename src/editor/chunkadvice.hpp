#pragma once
// What the way an array is cut into chunks costs whoever reads it: for each
// way of reading (along one axis, a slab of the others, a page, all of it),
// how many chunks are read and how much is unpacked beside what was wanted,
// and the chunks that would suit it. And the page that says so (Markdown),
// with how the array is packed and what is worth changing. Pure: it knows a
// node (arraystore.hpp), not a format.
#include <string>
#include <vector>

#include "arraystore.hpp"

namespace blit {

struct AccessCost {
    std::string what;            // "along time", "one time, all lat, lon", "all of it"
    std::vector<bool> along;     // the axes read whole; one cell of each other
    u64 wanted = 0;              // bytes
    u64 pieces = 0;              // chunks read; of an array in one piece, the separate runs of bytes
    u64 unpacked = 0;            // bytes of those chunks
    double times() const { return wanted ? static_cast<double>(unpacked) / static_cast<double>(wanted) : 1; }
    std::vector<u64> better;     // chunks that suit this way
    double better_times = 1;     // and what they would cost it
};
// Bytes a cell takes unpacked (text of any length: 16, said to be a guess).
u64 cell_bytes(const ArrayNode& n);
// What reading those axes whole costs, kept as `chunk` (none: in one piece).
AccessCost access_cost(const ArrayNode& n, const std::vector<u64>& chunk, const std::vector<bool>& along);
// The chunks that suit reading those axes whole; with every axis, those that
// cost no way of reading more than another (about a megabyte either way).
std::vector<u64> chunks_for(const ArrayNode& n, const std::vector<bool>& along);
// Each way of reading it, with its cost as it is kept.
std::vector<AccessCost> access_costs(const ArrayNode& n);
// What is worth knowing or changing, a sentence or two each.
std::vector<std::string> chunk_advice(const ArrayNode& n, const ArrayStorage& measured);
// The page of a node: what it is, how it is kept, the ways of reading it,
// the advice, its attributes. `rechunk`: the command that writes it in other
// chunks (ArrayStore::rechunk), and its language.
std::string array_page(const ArrayNode& n, const std::string& format, const ArrayStorage& measured, const std::string& rechunk, const std::string& language);

}  // namespace blit
