#pragma once
// What is inside a firmware image as a tree to browse (treehost.hpp's
// "fw://IMAGE/" addresses): the parts nest.hpp finds in it, each a file with
// its bytes and, where it holds files (a filesystem, an archive, a packed
// stream, a boot image), a folder with them. An image that is one such thing
// from end to end is that folder. Read once into memory, and again when the
// image has changed.
#include <memory>
#include <string>

#include "treehost.hpp"

namespace blit {

// The parts' names: what the image's partition table calls each, else what
// it is and where ("SquashFS@0x40000"), its bytes under the same name with
// the ending such a file has. What a packed stream or a boot image holds is
// looked in too, beside it ("kernel" and "kernel.d/").
std::shared_ptr<TreeHost> fw_tree(const std::string& image);

}  // namespace blit
