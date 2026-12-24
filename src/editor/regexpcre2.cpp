// The system's PCRE2 as a program of blit's (regexengines.hpp): the library
// is loaded, not linked, so that blit needs none; its functions are declared
// here with the constants of pcre2.h, which are part of its stable ABI.
#include <dlfcn.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include "fsio.hpp"
#include "regexengines.hpp"

namespace blit {

namespace {

constexpr uint32_t kUtf = 0x00080000u, kMatchInvalidUtf = 0x04000000u;                // PCRE2_UTF, PCRE2_MATCH_INVALID_UTF
constexpr uint32_t kAnchored = 0x80000000u, kNotEmptyAtStart = 0x00000008u;           // PCRE2_ANCHORED, PCRE2_NOTEMPTY_ATSTART
constexpr uint32_t kInfoNameCount = 17, kInfoNameEntrySize = 18, kInfoNameTable = 19;  // PCRE2_INFO_...
constexpr uint32_t kConfigVersion = 11;                                               // PCRE2_CONFIG_VERSION
constexpr int kNoMatch = -1;                                                          // PCRE2_ERROR_NOMATCH
constexpr size_t kUnset = ~size_t{0};

struct Pcre2 {
    int (*config)(uint32_t, void*) = nullptr;
    void* (*compile)(const u8*, size_t, uint32_t, int*, size_t*, void*) = nullptr;
    void* (*match_data)(const void*, void*) = nullptr;
    int (*match)(const void*, const u8*, size_t, size_t, uint32_t, void*, void*) = nullptr;
    size_t* (*ovector)(void*) = nullptr;
    uint32_t (*ovector_count)(void*) = nullptr;
    int (*pattern_info)(const void*, uint32_t, void*) = nullptr;
    int (*error_message)(int, u8*, size_t) = nullptr;

    bool load() {
        void* lib = nullptr;
        for (const char* n : {"libpcre2-8.so.0", "libpcre2-8.so", "libpcre2-8.0.dylib", "/opt/homebrew/lib/libpcre2-8.0.dylib", "/usr/local/lib/libpcre2-8.0.dylib", "/opt/local/lib/libpcre2-8.0.dylib"})
            if ((lib = dlopen(n, RTLD_NOW | RTLD_LOCAL))) break;
        if (!lib) return false;
        auto get = [&](auto* f, const char* name) {
            *f = reinterpret_cast<std::remove_pointer_t<decltype(f)>>(dlsym(lib, name));
            return *f != nullptr;
        };
        return get(&config, "pcre2_config_8") && get(&compile, "pcre2_compile_8") && get(&match_data, "pcre2_match_data_create_from_pattern_8") && get(&match, "pcre2_match_8") &&
               get(&ovector, "pcre2_get_ovector_pointer_8") && get(&ovector_count, "pcre2_get_ovector_count_8") && get(&pattern_info, "pcre2_pattern_info_8") &&
               get(&error_message, "pcre2_get_error_message_8");
    }
};

}  // namespace

int regex_pcre2_main(const char* pattern_file, const char* text_file) {
    std::string pattern, text;
    if (!fs_read(pattern_file, &pattern, 1u << 20) || !fs_read(text_file, &text, 64u << 20)) return std::fprintf(stderr, "could not read the pattern or the text\n"), 1;
    Pcre2 re;
    if (!re.load()) return std::printf("n the PCRE2 library (libpcre2-8)\n"), 0;
    char version[64] = {};
    if (re.config(kConfigVersion, version) > 0) std::printf("v PCRE2 %.*s\n", static_cast<int>(std::string_view(version).find(' ')), version);
    auto message = [&](int code) {
        u8 b[256] = {};
        re.error_message(code, b, sizeof b);
        return std::string(reinterpret_cast<const char*>(b));
    };
    auto bytes = [](const std::string& s) { return reinterpret_cast<const u8*>(s.data()); };
    int code = 0;
    size_t at = 0;
    void* rx = re.compile(bytes(pattern), pattern.size(), kUtf | kMatchInvalidUtf, &code, &at, nullptr);
    if (!rx) return std::printf("e %zu %s\n", at, message(code).c_str()), 0;
    void* data = re.match_data(rx, nullptr);
    std::vector<std::string> names(re.ovector_count(data));
    uint32_t count = 0, entry = 0;
    const u8* table = nullptr;
    re.pattern_info(rx, kInfoNameCount, &count);
    if (count) {
        re.pattern_info(rx, kInfoNameEntrySize, &entry), re.pattern_info(rx, kInfoNameTable, &table);
        for (uint32_t i = 0; i < count; ++i, table += entry)  // (each: its number in two bytes, then its name)
            if (const size_t n = static_cast<size_t>(table[0]) << 8 | table[1]; n < names.size()) names[n] = reinterpret_cast<const char*>(table + 2);
    }
    // (As pcre2demo and Perl go on: after an empty match, one that is not
    // empty is looked for at the same place, before the next character.)
    size_t from = 0, found = 0;
    bool empty = false;
    while (from <= text.size()) {
        const int got = re.match(rx, bytes(text), text.size(), from, empty ? kAnchored | kNotEmptyAtStart : 0, data, nullptr);
        if (got == kNoMatch) {
            if (!empty) break;
            empty = false;
            for (++from; from < text.size() && (static_cast<u8>(text[from]) & 0xC0) == 0x80;) ++from;
            continue;
        }
        if (got < 0) return std::printf("x %s\n", message(got).c_str()), 0;
        if (found++ == kRegexMost) return std::printf("more\n"), 0;
        const size_t* const o = re.ovector(data);
        std::printf("m %zu %zu\n", o[0], o[1]);
        for (size_t g = 1; g < names.size(); ++g) {
            const bool in = static_cast<int>(g) < got && o[2 * g] != kUnset;
            std::printf("g %s %lld %lld\n", names[g].empty() ? "-" : names[g].c_str(), in ? static_cast<long long>(o[2 * g]) : -1, in ? static_cast<long long>(o[2 * g + 1]) : -1);
        }
        empty = o[0] >= o[1];
        if (o[1] < from) break;  // (\K in a look-ahead: a match that ends before it starts)
        from = o[1];
    }
    return 0;
}

}  // namespace blit
