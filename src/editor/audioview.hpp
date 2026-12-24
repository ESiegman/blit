#pragma once
// A sound file as a signal (audioview.cpp): its loudest and quietest over
// every stretch of it, its waveform and its spectrogram drawn as pixels,
// the marks along their axes, and the tone that is loudest at a moment.
// Pure, but for the file read through AudioRead: the feature
// (src/app/appaudio.cpp) calls it on a worker.
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "audiofile.hpp"
#include "common.hpp"

namespace blit {

// The whole file gone through once: each stretch of `block` frames'
// lowest, highest and mean square, a channel after another.
struct AudioPeaks {
    u32 block = 256, channels = 0;
    std::vector<float> lo, hi, power;
    float loudest = 0;  // the largest sample either way
    u64 blocks() const { return channels ? lo.size() / channels : 0; }
};
bool audio_peaks(const AudioFile& file, const AudioRead& read, AudioPeaks* out, const std::function<bool()>& stop);

inline constexpr u32 kAudioWindows[] = {256, 512, 1024, 2048, 4096, 8192, 16384};
inline constexpr int kAudioAll = -1;       // every channel
inline constexpr float kAudioRange = 100;  // the decibels a spectrogram's colours span

// What is drawn: the frames from `from` to `to` over `w` pixels, the
// waveform `wave_h` high, a gap, and the spectrogram `spec_h` high.
struct AudioAsk {
    double from = 0, to = 0;
    int w = 0, wave_h = 0, gap = 0, spec_h = 0;
    int px = 1;              // a line's thickness
    int channel = kAudioAll;
    int lanes = 1;           // of all the channels, how many have room (channel: 1)
    u32 window = 2048;       // the spectrogram's: a power of two
    bool log = false;        // its frequencies by octaves
    bool fit = false;        // the waveform as high as its loudest sample, not full scale
    bool dark = true;
    float bg[3] = {}, wave[3] = {}, rms[3] = {}, line[3] = {};
    bool operator==(const AudioAsk&) const = default;
};
struct AudioPicture {
    int w = 0, h = 0;
    std::vector<u8> rgba;
    std::vector<float> db;  // the spectrogram's levels, a row after another (w * spec_h)
};
bool audio_draw(const AudioFile& file, const AudioRead& read, const AudioPeaks& peaks, const AudioAsk& ask, AudioPicture* out, const std::function<bool()>& stop);

// What a waveform's edge stands for, and a spectrogram's brightest colour
// (dB of full scale); a colour of its scale.
float audio_full(const AudioPeaks& peaks, bool fit);
float audio_top_db(const AudioPeaks& peaks);
void audio_colour(const AudioAsk& ask, float level, float rgb[3]);  // (level: 0 to 1)

// The frequency `down` of the way (0 to 1) from a spectrogram's top, and back.
double audio_hz_at(const AudioAsk& ask, u32 rate, double down);
double audio_down_at(const AudioAsk& ask, u32 rate, double hz);

// Marks along an axis, about `most` at most: where, and what is written.
using AudioTicks = std::vector<std::pair<double, std::string>>;
AudioTicks audio_time_ticks(double from_s, double to_s, int most);
AudioTicks audio_hz_ticks(const AudioAsk& ask, u32 rate, int most);
std::string audio_time(double seconds, int decimals = 3);  // "1.250 s", "2:01.250"
std::string audio_hz(double hz);                           // "440.0 Hz", "12.50 kHz"
std::string audio_db(double amplitude);                    // "-6.0 dB", "-\u221E dB"

// The loudest tone in the `window` frames about a moment, of a channel or
// of all: false where there is silence, or the file could not be read.
struct AudioTone {
    double hz = 0, db = 0;
};
bool audio_tone(const AudioFile& file, const AudioRead& read, double at, u32 window, int channel, AudioTone* out);

}  // namespace blit
