// The keys shown while presenting (keyshow.hpp).
#include "keyshow.hpp"

#include <algorithm>

#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kMostKeys = 64;  // (more than any line has room for)
constexpr u32 kRunTimes = 4;      // a letter typed is counted from this many on ("ll" is a word's)

u32 columns(std::string_view s) {
    u32 n = 0;
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        n += cp_width(d.cp);
        i += std::max<size_t>(1, d.len);
    }
    return n;
}

}  // namespace

void KeyShow::press(std::string name, bool run, u64 now) {
    if (!keys_.empty() && now > last_ns_ + kPauseNs) keys_.clear();
    last_ns_ = now;
    if (!keys_.empty() && keys_.back().name == name && keys_.back().run == run) {
        ++keys_.back().times;
        return;
    }
    keys_.push_back({std::move(name), run});
    if (keys_.size() > kMostKeys) keys_.erase(keys_.begin());
}

void KeyShow::text(std::string_view utf8, bool typing, u64 now) {
    for (size_t i = 0; i < utf8.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(utf8.data()) + i, utf8.size() - i);
        const size_t len = std::max<size_t>(1, d.len);
        const std::string_view one = utf8.substr(i, len);
        i += len;
        if (one == " ") press("Space", typing, now);
        else if (one == "\n" || one == "\r") press("Enter", false, now);
        else if (one == "\t") press("Tab", false, now);
        else if (d.cp >= 0x20 && d.cp != 0x7F) press(std::string(one), typing, now);
    }
}

void KeyShow::chord(std::string name, u64 now) {
    if (!name.empty()) press(std::move(name), false, now);
}

std::string KeyShow::line(u32 cols) const {
    // Words, each kept whole where the line is cut: a run of letters typed,
    // a key's name, with how many times it was pressed.
    std::vector<std::string> words;
    bool joined = false;  // the last word is a run that goes on
    for (const Key& k : keys_) {
        const bool counted = k.times >= (k.run ? kRunTimes : 2u);
        if (k.run && !counted) {
            if (k.name == "Space") {  // (between words typed: as a space)
                joined = false;
                continue;
            }
            if (!joined) words.emplace_back();
            for (u32 i = 0; i < k.times; ++i) words.back() += k.name;
            joined = true;
            continue;
        }
        words.push_back(k.name + (counted ? " \xC3\x97" + std::to_string(k.times) : std::string()));
        joined = false;
    }
    // (Spaces typed and nothing else yet.)
    if (words.empty() && !keys_.empty()) words.push_back("Space");
    std::string out;
    u32 used = 0;
    for (size_t i = words.size(); i-- > 0;) {
        const u32 w = columns(words[i]) + (out.empty() ? 0 : 1);
        if (used + w + (i ? 2 : 0) > cols && !out.empty()) return "\xE2\x80\xA6 " + out;
        out = out.empty() ? words[i] : words[i] + " " + out;
        used += w;
    }
    // (One word longer than the line: its end.)
    if (used > cols) {
        size_t at = 0;
        while (at < out.size() && columns(std::string_view(out).substr(at)) + 1 > cols)
            at += std::max<size_t>(1, decode_utf8(reinterpret_cast<const u8*>(out.data()) + at, out.size() - at).len);
        out = "\xE2\x80\xA6" + out.substr(at);
    }
    return out;
}

float KeyShow::strength(u64 now) const {
    if (keys_.empty()) return 0;
    if (now <= last_ns_ + kStayNs) return 1;
    const u64 into = now - last_ns_ - kStayNs;
    return into >= kFadeNs ? 0.0f : 1.0f - static_cast<float>(into) / static_cast<float>(kFadeNs);
}

int KeyShow::wait_ms(u64 now) const {
    if (keys_.empty()) return -1;
    const u64 fades = last_ns_ + kStayNs, gone = fades + kFadeNs, next = now < fades ? fades : gone;
    return next <= now ? 0 : static_cast<int>((next - now + 999'999) / 1'000'000);
}

}  // namespace blit
