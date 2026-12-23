// An instruction trace as text (itrace.hpp's it_list): the lines of source
// in the order they ran, under the functions they are in.
#include <algorithm>
#include <cstdio>

#include "itrace.hpp"

namespace blit {

namespace {

constexpr size_t kLoop = 32;        // (the most lines of a loop's body looked for)
constexpr size_t kMost = 500'000;   // (rows: the timeline has all)
constexpr u32 kDeep = 24;

bool same(const ItStep& a, const ItStep& b) {
    return a.mark < 0 && b.mark < 0 && a.pc == b.pc && a.count == b.count && a.depth == b.depth && a.function == b.function && a.line == b.line && a.path == b.path;
}

// How often the `body` steps before `i` are run again from there on.
size_t again(const std::vector<ItStep>& s, size_t i, size_t body) {
    size_t n = 0;
    while (i + (n + 1) * body <= s.size()) {
        for (size_t k = 0; k < body; ++k)
            if (!same(s[i + n * body + k], s[i - body + k])) return n;
        ++n;
    }
    return n;
}

std::string counted(u64 v) {
    std::string n = std::to_string(v);
    for (size_t i = n.size(); i > 3; i -= 3) n.insert(i - 3, ",");
    return n;
}

}  // namespace

ItList it_list(const ItRecording& r, const ItTrace& t, const ItSteps& s, const std::function<std::string(u32 path, u32 line)>& source, const std::vector<std::string>& head) {
    ItList out;
    auto add = [&](std::string_view text, u8 style) {
        if (text.empty()) return;
        if (out.style.empty() ? style != 0 : out.style.back() != style) out.off.push_back(static_cast<u32>(out.text.size())), out.style.push_back(style);
        out.text += text;
    };
    auto end = [&](i64 step) {
        add("\n", 0);
        out.steps.push_back(step);
    };
    // Instructions run before it, how deep, then the row's own.
    auto begin = [&](const ItStep& k, bool counts) {
        char at[24];
        std::snprintf(at, sizeof at, "%9s  ", counts ? counted(k.at).c_str() : "");
        add(at, 4);
        add(std::string(2 * std::min<size_t>(k.depth, kDeep), ' '), 0);
    };
    for (size_t i = 0; i < head.size(); ++i) add(head[i], i ? 4 : 0), end(-1);
    u32 function = 0;
    bool known = false;  // (`function` is the one the row above is in)
    for (size_t i = 0; i < s.steps.size();) {
        const ItStep& k = s.steps[i];
        if (out.steps.size() >= kMost) {
            add(counted(s.steps.size() - i) + " more lines ran: the timeline has them all", 4), end(-1);
            break;
        }
        if (k.mark >= 0) {
            const ItMark& m = t.marks[static_cast<size_t>(k.mark)];
            const bool lost = m.kind == ItMark::kLost || m.kind == ItMark::kOverflow;
            begin(k, true);
            if (lost) out.lost.push_back(static_cast<u32>(out.steps.size()));
            add("\xE2\x94\x80\xE2\x94\x80 " + it_mark_words(m, r), lost ? 5 : 4);
            end(static_cast<i64>(i++));
            known = false;
            continue;
        }
        size_t times = 0, body = 0;
        for (size_t p = 1; p <= std::min(i, kLoop) && !times; ++p)
            if (const size_t n = again(s.steps, i, p); n > 1) times = n, body = p;
        if (times) {
            begin(k, true);
            add("\xE2\x8B\xAE  " + (body == 1 ? std::string("the line above") : "the " + std::to_string(body) + " lines above") + ", " + counted(times) + " times more", 4);
            end(static_cast<i64>(i));
            i += times * body;
            known = false;
            continue;
        }
        if (k.enters || !known || k.function != function) {
            begin(k, false);
            add(k.function ? s.names[k.function] : "(no function known)", 3);
            const std::string& path = s.names[k.path];
            if (!path.empty()) add("  " + path.substr(path.find_last_of('/') + 1), 4);
            end(static_cast<i64>(i));
            function = k.function, known = true;
        }
        begin(k, true);
        if (k.line) {
            char n[16];
            std::snprintf(n, sizeof n, "%5u  ", k.line);
            add(n, 4);
            std::string text = source(k.path, k.line);
            text.erase(0, std::min(text.find_first_not_of(" \t"), text.size()));
            while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) text.pop_back();
            add(text, 0);
        } else {
            add("       " + it_hex(k.pc) + ", of no line known: " + counted(k.count) + (k.count == 1 ? " instruction" : " instructions"), 4);
        }
        end(static_cast<i64>(i++));
    }
    if (!out.text.empty()) out.text.pop_back();
    return out;
}

}  // namespace blit
