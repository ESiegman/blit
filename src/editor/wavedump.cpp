#include "wavedump.hpp"

#include "fsio.hpp"
#include "remote.hpp"
#include "wave.hpp"

namespace blit {

namespace {

constexpr u64 kMostDump = 2048ull << 20;  // of memory
constexpr u64 kMostFetch = 512ull << 20;  // of a dump on another machine

}  // namespace

std::shared_ptr<const Wave> wave_dump_read(const std::string& path, std::stop_token stop, std::string* why) {
    auto w = std::make_shared<Wave>();
    if (is_remote(path)) {
        const auto fetch = [&](std::stop_token s, std::string* bytes, std::string* no) { return fs_read_whole(path, bytes, no, kMostFetch, s); };
        WaveLoad load(w, fetch, project_state(parent_of(path), "waves"), kMostDump);
        load.wait();
    } else {
        std::string head;
        if (!fs_read_range(path, 0, kDumpHead, kDumpHead, &head, why, stop)) return nullptr;
        if (dump_kind(head) == DumpKind::kFst) {
            read_fst(w.get(), path, kMostDump, stop);
        } else {
            WaveLoad::ReadAt read;
            u64 size = 0;
            if (!WaveLoad::local_file(path, &read, &size, why)) return nullptr;
            WaveLoad load(w, read, size, kMostDump);
            load.wait();
        }
    }
    if (!w->error.empty()) return *why = w->error, nullptr;
    if (w->vars.empty()) return *why = "no signals in it", nullptr;
    return w;
}

}  // namespace blit
