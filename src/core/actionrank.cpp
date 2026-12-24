// The likeliest action first (actionrank.hpp).
#include "actionrank.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numeric>

namespace blit {

namespace {

constexpr const char* kDot = " \xC2\xB7 ";
constexpr const char* kSome = "\xE2\x80\xA6";

void add(std::string* out, std::string_view more) {
    if (more.empty()) return;
    if (!out->empty()) *out += kDot;
    *out += more;
}

bool is_alnum(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }

// Whether a word is a name or a number, not a word of the sentence.
bool particular(std::string_view w) {
    while (!w.empty() && (w.back() == '.' || w.back() == ',' || w.back() == ':' || w.back() == ')')) w.remove_suffix(1);
    while (!w.empty() && w.front() == '(') w.remove_prefix(1);
    if (w.empty() || w.front() == '#') return false;  // (#include is the fix's own word)
    for (size_t i = 0; i < w.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(w[i]);
        if (std::isdigit(c) || std::string_view("_./\\():").contains(w[i])) return true;
        if (i && std::isupper(c) && std::islower(static_cast<unsigned char>(w[i - 1]))) return true;
    }
    return false;
}

}  // namespace

std::vector<ActionPlace> action_places(std::span<const ActionSeen> actions, const CommandUses& uses, const ActionCounts& counts) {
    std::vector<const CommandUse*> use(actions.size());
    i64 latest = 0;  // (the last time any of them was run: what "long ago" is measured from)
    std::vector<size_t> lately;
    for (size_t i = 0; i < actions.size(); ++i) {
        const CommandUse* u = uses.find(actions[i].key);
        if (!u || u->runs < counts.from) continue;
        use[i] = u;
        latest = std::max(latest, u->last);
        if (counts.lately && u->picked) lately.push_back(i);
    }
    std::ranges::stable_sort(lately, [&](size_t a, size_t b) { return use[a]->picked > use[b]->picked; });
    if (lately.size() > kCommandsLately) lately.resize(kCommandsLately);
    std::vector<ActionPlace> out(actions.size());
    for (size_t i = 0; i < actions.size(); ++i) {
        const ActionSeen& a = actions[i];
        ActionPlace& p = out[i];
        if (a.careful) {
            p.points = std::min(a.fit, 0.0);
            p.why = "it can lose something, so it never moves up";
            continue;
        }
        p.points = a.fit;
        add(&p.why, a.because);
        if (const CommandUse* u = use[i]) {
            p.points += std::log2(1 + command_use_score(*u, latest));
            if (const auto at = std::ranges::find(lately, i); at != lately.end()) {
                const auto place = at - lately.begin();
                p.points += 3 - 0.5 * static_cast<double>(place);
                add(&p.why, place ? "picked lately" : "the last you picked");
            }
            add(&p.why, u->runs == 1 ? "used once" : "used " + std::to_string(u->runs) + " times");
        }
        if (p.why.empty()) p.why = "in blit's own order";
    }
    return out;
}

std::vector<size_t> action_order(std::span<const ActionPlace> places) {
    std::vector<size_t> order(places.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::ranges::stable_sort(order, [&](size_t a, size_t b) { return places[a].points > places[b].points; });
    return order;
}

std::vector<size_t> action_order(std::span<const ActionPlace> places, std::span<const size_t> group) {
    std::vector<double> best;
    std::vector<bool> any;
    for (size_t i = 0; i < places.size(); ++i) {
        const size_t g = group[i];
        if (g >= best.size()) best.resize(g + 1), any.resize(g + 1);
        best[g] = any[g] ? std::max(best[g], places[i].points) : places[i].points;
        any[g] = true;
    }
    std::vector<size_t> order(places.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::ranges::stable_sort(order, [&](size_t a, size_t b) {
        const size_t ga = group[a], gb = group[b];
        if (ga != gb) return best[ga] != best[gb] ? best[ga] > best[gb] : ga < gb;
        return places[a].points > places[b].points;
    });
    return order;
}

bool action_loses(std::string_view label) { return command_careful(label) && !label.contains(" or "); }

std::string fix_shape(std::string_view title) {
    static constexpr std::pair<std::string_view, std::string_view> kQuotes[] = {
        {"'", "'"}, {"\"", "\""}, {"`", "`"}, {"<", ">"}, {"\xE2\x80\x98", "\xE2\x80\x99"}, {"\xE2\x80\x9C", "\xE2\x80\x9D"}};
    std::string out;
    for (size_t i = 0; i < title.size();) {
        const bool starts = i == 0 || !is_alnum(title[i - 1]);
        bool quoted = false;
        if (starts)
            for (const auto& [open, close] : kQuotes) {
                if (!title.substr(i).starts_with(open)) continue;
                const size_t end = title.find(close, i + open.size());
                if (end == std::string_view::npos) continue;
                out += kSome;
                i = end + close.size();
                quoted = true;
                break;
            }
        if (quoted) continue;
        if (title[i] == ' ' || !starts) {
            out += title[i++];
            continue;
        }
        // A word, up to the next space or quote.
        size_t end = i;
        while (end < title.size() && !std::string_view(" '\"`<").contains(title[end])) ++end;
        end = std::max(end, i + 1);
        const std::string_view word = title.substr(i, end - i);
        if (particular(word)) out += kSome;
        else out += word;
        i = end;
    }
    return out;
}

}  // namespace blit
