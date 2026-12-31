#include "mpioutput.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>

#include "strutil.hpp"
#include "viewtext.hpp"

namespace blit {

namespace {

constexpr size_t kMostLines = 200'000;
constexpr const char* kBar = " \xE2\x94\x82 ";
constexpr const char* kDot = " \xC2\xB7 ";

struct Label {
    size_t end = 0;  // where the rank's text starts
    int rank = -1;
    std::optional<bool> error;  // (where it says which output)
    bool sure = false;          // no program's text looks so: one inside a line is one too
};

bool number(std::string_view s, size_t* at, int* n) {
    const size_t from = *at;
    long v = 0;
    while (*at < s.size() && s[*at] >= '0' && s[*at] <= '9' && *at - from < 8) v = v * 10 + (s[(*at)++] - '0');
    *n = static_cast<int>(v);
    return *at > from;
}

bool take(std::string_view s, size_t* at, std::string_view word) {
    if (s.substr(*at, word.size()) != word) return false;
    *at += word.size();
    return true;
}

// The label at a place of a line, in each way launchers write them.
std::optional<Label> label_at(std::string_view s, size_t at) {
    Label l;
    size_t i = at;
    // MPICH's, as blit asks for it: <blit:3>text
    if (take(s, &i, "<blit:") && number(s, &i, &l.rank) && take(s, &i, ">")) return l.end = i, l.sure = true, l;
    // Open MPI's: [1,3]<stdout>:text, [1,3]<stdout>: text (5), [1,3][node:pid]<stderr>: text, [3]<stdout>: text
    i = at;
    int n = 0;
    if (!take(s, &i, "[") || !number(s, &i, &n)) return {};
    l.rank = n;
    if (take(s, &i, ",") && !number(s, &i, &l.rank)) return {};
    if (!take(s, &i, "]")) return {};
    size_t out = i;
    if (s.substr(out, 1) == "[") {
        const size_t shut = s.find(']', out);
        if (shut != std::string_view::npos) out = shut + 1;
    }
    for (const auto& [word, error] : {std::pair{std::string_view("<stdout>:"), false}, {std::string_view("<stderr>:"), true}}) {
        size_t j = out;
        if (!take(s, &j, word)) continue;
        (void)take(s, &j, " ");
        return l.end = j, l.error = error, l.sure = true, l;
    }
    // MPICH's own, [3] text: only at the start of a line.
    if (at == 0 && l.rank == n && s.find(',') > i && (i == s.size() || take(s, &i, " "))) return l.end = i, l;
    return {};
}

// Slurm's, at the start of a line: "3: text", " 3: text".
std::optional<Label> slurm_label(std::string_view s) {
    Label l;
    size_t i = 0;
    while (i < s.size() && s[i] == ' ') ++i;
    if (!number(s, &i, &l.rank) || !take(s, &i, ":") || (i < s.size() && !take(s, &i, " "))) return {};
    l.end = i;
    return l;
}

std::optional<Label> label_of(std::string_view line) {
    if (const auto l = label_at(line, 0)) return l;
    return slurm_label(line);
}

}  // namespace

bool mpi_labelled(std::string_view text) {
    size_t lines = 0, labelled = 0, sure = 0;
    for (const std::string_view l : str_split(text, '\n')) {
        if (str_trim(l).empty()) continue;
        ++lines;
        if (const auto at = label_of(l)) ++labelled, sure += at->sure;
        if (lines == 2000) break;
    }
    return sure > 0 || (labelled > 0 && labelled * 2 >= lines);
}

void MpiOutput::clear() { *this = {}; }

std::vector<int> MpiOutput::ranks() const {
    std::vector<int> out;
    for (const auto& [rank, n] : of_)
        if (rank >= 0) out.push_back(rank);
    return out;
}

void MpiOutput::piece(int rank, bool error, std::string_view text, bool ended) {
    ++count_;
    const auto key = std::pair{rank, error};
    if (const auto it = open_.find(key); it != open_.end()) {
        lines_[it->second].text += text;
        if (ended) open_.erase(it);
        return;
    }
    if (!ended) open_[key] = lines_.size();
    lines_.push_back({rank, error, std::string(text)});
    ++of_[rank];
    if (lines_.size() < kMostLines + kMostLines / 8) return;
    const size_t gone = lines_.size() - kMostLines;
    lines_.erase(lines_.begin(), lines_.begin() + static_cast<std::ptrdiff_t>(gone));
    dropped_ += gone;
    std::erase_if(open_, [&](const auto& o) { return o.second < gone; });
    for (auto& [k, at] : open_) at -= gone;
}

void MpiOutput::add(std::string_view line, bool error) {
    auto l = label_of(line);
    if (!l) return piece(-1, error, line, true);
    // (A rank's piece may stop inside a line, and another's label follow it there.)
    while (true) {
        const size_t from = l->end;
        std::optional<Label> next;
        size_t at = from;
        if (l->sure)
            for (; at < line.size() && !next; ++at)
                if (line[at] == '[' || line[at] == '<') next = label_at(line, at);
        const bool more = next && next->sure;
        piece(l->rank, l->error.value_or(error), line.substr(from, more ? at - 1 - from : std::string_view::npos), !more);
        if (!more) return;
        l = next;
    }
}

bool MpiFilter::takes(const MpiLine& l) const {
    if (!ranks.empty() && std::ranges::none_of(ranks, [&](const auto& r) { return l.rank >= r.first && l.rank <= r.second; })) return false;
    return rest.pass([&](const FilterTest& t) {
        if (t.op == FilterTest::kText || t.name != "rank") return filter_line_holds(t, l.text);
        return l.rank < 0 ? t.holds_without() : t.holds(std::to_string(l.rank));
    });
}

bool mpi_filter(std::string_view typed, MpiFilter* out, std::string* why) {
    MpiFilter f;
    std::string_view s = str_trim(typed);
    if (s.starts_with("rank ") || s.starts_with("ranks "))  // ("rank = 3" is the rest's)
        if (const std::string_view n = str_trim(s.substr(s.find(' '))); !n.empty() && n[0] >= '0' && n[0] <= '9') s = n;
    // (The ranks: digits, commas, dashes, and blanks after a comma.)
    size_t i = 0;
    std::vector<std::pair<int, int>> got;
    while (true) {
        size_t j = i;
        while (j < s.size() && s[j] == ' ' && !got.empty()) ++j;
        int a = 0, b = 0;
        if (!number(s, &j, &a)) break;
        b = a;
        if (j < s.size() && s[j] == '-') {
            ++j;
            if (!number(s, &j, &b)) b = 1 << 30;  // ("5-": from there on)
        }
        got.emplace_back(std::min(a, b), std::max(a, b));
        i = j;
        if (i < s.size() && s[i] == ',') ++i;
        else break;
    }
    if (i == s.size() || (i && (s[i] == ' ' || s[i] == ','))) f.ranks = std::move(got);
    else i = 0;
    f.text = str_trim(s.substr(i));
    FilterNames any;
    if (!FieldFilter::read(f.text, any, &f.rest, why)) return false;
    return *out = std::move(f), true;
}

std::string mpi_filter_words(const MpiFilter& f) {
    std::string s;
    for (const auto& [a, b] : f.ranks) s += (s.empty() ? "" : ", ") + std::to_string(a) + (b == a ? std::string() : b >= 1 << 30 ? std::string(" and up") : "-" + std::to_string(b));
    if (!s.empty()) s = (f.ranks.size() == 1 && f.ranks[0].first == f.ranks[0].second ? "rank " : "ranks ") + s;
    if (!f.text.empty()) s += (s.empty() ? "lines with \"" : ", lines with \"") + f.text + "\"";
    return s;
}

std::string mpi_filter_typed(const MpiFilter& f) {
    std::string s;
    for (const auto& [a, b] : f.ranks) s += (s.empty() ? "" : ",") + std::to_string(a) + (b == a ? std::string() : b >= 1 << 30 ? std::string("-") : "-" + std::to_string(b));
    return s + (s.empty() || f.text.empty() ? "" : " ") + f.text;
}

std::string mpi_ranks_words(std::vector<int> ranks) {
    std::ranges::sort(ranks);
    std::string s;
    for (size_t i = 0; i < ranks.size();) {
        size_t j = i;
        while (j + 1 < ranks.size() && ranks[j + 1] == ranks[j] + 1) ++j;
        s += (s.empty() ? "" : ", ") + std::to_string(ranks[i]);
        if (j > i) s += (j == i + 1 ? ", " : "-") + std::to_string(ranks[j]);
        i = j + 1;
    }
    return s;
}

void mpi_output_text(ViewText* t, std::vector<int>* line_rank, const MpiOutput& out, const MpiOutputShown& shown) {
    line_rank->clear();
    const auto end = [&](int rank = -1) { t->end(), line_rank->push_back(rank); };
    std::vector<const MpiLine*> kept;
    for (const MpiLine& l : out.lines())
        if (shown.filter.takes(l)) kept.push_back(&l);
    t->put(shown.heading, 3);
    end();
    const std::vector<int> ranks = out.ranks();
    t->put(ranks.empty() ? "No rank has printed anything yet" : (ranks.size() == 1 ? "Rank " : "Ranks ") + mpi_ranks_words(ranks), 4);
    if (shown.filter.any()) t->put(kDot, 4), t->put("only " + mpi_filter_words(shown.filter)), t->put(" (" + std::to_string(kept.size()) + " of " + std::to_string(out.lines().size()) + " lines)", 4);
    if (out.dropped()) t->put(kDot + std::to_string(out.dropped()) + " older lines let go of", 4);
    end();
    if (!shown.hints.empty()) t->put(shown.hints, 4), end();
    end();
    const size_t wide = std::to_string(ranks.empty() ? 0 : ranks.back()).size();
    if (!shown.by_rank) {
        for (const MpiLine* l : kept) {
            t->right(l->rank < 0 ? std::string() : std::to_string(l->rank), wide, 4);
            t->put(kBar, 4);
            t->put(l->text, l->error && l->rank >= 0 ? 5 : l->rank < 0 ? 4 : 0);
            end(l->rank);
        }
        return;
    }
    // (Each rank's lines; those with the very same, in one part.)
    std::map<int, std::vector<const MpiLine*>> of;
    for (const MpiLine* l : kept) of[l->rank].push_back(l);
    std::vector<std::pair<std::vector<int>, const std::vector<const MpiLine*>*>> parts;
    std::map<std::string, size_t> same;
    for (const auto& [rank, lines] : of) {
        std::string key(rank < 0 ? "-" : "");
        for (const MpiLine* l : lines) key += (l->error ? "!" : " ") + l->text + "\n";
        const auto [it, fresh] = same.emplace(std::move(key), parts.size());
        if (fresh) parts.push_back({{rank}, &lines});
        else parts[it->second].first.push_back(rank);
    }
    std::ranges::stable_sort(parts, [](const auto& a, const auto& b) { return (a.first[0] < 0) < (b.first[0] < 0); });
    for (const auto& [who, lines] : parts) {
        t->put(who[0] < 0 ? std::string("The launcher") : (who.size() == 1 ? "Rank " : "Ranks ") + mpi_ranks_words(who), 3);
        t->put(kDot + std::to_string(lines->size()) + (lines->size() == 1 ? " line" : " lines") + (who.size() > 1 ? ", the same from each" : ""), 4);
        end(who[0]);
        for (const MpiLine* l : *lines) {
            t->put("  ");
            t->put(l->text, l->error && l->rank >= 0 ? 5 : 0);
            end(who[0]);
        }
        end();
    }
}

}  // namespace blit
