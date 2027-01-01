// "Show the floating-point value here bit by bit" (floatscope.hpp): a tab of
// the value at the cursor: a literal or a number's bits in any text, the
// bytes in a hex view, a lane of the vector registers (App gives those two:
// apphex.cpp), or the row chosen in a wave tab at its cursor. In the tab, t
// has it in another format, r rounds another way, d says how many steps it
// is from another value, ~ reads its bytes in the other order; the command
// on a number of the tab itself looks at that one.
#include "appfloats.hpp"

#include <algorithm>
#include <bit>
#include <functional>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

#include "doc.hpp"
#include "strutil.hpp"
#include "valuedecode.hpp"
#include "wave.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

constexpr u64 kLongest = 64 << 10;  // (of a line looked at)

}  // namespace

void FloatsFeature::look() {
    const Doc& d = *docs_.front_doc();
    if (d.wave) return look_wave();
    const Editor& ed = d.ed;
    const u64 at = ed.cursor(), line = ed.buf.line_of(at), start = ed.buf.line_start(line), end = ed.line_end(line);
    const std::string lang = docs_.code_language();
    FloatHere here;
    if (d.drawn_over() || end - start > kLongest || !value_float_at(ed.buf.text(start, end - start), static_cast<size_t>(at - start), lang == "c" || lang == "cpp", &here))
        return status_.notify("No number at the cursor: put it on a literal, a byte in a hex view, a vector register's lane or a wave's row");
    FloatLook l;
    l.written = here.written, l.format = here.format;
    if (here.written.empty()) l.bytes = float_bytes(here.raw, here.bits), l.big = true;
    if (tab_ && d.id == tab_) {  // (one of its own numbers: a neighbour, in the same format)
        l.from = shown_.from;
        if (!here.written.empty() || here.bits == shown_.format.bits) l.format = shown_.format;
    } else {
        const std::string name = d.ed.path.empty() ? d.title : std::string(path_base(d.ed.path));
        l.from = "line " + std::to_string(line + 1) + (name.empty() ? "" : " of " + name);
    }
    look(std::move(l));
}

// The row's value at the cursor, by its bits: a real's too, which its text may round.
void FloatsFeature::look_wave() {
    const WaveView& v = *docs_.front_doc()->wave;
    const i64 var = WaveTabs::chosen_var(v);
    if (var < 0) return status_.notify("No signal's row is chosen");
    const std::shared_ptr<const Wave> w = WaveTabs::dump(v);
    FloatLook l;
    {
        std::shared_lock lock(w->mu, std::try_to_lock);
        if (!lock.owns_lock() || static_cast<size_t>(var) >= w->vars.size()) return status_.notify("The dump is still being read: ask again in a moment");
        const Lane& lane = w->lanes[w->vars[static_cast<size_t>(var)].lane];
        const u64 t = WaveTabs::cursor_time(v), i = lane.at(t);
        const std::string name = w->path(static_cast<u32>(var));
        if (i >= lane.size()) return status_.notify(name + " has no value yet at the cursor");
        const u32 bits = lane.width();
        if (lane.kind() == LaneKind::kReal) {
            l.bytes = float_bytes(std::bit_cast<u64>(lane.real(i)), 64);
        } else if (lane.kind() != LaneKind::kBits || (bits != 16 && bits != 32 && bits != 64)) {
            return status_.notify("A floating-point value has 16, 32 or 64 bits: " + name + (lane.kind() == LaneKind::kBits ? " has " + std::to_string(bits) : " is no number"));
        } else if (lane.xz(i, 0, bits)) {
            return status_.notify(name + " has x or z in it at the cursor: it is no number");
        } else {
            l.bytes = float_bytes(lane.bits(i, 0, bits), bits);
        }
        l.big = true;
        l.from = name + " at " + w->time_text(t);
    }
    l.format.bits = 0;
    look(std::move(l));
}

void FloatsFeature::look(FloatLook l) {
    l.round = shown_.round;
    const std::vector<NumFormat> all = float_look_formats(l);
    if (all.empty()) return status_.notify("A floating-point value has 16, 32 or 64 bits: " + (l.bytes.empty() ? "there are none" : std::to_string(l.bytes.size() * 8) + " are") + " here");
    if (std::ranges::find(all, l.format) == all.end()) {
        // (As it was looked at last, else single precision, else what there is.)
        const auto as = [&](const NumFormat& f) { return std::ranges::find(all, f); };
        auto f = as(shown_.format);
        if (f == all.end()) f = std::ranges::find(all, 32u, &NumFormat::bits);
        l.format = f == all.end() ? all.front() : *f;
    }
    shown_ = std::move(l);
    (void)panels_.view_open(&tab_, "Floating-point value");
    fill();
}

void FloatsFeature::fill() {
    ViewText t;
    float_page(&t, shown_);
    (void)panels_.view_fill(tab_, std::move(t.text), std::move(t.off), std::move(t.style), 0, 0);
    status_.redraw();
}

void FloatsFeature::format_choose() {
    const std::vector<NumFormat> all = float_look_formats(shown_);
    std::vector<std::string> items;
    for (const NumFormat& f : all) items.push_back(float_format_words(f));
    status_.choose("Look at it as", std::move(items), [this, all](int i) {
        if (i < 0) return;
        shown_.format = all[static_cast<size_t>(i)];
        fill();
    });
}

void FloatsFeature::round_choose() {
    std::vector<std::string> items;
    for (const FloatRound r : kFloatRounds) items.push_back(float_round_words(r));
    status_.choose("Round", std::move(items), [this](int i) {
        if (i < 0) return;
        shown_.round = kFloatRounds[i];
        fill();
    });
}

void FloatsFeature::other_ask() {
    status_.ask("Steps to which value (0.1, or its bits: 0x3f800000)", shown_.other, [this](const std::string& typed) -> std::string {
        const std::string t(str_trim(typed));
        u64 raw = 0;
        std::string why;
        if (!t.empty() && !value_float_bits(t, shown_.format, &raw, &why)) return "Not a value: " + why;
        shown_.other = t;
        fill();
        return {};
    });
}

bool FloatsFeature::key(const SDL_KeyboardEvent& k) {
    if (!tab_ || !panels_.tab_in_front(tab_) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) || !panels_.view_keys()) return false;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    std::function<void()> go;
    if (!shift && k.key == SDLK_T) go = [this] { format_choose(); };
    if (!shift && k.key == SDLK_R) go = [this] { round_choose(); };
    if (!shift && k.key == SDLK_D) go = [this] { other_ask(); };
    if ((k.key == SDLK_TILDE || (shift && k.key == SDLK_GRAVE)) && shown_.written.empty()) go = [this] { shown_.big = !shown_.big, fill(); };
    if (!go) return false;
    panels_.key_taken();
    go();
    return true;
}

}  // namespace blit
