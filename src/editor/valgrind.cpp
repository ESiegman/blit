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
    struct Frame {
        std::string path, fn;
        u32 line = 0;
    };
    struct Stack {
        std::string head;  // (what it is the stack of; empty for the error's own)
        std::vector<Frame> frames;
    };
    const auto frames_of = [&](std::string_view stack) {
        std::vector<Frame> frames;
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
        return frames;
    };
    for (size_t at = 0; (at = xml.find("<error>", at)) != std::string_view::npos;) {
        const size_t end = xml.find("</error>", at);
        if (end == std::string_view::npos) break;
        const std::string_view e = xml.substr(at, end - at);
        at = end;
        std::string what = unxml(between(e, "<what>", "</what>"));
        if (what.empty()) what = unxml(between(between(e, "<xwhat>", "</xwhat>"), "<text>", "</text>"));
        // Its stacks: where it happened, then those of what it is about (where
        // the memory was freed and where it came from, a race's other access),
        // each after the text that says what it is.
        std::vector<Stack> stacks;
        std::string head;
        for (size_t i = 0; (i = e.find('<', i)) != std::string_view::npos;) {
            const std::string_view rest = e.substr(i);
            const bool aux = rest.starts_with("<auxwhat>"), xaux = rest.starts_with("<xauxwhat>");
            if (rest.starts_with("<stack>")) {
                stacks.push_back({std::exchange(head, {}), frames_of(between(rest, "<stack>", "</stack>"))});
                i = std::min(e.size(), i + rest.find("</stack>"));
            } else if (aux || xaux) {
                if (!head.empty()) stacks.push_back({std::exchange(head, {}), {}});  // (one that no stack follows)
                head = unxml(aux ? between(rest, "<auxwhat>", "</auxwhat>") : between(between(rest, "<xauxwhat>", "</xauxwhat>"), "<text>", "</text>"));
                ++i;
            } else {
                ++i;
            }
        }
        if (!head.empty()) stacks.push_back({std::move(head), {}});
        // (Its place: the first stack's, and a later one's only where the
        // first has no file at all.)
        const Frame* place = nullptr;
        for (size_t i = 0; i < stacks.size() && !place; ++i) {
            for (const Frame& f : stacks[i].frames)
                if (!place && !root.empty() && f.path.starts_with(root + "/")) place = &f;
            for (const Frame& f : stacks[i].frames)
                if (!place && !f.path.empty()) place = &f;
        }
        if (!place) continue;  // (no frame with a file: nowhere to put it)
        BuildProblem b;
        b.path = place->path;
        b.line = std::max(1u, place->line);
        b.severity = 1;
        b.message = what + (place->fn.empty() ? std::string() : " (in " + place->fn + ")");
        b.code = unxml(between(e, "<kind>", "</kind>"));
        for (const Stack& k : stacks) {
            if (!k.head.empty()) b.notes.push_back({{}, 0, 0, k.head});
            for (const Frame& f : k.frames)
                if (!f.path.empty()) b.notes.push_back({f.path, std::max(1u, f.line), 0, (f.fn.empty() ? std::string("?") : f.fn)});
        }
        out.push_back(std::move(b));
    }
    return out;
}

}  // namespace blit
