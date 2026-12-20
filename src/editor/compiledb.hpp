#pragma once
// A compile database made as clangd takes it (appcmake.cpp gives clangd
// the copy): its commands without GCC's own flags and without a macOS
// SDK's C headers named as an include folder.
#include <string>

namespace blit {

// A compile database's commands without the flags GCC has and clangd does
// not ("Unknown argument" errors on every file): "" when it has none.
std::string db_without_gcc_flags(const std::string& text);

// A compile database's commands without the SDK's C headers as one of
// their include folders: "" when none has them.
std::string db_without_sdk_includes(const std::string& text);

}  // namespace blit
