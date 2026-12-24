// A sound file as a signal (audioview.hpp). The spectrogram is a Fourier
// transform about each column's middle (a few of them where a column is
// longer than the window), under a Hann window, a full-scale sine being
// 0 dB; two stretches go through each transform, one as its real part and
// one as its imaginary, since only their powers' sum is wanted.
#include "audioview.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <complex>
#include <cstdio>
#include <numbers>

#include "fft.hpp"
#include "threads.hpp"
#include "viridis.hpp"

namespace blit {

namespace {

constexpr u64 kMostBlocks = 1u << 20;   // (of every channel together: 12 MB)
constexpr float kFloor = -300;          // silence, in dB

std::vector<double> hann(u32 n) {
    std::vector<double> w(n);
    for (u32 k = 0; k < n; ++k) w[k] = 0.5 - 0.5 * std::cos(2 * std::numbers::pi * k / n);
    return w;
}

float db_of(double power) { return power > 1e-30 ? static_cast<float>(10 * std::log10(power)) : kFloor; }

// The mean power at each frequency (0 to half the rate) of the windows
// that start at `starts`, over `channel` (or all), a full-scale sine 1.
class Powers {
public:
    Powers(const AudioFile& file, const AudioRead& read, const Fft& fft, const std::vector<double>& win, int channel)
        : file_(file), read_(read), fft_(fft), win_(win), channel_(channel), x_(win.size()) {}
    bool of(const std::vector<i64>& starts, std::vector<double>* out) {
        const u64 n = win_.size(), half = n / 2, channels = file_.format.channels;
        out->assign(half + 1, 0.0);
        const u64 first = channel_ < 0 ? 0 : static_cast<u64>(channel_), last = channel_ < 0 ? channels : first + 1;
        u64 taken = 0;
        const auto run = [&] {
            fft_.run(x_.data());
            for (u64 k = 0; k <= half; ++k) (*out)[k] += (std::norm(x_[k]) + std::norm(x_[(n - k) & (n - 1)])) / 2;
        };
        for (const i64 s : starts) {
            if (!audio_frames(file_, read_, s, n, &frames_)) return false;
            for (u64 c = first; c < last; ++c, ++taken) {
                const bool second = taken & 1;
                for (u64 k = 0; k < n; ++k) {
                    const double v = static_cast<double>(frames_[k * channels + c]) * win_[k];
                    x_[k] = second ? std::complex<double>(x_[k].real(), v) : std::complex<double>(v, 0);
                }
                if (second) run();
            }
        }
        if (taken & 1) run();
        // (A Hann window's sum is n / 2; a sine's power is in two bins, but for 0 and half the rate.)
        const double by = 16.0 / (static_cast<double>(n) * static_cast<double>(n) * static_cast<double>(std::max<u64>(taken, 1)));
        for (u64 k = 0; k <= half; ++k) (*out)[k] *= k == 0 || k == half ? by / 4 : by;
        return true;
    }

private:
    const AudioFile& file_;
    const AudioRead& read_;
    const Fft& fft_;
    const std::vector<double>& win_;
    int channel_;
    std::vector<std::complex<double>> x_;
    std::vector<float> frames_;
};

void put(AudioPicture* p, int x, int y0, int y1, const float rgb[3]) {
    u8 c[3];
    for (int i = 0; i < 3; ++i) c[i] = static_cast<u8>(std::lround(std::clamp(rgb[i], 0.0f, 1.0f) * 255));
    for (int y = std::max(y0, 0); y < std::min(y1, p->h); ++y) {
        u8* const at = &p->rgba[(static_cast<size_t>(y) * static_cast<size_t>(p->w) + static_cast<size_t>(x)) * 4];
        std::copy(c, c + 3, at);
    }
}

// A column's lowest, highest and mean square of a channel.
struct Column {
    float lo = 0, hi = 0, rms = 0;
};

// The waveform's columns, `channels` of them for each pixel across: of the
// blocks where a pixel is longer than two, else of the samples.
bool wave_columns(const AudioFile& f, const AudioRead& read, const AudioPeaks& peaks, const AudioAsk& a, std::vector<Column>* out, const std::function<bool()>& stop) {
    const u64 ch = f.format.channels;
    const double per = (a.to - a.from) / a.w;
    out->assign(static_cast<u64>(a.w) * ch, {});
    if (per >= 2.0 * peaks.block) {
        const double blocks = static_cast<double>(peaks.blocks());
        for (int x = 0; x < a.w; ++x) {
            const double t0 = (a.from + x * per) / peaks.block, t1 = (a.from + (x + 1) * per) / peaks.block;
            const u64 b0 = static_cast<u64>(std::clamp(std::floor(t0), 0.0, blocks)), b1 = static_cast<u64>(std::clamp(std::ceil(t1), 0.0, blocks));
            if (b1 <= b0) continue;
            for (u64 c = 0; c < ch; ++c) {
                Column& col = (*out)[static_cast<u64>(x) * ch + c];
                col.lo = 2e30f, col.hi = -2e30f;
                double sum = 0;
                for (u64 b = b0; b < b1; ++b) {
                    col.lo = std::min(col.lo, peaks.lo[b * ch + c]), col.hi = std::max(col.hi, peaks.hi[b * ch + c]);
                    sum += static_cast<double>(peaks.power[b * ch + c]);
                }
                col.rms = static_cast<float>(std::sqrt(sum / static_cast<double>(b1 - b0)));
            }
        }
        return true;
    }
    std::vector<float> v;
    // (Samples: a stretch of columns at a time, each column's own and the one after it, so that the line does not break.)
    const int step = static_cast<int>(std::clamp((1 << 18) / std::max(per, 1.0) / static_cast<double>(ch), 1.0, static_cast<double>(a.w)));
    for (int x0 = 0; x0 < a.w; x0 += step) {
        if (stop()) return false;
        const int x1 = std::min(a.w, x0 + step);
        const i64 first = static_cast<i64>(std::floor(a.from + x0 * per));
        const u64 count = static_cast<u64>(static_cast<i64>(std::floor(a.from + x1 * per)) - first) + 2;
        if (!audio_frames(f, read, first, count, &v)) return false;
        const auto at = [&](double t, u64 c) {  // (between two samples: on the line from one to the other)
            const double r = std::max(0.0, t - static_cast<double>(first));
            const u64 i = std::min(static_cast<u64>(r), count - 2);
            const float k = static_cast<float>(std::min(1.0, r - static_cast<double>(i)));
            return v[i * ch + c] + (v[(i + 1) * ch + c] - v[i * ch + c]) * k;
        };
        for (int x = x0; x < x1; ++x) {
            const double t0 = a.from + x * per, t1 = t0 + per;
            const u64 s0 = static_cast<u64>(static_cast<i64>(std::ceil(t0)) - first), s1 = std::min(count, static_cast<u64>(static_cast<i64>(std::floor(t1)) - first) + 1);
            for (u64 c = 0; c < ch; ++c) {
                Column& col = (*out)[static_cast<u64>(x) * ch + c];
                const float e0 = at(t0, c), e1 = at(t1, c);
                col.lo = std::min(e0, e1), col.hi = std::max(e0, e1);
                double sum = 0;
                for (u64 i = s0; i < s1; ++i) {
                    const float s = v[i * ch + c];
                    col.lo = std::min(col.lo, s), col.hi = std::max(col.hi, s);
                    sum += static_cast<double>(s) * static_cast<double>(s);
                }
                col.rms = s1 > s0 + 8 ? static_cast<float>(std::sqrt(sum / static_cast<double>(s1 - s0))) : 0;
            }
        }
    }
    return true;
}

bool draw_wave(const AudioFile& f, const AudioRead& read, const AudioPeaks& peaks, const AudioAsk& a, const std::vector<Column>& cols, AudioPicture* out) {
    const u64 ch = f.format.channels;
    const float full = audio_full(peaks, a.fit);
    const double per = (a.to - a.from) / a.w;
    const int lanes = a.channel < 0 ? std::max(1, a.lanes) : 1;
    for (int l = 0; l < lanes; ++l) {
        const u64 c = a.channel < 0 ? static_cast<u64>(l) : static_cast<u64>(a.channel);
        if (c >= ch) break;
        const int top = a.wave_h * l / lanes, bottom = a.wave_h * (l + 1) / lanes - (l + 1 < lanes ? 4 * a.px : 0);
        const double mid = (top + bottom) / 2.0, half = std::max(1.0, (bottom - top) / 2.0 - a.px);
        const auto y_of = [&](float v) { return mid - static_cast<double>(std::clamp(v / full, -1.0f, 1.0f)) * half; };
        for (int x = 0; x < a.w; ++x) {
            const int m = static_cast<int>(std::lround(mid - a.px / 2.0));
            put(out, x, m, m + a.px, a.line);
            const double t = a.from + x * per;
            if (t + per <= 0 || t >= static_cast<double>(f.frames)) continue;
            const Column& col = cols[static_cast<u64>(x) * ch + c];
            const int y0 = static_cast<int>(std::lround(y_of(col.hi) - a.px / 2.0)), y1 = std::max(y0 + a.px, static_cast<int>(std::lround(y_of(col.lo) + a.px / 2.0)));
            put(out, x, y0, y1, a.wave);
            if (col.rms > 0) put(out, x, std::max(y0, static_cast<int>(std::lround(y_of(col.rms)))), std::min(y1, static_cast<int>(std::lround(y_of(-col.rms)))), a.rms);
        }
        if (per > 1.0 / (8 * a.px)) continue;
        // (Far enough in: each sample a square, on the line between them.)
        const i64 first = static_cast<i64>(std::ceil(std::max(a.from, 0.0))), last = std::min(static_cast<i64>(std::ceil(a.to)), static_cast<i64>(f.frames));
        std::vector<float> v;
        if (last > first && !audio_frames(f, read, first, static_cast<u64>(last - first), &v)) return false;
        for (i64 i = first; i < last; ++i) {
            const int x = static_cast<int>((static_cast<double>(i) - a.from) / per), y = static_cast<int>(std::lround(y_of(v[static_cast<u64>(i - first) * ch + c])));
            for (int k = std::max(0, x - 2 * a.px); k <= std::min(a.w - 1, x + 2 * a.px); ++k) put(out, k, std::max(top, y - 2 * a.px), std::min(bottom, y + 2 * a.px + 1), a.rms);
        }
    }
    return true;
}

bool draw_spectrum(const AudioFile& f, const AudioRead& read, const AudioPeaks& peaks, const AudioAsk& a, AudioPicture* out, const std::function<bool()>& stop) {
    const int top = a.wave_h + a.gap;
    const u32 rate = f.format.rate, n = a.window;
    const u64 half = n / 2;
    const double per = (a.to - a.from) / a.w, bin = static_cast<double>(rate) / n;
    // Each row's bins: the loudest of those it spans, or between the two nearest.
    struct Row {
        u64 b0, b1;  // (b1 > b0: the bins from b0 to b1, their loudest)
        double at;   // (else: between the two about this one)
    };
    std::vector<Row> rows(static_cast<size_t>(a.spec_h));
    for (int y = 0; y < a.spec_h; ++y) {
        const double hi = audio_hz_at(a, rate, static_cast<double>(y) / a.spec_h) / bin, lo = audio_hz_at(a, rate, (y + 1.0) / a.spec_h) / bin;
        const u64 b0 = static_cast<u64>(std::ceil(lo)), b1 = std::min(half + 1, static_cast<u64>(std::floor(hi)) + 1);
        rows[static_cast<size_t>(y)] = hi - lo >= 1 ? Row{b0, b1, 0} : Row{0, 0, std::clamp((lo + hi) / 2, 0.0, static_cast<double>(half))};
    }
    out->db.assign(static_cast<size_t>(a.w) * static_cast<size_t>(a.spec_h), kFloor);
    const Fft fft(n);
    const std::vector<double> win = hann(n);
    const int takes = static_cast<int>(std::clamp(std::ceil(per / n), 1.0, 4.0));
    std::atomic<int> next{0};
    std::atomic<bool> good{true};
    on_threads(std::min(cores(), 8u), [&] {
        Powers powers(f, read, fft, win, a.channel);
        std::vector<double> p;
        std::vector<i64> starts;
        for (int x; good && (x = next++) < a.w;) {
            if (stop()) good = false;
            const double mid = a.from + (x + 0.5) * per;
            if (mid < 0 || mid >= static_cast<double>(f.frames)) continue;
            starts.clear();
            for (int k = 0; k < takes; ++k) starts.push_back(static_cast<i64>(std::llround(a.from + (x + (k + 0.5) / takes) * per)) - static_cast<i64>(half));
            if (!powers.of(starts, &p)) good = false;
            for (int y = 0; good && y < a.spec_h; ++y) {
                const Row& r = rows[static_cast<size_t>(y)];
                double v = 0;
                if (r.b1 > r.b0) {
                    v = *std::max_element(p.begin() + static_cast<std::ptrdiff_t>(r.b0), p.begin() + static_cast<std::ptrdiff_t>(r.b1));
                } else {
                    const u64 b = std::min(static_cast<u64>(r.at), half - 1);
                    v = std::lerp(p[b], p[b + 1], r.at - static_cast<double>(b));
                }
                out->db[static_cast<size_t>(y) * static_cast<size_t>(a.w) + static_cast<size_t>(x)] = db_of(v);
            }
        }
    });
    if (!good) return false;
    const float high = audio_top_db(peaks);
    float ramp[256][3];
    for (int i = 0; i < 256; ++i) audio_colour(a, static_cast<float>(i) / 255, ramp[i]);
    for (int y = 0; y < a.spec_h; ++y)
        for (int x = 0; x < a.w; ++x) {
            const float level = (out->db[static_cast<size_t>(y) * static_cast<size_t>(a.w) + static_cast<size_t>(x)] - high) / kAudioRange + 1;
            put(out, x, top + y, top + y + 1, ramp[static_cast<size_t>(std::clamp(level, 0.0f, 1.0f) * 255)]);
        }
    return true;
}

// 1, 2 or 5 times a power of ten, `most` of them at most over `span`.
double nice_step(double span, int most) {
    const double least = span / std::max(1, most), ten = std::pow(10.0, std::floor(std::log10(least)));
    for (const double k : {1.0, 2.0, 5.0})
        if (k * ten >= least * (1 - 1e-9)) return k * ten;
    return 10 * ten;
}

double least_hz(const AudioAsk& a, u32 rate) { return std::min(std::max(20.0, static_cast<double>(rate) / a.window), rate / 4.0); }  // (a logarithm has no 0)

}  // namespace

bool audio_peaks(const AudioFile& f, const AudioRead& read, AudioPeaks* out, const std::function<bool()>& stop) {
    *out = {};
    const u64 ch = f.format.channels;
    out->channels = f.format.channels;
    while (out->block < (1u << 30) && (f.frames / out->block + 1) * ch > kMostBlocks) out->block *= 2;
    const u64 blocks = (f.frames + out->block - 1) / out->block;
    out->lo.assign(blocks * ch, 0), out->hi.assign(blocks * ch, 0), out->power.assign(blocks * ch, 0);
    std::vector<double> sum(ch);
    std::vector<float> v;
    // (About a megabyte of samples at a time, a block's part of it where a block is more.)
    const u64 part = std::clamp<u64>((1u << 18) / ch, 1, out->block);
    const u64 at_once = part < out->block ? part : std::max<u64>(1, (1u << 18) / ch / out->block) * out->block;
    for (u64 at = 0; at < f.frames; at += at_once) {
        if (stop()) return false;
        const u64 n = std::min(at_once, f.frames - at);
        if (!audio_frames(f, read, static_cast<i64>(at), n, &v)) return false;
        for (u64 i = 0; i < n; ++i) {
            const u64 b = (at + i) / out->block, in = (at + i) % out->block;
            for (u64 c = 0; c < ch; ++c) {
                const float s = v[i * ch + c];
                float &lo = out->lo[b * ch + c], &hi = out->hi[b * ch + c];
                if (!in) lo = hi = s, sum[c] = 0;
                lo = std::min(lo, s), hi = std::max(hi, s);
                sum[c] += static_cast<double>(s) * static_cast<double>(s);
                if (in + 1 == out->block || at + i + 1 == f.frames) out->power[b * ch + c] = static_cast<float>(sum[c] / static_cast<double>(in + 1));
            }
        }
    }
    for (const float s : out->hi) out->loudest = std::max(out->loudest, s);
    for (const float s : out->lo) out->loudest = std::max(out->loudest, -s);
    return true;
}

float audio_full(const AudioPeaks& p, bool fit) { return fit && p.loudest > 0 ? p.loudest : std::max(1.0f, p.loudest); }

float audio_top_db(const AudioPeaks& p) { return p.loudest > 1e-6f ? std::ceil(2 * std::log10(p.loudest) - 0.01f) * 10 : -100.0f; }

void audio_colour(const AudioAsk& a, float level, float rgb[3]) {
    viridis(a.dark ? level : 1 - level, rgb);
    const float k = std::min(1.0f, level / (a.dark ? 0.3f : 0.6f));  // (the quietest: the page's own background)
    for (int c = 0; c < 3; ++c) rgb[c] = std::lerp(a.bg[c], rgb[c], k);
}

double audio_hz_at(const AudioAsk& a, u32 rate, double down) {
    const double top = rate / 2.0;
    if (!a.log) return top * (1 - down);
    return top * std::pow(least_hz(a, rate) / top, down);
}

double audio_down_at(const AudioAsk& a, u32 rate, double hz) {
    const double top = rate / 2.0;
    if (!a.log) return 1 - hz / top;
    return std::log(std::max(hz, 1e-9) / top) / std::log(least_hz(a, rate) / top);
}

bool audio_draw(const AudioFile& f, const AudioRead& read, const AudioPeaks& peaks, const AudioAsk& a, AudioPicture* out, const std::function<bool()>& stop) {
    *out = {};
    if (a.w <= 0 || a.wave_h <= 0 || a.spec_h <= 0 || !(a.to > a.from) || !std::has_single_bit(a.window) || a.window < 4) return false;
    out->w = a.w, out->h = a.wave_h + a.gap + a.spec_h;
    out->rgba.assign(static_cast<size_t>(out->w) * static_cast<size_t>(out->h) * 4, 255);
    for (int x = 0; x < a.w; ++x) put(out, x, 0, out->h, a.bg);
    std::vector<Column> cols;
    if (!wave_columns(f, read, peaks, a, &cols, stop)) return false;
    return draw_wave(f, read, peaks, a, cols, out) && draw_spectrum(f, read, peaks, a, out, stop);
}

std::string audio_time(double s, int decimals) {
    char b[48];
    const double unit = std::pow(10.0, decimals);
    s = std::round(s * unit) / unit + 0.0;  // (0, not -0)
    if (s < 60) {
        std::snprintf(b, sizeof b, "%.*f s", decimals, s);
        return b;
    }
    const long long minutes = static_cast<long long>(s / 60);
    const double rest = s - 60.0 * static_cast<double>(minutes);
    const int wide = decimals ? 3 + decimals : 2;
    if (minutes < 60) std::snprintf(b, sizeof b, "%lld:%0*.*f", minutes, wide, decimals, rest);
    else std::snprintf(b, sizeof b, "%lld:%02lld:%0*.*f", minutes / 60, minutes % 60, wide, decimals, rest);
    return b;
}

std::string audio_hz(double hz) {
    char b[32];
    if (hz < 10000) std::snprintf(b, sizeof b, "%.1f Hz", hz);
    else std::snprintf(b, sizeof b, "%.2f kHz", hz / 1000);
    return b;
}

std::string audio_db(double amplitude) {
    if (!(amplitude > 1e-15)) return "-\xE2\x88\x9E dB";
    char b[32];
    std::snprintf(b, sizeof b, "%.1f dB", 20 * std::log10(amplitude));
    return b;
}

AudioTicks audio_time_ticks(double from, double to, int most) {
    AudioTicks out;
    if (!(to > from)) return out;
    double step = nice_step(to - from, most);
    if (step >= 10)  // (minutes and hours, not hundreds of seconds)
        for (const double s : {10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 900.0, 1800.0, 3600.0, 7200.0, 14400.0, 43200.0, 86400.0}) {
            step = s;
            if (s * most >= to - from) break;
        }
    if ((to - from) / step > 2.0 * most) step = nice_step(to - from, most);
    const int decimals = std::clamp(static_cast<int>(std::ceil(-std::log10(step) - 1e-9)), 0, 6);
    for (double k = std::ceil(from / step - 1e-9) + 0.0; k * step <= to; ++k) out.emplace_back(k * step, audio_time(k * step, decimals));
    return out;
}

AudioTicks audio_hz_ticks(const AudioAsk& a, u32 rate, int most) {
    AudioTicks out;
    const auto said = [](double hz) {
        char b[32];
        if (hz >= 1000) std::snprintf(b, sizeof b, "%g kHz", hz / 1000);
        else std::snprintf(b, sizeof b, "%g Hz", hz);
        return std::string(b);
    };
    const double top = rate / 2.0;
    if (!a.log) {
        const double step = nice_step(top, most);
        for (double k = 0; k * step <= top * (1 + 1e-9); ++k) out.emplace_back(k * step, said(k * step));
        return out;
    }
    // (1, 2 and 5 of each ten; the tens alone where there is no room for those.)
    const double low = least_hz(a, rate);
    const bool all = 3 * std::log10(top / low) <= most;
    for (double ten = std::pow(10.0, std::floor(std::log10(low))); ten <= top; ten *= 10)
        for (const double k : {1.0, 2.0, 5.0})
            if ((all || k == 1.0) && k * ten >= low && k * ten <= top) out.emplace_back(k * ten, said(k * ten));
    return out;
}

bool audio_tone(const AudioFile& f, const AudioRead& read, double at, u32 window, int channel, AudioTone* out) {
    const Fft fft(window);
    const std::vector<double> win = hann(window);
    Powers powers(f, read, fft, win, channel);
    std::vector<double> p;
    if (!powers.of({static_cast<i64>(std::llround(at)) - window / 2}, &p)) return false;
    u64 k = 2;  // (what is next to 0 is its offset, not a tone)
    for (u64 i = 2; i + 1 < p.size(); ++i)
        if (p[i] > p[k]) k = i;
    if (k + 1 >= p.size() || p[k] < 1e-14) return false;
    // Between two bins: under a Hann window, how far follows from how much
    // stronger the nearest is than the next, and so does what it lost.
    const bool up = p[k + 1] >= p[k - 1];
    const double a = std::sqrt((up ? p[k + 1] : p[k - 1]) / p[k]), d = std::clamp((2 * a - 1) / (a + 1), 0.0, 0.5);
    const double x = std::numbers::pi * d, lost = d < 1e-9 ? 1 : std::sin(x) / x / (1 - d * d);
    out->hz = (static_cast<double>(k) + (up ? d : -d)) * f.format.rate / window;
    out->db = 10 * std::log10(p[k] / (lost * lost));
    return true;
}

}  // namespace blit
