// libFuzzer: sound files (audiofile.hpp): a WAV's chunks, its samples
// made numbers, and a raw file's format as it is typed.
#include <cstdint>
#include <string>
#include <vector>

#include "audiofile.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string in(fuzz::bytes(data, size));
    const blit::AudioRead read = [&](blit::u64 at, blit::u64 n, std::string* out) { return *out = at < in.size() ? in.substr(at, n) : std::string(), true; };
    blit::AudioFile f;
    std::string why;
    std::vector<float> v;
    if (blit::audio_read_wav(read, in.size(), &f, &why)) {
        (void)f.format.samples();
        (void)blit::audio_frames(f, read, -4, 64, &v);
        (void)blit::audio_frames(f, read, static_cast<blit::i64>(f.frames) - 4, 64, &v);
    }
    blit::AudioFormat raw;
    (void)blit::audio_kind(in.substr(0, 16), in);
    if (blit::audio_format_parse(in.substr(0, 64), &raw, &why) && blit::audio_read_raw(raw, in.size(), &f, &why)) (void)blit::audio_frames(f, read, 0, 64, &v);
    return 0;
}
