#pragma once
// The classic netCDF format (its three versions: 32-bit offsets, 64-bit
// offsets, 64-bit data), read here. A header lists the dimensions, the
// attributes and each variable's place; a variable is one piece, or, along
// the record dimension, a piece a record, every record's pieces together.
// Only the header is read to open one, then the runs of bytes a box needs.
// (netCDF-4's files are HDF5: hdfstore.cpp.)
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "arraystore.hpp"

namespace blit {

struct NetcdfHeader {
    int version = 0;  // 1, 2 or 5
    u64 records = 0;
    u64 record_size = 0;  // bytes from one record to the next
    std::vector<ArrayNode> nodes;  // ("/" with the file's attributes, then the variables, in the file's order)
    std::vector<u64> begin;        // each node's first byte (0 for "/")
};
// A header read from the file's first bytes: 1 read, 0 not one (*why), and
// -1 when it goes on past them (more are to be given). `size`: the file's
// (the records counted from it, where the writer left the count open; ~0 not known).
int netcdf_header(std::string_view bytes, u64 size, NetcdfHeader* out, std::string* why);
std::shared_ptr<ArrayStore> netcdf_store(NetcdfHeader h, ArrayReadAt read);

}  // namespace blit
