#include "programlook.hpp"

#include <algorithm>
#include <cstring>
#include <deque>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

#include "fsio.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMost = 64u << 20;  // (a symbol table or a list of commands larger than this is not read)
constexpr u64 kTable = 8u << 20;  // (and a table of sections or segments: no program's nears it)

bool read_at(int fd, u64 off, void* into, u64 n) { return ::pread(fd, into, n, static_cast<off_t>(off)) == static_cast<ssize_t>(n); }

// A table of `count` entries of `size` bytes, each at least `least`, read
// whole (false: it is none, or its sizes are no program's).
bool read_table(int fd, u64 off, u32 size, u32 least, u32 count, std::vector<u8>* out) {
    const u64 all = static_cast<u64>(size) * count;
    if (size < least || !count || all > kTable) return false;
    out->resize(all);
    return read_at(fd, off, out->data(), all);
}

u32 u16_at(const u8* p) { return static_cast<u32>(p[0] | p[1] << 8); }
u32 u32_at(const u8* p) { return static_cast<u32>(p[0]) | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16 | static_cast<u32>(p[3]) << 24; }
u64 u64_at(const u8* p) { return static_cast<u64>(u32_at(p)) | static_cast<u64>(u32_at(p + 4)) << 32; }

}  // namespace

bool binary_reads_input(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    auto at = [&](u64 off, void* into, u64 n) { return read_at(fd, off, into, n); };
    auto reader = [](std::string_view name) {
        while (name.starts_with('_') && !name.starts_with("_Z") && !name.starts_with("__stdinp")) name.remove_prefix(1);  // (Mach-O's names start with _)
        if (name.starts_with("_Z")) return name == "_ZSt3cin" || name == "_ZSt4wcin" || name == "_ZNSt3__13cinE" || name == "_ZNSt3__14wcinE";
        if (const size_t v = name.find('@'); v != std::string_view::npos) name = name.substr(0, v);
        return name == "stdin" || name == "__stdinp" || name == "scanf" || name == "isoc99_scanf" || name == "isoc23_scanf" || name == "getchar" || name == "gets";
    };
    bool found = false;
    std::vector<u8> head(64);
    if (at(0, head.data(), 64) && std::memcmp(head.data(), "\x7f" "ELF\x02\x01", 6) == 0) {
        // ELF, 64-bit, little-endian: the dynamic symbols (else all of them), those not defined here.
        const u64 shoff = u64_at(&head[40]);
        const u32 shentsize = u16_at(&head[58]), shnum = u16_at(&head[60]);
        std::vector<u8> sh;
        if (read_table(fd, shoff, shentsize, 64, shnum, &sh)) {
            auto section = [&](u32 i) { return &sh[static_cast<size_t>(i) * shentsize]; };
            i64 sym = -1;
            bool dynamic = false;
            for (u32 i = 0; i < shnum; ++i) {
                const u32 type = u32_at(section(i) + 4);
                if (type == 11) sym = i, dynamic = true;  // SHT_DYNSYM
                else if (type == 2 && sym < 0) sym = i;  // SHT_SYMTAB
            }
            if (sym >= 0) {
                const u8* s = section(static_cast<u32>(sym));
                const u32 link = u32_at(s + 40);
                const u64 off = u64_at(s + 24), size = u64_at(s + 32);
                if (link < shnum && size <= kMost && u64_at(section(link) + 32) <= kMost) {
                    std::vector<u8> syms(size), strs(u64_at(section(link) + 32));
                    if (at(off, syms.data(), size) && at(u64_at(section(link) + 24), strs.data(), strs.size()))
                        for (u64 i = 0; i + 24 <= size && !found; i += 24) {
                            const u32 name = u32_at(&syms[i]);
                            // (Defined here: not one of its libraries', unless it is a library's
                            // object copied into the program, as the linker copies C's stdin and
                            // C++'s std::cin into one that uses them: an object among the dynamic
                            // symbols, with a place in the program's own .bss.)
                            const bool copied = dynamic && (syms[i + 4] & 0xF) == 1;  // STT_OBJECT
                            if ((u16_at(&syms[i + 6]) != 0 && !copied) || name >= strs.size()) continue;
                            const char* n = reinterpret_cast<const char*>(&strs[name]);
                            found = reader(std::string_view(n, ::strnlen(n, strs.size() - name)));
                        }
                }
            }
        }
    } else {
        // Mach-O, 64-bit (or a universal file's slices): LC_SYMTAB's symbols that are undefined and external.
        std::vector<u64> slices;
        if (u32_at(head.data()) == 0xBEBAFECA) {  // FAT_MAGIC, big-endian
            const u32 n = std::min<u32>(__builtin_bswap32(u32_at(&head[4])), 8);
            std::vector<u8> arch(static_cast<size_t>(n) * 20);
            if (at(8, arch.data(), arch.size()))
                for (u32 i = 0; i < n; ++i) slices.push_back(__builtin_bswap32(u32_at(&arch[i * 20 + 8])));
        } else {
            slices.push_back(0);
        }
        for (const u64 base : slices) {
            u8 mh[32];
            if (found || !at(base, mh, 32) || u32_at(mh) != 0xFEEDFACF) continue;
            const u32 ncmds = u32_at(mh + 16), sizeofcmds = u32_at(mh + 20);
            if (sizeofcmds > kMost) continue;
            std::vector<u8> cmds(sizeofcmds);
            if (!at(base + 32, cmds.data(), sizeofcmds)) continue;
            u64 off = 0;  // (each command's size is the file's word: no sum of them wraps)
            for (u32 i = 0; i < ncmds && off + 8 <= sizeofcmds && !found; ++i) {
                const u32 cmd = u32_at(&cmds[off]), size = u32_at(&cmds[off + 4]);
                if (cmd == 2 && off + 24 <= sizeofcmds) {  // LC_SYMTAB
                    const u32 symoff = u32_at(&cmds[off + 8]), nsyms = u32_at(&cmds[off + 12]), stroff = u32_at(&cmds[off + 16]), strsize = u32_at(&cmds[off + 20]);
                    if (static_cast<u64>(nsyms) * 16 > kMost || strsize > kMost) break;
                    std::vector<u8> syms(static_cast<size_t>(nsyms) * 16), strs(strsize);
                    if (!at(base + symoff, syms.data(), syms.size()) || !at(base + stroff, strs.data(), strsize)) break;
                    for (u32 k = 0; k < nsyms && !found; ++k) {
                        const u8* s = &syms[static_cast<size_t>(k) * 16];
                        const u32 name = u32_at(s);
                        if ((s[4] & 0xE0) || (s[4] & 0x0E) != 0 || !(s[4] & 0x01) || name >= strsize) continue;  // (a debugger's entry, defined here, or not external)
                        const char* n = reinterpret_cast<const char*>(&strs[name]);
                        found = reader(std::string_view(n, ::strnlen(n, strsize - name)));
                    }
                }
                if (size < 8) break;
                off += size;
            }
        }
    }
    ::close(fd);
    return found;
}

std::string core_program(const std::string& core) {
    if (core.empty() || is_remote(core)) return {};
    const int fd = ::open(core.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    auto at = [&](u64 off, void* into, u64 n) { return read_at(fd, off, into, n); };
    std::string fname;
    std::vector<std::string> files;
    u8 h[64];
    if (at(0, h, 64) && std::memcmp(h, "\x7f" "ELF\x02\x01", 6) == 0 && u16_at(&h[16]) == 4) {  // (64-bit, little-endian, ET_CORE)
        const u64 phoff = u64_at(&h[32]);
        const u32 phentsize = u16_at(&h[54]), phnum = u16_at(&h[56]);
        std::vector<u8> ph;
        if (read_table(fd, phoff, phentsize, 56, phnum, &ph))
            for (u32 i = 0; i < phnum; ++i) {
                const u8* p = &ph[static_cast<size_t>(i) * phentsize];
                if (u32_at(p) != 4) continue;  // PT_NOTE
                const u64 off = u64_at(p + 8), size = u64_at(p + 32);
                if (size > (16u << 20)) continue;
                std::vector<u8> notes(size);
                if (!at(off, notes.data(), size)) continue;
                for (u64 k = 0; k + 12 <= size;) {
                    const u32 namesz = u32_at(&notes[k]), descsz = u32_at(&notes[k + 4]), type = u32_at(&notes[k + 8]);
                    const u64 desc = k + 12 + ((namesz + 3) & ~3u);
                    if (desc + descsz > size) break;
                    const u8* d = &notes[desc];
                    if (type == 3 && descsz >= 56) {  // NT_PRPSINFO: pr_fname after 40 bytes
                        const char* n = reinterpret_cast<const char*>(d + 40);
                        fname.assign(n, ::strnlen(n, 16));
                    } else if (type == 0x46494c45 && descsz >= 16) {  // NT_FILE: count, page size, count (start, end, offset), then the names
                        const u64 count = u64_at(d);
                        u64 name = 16 + count * 24;
                        for (u64 c = 0; c < count && name < descsz; ++c) {
                            const char* n = reinterpret_cast<const char*>(d + name);
                            const size_t len = ::strnlen(n, descsz - name);
                            files.emplace_back(n, len);
                            name += len + 1;
                        }
                    }
                    k = desc + ((descsz + 3) & ~3u);
                }
            }
    }
    ::close(fd);
    for (const std::string& f : files)
        if (!fname.empty() && path_base(f).starts_with(fname)) return f;
    return files.empty() ? std::string() : files.front();
}

SourceKinds source_kinds(const std::string& root, size_t most) {
    constexpr int kDeep = 5;
    SourceKinds is;
    std::deque<std::pair<std::string, int>> dirs{{root, 0}};
    size_t seen = 0;
    while (!dirs.empty() && !(is.cxx && is.ada)) {
        const auto [dir, depth] = std::move(dirs.front());
        dirs.pop_front();
        for (const FsEntry& e : fs_list(dir)) {
            if (++seen > most) return is.cxx = true, is;
            const std::string& n = e.name;
            if (e.dir) {
                if (depth < kDeep && !n.starts_with('.') && !n.starts_with("build") && !n.starts_with("cmake-build") && n != "node_modules" && n != "CMakeFiles") dirs.emplace_back(dir + "/" + n, depth + 1);
                continue;
            }
            const size_t dot = n.rfind('.');
            if (dot == std::string::npos) continue;
            const std::string_view ext = std::string_view(n).substr(dot + 1);
            for (const std::string_view x : {"cpp", "cc", "cxx", "c++", "cppm", "ixx", "hpp", "hh", "hxx", "hip", "cu", "mm"}) is.cxx |= ext == x;
            for (const std::string_view x : {"adb", "ads", "gpr"}) is.ada |= ext == x;
        }
    }
    return is;
}

}  // namespace blit
