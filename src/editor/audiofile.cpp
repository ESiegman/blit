// A sound file's samples (audiofile.hpp): a WAV's chunks walked, raw PCM's
// format read as it is typed, and samples of each kind made numbers. A kind
// of sample is a row of kSamples; what a WAV calls the ones blit does not
// unpack is a row of kPacked.
#include "audiofile.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "strutil.hpp"

namespace blit {

namespace {

// Raw samples by name: ffmpeg's and SoX's, and a file's extension.
struct SampleName {
    const char* names;  // (the first is the one written)
    AudioFormat::Kind kind;
    u8 bytes;
    bool big;
};
constexpr SampleName kSamples[] = {
    {"u8 uint8", AudioFormat::kUnsigned, 1, false},
    {"s8 i8 int8", AudioFormat::kSigned, 1, false},
    {"s16le s16 i16 int16 sw 16-bit 16bit", AudioFormat::kSigned, 2, false},
    {"s16be", AudioFormat::kSigned, 2, true},
    {"u16le u16 uint16", AudioFormat::kUnsigned, 2, false},
    {"u16be", AudioFormat::kUnsigned, 2, true},
    {"s24le s24 i24 int24 24-bit 24bit", AudioFormat::kSigned, 3, false},
    {"s24be", AudioFormat::kSigned, 3, true},
    {"s32le s32 i32 int32 32-bit 32bit", AudioFormat::kSigned, 4, false},
    {"s32be", AudioFormat::kSigned, 4, true},
    {"f32le f32 float float32", AudioFormat::kFloat, 4, false},
    {"f32be", AudioFormat::kFloat, 4, true},
    {"f64le f64 double float64", AudioFormat::kFloat, 8, false},
    {"f64be", AudioFormat::kFloat, 8, true},
    {"alaw al", AudioFormat::kALaw, 1, false},
    {"mulaw ulaw ul", AudioFormat::kMuLaw, 1, false},
};

const SampleName* sample_named(std::string_view name) {
    for (const SampleName& s : kSamples)
        for (const std::string_view n : str_split(s.names, ' '))
            if (n == name) return &s;
    return nullptr;
}

void set_samples(AudioFormat* f, const SampleName& s) {
    f->kind = s.kind, f->bytes = s.bytes, f->big = s.big;
    f->bits = static_cast<u8>(s.bytes * 8);
}

// A WAV's samples blit does not unpack, by their tag.
struct Packed {
    u32 tag;
    const char* name;
};
constexpr Packed kPacked[] = {{0x0002, "Microsoft ADPCM"}, {0x0011, "IMA ADPCM"}, {0x0022, "TrueSpeech"}, {0x0031, "GSM 6.10"}, {0x0050, "MPEG audio"},
                              {0x0055, "MP3"}, {0x00FF, "AAC"}, {0x0161, "Windows Media Audio"}, {0x2000, "AC-3"}, {0xF1AC, "FLAC"}};

u64 number(const u8* p, size_t n, bool big) {
    u64 v = 0;
    for (size_t i = 0; i < n; ++i) v |= static_cast<u64>(p[big ? n - 1 - i : i]) << (8 * i);
    return v;
}

// G.711's: 8 bits that stand for 13 and 14.
float a_law(u8 b) {
    b ^= 0x55;
    const int seg = (b >> 4) & 7, low = b & 15;
    const int v = seg ? (low * 2 + 33) << (seg - 1) : low * 2 + 1;
    return static_cast<float>(b & 0x80 ? v : -v) / 4096.0f;
}
float mu_law(u8 b) {
    b = static_cast<u8>(~b);
    const int v = ((((b & 15) << 1) + 33) << ((b >> 4) & 7)) - 33;
    return static_cast<float>(b & 0x80 ? -v : v) / 8192.0f;
}

const std::array<float, 256>& law_table(bool mu) {
    static const auto kBoth = [] {
        std::array<std::array<float, 256>, 2> t{};
        for (size_t i = 0; i < 256; ++i) t[0][i] = a_law(static_cast<u8>(i)), t[1][i] = mu_law(static_cast<u8>(i));
        return t;
    }();
    return kBoth[mu ? 1 : 0];
}

}  // namespace

std::string AudioFormat::samples() const {
    if (kind == kALaw) return "A-law";
    if (kind == kMuLaw) return "\xC2\xB5-law";
    std::string s = std::to_string(bits) + "-bit " + (kind == kFloat ? "float" : kind == kUnsigned ? "unsigned integer" : "integer");
    if (bits != bytes * 8) s += " in " + std::to_string(bytes * 8);
    return s + (big && bytes > 1 ? ", big-endian" : "");
}

std::string AudioFormat::text() const {
    std::string s = std::to_string(rate) + " " + std::to_string(channels);
    for (const SampleName& n : kSamples)
        if (n.kind == kind && n.bytes == bytes && n.big == big) {
            s += " " + std::string(str_split(n.names, ' ')[0]);
            break;
        }
    if (skip) s += " skip=" + std::to_string(skip);
    return s;
}

bool audio_format_parse(std::string_view text, AudioFormat* out, std::string* why) {
    AudioFormat f = *out;
    std::string all = str_lower(text);
    for (char& c : all)
        if (c == ',' || c == '\t') c = ' ';
    for (const std::string_view unit : {" khz", " hz", " ch"})  // ("44.1 kHz": the unit with its number)
        for (size_t at = 0; (at = all.find(unit, at)) != std::string::npos;) all.erase(at, 1);
    bool any = false;
    for (const std::string_view part : str_split(all, ' ')) {
        if (part.empty()) continue;
        any = true;
        const std::string word(part);
        if (const SampleName* s = sample_named(word)) {
            set_samples(&f, *s);
            continue;
        }
        if (word == "mono" || word == "stereo") {
            f.channels = word == "mono" ? 1 : 2;
            continue;
        }
        const bool skip = word.starts_with("skip=");
        const char* const from = word.c_str() + (skip ? 5 : 0);
        char* end = nullptr;
        const bool digit = *from >= '0' && *from <= '9';
        const double v = digit ? std::strtod(from, &end) : 0;
        const std::string_view unit = digit ? std::string_view(end) : std::string_view();
        const double by = unit == "k" || unit == "khz" ? 1000 : 1;
        if (skip && digit && unit.empty() && v < 1e15) {
            f.skip = static_cast<u64>(v);
        } else if (digit && unit == "ch" ? v >= 1 && v <= 1024 : digit && unit.empty() && v >= 1 && v <= 64 && v == std::floor(v)) {
            f.channels = static_cast<u32>(v);
        } else if (digit && (unit.empty() || unit == "hz" || by > 1) && v * by >= 100 && v * by <= 1e9) {
            f.rate = static_cast<u32>(std::lround(v * by));
        } else {
            return *why = "\"" + word + "\" is no rate, number of channels or kind of sample (u8, s16le, s24le, s32le, f32le, f64le, alaw, mulaw...)", false;
        }
    }
    if (!any) return *why = "no format given", false;
    *out = f;
    return true;
}

AudioKind audio_kind(std::string_view path, std::string_view head, AudioFormat* format) {
    const std::string_view base = path_base(path);
    const size_t dot = base.rfind('.');
    if (dot == std::string_view::npos || dot == 0) return AudioKind::kNone;
    const std::string ext = str_lower(base.substr(dot + 1));
    if (ext == "wav" || ext == "wave" || ext == "bwf" || ext == "rf64") return AudioKind::kWav;
    if (ext == "pcm" || ext == "raw") {
        // (Clang's modules and ROOT's are .pcm, SPICE's results .raw: they say so in their first bytes. Text is no sound.)
        if (head.starts_with("CPCH") || head.starts_with("root") || head.starts_with("BC\xC0\xDE")) return AudioKind::kNone;
        const bool text = !head.empty() && std::ranges::all_of(head, [](char c) { return static_cast<u8>(c) >= 32 ? static_cast<u8>(c) < 127 : c == '\n' || c == '\r' || c == '\t'; });
        return text || head.starts_with("Title:") ? AudioKind::kNone : AudioKind::kRaw;
    }
    // (Only names no other kind of file has: not .al, .double, .u16.)
    static constexpr std::string_view kExts[] = {"s16", "s16le", "s16be", "s24", "s24le", "s24be", "s32", "s32le", "s32be", "f32", "f32le", "f32be", "f64", "f64le", "f64be", "s8", "u8", "alaw", "mulaw", "ulaw"};
    if (std::ranges::find(kExts, ext) == std::end(kExts)) return AudioKind::kNone;
    if (format) set_samples(format, *sample_named(ext));
    return AudioKind::kRaw;
}

bool audio_read_raw(const AudioFormat& format, u64 size, AudioFile* out, std::string* why) {
    *out = {};
    out->container = "raw PCM";
    out->format = format;
    out->data_at = std::min(format.skip, size);
    const u64 data = size - out->data_at, frame = format.frame_bytes();
    if (!frame || !format.rate) return *why = "a format with no channels or no rate", false;
    out->frames = data / frame;
    if (!out->frames) return *why = "the file has no whole frame in that format (" + std::to_string(frame) + " bytes each)", false;
    if (data % frame) out->note = std::to_string(data % frame) + (data % frame == 1 ? " byte" : " bytes") + " left over at the end: is the format right?";
    return true;
}

bool audio_read_wav(const AudioRead& read, u64 size, AudioFile* out, std::string* why) {
    *out = {};
    std::string b;
    const auto get = [&](u64 at, u64 n) { return at < size && read(at, std::min(n, size - at), &b) && b.size() >= std::min(n, size - at); };
    const auto num = [&](size_t at, size_t n, bool big) { return number(reinterpret_cast<const u8*>(b.data()) + at, n, big); };
    if (!get(0, 12) || b.size() < 12 || b.compare(8, 4, "WAVE") != 0) return *why = size ? "not a WAV: it does not start as one" : "the file is empty", false;
    const std::string id = b.substr(0, 4);
    const bool big = id == "RIFX", wide = id == "RF64" || id == "BW64";
    if (id != "RIFF" && !big && !wide) return *why = "not a WAV: it does not start as one", false;
    out->container = wide ? id : big ? "WAV (RIFX)" : "WAV";
    AudioFormat& f = out->format;
    f.big = big;
    u64 wide_data = 0, align = 0;
    bool have = false;
    // (4096 chunks at most: a broken file is not walked for ever.)
    u64 at = 12;
    for (int n = 0; n < 4096 && at + 8 <= size; ++n) {
        if (!get(at, 8)) return *why = "the file could not be read", false;
        const std::string name = b.substr(0, 4);
        u64 length = num(4, 4, big);
        const u64 body = at + 8;
        if (name == "ds64" && wide && get(body, 24) && b.size() == 24) {
            wide_data = num(8, 8, false);
        } else if (name == "fmt ") {
            if (length < 14 || !get(body, std::min<u64>(length, 40)) || b.size() < 14) return *why = "its format chunk is cut short", false;
            u32 tag = static_cast<u32>(num(0, 2, big));
            f.channels = static_cast<u32>(num(2, 2, big)), f.rate = static_cast<u32>(num(4, 4, big));
            align = num(12, 2, big);
            u32 bits = b.size() >= 16 ? static_cast<u32>(num(14, 2, big)) : 8;
            if (!f.channels || !f.rate) return *why = "its format says " + std::string(f.channels ? "0 Hz" : "no channels"), false;
            if (f.channels > 1024) return *why = "it has " + std::to_string(f.channels) + " channels, more than blit reads", false;
            u32 valid = bits;
            if (tag == 0xFFFE && b.size() >= 40) {  // (extensible: the tag is a GUID's first two bytes)
                valid = static_cast<u32>(num(18, 2, big));
                tag = static_cast<u32>(num(24, 2, big));
            }
            u64 bytes = align / f.channels;
            if (align % f.channels || !bytes) bytes = (bits + 7) / 8;
            if (!valid || valid > bytes * 8) valid = static_cast<u32>(bytes * 8);
            f.bytes = static_cast<u8>(std::min<u64>(bytes, 255)), f.bits = static_cast<u8>(std::min<u32>(valid, 255));
            if (tag == 1 && bytes >= 1 && bytes <= 4) {
                f.kind = bytes == 1 ? AudioFormat::kUnsigned : AudioFormat::kSigned;
            } else if (tag == 3 && (bytes == 4 || bytes == 8)) {
                f.kind = AudioFormat::kFloat, f.bits = static_cast<u8>(bytes * 8);
            } else if ((tag == 6 || tag == 7) && bytes == 1) {
                f.kind = tag == 6 ? AudioFormat::kALaw : AudioFormat::kMuLaw;
            } else {
                for (const Packed& p : kPacked)
                    if (p.tag == tag) return *why = "its samples are packed as " + std::string(p.name) + ", which blit does not unpack", false;
                if (tag == 1 || tag == 3) return *why = "its samples are of " + std::to_string(bytes * 8) + " bits, " + (tag == 3 ? "no float blit reads" : "more than blit reads"), false;
                return *why = "its samples are of a kind blit does not know (" + hex_u64(tag, 4) + ")", false;
            }
            have = true;
        } else if (name == "data") {
            if (!have) return *why = "its samples come before their format", false;
            if (wide && length == 0xFFFFFFFF) length = wide_data;
            const u64 there = size - body;
            // (A program that wrote it to a pipe could not go back to say how long it is.)
            const bool open = length == 0xFFFFFFFF || length == 0x7FFFFFFF || length >= 0xFFFFF000 || (!length && there);
            if (!open && length > there) {
                const double says = static_cast<double>(length) / static_cast<double>(f.frame_bytes()) / f.rate;
                char s[96];
                std::snprintf(s, sizeof s, "cut short: it says it is %.3f s long", says);
                out->note = s;
            }
            out->data_at = body;
            out->frames = (open ? there : std::min(length, there)) / f.frame_bytes();
            if (!out->frames) return *why = "it has no samples", false;
            return true;
        }
        if (length > size - body) break;
        at = body + length + (length & 1);
    }
    return *why = have ? "it has no samples" : "it does not say what its samples are", false;
}

void audio_decode(const AudioFormat& f, const u8* p, size_t count, float* out) {
    const size_t n = f.bytes;
    if (f.kind == AudioFormat::kALaw || f.kind == AudioFormat::kMuLaw) {
        const std::array<float, 256>& t = law_table(f.kind == AudioFormat::kMuLaw);
        for (size_t i = 0; i < count; ++i) out[i] = t[p[i]];
        return;
    }
    if (f.kind == AudioFormat::kFloat) {
        for (size_t i = 0; i < count; ++i, p += n) {
            const u64 raw = number(p, n, f.big);
            const float v = n == 8 ? static_cast<float>(std::bit_cast<double>(raw)) : std::bit_cast<float>(static_cast<u32>(raw));
            out[i] = std::isfinite(v) ? v : 0.0f;
        }
        return;
    }
    // (Whole numbers, up to 32 bits: their high bit put at the top of an i32, an unsigned one's turned over.)
    const u32 up = static_cast<u32>(32 - 8 * n), flip = f.kind == AudioFormat::kUnsigned ? 0x80000000u : 0;
    for (size_t i = 0; i < count; ++i, p += n)
        out[i] = static_cast<float>(static_cast<i32>((static_cast<u32>(number(p, n, f.big)) << up) ^ flip)) / 2147483648.0f;
}

bool audio_frames(const AudioFile& file, const AudioRead& read, i64 from, u64 count, std::vector<float>* out) {
    const u64 ch = file.format.channels, each = file.format.frame_bytes();
    out->assign(count * ch, 0.0f);
    const i64 end = std::min(from + static_cast<i64>(count), static_cast<i64>(file.frames)), start = std::max<i64>(from, 0);
    if (end <= start) return true;
    std::string b;
    if (!read(file.data_at + static_cast<u64>(start) * each, static_cast<u64>(end - start) * each, &b)) return false;
    audio_decode(file.format, reinterpret_cast<const u8*>(b.data()), std::min<u64>(b.size() / each, static_cast<u64>(end - start)) * ch, out->data() + static_cast<u64>(start - from) * ch);
    return true;
}

}  // namespace blit
