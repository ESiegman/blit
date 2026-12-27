// When frames begin and how far what moves goes in each (framepace.hpp), on
// displays played here: a fixed rate (60, 59.94, 120, 144 Hz) whose window
// system shows frames in turn, one that shows whatever is there at each
// refresh, and a display whose rate follows the frames. A scroll on each
// drops none and moves evenly; a fade draws fewer; frames that are late are
// counted; and the rate is measured where the system had it wrong.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

#include "framepace.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%s]\n    got      [%s]\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, double got, double low, double high) {
    if (got >= low && got <= high) return;
    std::printf("FAIL: %s\n    expected %g to %g\n    got      %g\n", what.c_str(), low, high, got);
    ++failed;
}

namespace {

constexpr u64 kMs = 1'000'000;

// Numbers that look random and are the same in every run.
struct Dice {
    u64 x = 88172645463325252ull;
    double roll() {
        x ^= x << 13, x ^= x >> 7, x ^= x << 17;
        return static_cast<double>(x % 10000) / 10000;
    }
};

struct Display {
    enum Kind {
        kInTurn,    // frames wait for a refresh each (vsync)
        kLatest,    // a refresh shows the newest there is
        kFollows,   // a frame is shown as it comes, no sooner than a refresh after the last (variable rate)
    } kind = kInTurn;
    double hz = 60;       // what it does
    double said = 0;      // and what the system says it does (0: the same)
    double slowest = 0;   // (variable, and the system says so)
    bool link = false;    // the system tells of its refreshes
};

struct Ran {
    std::vector<double> steps;  // the motion in each frame, in refreshes
    std::vector<u64> shown;     // when each reached the screen (0: never)
    std::vector<u64> begun;
    FramePacer pacer;
};

// `frames` frames of a motion, each taking work() ms to make, and gpu() ms
// of the GPU's to draw (one after another), and heard of heard() ms after it
// was shown.
double none(int) { return 0; }
template <class Work>
Ran run(const Display& d, Motion m, int frames, Work work, double (*gpu)(int) = none, double (*heard)(int) = none) {
    Ran r;
    FramePacer& p = r.pacer;
    Dice dice;
    const u64 period = static_cast<u64>(1e9 / d.hz);
    p.display(static_cast<u64>(1e9 / (d.said > 0 ? d.said : d.hz)), d.slowest > 0 ? static_cast<u64>(1e9 / d.slowest) : 0);
    p.queued(d.kind != Display::kLatest);
    const u64 origin = 1000 * kMs;
    auto refresh_after = [&](u64 t) { return origin + (t - origin + period - 1) / period * period; };
    u64 now = origin + 3 * kMs;
    u64 last_up = 0;
    std::deque<std::pair<u64, u64>> waiting;  // (frame, when it is up) told of once that has passed
    for (int i = 0; i < frames; ++i) {
        if (d.link && i > 1) p.refresh(origin + (now - origin) / period * period, period);
        now = std::max(now, p.due(now));
        now += static_cast<u64>(dice.roll() * 60'000);  // (a sleep ends a little late)
        p.begin(now);
        // Room for it: the frame two before it is up.
        u64 held = 0;
        if (d.kind != Display::kLatest && r.shown.size() >= 2) {
            const u64 room = r.shown[r.shown.size() - 2];
            if (room > now) {
                held = room - now;
                now = room + static_cast<u64>(dice.roll() * 80'000);
            }
        }
        r.begun.push_back(now);
        r.steps.push_back(p.advance(now) * 1e9 / static_cast<double>(period));
        now += static_cast<u64>(work(i) * static_cast<double>(kMs));
        const u64 frame = static_cast<u64>(i) + 1;
        u64 up = 0;
        switch (d.kind) {
        case Display::kInTurn: up = refresh_after(std::max(now, last_up + 1)); break;
        case Display::kLatest:
            up = refresh_after(now);
            if (up == last_up && !r.shown.empty()) {  // (the one before was never seen)
                r.shown.back() = 0;
                for (auto& w : waiting)
                    if (w.first == frame - 1) w.second = 0;
            }
            break;
        case Display::kFollows: up = std::max(std::max(now, last_up) + static_cast<u64>(gpu(i) * static_cast<double>(kMs)), last_up + period); break;
        }
        last_up = up;
        r.shown.push_back(up);
        p.held(held);
        p.drawn(frame);
        waiting.emplace_back(frame, up);
        while (!waiting.empty() && waiting.size() > 1 && (waiting.front().second == 0 || waiting.front().second <= now)) {
            p.shown(waiting.front().first, waiting.front().second ? waiting.front().second + static_cast<u64>(dice.roll() * 80'000 + heard(static_cast<int>(waiting.front().first)) * static_cast<double>(kMs)) : 0);
            waiting.pop_front();
        }
        p.motion(m);
    }
    return r;
}

double light(int i) { return 1 + (i * 7 % 11) * 0.2; }  // (1 to 3 ms)

// The refreshes that went by without a new frame, as the display had it.
int missed(const Ran& r, double hz, int from) {
    int n = 0;
    const double period = 1e9 / hz;
    u64 last = 0;
    for (size_t i = 0; i < r.shown.size(); ++i) {
        if (!r.shown[i]) {
            n += static_cast<int>(i) >= from;
            continue;
        }
        if (last && static_cast<int>(i) >= from) n += std::max(0, static_cast<int>(std::lround(static_cast<double>(r.shown[i] - last) / period)) - 1);
        last = r.shown[i];
    }
    return n;
}

void scrolls() {
    struct Case {
        const char* name;
        Display d;
        const char* says;
    };
    const Case cases[] = {
        {"60 Hz", {.hz = 60}, "60 Hz"},
        {"120 Hz", {.hz = 120}, "120 Hz"},
        {"144 Hz", {.hz = 144}, "144 Hz"},
        {"120 Hz, frames shown as they are, its refreshes told", {.kind = Display::kLatest, .hz = 120, .link = true}, "120 Hz"},
        {"60 Hz, frames shown as they are, its refreshes told", {.kind = Display::kLatest, .hz = 60, .link = true}, "60 Hz"},
        {"120 Hz said, 60 done, its refreshes told", {.kind = Display::kLatest, .hz = 60, .said = 120, .link = true}, "60 Hz"},
        {"ProMotion, its refreshes told", {.kind = Display::kLatest, .hz = 120, .slowest = 24, .link = true}, "24 to 120 Hz, variable"},
        {"a rate that follows the frames, to 144 Hz", {.kind = Display::kFollows, .hz = 144}, "144 Hz"},
    };
    for (const Case& c : cases) {
        const Ran r = run(c.d, Motion::kMove, 600, light);
        const std::string name = c.name;
        check(name + ": refreshes without a frame", missed(r, c.d.hz, 4), 0, 0);
        check(name + ": counted as dropped", static_cast<double>(r.pacer.recent_dropped()), 0, 0);
        check(name + ": frames heard of", static_cast<double>(r.pacer.judged()), 560, 600);
        check(name + ": the display", r.pacer.describe(), c.says);
        // Even motion: a refresh's worth in every frame, whenever it began.
        double low = 9, high = 0, sum = 0;
        for (size_t i = 20; i < r.steps.size(); ++i) low = std::min(low, r.steps[i]), high = std::max(high, r.steps[i]), sum += r.steps[i];
        check(name + ": the least a frame moved, in refreshes", low, 0.9, 1.01);
        check(name + ": the most", high, 0.99, 1.1);
        check(name + ": and on the whole as time went", sum / static_cast<double>(r.steps.size() - 20), 0.995, 1.005);
    }
}

// No display link and no waiting for a turn: the frames keep the rate
// asked for, neither more nor fewer, though sleeps end late.
void keeps_the_rate() {
    const Ran r = run({.kind = Display::kLatest, .hz = 120}, Motion::kMove, 1200, light);
    const double took = static_cast<double>(r.begun.back() - r.begun[0]) * 1e-9;
    check("frames a second without a turn to wait for", 1199 / took, 119.9, 120.1);
}

void fades() {
    check("a fade's refreshes at 60 Hz", FramePacer::fade_refreshes(1'000'000'000 / 60), 1, 1);
    check("at 100 Hz", FramePacer::fade_refreshes(1'000'000'000 / 100), 1, 1);
    check("at 120 Hz", FramePacer::fade_refreshes(1'000'000'000 / 120), 2, 2);
    check("at 144 Hz", FramePacer::fade_refreshes(1'000'000'000 / 144), 2, 2);
    check("at 240 Hz", FramePacer::fade_refreshes(1'000'000'000 / 240), 4, 4);
    check("with no display", FramePacer::fade_refreshes(0), 1, 1);
    for (const Display& d : {Display{.hz = 120}, Display{.kind = Display::kLatest, .hz = 120, .link = true}, Display{.kind = Display::kFollows, .hz = 120}}) {
        const Ran r = run(d, Motion::kFade, 300, light);
        const double took = static_cast<double>(r.begun.back() - r.begun[10]) * 1e-9;
        const std::string name = "a fade at 120 Hz (" + std::to_string(d.kind) + ")";
        check(name + ": frames a second", 289 / took, 59, 61);
        check(name + ": and it goes as fast as time", static_cast<double>(r.pacer.recent_dropped()), 0, 0);
        double sum = 0;
        for (size_t i = 10; i < r.steps.size(); ++i) sum += r.steps[i];
        check(name + ": the motion of a frame, in refreshes", sum / 290, 1.95, 2.05);
    }
    // Something else to show meanwhile: a refresh after the last, not two.
    FramePacer p;
    p.display(8 * kMs);
    p.motion(Motion::kFade);
    p.begin(100 * kMs);
    check("a fade's next frame", static_cast<double>(p.due(101 * kMs)) / 1e6, 116, 116);
    check("sooner if a key was typed", static_cast<double>(p.due(101 * kMs, true)) / 1e6, 108, 108);
}

void late_frames() {
    // One frame in 50 takes two and a half refreshes.
    const Ran r = run({.hz = 60}, Motion::kMove, 500, [](int i) { return i % 50 == 49 ? 58.0 : 2.0; });
    const int lost = missed(r, 60, 0);
    check("slow frames miss refreshes", lost, 9, 30);
    check("and all of them are counted", static_cast<double>(r.pacer.dropped()), lost - 3, lost);
    // The motion makes up for what was missed: as far on the whole as time went.
    double sum = 0;
    for (const double s : r.steps) sum += s;
    const double refreshes = static_cast<double>(r.begun.back() - r.begun[0]) * 60e-9;
    check("the motion keeps up with the clock", sum / refreshes, 0.95, 1.05);
    // A frame another took the place of.
    FramePacer p;
    p.display(10 * kMs);
    for (u64 f = 1; f <= 5; ++f) {
        p.begin(f * 10 * kMs);
        p.advance(f * 10 * kMs);
        p.drawn(f);
        p.motion(Motion::kMove);
    }
    p.shown(1, 20 * kMs), p.shown(2, 30 * kMs), p.shown(3, 0), p.shown(4, 50 * kMs), p.shown(5, 60 * kMs);
    check("one never shown is one dropped", static_cast<double>(p.dropped()), 1, 1);
    check("of those that follow another", static_cast<double>(p.judged()), 4, 4);
    p.shown(4, 70 * kMs);
    check("told of twice, counted once", static_cast<double>(p.judged()), 4, 4);
    p.forget();
    check("forgotten", static_cast<double>(p.judged() + p.dropped() + p.recent()), 0, 0);
}

void measures() {
    Ran r = run({.hz = 59.94, .said = 60}, Motion::kMove, 300, light);
    check("59.94 Hz where 60 was said", r.pacer.hz(), 59.9, 59.98);
    r = run({.hz = 144, .said = 60}, Motion::kMove, 300, light);
    check("144 Hz where 60 was said", r.pacer.hz(), 143, 145);
    r = run({.hz = 60, .said = 120}, Motion::kMove, 300, light);
    check("60 Hz where 120 was said", r.pacer.hz(), 59.8, 60.2);
    check("and then no frame is late", static_cast<double>(r.pacer.recent_dropped()), 0, 0);
    // Frames slower than the display's fastest, which it waits for.
    r = run({.kind = Display::kFollows, .hz = 144}, Motion::kMove, 400, light, [](int i) { return 8.5 + (i * 7 % 11) * 0.25; });
    check("a display that follows the frames is found out", r.pacer.describe(), "up to 144 Hz, variable");
    double off = 0;
    for (size_t i = 100; i < r.steps.size(); ++i) off = std::max(off, std::fabs(r.steps[i] - static_cast<double>(r.begun[i] - r.begun[i - 1]) * 144e-9));
    check("and the motion follows them too", off, 0, 0.01);
    // It runs at its fastest for a while, then follows them again.
    r = run({.kind = Display::kFollows, .hz = 144}, Motion::kMove, 600, light, [](int i) { return i >= 200 && i < 400 ? 2 : 8.5 + (i * 7 % 11) * 0.25; });
    check("found out again after a while at its fastest", r.pacer.describe(), "up to 144 Hz, variable");
    // A busy machine, where every other frame is heard of late, is no such display.
    r = run({.hz = 60}, Motion::kMove, 300, light, none, [](int i) { return i % 2 ? 6.0 : 0.0; });
    check("frames heard of late: the rate does not vary", r.pacer.describe(), "60 Hz");
    // Nor for good where it did look like one: each frame later than the last.
    auto later = [](int i) { return i < 100 ? i * 6.0 : 0.0; };
    r = run({.hz = 60}, Motion::kMove, 100, light, none, later);
    check("each heard of later than the last: taken for one that varies", r.pacer.describe(), "up to 60 Hz, variable");
    r = run({.hz = 60}, Motion::kMove, 300, light, none, later);
    check("no longer once the machine is less busy", r.pacer.describe(), "60 Hz");
    r = run({.kind = Display::kFollows, .hz = 120, .slowest = 24}, Motion::kMove, 300, light);
    check("one the system says varies does, at its fastest too", r.pacer.describe(), "24 to 120 Hz, variable");
    r = run({.kind = Display::kFollows, .hz = 144}, Motion::kMove, 400, light, [](int i) { return 8.5 + (i * 7 % 11) * 0.25; });
    // Another display: what was measured of the last one does not hold.
    r.pacer.display(1'000'000'000 / 60);
    check("a new display, as it is said to be", r.pacer.describe(), "60 Hz");
}

// Scrolls with rests between, as a Mac's window server shows them: each frame
// two refreshes after the one it was ready for (an eighth before the next, as
// the window server needs some time too), the refreshes told of from the
// second frame on, and the first `odd` of those some ms late. The refreshes
// that went without a frame, over all of them.
int left_out(double hz, int odd, double by_ms, double rest_ms) {
    FramePacer p;
    Dice dice;
    const u64 period = static_cast<u64>(1e9 / hz), origin = 1000 * kMs;
    p.display(period);
    p.queued(false);
    u64 now = origin, frame = 0;
    int lost = 0;
    for (int n = 0; n < 40; ++n) {
        now += static_cast<u64>((rest_ms + dice.roll() * 40) * static_cast<double>(kMs));
        std::deque<std::pair<u64, u64>> waiting;
        u64 last = 0;
        for (int i = 0; i < 30; ++i) {
            const u64 at = origin + (now - origin) / period * period;
            if (i >= 2) p.refresh(at + (i >= 3 && i < 3 + odd ? static_cast<u64>(by_ms * static_cast<double>(kMs)) : 0), period);
            now = std::max(now, p.due(now)) + static_cast<u64>(dice.roll() * 300'000);
            p.begin(now);
            p.advance(now);
            now += kMs / 2;
            const u64 up = origin + ((now + period / 8 - origin) / period + 2) * period;
            p.held(50'000);
            p.drawn(++frame);
            if (last && up > last + period) lost += static_cast<int>((up - last) / period) - 1;
            last = up;
            waiting.emplace_back(frame, up);
            while (!waiting.empty() && waiting.front().second <= now) p.shown(waiting.front().first, waiting.front().second), waiting.pop_front();
            p.motion(Motion::kMove);
        }
        p.motion(Motion::kNone);
        for (const auto& [f, up] : waiting) p.shown(f, up);
    }
    return lost;
}

void starts() {
    for (const double hz : {60.0, 120.0, 160.0}) {
        const std::string at = std::to_string(static_cast<int>(hz)) + " Hz, 40 scrolls: ";
        check(at + "no refresh without a frame", left_out(hz, 0, 0, 300), 0, 0);
        check(at + "nor with two told of late", left_out(hz, 2, 250 / hz, 300), 0, 0);
        // (After a long rest what is known from before it no longer counts.)
        check(at + "few after a long rest", left_out(hz, 2, 250 / hz, 9000), 0, 4);
    }
    // Slow frames, each waiting for an image: the system tells of the
    // refreshes, so the display is no slower than it says.
    FramePacer p;
    p.display(1'000'000'000 / 160);
    for (u64 f = 1; f <= 1200; ++f) {
        const u64 now = 1000 * kMs + f * 12'500'000;
        if (f % 40 > 8) p.refresh(now, 6'250'000);
        p.begin(now);
        p.held(8 * kMs);
        p.advance(now);
        p.drawn(f);
        if (f > 2) p.shown(f - 2, now);
        p.motion(Motion::kMove);
        if (f % 40 == 0) p.motion(Motion::kNone);  // (its link rests, and tells of them again some frames later)
    }
    check("every second refresh at 160 Hz: still 160", p.hz(), 159, 161);
    check("and every other one left out", static_cast<double>(p.dropped()), 1100, 1200);
    check("a frame's time to the screen", static_cast<double>(p.delay_ns()) / 1e6, 24.9, 25.1);
}

void rests() {
    FramePacer p;
    check("no display known: nothing held back", static_cast<double>(p.due(5)), 5, 5);
    check("nor described", p.describe(), "");
    check("a first step all the same", p.advance(5), 0.008, 0.008);
    p.display(1'000'000'000 / 120);
    p.motion(Motion::kNone);
    check("the first frame after a rest: at once", static_cast<double>(p.due(900 * kMs)) / 1e6, 900, 900);
    p.begin(900 * kMs);
    check("a refresh's worth in it", p.advance(900 * kMs), 1.0 / 120 - 1e-6, 1.0 / 120 + 1e-6);
    p.motion(Motion::kMove);
    check("the next, a refresh on", static_cast<double>(p.due(901 * kMs)) / 1e6, 908.3, 908.4);
    p.begin(1900 * kMs);
    check("after a stall, no leap", p.advance(1900 * kMs), 0.05, 0.05);
    p.motion(Motion::kNone);
    p.begin(2900 * kMs);
    check("begun anew after a rest", p.advance(2900 * kMs), 1.0 / 120 - 1e-6, 1.0 / 120 + 1e-6);
}

}  // namespace

int main() {
    scrolls();
    keeps_the_rate();
    fades();
    late_frames();
    measures();
    starts();
    rests();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("framepace: ok\n");
    return failed ? 1 : 0;
}
