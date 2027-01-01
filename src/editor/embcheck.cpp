// Embedded helpers that know no window: see embcheck.hpp.
#include "embcheck.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <optional>

#include "amount.hpp"
#include "strutil.hpp"
#include "json.hpp"
#include "svd.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }

std::string hex_text(u64 v) { return hex_u64(v, 8); }

bool ident_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

}  // namespace

// ---------------------------------------------------------------- serial frames

bool hex_bytes(std::string_view s, std::string* out) {
    out->clear();
    int half = -1;
    for (const char c : s) {
        if (c == ' ' || c == ',' || c == ':') continue;
        int v;
        if (c >= '0' && c <= '9') v = c - '0';
        else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
        else return false;
        if (half < 0) half = v;
        else out->push_back(static_cast<char>(half << 4 | v)), half = -1;
    }
    return half < 0;
}

u64 bytes_value(std::string_view b, bool big) {
    u64 v = 0;
    for (size_t i = 0; i < b.size() && i < 8; ++i) {
        const u64 byte = static_cast<u8>(b[big ? i : b.size() - 1 - i]);
        v = v << 8 | byte;
    }
    return v;
}

const std::vector<CrcKind>& crc_kinds() {
    static const std::vector<CrcKind> kinds = {
        {"crc8", 8, 0x07, 0, 0, false},
        {"crc8-j1850", 8, 0x1D, 0xFF, 0xFF, false},
        {"crc8-maxim", 8, 0x31, 0, 0, true},        // (1-Wire)
        {"crc8-sensirion", 8, 0x31, 0xFF, 0, false},
        {"crc16-ccitt", 16, 0x1021, 0xFFFF, 0, false},
        {"crc16-xmodem", 16, 0x1021, 0, 0, false},
        {"crc16-x25", 16, 0x1021, 0xFFFF, 0xFFFF, true},
        {"crc16-modbus", 16, 0x8005, 0xFFFF, 0, true},
        {"crc32", 32, 0x04C11DB7, 0xFFFFFFFF, 0xFFFFFFFF, true},   // (Ethernet's)
        {"crc32c", 32, 0x1EDC6F41, 0xFFFFFFFF, 0xFFFFFFFF, true},  // (Castagnoli)
        {"sum8", 8, 0, 0, 0, false, CrcKind::kSum},
        {"lrc", 8, 0, 0xFF, 0xFF, false, CrcKind::kSum},  // (what makes the sum of it all 0: Modbus ASCII)
        {"xor8", 8, 0, 0, 0, false, CrcKind::kXor},
    };
    return kinds;
}

u32 crc_of(const CrcKind& k, std::string_view bytes) {
    if (!k.bits) return 0;
    const u32 mask = k.bits >= 32 ? ~u32{0} : (u32{1} << k.bits) - 1;
    u32 c = k.init & mask;
    if (k.how != CrcKind::kCrc) {
        for (const char ch : bytes) c = k.how == CrcKind::kSum ? c + static_cast<u8>(ch) : c ^ static_cast<u8>(ch);
    } else if (k.reflect) {
        u32 poly = 0;
        for (u32 i = 0; i < k.bits; ++i) poly |= (k.poly >> i & 1) << (k.bits - 1 - i);
        for (const char ch : bytes) {
            c ^= static_cast<u8>(ch);
            for (int i = 0; i < 8; ++i) c = c & 1 ? (c >> 1) ^ poly : c >> 1;
        }
    } else {
        const u32 top = u32{1} << (k.bits - 1);
        for (const char ch : bytes) {
            c ^= static_cast<u32>(static_cast<u8>(ch)) << (k.bits - 8);
            for (int i = 0; i < 8; ++i) c = c & top ? (c << 1) ^ k.poly : c << 1;
        }
    }
    return (c ^ k.xorout) & mask;
}

u32 frame_crc(std::string_view name, std::string_view bytes) {
    for (const CrcKind& k : crc_kinds())
        if (k.name == name) return crc_of(k, bytes);
    return 0;
}

namespace {

// A decoder's "crc": a name, or an object with a "type", or with a "poly" of
// its own; numbers written as numbers or as "0x31".
bool crc_read(const json::Value& v, CrcKind* out, std::string* why) {
    const std::string type = str_lower(v.is_object() ? v["type"].str() : v.str());
    const auto num = [&](const char* key, u32 otherwise) {
        const json::Value n = v[key];
        return n.is_string() ? static_cast<u32>(std::strtoull(std::string(n.str()).c_str(), nullptr, 0)) : static_cast<u32>(n.integer(otherwise));
    };
    *out = {};
    if (v.is_object() && v["poly"].exists()) {
        out->name = type.empty() ? "crc" : type;
        out->bits = num("width", 0);
        if (out->bits != 8 && out->bits != 16 && out->bits != 24 && out->bits != 32) return *why = "a CRC's width is 8, 16, 24 or 32", false;
        out->poly = num("poly", 0), out->init = num("init", 0), out->xorout = num("xorout", 0);
        out->reflect = v["reflect"].boolean(false);
        return true;
    }
    if (type.empty()) return true;
    std::string names;
    for (const CrcKind& k : crc_kinds()) {
        if (k.name == type) return *out = k, true;
        names += (names.empty() ? "" : ", ") + k.name;
    }
    return *why = "no CRC called " + type + " (" + names + ")", false;
}

}  // namespace

bool frame_spec_read(const json::Value& v, const std::string& name, FrameSpec* out, std::string* why, bool apart) {
    FrameSpec s;
    s.name = name;
    if (!v.is_object()) return *why = name + ": a decoder is an object", false;
    if (!hex_bytes(v["start"].str(), &s.start)) return *why = name + ": start is hex bytes (\"AA 55\")", false;
    if (std::string no; !crc_read(v["crc"], &s.crc, &no)) return *why = name + ": " + no, false;
    if (v["crc"].is_object()) {
        s.crc_big = v["crc"]["endian"].str() == "big" || v["crc"]["endian"].str() == "be";
        s.crc_with_start = v["crc"]["start"].boolean(false);
    }
    if (v["most"].is_number()) s.most = static_cast<u32>(std::clamp<i64>(v["most"].integer(), 1, 1 << 20));
    bool any_length = false;
    for (const json::Value f : v["fields"]) {
        FrameField ff;
        ff.name = std::string(f["name"].str());
        std::string t = str_lower(f["type"].str());
        if (t.ends_with("be")) ff.big = true, t.resize(t.size() - 2);
        else if (t.ends_with("le")) t.resize(t.size() - 2);
        if (t.ends_with("_")) t.pop_back();
        if (t == "u8" || t == "i8" || t == "u16" || t == "i16" || t == "u32" || t == "i32" || t == "u64" || t == "i64") {
            ff.kind = t[0];
            ff.size = static_cast<u32>(std::atoi(t.c_str() + 1) / 8);
        } else if (t == "f32" || t == "f64") {
            ff.kind = 'f';
            ff.size = t == "f32" ? 4 : 8;
        } else if (t == "bytes" || t == "skip" || t == "text") {
            ff.kind = t == "bytes" ? 'b' : t == "skip" ? 's' : 'c';
            if (f["size"].is_number()) ff.size = static_cast<u32>(std::clamp<i64>(f["size"].integer(), 1, 65536));
            else if (f["size"].str() == "rest" || !f["size"].exists()) ff.size = 0, ff.rest = true;
            else return *why = name + ": " + ff.name + "'s size is a number of bytes, or \"rest\"", false;
        } else {
            return *why = name + ": " + ff.name + "'s type " + std::string(f["type"].str()) + " is none of u8 i8 u16 i16 u32 i32 u64 i64 f32 f64 (le or be), bytes, text, skip", false;
        }
        ff.length = f["length"].boolean(false);
        if (ff.length) {
            if (ff.kind != 'u' || any_length) return *why = name + ": one unsigned field may be the length", false;
            any_length = true;
            ff.adjust = f["adjust"].integer(0);
        }
        ff.scale = f["scale"].number(1);
        if (ff.name.empty() && ff.kind != 's') return *why = name + ": a field has no name", false;
        s.fields.push_back(std::move(ff));
    }
    if (s.fields.empty()) return *why = name + ": no fields", false;
    // (The least a frame of it takes: one longer than `most` would never come.)
    u64 least = s.start.size() + s.crc.size();
    bool varies = any_length;
    for (const FrameField& f : s.fields) least += f.rest ? 0 : f.size, varies |= f.rest;
    if (least > s.most) {
        if (v["most"].is_number()) return *why = name + ": its fields take " + std::to_string(least) + " bytes, and its most is " + std::to_string(s.most), false;
        s.most = static_cast<u32>(least) + (varies ? s.most : 0);
    }
    if (!apart && s.start.empty() && !any_length) return *why = name + ": no start bytes and no length field: frames cannot be told apart", false;
    *out = std::move(s);
    return true;
}

i64 FrameDecoder::frame_length() const {
    const u32 crc = spec_.crc.size();
    u64 at = spec_.start.size(), fixed = 0;
    i64 total = -2;  // (-2: not known from a length field yet)
    for (const FrameField& f : spec_.fields) {
        if (f.length) {
            if (buf_.size() < at + f.size) return 0;
            const i64 n = static_cast<i64>(bytes_value(std::string_view(buf_).substr(at, f.size), f.big)) + f.adjust;
            if (n < 0) return -1;
            total = static_cast<i64>(at + f.size) + n + crc;
        }
        if (!f.rest) at += f.size, fixed += f.size;
    }
    if (total == -2) {
        bool rest = false;
        for (const FrameField& f : spec_.fields) rest |= f.rest;
        if (rest) return -1;  // (a field of the rest with no length to end it: not one this reads)
        total = static_cast<i64>(at + crc);
    }
    if (total > static_cast<i64>(spec_.most) || total < static_cast<i64>(spec_.start.size() + fixed + crc)) return -1;
    return buf_.size() >= static_cast<u64>(total) ? total : 0;
}

namespace {

// A whole number times a field's scale, every digit of it: a double alone
// has 15 or so, and a u64 has 20.
std::string scaled_text(u64 raw, bool is_signed, double scale) {
    const bool minus = is_signed && static_cast<i64>(raw) < 0;
    const u64 n = minus ? ~raw + 1 : raw;
    if (scale > 0 && scale < 1e18) {
        if (u64 whole = 0; scale == std::floor(scale) && !__builtin_mul_overflow(n, static_cast<u64>(scale), &whole)) return (minus && whole ? "-" : "") + std::to_string(whole);
        // (0.1, 0.01, ... are what most scales are: the point moved.)
        double ten = 10;
        for (size_t places = 1; places <= 12; ++places, ten *= 10) {
            if (scale != 1 / ten) continue;
            std::string s = std::to_string(n);
            if (s.size() <= places) s.insert(0, places + 1 - s.size(), '0');
            s.insert(s.size() - places, 1, '.');
            s.resize(s.find_last_not_of('0') + 1);
            if (s.ends_with('.')) s.pop_back();
            return (minus ? "-" : "") + s;
        }
    }
    return std::format("{:.15g}", (is_signed ? static_cast<double>(static_cast<i64>(raw)) : static_cast<double>(raw)) * scale);
}

}  // namespace

std::string frame_value(const FrameField& f, std::string_view b) {
    char out[64];
    switch (f.kind) {
    case 'u':
    case 'i': {
        u64 raw = bytes_value(b, f.big);
        if (f.kind == 'i' && b.size() < 8 && b.size() && (raw >> (8 * b.size() - 1)) & 1) raw |= ~u64{0} << (8 * b.size());
        return scaled_text(raw, f.kind == 'i', f.scale);
    }
    case 'f': {
        const u64 raw = bytes_value(b, f.big);
        if (b.size() == 4) {  // (the fewest digits that say this float: 3.3, not 3.29999995)
            float x;
            const u32 r = static_cast<u32>(raw);
            std::memcpy(&x, &r, 4);
            const std::string s = std::format("{}", x);
            return f.scale == 1 ? s : std::format("{:.9g}", std::strtod(s.c_str(), nullptr) * f.scale);
        }
        double v = 0;
        std::memcpy(&v, &raw, 8);
        return f.scale == 1 ? std::format("{}", v) : std::format("{:.15g}", v * f.scale);
    }
    case 'c': {
        std::string s;
        for (const char c : b) {
            if (c == 0) break;
            s += c >= 32 && c < 127 ? c : '.';
        }
        return s;
    }
    default: {
        std::string s;
        for (const char c : b) {
            std::snprintf(out, sizeof out, "%s%02X", s.empty() ? "" : " ", static_cast<u8>(c));
            s += out;
        }
        return s;
    }
    }
}

void FrameDecoder::feed(std::string_view bytes, u64 ns, std::vector<FrameRow>* out) {
    buf_.append(bytes);
    for (;;) {
        // (To the next start: what is before it is no frame's.)
        if (!spec_.start.empty()) {
            const size_t s = buf_.find(spec_.start);
            if (s == std::string::npos) {
                const size_t keep = std::min(buf_.size(), spec_.start.size() - 1);
                skipped_ += buf_.size() - keep;
                buf_.erase(0, buf_.size() - keep);
                return;
            }
            skipped_ += s;
            buf_.erase(0, s);
        }
        const i64 n = frame_length();
        if (n == 0) {
            if (buf_.size() > spec_.most) buf_.erase(0, 1), ++skipped_;  // (cannot be one: past the longest)
            else return;
            continue;
        }
        if (n < 0) {
            buf_.erase(0, 1), ++skipped_;
            continue;
        }
        const std::string_view f(buf_.data(), static_cast<size_t>(n));
        FrameRow r;
        r.ns = ns;
        r.raw = std::string(f);
        const u32 crc = spec_.crc.size();
        if (crc) {
            const size_t from = spec_.crc_with_start ? 0 : spec_.start.size();
            const u32 want = crc_of(spec_.crc, f.substr(from, f.size() - crc - from));
            r.crc_ok = static_cast<u32>(bytes_value(f.substr(f.size() - crc), spec_.crc_big)) == want;
        }
        size_t at = spec_.start.size();
        const size_t end = f.size() - crc;
        for (const FrameField& fd : spec_.fields) {
            const size_t len = fd.rest ? (end > at ? end - at : 0) : fd.size;
            if (at + len > end) break;
            if (fd.kind != 's') r.fields.emplace_back(fd.name, frame_value(fd, f.substr(at, len)));
            at += len;
        }
        if (!r.crc_ok) {  // (perhaps no frame at all: looked for again a byte on)
            buf_.erase(0, 1), ++skipped_;
        } else {
            buf_.erase(0, static_cast<size_t>(n));
        }
        out->push_back(std::move(r));
    }
}

std::string frame_row_words(const std::string& name, const FrameRow& r) {
    std::string s = name + " ";
    for (const auto& [k, v] : r.fields) s += " " + k + "=" + v;
    if (!r.crc_ok) s += "  (CRC wrong)";
    return s;
}

bool macro_bytes(std::string_view t, std::string* out, std::string* why) {
    out->clear();
    if (t.starts_with("hex:")) {
        if (!hex_bytes(t.substr(4), out)) return *why = "not hex bytes: " + std::string(t.substr(4)), false;
        return true;
    }
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] != '\\' || i + 1 >= t.size()) {
            out->push_back(t[i]);
            continue;
        }
        const char c = t[++i];
        if (c == 'r') out->push_back('\r');
        else if (c == 'n') out->push_back('\n');
        else if (c == 't') out->push_back('\t');
        else if (c == '0') out->push_back('\0');
        else if (c == '\\') out->push_back('\\');
        else if (c == 'x' && i + 2 < t.size()) {
            std::string b;
            if (!hex_bytes(t.substr(i + 1, 2), &b)) return *why = "not a byte: \\x" + std::string(t.substr(i + 1, 2)), false;
            out->append(b);
            i += 2;
        } else {
            return *why = std::string("not an escape: \\") + c, false;
        }
    }
    return true;
}

// ---------------------------------------------------------------- STM32H7 DMA, caches and the MPU

std::string h7_ram(u64 a) {
    if (a < 0x10000) return "ITCM";
    if (a >= 0x20000000 && a < 0x20020000) return "DTCM";
    if (a >= 0x24000000 && a < 0x24080000) return "AXI SRAM";
    if (a >= 0x30000000 && a < 0x30020000) return "SRAM1";
    if (a >= 0x30020000 && a < 0x30040000) return "SRAM2";
    if (a >= 0x30040000 && a < 0x30048000) return "SRAM3";
    if (a >= 0x38000000 && a < 0x38010000) return "SRAM4";
    if (a >= 0x38800000 && a < 0x38801000) return "backup SRAM";
    return "";
}

namespace {

// The arguments of the call whose '(' is at `open`, split at the commas
// not inside brackets; false when it does not close.
bool call_args(std::string_view s, size_t open, std::vector<std::string>* args) {
    args->clear();
    int depth = 0;
    std::string cur;
    for (size_t i = open + 1; i < s.size() && i < open + 2000; ++i) {
        const char c = s[i];
        if (c == '(' || c == '[' || c == '{') ++depth;
        if (c == ')' || c == ']' || c == '}') {
            if (depth == 0) {
                args->push_back(std::string(trim(cur)));
                return true;
            }
            --depth;
        }
        if (c == ',' && depth == 0) {
            args->push_back(std::string(trim(cur)));
            cur.clear();
            continue;
        }
        cur += c;
    }
    return false;
}

u32 line_of(std::string_view s, size_t at) { return static_cast<u32>(std::count(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(std::min(at, s.size())), '\n') + 1); }

// The variable an argument names: casts, '&' and an index or member left out ("(uint8_t *)&rx[0]": rx).
std::string buffer_name(std::string_view a) {
    a = trim(a);
    for (bool again = true; again;) {
        again = false;
        if (a.starts_with("(")) {  // (a cast)
            int depth = 0;
            size_t i = 0;
            for (; i < a.size(); ++i) {
                if (a[i] == '(') ++depth;
                if (a[i] == ')' && --depth == 0) break;
            }
            if (i + 1 < a.size()) a = trim(a.substr(i + 1)), again = true;
        }
        if (a.starts_with("&") || a.starts_with("*")) a = trim(a.substr(1)), again = true;
    }
    size_t e = 0;
    while (e < a.size() && ident_char(a[e])) ++e;
    std::string n(a.substr(0, e));
    if (n.empty() || std::isdigit(static_cast<unsigned char>(n[0]))) return {};
    return n;
}

bool skip_comment(std::string_view s, size_t* i) {
    if (s.substr(*i, 2) == "//") {
        const size_t nl = s.find('\n', *i);
        *i = nl == std::string_view::npos ? s.size() : nl;
        return true;
    }
    if (s.substr(*i, 2) == "/*") {
        const size_t e = s.find("*/", *i + 2);
        *i = e == std::string_view::npos ? s.size() : e + 2;
        return true;
    }
    return false;
}

// Which arguments of ST's HAL calls with DMA are buffers (0 the handle), and
// whether the DMA reads each ('r', a transmit) or writes it ('w'). The first
// row a call's name fits: from the front for `starts` and the end for `ends`.
struct DmaCall {
    std::string_view starts, ends;
    struct Arg {
        u8 at = 0;
        char way = 0;
    } args[2];
};
constexpr DmaCall kDmaCalls[] = {
    {"HAL_DMA_Start", "", {{1, 'r'}, {2, 'w'}}},   // (source, destination: one may be a peripheral's register)
    {"HAL_MDMA_Start", "", {{1, 'r'}, {2, 'w'}}},
    {"HAL_", "_TransmitReceive_DMA", {{1, 'r'}, {2, 'w'}}},  // (SPI, USART, I2SEx)
    // (I2C: the device's address before it, for a master; the memory's too for Mem.)
    {"HAL_I2C_M", "_Transmit_DMA", {{2, 'r'}}},
    {"HAL_I2C_M", "_Receive_DMA", {{2, 'w'}}},
    {"HAL_FMPI2C_M", "_Transmit_DMA", {{2, 'r'}}},
    {"HAL_FMPI2C_M", "_Receive_DMA", {{2, 'w'}}},
    {"HAL_I2C_Mem_Write_DMA", "", {{4, 'r'}}},
    {"HAL_I2C_Mem_Read_DMA", "", {{4, 'w'}}},
    {"HAL_FMPI2C_Mem_Write_DMA", "", {{4, 'r'}}},
    {"HAL_FMPI2C_Mem_Read_DMA", "", {{4, 'w'}}},
    // (A channel or a mode before it.)
    {"HAL_DAC", "Start_DMA", {{2, 'r'}}},
    {"HAL_DCMI_Start_DMA", "", {{2, 'w'}}},
    {"HAL_TIM_Base_Start_DMA", "", {{1, 'r'}}},
    {"HAL_TIMEx_HallSensor_Start_DMA", "", {{1, 'w'}}},
    {"HAL_TIM_IC_Start_DMA", "", {{2, 'w'}}},
    {"HAL_TIM_Encoder_Start_DMA", "", {{2, 'w'}, {3, 'w'}}},
    {"HAL_TIM", "_Start_DMA", {{2, 'r'}}},  // (PWM, OC and their complementary outputs)
    {"HAL_SRAM_Read_DMA", "", {{2, 'w'}}},
    {"HAL_SRAM_Write_DMA", "", {{2, 'r'}}},
    {"HAL_SDRAM_Read_DMA", "", {{2, 'w'}}},
    {"HAL_SDRAM_Write_DMA", "", {{2, 'r'}}},
    {"HAL_HRTIM_SimpleBaseStart_DMA", "", {{2, 'r'}, {3, 'w'}}},
    {"HAL_HRTIM_Simple", "Start_DMA", {{3, 'r'}, {4, 'w'}}},
    {"HAL_HRTIM_", "_DMA", {}},  // (a waveform's: no buffer)
    // (What goes in, and after its length what comes out.)
    {"HAL_CRYP_", "crypt_DMA", {{1, 'r'}, {3, 'w'}}},
    {"HAL_JPEG_", "code_DMA", {{1, 'r'}, {3, 'w'}}},
    // (The rest have it after the handle.)
    {"HAL_ADC", "_DMA", {{1, 'w'}}},
    {"HAL_DFSDM_", "_DMA", {{1, 'w'}}},
    {"HAL_SPDIFRX_", "_DMA", {{1, 'w'}}},
    {"HAL_", "Receive_DMA", {{1, 'w'}}},
    {"HAL_", "ReceiveToIdle_DMA", {{1, 'w'}}},
    {"HAL_", "ReadBlocks_DMA", {{1, 'w'}}},
    {"HAL_", "_DMA", {{1, 'r'}}},
};

// Whether an ELF's name is a static of the source's `name`: a function's own
// ("rx.0", GCC's; "go.rx", clang's; "_ZZ2govE2rx" in C++), or one C++ gives a
// longer name for its namespace or for being the file's own ("_ZL2rx").
bool static_of(std::string_view elf, const std::string& name) {
    if (elf.starts_with("_Z")) {
        const std::string part = std::to_string(name.size()) + name;
        const size_t at = elf.rfind(part);
        if (at == std::string_view::npos) return false;
        std::string_view rest = elf.substr(at + part.size());
        if (rest.starts_with("E")) rest.remove_prefix(1);
        return (elf.starts_with("_ZL") || elf.starts_with("_ZN") || elf.starts_with("_ZZ")) && rest.find_first_not_of("_0123456789") == std::string_view::npos;
    }
    if (elf.size() > name.size() + 1 && elf.starts_with(name) && elf[name.size()] == '.') {
        std::string_view rest = elf.substr(name.size() + 1);
        if (rest.starts_with("lto_priv.")) rest.remove_prefix(9);
        return !rest.empty() && rest.find_first_not_of(".0123456789") == std::string_view::npos;
    }
    return elf.size() > name.size() + 1 && elf.ends_with(name) && elf[elf.size() - name.size() - 1] == '.';
}

}  // namespace

std::string stm32_family(std::string_view s) {
    for (size_t at = 0; at < s.size();) {
        const size_t nl = std::min(s.find('\n', at), s.size());
        const std::string l = str_lower(trim(s.substr(at, nl - at)));
        at = nl + 1;
        size_t from = std::string::npos;
        if (l.starts_with("mcu.family=stm32")) from = 11;
        else if (l.starts_with("#") && trim(std::string_view(l).substr(1)).starts_with("include")) from = l.find_first_of("\"<") == std::string::npos ? std::string::npos : l.find("stm32");
        if (from == std::string::npos || from + 7 > l.size()) continue;
        const std::string family = l.substr(from, 7);
        if (std::isalnum(static_cast<unsigned char>(family[5])) && std::isalnum(static_cast<unsigned char>(family[6]))) return family;
    }
    return {};
}

std::vector<DmaUse> dma_uses(std::string_view s) {
    std::vector<DmaUse> out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (skip_comment(s, &i)) {
            if (i >= s.size()) break;
        }
        if (s[i] != 'H' || s.substr(i, 4) != "HAL_" || (i && ident_char(s[i - 1]))) continue;
        size_t e = i;
        while (e < s.size() && ident_char(s[e])) ++e;
        const std::string_view name = s.substr(i, e - i);
        size_t open = e;
        while (open < s.size() && s[open] == ' ') ++open;
        if (open >= s.size() || s[open] != '(') {
            i = e;
            continue;
        }
        const bool dma_call = name.ends_with("_DMA") && name.find("Stop") == std::string_view::npos && name.find("Abort") == std::string_view::npos;
        const bool dma_start = name == "HAL_DMA_Start" || name == "HAL_DMA_Start_IT" || name == "HAL_MDMA_Start" || name == "HAL_MDMA_Start_IT";
        std::vector<std::string> args;
        if ((dma_call || dma_start) && call_args(s, open, &args) && args.size() >= 2) {
            // (A declaration of its own, "HAL_StatusTypeDef HAL_UART_Transmit_DMA(UART_HandleTypeDef *huart, ...)", is none.)
            if (args[0].find(' ') == std::string::npos || args[0].starts_with("&") || args[0].starts_with("(")) {
                DmaUse u;
                u.call = std::string(name);
                u.handle = buffer_name(args[0]);
                u.line = line_of(s, i);
                const DmaCall& c = *std::ranges::find_if(kDmaCalls, [&](const DmaCall& k) { return name.starts_with(k.starts) && name.ends_with(k.ends); });
                for (const DmaCall::Arg& a : c.args) {
                    if (!a.way || a.at >= args.size()) continue;
                    // (A register, &huart1.Instance->RDR or USART1_BASE + 0x24, is no buffer; what a pointer leads to is not known.)
                    if (args[a.at].find("->") != std::string::npos) continue;
                    u.buffer = buffer_name(args[a.at]);
                    u.written = a.way == 'w';
                    if (!u.buffer.empty() && !u.buffer.ends_with("_BASE") && u.buffer != "NULL" && u.buffer != "nullptr") out.push_back(u);
                }
            }
        }
        i = e;
    }
    return out;
}

std::vector<MpuRegion> mpu_regions(std::string_view s) {
    std::vector<MpuRegion> out;
    std::map<std::string, MpuRegion> structs;
    for (size_t i = 0; i < s.size(); ++i) {
        if (skip_comment(s, &i)) {
            if (i >= s.size()) break;
        }
        if (s.substr(i, 21) == "HAL_MPU_ConfigRegion(" && (i == 0 || !ident_char(s[i - 1]))) {
            std::vector<std::string> args;
            if (call_args(s, i + 20, &args) && !args.empty()) {
                MpuRegion r = structs[buffer_name(args[0])];
                r.line = line_of(s, i);
                out.push_back(r);
            }
            i += 20;
            continue;
        }
        if (!ident_char(s[i]) || (i && (ident_char(s[i - 1]) || s[i - 1] == '.'))) continue;
        // ("NAME.Field = VALUE;", a struct's field set)
        size_t e = i;
        while (e < s.size() && ident_char(s[e])) ++e;
        if (e >= s.size() || s[e] != '.') {
            i = e;
            continue;
        }
        size_t f = e + 1;
        while (f < s.size() && ident_char(s[f])) ++f;
        const std::string var(s.substr(i, e - i));
        const std::string_view field = s.substr(e + 1, f - e - 1);
        size_t eq = f;
        while (eq < s.size() && s[eq] == ' ') ++eq;
        if (eq >= s.size() || s[eq] != '=' || (eq + 1 < s.size() && s[eq + 1] == '=')) {
            i = f;
            continue;
        }
        const size_t semi = s.find(';', eq);
        if (semi == std::string_view::npos) break;
        const std::string_view val = trim(s.substr(eq + 1, semi - eq - 1));
        MpuRegion& r = structs[var];
        if (field == "BaseAddress") {
            r.base = std::strtoull(std::string(val).c_str(), nullptr, 0);
        } else if (field == "Size") {
            if (val.starts_with("MPU_REGION_SIZE_")) {
                std::string_view n = val.substr(16);
                u64 mul = 1;
                if (n.ends_with("KB")) mul = 1ull << 10, n.remove_suffix(2);
                else if (n.ends_with("MB")) mul = 1ull << 20, n.remove_suffix(2);
                else if (n.ends_with("GB")) mul = 1ull << 30, n.remove_suffix(2);
                else if (n.ends_with("B")) n.remove_suffix(1);
                r.size = std::strtoull(std::string(n).c_str(), nullptr, 10) * mul;
            } else {  // (the register's encoding: 2^(SIZE+1) bytes)
                const u64 v = std::strtoull(std::string(val).c_str(), nullptr, 0);
                if (v >= 4 && v < 32) r.size = 1ull << (v + 1);
            }
        } else if (field == "Enable") {
            r.enabled = val.find("DISABLE") == std::string_view::npos && val != "0";
        } else if (field == "IsCacheable") {
            r.cacheable = val.find("NOT_CACHEABLE") == std::string_view::npos && val != "0";
        } else if (field == "IsBufferable") {
            r.bufferable = val.find("NOT_BUFFERABLE") == std::string_view::npos && val != "0";
        } else if (field == "IsShareable") {
            r.shareable = val.find("NOT_SHAREABLE") == std::string_view::npos && val != "0";
        }
        i = semi;
    }
    return out;
}

void cache_use(std::string_view s, CacheUse* out) {
    auto called = [&](std::string_view name) {
        for (size_t at = s.find(name); at != std::string_view::npos; at = s.find(name, at + 1)) {
            if (at && ident_char(s[at - 1])) continue;
            size_t e = at + name.size();
            while (e < s.size() && s[e] == ' ') ++e;
            if (e < s.size() && s[e] == '(') {
                // (Not in a comment: the line up to it has no //.)
                const size_t bol = s.rfind('\n', at);
                const std::string_view before = s.substr(bol == std::string_view::npos ? 0 : bol, at - (bol == std::string_view::npos ? 0 : bol));
                if (before.find("//") == std::string_view::npos) return true;
            }
        }
        return false;
    };
    out->enabled |= called("SCB_EnableDCache");
    out->cleaned |= called("SCB_CleanDCache_by_Addr") || called("SCB_CleanInvalidateDCache_by_Addr") || called("SCB_CleanDCache");
    out->invalidated |= called("SCB_InvalidateDCache_by_Addr") || called("SCB_CleanInvalidateDCache_by_Addr");
}

bool dma_own_source(std::string_view below) {
    for (size_t slash; (slash = below.find('/')) != std::string_view::npos; below.remove_prefix(slash + 1)) {
        const std::string_view dir = below.substr(0, slash);
        if (dir == "Drivers" || dir == "Middlewares" || dir == "build" || dir.starts_with("build-") || dir.starts_with("build_") || dir.starts_with("cmake-build") || dir.starts_with('.')) return false;
    }
    return true;
}

std::vector<DmaProblem> dma_check(const std::string& file, const std::vector<DmaUse>& uses, const std::map<std::string, DmaSymbol, std::less<>>& symbols,
                                  const std::vector<MpuRegion>& mpu, const CacheUse& cache, const std::map<std::string, std::string, std::less<>>& handles) {
    std::vector<DmaProblem> out;
    // The buffer's place looked at, and what is wrong with it told.
    auto look = [&](const DmaUse& u, const DmaSymbol& at, const std::string& engine, const std::string& periph, bool mdma, bool bdma) -> std::optional<DmaProblem> {
        const u64 a = at.addr, n = at.size;
        const std::string ram = h7_ram(a);
        char where[96];
        std::snprintf(where, sizeof where, " (%s, %llu bytes, in %s)", hex_text(a).c_str(), static_cast<unsigned long long>(n), ram.empty() ? "no RAM blit knows" : ram.c_str());
        if (!mdma && (ram == "DTCM" || ram == "ITCM")) {
            return DmaProblem{file, u.line, 0,
                           u.buffer + where + " is used by " + u.call + ": " + engine + " cannot reach " + ram + " (RM0433's bus matrix: only the core and MDMA can); put it in AXI SRAM or SRAM1-3 (__attribute__((section(\".dma_buffer\"))) and a section for it in the linker script)"};
        }
        if (bdma && ram != "SRAM4" && ram != "backup SRAM") {
            return DmaProblem{file, u.line, 0, u.buffer + where + " is used by " + u.call + " on " + periph + ", which BDMA serves: BDMA reaches only D3's SRAM4 (0x38000000); put the buffer there"};
        }
        // (The data cache: a buffer in cacheable RAM, with no non-cacheable MPU region over it.)
        if (!cache.enabled || ram.empty() || ram == "DTCM" || ram == "ITCM") return {};
        bool uncached = false;
        for (const MpuRegion& r : mpu)
            if (r.enabled && !r.cacheable && r.size && a >= r.base && a + n <= r.base + r.size) uncached = true;
        if (uncached) return {};
        const bool aligned = a % 32 == 0 && n % 32 == 0;
        if (!aligned) {
            return DmaProblem{file, u.line, 1,
                           u.buffer + where + " is used by " + u.call + " with the data cache on (SCB_EnableDCache) and no non-cacheable MPU region over it, and is not 32-byte aligned and sized: "
                                          "cleaning or invalidating its cache lines also touches what lies beside it (__attribute__((aligned(32))) and a size a multiple of 32, or an MPU region with MPU_ACCESS_NOT_CACHEABLE)"};
        } else if (!(u.written ? cache.invalidated : cache.cleaned)) {
            return DmaProblem{file, u.line, 1,
                           u.buffer + where + " is used by " + u.call + " with the data cache on and no non-cacheable MPU region over it, and the sources never " +
                                  (u.written ? "invalidate (SCB_InvalidateDCache_by_Addr after the transfer): the core may read stale cache lines in place of what the DMA wrote"
                                   : "clean (SCB_CleanDCache_by_Addr before the transfer): the DMA may send what is in RAM, not what the core wrote to the cache")};
        }
        return {};
    };
    for (const DmaUse& u : uses) {
        // (Which DMA: BDMA serves D3's peripherals; MDMA its own calls; the rest DMA1 or DMA2.)
        std::string periph = str_lower(u.handle);
        if (const auto h = handles.find(u.handle); h != handles.end()) periph = str_lower(h->second);
        const bool mdma = u.call.starts_with("HAL_MDMA");
        bool bdma = false;
        for (const char* d3 : {"lpuart1", "spi6", "i2c4", "sai4", "adc3", "dfsdm2", "bdma"})
            if (periph.find(d3) != std::string::npos) bdma = true;
        const std::string engine = mdma ? "MDMA" : bdma ? "BDMA" : "DMA1/DMA2";
        std::vector<DmaSymbol> places;
        if (const auto sym = symbols.find(u.buffer); sym != symbols.end()) places.push_back(sym->second);
        else
            for (const auto& [name, at] : symbols)
                if (static_of(name, u.buffer)) places.push_back(at);
        if (places.empty()) {
            out.push_back({file, u.line, 1,
                           u.buffer + " (" + u.call + ") is no global or static in the ELF: if it is a local, it is on the stack, which CubeMX's linker script puts in DTCM, where " + engine +
                               (mdma ? " can reach it" : " cannot reach it") + "; a DMA buffer is best a static placed in a RAM the DMA reaches"});
            if (mdma) out.pop_back();
            continue;
        }
        // (Several functions may have a static of that name, and the ELF does
        // not say which line has which: told only when it is wrong for each.)
        std::optional<DmaProblem> first;
        for (const DmaSymbol& at : places) {
            std::optional<DmaProblem> p = look(u, at, engine, periph, mdma, bdma);
            if (!p) {
                first.reset();
                break;
            }
            if (!first) first = std::move(p);
        }
        if (first) out.push_back(std::move(*first));
    }
    return out;
}

// ---------------------------------------------------------------- Linux permissions

namespace {

struct UdevDevice {
    const char* vid;
    const char* pid;  // ("" every product of the vendor)
    const char* name;
};
constexpr UdevDevice kUdev[] = {
    {"0483", "", "STMicroelectronics: ST-LINK V2, V2-1, V3, STLINK-V3PWR, and the STM32 DFU boot ROM"},
    {"1366", "", "SEGGER J-Link"},
    {"2e8a", "", "Raspberry Pi: Debug Probe (CMSIS-DAP), Pico's USB serial, RP2040/RP2350 BOOTSEL"},
    {"0d28", "", "Arm DAPLink / CMSIS-DAP (mbed)"},
    {"c251", "", "Keil ULINK / CMSIS-DAP"},
    {"03eb", "", "Microchip (Atmel) EDBG, Atmel-ICE"},
    {"1fc9", "", "NXP LPC-Link2, MCU-Link"},
    {"0403", "", "FTDI: FT2232H/FT4232H JTAG (Digilent boards), FT232 serial"},
    {"303a", "", "Espressif USB-Serial/JTAG (ESP32-C3, -S3, -C6, -H2)"},
    {"10c4", "", "Silicon Labs CP210x USB-UART"},
    {"1a86", "", "WCH CH340/CH343 USB-UART, WCH-Link"},
    {"28e9", "", "GigaDevice GD32 DFU and GD-Link"},
    {"1915", "", "Nordic nRF52/nRF53 USB DFU and PPK2"},
    {"2341", "", "Arduino boards"},
    {"2a03", "", "Arduino boards (arduino.org's)"},
    {"239a", "", "Adafruit boards"},
    {"2886", "", "Seeed Studio boards"},
    {"16c0", "", "PJRC Teensy, USBasp"},
    {"1781", "0c9f", "USBtinyISP"},
    {"04d8", "", "Microchip PICkit and SNAP"},
    {"0451", "", "Texas Instruments XDS110, eZ430"},
    {"1cbe", "", "Texas Instruments Tiva ICDI, XDS110"},
    {"2047", "", "Texas Instruments eZ-FET, MSP-FET"},
    {"04b4", "", "Infineon (Cypress) KitProg"},
    {"0416", "", "Nuvoton Nu-Link"},
    {"4348", "", "WCH USB boot loader"},
    {"045b", "", "Renesas"},
    // (OpenMoko's vendor id, shared by many projects: these two of it alone.)
    {"1d50", "6018", "Black Magic Probe"},
    {"1d50", "6017", "Black Magic Probe's boot loader (DFU)"},
};

}  // namespace

std::string udev_rules_text(std::string_view serial_group, bool plugdev) {
    // (The groups this machine has: Debian's dialout and plugdev, Arch's
    // uucp and no plugdev, where udevd would skip an unknown group's rule
    // part with "unknown group". ModemManager kept off the serial ports: it
    // sends AT commands to each new ttyACM for seconds after it appears,
    // which holds the port and reaches firmware reading its UART.)
    std::string s = "# /etc/udev/rules.d/60-blit-probes.rules: debug probes and USB serial adapters\n"
                    "# for the users who are logged in at the machine (uaccess)" +
                    std::string(plugdev ? " and the plugdev group" : "") + ", their serial ports\n# for the " + std::string(serial_group) +
                    " group, and ModemManager kept off them (ID_MM_DEVICE_IGNORE).\n"
                    "# After writing it: sudo udevadm control --reload-rules && sudo udevadm trigger\n";
    for (const UdevDevice& d : kUdev) {
        s += "\n# " + std::string(d.name) + "\n";
        s += "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"" + std::string(d.vid) + "\"" + (*d.pid ? ", ATTR{idProduct}==\"" + std::string(d.pid) + "\"" : std::string()) +
             ", MODE=\"0660\"" + (plugdev ? ", GROUP=\"plugdev\"" : "") + ", TAG+=\"uaccess\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n";
        s += "SUBSYSTEM==\"tty\", ATTRS{idVendor}==\"" + std::string(d.vid) + "\"" + (*d.pid ? ", ATTRS{idProduct}==\"" + std::string(d.pid) + "\"" : std::string()) + ", MODE=\"0660\", GROUP=\"" + std::string(serial_group) + "\", TAG+=\"uaccess\", ENV{ID_MM_DEVICE_IGNORE}=\"1\"\n";
    }
    return s;
}

std::string udev_rule_for(std::string_view vid, std::string_view pid) {
    const std::string v = str_lower(vid);
    for (const UdevDevice& d : kUdev)
        if (v == d.vid && (!*d.pid || str_lower(pid) == d.pid)) return d.name;
    return {};
}

// ---------------------------------------------------------------- clocks, GPIO and DWT

std::string hz_text(double hz) {
    char b[48];
    if (hz >= 1e6) std::snprintf(b, sizeof b, "%g MHz", std::round(hz / 1e3) / 1e3);
    else if (hz >= 1e3) std::snprintf(b, sizeof b, "%g kHz", std::round(hz) / 1e3);
    else std::snprintf(b, sizeof b, "%g Hz", hz);
    return b;
}

namespace {

// A prescaler's word as CubeMX stores it ("RCC_HCLK_DIV2", "RCC_APB1_DIV4", "RCC_SYSCLK_DIV1"): 2, 4, 1; 0 none.
u32 div_of(std::string_view v) {
    const size_t d = v.rfind("DIV");
    if (d == std::string_view::npos) return 0;
    return static_cast<u32>(std::strtoul(std::string(v.substr(d + 3)).c_str(), nullptr, 10));
}

}  // namespace

std::vector<std::string> clock_tree_ioc(const std::map<std::string, std::string, std::less<>>& rcc) {
    std::vector<std::string> out;
    auto get = [&](std::string_view k) -> std::string {
        const auto i = rcc.find(k);
        return i == rcc.end() ? std::string() : i->second;
    };
    auto hz = [&](std::string_view k) -> double { return std::strtod(get(k).c_str(), nullptr); };
    auto freq = [&](std::initializer_list<std::string_view> ks) -> double {
        for (const std::string_view k : ks)
            if (const double v = hz(k); v > 0) return v;
        return 0;
    };
    const std::string src = get("PLLSourceVirtual").empty() ? get("PLLSource") : get("PLLSourceVirtual");
    const double hse = freq({"HSE_VALUE"}), hsi = freq({"HSI_VALUE"}), csi = freq({"CSI_VALUE"});
    std::string sys = get("SYSCLKSource");
    if (hse > 0) out.push_back("HSE " + hz_text(hse) + " (the crystal or clock in, HSE_VALUE)");
    if (hsi > 0) out.push_back("HSI " + hz_text(hsi));
    if (csi > 0) out.push_back("CSI " + hz_text(csi));
    // (PLL1: its source, /M, xN, then P, Q and R.)
    const std::string m = get("DIVM1"), n = get("DIVN1");
    if (!m.empty() || !n.empty()) {
        const double in = src.find("HSE") != std::string::npos ? hse : src.find("CSI") != std::string::npos ? csi : hsi;
        const double vin = freq({"VCOInput1Freq_Value"}), vco = freq({"VCO1OutputFreq_Value"});
        std::string l = "PLL1 from " + std::string(src.find("HSE") != std::string::npos ? "HSE" : src.find("CSI") != std::string::npos ? "CSI" : "HSI");
        if (!m.empty()) l += "  /M " + m + (vin > 0 ? " \xE2\x86\x92 " + hz_text(vin) : in > 0 ? " \xE2\x86\x92 " + hz_text(in / std::max(1.0, std::atof(m.c_str()))) : std::string());
        if (!n.empty()) l += "  \xC3\x97N " + n + (vco > 0 ? " \xE2\x86\x92 VCO " + hz_text(vco) : std::string());
        out.push_back(l);
        for (const char* k : {"P", "Q", "R"}) {
            const std::string d = get(std::string("DIV") + k + "1");
            const double f = freq({std::string("DIV") + k + "1Freq_Value"});
            if (!d.empty() || f > 0) out.push_back(std::string("  \xE2\x94\x9C ") + k + (d.empty() ? "" : " /" + d) + (f > 0 ? " \xE2\x86\x92 " + hz_text(f) : std::string()));
        }
    }
    // (The other families' one PLL: F1's PLLMUL, F4's and L4's PLLM, PLLN, PLLP.)
    const bool h7 = !m.empty() || !n.empty();
    if (!h7 && (!get("PLLMUL").empty() || !get("PLLM").empty() || !get("PLLN").empty())) {
        const std::string from_pll = src.find("HSE") != std::string::npos ? "HSE" : src.find("MSI") != std::string::npos ? "MSI" : "HSI";
        std::string l = "PLL from " + from_pll;
        if (const std::string pm = get("PLLM"); !pm.empty()) l += "  /M " + pm;
        if (const u32 mul = static_cast<u32>(std::strtoul(get("PLLMUL").c_str() + std::min(get("PLLMUL").size(), get("PLLMUL").rfind("MUL") == std::string::npos ? 0 : get("PLLMUL").rfind("MUL") + 3), nullptr, 10)); mul) l += "  \xC3\x97" + std::to_string(mul);
        if (const std::string pn = get("PLLN"); !pn.empty()) l += "  \xC3\x97N " + pn;
        if (const std::string pp = get("PLLP"); !pp.empty()) l += "  /P " + std::to_string(div_of(pp) ? div_of(pp) : static_cast<u32>(std::strtoul(pp.c_str(), nullptr, 10)));
        if (const double f = freq({"PLLCLKFreq_Value"}); f > 0) l += " \xE2\x86\x92 " + hz_text(f);
        out.push_back(l);
    }
    const double sysclk = freq({"SYSCLKFreq_VALUE", "SYSCLKFreq_Value"});
    const std::string from = sys.find("PLL") != std::string::npos ? (h7 ? "PLL1 P" : "PLL") : sys.find("HSE") != std::string::npos ? "HSE" : sys.find("CSI") != std::string::npos ? "CSI" : sys.empty() ? "" : "HSI";
    if (sysclk > 0 || !from.empty()) out.push_back("SYSCLK" + (sysclk > 0 ? " " + hz_text(sysclk) : std::string()) + (from.empty() ? "" : " (from " + from + ")"));
    struct Step {
        const char* key;
        const char* div;
        const char* name;
        std::initializer_list<std::string_view> freqs;
    };
    const Step steps[] = {
        {"D1CPRE", "D1CPRE", "CPU", {"CpuClockFreq_Value", "CortexFreq_Value"}},
        {"HPRE", "HPRE", "AHB (HCLK)", {"HCLKFreq_Value", "AHB12Freq_Value"}},
        {"D1PPRE", "D1PPRE", "APB3", {"APB3Freq_Value"}},
        {"D2PPRE1", "D2PPRE1", "APB1", {"APB1Freq_Value"}},
        {"D2PPRE2", "D2PPRE2", "APB2", {"APB2Freq_Value"}},
        {"D3PPRE", "D3PPRE", "APB4", {"APB4Freq_Value"}},
        {"AHBCLKDivider", "AHBCLKDivider", "AHB (HCLK)", {"HCLKFreq_Value", "AHBFreq_Value"}},  // (the other families' names)
        {"APB1CLKDivider", "APB1CLKDivider", "APB1", {"APB1Freq_Value"}},
        {"APB2CLKDivider", "APB2CLKDivider", "APB2", {"APB2Freq_Value"}},
    };
    std::vector<std::string> seen;
    for (const Step& st : steps) {
        const std::string d = get(st.key);
        const double f = freq(st.freqs);
        if ((d.empty() && f <= 0) || std::ranges::find(seen, std::string(st.name)) != seen.end()) continue;
        // (A step of the same name whose divider is set says it better: F1's APB1CLKDivider over H7's D2PPRE1.)
        if (d.empty() && std::ranges::any_of(steps, [&](const Step& o) { return o.name == std::string_view(st.name) && !get(o.key).empty(); })) continue;
        seen.push_back(st.name);
        const u32 div = div_of(d);
        out.push_back(std::string(st.name == std::string_view("CPU") || st.name == std::string_view("AHB (HCLK)") ? "  " : "    ") + "\xE2\x94\x94 " + st.name + (div ? " /" + std::to_string(div) : std::string()) +
                      (f > 0 ? " \xE2\x86\x92 " + hz_text(f) : std::string()) + (d.empty() ? std::string() : "  (" + std::string(st.div) + ")"));
    }
    return out;
}

namespace {

u32 h7_core_div(u32 v) {  // (D1CPRE, HPRE: 0xxx 1, 1000 2 ... 1111 512, without 32)
    static constexpr u32 k[] = {2, 4, 8, 16, 64, 128, 256, 512};
    return v < 8 ? 1 : k[v - 8];
}
u32 h7_apb_div(u32 v) { return v < 4 ? 1 : 2u << (v - 4); }

}  // namespace

std::vector<std::string> clock_tree_h7_regs(const std::map<std::string, u32, std::less<>>& r, double hse) {
    std::vector<std::string> out;
    auto reg = [&](std::string_view n) -> u32 {
        const auto i = r.find(n);
        return i == r.end() ? 0 : i->second;
    };
    const u32 cr = reg("CR"), cfgr = reg("CFGR"), d1 = reg("D1CFGR"), d2 = reg("D2CFGR"), d3 = reg("D3CFGR"), cksel = reg("PLLCKSELR"), div = reg("PLL1DIVR"), fracr = reg("PLL1FRACR"),
              pllcfgr = reg("PLLCFGR");
    const double hsi = 64e6 / static_cast<double>(1u << ((cr >> 3) & 3)), csi = 4e6;
    out.push_back("HSI " + hz_text(hsi) + ((cr & 1) ? " (on)" : " (off)") + (((cr >> 3) & 3) ? ", HSIDIV /" + std::to_string(1u << ((cr >> 3) & 3)) : std::string()));
    out.push_back(std::string("HSE ") + (hse > 0 ? hz_text(hse) : std::string("(its frequency: the board's \"hse\", or the .ioc's HSE_VALUE)")) + ((cr >> 16) & 1 ? " (on)" : " (off)") +
                  ((cr >> 18) & 1 ? ", bypassed" : ""));
    const u32 src = cksel & 3, m = (cksel >> 4) & 0x3F;
    const double in = src == 0 ? hsi : src == 1 ? csi : src == 2 ? hse : 0;
    const u32 n = (div & 0x1FF) + 1, p = ((div >> 9) & 0x7F) + 1, q = ((div >> 16) & 0x7F) + 1, rr = ((div >> 24) & 0x7F) + 1;
    const double frac = (pllcfgr & 1) ? static_cast<double>((fracr >> 3) & 0x1FFF) / 8192.0 : 0;
    const double ref = m ? in / m : 0, vco = ref * (n + frac);
    const bool pll_on = (cr >> 24) & 1;
    static const char* kSrc[] = {"HSI", "CSI", "HSE", "none"};
    out.push_back(std::string("PLL1 from ") + kSrc[src] + (pll_on ? "" : " (off)") + "  /M " + std::to_string(m) + (ref > 0 ? " \xE2\x86\x92 " + hz_text(ref) : std::string()) + "  \xC3\x97N " +
                  std::to_string(n) + (frac > 0 ? "+" + std::to_string(frac).substr(0, 5) : std::string()) + (vco > 0 ? " \xE2\x86\x92 VCO " + hz_text(vco) : std::string()));
    out.push_back("  \xE2\x94\x9C P /" + std::to_string(p) + (vco > 0 ? " \xE2\x86\x92 " + hz_text(vco / p) : std::string()));
    out.push_back("  \xE2\x94\x9C Q /" + std::to_string(q) + (vco > 0 ? " \xE2\x86\x92 " + hz_text(vco / q) : std::string()));
    out.push_back("  \xE2\x94\x94 R /" + std::to_string(rr) + (vco > 0 ? " \xE2\x86\x92 " + hz_text(vco / rr) : std::string()));
    const u32 sws = (cfgr >> 3) & 7;
    const double sys = sws == 0 ? hsi : sws == 1 ? csi : sws == 2 ? hse : sws == 3 ? vco / p : 0;
    static const char* kSws[] = {"HSI", "CSI", "HSE", "PLL1 P", "?", "?", "?", "?"};
    out.push_back("SYSCLK " + (sys > 0 ? hz_text(sys) : std::string("?")) + " (from " + kSws[sws] + ")");
    const u32 cdiv = h7_core_div((d1 >> 8) & 0xF), hdiv = h7_core_div(d1 & 0xF);
    const double cpu = sys / cdiv, ahb = cpu / hdiv;
    out.push_back("  \xE2\x94\x94 CPU /" + std::to_string(cdiv) + " \xE2\x86\x92 " + hz_text(cpu) + "  (D1CPRE)");
    out.push_back("    \xE2\x94\x94 AHB /" + std::to_string(hdiv) + " \xE2\x86\x92 " + hz_text(ahb) + "  (HPRE)");
    const std::pair<const char*, u32> apbs[] = {{"APB3", (d1 >> 4) & 7}, {"APB1", (d2 >> 4) & 7}, {"APB2", (d2 >> 8) & 7}, {"APB4", (d3 >> 4) & 7}};
    static const char* kPre[] = {"D1PPRE", "D2PPRE1", "D2PPRE2", "D3PPRE"};
    for (size_t i = 0; i < 4; ++i) {
        const u32 d = h7_apb_div(apbs[i].second);
        out.push_back(std::string("      ") + (i == 3 ? "\xE2\x94\x94 " : "\xE2\x94\x9C ") + apbs[i].first + " /" + std::to_string(d) + " \xE2\x86\x92 " + hz_text(ahb / d) + "  (" + kPre[i] + ")");
    }
    return out;
}

GpioRegs gpio_regs(std::string_view bytes) {
    const auto word = [&](size_t off) {
        u32 v = 0;
        for (size_t i = 4; i-- > 0;) v = (v << 8) | (off + i < bytes.size() ? static_cast<u8>(bytes[off + i]) : 0u);
        return v;
    };
    GpioRegs r;
    r.moder = word(0), r.otyper = word(4), r.ospeedr = word(8), r.pupdr = word(0xC), r.idr = word(0x10), r.odr = word(0x14), r.afrl = word(0x20), r.afrh = word(0x24);
    return r;
}

GpioPin gpio_pin(const GpioRegs& r, u32 pin) {
    GpioPin p;
    p.mode = static_cast<GpioPin::Mode>((r.moder >> (2 * pin)) & 3);
    p.function = static_cast<u8>(pin < 8 ? (r.afrl >> (4 * pin)) & 0xF : (r.afrh >> (4 * (pin - 8))) & 0xF);
    p.speed = static_cast<u8>((r.ospeedr >> (2 * pin)) & 3), p.pull = static_cast<u8>((r.pupdr >> (2 * pin)) & 3);
    p.open_drain = (r.otyper >> pin) & 1, p.in = (r.idr >> pin) & 1, p.out = (r.odr >> pin) & 1;
    return p;
}

std::string gpio_words(const GpioPin& p) {
    static constexpr const char* kSpeed[] = {"low", "medium", "high", "very high"};
    static constexpr const char* kPull[] = {"", " pull-up", " pull-down", " (pull: reserved)"};
    const std::string in = p.in ? "  in 1" : "  in 0";
    const std::string driven = std::string(p.open_drain ? "open-drain" : "push-pull") + kPull[p.pull] + ", " + kSpeed[p.speed] + " speed" + in;
    switch (p.mode) {
        case GpioPin::kInput: return std::string("input") + kPull[p.pull] + in;
        case GpioPin::kOutput: return "output " + driven + (p.out ? "  out 1" : "  out 0");
        case GpioPin::kAlternate: return "AF" + std::to_string(p.function) + " " + driven;
        case GpioPin::kAnalog: break;
    }
    return "analog";
}

bool gpio_unclocked(const GpioRegs& r) { return ((r.otyper | r.idr | r.odr) >> 16) != 0; }

u32 nvic_priority_bits(std::string_view chip) {
    static constexpr std::pair<std::string_view, u32> kBits[] = {
        {"stm32f0", 2}, {"stm32g0", 2}, {"stm32l0", 2}, {"stm32c0", 2}, {"stm32u0", 2}, {"stm32wb0", 2}, {"stm32", 4},
        {"nrf51", 2},   {"nrf52", 3},   {"nrf53", 3},   {"nrf91", 3},   {"rp2040", 2},  {"rp235", 4},
    };
    const std::string c = str_lower(chip);
    for (const auto& [start, bits] : kBits)
        if (c.starts_with(start)) return bits;
    return 0;
}

u64 gpio_base(std::string_view chip, char port) {
    const std::string c = str_lower(chip);
    if (port < 'A' || port > 'K') return 0;
    const u64 n = static_cast<u64>(port - 'A');
    if (c.starts_with("stm32h7")) return 0x58020000 + 0x400 * n;
    if (c.starts_with("stm32f4") || c.starts_with("stm32f2") || c.starts_with("stm32f7")) return 0x40020000 + 0x400 * n;
    if (c.starts_with("stm32l4") || c.starts_with("stm32g4") || c.starts_with("stm32wb") || c.starts_with("stm32wl") || c.starts_with("stm32f3") ||
        c.starts_with("stm32f0"))
        return 0x48000000 + 0x400 * n;
    if (c.starts_with("stm32g0") || c.starts_with("stm32c0") || c.starts_with("stm32u0") || c.starts_with("stm32l0")) return 0x50000000 + 0x400 * n;
    if (c.starts_with("stm32u5") || c.starts_with("stm32h5") || c.starts_with("stm32l5")) return 0x42020000 + 0x400 * n;
    return 0;
}

std::map<char, u64> gpio_ports(const Svd* svd, std::string_view chip) {
    std::map<char, u64> out;
    if (svd)
        for (const SvdPeripheral& p : svd->peripherals) {
            if (p.name.size() < 5 || !p.name.starts_with("GPIO") || p.name.find_first_not_of('_', 4) != p.name.size() - 1) continue;
            const char port = static_cast<char>(std::toupper(static_cast<unsigned char>(p.name.back())));
            if (port < 'A' || port > 'Z') continue;
            // (This layout and no other: a pin's output type in the second word, as ST, GigaDevice and Artery name it.)
            for (const SvdRegister& r : p.registers)
                if (r.address == p.base + 4 && (r.name.ends_with("OTYPER") || r.name.ends_with("OMODE") || r.name.ends_with("OMODER"))) out[port] = p.base;
        }
    if (!out.empty()) return out;
    const char last = str_lower(chip).starts_with("stm32h7") ? 'K' : 'I';
    for (char port = 'A'; port <= last; ++port)
        if (const u64 base = gpio_base(chip, port)) out[port] = base;
    return out;
}

std::string cycles_words(u64 cycles, double hz) {
    std::string s = std::to_string(cycles) + (cycles == 1 ? " cycle" : " cycles");
    if (hz > 0) s += ", " + time_text(static_cast<double>(cycles) / hz * 1e9) + " at " + hz_text(hz);
    return s;
}

// ---------------------------------------------------------------- linker scripts

bool ld_number(std::string_view text, u64* out) {
    u64 sum = 0;
    bool any = false;
    while (true) {
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
        if (text.empty()) return any && (*out = sum, true);
        size_t n = 0;
        int base = 10;
        if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) base = 16, n = 2;
        const size_t digits = n;
        u64 v = 0;
        while (n < text.size() && std::isxdigit(static_cast<unsigned char>(text[n])) && (base == 16 || std::isdigit(static_cast<unsigned char>(text[n])))) {
            const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(text[n])));
            v = v * static_cast<u64>(base) + static_cast<u64>(c <= '9' ? c - '0' : c - 'a' + 10);
            ++n;
        }
        if (n == digits) return false;
        if (n < text.size() && (text[n] == 'K' || text[n] == 'k')) v <<= 10, ++n;
        else if (n < text.size() && (text[n] == 'M' || text[n] == 'm')) v <<= 20, ++n;
        sum += v, any = true;
        text.remove_prefix(n);
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
        if (text.empty()) continue;
        if (text.front() != '+') return false;
        text.remove_prefix(1);
    }
}

namespace {

bool ld_ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '$'; }

std::string ld_trim(std::string_view s) { return std::string(str_trim(s, kIsSpace)); }

// (The block after a keyword: where its { is and where its } is, or npos.)
std::pair<size_t, size_t> ld_block(std::string_view t, size_t open) {
    int depth = 0;
    for (size_t i = open; i < t.size(); ++i) {
        if (t[i] == '{') ++depth;
        else if (t[i] == '}' && --depth == 0) return {open, i};
    }
    return {open, std::string_view::npos};
}

size_t ld_keyword(std::string_view t, std::string_view word) {
    for (size_t at = t.find(word); at != std::string_view::npos; at = t.find(word, at + 1)) {
        if ((at > 0 && ld_ident(t[at - 1])) || (at + word.size() < t.size() && ld_ident(t[at + word.size()]))) continue;
        return at;
    }
    return std::string_view::npos;
}

}  // namespace

std::vector<LdItem> ldscript_items(std::string_view text) {
    // (Comments blanked, so that offsets stay where they are.)
    std::string t(text);
    for (size_t i = 0; i + 1 < t.size(); ++i) {
        if (t[i] == '/' && t[i + 1] == '*') {
            const size_t e = t.find("*/", i + 2);
            const size_t end = e == std::string::npos ? t.size() : e + 2;
            for (size_t k = i; k < end; ++k)
                if (t[k] != '\n') t[k] = ' ';
            i = end - 1;
        } else if (t[i] == '/' && t[i + 1] == '/') {
            for (; i < t.size() && t[i] != '\n'; ++i) t[i] = ' ';
        }
    }
    std::vector<LdItem> out;
    auto line_of = [&](size_t off) { return static_cast<u32>(std::count(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(off), '\n')); };
    std::pair<size_t, size_t> memory{std::string::npos, std::string::npos};
    // MEMORY { NAME (attrs) : ORIGIN = expr, LENGTH = expr }
    if (const size_t m = ld_keyword(t, "MEMORY"); m != std::string::npos) {
        const size_t open = t.find('{', m);
        if (open != std::string::npos) {
            memory = ld_block(t, open);
            const size_t end = memory.second == std::string::npos ? t.size() : memory.second;
            size_t at = open + 1;
            while (at < end) {
                while (at < end && !std::isalpha(static_cast<unsigned char>(t[at])) && t[at] != '_') ++at;
                if (at >= end) break;
                const size_t n0 = at;
                while (at < end && ld_ident(t[at])) ++at;
                LdItem r;
                r.kind = 'r';
                r.name = t.substr(n0, at - n0);
                r.offset = n0, r.line = line_of(n0);
                size_t c = at;
                while (c < end && std::isspace(static_cast<unsigned char>(t[c]))) ++c;
                if (c < end && t[c] == '(') {
                    const size_t close = t.find(')', c);
                    if (close == std::string::npos || close > end) break;
                    r.attrs = ld_trim(std::string_view(t).substr(c + 1, close - c - 1));
                    c = close + 1;
                    while (c < end && std::isspace(static_cast<unsigned char>(t[c]))) ++c;
                }
                if (c >= end || t[c] != ':') continue;
                // (Its two settings, on as many lines as they take: up to the
                // next region's name, before its colon; an INCLUDE; or a line
                // of the C preprocessor's.)
                size_t stop = c + 1;
                for (;; ++stop) {  // (a colon in "a ? b : c" has no setting after it)
                    stop = std::min(t.find(':', stop), end);
                    if (stop >= end) break;
                    size_t w = stop + 1;
                    while (w < end && std::isspace(static_cast<unsigned char>(t[w]))) ++w;
                    size_t w1 = w;
                    while (w1 < end && ld_ident(t[w1])) ++w1;
                    const std::string key = t.substr(w, w1 - w);
                    while (w1 < end && std::isspace(static_cast<unsigned char>(t[w1]))) ++w1;
                    if (w1 < end && t[w1] == '=' && (key == "ORIGIN" || key == "org" || key == "o" || key == "LENGTH" || key == "len" || key == "l")) break;
                }
                if (stop < end) {
                    auto back = [&](auto&& is) { while (stop > c + 1 && is(t[stop - 1])) --stop; };
                    const auto space = [](char ch) { return std::isspace(static_cast<unsigned char>(ch)) != 0; };
                    back(space);
                    if (t[stop - 1] == ')') {
                        back([](char ch) { return ch != '('; });
                        --stop;
                        back(space);
                    }
                    back(ld_ident);
                }
                if (const size_t inc = ld_keyword(std::string_view(t).substr(0, stop).substr(c), "INCLUDE"); inc != std::string_view::npos) stop = c + inc;
                for (size_t nl = t.find('\n', c); nl < stop; nl = t.find('\n', nl + 1))
                    if (const size_t first = t.find_first_not_of(" \t\r", nl + 1); first < stop && t[first] == '#') stop = nl;
                std::string_view rest = std::string_view(t).substr(c + 1, stop - c - 1);
                auto setting = [&](std::initializer_list<std::string_view> keys) -> std::string {
                    for (const std::string_view k : keys) {
                        const size_t p = ld_keyword(rest, k);
                        if (p == std::string_view::npos) continue;
                        const size_t eq = rest.find('=', p);
                        if (eq == std::string_view::npos) continue;
                        size_t e = eq + 1;
                        int depth = 0;
                        for (; e < rest.size(); ++e) {
                            if (rest[e] == '(') ++depth;
                            else if (rest[e] == ')') --depth;
                            else if ((rest[e] == ',' || rest[e] == ';') && depth == 0) break;
                        }
                        std::string said = ld_trim(rest.substr(eq + 1, e - eq - 1));
                        for (size_t nl; (nl = said.find_first_of("\r\n")) != std::string::npos;) {  // (on one line, as it is shown)
                            const size_t on = said.find_first_not_of(" \t\r\n", nl), upto = said.find_last_not_of(" \t", nl - 1) + 1;
                            said.replace(upto, on - upto, " ");
                        }
                        return said;
                    }
                    return {};
                };
                r.origin = setting({"ORIGIN", "org", "o"});
                r.length = setting({"LENGTH", "len", "l"});
                r.known = ld_number(r.origin, &r.origin_v) && ld_number(r.length, &r.length_v);
                out.push_back(std::move(r));
                at = stop;
            }
        }
    }
    // SECTIONS { .name ... : ... { ... } > REGION AT> REGION ... }
    std::pair<size_t, size_t> sections{std::string::npos, std::string::npos};
    if (const size_t s = ld_keyword(t, "SECTIONS"); s != std::string::npos) {
        const size_t open = t.find('{', s);
        if (open != std::string::npos) {
            sections = ld_block(t, open);
            const size_t end = sections.second == std::string::npos ? t.size() : sections.second;
            size_t stmt = open + 1;
            for (size_t i = open + 1; i < end; ++i) {
                if (t[i] == ';' || t[i] == '}') {
                    stmt = i + 1;
                    continue;
                }
                if (t[i] != '{') continue;
                // (An output section's header: a name, then up to a colon.)
                const std::string head = ld_trim(std::string_view(t).substr(stmt, i - stmt));
                const auto [o, close] = ld_block(t, i);
                const size_t after = close == std::string::npos ? end : close;
                // (What follows its }: > REGION, AT> REGION, up to the line's end.)
                size_t tail_end = after + 1;
                while (tail_end < end && t[tail_end] != '\n' && t[tail_end] != ';') ++tail_end;
                if (!head.empty() && head.find(':') != std::string::npos && (ld_ident(head[0]))) {
                    size_t n = 0;
                    while (n < head.size() && ld_ident(head[n])) ++n;
                    LdItem sec;
                    sec.kind = 's';
                    sec.name = head.substr(0, n);
                    size_t n0 = stmt;
                    while (n0 < i && std::isspace(static_cast<unsigned char>(t[n0]))) ++n0;
                    sec.offset = n0, sec.line = line_of(n0);
                    const std::string_view tail = after + 1 < end ? std::string_view(t).substr(after + 1, tail_end - after - 1) : std::string_view{};
                    for (size_t g = tail.find('>'); g != std::string_view::npos; g = tail.find('>', g + 1)) {
                        size_t w = g + 1;
                        while (w < tail.size() && std::isspace(static_cast<unsigned char>(tail[w]))) ++w;
                        size_t w1 = w;
                        while (w1 < tail.size() && ld_ident(tail[w1])) ++w1;
                        size_t b = g;
                        while (b > 0 && std::isspace(static_cast<unsigned char>(tail[b - 1]))) --b;
                        const bool at = b >= 2 && (tail.substr(b - 2, 2) == "AT" || tail.substr(b - 2, 2) == "at");
                        (at ? sec.load : sec.region) = std::string(tail.substr(w, w1 - w));
                    }
                    if (const size_t a = head.find("AT("); a != std::string::npos && sec.load.empty()) {
                        const size_t c = head.find(')', a);
                        if (c != std::string::npos) sec.load = ld_trim(std::string_view(head).substr(a + 3, c - a - 3));
                    }
                    out.push_back(std::move(sec));
                }
                i = std::min(tail_end, end) - 1;
                stmt = std::min(tail_end, end);
            }
        }
    }
    // Symbols: NAME = expr; and PROVIDE(NAME = expr) (not in MEMORY's settings).
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] != '=' || (i + 1 < t.size() && t[i + 1] == '=') || (i > 0 && std::strchr("=!<>+-*/&|", t[i - 1]))) continue;
        if (memory.first != std::string::npos && i > memory.first && (memory.second == std::string::npos || i < memory.second)) continue;
        size_t e = i;
        while (e > 0 && std::isspace(static_cast<unsigned char>(t[e - 1]))) --e;
        size_t b = e;
        while (b > 0 && ld_ident(t[b - 1])) --b;
        if (b == e || t[b] == '.' || std::isdigit(static_cast<unsigned char>(t[b]))) continue;
        LdItem y;
        y.kind = 'y';
        y.name = t.substr(b, e - b);
        y.offset = b, y.line = line_of(b);
        size_t v = i + 1;
        int depth = 0;
        for (; v < t.size(); ++v) {
            if (t[v] == '(') ++depth;
            else if (t[v] == ')' && --depth < 0) break;
            else if (t[v] == ';' || t[v] == '\n') break;
        }
        y.value = ld_trim(std::string_view(t).substr(i + 1, v - i - 1));
        bool again = false;
        for (const LdItem& o : out) again |= o.kind == 'y' && o.name == y.name;
        if (!again) out.push_back(std::move(y));
    }
    std::ranges::stable_sort(out, [](const LdItem& a, const LdItem& b) { return a.offset < b.offset; });
    return out;
}

// ---------------------------------------------------------------- CubeMX's USER CODE blocks

std::vector<std::pair<u32, u32>> user_code_blocks(std::string_view text) {
    std::vector<std::pair<u32, u32>> out;
    u32 line = 0;
    i64 open = -1;
    for (size_t at = 0; at <= text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = text.substr(at, nl - at);
        if (l.find("USER CODE BEGIN") != std::string_view::npos) open = line;
        else if (l.find("USER CODE END") != std::string_view::npos && open >= 0) {
            out.emplace_back(static_cast<u32>(open) + 1, line - 1);  // (an empty block: its first line after its last)
            open = -1;
        }
        ++line;
        at = nl + 1;
    }
    return out;
}

}  // namespace blit
