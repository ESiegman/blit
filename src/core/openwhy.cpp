// Why something opened, in words (openwhy.hpp).
#include "openwhy.hpp"

#include "amount.hpp"

namespace blit {

std::string open_why(const std::string& thing, const OpenCause& c, i64 now) {
    if (c.by == OpenBy::kUnknown) return thing + ": blit did not note what opened it.";
    std::string s = thing + " opened " + ago_text((now - c.at) / 1000) + ": ";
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
