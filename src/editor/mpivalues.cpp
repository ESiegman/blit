#include "mpivalues.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include "mpioutput.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

namespace blit {

namespace {

constexpr const char* kDot = " \xC2\xB7 ";
constexpr size_t kMostPlaces = 200;  // listed in the tab
constexpr size_t kBar = 24;

size_t cells(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

std::string ranks_words(const std::vector<int>& ranks) { return (ranks.size() == 1 ? "rank " : "ranks ") + mpi_ranks_words(ranks); }
std::string words_of(const std::vector<RankValue>& of, const std::vector<size_t>& who) {
    std::vector<int> ranks;
    std::string others;
    for (const size_t i : who)
        if (of[i].rank >= 0) ranks.push_back(of[i].rank);
        else others += (others.empty() ? "" : ", ") + of[i].name;
    if (ranks.empty()) return others;
    return ranks_words(ranks) + (others.empty() ? "" : ", " + others);
}

std::string capital(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

// A value that is a number ("3", "-1.5e-3", "nan(0x8000000000000)").
std::optional<double> number_of(std::string_view s) {
    s = str_trim(s);
    if (s.starts_with("-nan") || s.starts_with("nan")) return std::nan("");
    double v = 0;
    const auto [end, e] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (e != std::errc()) return {};
    const std::string_view rest(end, static_cast<size_t>(s.data() + s.size() - end));
    if (rest.empty() || rest.starts_with(" '")) return v;  // (65 'A')
    return {};
}

std::string leaf_value(const DebugValue& v) {
    if (v.pointer) return v.points ? "not null" : "null";
    // (lldb's summary of a struct or an array names its address.)
    return std::string(str_trim(v.value));
}

// The value's places, each with what is there: its leaves, by their paths.
void leaves(const DebugValue& v, const std::string& path, std::vector<std::pair<std::string, std::string>>* out, bool* cut) {
    *cut = *cut || v.cut;
    if (v.kids.empty()) return out->emplace_back(path, leaf_value(v)), void();
    for (const auto& k : v.kids) {
        const std::string_view n = k->name;
        const std::string to = n.starts_with('[') || path.empty() ? path + std::string(n) : v.pointer ? path + "->" + std::string(n) : path + "." + std::string(n);
        leaves(*k, to, out, cut);
    }
}

// Which groups are apart: not the one most ranks have; or, where hardly two
// are alike, a number far from the others' (or none at all).
void mark_odd(ValuePlace* p, size_t answered) {
    if (p->groups.size() < 2) return;
    if (p->groups[0].who.size() * 2 > answered) {
        for (size_t i = 1; i < p->groups.size(); ++i) p->groups[i].odd = true;
        return;
    }
    std::vector<double> all;
    for (const ValueGroup& g : p->groups) {
        const auto v = number_of(g.value);
        if (!v) return;
        if (std::isfinite(*v)) all.insert(all.end(), g.who.size(), *v);
    }
    const auto middle = [](std::vector<double> v) {
        std::ranges::nth_element(v, v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2));
        return v[v.size() / 2];
    };
    double mid = 0, spread = 0;
    if (all.size() >= 4) {
        mid = middle(all);
        for (double& v : all) v = std::abs(v - mid);
        spread = middle(all);
    }
    for (ValueGroup& g : p->groups) {
        const double v = *number_of(g.value);
        g.odd = !std::isfinite(v) ? !all.empty() : spread > 0 && std::abs(v - mid) > 8 * spread;
    }
}

std::string short_number(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

}  // namespace

int rank_of_session(std::string_view name) {
    if (!name.starts_with("rank ")) return -1;
    name.remove_prefix(5);
    int n = -1;
    const auto [end, e] = std::from_chars(name.data(), name.data() + name.size(), n);
    return e == std::errc() && end == name.data() + name.size() ? n : -1;
}

RankCompare ranks_compare(const std::vector<RankValue>& of) {
    RankCompare c;
    std::vector<ValuePlace> places;
    std::map<std::string, size_t> at;
    size_t answered = 0;
    for (size_t i = 0; i < of.size(); ++i) {
        if (!of[i].value) continue;
        ++answered;
        std::vector<std::pair<std::string, std::string>> all;
        leaves(*of[i].value, {}, &all, &c.cut);
        for (auto& [path, value] : all) {
            const auto [it, fresh] = at.emplace(path, places.size());
            if (fresh) places.push_back({path, {}, 0});
            std::vector<ValueGroup>& groups = places[it->second].groups;
            const auto g = std::ranges::find(groups, value, &ValueGroup::value);
            if (g == groups.end()) groups.push_back({std::move(value), {i}});
            else if (g->who.back() != i) g->who.push_back(i);
        }
    }
    std::set<size_t> odd;
    for (ValuePlace& p : places) {
        std::ranges::stable_sort(p.groups, std::greater<>(), [](const ValueGroup& g) { return g.who.size(); });
        size_t have = 0;
        for (const ValueGroup& g : p.groups) have += g.who.size();
        p.lacks = answered - std::min(answered, have);
        mark_odd(&p, answered);
        for (const ValueGroup& g : p.groups)
            if (g.odd) odd.insert(g.who.begin(), g.who.end());
        (p.groups.size() > 1 || p.lacks ? c.differ : c.same).push_back(std::move(p));
    }
    c.odd.assign(odd.begin(), odd.end());
    // (Those with a rank apart first: a part's own place differs on every rank.)
    std::ranges::stable_sort(c.differ, std::greater<>(), [](const ValuePlace& p) { return std::ranges::any_of(p.groups, &ValueGroup::odd); });
    return c;
}

std::string ranks_compare_words(const std::vector<RankValue>& of, const RankCompare& c) {
    std::vector<size_t> have;
    size_t waiting = 0;
    for (size_t i = 0; i < of.size(); ++i)
        if (of[i].value) have.push_back(i);
        else waiting += of[i].asked;
    if (have.empty()) return waiting ? "Asking the ranks\xE2\x80\xA6" : "No rank could say";
    if (c.differ.empty()) return have.size() == 1 ? "Only " + words_of(of, have) + " could say" : "The same on " + words_of(of, have);
    if (!c.odd.empty()) return capital(words_of(of, c.odd)) + (c.odd.size() == 1 ? " differs from the others" : " differ from the others");
    return "Not the same on every rank";
}

void ranks_values_text(ViewText* t, std::vector<int>* line_rank, const std::string& expr, const std::vector<RankValue>& of) {
    line_rank->clear();
    const auto end = [&](size_t who = ~size_t{0}) { t->end(), line_rank->push_back(who == ~size_t{0} ? -1 : static_cast<int>(who)); };
    const RankCompare c = ranks_compare(of);
    t->put(expr, 3), t->put(kDot, 4), t->put(ranks_compare_words(of, c), c.odd.empty() ? 0 : 5), end();

    // Where they are: said once where they are all in one place.
    std::vector<ValueGroup> where;
    for (size_t i = 0; i < of.size(); ++i) {
        if (of[i].function.empty()) continue;
        std::string s = of[i].function + (of[i].line && !of[i].path.empty() ? " at " + std::string(path_base(of[i].path)) + ":" + std::to_string(of[i].line) : std::string());
        const auto g = std::ranges::find(where, s, &ValueGroup::value);
        if (g == where.end()) where.push_back({std::move(s), {i}});
        else g->who.push_back(i);
    }
    std::ranges::stable_sort(where, std::greater<>(), [](const ValueGroup& g) { return g.who.size(); });
    for (const ValueGroup& g : where) t->put(capital(words_of(of, g.who)) + " in " + g.value, 4), end(g.who[0]);
    end();

    const auto groups_of = [&](const ValuePlace& p, const std::string& indent) {
        size_t wide = 0, value = 0;
        double most = 0;
        size_t numbers = 0;
        for (const ValueGroup& g : p.groups) {
            wide = std::max(wide, cells(words_of(of, g.who))), value = std::max(value, cells(g.value));
            if (const auto v = number_of(g.value)) ++numbers, most = std::isfinite(*v) ? std::max(most, std::abs(*v)) : most;
        }
        // (By rank, as a program's parts lie, where each has its own; bars, where they are numbers.)
        std::vector<const ValueGroup*> order;
        for (const ValueGroup& g : p.groups) order.push_back(&g);
        const bool own = p.groups[0].who.size() * 2 <= of.size();
        if (own) std::ranges::stable_sort(order, {}, [](const ValueGroup* g) { return g->who[0]; });
        const bool bars = own && numbers == p.groups.size() && most > 0;
        for (const ValueGroup* g : order) {
            t->put(indent);
            t->left(words_of(of, g->who), wide + 3, 4);
            t->put(g->value, g->odd ? 5 : 0);
            if (bars) {
                const double v = *number_of(g->value);
                t->put(std::string(value - cells(g->value) + 3, ' '));
                if (std::isfinite(v)) {
                    std::string b;
                    for (size_t i = 0; i < static_cast<size_t>(std::lround(std::abs(v) / most * kBar)); ++i) b += "\xE2\x96\x86";
                    t->put(b, g->odd ? 5 : 3);
                }
            }
            end(g->who[0]);
        }
        if (p.lacks) t->put(indent + std::to_string(p.lacks) + (p.lacks == 1 ? " rank has" : " ranks have") + " no such member", 4), end();
        // Numbers: how far apart.
        if (numbers == p.groups.size() && p.groups.size() > 1) {
            double low = 0, high = 0, sum = 0;
            size_t n = 0, at_low = 0, at_high = 0;
            for (const ValueGroup& g : p.groups) {
                const double v = *number_of(g.value);
                if (!std::isfinite(v)) continue;
                if (!n || v < low) low = v, at_low = g.who[0];
                if (!n || v > high) high = v, at_high = g.who[0];
                n += g.who.size(), sum += v * static_cast<double>(g.who.size());
            }
            if (n > 1 && low < high)
                t->put(indent + "smallest " + short_number(low) + " (" + words_of(of, {at_low}) + "), largest " + short_number(high) + " (" + words_of(of, {at_high}) + "), mean " + short_number(sum / static_cast<double>(n)), 4), end();
        }
    };
    const bool whole = c.differ.size() + c.same.size() == 1 && (c.differ.empty() ? c.same : c.differ)[0].path.empty();
    if (whole) {
        groups_of(c.differ.empty() ? c.same[0] : c.differ[0], "");
    } else {
        for (size_t i = 0; i < std::min(c.differ.size(), kMostPlaces); ++i) {
            const std::string& path = c.differ[i].path;
            t->put(path.starts_with('[') ? expr + path : path, 3), end();
            groups_of(c.differ[i], "  ");
        }
        if (c.differ.size() > kMostPlaces) t->put("and " + std::to_string(c.differ.size() - kMostPlaces) + " more that differ", 4), end();
        if (!c.same.empty()) {
            if (!c.differ.empty()) end(), t->put(std::to_string(c.same.size()) + (c.same.size() == 1 ? " member is" : " members are") + " the same on every rank:", 4), end();
            size_t wide = 0;
            for (size_t i = 0; i < std::min(c.same.size(), kMostPlaces); ++i) wide = std::max(wide, std::min<size_t>(40, cells(c.same[i].path)));
            for (size_t i = 0; i < std::min(c.same.size(), kMostPlaces); ++i) t->put("  "), t->left(c.same[i].path, wide + 3, 4), t->put(c.same[i].groups[0].value), end();
            if (c.same.size() > kMostPlaces) t->put("  and " + std::to_string(c.same.size() - kMostPlaces) + " more", 4), end();
        }
    }
    if (c.cut) t->put("Only the first of its elements were read and compared", 4), end();

    // Those that said nothing, and why.
    std::vector<ValueGroup> not_;
    for (size_t i = 0; i < of.size(); ++i) {
        if (of[i].value) continue;
        const std::string why = of[i].asked ? "asked\xE2\x80\xA6" : of[i].why;
        const auto g = std::ranges::find(not_, why, &ValueGroup::value);
        if (g == not_.end()) not_.push_back({why, {i}});
        else g->who.push_back(i);
    }
    if (!not_.empty()) end();
    for (const ValueGroup& g : not_) t->put(capital(words_of(of, g.who)) + ": ", 4), t->put(g.value, 4), end(g.who[0]);
}

}  // namespace blit
