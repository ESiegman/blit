// The keys shown while presenting (keyshow.hpp): commands' keys apart,
// letters typed together, a key pressed again counted, a line too long cut
// at its start, a new line after a pause, and when it fades and is gone.
#include <cstdio>
#include <string>

#include "keyshow.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string commands(std::string_view keys, u32 cols = 60) {
    KeyShow k;
    k.text(keys, false, 1);
    return k.line(cols);
}

static std::string typed(std::string_view keys, u32 cols = 60) {
    KeyShow k;
    k.text(keys, true, 1);
    return k.line(cols);
}

int main() {
    constexpr u64 kMs = 1'000'000;
    check("nothing pressed", KeyShow().line(60), "");
    check("Vim's keys", commands("diw"), "d i w");
    check("the leader's", commands("\\up"), "\\ u p");
    check("a leader that is Space", commands(" ff"), "Space f \xC3\x97" "2");
    check("a key again and again", commands("jjjjjjk"), "j \xC3\x97" "6 k");
    check("words typed", typed("hello all"), "hello all");
    check("a letter held while typing", typed("oh nooooo"), "oh n o \xC3\x97" "5");
    check("spaces alone", typed("  "), "Space");
    check("other scripts", typed("\xD0\xB4\xD0\xB0 \xE6\xBC\xA2"), "\xD0\xB4\xD0\xB0 \xE6\xBC\xA2");
    check("control characters: none", typed(std::string_view("a\x01" "b\x7F", 4)), "ab");
    {
        KeyShow k;
        k.chord("Cmd+Shift+P", 1);
        k.text("go", true, 2);
        k.chord("Enter", 3);
        check("chords and typing", k.line(60), "Cmd+Shift+P go Enter");
        k.chord("Down", 4), k.chord("Down", 5);
        check("a chord twice", k.line(60), "Cmd+Shift+P go Enter Down \xC3\x97" "2");
        k.chord("", 6);
        check("a key with no name: nothing", k.line(60), "Cmd+Shift+P go Enter Down \xC3\x97" "2");
        check("cut at its start", k.line(16), "\xE2\x80\xA6 Enter Down \xC3\x97" "2");
    }
    check("one long word: its end", typed("abcdefghij", 5), "\xE2\x80\xA6ghij");
    {
        KeyShow k;
        k.text("g", false, 0);
        k.text("g", false, KeyShow::kPauseNs);
        check("within the pause: one line", k.line(60), "g \xC3\x97" "2");
        k.text("x", false, 2 * KeyShow::kPauseNs + 1);
        check("after it: a new one", k.line(60), "x");
    }
    {
        KeyShow k;
        check("nothing to wait for", std::to_string(k.wait_ms(5)), "-1");
        k.text("x", false, 0);
        check("until it fades", std::to_string(k.wait_ms(500 * kMs)), "1500");
        check("whole", std::to_string(k.strength(KeyShow::kStayNs) == 1), "1");
        const float half = k.strength(KeyShow::kStayNs + KeyShow::kFadeNs / 2);
        check("half gone", std::to_string(half > 0.45f && half < 0.55f), "1");
        check("until it is gone", std::to_string(k.wait_ms(KeyShow::kStayNs + 100 * kMs)), "300");
        check("gone", std::to_string(k.strength(KeyShow::kStayNs + KeyShow::kFadeNs) == 0), "1");
        k.clear();
        check("cleared", std::to_string(k.empty()) + " " + std::to_string(k.wait_ms(0)), "1 -1");
    }
    if (!failed) std::printf("keyshow: ok\n");
    return failed ? 1 : 0;
}
