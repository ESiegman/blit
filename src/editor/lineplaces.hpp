#pragma once
// The places in the sources that each line of a compiler's output is of (its
// assembly's in asm.hpp, an IR's in ir.hpp): the file and the line, and,
// where the compiler says it, the call that code was inlined at, that one's
// call, and so on out. What links the source, the IR and the assembly
// beside each other (AsmFeature::asm_marks): a place chosen in one lights
// every line of the others that is of it, so each copy of a function
// inlined or a loop unrolled.
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// Whether a path a compiler names is the file compiled: the same, or (a
// relative one) its end.
inline bool same_source(std::string_view named, std::string_view source) {
    if (named.empty()) return false;
    if (named == source) return true;
    if (named.starts_with("./")) named.remove_prefix(2);
    return source.ends_with(named) && (source.size() == named.size() || source[source.size() - named.size() - 1] == '/');
}

struct LinePlaces {
    struct Place {
        u32 file = 0, line = 0;  // (an index into files; from 1)
        bool operator==(const Place&) const = default;
    };
    std::vector<std::string> files;  // as the compiler names them; once settled, "" for the file compiled and full paths
    std::vector<Place> at;           // the lines' places in turn, each line's from the innermost out
    std::vector<u32> ends;           // for each line, where its places end in `at`

    // A file's index, by its name (added, the first time).
    u32 file(std::string_view name) {
        if (last_ < files.size() && files[last_] == name) return last_;
        for (last_ = 0; last_ < files.size() && files[last_] != name;) ++last_;
        if (last_ == files.size()) files.emplace_back(name);
        return last_;
    }
    // A place more of the line being read (none for line 0: the compiler's own code), and that line done.
    void add(u32 file, u32 line) {
        if (line) at.push_back({file, line});
    }
    void line_done() { ends.push_back(static_cast<u32>(at.size())); }

    std::span<const Place> of(size_t line) const {
        if (line >= ends.size()) return {};
        const u32 from = line ? ends[line - 1] : 0;
        return std::span(at).subspan(from, ends[line] - from);
    }

    // A file's name as settle leaves it.
    static std::string settled(const std::string& f, std::string_view source, const std::string& dir, const std::string& prefix = {}) {
        return same_source(f, source) ? std::string() : prefix + std::filesystem::path(f.starts_with('/') ? f : dir + "/" + f).lexically_normal().string();
    }
    // The files' names made ones to compare: "" for the one compiled
    // (`source`, its full path), the others' full paths, those named from
    // the folder the compiler ran in (`dir`) too, with what a path on that
    // machine starts with (`prefix`: ssh://host).
    void settle(std::string_view source, const std::string& dir, const std::string& prefix = {}) {
        LinePlaces one;  // (two names of a file are one now)
        std::vector<u32> now;
        for (const std::string& f : files)
            now.push_back(one.file(settled(f, source, dir, prefix)));
        for (Place& p : at) p.file = now[p.file];
        files = std::move(one.files);
        last_ = 0;
    }

private:
    u32 last_ = 0;
};

}  // namespace blit
