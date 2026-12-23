// Checksums, CRCs and hashes (src/editor/checksum.hpp) against the values
// their catalogues and standards publish, and those found stored in files
// that other tools made (tests/nest, whose make.sh says which).
#include "checksum.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>

#include "nest.hpp"
#include "unpack.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, bool ok) {
    if (!ok) ++failed, std::printf("FAIL %s\n", what.c_str());
}
void same(const std::string& what, const std::string& is, const std::string& want) {
    if (is != want) ++failed, std::printf("FAIL %s: %s, not %s\n", what.c_str(), is.c_str(), want.c_str());
}
std::string dir;
std::string file(const std::string& name) {
    std::ifstream f(dir + "/" + name, std::ios::binary);
    std::string b(std::istreambuf_iterator<char>(f), {});
    check(name + " is there", !b.empty());
    return b;
}
std::string of(const char* kind, std::string_view bytes) { return check_text(*check_kind(kind), check_work(*check_kind(kind), bytes)); }

void values() {
    // (The CRC catalogue's "check": of the nine characters 123456789.)
    const std::map<std::string, std::string> want = {
        {"CRC-32", "0xCBF43926"}, {"CRC-32C", "0xE3069283"}, {"CRC-32/MPEG-2", "0x0376E6E7"}, {"CRC-32/BZIP2", "0xFC891918"}, {"CRC-32/JAMCRC", "0x340BC6D9"}, {"CRC-32, from 0", "0xD202D277"}, {"CRC-32/POSIX", "0x765E7680"},
        {"CRC-64/XZ", "0x995DC9BBDF1939FA"}, {"CRC-64/ECMA-182", "0x6C40DF5F0B497347"}, {"CRC-64/ISO", "0xB90956C775A41001"}, {"CRC-24", "0x21CF02"}, {"CRC-24/BLE", "0xC25A56"},
        {"CRC-16/ARC", "0xBB3D"}, {"CRC-16/MODBUS", "0x4B37"}, {"CRC-16/USB", "0xB4C8"}, {"CRC-16/XMODEM", "0x31C3"}, {"CRC-16/CCITT-FALSE", "0x29B1"}, {"CRC-16/KERMIT", "0x2189"}, {"CRC-16/X-25", "0x906E"},
        {"CRC-16/MCRF4XX", "0x6F91"}, {"CRC-16/GENIBUS", "0xD64E"}, {"CRC-16/UMTS", "0xFEE8"}, {"CRC-16/DNP", "0xEA82"}, {"CRC-8", "0xF4"}, {"CRC-8/MAXIM", "0xA1"}, {"CRC-8/J1850", "0x4B"}, {"CRC-8/AUTOSAR", "0xDF"}, {"CRC-8/NRSC-5", "0xF7"},
        {"CRC-32/STM32", "0x"}, {"Adler-32", "0x091E01DE"}, {"Fletcher-16", "0x1EDE"}, {"Sum of bytes", "0xDD"}, {"Sum of bytes, 16 bits", "0x01DD"}, {"Sum of bytes, 32 bits", "0x000001DD"}, {"Sum of bytes, negated", "0x23"}, {"XOR of bytes", "0x31"},
        {"MD5", "25f9e794323b453885f5181f1b624d0b"}, {"SHA-1", "f7c3bc1d808e04732adf679965ccc34ca7ae3441"},
    };
    for (const CheckKind& k : check_kinds())
        if (const auto w = want.find(k.name); w != want.end()) same(k.name, of(k.name, "123456789"), w->second);
        else check(std::string(k.name) + " has another check below", k.is != CheckKind::kCrc);
    same("SHA-224", of("SHA-224", "abc"), "23097d223405d8228642a477bda255b32aadbce4bda0b3f7e36c9da7");
    same("SHA-256", of("SHA-256", "abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    same("SHA-384", of("SHA-384", "abc"), "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7");
    same("SHA-512", of("SHA-512", ""), "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e");
    same("MD5 of nothing", of("MD5", ""), "d41d8cd98f00b204e9800998ecf8427e");
    same("Fletcher-32", of("Fletcher-32", "abcde"), "0xF04FC729");
    same("Fletcher-32, even", of("Fletcher-32", "abcdef"), "0x56502D2A");
    same("Sum of words", of("Sum of words", std::string_view("\1\0\0\0\xFF\xFF\xFF\xFF\5\0\0\0", 12)), "0x00000005");
    same("and negated", of("Sum of words, negated", std::string_view("\1\0\0\0\4\0\0\0", 8)), "0xFFFFFFFB");
    // (RFC 1071's own example: the sum is ddf2, its complement 220d.)
    same("Internet checksum", of("Internet checksum", std::string_view("\x00\x01\xf2\x03\xf4\xf5\xf6\xf7", 8)), "0x220D");
    // An STM32's unit takes the word 0x12345678 as MPEG-2 takes the bytes
    // 12 34 56 78: ST's own example for its reset value gives DF8A8A2B.
    same("an STM32's", of("CRC-32/STM32", "\x78\x56\x34\x12"), "0xDF8A8A2B");
    // Eight bytes a step, and a piece at a time, as one byte a time.
    std::string many;
    for (int i = 0; i < 3'000'001; ++i) many += static_cast<char>(i * 7 + (i >> 8));
    for (const CheckKind& k : check_kinds()) {
        if (k.is != CheckKind::kCrc || k.crc.words) continue;
        Crc c(k.crc);
        for (size_t i = 0; i < 100'000; ++i) c.add(std::string_view(many).substr(i, 1));
        c.add(std::string_view(many).substr(100'000));
        Crc one(k.crc);
        one.add(many);
        check(std::string(k.name) + " in pieces", c.value() == one.value() && !check_work(k, many).empty());
    }
    std::stop_source stop;
    stop.request_stop();
    check("stopped", check_work(*check_kind("SHA-256"), many, stop.get_token()).empty());
}

void typed() {
    const std::string v = "\xCB\xF4\x39\x26";
    for (const char* t : {"0xCBF43926", "cbf43926", " CB F4 39 26\n", "cb:f4:39:26", "CBF4_3926"}) check(std::string("typed ") + t, check_typed(t) == v);
    check("sha256sum's line", check_typed("cbf43926cbf43926  fw.bin") == v + v);
    check("BSD's line", check_typed("SHA256 (fw.bin) = cbf43926") == v);
    for (const char* t : {"", "0x", "123", "hello", "0xCBF4392G"}) check(std::string("not hex: ") + t, check_typed(t).empty());
}

// Each stored check of a file that says `what` and `kind`.
const StoredCheck* one(const std::vector<StoredCheck>& all, std::string_view what, std::string_view kind) {
    for (const StoredCheck& c : all)
        if (c.what.find(what) != std::string::npos && c.kind == kind) return &c;
    return nullptr;
}
bool good(const std::vector<StoredCheck>& all, std::string_view what, std::string_view kind) {
    const StoredCheck* const c = one(all, what, kind);
    return c && c->says == StoredCheck::kGood;
}
void list(const std::vector<StoredCheck>& all) {
    for (const StoredCheck& c : all) std::printf("  %llx+%llu %s, %s: %s / %s (%llx+%llu) %s\n", static_cast<unsigned long long>(c.at), static_cast<unsigned long long>(c.size), c.what.c_str(), c.kind.c_str(), c.stored.c_str(), c.worked.c_str(), static_cast<unsigned long long>(c.from), static_cast<unsigned long long>(c.len), c.note.c_str());
}

void stored() {
    struct Want {
        const char *file, *what, *kind;
    };
    for (const Want& w : {Want{"esp-app.bin", "its segments", "XOR of bytes"}, {"esp-app.bin", "all of it", "SHA-256"}, {"mcuboot.signed.bin", "MCUboot", "SHA-256"}, {"multi.uimage", "its header", "CRC-32"}, {"multi.uimage", "its data", "CRC-32"},
                          {"fit.itb", "FIT image: ", "SHA-256"}, {"fit.itb", "FIT image: ", "CRC-32"}, {"fit-outside.itb", "FIT image: ", "SHA-256"}, {"root.cpio.gz", "gzip", "CRC-32"}, {"root.zip", "zip: ", "CRC-32"}, {"packed/plain.xz", "xz", "its own"}}) {
        std::string b = file(w.file);
        const std::vector<StoredCheck> all = check_stored(b, {});
        const StoredCheck* const c = one(all, w.what, w.kind);
        check(std::string(w.file) + ": " + w.what + " " + w.kind, c && c->says == StoredCheck::kGood);
        if (!c) {
            list(all);
            continue;
        }
        // One bit of the stored value the other way: said to be wrong.
        if (std::string_view(w.kind) == "its own") b[b.size() / 2] ^= 1;
        else b[static_cast<size_t>(c->at)] ^= 1;
        const std::vector<StoredCheck> after = check_stored(b, {});
        const StoredCheck* const bad = one(after, w.what, w.kind);
        check(std::string(w.file) + " changed: " + w.what, (bad && bad->says == StoredCheck::kBad) || std::string_view(w.file).ends_with(".gz"));
    }
    // A whole flash and a card: what is in them is checked where it is.
    std::string out, why;
    u64 used = 0;
    const std::string flash = file("esp-flash.bin.xz"), card = file("card-gpt.img.xz");
    check("the flash unpacked", packing_of(flash)->unpack(flash, 1u << 30, &out, &used, &why));
    std::vector<StoredCheck> all = check_stored(out, {});
    check("a flash's partition table and program", good(all, "partition table", "MD5") && good(all, "ESP image: all of it", "SHA-256") && one(all, "partition table", "MD5")->from == 0x8000);
    out.clear();
    check("the card unpacked", packing_of(card)->unpack(card, 1u << 30, &out, &used, &why));
    all = check_stored(out, {});
    check("a card's two headers", good(all, "first header's", "CRC-32") && good(all, "backup header's", "CRC-32") && good(all, "the first header", "CRC-32") && good(all, "the backup header", "CRC-32"));
}

// Values nobody says are there.
void searched() {
    std::string body;
    for (u32 i = 0; i < 5000; ++i) body += static_cast<char>((i * 2654435761u) >> 21);
    const auto value = [&](const char* kind, std::string_view of, bool little) {
        std::string v = check_work(*check_kind(kind), of);
        return little ? std::string(v.rbegin(), v.rend()) : v;
    };
    const auto found = [&](const std::vector<StoredCheck>& all, const char* kind, u64 at, u64 from, u64 len) {
        const bool ok = std::ranges::any_of(all, [&](const StoredCheck& c) { return c.kind == kind && c.at == at && c.from == from && c.len == len; });
        if (!ok) list(all);
        return ok;
    };
    check("nothing is in noise", check_search(body, 0, body.size(), {}).empty());
    for (const char* kind : {"CRC-32", "CRC-32C", "CRC-32/MPEG-2", "CRC-32/STM32", "Sum of words"})
        for (const bool little : {true, false}) check(std::string("in the middle: ") + kind, found(check_search(body + value(kind, body, little) + std::string(600, '\xFF') + "more", 0, body.size() + 608, {}), kind, 5000, 0, 5000));
    for (const char* kind : {"CRC-16/MODBUS", "CRC-24/BLE", "CRC-32", "CRC-64/XZ", "MD5", "SHA-1", "SHA-256", "Fletcher-32"}) {
        const std::string b = "x" + body + value(kind, "x" + body, false);
        check(std::string("at the end: ") + kind, found(check_search(b, 0, b.size(), {}), kind, 5001, 0, 5001));
    }
    // U-Boot's settings: the CRC first, with or without a flag byte, of a
    // block of whole 4 KB with something else after it.
    std::string env = body.substr(0, 4096 - 5);
    env = value("CRC-32", env, true) + "\1" + env + body;
    check("at the start, of a block", found(check_search(env, 0, env.size(), {}), "CRC-32", 0, 5, 4091));
    // A piece's, kept somewhere else in the file.
    const std::string b = "head" + value("CRC-32", body, true) + "...." + value("SHA-256", body, false) + body;
    check("a piece's elsewhere", found(check_search(b, 44, 5000, {}), "CRC-32", 4, 44, 5000) && found(check_search(b, 44, 5000, {}), "SHA-256", 12, 44, 5000));
    check("a range past the end", check_search(b, 5000, 5000, {}).empty() && check_search("", 0, 0, {}).empty());
}

}  // namespace

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "tests/nest";
    values();
    typed();
    stored();
    searched();
    if (!failed) std::printf("checksum: ok\n");
    return failed != 0;
}
