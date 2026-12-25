#pragma once
// A file mapped into memory, guarded: another program can cut the file
// short underneath, and touching a page past its new end raises SIGBUS.
// Instead of dying (and taking the unsaved edits of every tab along), the
// handler here backs such a page with zeros and lets the read go on: what
// was lost shows as blanks. For every mapping of a file that is not
// blit's own (the editor's buffers, a table's CSV), from its mmap until
// just before its munmap.
#include <cstddef>

namespace blit {

#if defined(_WIN32)  // (a file is read there, not mapped: src/agent/windows/posix.cpp)
inline void guard_mapping(const void*, std::size_t) {}
inline void unguard_mapping(const void*) {}
#else
void guard_mapping(const void* base, std::size_t len);
void unguard_mapping(const void* base);
#endif

}  // namespace blit
