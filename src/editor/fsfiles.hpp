#pragma once

// The files in a filesystem image off a board (LittleFS, SPIFFS, FAT), read
// by blit itself (nest.hpp's readers), so that no mklittlefs, mkspiffs or
// mtools is needed; under a FAT, ESP-IDF's wear levelling is undone first
// (flashwear.hpp), however far it has moved the sectors. Pure: bytes in.

#include <memory>
#include <string>

#include "archive.hpp"
#include "fsimage.hpp"

namespace blit {

bool fs_image_files(std::shared_ptr<const std::string> bytes, FsKind kind, Archive* out, std::string* why);

}  // namespace blit
