// Sound files (audiofile.hpp) of every kind blit reads, made here, and what
// is drawn of them (audioview.hpp): a tone at its frequency and its level.
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <functional>
#include <numbers>
#include <string>

#include "audiofile.hpp"
#include "audioview.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static void near(const std::string& what, double got, double want, double by) {
    if (std::abs(got - want) <= by) return;
    std::printf("FAIL: %s\n    expected %g within %g\n    got      %g\n", what.c_str(), want, by, got);
    ++failed;
}

static std::string num(u64 v, int n, bool big = false) {
    std::string s;
    for (int i = 0; i < n; ++i) s += static_cast<char>(v >> (8 * (big ? n - 1 - i : i)));
    return s;
}

static AudioRead reads(const std::string& bytes) {
    return [&bytes](u64 at, u64 n, std::string* out) { return *out = at < bytes.size() ? bytes.substr(at, n) : std::string(), true; };
}

// One sample as a format keeps it.
static std::string sample(const AudioFormat& f, double v) {
    if (f.kind == AudioFormat::kFloat) return f.bytes == 8 ? num(std::bit_cast<u64>(v), 8, f.big) : num(std::bit_cast<u32>(static_cast<float>(v)), 4, f.big);
    const double full = std::ldexp(1.0, f.bits - 1);
    i64 q = std::llround(std::clamp(v * full, -full, full - 1)) * (1ll << (f.bytes * 8 - f.bits));
    if (f.kind == AudioFormat::kUnsigned) q += 1ll << (f.bytes * 8 - 1);
    return num(static_cast<u64>(q), f.bytes, f.big);
}

static std::string samples(const AudioFormat& f, u64 frames, const std::function<double(double, u32)>& at) {
    std::string s;
    for (u64 i = 0; i < frames; ++i)
        for (u32 c = 0; c < f.channels; ++c) s += sample(f, at(static_cast<double>(i) / f.rate, c));
    return s;
}

static std::string chunk(const std::string& id, const std::string& body, bool big = false) { return id + num(body.size(), 4, big) + body + (body.size() & 1 ? std::string(1, '\0') : ""); }

static std::string fmt(const AudioFormat& f, u32 tag, bool ext = false) {
    const bool b = f.big;
    std::string s = num(ext ? 0xFFFE : tag, 2, b) + num(f.channels, 2, b) + num(f.rate, 4, b) + num(f.rate * f.frame_bytes(), 4, b) + num(f.frame_bytes(), 2, b) + num(ext ? f.bytes * 8u : f.bits, 2, b);
    if (ext) s += num(22, 2, b) + num(f.bits, 2, b) + num(0, 4, b) + num(tag, 2, b) + std::string("\0\0\0\0\x10\0\x80\0\0\xAA\0\x38\x9B\x71", 14);
    return chunk("fmt ", s, b);
}

static std::string wav(const std::string& chunks, const char* id = "RIFF") { return id + num(chunks.size() + 4, 4, std::string(id) == "RIFX") + "WAVE" + chunks; }

static std::string said(const std::string& bytes) {
    AudioFile f;
    std::string why;
    if (!audio_read_wav(reads(bytes), bytes.size(), &f, &why)) return "! " + why;
    return f.container + ", " + std::to_string(f.format.rate) + " Hz, " + std::to_string(f.format.channels) + ", " + f.format.samples() + ", " + std::to_string(f.frames) + (f.note.empty() ? "" : ", " + f.note);
}

static double tone(double t, u32) { return 0.5 * std::sin(2 * std::numbers::pi * 1000 * t); }

// Every kind of sample, in a WAV and raw: the same tone read back, at its frequency and level.
static void kinds() {
    struct Kind {
        const char* raw;
        u8 bits;
        u32 tag;
        bool ext;
        const char* said;
    };
    for (const Kind& k : {Kind{"u8", 8, 1, false, "8-bit unsigned integer"}, Kind{"s16le", 16, 1, false, "16-bit integer"}, Kind{"s16le", 12, 1, false, "12-bit integer in 16"},
                          Kind{"s24le", 24, 1, false, "24-bit integer"}, Kind{"s24le", 20, 1, true, "20-bit integer in 24"}, Kind{"s32le", 24, 1, true, "24-bit integer in 32"},
                          Kind{"s32le", 32, 1, true, "32-bit integer"}, Kind{"f32le", 32, 3, false, "32-bit float"}, Kind{"f64le", 64, 3, true, "64-bit float"},
                          Kind{"s16be", 16, 1, false, "16-bit integer, big-endian"}, Kind{"s24be", 24, 1, true, "24-bit integer, big-endian"}, Kind{"f32be", 32, 3, false, "32-bit float, big-endian"}}) {
        AudioFormat f;
        std::string why;
        check(k.raw, audio_format_parse(std::string("48000 2 ") + k.raw, &f, &why) ? "yes" : why, "yes");
        f.bits = k.bits;
        const std::string data = samples(f, 9600, tone), bytes = wav(fmt(f, k.tag, k.ext) + chunk("LIST", "odd", f.big) + chunk("data", data, f.big), f.big ? "RIFX" : "RIFF");
        check(std::string("a WAV of ") + k.said, said(bytes), std::string(f.big ? "WAV (RIFX)" : "WAV") + ", 48000 Hz, 2, " + k.said + ", 9600");
        AudioFile file, raw;
        (void)audio_read_wav(reads(bytes), bytes.size(), &file, &why);
        for (const bool as_raw : {false, true}) {
            if (as_raw && !audio_read_raw(f, data.size(), &raw, &why)) check("raw", why, "read");
            AudioTone t;
            const std::string what = std::string(as_raw ? "raw: " : "a WAV: ") + k.said;
            check(what, audio_tone(as_raw ? raw : file, reads(as_raw ? data : bytes), 4800, 4096, kAudioAll, &t) ? "a tone" : "none", "a tone");
            near(what + ": its frequency", t.hz, 1000, 0.5);
            near(what + ": its level", t.db, -6.02, 0.1);
            std::vector<float> v;
            (void)audio_frames(as_raw ? raw : file, reads(as_raw ? data : bytes), 12, 1, &v);
            near(what + ": a sample", v[0], 0.5, k.bits == 8 ? 0.01 : 0.001);
        }
    }
    // Signed 8 and the unsigned wide ones are raw's alone; G.711's by its table (ITU's values).
    std::string why;
    for (const char* k : {"s8", "u16le", "u16be", "s32be", "f64be"}) {
        AudioFormat f;
        (void)audio_format_parse(std::string("8000 1 ") + k, &f, &why);
        float v = 0;
        const std::string b = sample(f, -0.25);
        audio_decode(f, reinterpret_cast<const u8*>(b.data()), 1, &v);
        near(k, v, -0.25, 1e-6);
    }
    const u8 law[] = {0xD5, 0x55, 0xAA, 0x2A, 0xFF, 0x80, 0x00};
    float v[7];
    AudioFormat a;
    (void)audio_format_parse("alaw", &a, &why);
    audio_decode(a, law, 4, v);
    near("A-law: its least", v[0] * 4096, 1, 0), near("A-law: below 0", v[1] * 4096, -1, 0), near("A-law: its most", v[2] * 4096, 4032, 0), near("A-law: its lowest", v[3] * 4096, -4032, 0);
    (void)audio_format_parse("mulaw", &a, &why);
    audio_decode(a, law + 4, 3, v);
    near("mu-law: 0", v[0], 0, 0), near("mu-law: its most", v[1] * 8192, 8031, 0), near("mu-law: its lowest", v[2] * 8192, -8031, 0);
    const u32 odd[] = {0x7FC00000, 0x7F800000, 0x40000000};
    (void)audio_format_parse("f32", &a, &why);
    audio_decode(a, reinterpret_cast<const u8*>(odd), 3, v);
    near("a float's NaN", v[0], 0, 0), near("and infinity", v[1], 0, 0), near("and one past full scale", v[2], 2, 0);
}

static void containers() {
    AudioFormat f;
    f.rate = 8000;
    const std::string data = samples(f, 800, tone), head = fmt(f, 1);
    check("RF64: its length in ds64", said(wav(chunk("ds64", num(0, 8) + num(data.size(), 8) + num(800, 8) + num(0, 4)) + head + "data" + num(0xFFFFFFFF, 4) + data + "junk", "RF64")), "RF64, 8000 Hz, 1, 16-bit integer, 800");
    check("written to a pipe: no length", said("RIFF" + num(0xFFFFFFFF, 4) + "WAVE" + head + "data" + num(0xFFFFFFFF, 4) + data), "WAV, 8000 Hz, 1, 16-bit integer, 800");
    check("cut short", said(wav(head + "data" + num(16000, 4) + data)), "WAV, 8000 Hz, 1, 16-bit integer, 800, cut short: it says it is 1.000 s long");
    check("packed samples", said(wav(fmt(f, 0x11) + chunk("data", data))), "! its samples are packed as IMA ADPCM, which blit does not unpack");
    check("an unknown kind", said(wav(fmt(f, 0x1234) + chunk("data", data))), "! its samples are of a kind blit does not know (0x1234)");
    check("no samples", said(wav(head)), "! it has no samples");
    check("no format", said(wav(chunk("LIST", "abcd"))), "! it does not say what its samples are");
    check("data before its format", said(wav(chunk("data", data) + head)), "! its samples come before their format");
    check("not one", said("RIFF....AVI LIST"), "! not a WAV: it does not start as one");
    check("empty", said(""), "! the file is empty");
    // (Cut anywhere, it is read or refused, never past its end.)
    const std::string whole = wav(head + chunk("data", data.substr(0, 16)));
    for (size_t n = 0; n < whole.size(); ++n) (void)said(whole.substr(0, n));
}

static void raw_formats() {
    const auto parsed = [](const std::string& s) {
        AudioFormat f;
        std::string why;
        return audio_format_parse(s, &f, &why) ? f.text() : "! " + why;
    };
    check("rate, channels, samples", parsed("16000 1 s16le"), "16000 1 s16le");
    check("a kind there is not", parsed("48k s17le"), "! \"s17le\" is no rate, number of channels or kind of sample (u8, s16le, s24le, s32le, f32le, f64le, alaw, mulaw...)");
    check("any order", parsed("stereo, float32, 44.1 kHz"), "44100 2 f32le");
    check("in part: the rest as it was", parsed("24-bit"), "48000 1 s24le");
    check("units apart", parsed("8000 Hz 6 ch mulaw"), "8000 6 mulaw");
    check("a header left out", parsed("48k 2 s32be skip=512"), "48000 2 s32be skip=512");
    check("nothing", parsed("  "), "! no format given");
    AudioFormat f;
    f.channels = 2;
    AudioFile file;
    std::string why;
    check("bytes over", audio_read_raw(f, 4001, &file, &why) ? std::to_string(file.frames) + ", " + file.note : why, "1000, 1 byte left over at the end: is the format right?");
    check("too short", audio_read_raw(f, 3, &file, &why) ? "read" : why, "the file has no whole frame in that format (4 bytes each)");
    const auto kind = [](const char* path, std::string_view head = std::string_view("\0\1", 2)) {
        AudioFormat g;
        const AudioKind k = audio_kind(path, head, &g);
        return k == AudioKind::kNone ? std::string("no") : k == AudioKind::kWav ? "WAV" : g.text();
    };
    check("a WAV by its name", kind("/a/Tone.WAV"), "WAV");
    check("raw by its name", kind("mic.pcm") + ", " + kind("mic.f32") + ", " + kind("call.mulaw") + ", " + kind("dump.raw"), "48000 1 s16le, 48000 1 f32le, 48000 1 mulaw, 48000 1 s16le");
    check("others so named", kind("std.pcm", "CPCH....") + kind("lib_rdict.pcm", "root\x00") + kind("op.raw", "Title: * op") + kind("notes.raw", "only words\n") + kind("wav") + kind("a.wav.txt"), "nononononono");
}

// Where the spectrogram is brightest in a column, as a frequency.
static double brightest(const AudioPicture& p, const AudioAsk& a, u32 rate, int x) {
    int at = 0;
    for (int y = 0; y < a.spec_h; ++y)
        if (p.db[static_cast<size_t>(y * a.w + x)] > p.db[static_cast<size_t>(at * a.w + x)]) at = y;
    return audio_hz_at(a, rate, (at + 0.5) / a.spec_h);
}

static void drawn() {
    // A second at 440 Hz on the left and 5 kHz on the right, then a second of 12 kHz on both, quieter.
    AudioFormat f;
    f.channels = 2;
    const std::string data = samples(f, 96000, [](double t, u32 c) {
        const double hz = t >= 1 ? 12000 : c ? 5000 : 440;
        return (t >= 1 ? 0.05 : 0.5) * std::sin(2 * std::numbers::pi * hz * t);
    });
    AudioFile file;
    std::string why;
    (void)audio_read_raw(f, data.size(), &file, &why);
    AudioPeaks peaks;
    std::atomic<u64> asked{0};
    const AudioRead read = [&](u64 at, u64 n, std::string* out) { return asked += n, *out = data.substr(at, n), true; };
    const auto on = [] { return false; };
    check("gone through", audio_peaks(file, read, &peaks, on) ? std::to_string(peaks.blocks()) : "no", "375");
    near("its loudest", peaks.loudest, 0.5, 1e-3);
    near("a stretch's mean square", peaks.power[0], 0.125, 0.02);
    AudioAsk a;
    a.to = 96000, a.w = 400, a.wave_h = 100, a.gap = 4, a.spec_h = 240, a.lanes = 2;
    a.wave[0] = a.rms[0] = 1;
    AudioPicture p;
    const auto red = [&](int x, int y0, int y1) {  // (the wave's pixels down a column)
        int n = 0;
        for (int y = y0; y < y1; ++y) n += p.rgba[static_cast<size_t>((y * a.w + x) * 4)] == 255;
        return n;
    };
    for (const bool log : {false, true}) {
        a.log = log;
        const std::string how = log ? "by octaves: " : "";
        const double row = log ? 0.03 : 100;  // (a row's: a hundredth of its frequency, or 100 Hz)
        a.channel = 0;
        check(how + "drawn", audio_draw(file, read, peaks, a, &p, on) ? "yes" : "no", "yes");
        near(how + "the left at 440 Hz", brightest(p, a, 48000, 100), 440, log ? 440 * row : row);
        a.channel = 1;
        (void)audio_draw(file, read, peaks, a, &p, on);
        near(how + "the right at 5 kHz", brightest(p, a, 48000, 100), 5000, log ? 5000 * row : row);
        near(how + "then 12 kHz", brightest(p, a, 48000, 300), 12000, log ? 12000 * row : row);
        near("its frequency back to its place", audio_hz_at(a, 48000, audio_down_at(a, 48000, 5000)), 5000, 1e-6);
    }
    a.channel = kAudioAll, a.log = false;
    (void)audio_draw(file, read, peaks, a, &p, on);
    near("all channels: the left's half", p.db[static_cast<size_t>(static_cast<int>(audio_down_at(a, 48000, 5000) * a.spec_h) * a.w + 100)], -9, 1.5);
    near("the waveform: half of its lane's height", red(100, 0, 46), 23, 2);
    near("and a tenth of that after", red(300, 0, 46), 3, 1);
    a.fit = true;
    (void)audio_draw(file, read, peaks, a, &p, on);
    near("fitted: all of its lane", red(100, 0, 46), 44, 2);
    // Close in: read from the file, no more of it than is on show.
    a.from = 48000, a.to = 48032, a.fit = false, a.channel = 0, a.window = 256;
    asked = 0;
    check("32 samples of it", audio_draw(file, read, peaks, a, &p, on) ? "yes" : "no", "yes");
    if (asked > 4u * 400 * 256 + 1024) check("no more read than is on show", std::to_string(asked), "less");
    a.from = 500, a.to = 700, a.window = 4096;
    (void)audio_draw(file, read, peaks, a, &p, on);
    near("a tone longer than what is on show", brightest(p, a, 48000, 200), 440, 100);
    check("stopped", audio_draw(file, read, peaks, a, &p, [] { return true; }) ? "drawn" : "stopped", "stopped");
    AudioTone t;
    check("silence before it starts", audio_tone(file, read, -5000, 2048, kAudioAll, &t) ? "a tone" : "none", "none");
    // Tones between two bins: their frequency and level all the same.
    for (const double hz : {997.0, 1003.3, 1011.7}) {
        AudioFormat m;
        const std::string one = samples(m, 4800, [&](double s, u32) { return 0.25 * std::sin(2 * std::numbers::pi * hz * s); });
        (void)audio_read_raw(m, one.size(), &file, &why);
        (void)audio_tone(file, reads(one), 2400, 2048, kAudioAll, &t);
        near("a tone between two bins", t.hz, hz, 0.2);
        near("and its level", t.db, -12.04, 0.05);
    }
}

static void axes() {
    const auto of = [](const AudioTicks& t) {
        std::string s;
        for (const auto& [at, text] : t) s += (s.empty() ? "" : ", ") + text;
        return s;
    };
    check("time", of(audio_time_ticks(0, 3, 8)), "0.0 s, 0.5 s, 1.0 s, 1.5 s, 2.0 s, 2.5 s, 3.0 s");
    check("time, close in", of(audio_time_ticks(1.0001, 1.0009, 5)), "1.0002 s, 1.0004 s, 1.0006 s, 1.0008 s");
    check("time, an hour and a half", of(audio_time_ticks(0, 5400, 6)), "0 s, 15:00, 30:00, 45:00, 1:00:00, 1:15:00, 1:30:00");
    AudioAsk a;
    check("frequency", of(audio_hz_ticks(a, 48000, 6)), "0 Hz, 5 kHz, 10 kHz, 15 kHz, 20 kHz");
    a.log = true;
    check("frequency, by octaves", of(audio_hz_ticks(a, 48000, 12)), "50 Hz, 100 Hz, 200 Hz, 500 Hz, 1 kHz, 2 kHz, 5 kHz, 10 kHz, 20 kHz");
    check("a time", audio_time(1.25) + ", " + audio_time(59.9996) + ", " + audio_time(3725.5), "1.250 s, 1:00.000, 1:02:05.500");
    check("a level", audio_db(0.5) + ", " + audio_db(0), "-6.0 dB, -\xE2\x88\x9E dB");
}

int main() {
    kinds();
    containers();
    raw_formats();
    drawn();
    axes();
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
