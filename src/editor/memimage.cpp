#include "memimage.hpp"

#include <charconv>
#include <cstdio>
#include <format>
#include <string_view>

#include "elf.hpp"
#include "fsio.hpp"
#include "memtext.hpp"

namespace blit {

namespace {

constexpr const char* kUsage = "usage: blit --memory-image ELF FILE [--width 32] [--base ADDRESS] [--words COUNT]";

bool number(std::string_view s, u64* out) {
    const bool hex = s.starts_with("0x") || s.starts_with("0X");
    if (hex) s.remove_prefix(2);
    const auto [end, bad] = std::from_chars(s.data(), s.data() + s.size(), *out, hex ? 16 : 10);
    return bad == std::errc() && end == s.data() + s.size();
}

}  // namespace

bool mem_image_args(const std::vector<std::string>& args, MemImageAsk* out, std::string* why) {
    *out = {};
    std::vector<std::string> files;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (!a.starts_with("--")) {
            files.push_back(a);
            continue;
        }
        if (a != "--width" && a != "--base" && a != "--words") return *why = a + " is not known\n" + kUsage, false;
        u64 n = 0;
        if (i + 1 >= args.size() || !number(args[i + 1], &n)) return *why = a + " needs a number (512, 0x80000000)", false;
        ++i;
        if (a == "--base") {
            out->base = n;
        } else if (a == "--words") {
            if (!n || n > kMemMostWords) return *why = std::format("--words is from 1 to {}", kMemMostWords), false;
            out->words = n;
        } else {
            if (!n || n % 8 || n > 1024) return *why = "--width is a word's: 8, 16, 32, 64, ... (whole bytes, at most 1024)", false;
            out->bits = static_cast<u32>(n);
        }
    }
    if (files.size() != 2) return *why = kUsage, false;
    out->elf = files[0], out->to = files[1];
    return true;
}

bool mem_image_text(const MemImageAsk& ask, std::string elf, std::string* text, std::string* said, std::string* why) {
    const auto e = Elf::read(std::move(elf), why);
    if (!e) return false;
    MemProgram p;
    if (!(ask.words ? mem_from_elf(*e, ask.bits, static_cast<size_t>(ask.words), ask.base, &p, why) : mem_whole_elf(*e, ask.bits, ask.base, &p, why))) return false;
    *text = mem_hex(p.words, ask.bits);
    *said = std::format("{}: {} words of {} bits, from 0x{:08x}", ask.to, p.words.size(), ask.bits, p.base) + (p.left.empty() ? std::string() : " (left out: " + p.left + ")");
    return true;
}

int memory_image_main(int argc, char** argv) {
    const auto fail = [](const std::string& s) { return std::fprintf(stderr, "blit: error: %s\n", s.c_str()), 2; };
    MemImageAsk ask;
    std::string why, bytes, text, said, had;
    if (!mem_image_args({argv + 2, argv + argc}, &ask, &why)) return fail(why);
    if (!fs_read(ask.elf, &bytes, 1u << 30)) return fail(ask.elf + " cannot be read");
    if (!mem_image_text(ask, std::move(bytes), &text, &said, &why)) return fail(ask.elf + ": " + why);
    // (The same as before: let be, so that what reads it meanwhile, or is made from it, is not disturbed.)
    if (!fs_read(ask.to, &had, 1u << 30) || had != text) {
        const size_t slash = ask.to.rfind('/');
        if (slash != std::string::npos && slash && !fs_mkdirs(ask.to.substr(0, slash), &why)) return fail(ask.to + ": " + why);
        if (!fs_write(ask.to, text, &why)) return fail(ask.to + ": " + why);
    }
    std::printf("%s\n", said.c_str());
    return 0;
}

}  // namespace blit
