// The files of a CPU's function traces (tracecpu.hpp): a recording mapped
// from the disk or fetched from another machine, and where its functions
// are in the source: each program's and library's debug information
// (addrsrc.hpp), read as the first function of it is met.
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <map>
#include <memory>
#include <unordered_map>

#include "addrsrc.hpp"
#include "fsio.hpp"
#include "inflate.hpp"
#include "remote.hpp"
#include "tracecpu.hpp"
#include "traceview.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

constexpr u64 kFetchMost = 1ull << 30;     // (one file of another machine's, at most)
constexpr u64 kProgramMost = 256ull << 20;  // (a program of another machine's, fetched for its lines)
constexpr u64 kUnpackedMost = 8ull << 30;

// A file's bytes, here: where the disk has them.
class Mapped {
public:
    Mapped() = default;
    Mapped(const Mapped&) = delete;
    Mapped& operator=(const Mapped&) = delete;
    ~Mapped() {
        if (at_) ::munmap(at_, size_);
    }
    bool open(const std::string& path, std::string* why) {
        const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        struct stat st{};
        if (fd < 0 || ::fstat(fd, &st) != 0) {
            *why = std::strerror(errno);
            if (fd >= 0) ::close(fd);
            return false;
        }
        size_ = static_cast<size_t>(st.st_size);
        void* m = size_ ? ::mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, fd, 0) : nullptr;
        if (m == MAP_FAILED) *why = std::strerror(errno), m = nullptr, size_ = 0;
        ::close(fd);
        at_ = m;
        if (at_) ::madvise(at_, size_, MADV_SEQUENTIAL);
        return why->empty();
    }
    std::string_view bytes() const { return {static_cast<const char*>(at_), size_}; }

private:
    void* at_ = nullptr;
    size_t size_ = 0;
};

// The programs' own debug information.
class ProgramSources : public FunctionSources {
public:
    // near: a folder of the recording's machine to look for what it names
    // by its end only, and its folders out from there; host: that machine's,
    // "" here.
    ProgramSources(std::string near, std::string host, std::stop_token stop) : host_(std::move(host)), stop_(std::move(stop)) {
        for (int up = 0; up < 5 && near.size() > 1; ++up) {
            folders_.push_back(near);
            near = near.substr(0, near.rfind('/'));
        }
    }

    std::string at(const std::string& module, const std::string& id, u64 addr, const std::string& symbol) override {
        Program& p = program(module, id);
        if (!p.source || !p.source->has_debug()) return {};
        if (p.other) return named_in(p, symbol);
        // (Loaded where its first segment says, from address 0 if it may be anywhere.)
        return line_at(p, addr + p.base);
    }

    std::string named(const std::string& name, const std::string& function) override {
        Program& p = program(name, {});
        return p.source && p.source->has_debug() ? named_in(p, function) : std::string();
    }

    std::string whole(const std::string& file) override {
        if (host_.empty())
            for (const std::string& f : folders_)
                if (fs_kind(f + "/" + file) == 1) return f + "/" + file;
        return file;
    }

private:
    struct Program {
        std::shared_ptr<const AddrSource> source;
        u64 base = 0;
        bool other = false;  // (another build than the one traced: only names are the same)
        std::unordered_map<std::string, u64> names;
    };

    std::shared_ptr<const Elf> file(const std::string& path) const {
        std::string ignore;
        if (host_.empty()) return fs_kind(path) == 1 ? Elf::read_file(path, &ignore) : nullptr;
        if (path.starts_with("/usr/") || path.starts_with("/lib")) return nullptr;  // (the system's: no lines in them, and large)
        std::string bytes;
        if (!fs_read_whole(remote_prefix(host_) + path, &bytes, &ignore, kProgramMost, stop_)) return nullptr;
        return Elf::read(std::move(bytes), &ignore);
    }

    Program& program(const std::string& path, const std::string& id) {
        const auto [it, fresh] = programs_.try_emplace(path + "\n" + id);
        Program& p = it->second;
        if (!fresh) return p;
        std::shared_ptr<const Elf> elf;
        if (path.starts_with('/')) elf = file(path);
        const std::string_view last = path_leaf(path);
        const auto its = [&](const std::shared_ptr<const Elf>& e) { return e && (id.empty() || e->build_id() == id); };
        if (host_.empty() && !its(elf))  // (moved with the recording, or named from the folder it was run in)
            for (const std::string& f : folders_) {
                std::shared_ptr<const Elf> e = file(f + "/" + (path.starts_with('/') ? std::string(last) : path));
                if (its(e) || (!elf && e)) elf = std::move(e);
                if (its(elf)) break;
            }
        if (!elf) return p;
        p.other = !its(elf);
        auto source = std::make_shared<const AddrSource>(elf);
        if (const std::string own = elf->build_id(); host_.empty() && !source->has_debug() && own.size() > 2)  // (apart from it, where a distribution's debug packages put it)
            if (std::shared_ptr<const Elf> apart = file("/usr/lib/debug/.build-id/" + own.substr(0, 2) + "/" + own.substr(2) + ".debug")) source = std::make_shared<const AddrSource>(std::move(apart));
        p.source = std::move(source);
        u64 lowest = ~0ull;
        for (const ElfSegment& s : elf->segments())
            if (s.type == 1) lowest = std::min(lowest, s.vaddr);
        p.base = lowest == ~0ull ? 0 : lowest & ~u64{0xfff};
        return p;
    }

    static std::string_view path_leaf(std::string_view p) { return p.substr(p.find_last_of('/') + 1); }

    static std::string line_at(const Program& p, u64 addr) {
        const std::vector<SourceFrame> frames = p.source->lookup(addr);
        if (frames.empty() || frames.back().path.empty() || !frames.back().line) return {};
        return frames.back().path + ":" + std::to_string(frames.back().line);
    }

    // By the symbol's name, or as a profiler shows it: whole, or without its arguments.
    std::string named_in(Program& p, const std::string& name) {
        if (p.names.empty()) {
            for (const ElfSymbol& s : p.source->elf().symbols()) {
                if (s.type != 2 || s.name.empty()) continue;
                p.names.try_emplace(std::string(s.name), s.value);
                if (!s.name.starts_with("_Z") && !s.name.starts_with("_R")) continue;
                const std::string shown = demangled(s.name);
                p.names.try_emplace(trace_short_name(shown), s.value);
                p.names.try_emplace(shown, s.value);
            }
            p.names.try_emplace("", 0);
        }
        auto it = p.names.find(name);
        if (it == p.names.end()) it = p.names.find(trace_short_name(name));
        return it == p.names.end() || !it->second ? std::string() : line_at(p, it->second);
    }

    std::string host_;
    std::stop_token stop_;
    std::vector<std::string> folders_;
    std::map<std::string, Program> programs_;
};

std::string host_of(const std::string& path, std::string* there) {
    std::string host;
    *there = path;
    split_remote(path, &host, there);
    return host;
}

}  // namespace

bool is_uftrace_folder(const std::string& path) {
    std::string head, why;
    return !is_remote(path) && fs_kind(path) == 2 && fs_kind(path + "/info") == 1 && fs_kind(path + "/task.txt") == 1 && fs_read_range(path + "/info", 0, 8, 8, &head, &why, {}) && looks_like_uftrace(head);
}

std::string uftrace_folder_of(const std::string& path) {
    std::string at = path;
    while (at.size() > 1 && at.back() == '/') at.pop_back();
    if (!is_remote(at)) return is_uftrace_folder(at) ? at : is_uftrace_folder(parent_of(at)) ? parent_of(at) : std::string();
    // (There, by the names uftrace gives them, not asked of the machine.)
    const std::string_view last = std::string_view(at).substr(at.find_last_of('/') + 1);
    if (last.starts_with("uftrace.data") || last.ends_with(".uftrace")) return at;
    return last == "task.txt" || (last == "info" && parent_of(at).find("uftrace") != std::string::npos) ? parent_of(at) : std::string();
}

bool read_uftrace_folder(const std::string& folder, const TraceReading& reading, TraceIndex* out, TraceAbout* about, std::string* why) {
    std::string there;
    const std::string host = host_of(folder, &there);
    std::map<std::string, std::unique_ptr<Mapped>> mapped;
    std::map<std::string, std::string> fetched;
    std::string failed;
    UftraceFiles files;
    files.bytes = [&](const std::string& name) -> std::string_view {
        if (host.empty()) {
            std::unique_ptr<Mapped>& m = mapped[name];
            std::string ignore;
            if (!m) {
                m = std::make_unique<Mapped>();
                if (std::ranges::binary_search(files.names, name)) (void)m->open(folder + "/" + name, &ignore);
            }
            return m->bytes();
        }
        const auto [it, fresh] = fetched.try_emplace(name);
        std::string said;
        if (fresh && (files.names.empty() || std::ranges::binary_search(files.names, name)) && !fs_read_whole(folder + "/" + name, &it->second, &said, kFetchMost, reading.stop) && failed.empty() && (name == "info" || name.ends_with(".dat"))) failed = name + ": " + said;
        return it->second;
    };
    if (!host.empty() && !remote_for(folder, &there, 30'000)) return *why = remote_error(folder), false;
    for (const FsEntry& e : fs_list(folder))
        if (!e.dir) files.names.push_back(e.name);
    std::ranges::sort(files.names);
    ProgramSources sources(there, host, reading.stop);
    const bool ok = read_uftrace(files, &sources, reading, out, about, why);
    if (!failed.empty()) return *why = failed, false;
    return ok;
}

bool is_fxt_path(std::string_view path) {
    for (const std::string_view packed : {".gz", ".zst"})
        if (path.ends_with(packed)) path.remove_suffix(packed.size());
    return path.ends_with(".fxt") || path.ends_with(".ftf");
}

bool read_fxt_file(const std::string& path, const TraceReading& reading, TraceIndex* out, TraceAbout* about, std::string* why) {
    std::string head, ignore, there;
    const std::string host = host_of(path, &there);
    if (!is_fxt_path(path)) {
        if (!host.empty() || !fs_read_range(path, 0, 8, 8, &head, &ignore, reading.stop) || !looks_like_fxt(head)) return false;
    }
    Mapped m;
    std::string bytes, plain;
    if (host.empty() ? !m.open(path, why) : !fs_read_whole(path, &bytes, why, kFetchMost, reading.stop)) return false;
    std::string_view b = host.empty() ? m.bytes() : std::string_view(bytes);
    if (b.starts_with("\x1f\x8b")) {
        if (host.empty()) bytes = b;
        if (!gunzip(bytes, &plain, kUnpackedMost, why)) return false;
        b = plain;
    } else if (b.starts_with("\x28\xb5\x2f\xfd")) {
        u64 used = 0;
        if (!unpack_zstd(b, kUnpackedMost, &plain, &used, why)) return false;
        b = plain;
    }
    ProgramSources sources(parent_of(there), host, reading.stop);
    return read_fxt(b, &sources, reading, out, about, why);
}

}  // namespace blit
