// Files mapped and guarded by several threads at once (mapguard.hpp), each
// of its own length, of a file shorter than that: each still reads to its
// end, zeros where there is no file. (Longer than the file from the start,
// not cut short after: macOS keeps the pages it had. Two threads once took the same slot, one
// mapping left with the other's length: a page past it ended the program.)
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "mapguard.hpp"
#include "scratch.hpp"

using namespace blit;

int main() {
    constexpr int kThreads = 8, kRounds = 100, kMaps = 60;
    const size_t page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    std::atomic<int> at{0}, bad{0};
    std::vector<std::thread> threads;
    for (int k = 0; k < kThreads; ++k)
        threads.emplace_back([&, k] {
            std::string name = scratch_name("mapguard-XXXXXX");
            const int fd = ::mkstemp(name.data());
            if (fd < 0) return void(++bad);
            ::unlink(name.c_str());
            const size_t len = page * static_cast<size_t>(k + 1);
            std::vector<void*> maps(kMaps);
            for (int round = 0; round < kRounds; ++round) {
                for (void*& m : maps)
                    if (m = ::mmap(nullptr, len, PROT_READ, MAP_PRIVATE, fd, 0); m == MAP_FAILED) return void(++bad);
                // (All of them at once.)
                ++at;
                while (at.load() < (round + 1) * kThreads && !bad) {}
                for (void* m : maps) guard_mapping(m, len);
                for (void* m : maps) {
                    const volatile char* c = static_cast<const char*>(m);
                    for (size_t p = 0; p < len; p += page)
                        if (c[p] != 0) ++bad;
                    unguard_mapping(m);
                    ::munmap(m, len);
                }
            }
            ::close(fd);
        });
    for (std::thread& t : threads) t.join();
    if (bad) return std::printf("FAIL: a mapping past its file's end did not read as zeros, or could not be made\n"), 1;
    std::printf("mapguard: ok\n");
    return 0;
}
