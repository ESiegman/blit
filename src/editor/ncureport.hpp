#pragma once
// An Nsight Compute report (.ncu-rep, or .ncu-repz: the same packed with
// zstd) read into the Compute tab's model (compute.hpp), with nothing of
// NVIDIA's needed: each kernel's (or range's) metrics, laid out by the
// sections the report carries itself, so that a section NVIDIA or the user
// adds appears unchanged; its rules' advice, with the speedup each expects;
// its rooflines. The file is "NVR\0" and protobuf messages, each after its
// length, as the .proto files Nsight Compute installs describe them
// (extras/FileFormat); the fields used are numbered in ncureport.cpp.
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>

#include "compute.hpp"

namespace blit {

bool is_ncu_path(std::string_view path);  // .ncu-rep, .ncu-repz
bool looks_like_ncu(std::string_view head);
// `name`: the file's, where the report names no program. Null with *why when
// it is not one, or stopped (*why empty).
std::unique_ptr<ComputeModel> ncu_load(std::string_view bytes, const std::string& name, std::stop_token stop, std::string* why);

// Pieces of it, for the tests:
// "@section:Id:The text@" and "@url:The text:https://…@" as plain text.
std::string ncu_plain(std::string_view message);
// What a metric's value counts, told from its name: "%", "ns", "B/s", "" not known.
std::string ncu_unit(std::string_view metric);

}  // namespace blit
