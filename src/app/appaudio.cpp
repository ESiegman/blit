// A sound file as a signal (appaudio.hpp): a document for each, a few lines
// of text at its top (what it is, the keys, what is on show, what is at the
// cursor) and under them the waveform and the spectrogram, a picture drawn
// on a worker (audioview.hpp) for what is on show. While the next is being
// drawn the last stands in, stretched to where its time now is.
#include "appaudio.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

#include "audioview.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "strutil.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

constexpr u64 kHeld = 64ull << 20;        // a file here up to this size is held; a larger one read as it is looked at
constexpr u64 kMostThere = 512ull << 20;  // (another machine's is always fetched)
constexpr double kLeast = 16;             // frames, zoomed in the most
constexpr u32 kPainted = 6;               // the line the pictures start at
constexpr u8 kAccentStyle = 3, kMutedStyle = 4;
constexpr const char* kDot = " \xC2\xB7 ";

std::string base_of(const std::string& p) { return std::string(path_base(p)); }

}  // namespace

// A file read: what it is, how its bytes are had, and gone through once.
struct Sound {
    AudioFile file;
    std::string bytes;
    AudioRead read;
    AudioPeaks peaks;
};

struct AudioFeature::Tab {
    u64 doc = 0;
    std::string path, name;
    bool raw = false;  // (what it says of itself is not read: its format is the user's)
    std::optional<AudioFormat> format;
    AudioFormat guess;  // (by its name)
    std::string why;    // why it is not read
    std::shared_ptr<const Sound> sound;
    std::stop_source stop;  // (its jobs: read again or closed, they are let go)
    double from = 0, to = 0, cursor = -1;
    std::string at_cursor;
    int channel = kAudioAll;
    u32 window = 2048;
    bool log = false, fit = false;
    // The picture drawn last, what it is of, and whether one is being drawn.
    AudioAsk drawn;
    AudioPicture picture;
    u32 image = 0, device = 0;
    bool drawing = false, broken = false;
    // Where it was painted (pixels), and the mouse there.
    int x = 0, y = 0, w = 0, wave_h = 0, gap = 0, spec_h = 0;
    float mx = -1, my = -1;
    AudioAsk ask;
    std::string text;

    ~Tab() { stop.request_stop(); }
    double frames() const { return static_cast<double>(sound->file.frames); }
    double frame_at(double px) const { return from + (px - x) / std::max(w, 1) * (to - from); }
    bool in(float px, float py) const { return sound && w > 0 && px >= static_cast<float>(x) && px < static_cast<float>(x + w) && py >= static_cast<float>(y) && py < static_cast<float>(y + wave_h + gap + spec_h); }
    void show(double a, double b) {  // (kept inside the file)
        const double all = std::max(frames(), kLeast), span = std::clamp(b - a, kLeast, all);
        from = std::clamp((a + b - span) / 2, 0.0, all - span), to = from + span;
    }
    void zoom(double by, double about) { show(about - (about - from) / by, about + (to - about) / by); }
    double middle() const { return cursor >= from && cursor <= to ? cursor : (from + to) / 2; }
};

AudioFeature::AudioFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, FrameAccess& frame)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), frame_(frame) {}
AudioFeature::~AudioFeature() = default;

// ---------------------------------------------------------------- opening

bool AudioFeature::opens(const std::string& path) {
    if (audio_kind(path, {}) == AudioKind::kNone) return false;
    if (is_remote(path)) return true;
    std::string head;
    return fs_kind(path) == 1 && fs_read(path, &head, 4096) && audio_kind(path, head) != AudioKind::kNone;
}

void AudioFeature::tidy() {
    std::erase_if(tabs_, [&](const auto& t) {
        if (panels_.tab_open(t.first)) return false;
        if (t.second->image && t.second->device == frame_.renderer().device_generation()) frame_.renderer().image_drop(t.second->image);
        return true;
    });
}

AudioFeature::Tab* AudioFeature::front() {
    const auto it = docs_.front_doc() ? tabs_.find(docs_.front_doc()->id) : tabs_.end();
    return it == tabs_.end() ? nullptr : it->second.get();
}

bool AudioFeature::open(const std::string& path) {
    tidy();
    for (const auto& [id, t] : tabs_)
        if (t->path == path) return docs_.show_doc(id), true;
    // (In place of a new file nobody has typed in.)
    const Doc* const was = docs_.front_doc();
    const u64 blank = was && was->has_own_text() && was->ed.path.empty() && was->title.empty() && !was->read_only && !was->ed.modified() && !was->ed.buf.size() ? was->id : 0;
    Doc* const d = docs_.new_doc();
    auto t = std::make_shared<Tab>();
    d->title = t->name = base_of(path);
    d->read_only = d->no_numbers = d->no_minimap = true;
    d->ed.path.clear();
    d->page_of = t->path = path;
    t->doc = d->id;
    t->raw = audio_kind(path, {}, &t->guess) != AudioKind::kWav;
    tabs_[d->id] = t;
    docs_.show_doc(t->doc);
    if (blank) docs_.close_tab(blank);
    read(t);
    return true;
}

void AudioFeature::choose() {
    const std::string here = docs_.front_path();
    if (Tab* const t = front()) return format_ask(tabs_[t->doc], {});
    if (!here.empty() && opens(here)) return void(open(here));
    status_.ask_file("Open as audio (a WAV, or raw samples)", here.empty() ? workspace_.build_root() + "/" : here, [this](const std::string& typed) {
        if (typed.empty()) return;
        const std::string path = typed[0] == '/' || is_remote(typed) ? typed : workspace_.build_root() + "/" + typed;
        if (!is_remote(path) && fs_kind(path) != 1) return status_.notify("No file " + path, 1);
        open(path);
    });
}

void AudioFeature::job(const std::shared_ptr<Tab>& t, std::function<std::function<void(Tab&)>(std::stop_token)> work) {
    ++busy_;
    tasks_.job([this, w = std::weak_ptr<Tab>(t), mine = t->stop, work = std::move(work)](std::stop_token closing) mutable -> std::function<void()> {
        const std::stop_callback both(closing, [&] { mine.request_stop(); });
        std::function<void(Tab&)> back = work(mine.get_token());
        return [this, w, mine, back = std::move(back)] {
            --busy_;
            const std::shared_ptr<Tab> tab = w.lock();
            if (!tab || mine.stop_requested() || !panels_.tab_open(tab->doc) || !back) return;
            back(*tab);
            status_.redraw();
        };
    });
}

// The file read (again): what it is, and its peaks. One whose format is not
// known is asked about first; a file that is a WAV, whatever its name, says.
void AudioFeature::read(const std::shared_ptr<Tab>& t) {
    t->stop.request_stop();
    t->stop = std::stop_source();
    t->drawing = false;
    t->why = "Reading\xE2\x80\xA6";
    if (!t->sound) fill(*t);
    job(t, [this, w = std::weak_ptr<Tab>(t), path = t->path, raw = t->raw, format = t->format](std::stop_token stop) -> std::function<void(Tab&)> {
        std::string why, head;
        const auto fail = [](std::string said) -> std::function<void(Tab&)> {
            return [said = std::move(said)](Tab& tab) { tab.sound.reset(), tab.why = said; };
        };
        const auto done = [this, w](std::function<void(Tab&)> then) -> std::function<void(Tab&)> {
            return [this, w, then = std::move(then)](Tab& tab) {
                then(tab);
                fill(tab);
            };
        };
        auto s = std::make_shared<Sound>();
        u64 size = 0;
        if (is_remote(path)) {
            if (!fs_read_whole(path, &s->bytes, &why, kMostThere, stop)) return done(fail(why));
            size = s->bytes.size();
        } else {
            struct stat st {};
            if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return done(fail("there is no such file"));
            size = static_cast<u64>(st.st_size);
            if (size <= kHeld && !fs_read_whole(path, &s->bytes, &why, kHeld, stop)) return done(fail(why));
        }
        if (!s->bytes.empty() || !size) {
            s->read = [b = &s->bytes](u64 at, u64 n, std::string* out) { return *out = at < b->size() ? b->substr(at, n) : std::string(), true; };
        } else {
            s->read = [path](u64 at, u64 n, std::string* out) {
                std::string no;
                return fs_read_range(path, at, n, n, out, &no, {});
            };
        }
        const bool says = s->read(0, 12, &head) && head.size() == 12 && head.compare(8, 4, "WAVE") == 0;
        if (raw && !format && !says)
            return done([this, w](Tab& tab) {
                tab.why = "Raw samples: the file does not say what they are";
                if (const std::shared_ptr<Tab> keep = w.lock(); keep && panels_.tab_in_front(tab.doc)) format_ask(keep, {});
            });
        if (format ? !audio_read_raw(*format, size, &s->file, &why) : !audio_read_wav(s->read, size, &s->file, &why)) return done(fail(why));
        if (!audio_peaks(s->file, s->read, &s->peaks, [&] { return stop.stop_requested(); })) return done(fail("the file could not be read"));
        return done([s, says](Tab& tab) {
            const bool same = tab.sound && tab.sound->file.frames == s->file.frames && tab.sound->file.format == s->file.format;
            tab.sound = s, tab.why.clear();
            if (says && !tab.format) tab.raw = false;
            if (!same) {
                tab.cursor = -1, tab.at_cursor.clear(), tab.channel = kAudioAll;
                tab.show(0, tab.frames());
            }
            tab.drawn = {}, tab.broken = false;  // (drawn again)
        });
    });
}

void AudioFeature::format_ask(const std::shared_ptr<Tab>& t, const std::string& typed) {
    std::string start = typed;
    if (start.empty()) {
        AudioFormat f = t->guess;
        std::string why;
        if (t->format) f = *t->format;
        else if (t->sound) f = t->sound->file.format, f.skip = t->sound->file.data_at;
        else if (!last_format_.empty()) {
            const AudioFormat named = f;
            (void)audio_format_parse(last_format_, &f, &why);
            f.skip = 0;
            if (named != AudioFormat{}) f.kind = named.kind, f.bytes = named.bytes, f.bits = named.bits, f.big = named.big;  // (its name says its samples)
        }
        start = f.text();
    }
    status_.ask("Rate, channels and samples of " + t->name, start, [this, w = std::weak_ptr<Tab>(t)](const std::string& said) {
        const std::shared_ptr<Tab> tab = w.lock();
        if (!tab) return;
        AudioFormat f = tab->guess;
        std::string why;
        if (!audio_format_parse(said, &f, &why)) {
            status_.notify(why, 1);
            return format_ask(tab, said.empty() ? " " : said);
        }
        last_format_ = f.text();
        tab->raw = true, tab->format = f;
        read(tab);
    });
    status_.find_ask_footer("u8 s8 s16le s24be s32 f32 f64 alaw mulaw");
}

// ---------------------------------------------------------------- the lines at its top

void AudioFeature::fill(Tab& t) {
    std::string text = t.name;
    std::vector<u32> off{0, static_cast<u32>(text.size())};
    std::vector<u8> style{kAccentStyle, 0};
    const auto line = [&](const std::string& s, u8 as) {
        text += '\n';
        off.push_back(static_cast<u32>(text.size())), style.push_back(as);
        text += s;
    };
    if (!t.sound) {
        text += kDot + t.why;
        line(t.path.empty() || t.why.ends_with("\xE2\x80\xA6") ? "" : "f gives the format of raw samples" + std::string(kDot) + "r reads the file again", kMutedStyle);
    } else {
        const AudioFile& f = t.sound->file;
        const u32 ch = f.format.channels;
        text += kDot + f.container + kDot + std::to_string(f.format.rate) + " Hz" + kDot + std::to_string(ch) + (ch == 1 ? " channel" : " channels") + kDot + f.format.samples();
        line(audio_time(f.seconds()) + kDot + std::to_string(f.frames) + (ch == 1 ? " samples" : " samples each") + kDot + "loudest " + audio_db(static_cast<double>(t.sound->peaks.loudest)) + (f.note.empty() ? "" : kDot + f.note), 0);
        line("+ - zoom" + std::string(kDot) + "\xE2\x86\x90 \xE2\x86\x92 move" + kDot + "0 all" + (ch > 1 ? std::string(kDot) + "c channel" : "") + kDot + "w W window" + kDot + "o octaves" + kDot + "v height" + (t.raw ? std::string(kDot) + "f format" : "") + kDot + "r reread", kMutedStyle);
        const double rate = f.format.rate;
        const int places = std::clamp(static_cast<int>(std::ceil(-std::log10((t.to - t.from) / rate / 1000))), 0, 6);
        char win[96];
        std::snprintf(win, sizeof win, "window %u (%.4g ms, %.4g Hz)", t.window, 1000 * t.window / rate, rate / t.window);
        line("Showing " + audio_time(t.from / rate, places) + " to " + audio_time(t.to / rate, places) + kDot +
                 (ch == 1 ? "" : (t.channel < 0 ? "all channels" : "channel " + std::to_string(t.channel + 1)) + kDot) + win +
                 (t.log ? std::string(kDot) + "octaves" : "") + (t.fit ? std::string(kDot) + "fitted height" : ""),
             0);
        line(t.cursor < 0 ? "Click a moment for its samples and its loudest tone" : t.at_cursor, t.cursor < 0 ? kMutedStyle : 0);
    }
    while (std::ranges::count(text, '\n') < kPainted) text += '\n';
    if (text == t.text) return;
    t.text = text;
    panels_.view_fill(t.doc, std::move(text), std::move(off), std::move(style), -1, 0);
    status_.redraw();
}

void AudioFeature::cursor_to(const std::shared_ptr<Tab>& t, double frame) {
    t->cursor = std::clamp(std::floor(frame), 0.0, t->frames() - 1);
    const double rate = t->sound->file.format.rate;
    const std::string where = "At " + audio_time(t->cursor / rate, 4) + kDot + "sample " + std::to_string(static_cast<u64>(t->cursor));
    t->at_cursor = where;
    fill(*t);
    job(t, [this, s = t->sound, at = t->cursor, where, window = t->window, channel = t->channel](std::stop_token) -> std::function<void(Tab&)> {
        std::vector<float> v;
        AudioTone tone;
        std::string said = where + kDot;
        if (!audio_frames(s->file, s->read, static_cast<i64>(at), 1, &v)) return [this](Tab& tab) { tab.at_cursor += std::string(kDot) + "the file could not be read", fill(tab); };
        for (size_t c = 0; c < std::min<size_t>(v.size(), 8); ++c) {
            char b[24];
            std::snprintf(b, sizeof b, "%s%.4f", c ? ", " : "", static_cast<double>(v[c]));
            said += b;
        }
        if (v.size() > 8) said += "\xE2\x80\xA6";
        said += std::string(kDot) + (audio_tone(s->file, s->read, at, window, channel, &tone) ? "loudest tone " + audio_hz(tone.hz) + " at " + audio_db(std::pow(10.0, tone.db / 20)) : "silence");
        return [this, at, said](Tab& tab) {
            if (tab.cursor != at) return;
            tab.at_cursor = said;
            fill(tab);
        };
    });
}

// ---------------------------------------------------------------- keys and the mouse

bool AudioFeature::key(const SDL_KeyboardEvent& k) {
    Tab* const f = front();
    if (!f || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) || !panels_.view_keys()) return false;
    const std::shared_ptr<Tab> t = tabs_[f->doc];
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    if (k.key == SDLK_F && !shift) return panels_.key_taken(), format_ask(t, {}), true;
    if (k.key == SDLK_R && !shift) return panels_.key_taken(), read(t), true;
    if (!t->sound) return false;
    const double span = t->to - t->from;
    const u32 was = t->window;
    const int channel = t->channel, channels = static_cast<int>(t->sound->file.format.channels);
    switch (k.key) {
        case SDLK_PLUS: case SDLK_EQUALS: case SDLK_KP_PLUS: t->zoom(2, t->middle()); break;
        case SDLK_MINUS: case SDLK_UNDERSCORE: case SDLK_KP_MINUS: t->zoom(0.5, t->middle()); break;
        case SDLK_LEFT: case SDLK_H: t->show(t->from - span / 8, t->to - span / 8); break;
        case SDLK_RIGHT: case SDLK_L: t->show(t->from + span / 8, t->to + span / 8); break;
        case SDLK_0: case SDLK_KP_0: t->show(0, t->frames()); break;
        case SDLK_C:
            if (channels == 1) return false;
            t->channel = shift ? (channel < 0 ? channels - 1 : channel - 1) : channel + 1 < channels ? channel + 1 : kAudioAll;
            break;
        case SDLK_W: {
            const auto* at = std::ranges::find(kAudioWindows, was);
            t->window = shift ? (at == std::begin(kAudioWindows) ? was : at[-1]) : at + 1 == std::end(kAudioWindows) ? was : at[1];
            break;
        }
        case SDLK_O: t->log = !t->log; break;
        case SDLK_V: t->fit = !t->fit; break;
        default: return false;
    }
    panels_.key_taken();
    if (t->cursor >= 0 && (t->window != was || t->channel != channel)) cursor_to(t, t->cursor);  // (its loudest tone is another)
    fill(*t);
    status_.redraw();
    return true;
}

std::shared_ptr<AudioFeature::Tab> AudioFeature::on_show_at(float x, float y) {
    for (const auto& [id, t] : tabs_)
        if (t->in(x, y) && panels_.on_show(id)) return t;
    return nullptr;
}

// Sideways, or up and down, it moves; with Cmd (or Ctrl) it zooms about the mouse.
bool AudioFeature::wheel(const SDL_MouseWheelEvent& w) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    const std::shared_ptr<Tab> t = on_show_at(mx, my);
    if (!t) return false;
    const double span = t->to - t->from;
    if (SDL_GetModState() & (SDL_KMOD_GUI | SDL_KMOD_CTRL)) {
        t->zoom(std::pow(1.1, static_cast<double>(w.y)), t->frame_at(mx));
    } else {
        const double by = static_cast<double>(w.x != 0 ? w.x : -w.y) * workspace_.config().scroll_lines * frame_.density() * 10 / std::max(t->w, 1) * span;
        t->show(t->from + by, t->to + by);
    }
    fill(*t);
    status_.redraw();
    return true;
}

bool AudioFeature::pinch(float by) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    const std::shared_ptr<Tab> t = on_show_at(mx, my);
    if (!t || by <= 0) return false;
    t->zoom(static_cast<double>(by), t->frame_at(mx));
    fill(*t);
    status_.redraw();
    return true;
}

bool AudioFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    const float x = b.x * frame_.density(), y = b.y * frame_.density();
    const std::shared_ptr<Tab> t = b.button == SDL_BUTTON_LEFT ? on_show_at(x, y) : nullptr;
    if (!t) return false;
    docs_.show_doc(t->doc);
    cursor_to(t, t->frame_at(x));
    return true;
}

void AudioFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    const float x = m.x * frame_.density(), y = m.y * frame_.density();
    for (const auto& [id, t] : tabs_) {
        const bool in = t->in(x, y) && panels_.on_show(id);
        if (!in && t->mx < 0) continue;
        t->mx = in ? x : -1, t->my = in ? y : -1;
        status_.redraw();
    }
}

// ---------------------------------------------------------------- painting

void AudioFeature::draw(const std::shared_ptr<Tab>& t) {
    if (t->drawing || t->broken || t->drawn == t->ask) return;
    t->drawing = true;
    job(t, [s = t->sound, ask = t->ask](std::stop_token stop) -> std::function<void(Tab&)> {
        auto p = std::make_shared<AudioPicture>();
        const bool ok = audio_draw(s->file, s->read, s->peaks, ask, p.get(), [&] { return stop.stop_requested(); });
        return [ok, p, ask](Tab& tab) {
            tab.drawing = false;
            if (!ok) tab.broken = true;
            else tab.picture = std::move(*p), tab.drawn = ask, tab.device = 0;  // (put on the GPU as it is painted)
        };
    });
}

void AudioFeature::marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale) {
    if (tabs_.empty()) return;
    tidy();
    Renderer& gpu = frame_.renderer();
    for (const auto& [_, t] : tabs_) t->w = 0;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        const TextView& v = fd.views[vi];
        const auto it = tabs_.find(v.grid.doc);
        if (it == tabs_.end() || !it->second->sound) continue;
        const std::shared_ptr<Tab> t = it->second;
        const AudioFile& file = t->sound->file;
        const AudioPeaks& peaks = t->sound->peaks;
        const Font& f = v.font ? *v.font : font;
        const int cw = f.cell_w(), ch = f.cell_h(), px = std::max(1, static_cast<int>(std::lround(scale)));
        const float pt = std::clamp(f.px() / std::max(scale, 0.5f) * 0.82f, 9.0f, 14.0f);
        const int row = static_cast<int>(std::lround(pt * scale * 1.5f));
        const i64 r = v.grid.row_of(kPainted);
        const int x0 = v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead) * cw;
        const int top = r >= 0 ? v.y - static_cast<int>(v.origin[1]) + static_cast<int>(r) * ch : v.y;
        // The room: what the frequencies' names take on the left, the colours' scale on the right, the time's under it.
        const int left = ui.text_w("20 kHz", pt) + 8 * px, bar = 8 * px, right = bar + 12 * px + ui.text_w("-100 dB", pt);
        const int w = v.x + v.w - cw - x0 - left - right, h = v.y + v.h - top - row - 8 * px;
        if (w < 80 * px || h < 8 * row) continue;
        t->x = x0 + left, t->y = top, t->w = w, t->gap = row;
        t->wave_h = (h - row) * 38 / 100, t->spec_h = h - row - t->wave_h;
        const float *const fg = theme.fg, *const muted = theme.palette[kInkMuted], *const accent = theme.palette[kInkAccent];
        AudioAsk a;
        a.from = t->from, a.to = t->to, a.w = w, a.wave_h = t->wave_h, a.gap = t->gap, a.spec_h = t->spec_h, a.px = px;
        a.channel = t->channel, a.window = t->window, a.log = t->log, a.fit = t->fit;
        a.lanes = t->channel >= 0 ? 1 : std::clamp(a.wave_h / (3 * row / 2), 1, static_cast<int>(file.format.channels));
        a.dark = 0.2126f * theme.bg[0] + 0.7152f * theme.bg[1] + 0.0722f * theme.bg[2] < 0.5f;
        for (int c = 0; c < 3; ++c) a.bg[c] = theme.bg[c], a.wave[c] = std::lerp(theme.bg[c], accent[c], 0.6f), a.rms[c] = accent[c], a.line[c] = std::lerp(theme.bg[c], muted[c], 0.5f);
        t->ask = a;
        draw(t);
        ui.after(fd.popup_count);
        ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);
        const int spec_y = t->y + t->wave_h + t->gap, end = spec_y + t->spec_h;
        const auto x_of = [&](double at) { return t->x + static_cast<int>(std::lround((at - t->from) / (t->to - t->from) * w)); };
        if (t->picture.w) {
            if (!t->device || t->device != gpu.device_generation()) {
                if (t->image && t->device != gpu.device_generation() && t->device) t->image = 0;  // (of a device gone)
                if (t->image) gpu.image_drop(t->image);
                t->image = gpu.image_add(t->picture.rgba.data(), t->picture.w, t->picture.h, false);
                t->device = gpu.device_generation();
            }
            if (t->image && fd.picture_count < std::size(fd.pictures)) {
                PictureDraw& d = fd.pictures[fd.picture_count++];
                d = PictureDraw{};
                d.image = t->image;
                d.rect[0] = static_cast<float>(x_of(t->drawn.from)), d.rect[1] = static_cast<float>(t->y), d.rect[2] = static_cast<float>(x_of(t->drawn.to)), d.rect[3] = static_cast<float>(end);
                d.clip[0] = std::max(t->x, v.x), d.clip[1] = std::max(t->y, v.y), d.clip[2] = std::min(t->x + w, v.x + v.w), d.clip[3] = std::min(end, v.y + v.h);
                d.after = fd.popup_count;
            }
        } else {
            ui.text(t->x, spec_y, row, t->broken ? "The file could not be read: r reads it again" : "Drawing\xE2\x80\xA6", pt, muted);
        }
        // The waveform's scale, and which channel is which.
        char full[24];
        std::snprintf(full, sizeof full, "%.3g", static_cast<double>(audio_full(peaks, t->fit)));
        for (int l = 0; l < a.lanes; ++l) {
            const int y0 = t->y + t->wave_h * l / a.lanes, y1 = t->y + t->wave_h * (l + 1) / a.lanes - (l + 1 < a.lanes ? 4 * px : 0);
            if (y1 - y0 >= 3 * row) ui.text_end(t->x - 4 * px, y0, row, full, pt, muted);
            const u32 c = t->channel < 0 ? static_cast<u32>(l) : static_cast<u32>(t->channel);
            ui.text_end(t->x - 4 * px, (y0 + y1 - row) / 2, row, file.format.channels > 1 ? "ch " + std::to_string(c + 1) : "0", pt, muted);
        }
        // The frequencies, the time, and what the colours stand for.
        int free = end + row;  // (names from the bottom up, none over another)
        for (const auto& [hz, name] : audio_hz_ticks(a, file.format.rate, std::max(2, t->spec_h / (2 * row)))) {
            const int y = spec_y + static_cast<int>(std::lround(audio_down_at(a, file.format.rate, hz) * t->spec_h));
            ui.rect(t->x - 3 * px, std::min(y, end - px), 3 * px, px, muted);
            if (y + row / 2 > free) continue;
            ui.text_end(t->x - 4 * px, y - row / 2, row, name, pt, muted);
            free = y - row / 2;
        }
        const double rate = file.format.rate;
        for (const auto& [s, name] : audio_time_ticks(t->from / rate, t->to / rate, std::max(2, w / (6 * row)))) {
            const int x = x_of(s * rate);
            ui.rect(std::min(x, t->x + w - px), end, px, 3 * px, muted);
            ui.text_mid(x, end + 3 * px, row, name, pt, muted);
        }
        const int bx = t->x + w + 8 * px;
        for (int k = 0; k < 40; ++k) {
            float rgba[4] = {0, 0, 0, 1};
            audio_colour(a, 1 - static_cast<float>(k) / 39, rgba);
            ui.rect(bx, spec_y + t->spec_h * k / 40, bar, t->spec_h * (k + 1) / 40 - t->spec_h * k / 40, rgba);
        }
        const float high = audio_top_db(peaks);
        for (int k = 0; k <= 4; ++k) {
            const int y = std::clamp(spec_y + t->spec_h * k / 4 - row / 2, spec_y - row / 4, end - row + row / 4);
            ui.text(bx + bar + 4 * px, y, row, std::to_string(static_cast<int>(std::lround(high - kAudioRange * static_cast<float>(k) / 4))) + " dB", pt, muted);
        }
        // The cursor, and what is under the mouse (said between the two).
        if (t->cursor >= t->from && t->cursor < t->to) ui.rect(std::min(x_of(t->cursor), t->x + w - px), t->y, px, end - t->y, fg);
        if (t->mx >= 0) {
            std::string said = audio_time(t->frame_at(static_cast<double>(t->mx)) / rate, std::clamp(static_cast<int>(std::ceil(-std::log10((t->to - t->from) / rate / w))), 0, 6));
            const int my = static_cast<int>(t->my) - spec_y;
            if (my >= 0 && my < t->spec_h) {
                said += kDot + audio_hz(audio_hz_at(a, file.format.rate, (my + 0.5) / t->spec_h));
                if (t->drawn == a) said += kDot + std::to_string(static_cast<int>(std::lround(t->picture.db[static_cast<size_t>(my) * static_cast<size_t>(w) + static_cast<size_t>(std::min(static_cast<int>(t->mx) - t->x, w - 1))]))) + " dB";
            }
            ui.rect(static_cast<int>(t->mx), t->y, px, end - t->y, muted, 0, 0.5f);
            const int tw = ui.text_w(said, pt);
            const int tx = std::clamp(static_cast<int>(t->mx) - tw / 2, t->x, std::max(t->x, t->x + w - tw));
            ui.rect(tx - 4 * px, t->y + t->wave_h, tw + 8 * px, t->gap, theme.bg);  // (over the lines that cross it)
            ui.text(tx, t->y + t->wave_h, row, said, pt, fg);
        } else if (t->channel < 0 && static_cast<u32>(a.lanes) < file.format.channels) {
            ui.text(t->x, t->y + t->wave_h, row, "The first " + std::to_string(a.lanes) + " of " + std::to_string(file.format.channels) + " channels' waveforms: c shows each", pt, muted);
        }
        ui.unclip();
    }
}

// (The tests: the front sound's lines; "picture": what is drawn, and the
// frequency its spectrogram is brightest at in the middle of each quarter;
// "click:PART": a press so far across it.)
std::string AudioFeature::dump(const std::string& arg) {
    Tab* const t = front();
    if (!t) return "no sound";
    if (arg == "picture") {
        const AudioAsk& a = t->drawn;
        if (!t->picture.w || t->drawing || !(a == t->ask)) return "not drawn";
        std::string out = std::to_string(a.lanes) + (a.lanes == 1 ? " lane" : " lanes");
        for (const int q : {1, 3, 5, 7}) {
            const size_t x = static_cast<size_t>(a.w * q / 8), w = static_cast<size_t>(a.w);
            size_t at = 0;
            for (size_t y = 0; y < static_cast<size_t>(a.spec_h); ++y)
                if (t->picture.db[y * w + x] > t->picture.db[at * w + x]) at = y;
            char b[64];
            std::snprintf(b, sizeof b, ", %.0f Hz %.0f dB", audio_hz_at(a, t->sound->file.format.rate, (static_cast<double>(at) + 0.5) / a.spec_h), static_cast<double>(t->picture.db[at * w + x]));
            out += b;
        }
        return out;
    }
    if (arg.starts_with("click:")) {
        if (!t->sound) return "not read";
        cursor_to(tabs_[t->doc], t->from + std::atof(arg.c_str() + 6) * (t->to - t->from));
        return "clicked";
    }
    std::string out;
    for (const char c : std::string(str_trim_right(panels_.tab_text(t->doc)))) out += c == '\n' ? '|' : c;
    return out;
}

}  // namespace blit
