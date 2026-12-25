// What a board's stream lost (src/editor/streamloss.hpp): its words and its
// sums, many gathered into one, the lines two loggers say it in, RTT's
// control block read (32- and 64-bit), and an RTT ring watched beside its
// reader: a firmware and a reader played out over simulated time, whose
// losses are known, against what the watch makes of them.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "streamloss.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void words(std::string* s, std::initializer_list<u64> of, size_t each = 4) {
    for (const u64 v : of)
        for (size_t i = 0; i < each; ++i) *s += static_cast<char>(v >> (8 * i));
}

static std::string line_of(const RttRing& r) {
    return std::to_string(r.size) + " " + std::to_string(r.wr) + " " + std::to_string(r.rd) + " " + std::to_string(r.used()) + " " + std::to_string(r.mode);
}

// A firmware that writes `message` bytes at a time, `rate` a second, for the
// first `on_for` of each second; a reader that takes 1024 bytes ten times a
// second (OpenOCD's); the watch, looking as often as blit does.
struct Play {
    u64 size = 1024, message = 40;
    double rate = 0;  // (bytes a second)
    RttRing::Mode mode = RttRing::kSkip;
    double on_for = 1, seconds = 6;
    u64 every = 3'000'000;  // (how soon it looks again at a ring that fills)
};
struct Played {
    u64 lost = 0, said = 0, waited = 0, most = 0;
    std::vector<StreamLoss> losses;
};
static constexpr u64 kStart = 1'000'000'000;

static Played play(const Play& p) {
    Played out;
    RttRingWatch w;
    RttRing r{p.size, 0, 0, p.mode};
    const u64 end = static_cast<u64>(p.seconds * 1e9);
    double due = 0;
    u64 read = 0, look = 1;
    for (u64 t = 1; t < end; t += 100'000) {
        const double now = static_cast<double>(t);
        if (std::fmod(now / 1e9, 1.0) >= p.on_for) due = now;
        else if (p.rate > 0 && now >= due) {
            const double takes = static_cast<double>(p.message) / p.rate * 1e9;
            const u64 room = p.size - 1 - r.used();
            if (room >= p.message) {
                r.wr = (r.wr + p.message) % p.size;
                due = std::max(due + takes, now);
            } else if (p.mode != RttRing::kWait) {
                const u64 fits = p.mode == RttRing::kTrim ? room : 0;
                r.wr = (r.wr + fits) % p.size;
                out.lost += p.message - fits;
                due += takes;
            }
        }
        if (t >= read) r.rd = (r.rd + std::min<u64>(r.used(), 1024)) % p.size, read += 100'000'000;
        if (t >= look) w.take(r, kStart + t, &out.losses), look = t + (w.close(kStart + t) ? p.every : 50'000'000);
    }
    for (u64 i = 0; i < 30; ++i) w.take(r, kStart + end + i * 50'000'000, &out.losses);  // (it has stopped)
    for (const StreamLoss& l : out.losses) out.said += l.much;
    out.waited = w.waited(), out.most = w.most();
    return out;
}

static void none_lost(const char* what, const Play& p) {
    const Played r = play(p);
    if (r.lost) std::printf("FAIL: %s: the firmware played lost %llu bytes itself\n", what, static_cast<unsigned long long>(r.lost)), ++failed;
    check(what, std::to_string(r.losses.size()) + " losses", "0 losses");
}

// (Within a quarter of what was lost: it is said as "about".)
static void about(const char* what, const Play& p) {
    const Played r = play(p);
    const double of = r.lost ? static_cast<double>(r.said) / static_cast<double>(r.lost) : 0;
    if (!r.lost || of < 0.75 || of > 1.25) std::printf("FAIL: %s: lost %llu, said %llu\n", what, static_cast<unsigned long long>(r.lost), static_cast<unsigned long long>(r.said)), ++failed;
    for (const StreamLoss& l : r.losses)
        if (l.unit != StreamLoss::kBytes || l.ns < kStart || l.ns + l.for_ns > kStart + static_cast<u64>(p.seconds * 1e9) + 1'500'000'000) std::printf("FAIL: %s: a loss at %llu for %llu\n", what, static_cast<unsigned long long>(l.ns), static_cast<unsigned long long>(l.for_ns)), ++failed;
}

// (Looked at too seldom to know its pace: no more than was lost, and not said to be "about" that.)
static void at_least(const char* what, const Play& p) {
    const Played r = play(p);
    if (!r.said || r.said > r.lost) std::printf("FAIL: %s: lost %llu, said %llu\n", what, static_cast<unsigned long long>(r.lost), static_cast<unsigned long long>(r.said)), ++failed;
    for (const StreamLoss& l : r.losses) check(what, loss_much(l).substr(0, 9), "at least ");
}

int main() {
    using L = StreamLoss;
    // ---- its words
    check("bytes", loss_words({0, 240'000'000, 2150, L::kBytes, L::kAbout, "the RTT buffer was full"}), "about 2.1 KB over 240 ms: the RTT buffer was full");
    check("one packet", loss_words({0, 0, 1, L::kPackets, L::kExact, "x"}), "1 packet: x");
    check("at least", loss_much({0, 0, 3, L::kPackets, L::kAtLeast, {}}), "at least 3 packets");
    check("not known", loss_words({0, 12'300'000'000, 0, L::kBytes, L::kAbout, {}}), "an unknown amount over 12.3 s");
    check("megabytes", loss_much({0, 0, 3u << 20, L::kBytes, L::kExact, {}}), "3 MB");
    check("messages", loss_much({0, 0, 5, L::kMessages, L::kExact, {}}), "5 messages");
    check("frames", loss_much({0, 0, 1, L::kFrames, L::kAtLeast, {}}), "at least 1 frame");

    // ---- summed
    LossBook book;
    check("an empty book", book.any() ? "any" : book.sum(), "");
    book.add({1, 0, 3, L::kPackets, L::kExact, {}});
    check("one", book.sum(), "3 packets");
    book.add({2, 0, 2, L::kPackets, L::kAtLeast, {}});
    book.add({3, 0, 5, L::kMessages, L::kExact, {}});
    check("two kinds", book.sum(), "at least 5 packets, 5 messages");
    book.add({4, 0, 100, L::kBytes, L::kAbout, {}});
    check("bytes first", book.sum(), "about 100 B, at least 5 packets, 5 messages");
    book.add({5, 0, 0, L::kMessages, L::kExact, {}});
    check("one of an unknown amount", book.sum(), "about 100 B, at least 5 packets, at least 5 messages");
    for (int i = 0; i < 300; ++i) book.add({6, 0, 1, L::kFrames, L::kExact, {}});
    check("the last kept, all counted", std::to_string(book.losses().size()) + " of " + std::to_string(book.count()), "200 of 305");
    book.clear();
    check("forgotten", std::to_string(book.count()) + book.sum(), "0");

    // ---- gathered
    LossGather gather(1'000);
    L got;
    auto take = [&](u64 now, bool end = false) { return gather.take(now, &got, end) ? std::to_string(got.much) + "@" + std::to_string(got.ns) + "+" + std::to_string(got.for_ns) : "-"; };
    check("nothing yet", take(5'000), "-");
    gather.add({5'000, 0, 2, L::kPackets, L::kExact, "x"});
    check("the first at once", take(5'000), "2@5000+0");
    gather.add({5'100, 0, 3, L::kPackets, L::kExact, "x"});
    gather.add({5'400, 50, 4, L::kPackets, L::kAtLeast, "x"});
    check("more, held", take(5'999), "-");
    check("then together", take(6'000), "7@5100+350");
    check("as sure as the least sure", loss_words(got), "at least 7 packets: x");
    gather.add({6'100, 0, 1, L::kPackets, L::kExact, "x"});
    check("the rest at its end", take(6'200, true), "1@6100+0");

    // ---- the lines that say it
    std::vector<L> out;
    LossLines lines;
    lines.feed("[00:00:01.000] <inf> app: hello\r\n--- 12 mess", 7, &out);
    check("half a line says nothing", std::to_string(out.size()), "0");
    lines.feed("ages dropped ---\r\nmore\n", 8, &out);
    check("Zephyr's", out.empty() ? "" : loss_words(out[0]) + " @" + std::to_string(out[0].ns), "12 messages: Zephyr's log had no room for them @8");
    out.clear();
    lines.feed("** 3 printk messages dropped **\n", 9, &out);
    check("Linux's", out.empty() ? "" : loss_words(out[0]), "3 messages: the kernel's log had no room for them");
    out.clear();
    lines.feed("--- x messages dropped ---\n--- 0 messages dropped ---\n--- 5 messages sent ---\n--- 99999999999999999999999 messages dropped ---\n", 9, &out);
    lines.feed(std::string(5000, 'a') + "--- 4 messages", 9, &out);
    lines.feed(" dropped ---\n", 9, &out);
    check("not lines of theirs; one after a long line without an end", std::to_string(out.size()) + (out.empty() ? "" : " " + loss_much(out[0])), "1 4 messages");

    // ---- the control block
    std::string b32("SEGGER RTT\0\0\0\0\0\0", 16);
    words(&b32, {3, 3});
    words(&b32, {0x100, 0x20001000, 1024, 100, 40, 0, 0x110, 0x20001400, 256, 10, 250, 2, 0, 0, 0, 0, 0, 0});
    std::vector<RttRing> rings = rtt_rings(b32, 4);
    check("its size", std::to_string(rtt_rings_size(3, 4)) + " " + std::to_string(b32.size()), "96 96");
    check("how many", std::to_string(rings.size()), "3");
    if (rings.size() == 3) {
        check("one that skips", line_of(rings[0]), "1024 100 40 60 0");
        check("one that waits, wrapped", line_of(rings[1]), "256 10 250 16 2");
        check("one not set up", line_of(rings[2]), "0 0 0 0 0");
    }
    check("cut short", std::to_string(rtt_rings(b32.substr(0, 60), 4).size()), "1");
    std::string b64("SEGGER RTT\0\0\0\0\0\0", 16);
    words(&b64, {1, 1});
    words(&b64, {0x80000100, 0x80001000}, 8);
    words(&b64, {512, 5, 9, 1});
    rings = rtt_rings(b64, 8);
    check("64-bit", rings.empty() ? "" : line_of(rings[0]) + " of " + std::to_string(rtt_rings_size(1, 8)), "512 5 9 508 1 of 56");
    check("not one", std::to_string(rtt_rings(std::string(64, '\0'), 4).size() + rtt_rings("SEGGER RTT", 4).size()), "0");
    b32[16 + 24 - 16 + 8 + 5] = 0x7f;  // (the first ring's WrOff past its end: the chip is still starting)
    check("nonsense in one", line_of(rtt_rings(b32, 4)[0]), "0 0 0 0 0");

    // ---- a ring watched
    none_lost("a slow stream", {.rate = 2'000});
    none_lost("nearly as fast as it is read", {.rate = 9'000});
    none_lost("bursts that fit", {.rate = 45'000, .on_for = 0.02});
    none_lost("a message now and then", {.rate = 1'300});
    none_lost("silence", {});
    none_lost("a firmware that waits", {.rate = 50'000, .mode = RttRing::kWait});
    about("a little too fast", {.rate = 12'000});
    about("much too fast", {.rate = 50'000});
    about("much too fast, cut off", {.rate = 50'000, .mode = RttRing::kTrim});
    about("very much too fast", {.rate = 200'000});
    about("in large messages", {.message = 200, .rate = 50'000, .seconds = 12});
    about("looked at half as often", {.rate = 40'000, .every = 6'000'000});
    at_least("looked at on a slow machine", {.rate = 40'000, .every = 20'000'000});
    at_least("on a slower one", {.rate = 40'000, .every = 30'000'000});
    about("a larger ring", {.size = 4096, .message = 60, .rate = 60'000});
    const Played waits = play({.rate = 50'000, .mode = RttRing::kWait});
    if (waits.waited < 3'000'000'000 || waits.waited > 6'000'000'000) std::printf("FAIL: it waited %llu ms\n", static_cast<unsigned long long>(waits.waited / 1'000'000)), ++failed;
    if (waits.most < 980 || waits.most > 1023) std::printf("FAIL: the ring held %llu at most\n", static_cast<unsigned long long>(waits.most)), ++failed;
    const Played burst = play({.rate = 50'000, .on_for = 0.3});
    // (A burst after silence: its first stop comes between two looks, and is missed; the rest at the pace of the burst, not of the silence.)
    if (burst.losses.size() != 6 || burst.said > burst.lost || burst.said < burst.lost * 2 / 5) std::printf("FAIL: bursts: lost %llu, said %llu in %zu\n", static_cast<unsigned long long>(burst.lost), static_cast<unsigned long long>(burst.said), burst.losses.size()), ++failed;

    if (!failed) std::printf("streamloss: all passed\n");
    return failed ? 1 : 0;
}
