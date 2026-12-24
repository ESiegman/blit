#pragma once
// A sound file's samples (audiofile.cpp): what a WAV says of itself (RIFF,
// its big-endian and its 64-bit forms), or what the user says of raw PCM,
// which says nothing; and stretches of them read as numbers. The file is
// asked for through AudioRead, a part at a time, so one of any size is
// never held whole. audioview.hpp draws them. Nothing here plays sound.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// `length` bytes of the file from `at` (fewer at its end); false: it could
// not be read. Called from several threads at once.
using AudioRead = std::function<bool(u64 at, u64 length, std::string* bytes)>;

// How samples are kept: each frame a sample of each channel in turn.
struct AudioFormat {
    enum Kind : u8 { kUnsigned, kSigned, kFloat, kALaw, kMuLaw } kind = kSigned;
    u8 bytes = 2;      // what a sample takes
    u8 bits = 16;      // and how many of its bits, the high ones, are its value
    bool big = false;  // its high byte first
    u32 rate = 48000;  // frames a second
    u32 channels = 1;
    u64 skip = 0;      // raw: bytes before the first sample
    u64 frame_bytes() const { return static_cast<u64>(bytes) * channels; }
    std::string samples() const;  // "16-bit integer", "24-bit integer in 32", "32-bit float, big-endian"
    std::string text() const;     // as audio_format_parse reads it: "48000 2 s16le"
    bool operator==(const AudioFormat&) const = default;
};
// A raw file's format as it is typed: its rate, its channels and its
// samples, in any order ("16000 1 s16le", "44.1k stereo f32"), and
// skip=BYTES. What is left out stays as `out` has it. False, and why.
bool audio_format_parse(std::string_view text, AudioFormat* out, std::string* why);

struct AudioFile {
    std::string container;  // "WAV", "RF64", "raw PCM"
    AudioFormat format;
    u64 data_at = 0;        // where its samples start
    u64 frames = 0;
    std::string note;       // what is wrong with it, though it is read ("")
    double seconds() const { return static_cast<double>(frames) / format.rate; }
};

// Whether a file opens as sound, by its name (and its first bytes, where
// there are any: other files are called .pcm and .raw too): a WAV, or raw
// PCM, of which its name may say how its samples are kept (.s16le), into
// `format`.
enum class AudioKind : u8 { kNone, kWav, kRaw };
AudioKind audio_kind(std::string_view path, std::string_view head, AudioFormat* format = nullptr);

bool audio_read_wav(const AudioRead& read, u64 size, AudioFile* out, std::string* why);
bool audio_read_raw(const AudioFormat& format, u64 size, AudioFile* out, std::string* why);

// `count` samples in a row as numbers (a whole one's full scale is 1; a
// float's NaN 0).
void audio_decode(const AudioFormat& format, const u8* bytes, size_t count, float* out);
// `count` frames from `from` on, their channels in turn; 0 where the file
// has none. False if the file could not be read.
bool audio_frames(const AudioFile& file, const AudioRead& read, i64 from, u64 count, std::vector<float>* out);

}  // namespace blit
