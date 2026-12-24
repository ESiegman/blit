#pragma once
// Files and folders carried between this machine and another (dropped on
// the tree, "Download…"): what is where they are to go looked at first, a
// free name beside it, and a folder copied with all under it. On a thread:
// each waits for the connection.
#include <stop_token>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// What is at a path, a link itself counted (0 nothing, 1 a file or
// anything else, 2 a folder); false with *why if that cannot be told (no
// connection), which is not the same as nothing.
[[nodiscard]] bool carry_there(const std::string& path, int* kind, std::string* why, std::stop_token stop);

// `name` numbered: "a (2).txt", "logs (2)", "a (2).tar.gz".
std::string carry_numbered(std::string_view name, int n, bool folder);

// The first of those not in `dir` yet, from 2 on ("" with *why).
std::string carry_free(const std::string& dir, const std::string& name, bool folder, std::string* why, std::stop_token stop);

// A file, or a folder and all under it, copied to `to` (made with the
// folders above it; files of the same names there are replaced). Links to
// files are copied as what they name. Links to folders are left out, as one
// that leads back up would be copied without end, and so is what is not a
// file (a socket, a link to nothing); both are counted. False with *why at
// the first that could not be read, listed or written.
struct Carried {
    size_t files = 0, left_out = 0;
};
[[nodiscard]] bool carry(const std::string& from, const std::string& to, Carried* done, std::string* why, std::stop_token stop);

}  // namespace blit
