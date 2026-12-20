#include "valgrind.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace blit {

std::vector<BuildProblem> valgrind_problems(std::string_view xml, const std::string& root) {
    std::vector<BuildProblem> out;
    auto between = [](std::string_view s, std::string_view open, std::string_view close, size_t from = 0) -> std::string_view {
        const size_t a = s.find(open, from);
        if (a == std::string_view::npos) return {};
        const size_t b = s.find(close, a + open.size());
        return b == std::string_view::npos ? std::string_view{} : s.substr(a + open.size(), b - a - open.size());
    };
    auto unxml = [](std::string_view s) {
        std::string o;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] != '&') {
                o += s[i];
                continue;
            }
            static constexpr std::pair<std::string_view, char> kEnt[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};
            bool done = false;
            for (const auto& [e, c] : kEnt)
                if (s.substr(i, e.size()) == e) o += c, i += e.size() - 1, done = true;
            if (!done) o += '&';
        }
        return o;
    };
    for (size_t at = 0; (at = xml.find("<error>", at)) != std::string_view::npos;) {
        const size_t end = xml.find("</error>", at);
        if (end == std::string_view::npos) break;
        const std::string_view e = xml.substr(at, end - at);
        at = end;
        std::string what = unxml(between(e, "<what>", "</what>"));
        if (what.empty()) what = unxml(between(between(e, "<xwhat>", "</xwhat>"), "<text>", "</text>"));
        struct Frame {
            std::string path, fn;
            u32 line = 0;
        };
        std::vector<Frame> frames;
        const std::string_view stack = between(e, "<stack>", "</stack>");
        for (size_t f = 0; (f = stack.find("<frame>", f)) != std::string_view::npos;) {
            const size_t fe = stack.find("</frame>", f);
            const std::string_view fr = stack.substr(f, fe == std::string_view::npos ? std::string_view::npos : fe - f);
            f = fe == std::string_view::npos ? stack.size() : fe;
            Frame x;
            x.fn = unxml(between(fr, "<fn>", "</fn>"));
            const std::string dir = unxml(between(fr, "<dir>", "</dir>")), file = unxml(between(fr, "<file>", "</file>"));
            if (!file.empty()) x.path = dir.empty() || file.starts_with('/') ? file : dir + "/" + file;
            x.line = static_cast<u32>(std::atoi(std::string(between(fr, "<line>", "</line>")).c_str()));
            frames.push_back(std::move(x));
        }
        size_t at_frame = frames.size();
        for (size_t i = 0; i < frames.size() && at_frame == frames.size(); ++i)
            if (!frames[i].path.empty() && !root.empty() && frames[i].path.starts_with(root + "/")) at_frame = i;
        for (size_t i = 0; i < frames.size() && at_frame == frames.size(); ++i)
            if (!frames[i].path.empty()) at_frame = i;
        if (at_frame == frames.size()) continue;  // (no frame with a file: nowhere to put it)
        BuildProblem b;
        b.path = frames[at_frame].path;
        b.line = std::max(1u, frames[at_frame].line);
        b.severity = 1;
        b.message = what + (frames[at_frame].fn.empty() ? std::string() : " (in " + frames[at_frame].fn + ")");
        b.code = unxml(between(e, "<kind>", "</kind>"));
        for (const Frame& f : frames)
            if (!f.path.empty()) b.notes.push_back({f.path, std::max(1u, f.line), 0, (f.fn.empty() ? std::string("?") : f.fn)});
        out.push_back(std::move(b));
    }
    return out;
}

}  // namespace blit
