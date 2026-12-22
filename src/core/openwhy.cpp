// Why something opened, in words (openwhy.hpp).
#include "openwhy.hpp"

#include <algorithm>

namespace blit {

static std::string when(i64 ms) {
    const i64 s = std::max<i64>(0, ms) / 1000;
    auto say = [](i64 n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s") + " ago"; };
    if (s < 5) return "just now";
    if (s < 60) return say(s, "second");
    if (s < 3600) return say(s / 60, "minute");
    if (s < 48 * 3600) return say(s / 3600, "hour");
    return say(s / (24 * 3600), "day");
}

std::string open_why(const std::string& thing, const OpenCause& c, i64 now) {
    if (c.by == OpenBy::kUnknown) return thing + ": blit did not note what opened it.";
    std::string s = thing + " opened " + when(now - c.at) + ": ";
    const std::string how = c.how.empty() ? std::string() : " " + c.how;
    switch (c.by) {
        case OpenBy::kCommand: s += "you ran the command \"" + c.what + "\"" + (c.key.empty() ? how : " with " + c.key); break;
        case OpenBy::kAfter: s += "the command \"" + c.what + "\" you ran before it opened it when it was ready"; break;
        case OpenBy::kKey: s += "you pressed " + c.key; break;
        case OpenBy::kClick: s += "you clicked"; break;
        case OpenBy::kScript: s += c.what + " opened it" + (c.how.empty() ? std::string() : " (" + c.how + ")"); break;
        case OpenBy::kBuild:
        case OpenBy::kDebug:
        case OpenBy::kWork: s += c.what; break;
        case OpenBy::kSession: s += "the folder's session was brought back as you left it"; break;
        case OpenBy::kStart: s += "blit started with it"; break;
        case OpenBy::kUnknown: break;
    }
    s += ".";
    if (!c.setting.empty()) s += " " + c.setting + " stops that.";
    return s;
}

}  // namespace blit
