// Cards read from notes, their history, and the day's review (notecards.hpp).
#include "notecards.hpp"

#include <algorithm>
#include <set>
#include <tuple>

#include "notemd.hpp"
#include "notesdb.hpp"
#include "notetasks.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kId = "id:";
constexpr size_t kLongestId = 32;

bool space(char c) { return c == ' ' || c == '\t'; }

std::string_view id_of(std::string_view word) {
    if (!word.starts_with(kId)) return {};
    word.remove_prefix(kId.size());
    const bool fits = !word.empty() && word.size() <= kLongestId && std::ranges::all_of(word, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; });
    return fits ? word : std::string_view();
}

// A line's first bytes that are a list's mark and what is after it ("- ", "12. "), 0 none.
size_t bullet(std::string_view s) {
    size_t n = 0;
    if (!s.empty() && (s[0] == '-' || s[0] == '*' || s[0] == '+')) n = 1;
    else {
        while (n < s.size() && n < 9 && s[n] >= '0' && s[n] <= '9') ++n;
        if (n == 0 || n >= s.size() || (s[n] != '.' && s[n] != ')')) return 0;
        ++n;
    }
    if (n >= s.size() || !space(s[n])) return 0;
    while (n < s.size() && space(s[n])) ++n;
    return n;
}

struct Reader {
    std::string_view text;
    const Note& note;
    struct Line {
        u32 from = 0, to = 0;  // (without its end)
        bool block = false;    // of a cell, or of math on lines of its own
        bool heading = false;
    };
    std::vector<Line> lines;

    Reader(std::string_view t, const Note& n) : text(t), note(n) {
        for (size_t at = 0; at <= text.size();) {
            size_t nl = text.find('\n', at);
            if (nl == std::string_view::npos) nl = text.size();
            lines.push_back({static_cast<u32>(at), static_cast<u32>(nl > at && text[nl - 1] == '\r' ? nl - 1 : nl)});
            at = nl + 1;
        }
        const auto block = [&](u32 from, u32 to) {
            for (u32 k = from; k < std::min<size_t>(to, lines.size()); ++k) lines[k].block = true;
        };
        for (const NoteCell& c : note.cells) block(c.line, c.end);
        for (const NoteMath& m : note.math)
            if (m.block) block(m.line, m.line + static_cast<u32>(std::ranges::count(text.substr(m.from, m.to - m.from), '\n')) + 1);
        for (const NoteHeading& h : note.headings)
            if (h.line < lines.size()) lines[h.line].heading = true;
    }

    std::string_view of(size_t k) const { return text.substr(lines[k].from, lines[k].to - lines[k].from); }

    // Where a line that starts with "Q:" (or "A:"), in a list or not, goes on after it; *base: the bytes before it.
    bool starts(size_t k, char letter, size_t* rest, size_t* base, bool* listed) const {
        if (lines[k].block || lines[k].heading || k < note.front.lines) return false;
        const std::string_view s = of(k);
        size_t at = 0;
        while (at < s.size() && space(s[at])) ++at;
        const size_t mark = bullet(s.substr(at));
        *listed = mark != 0;
        at += mark;
        if (at + 2 > s.size() || s[at] != letter || s[at + 1] != ':' || (at + 2 < s.size() && !space(s[at + 2]))) return false;
        const u32 byte = lines[k].from + static_cast<u32>(at);
        if (std::ranges::any_of(note.verbatim, [&](const auto& v) { return byte >= v.first && byte < v.second; })) return false;
        *base = at;
        *rest = at + 2;
        return true;
    }
    bool starts(size_t k) const {
        size_t rest = 0, base = 0;
        bool listed = false;
        return starts(k, 'Q', &rest, &base, &listed) || starts(k, 'A', &rest, &base, &listed);
    }

    // What is said from line k on, `first` of it: to the first empty line
    // after something is said that is not in a block, nor above one. k: the line after it.
    std::string body(size_t& k, std::string_view first, size_t base, bool listed) const {
        std::string out(str_trim(first));
        for (++k; k < lines.size(); ++k) {
            std::string_view s = of(k);
            if (lines[k].block) {  // (all of it)
                const bool cell = !str_trim(s).empty();
                add(&out, s, base);
                if (const NoteCell* c = cell ? cell_from(k) : nullptr; c && !c->closed) {  // (it would take in what is put after it)
                    for (++k; k < c->end && k < lines.size(); ++k) add(&out, of(k), base);
                    const std::string_view fence = str_trim(s);
                    out += "\n" + std::string(fence.substr(0, std::min(fence.find_first_not_of(fence[0]), fence.size())));
                    return out;
                }
                continue;
            }
            if (str_trim(s).empty()) {
                if (out.empty()) continue;
                size_t next = k;  // (code or a formula under it is still its)
                while (next < lines.size() && !lines[next].block && str_trim(of(next)).empty()) ++next;
                if (next >= lines.size() || !lines[next].block || (listed && indented(of(next)) < base)) break;
                out += '\n';
                k = next - 1;
                continue;
            }
            if (lines[k].heading || starts(k)) break;
            const size_t in = indented(s);
            if (listed && in < base && bullet(s.substr(in))) break;  // (the list's next item)
            add(&out, s, base);
        }
        while (!out.empty() && (out.back() == '\n' || space(out.back()))) out.pop_back();
        return out;
    }
    static size_t indented(std::string_view s) {
        size_t in = 0;
        while (in < s.size() && space(s[in])) ++in;
        return in;
    }
    const NoteCell* cell_from(size_t k) const {
        const auto it = std::ranges::find_if(note.cells, [&](const NoteCell& c) { return c.line == k; });
        return it == note.cells.end() ? nullptr : &*it;
    }
    static void add(std::string* out, std::string_view s, size_t base) {
        size_t in = 0;
        while (in < s.size() && in < base && space(s[in])) ++in;
        if (!out->empty()) *out += '\n';
        *out += s.substr(in);
    }

    // The id in a question's first line, taken out of `first`, or where it is to go.
    void id(NoteCard* c, std::string_view* first, u32 at) const {
        const std::string_view said = str_trim(*first);
        const u32 from = said.empty() ? at : static_cast<u32>(said.data() - text.data());
        const std::string_view word = said.substr(0, std::min(said.find_first_of(" \t"), said.size())), last = said.substr(said.find_last_of(" \t") == std::string_view::npos ? 0 : said.find_last_of(" \t") + 1);
        if (!id_of(word).empty()) {
            c->id = id_of(word);
            c->id_from = from, c->id_to = from + static_cast<u32>(word.size());
            *first = said.substr(word.size());
            return;
        }
        if (!id_of(last).empty()) {
            c->id = id_of(last);
            c->id_to = from + static_cast<u32>(said.size()), c->id_from = c->id_to - static_cast<u32>(last.size());
            *first = said.substr(0, said.size() - last.size());
            return;
        }
        // (At the line's end, unless that is in the middle of something that goes on in the next.)
        u32 to = from + static_cast<u32>(said.size());
        const auto within = [&](u32 a, u32 b) { return a < to && to < b; };
        if (std::ranges::any_of(note.verbatim, [&](const auto& v) { return within(v.first, v.second); }) || std::ranges::any_of(note.math, [&](const NoteMath& m) { return within(m.from, m.to); }) ||
            std::ranges::any_of(note.links, [&](const NoteLink& l) { return within(l.from, l.to); }))
            to = at;
        c->id_from = c->id_to = to;
    }
};

std::string plain(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (std::string_view("\\`*_{}[]<>#|$~=!@^").contains(c)) out += '\\';
        out += c;
    }
    return out;
}

std::string counted(u64 n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

}  // namespace

std::vector<NoteCard> note_cards(std::string_view text) { return text.contains("Q:") ? note_cards(text, note_read(text)) : std::vector<NoteCard>(); }

std::vector<NoteCard> note_cards(std::string_view text, const Note& note) {
    std::vector<NoteCard> out;
    if (!text.contains("Q:")) return out;
    const Reader r(text, note);
    for (size_t k = 0; k < r.lines.size();) {
        size_t rest = 0, base = 0;
        bool listed = false;
        if (!r.starts(k, 'Q', &rest, &base, &listed)) {
            ++k;
            continue;
        }
        NoteCard c;
        c.line = static_cast<u32>(k);
        for (const NoteHeading& h : note.headings)
            if (h.line < k) c.heading = h.text;
        std::string_view first = r.of(k).substr(rest);
        r.id(&c, &first, r.lines[k].from + static_cast<u32>(rest));
        c.question = r.body(k, first, base, listed);
        const bool item = listed;
        while (k < r.lines.size() && !r.lines[k].block && str_trim(r.of(k)).empty()) ++k;
        if (k >= r.lines.size() || !r.starts(k, 'A', &rest, &base, &listed)) continue;
        c.answer = r.body(k, r.of(k).substr(rest), base, item || listed);
        if (!c.question.empty() && !c.answer.empty()) out.push_back(std::move(c));
    }
    return out;
}

std::optional<NoteCard> note_card_find(std::string_view text, const NoteCard& was) {
    std::vector<NoteCard> all = note_cards(text);
    const auto nearest = [&](auto fits) -> NoteCard* {
        NoteCard* best = nullptr;
        const auto away = [&](const NoteCard& c) { return c.line > was.line ? c.line - was.line : was.line - c.line; };
        for (NoteCard& c : all)
            if (fits(c) && (!best || away(c) < away(*best))) best = &c;
        return best;
    };
    NoteCard* c = was.id.empty() ? nullptr : nearest([&](const NoteCard& i) { return i.id == was.id; });
    if (!c) c = nearest([&](const NoteCard& i) { return i.question == was.question && i.answer == was.answer; });
    if (!c) c = nearest([&](const NoteCard& i) { return i.question == was.question; });
    if (!c) c = nearest([&](const NoteCard& i) { return i.answer == was.answer; });
    if (!c) c = nearest([&](const NoteCard& i) { return i.line == was.line; });
    return c ? std::optional(std::move(*c)) : std::nullopt;
}

std::string note_card_id_put(std::string_view text, const NoteCard& card, std::string_view id) {
    std::string out(kId);
    out += id;
    if (card.id_from < card.id_to) return out;
    if (card.id_from && !space(text[card.id_from - 1])) out.insert(0, " ");
    if (card.id_from < text.size() && !space(text[card.id_from]) && text[card.id_from] != '\n' && text[card.id_from] != '\r') out += ' ';
    return out;
}

std::string note_card_id(u64 random) {
    constexpr std::string_view kFrom = "abcdefghjkmnpqrstuvwxyz23456789";  // (none that looks like another)
    std::string out;
    for (int i = 0; i < 6; ++i, random /= kFrom.size()) out += kFrom[random % kFrom.size()];
    return out;
}

void note_cards_own(std::vector<NoteCardIn>* cards) {
    std::set<std::string> taken;
    for (NoteCardIn& c : *cards)
        if (!c.card.id.empty() && !taken.insert(c.card.id).second) c.card.id.clear();
}

// ---------------------------------------------------------------- history

std::string card_review_line(const CardReview& r) { return card_time_text(r.at) + " " + r.id + " " + card_grade_name(r.grade) + "\n"; }

std::vector<CardReview> card_reviews(std::string_view log) {
    constexpr size_t kTime = 19;
    std::vector<CardReview> out;
    while (!log.empty()) {
        const size_t nl = log.find('\n');
        const std::string_view line = str_trim(log.substr(0, nl));
        log = nl == std::string_view::npos ? std::string_view() : log.substr(nl + 1);
        CardReview r;
        const size_t gap = line.rfind(' ');
        if (line.size() < kTime + 4 || gap <= kTime || !card_time_read(line.substr(0, kTime), &r.at) || line[kTime] != ' ') continue;
        const std::string_view id = line.substr(kTime + 1, gap - kTime - 1), grade = line.substr(gap + 1);
        if (id_of(std::string(kId) + std::string(id)).empty()) continue;
        r.id = id;
        for (const CardGrade g : {CardGrade::kAgain, CardGrade::kHard, CardGrade::kGood, CardGrade::kEasy})
            if (grade == card_grade_name(g)) {
                r.grade = g;
                out.push_back(r);
            }
    }
    // (One that is there twice: the file was put together from two that both had it.)
    const auto key = [](const CardReview& r) { return std::tie(r.at, r.id, r.grade); };
    std::ranges::sort(out, [&](const CardReview& a, const CardReview& b) { return key(a) < key(b); });
    const auto twice = std::ranges::unique(out, [&](const CardReview& a, const CardReview& b) { return key(a) == key(b); });
    out.erase(twice.begin(), twice.end());
    return out;
}

void CardHistory::add(const CardReview& r) {
    Of& c = cards[r.id];
    if (c.state.step == CardState::kNew) c.first = r.at;
    c.state = card_graded(c.state, r.grade, r.at);
}

u32 CardHistory::new_on(CardTime day) const {
    return static_cast<u32>(std::ranges::count_if(cards, [&](const auto& c) { return card_day_of(c.second.first) == card_day_of(day); }));
}

CardHistory card_history(std::string_view log) {
    CardHistory out;
    for (const CardReview& r : card_reviews(log)) out.add(r);
    return out;
}

std::optional<std::string> card_log_without(std::string_view log, const CardReview& r) {
    const std::string line = card_review_line(r);
    for (size_t at = log.rfind(line); at != std::string_view::npos; at = at ? log.rfind(line, at - 1) : std::string_view::npos)
        if (at == 0 || log[at - 1] == '\n') return std::string(log.substr(0, at)) + std::string(log.substr(at + line.size()));
    return std::nullopt;
}

// ---------------------------------------------------------------- review

CardDay card_day(const std::vector<NoteCardIn>& cards, const CardHistory& history, CardTime now, u32 room) {
    CardDay out;
    const i64 today = card_day_of(now);
    const u32 begun = history.new_on(now);
    room = room > begun ? room - begun : 0;
    std::optional<size_t> fresh, early;
    // (What comes first: 0 being learned and its time has come, 1 due.)
    std::tuple<int, i64, size_t> best;
    CardTime soonest = 0;
    const auto later = [&](i64 day) {
        if (!out.next || day * kCardDay < out.next) out.next = day * kCardDay, out.then = 0;
        if (day * kCardDay == out.next) ++out.then;
    };
    for (size_t i = 0; i < cards.size(); ++i) {
        const auto it = cards[i].card.id.empty() ? history.cards.end() : history.cards.find(cards[i].card.id);
        if (it == history.cards.end()) {
            if (out.fresh < room) {
                ++out.fresh;
                if (!fresh) fresh = i;
            } else {
                ++out.waiting;
            }
            continue;
        }
        const CardState& c = it->second.state;
        if (c.learning() && c.due > now) {
            ++out.due;
            if (!early || c.due < soonest) early = i, soonest = c.due;
            continue;
        }
        if (!c.learning() && card_day_of(c.due) > today) {
            later(card_day_of(c.due));
            continue;
        }
        ++out.due;
        const std::tuple<int, i64, size_t> at{c.learning() ? 0 : 1, c.learning() ? c.due : card_day_of(c.due), i};
        if (!out.card || at < best) best = at, out.card = i;
    }
    if (!out.card) out.card = fresh ? fresh : early;
    return out;
}

std::string card_page(const CardPage& p) {
    std::string out = "**" + plain(p.note) + "**";
    if (!p.card->heading.empty() && p.card->heading != p.note) out += " \xE2\x80\xBA " + plain(p.card->heading);
    out += " \xC2\xB7 " + std::to_string(p.due) + " due" + (p.fresh ? ", " + std::to_string(p.fresh) + " new" : "") + "\n\n---\n\n" + p.card->question + "\n\n---\n\n";
    if (!p.shown) return out + "`Space` shows the answer\n";
    out += p.card->answer + "\n\n---\n\n";
    for (const CardGrade g : {CardGrade::kAgain, CardGrade::kHard, CardGrade::kGood, CardGrade::kEasy}) {
        std::string one = "`" + std::to_string(static_cast<int>(g)) + "` " + card_grade_name(g) + ", " + card_wait_text(card_graded(p.state, g, p.now).due - p.now);
        one[4] = static_cast<char>(one[4] - 'a' + 'A');
        // (Each kept whole where the row is broken: spaces no line ends at.)
        for (const char c : one) out += c == ' ' ? std::string("\xC2\xA0") : std::string(1, c);
        out += g == CardGrade::kEasy ? "\n" : "\xC2\xA0\xC2\xB7 ";
    }
    return out;
}

std::string card_page_done(const CardDay& day, size_t all, u32 done, CardTime now) {
    if (!all)
        return "**No cards yet**\n\nIn any note, a line that starts with `Q:` and the one after it with `A:` are one:\n\n"
               "```markdown\nQ: What does a parser make of tokens?\nA: A tree.\n```\n";
    std::string out = "**Done for today**\n\n";
    if (done) out += counted(done, "review") + ".";
    if (day.next) {
        const i64 days = card_day_of(day.next) - card_day_of(now);
        const std::string today = card_time_text(now).substr(0, 10), then = card_time_text(day.next).substr(0, 10);
        out += std::string(done ? " " : "") + "Next: " + counted(day.then, "card") + (days == 1 ? " tomorrow." : " on " + note_day_text(then, today) + ".");
    }
    if (day.waiting) out += "\n\n" + counted(day.waiting, "new card") + (day.waiting == 1 ? " waits" : " wait") + " for another day. `n` goes on with " + (day.waiting == 1 ? "it" : "them") + " now.";
    return out + "\n";
}

}  // namespace blit
