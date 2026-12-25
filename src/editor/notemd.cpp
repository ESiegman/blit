// A note's Markdown read (notemd.hpp): the blocks a line at a time (the
// quotes and list items a line is in, fenced and indented code left out of
// all that follows), then each paragraph's text for its links, tags and
// math. What is code and what is math is decided as the preview decides it
// (markdown.cpp). Every search is one that never looks at the same text
// twice, so that a file made to be slow is not (fuzz/notemd.cpp).
#include "notemd.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>

#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr size_t kMostNest = 16;     // quotes in quotes, and list items in one line, at most
constexpr size_t kMostText = 1000;   // a link's text kept, at most (one in another, in another, would add up)
constexpr size_t kMostTarget = 2048; // a Markdown link's target, at most

bool digit(char c) { return c >= '0' && c <= '9'; }
bool alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool punct(char c) { return std::ispunct(static_cast<unsigned char>(c)) != 0; }

// The columns of space a line starts with (a tab goes to the next fourth).
u32 indent_of(std::string_view s) {
    u32 n = 0;
    for (const char c : s) {
        if (c == ' ') ++n;
        else if (c == '\t') n += 4 - n % 4;
        else break;
    }
    return n;
}

// The quote's marks in front of a line, at most `most` of them: how many,
// and where what follows them starts. `in`: how far in the first may be (3
// columns, and those of the list it is in).
u32 quote_marks(std::string_view s, u32 most, u32 in, size_t* rest) {
    u32 depth = 0;
    size_t at = 0;
    while (depth < most) {
        size_t p = at;
        u32 col = 0;
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) col += s[p] == ' ' ? 1 : 4 - col % 4, ++p;
        if (p >= s.size() || s[p] != '>' || col > in) break;
        at = p + 1;
        if (at < s.size() && s[at] == ' ') ++at;
        ++depth;
        in = 3;
    }
    *rest = at;
    return depth;
}

bool fence_line(std::string_view s, char* mark, size_t* len) {
    s = str_trim(s);
    if (s.size() < 3 || (s[0] != '`' && s[0] != '~')) return false;
    size_t k = 0;
    while (k < s.size() && s[k] == s[0]) ++k;
    if (k < 3 || (s[0] == '`' && s.find('`', k) != kNone)) return false;
    *mark = s[0];
    *len = k;
    return true;
}

// --- , * * *, ___
bool rule_line(std::string_view s) {
    size_t n = 0;
    for (const char c : s) {
        if (c == ' ' || c == '\t') continue;
        if (c != s[0]) return false;
        ++n;
    }
    return n >= 3 && (s[0] == '-' || s[0] == '*' || s[0] == '_');
}

u32 heading_level(std::string_view s) {
    size_t n = 0;
    while (n < s.size() && s[n] == '#') ++n;
    return n >= 1 && n <= 6 && (n == s.size() || s[n] == ' ' || s[n] == '\t') ? static_cast<u32>(n) : 0;
}

// A list item's bullet ("-", "12."): its length, 0 for none.
size_t bullet(std::string_view s) {
    size_t n = 0;
    if (!s.empty() && (s[0] == '-' || s[0] == '*' || s[0] == '+')) {
        n = 1;
    } else {
        while (n < s.size() && n < 9 && digit(s[n])) ++n;
        if (n == 0 || n >= s.size() || (s[n] != '.' && s[n] != ')')) return 0;
        ++n;
    }
    return n == s.size() || s[n] == ' ' || s[n] == '\t' ? n : 0;
}

// `what` (small letters) in s at `from` or after, in either case.
size_t find_any_case(std::string_view s, std::string_view what, size_t from) {
    const auto it = std::search(s.begin() + static_cast<std::ptrdiff_t>(std::min(from, s.size())), s.end(), what.begin(), what.end(),
                                [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == static_cast<unsigned char>(b); });
    return it == s.end() ? kNone : static_cast<size_t>(it - s.begin());
}

// Where the ^id a block's text ends with starts ("... ^sampling", or
// nothing before it); kNone: it ends with none.
size_t block_id(std::string_view s) {
    constexpr size_t kLongest = 100;
    size_t i = s.size();
    while (i > 0 && s.size() - i <= kLongest && (alpha(s[i - 1]) || digit(s[i - 1]) || s[i - 1] == '-' || s[i - 1] == '_' || s[i - 1] == '.')) --i;
    if (i == 0 || i == s.size() || s[i - 1] != '^' || !alpha(s[i]) || s.back() == '.') return kNone;
    --i;
    return i == 0 || std::strchr(" \t\n", s[i - 1]) ? i : kNone;
}

// A table's row as words: its cells, " \xC2\xB7 " between them.
std::string row_words(std::string_view s) {
    std::string out;
    size_t from = 0;
    const auto cell = [&](size_t to) {
        const std::string_view c = str_trim(s.substr(from, to - from));
        if (!c.empty()) (out += out.empty() ? "" : " \xC2\xB7 ") += c;
        from = to + 1;
    };
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == '\\') ++i;
        else if (s[i] == '|') cell(i);
    if (from < s.size()) cell(s.size());
    return out;
}

// What a block says, in one line and no longer than it need be.
std::string one_line(std::string_view s) {
    constexpr size_t kLongest = 1000;
    std::string out;
    for (const char c : s) {
        const bool space = c == ' ' || c == '\t' || c == '\n' || c == '\r';
        if (!space) out += c;
        else if (!out.empty() && out.back() != ' ') out += ' ';
        if (out.size() < kLongest) continue;
        while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) out.pop_back();
        out.pop_back();
        return out + "\xE2\x80\xA6";
    }
    while (out.ends_with(' ')) out.pop_back();
    return out;
}

class Reader {
public:
    // (every: the blocks with no id too.)
    explicit Reader(std::string_view text, bool every = false) : text_(text), every_(every) {}

    Note read() {
        size_t at = text_.starts_with("\xEF\xBB\xBF") ? 3 : 0;
        at = front(at);
        while (at < text_.size()) at = line(at);
        flush();
        if (fence_.on) end_fence(line_, text_.size(), false);
        while (!callouts_.empty()) end_callout();
        blocks_end();
        // (One inside another's text is met before it.)
        std::ranges::stable_sort(note_.links, {}, &NoteLink::from);
        return std::move(note_);
    }

    // The same, but for what its paragraphs say: what each line is.
    std::vector<NoteLine> read_lines(std::vector<NoteCallout>* callouts) {
        std::vector<NoteLine> out;
        const size_t all = static_cast<size_t>(std::count(text_.begin(), text_.end(), '\n')) + 1;  // (as an editor counts them)
        out.reserve(all);
        lines_ = &out;
        size_t at = text_.starts_with("\xEF\xBB\xBF") ? 3 : 0;
        at = front(at);
        NoteLine fm;
        fm.kind = NoteLine::kFront;
        out.assign(line_, fm);
        while (at < text_.size()) {
            const u32 from = line_;
            cur_ = NoteLine{};
            cur_.head = from;
            start_ = at;
            at = line(at);
            // (A block that says where it ends: each of its lines the same.)
            while (out.size() < line_) out.push_back(cur_);
        }
        while (out.size() + 1 < all) out.push_back(cur_);  // (a comment never closed)
        if (out.size() < all) out.push_back(text_.empty() || text_.back() == '\n' ? NoteLine{} : cur_), out.back().head = std::min(out.back().head, static_cast<u32>(all - 1));
        if (text_.empty() || text_.back() == '\n') out.back() = NoteLine{}, out.back().head = static_cast<u32>(all - 1);
        while (!callouts_.empty()) end_callout();
        if (callouts) *callouts = std::move(note_.callouts);
        return out;
    }

private:
    // ------------------------------------------------ the lines

    // The line at `at`, without its end; *next: where the one after starts.
    std::string_view line_at(size_t at, size_t* next) const {
        const size_t nl = text_.find('\n', at);
        *next = nl == kNone ? text_.size() : nl + 1;
        std::string_view l = text_.substr(at, (nl == kNone ? text_.size() : nl) - at);
        if (l.ends_with('\r')) l.remove_suffix(1);
        return l;
    }
    void verbatim(size_t from, size_t to) { note_.verbatim.emplace_back(static_cast<u32>(from), static_cast<u32>(to)); }
    u32 place(std::string_view part) const { return static_cast<u32>(part.data() - text_.data()); }

    // (For read_lines.) Where a part of the line being read is in it; what
    // the line says, and what it is in.
    u32 in_line(std::string_view part) const { return place(part) - static_cast<u32>(start_); }
    void says(u32 depth, std::string_view body) {
        if (!lines_) return;
        cur_.quote = static_cast<u8>(depth);
        cur_.depth = static_cast<u8>(std::min<size_t>(lists_[depth].size(), 255));
        if (body.data()) cur_.text = in_line(body);
        cur_.callout = callouts_.empty() ? -1 : static_cast<i32>(callouts_.back().first);
    }

    // One line (or the lines of a block that says where it ends) read:
    // where the next one starts.
    size_t line(size_t at) {
        size_t next = 0;
        const std::string_view whole = line_at(at, &next);
        size_t rest = 0;
        if (fence_.on) {
            const u32 marks = quote_marks(whole, fence_.quote, 3 + fence_.base, &rest);
            const std::string_view s = whole.substr(rest);
            const bool blank = str_trim(s).empty();
            if (marks == fence_.quote && (blank || indent_of(s) >= fence_.base)) {
                cur_.kind = NoteLine::kCode;
                cur_.head = note_.cells.back().line;
                says(marks, s);
                char mark = 0;
                size_t len = 0;
                if (!blank && fence_line(s, &mark, &len) && mark == fence_.mark && len >= fence_.len && str_trim(str_trim(s).substr(len)).empty() &&
                    indent_of(s) <= note_.cells.back().indent + 3) {
                    end_fence(line_ + 1, at, true);
                    cur_.kind = NoteLine::kFenceEnd;
                }
                ++line_;
                return next;
            }
            end_fence(line_, at, false);  // (the quote or the list it was in has ended)
        }
        const u32 depth = quote_marks(whole, kMostNest - 1, 3 + (lists_[0].empty() ? 0 : lists_[0].back()), &rest);
        const std::string_view s = whole.substr(rest);
        const bool opens = depth > depth_;  // (a quote starts here)
        if (depth != depth_) {
            flush();
            for (size_t d = depth + 1; d < kMostNest; ++d) lists_[d].clear();
            while (!callouts_.empty() && depth < callouts_.back().second) end_callout();
            depth_ = depth;
        }
        std::string_view body = str_trim(s);
        says(depth, body);
        if (body.empty()) {
            flush();
            ++line_;
            return next;
        }
        const size_t went = block(at, next, s, body, opens);
        return went;
    }

    // A line with something on it: s without its quote's marks, body
    // without the space around it.
    size_t block(size_t at, size_t next, std::string_view s, std::string_view body, bool opens) {
        std::vector<u32>& lists = lists_[depth_];
        u32 ind = indent_of(s);
        char mark = 0;
        size_t len = 0;
        const auto step = [&] {
            ++line_;
            return next;
        };
        // A heading's underline, under a paragraph (in its list item, if it is in one).
        // (Not an item just started, "- ", with nothing in it yet.)
        const bool item = body == "-" && (s.ends_with(' ') || s.ends_with('\t'));
        if (!para_.empty() && underlinable_ && !item && (lists.empty() || ind >= lists.back()) &&
            (body.find_first_not_of('=') == kNone || body.find_first_not_of('-') == kNone)) {
            NoteHeading h;
            h.line = pieces_.front().line;
            h.level = body[0] == '=' ? 1 : 2;
            h.text = para_;
            std::ranges::replace(h.text, '\n', ' ');
            note_.headings.push_back(std::move(h));
            if (lines_) {
                for (u32 k = pieces_.front().line; k < line_ && k < lines_->size(); ++k) (*lines_)[k].kind = NoteLine::kHeading, (*lines_)[k].level = static_cast<u8>(body[0] == '=' ? 1 : 2);
                cur_.kind = NoteLine::kUnderline;
                cur_.head = pieces_.front().line;
            }
            flush(kHeading);
            return step();
        }
        cur_.kind = NoteLine::kText;
        // (Further in than a block may be: the paragraph goes on.)
        if (!para_.empty() && !bullet(body) && ind >= (lists.empty() ? 0 : lists.back()) + 4) {
            add(body);
            return step();
        }
        const bool starts = fence_line(body, &mark, &len) || heading_level(body) || rule_line(body) || bullet(body) || body[0] == '|';
        if (para_.empty() || starts)
            while (!lists.empty() && ind < lists.back()) lists.pop_back();
        const u32 base = lists.empty() ? 0 : std::min(lists.back(), ind);
        cur_.depth = static_cast<u8>(std::min<size_t>(lists.size(), 255));
        if (para_.empty() && ind - base >= 4) return cur_.kind = NoteLine::kIndented, verbatim(place(body), place(body) + body.size()), step();  // (indented code)

        if (opens && callout(body)) {
            cur_.title = true;
            cur_.callout = static_cast<i32>(callouts_.back().first);
            return step();
        }
        // The list items it starts, and a task.
        if (!rule_line(body)) {
            for (size_t n = 0, k = 0; k < kMostNest && (n = bullet(body)) != 0; ++k) {
                flush();
                const std::string_view after = body.substr(n);
                const u32 gap = indent_of(after);
                const u32 was = ind;
                item_ = was + 1;
                ind += static_cast<u32>(n) + (str_trim(after).empty() || gap > 4 ? 1 : gap);
                lists.push_back(ind);
                cur_.item = true;
                cur_.depth = static_cast<u8>(std::min<size_t>(lists.size(), 255));
                cur_.mark = in_line(body);
                body = str_trim(after);
                cur_.text = body.empty() ? cur_.mark + static_cast<u32>(n) : in_line(body);
                if (body.empty()) return step();
                if (body.size() >= 3 && body[0] == '[' && body[2] == ']' && (body[1] == ' ' || body[1] == 'x' || body[1] == 'X') && (body.size() == 3 || body[3] == ' ' || body[3] == '\t')) {
                    cur_.box = in_line(body);
                    cur_.text = cur_.box + 3;
                    if (!lines_) task(body, was);
                    body = str_trim(body.substr(3));
                    if (!body.empty()) cur_.text = in_line(body);
                    if (body.empty()) return step();
                    break;
                }
                if (gap > 4) return cur_.kind = NoteLine::kIndented, verbatim(place(body), place(body) + body.size()), step();  // (indented code in the item)
            }
        }
        if (fence_line(body, &mark, &len)) {
            flush();
            NoteCell c;
            c.info = str_trim(body.substr(len));
            c.lang = str_lower(std::string_view(c.info).substr(0, c.info.find_first_of(" \t,{")));
            c.line = line_;
            c.from = static_cast<u32>(next);
            c.indent = ind;
            c.quote = depth_;
            note_.cells.push_back(std::move(c));
            fence_ = {true, mark, len, depth_, lists.empty() ? 0 : std::min(lists.back(), ind)};
            cur_.kind = NoteLine::kFence;
            return step();
        }
        if (const u32 level = heading_level(body)) {
            flush();
            std::string_view t = str_trim(body.substr(level));
            // (Its closing #s, after a space.)
            if (const size_t end = t.find_last_not_of('#'); end == kNone) t = {};
            else if (end + 1 < t.size() && (t[end] == ' ' || t[end] == '\t')) t = str_trim(t.substr(0, end));
            note_.headings.push_back({std::string(t), line_, level});
            cur_.kind = NoteLine::kHeading, cur_.level = static_cast<u8>(level);
            add(t);
            flush(kHeading);
            return step();
        }
        if (rule_line(body)) {
            flush();
            cur_.kind = NoteLine::kRule;
            return step();
        }
        if ((body.starts_with("$$") || body.starts_with("\\[")) && line_ >= no_math_to_)
            if (const size_t to = display_math(next, body)) return cur_.kind = NoteLine::kMath, to;
        if (body[0] == '<')
            if (const size_t to = html(at, next, body)) return cur_.kind = NoteLine::kHtml, to;
        if (para_.empty() && definition(body)) return cur_.kind = NoteLine::kDefinition, step();
        if (body[0] == '|') {  // (a table's row by itself: a ` in one cell does not pair with one in the next row)
            flush();
            add(body);
            flush(kRow);
            return step();
        }
        if (para_.empty()) underlinable_ = true;
        add(body);
        return step();
    }

    void end_fence(u32 end, size_t to, bool closed) {
        NoteCell& c = note_.cells.back();
        c.end = end;
        c.to = std::max(c.from, static_cast<u32>(to));
        c.closed = closed;
        fence_.on = false;
    }

    // > [!kind]- Its title
    bool callout(std::string_view body) {
        if (!body.starts_with("[!")) return false;
        size_t i = 2;
        while (i < body.size() && (alpha(body[i]) || digit(body[i]) || body[i] == '-' || body[i] == '_')) ++i;
        if (i == 2 || i >= body.size() || body[i] != ']') return false;
        NoteCallout c;
        c.kind = str_lower(body.substr(2, i - 2));
        ++i;
        if (i < body.size() && (body[i] == '-' || body[i] == '+')) c.fold = body[i++];
        if (i < body.size() && body[i] != ' ' && body[i] != '\t') return false;  // ("[!note](x)": a link)
        const std::string_view title = str_trim(body.substr(i));
        c.title = title;
        c.line = line_;
        callouts_.emplace_back(note_.callouts.size(), depth_);
        note_.callouts.push_back(std::move(c));
        add(title);
        flush(kCallout);
        return true;
    }
    void end_callout() {
        note_.callouts[callouts_.back().first].end = line_;
        callouts_.pop_back();
    }

    // A word that says something of a task, put in it: how many of its
    // bytes do (not a full stop after it). 0: it is a word like any other,
    // as is a second one of its kind.
    static u32 task_word(std::string_view w, NoteTask* t) {
        const size_t colon = w.find(':');
        if (colon == kNone) return 0;
        const std::string_view name = w.substr(0, colon);
        w = w.substr(0, w.find_last_not_of(".,;:)!") + 1);
        if (w.size() <= colon + 1) return 0;
        const std::string_view says = w.substr(colon + 1);
        NoteTaskWord::Kind kind = NoteTaskWord::kDue;
        if (name == "due") {
            if (!t->due.empty() || !note_date(says)) return 0;
            t->due = says;
        } else if (name == "every" || name == "after") {
            if (!t->repeat.empty() || !note_repeat(w)) return 0;
            t->repeat = w;
            kind = NoteTaskWord::kRepeat;
        } else if (name == "done") {
            if (!t->last.empty() || !note_date(says)) return 0;
            t->last = says;
            kind = NoteTaskWord::kLast;
        } else if (name == "streak") {
            if (t->streak >= 0 || says.size() > 6 || !std::ranges::all_of(says, digit)) return 0;
            t->streak = 0;
            for (const char c : says) t->streak = t->streak * 10 + (c - '0');
            kind = NoteTaskWord::kStreak;
        } else if (name == "id") {
            if (!t->id.empty() || !task_id(says)) return 0;
            t->id = says;
            kind = NoteTaskWord::kId;
        } else if (name == "needs") {
            const std::vector<std::string_view> ids = str_split(says, ',');
            if (!std::ranges::all_of(ids, task_id)) return 0;
            t->needs.insert(t->needs.end(), ids.begin(), ids.end());
            kind = NoteTaskWord::kNeeds;
        } else if (name == "effort") {
            if (t->effort || !note_effort(says)) return 0;
            t->effort = note_effort(says);
            kind = NoteTaskWord::kEffort;
        } else if (name == "at") {
            if (!t->at.empty() || !note_at(says)) return 0;
            t->at = says;
            kind = NoteTaskWord::kAt;
        } else if (name == "state") {
            if (!t->state.empty() || !std::ranges::all_of(says, [](char c) { return alpha(c) || digit(c) || static_cast<unsigned char>(c) >= 0x80 || c == '-'; })) return 0;
            t->state = says;
            kind = NoteTaskWord::kState;
        } else {
            return 0;
        }
        t->words.push_back({kind, 0, 0});
        return static_cast<u32>(w.size());
    }
    // (A letter of any language, a digit, or one of -_./)
    static bool task_id(std::string_view s) {
        return !s.empty() && std::ranges::all_of(s, [](char c) { return alpha(c) || digit(c) || static_cast<unsigned char>(c) >= 0x80 || c == '-' || c == '_' || c == '.' || c == '/'; });
    }

    void task(std::string_view body, u32 indent) {
        NoteTask t;
        t.line = line_;
        t.mark = place(body) + 1;
        t.indent = indent;
        t.done = body[1] != ' ';
        std::string_view s = str_trim(body.substr(3));
        if (const size_t id = block_id(s); id != kNone) s = str_trim_right(s.substr(0, id));  // (its block's name stays last on the line)
        t.text = s;
        t.end = s.empty() ? t.mark + 2 : place(s) + static_cast<u32>(s.size());
        for (size_t at = 0, end = 0; at < s.size(); at = end) {
            at = s.find_first_not_of(" \t", at);
            if (at == kNone) break;
            end = std::min(s.find_first_of(" \t", at), s.size());
            if (const u32 n = task_word(s.substr(at, end - at), &t)) t.words.back().from = place(s) + static_cast<u32>(at), t.words.back().to = t.words.back().from + n;
        }
        // (Taken out of what it says, from the last back, and the space before each.)
        for (size_t i = t.words.size(); i-- > 0;) {
            const size_t at = t.words[i].from - place(s), end = t.words[i].to - place(s);
            const std::string_view before = str_trim_right(std::string_view(t.text).substr(0, at)), after = std::string_view(t.text).substr(end), more = str_trim_left(after);
            t.text = std::string(before) + (!before.empty() && more.size() != after.size() && !more.empty() ? " " : "") + std::string(more);
        }
        note_.tasks.push_back(std::move(t));
    }

    // $$ (or \[) to the line that ends with $$ (or \]), at most to a blank
    // line: where the line after it starts, 0 if it is not that.
    size_t display_math(size_t next, std::string_view body) {
        const std::string_view close = body[0] == '$' ? "$$" : "\\]";
        const bool whole = body.size() >= 4 && body.ends_with(close);
        // (In a paragraph, only what is all of its line starts one.)
        if (!para_.empty() && !whole && body.size() != 2) return 0;
        if (whole && body.substr(2, body.size() - 4).find(close) != kNone) return 0;  // ("$$a$$ and $$b$$": in the line)
        NoteMath m;
        m.line = line_;
        m.from = place(body);
        m.block = true;
        m.tex = body.substr(2, whole ? body.size() - 4 : kNone);
        size_t to = place(body) + body.size();
        u32 lines = 1;
        bool closed = whole;
        while (!closed && next < text_.size()) {
            size_t rest = 0, after = 0;
            const std::string_view l = line_at(next, &after);
            if (quote_marks(l, depth_, 3 + (lists_[0].empty() ? 0 : lists_[0].back()), &rest) != depth_) break;
            const std::string_view s = str_trim(l.substr(rest));
            if (s.empty()) break;
            closed = s.ends_with(close);
            m.tex += '\n';
            m.tex += s.substr(0, closed ? s.size() - 2 : kNone);
            to = place(s) + s.size();
            next = after;
            ++lines;
        }
        if (!closed) {
            no_math_to_ = line_ + lines;
            return 0;
        }
        flush();
        m.tex = str_trim(m.tex);
        m.to = static_cast<u32>(to);
        note_.math.push_back(std::move(m));
        line_ += lines;
        return next;
    }

    // A comment, <pre>, <script> and <style> run to their end, blank lines
    // and all: nothing in them is a note's.
    size_t html(size_t at, size_t next, std::string_view body) {
        static constexpr std::string_view kKinds[][2] = {{"<!--", "-->"}, {"<pre", "</pre>"}, {"<script", "</script>"}, {"<style", "</style>"}};
        for (const auto& [open, close] : kKinds) {
            if (find_any_case(body.substr(0, open.size()), open, 0) != 0) continue;
            if (open != "<!--" && body.size() > open.size() && (alpha(body[open.size()]) || digit(body[open.size()]))) continue;
            flush();
            const size_t end = find_any_case(text_, close, place(body) + open.size());
            if (end == kNone) next = text_.size();
            else line_at(end, &next);
            verbatim(at, next);
            line_ += static_cast<u32>(std::count(text_.begin() + static_cast<std::ptrdiff_t>(at), text_.begin() + static_cast<std::ptrdiff_t>(next), '\n'));
            return next;
        }
        return 0;
    }

    // [ref]: where/it/is.md
    bool definition(std::string_view body) {
        if (body[0] != '[' || body.starts_with("[^") || body.starts_with("[[")) return false;
        const size_t close = body.find("]:");
        if (close == kNone || close < 2 || body.find('[', 1) < close) return false;
        std::string_view dest = str_trim(body.substr(close + 2));
        if (dest.starts_with('<')) dest = dest.substr(1, std::min(dest.find('>'), dest.size()) - 1);
        else dest = dest.substr(0, dest.find_first_of(" \t"));
        if (dest.empty()) return false;
        NoteLink l;
        l.from = place(body);
        l.to = l.from + static_cast<u32>(body.size());
        l.line = line_;
        l.text = body.substr(1, std::min(close - 1, kMostText));
        aim(&l, dest, place(dest));
        note_.links.push_back(std::move(l));
        return true;
    }

    // ------------------------------------------------ the front matter

    size_t front(size_t at) {
        size_t next = 0;
        if (str_trim(line_at(at, &next)) != "---") return at;
        // (As the preview has it: only when what is between looks like it.)
        size_t end = 0;
        u32 lines = 1;
        for (size_t p = next, q = 0; p < text_.size() && !end; p = q) {
            const std::string_view l = line_at(p, &q), t = str_trim(l);
            ++lines;
            if (t == "---" || t == "...") end = q;
            else if (!t.empty() && t[0] != '#' && !t.starts_with("- ") && t.find(':') == kNone && indent_of(l) == 0) return at;
        }
        if (!end) return at;
        std::string key;
        for (u32 k = 1; k + 1 < lines; ++k) {
            size_t q = 0;
            const std::string_view l = line_at(next, &q);
            std::string_view v = str_trim(l);
            next = q;
            line_ = k;
            property(l);
            if (v.empty() || v[0] == '#') continue;
            if (v == "-" || v.starts_with("- ")) {
                v = str_trim(v.substr(1));
                if (!v.empty()) value(key, v, false);
                continue;
            }
            const size_t colon = v.find(':');
            if (colon == kNone || indent_of(l) > 0) {  // (what another key holds)
                key.clear();
                continue;
            }
            key = str_lower(str_trim(v.substr(0, colon)));
            v = str_trim(v.substr(colon + 1));
            if (v.empty() || (v[0] == '#' && key != "tags")) continue;
            if (v[0] == '[') v = v.substr(1, std::min(v.find(']'), v.size()) - 1);
            value(key, v, true);
        }
        note_.front.lines = lines;
        line_ = lines;
        return end;
    }

    // The same line as one of the note's properties.
    void property(std::string_view l) {
        std::vector<NoteProp>& all = note_.front.props;
        const std::string_view s = str_trim(l);
        if (s.empty() || s[0] == '#') return;
        const bool item = s == "-" || s.starts_with("- ");
        if (item || indent_of(l) > 0) {
            if (all.empty()) return;
            NoteProp& p = all.back();
            p.end = line_ + 1;
            std::string_view one = str_trim(s.substr(item ? 1 : 0));
            if (!item || p.to > p.from) {
                p.nested = true;
                return;
            }
            p.list = true;
            one = uncommented(one, false);
            if (one.empty()) return;
            const bool plain = one[0] != '"' && one[0] != '\'' && !one.starts_with("[[");
            if (plain && (one[0] == '[' || one[0] == '{' || one[0] == '-' || one.find(": ") != kNone || one.ends_with(':'))) p.nested = true;
            else p.values.push_back(scalar(one));
            links_in(one);
            return;
        }
        const size_t colon = s.find(':');
        if (colon == kNone || colon == 0) return;
        NoteProp p;
        p.name = str_trim(str_trim(s.substr(0, colon)), "\"'");
        p.line = line_, p.end = line_ + 1;
        const std::string key = str_lower(p.name);
        const bool names = key == "tags" || key == "aliases" || key == "code";  // (several without a [ ] too)
        const std::string_view v = uncommented(str_trim(s.substr(colon + 1)), key == "tags");
        if (!v.empty()) {
            p.from = place(v), p.to = p.from + static_cast<u32>(v.size());
            const bool link = v.starts_with("[[") && !v.starts_with("[[[");
            if (v[0] == '|' || v[0] == '>' || v[0] == '{') {
                p.nested = true;
            } else if (v[0] == '[' && !link) {
                p.list = true;
                if (v.size() < 2 || !v.ends_with(']')) p.nested = true;
                else several(v.substr(1, v.size() - 2), &p.values);
            } else if (names && v[0] != '"' && v[0] != '\'') {
                several(v, &p.values);
                p.list = p.values.size() > 1;
            } else {
                // ([[a]], [[b]]: links with commas between are several.)
                std::vector<std::string> parts;
                if (link) several(v, &parts);
                if (parts.size() > 1 && std::ranges::all_of(parts, [](const std::string& o) { return o.starts_with("[[") && o.ends_with("]]"); })) p.values = std::move(parts), p.list = true;
                else p.values.push_back(scalar(v));
            }
            if (key == "tags") {  // (a tag has no space in it, nor needs its #)
                std::vector<std::string> tags;
                for (const std::string& o : p.values)
                    for (std::string_view t : str_split(o, ' '))
                        if (t = str_trim_left(str_trim(t), "#"); !t.empty()) tags.emplace_back(t);
                p.values = std::move(tags);
                p.list = p.list || p.values.size() > 1;
            }
            links_in(v);
        }
        all.push_back(std::move(p));
    }
    // A value without the comment after it (" # ..."; `hash`: a # may start a word of it).
    static std::string_view uncommented(std::string_view v, bool hash) {
        char in = 0;
        for (size_t i = 0; i < v.size(); ++i) {
            if (in == '"' && v[i] == '\\') ++i;
            else if (in) in = v[i] == in ? 0 : in;
            else if ((v[i] == '"' || v[i] == '\'') && (i == 0 || v[0] == '[')) in = v[i];
            else if (v.substr(i).starts_with("[[") && v.find("]]", i) != kNone) i = v.find("]]", i) + 1;
            else if (v[i] == '#' && (i == 0 ? !hash : v[i - 1] == ' ' || v[i - 1] == '\t') && (!hash || i + 1 == v.size() || v[i + 1] == ' ')) return str_trim_right(v.substr(0, i));
        }
        return v;
    }
    // One value without its quotes.
    static std::string scalar(std::string_view v) {
        if (v.size() < 2 || (v[0] != '"' && v[0] != '\'') || !v.ends_with(v[0])) return std::string(v);
        const char quote = v[0];
        std::string out;
        v = v.substr(1, v.size() - 2);
        for (size_t i = 0; i < v.size(); ++i) {
            if (i + 1 < v.size() && ((quote == '"' && v[i] == '\\' && (v[i + 1] == '"' || v[i + 1] == '\\')) || (quote == '\'' && v[i] == '\'' && v[i + 1] == '\''))) ++i;
            out += v[i];
        }
        return out;
    }
    // What is between the commas, but for those in quotes and in links.
    static void several(std::string_view v, std::vector<std::string>* out) {
        size_t from = 0;
        char in = 0;
        const auto end = [&](size_t to) {
            if (const std::string_view one = str_trim(v.substr(from, to - from)); !one.empty()) out->push_back(scalar(one));
        };
        for (size_t i = 0; i < v.size(); ++i) {
            if (in == '"' && v[i] == '\\') ++i;
            else if (in) in = v[i] == in ? 0 : in;
            else if ((v[i] == '"' || v[i] == '\'') && str_trim(v.substr(from, i - from)).empty()) in = v[i];
            else if (v.substr(i).starts_with("[[") && v.find("]]", i) != kNone) i = v.find("]]", i) + 1;
            else if (v[i] == ',') end(i), from = i + 1;
        }
        end(v.size());
    }
    // The [[links]] of a value: the note's, as those in its text are.
    void links_in(std::string_view v) {
        if (v.find("[[") == kNone) return;
        pieces_.push_back({0, place(v), line_});
        for (size_t i = 0; i + 1 < v.size();) {
            const size_t end = v[i] == '[' && v[i + 1] == '[' ? wiki(v, i, false) : 0;
            i = end ? end : i + 1;
        }
        pieces_.clear();
    }

    // A key's value: one, or (list) several with commas between, each
    // perhaps in quotes.
    void value(const std::string& key, std::string_view v, bool list) {
        if (key == "runbook") note_.front.runbook = v != "no" && v != "false";
        const bool tags = key == "tags", aliases = key == "aliases", date = key == "date", code = key == "code";
        if (!tags && !aliases && !date && !code) return;
        for (size_t i = 0; i < v.size();) {
            while (i < v.size() && (v[i] == ' ' || v[i] == '\t' || v[i] == ',')) ++i;
            if (i >= v.size()) break;
            std::string_view one;
            if (v[i] == '"' || v[i] == '\'') {
                const size_t close = v.find(v[i], i + 1);
                one = v.substr(i + 1, close == kNone ? kNone : close - i - 1);
                i = close == kNone ? v.size() : close + 1;
                if (const size_t comma = v.find(',', i); list && comma != kNone) i = comma + 1;
                else i = v.size();
            } else {
                const size_t end = list ? std::min(v.find(',', i), v.size()) : v.size();
                one = v.substr(i, end - i);
                i = end;
                // (What follows " # " is a comment.)
                if (const size_t c = tags ? one.find("# ") : one.find(" #"); c != kNone) one = one.substr(0, c), i = v.size();
            }
            one = str_trim(one);
            if (one.empty()) continue;
            if (date) {
                if (note_.front.date.empty() && note_date(one.substr(0, 10))) note_.front.date = one.substr(0, 10);
                return;
            }
            if (aliases || code) {
                (aliases ? note_.front.aliases : note_.front.code).emplace_back(one);
                continue;
            }
            while (!one.empty()) {  // (a tag has no space in it: more than one)
                const size_t space = std::min(one.find_first_of(" \t"), one.size());
                std::string_view name = one.substr(0, space);
                one = str_trim(one.substr(space));
                while (name.starts_with('#')) name.remove_prefix(1);
                if (!name.empty()) note_.tags.push_back({std::string(name), line_, place(name), place(name) + static_cast<u32>(name.size()), true});
            }
        }
    }

    // ------------------------------------------------ a paragraph's text

    // A paragraph is gathered here, its lines without what is in front of
    // them, and read once it ends (code and comments run over its lines).
    struct Piece {
        u32 at = 0;    // where it starts in para_
        u32 from = 0;  // and in the text
        u32 line = 0;
    };
    void add(std::string_view s) {
        if (s.empty()) return;
        if (!para_.empty()) para_ += '\n', cur_.head = pieces_.front().line;
        pieces_.push_back({static_cast<u32>(para_.size()), place(s), line_});
        para_ += s;
    }
    enum Of : u8 { kText, kHeading, kRow, kCallout };  // (what a paragraph is the text of)
    void flush(Of of = kText) {
        if (!para_.empty() && !lines_) {
            inline_read();
            block_read(of);
        }
        para_.clear();
        pieces_.clear();
        underlinable_ = false;
        item_ = 0;
    }

    // The paragraph as a block, if it has an id (or every one is wanted).
    void block_read(Of of) {
        std::string_view s = para_;
        if (of == kRow) {  // (its id is the last thing in its last cell)
            if (s.size() > 1 && s.ends_with('|') && s[s.size() - 2] != '\\') s.remove_suffix(1);
            s = str_trim_right(s);
        }
        size_t id = block_id(s);
        // (A cell with nothing else in it, and no space in front.)
        if (id == kNone && of == kRow)
            if (const size_t bar = s.rfind('|'); bar != kNone && block_id(s.substr(bar + 1)) == 0) id = bar + 1;
        if (id == kNone && !every_) return;
        NoteBlock b;
        b.line = pieces_.front().line;
        b.end = pieces_.back().line + 1;
        b.row = of == kRow;
        std::string_view said = s;
        if (id != kNone) {
            b.id = s.substr(id + 1);
            b.from = off(id);
            b.to = b.from + 1 + static_cast<u32>(b.id.size());
            b.apart = id == 0;
            said = str_trim_right(s.substr(0, id));
        } else {
            b.from = b.to = s.empty() ? pieces_.front().from : off(s.size() - 1) + 1;
        }
        b.text = one_line(of == kRow ? row_words(said) : std::string(said));
        if (of == kHeading && id != kNone) note_.headings.back().text = b.text;
        if (of == kCallout && id != kNone) note_.callouts.back().title = b.text;
        more_.push_back({of, item_, depth_, static_cast<u32>(note_.headings.size())});
        note_.blocks.push_back(std::move(b));
    }

    // Once all of it is read: where the blocks that go on past their own
    // text end, and what the ids on lines of their own are of.
    void blocks_end() {
        if (note_.blocks.empty()) return;
        std::vector<size_t> starts{0};
        for (size_t nl = text_.find('\n'); nl != kNone; nl = text_.find('\n', nl + 1)) starts.push_back(nl + 1);
        const u32 lines = static_cast<u32>(starts.size() - (starts.back() == text_.size() ? 1 : 0));
        // (A line without the quote's marks; false: it is not in the quote.)
        const auto line_in = [&](u32 k, u32 depth, std::string_view* out) {
            size_t rest = 0, next = 0;
            const std::string_view l = line_at(starts[k], &next);
            if (quote_marks(l, depth, 3, &rest) != depth) return false;
            *out = l.substr(rest);
            return true;
        };
        u32 taken = note_.front.lines;  // (the lines up to the last id on a line of its own)
        size_t callout = 0;
        for (size_t i = 0; i < note_.blocks.size(); ++i) {
            NoteBlock& b = note_.blocks[i];
            const More& m = more_[i];
            std::string_view s;
            if (b.apart && !b.id.empty()) {
                const u32 at = b.line;
                u32 last = at;
                while (last > taken && line_in(last - 1, m.depth, &s) && str_trim(s).empty()) --last;
                b.end = last;
                b.line = last;
                const auto cell = std::ranges::upper_bound(note_.cells, last, {}, &NoteCell::line);
                if (cell != note_.cells.begin() && std::prev(cell)->end == last && std::prev(cell)->closed) {
                    b.line = std::prev(cell)->line;
                } else {
                    while (b.line > taken && line_in(b.line - 1, m.depth, &s) && !str_trim(s).empty()) --b.line;
                }
                taken = at + 1;
                std::string said;
                for (u32 k = b.line; k < b.end && said.size() < 2000; ++k)
                    if (line_in(k, m.depth, &s)) {
                        size_t rest = 0;
                        quote_marks(s, kMostNest, 3, &rest);
                        s = str_trim(s.substr(rest));
                        if (s.starts_with("[!") && s.find(']') != kNone) s = str_trim_left(s.substr(s.find(']') + 1));
                        (said += said.empty() ? "" : " ") += s.starts_with('|') ? row_words(s) : std::string(s);
                    }
                b.text = one_line(said);
                if (b.line == b.end) b.line = at, b.end = at + 1;  // (under nothing: itself)
                continue;
            }
            if (m.of == kHeading) {
                size_t h = m.headings;
                const u32 level = note_.headings[h - 1].level;
                while (h < note_.headings.size() && note_.headings[h].level > level) ++h;
                b.end = h < note_.headings.size() ? note_.headings[h].line : lines;
            } else if (m.of == kCallout) {
                while (callout < note_.callouts.size() && note_.callouts[callout].line < b.line) ++callout;
                if (callout < note_.callouts.size() && note_.callouts[callout].line == b.line) b.end = std::max(b.end, note_.callouts[callout].end);
            } else if (m.item) {
                for (u32 k = b.end; k < lines && line_in(k, m.depth, &s); ++k) {
                    if (str_trim(s).empty()) continue;
                    if (indent_of(s) < m.item) break;
                    b.end = k + 1;
                }
            }
        }
    }
    const Piece& piece(size_t at) const {
        const auto it = std::upper_bound(pieces_.begin(), pieces_.end(), at, [](size_t a, const Piece& p) { return a < p.at; });
        return *std::prev(it);
    }
    u32 off(size_t at) const {
        const Piece& p = piece(at);
        return p.from + static_cast<u32>(at) - p.at;
    }

    // The next of something at or after a place that only goes forward.
    struct Next {
        std::string_view what;
        size_t at = 0;
        bool known = false;
        size_t from(std::string_view s, size_t i) {
            if (!known || (at != kNone && at < i)) at = s.find(what, i), known = true;
            return at;
        }
    };

    // A target taken apart: what it names and the heading after its #.
    void aim(NoteLink* l, std::string_view dest, u32 from) {
        l->target = dest;
        size_t name = dest.size();
        if (!l->outside())
            if (const size_t hash = dest.find('#'); hash != kNone) {
                l->heading = str_trim(dest.substr(hash + 1));
                name = str_trim_right(dest.substr(0, hash)).size();
                l->target.resize(name);
            }
        l->name_from = from;
        l->name_to = from + static_cast<u32>(name);
    }

    // [[Target#Heading|text]] at i: where it ends, 0 if it is not one.
    size_t wiki(std::string_view s, size_t i, bool embed) {
        size_t end = i + 2;
        while (end < s.size() && s[end] != ']' && s[end] != '[' && s[end] != '\n') ++end;
        if (end + 1 >= s.size() || s[end] != ']' || s[end + 1] != ']') return 0;
        std::string_view in = s.substr(i + 2, end - i - 2), text;
        if (const size_t bar = in.find('|'); bar != kNone) {
            text = str_trim(in.substr(bar + 1));
            in = in.substr(0, bar);
            if (in.ends_with('\\')) in.remove_suffix(1);  // (in a table, where a | alone ends the cell)
        }
        in = str_trim(in);
        if (in.empty()) return 0;
        NoteLink l;
        l.wiki = true;
        l.embed = embed;
        l.text = text.substr(0, kMostText);
        l.line = piece(i).line;
        l.from = off(i) - (embed ? 1 : 0);
        l.to = off(end) + 2;
        aim(&l, in, off(static_cast<size_t>(in.data() - s.data())));
        if (l.target.empty() && l.heading.empty()) return 0;
        note_.links.push_back(std::move(l));
        return end + 2;
    }

    // The (target "title") after a link's text, its ( at i: where it ends, 0
    // if it is not one.
    size_t target(std::string_view s, size_t i, std::string_view* dest) {
        const size_t most = std::min(s.size(), i + kMostTarget);
        size_t p = i + 1;
        while (p < most && (s[p] == ' ' || s[p] == '\t')) ++p;
        if (p < most && s[p] == '<') {
            const size_t start = ++p;
            while (p < most && s[p] != '>' && s[p] != '\n') ++p;
            if (p >= most || s[p] != '>') return 0;
            *dest = s.substr(start, p - start);
            ++p;
        } else {
            const size_t start = p;
            int in = 0;
            for (; p < most && s[p] != ' ' && s[p] != '\t' && s[p] != '\n'; ++p) {
                if (s[p] == '\\' && p + 1 < most && punct(s[p + 1])) ++p;
                else if (s[p] == '(') ++in;
                else if (s[p] == ')' && in-- == 0) break;
            }
            *dest = s.substr(start, std::min(p, most) - start);
        }
        while (p < most && (s[p] == ' ' || s[p] == '\t')) ++p;
        if (p < most && (s[p] == '"' || s[p] == '\'')) {  // (its title)
            const char q = s[p];
            while (++p < most && s[p] != q && s[p] != '\n') {}
            if (p >= most || s[p] != q) return 0;
            ++p;
            while (p < most && (s[p] == ' ' || s[p] == '\t')) ++p;
        }
        return p < most && s[p] == ')' && !dest->empty() ? p + 1 : 0;
    }

    void math(std::string_view s, size_t from, size_t to, size_t in, size_t out) {
        note_.math.push_back({std::string(str_trim(s.substr(in, out - in))), piece(from).line, off(from), off(to - 1) + 1, false});
    }

    void inline_read() {
        const std::string_view s = para_;
        Next tick{"`"}, nl{"\n"}, dollars{"$$"}, round{"\\)"}, round_close{")"}, comment{"-->"}, gt{">"}, lt{"<"};
        std::map<size_t, std::vector<size_t>> ticks;  // (the runs of `, by how long they are)
        bool ticked = false;
        const auto tick_close = [&](size_t from, size_t len) {
            if (!ticked) {
                ticked = true;
                for (size_t k = s.find('`', from - len); k != kNone; k = s.find('`', k)) {
                    const size_t start = k;
                    while (k < s.size() && s[k] == '`') ++k;
                    ticks[k - start].push_back(start);
                }
            }
            const std::vector<size_t>& runs = ticks[len];
            const auto it = std::lower_bound(runs.begin(), runs.end(), from);
            return it == runs.end() ? kNone : *it;
        };
        // A $ that can close $x$: as the preview has it ("$5 and $6" is not math).
        size_t closer = 0;
        bool closer_known = false;
        const auto dollar_close = [&](size_t from) {
            if (closer_known && (closer == kNone || closer >= from)) return closer;
            closer_known = true;
            for (closer = s.find('$', from); closer != kNone; closer = s.find('$', closer + 1)) {
                const char before = closer > 0 ? s[closer - 1] : ' ', after = closer + 1 < s.size() ? s[closer + 1] : ' ';
                if (before != ' ' && before != '\t' && before != '\n' && before != '\\' && before != '$' && after != '$' && !digit(after)) break;
            }
            return closer;
        };
        // (Math is on one line, and has no code in it.)
        const auto math_to = [&](size_t open, size_t close) { return close != kNone && close > open && tick.from(s, open) > close && nl.from(s, open) > close; };
        std::vector<size_t> open;  // (the [s not closed yet)
        size_t bang = kNone;       // (just after a !)
        for (size_t i = 0; i < s.size();) {
            const char c = s[i];
            switch (c) {
                case '\\':
                    if (i + 1 < s.size() && s[i + 1] == '(')
                        if (const size_t close = round.from(s, i + 2); math_to(i + 2, close)) {
                            math(s, i, close + 2, i + 2, close);
                            i = close + 2;
                            continue;
                        }
                    i += i + 1 < s.size() && punct(s[i + 1]) ? 2 : 1;
                    continue;
                case '`': {
                    size_t k = i;
                    while (k < s.size() && s[k] == '`') ++k;
                    const size_t close = tick_close(k, k - i), len = k - i;
                    if (close != kNone) verbatim(off(i), off(close + len - 1) + 1);
                    i = close == kNone ? k : close + len;
                    continue;
                }
                case '$':
                    if (i + 1 < s.size() && s[i + 1] == '`') {  // ($`x`$)
                        size_t k = i + 1;
                        while (k < s.size() && s[k] == '`') ++k;
                        const size_t len = k - i - 1, close = tick_close(k, len);
                        if (close != kNone && close + len < s.size() && s[close + len] == '$') {
                            math(s, i, close + len + 1, k, close);
                            i = close + len + 1;
                            continue;
                        }
                    } else if (i + 1 < s.size() && s[i + 1] == '$') {
                        if (const size_t close = dollars.from(s, i + 2); math_to(i + 2, close)) {
                            math(s, i, close + 2, i + 2, close);
                            i = close + 2;
                            continue;
                        }
                        i += 2;
                        continue;
                    } else if (i + 1 < s.size() && s[i + 1] != ' ' && s[i + 1] != '\t' && s[i + 1] != '\n') {
                        if (const size_t close = dollar_close(i + 2); math_to(i + 1, close)) {
                            math(s, i, close + 1, i + 1, close);
                            i = close + 1;
                            continue;
                        }
                    }
                    break;
                case '<':
                    if (s.compare(i, 4, "<!--") == 0) {
                        if (const size_t close = comment.from(s, i + 4); close != kNone) {
                            verbatim(off(i), off(close + 2) + 1);
                            i = close + 3;
                            continue;
                        }
                    } else if (i + 1 < s.size() && (alpha(s[i + 1]) || s[i + 1] == '/')) {  // (a tag, or <https://...>)
                        if (const size_t close = gt.from(s, i + 1); close != kNone && nl.from(s, i) > close && lt.from(s, i + 1) > close) {
                            i = close + 1;
                            continue;
                        }
                    }
                    break;
                case '!': bang = i + 1; break;
                case '[':
                    if (i + 1 < s.size() && s[i + 1] == '[')
                        if (const size_t end = wiki(s, i, bang == i)) {
                            i = end;
                            continue;
                        }
                    // (With its ! in the top bit: a picture.)
                    open.push_back(i << 1 | (bang == i ? 1 : 0));
                    break;
                case ']': {
                    if (open.empty()) break;
                    const size_t from = open.back() >> 1;
                    const bool embed = open.back() & 1;
                    open.pop_back();
                    if (i + 1 >= s.size() || s[i + 1] != '(') break;
                    std::string_view dest;
                    if (const size_t close = round_close.from(s, i + 1); close == kNone || close > nl.from(s, i + 1)) break;
                    const size_t end = target(s, i + 1, &dest);
                    if (!end) break;
                    NoteLink l;
                    l.embed = embed;
                    l.text = s.substr(from + 1, std::min(i - from - 1, kMostText));
                    l.line = piece(from).line;
                    l.from = off(from) - (embed ? 1 : 0);
                    l.to = off(end - 1) + 1;
                    aim(&l, dest, off(static_cast<size_t>(dest.data() - s.data())));
                    note_.links.push_back(std::move(l));
                    i = end;
                    continue;
                }
                case '#':
                    // (After a space, or what can open a word: not "C#", nor an address's #part.)
                    if (i == 0 || std::strchr(" \t\n([{*_~=|,;", s[i - 1]))
                        if (const size_t n = note_tag_length(s.substr(i + 1))) {
                            note_.tags.push_back({std::string(s.substr(i + 1, n)), piece(i).line, off(i), off(i) + 1 + static_cast<u32>(n), false});
                            i += n + 1;
                            continue;
                        }
                    break;
                default: break;
            }
            ++i;
        }
    }

    struct Fence {
        bool on = false;
        char mark = 0;
        size_t len = 0;
        u32 quote = 0, base = 0;  // (the >s and the list item's columns it is in)
    };

    std::string_view text_;
    bool every_ = false;
    Note note_;
    // What blocks_end is to know of each block.
    struct More {
        Of of = kText;
        u32 item = 0, depth = 0;  // (the first column inside its list item, 0 in none; the >s it is in)
        u32 headings = 0;         // (how many headings there were by then)
    };
    std::vector<More> more_;
    u32 item_ = 0;  // (the list item the paragraph starts: the first column inside it)
    u32 line_ = 0;
    u32 depth_ = 0;                    // (the last line's >s)
    std::vector<u32> lists_[kMostNest];  // (at each depth of quote, the columns the text of each list item open is at)
    std::vector<std::pair<size_t, u32>> callouts_;  // (those open: which, and how many >s in)
    Fence fence_;
    u32 no_math_to_ = 0;  // ($$ on a line before this one finds no close: not looked for again)
    std::string para_;
    std::vector<Piece> pieces_;
    bool underlinable_ = false;  // (the paragraph can be a heading, underlined)
    // For read_lines alone: the lines so far, the one being read, and where it starts.
    std::vector<NoteLine>* lines_ = nullptr;
    NoteLine cur_;
    size_t start_ = 0;
};

}  // namespace

bool NoteLink::outside() const {
    // A scheme: a letter, then letters, digits, + . -, two of them at least
    // ("c:/x" is a drive).
    size_t n = 0;
    while (n < target.size() && (alpha(target[n]) || (n > 0 && (digit(target[n]) || target[n] == '+' || target[n] == '.' || target[n] == '-')))) ++n;
    return !wiki && ((n >= 2 && n < target.size() && target[n] == ':') || target.starts_with("//"));
}

std::optional<NoteAt> note_at(std::string_view says) {
    NoteAt out;
    if (says.size() >= 10 && note_date(says.substr(0, 10))) {
        out.day = says.substr(0, 10);
        says.remove_prefix(10);
        if (says.empty()) return out;
        if (says[0] != 'T') return std::nullopt;
        says.remove_prefix(1);
    }
    const size_t colon = says.find(':');
    if (colon == kNone || colon < 1 || colon > 2 || says.size() != colon + 3) return std::nullopt;
    const std::string_view hours = says.substr(0, colon), minutes = says.substr(colon + 1);
    if (!std::ranges::all_of(hours, digit) || !std::ranges::all_of(minutes, digit)) return std::nullopt;
    const i32 h = colon == 2 ? (hours[0] - '0') * 10 + hours[1] - '0' : hours[0] - '0', m = (minutes[0] - '0') * 10 + minutes[1] - '0';
    if (h > 23 || m > 59) return std::nullopt;
    out.minute = h * 60 + m;
    return out;
}

std::string note_at_text(const NoteAt& at) {
    std::string out = at.day;
    if (at.minute < 0) return out;
    const auto two = [](i32 n) { return std::string(1, static_cast<char>('0' + n / 10 % 10)) + static_cast<char>('0' + n % 10); };
    return out + (out.empty() ? "" : "T") + two(at.minute / 60) + ":" + two(at.minute % 60);
}

Note note_read(std::string_view text) {
    if (text.size() >= (u64{1} << 31)) text = {};  // (places are 32 bits)
    return Reader(text).read();
}

std::vector<NoteLine> note_lines(std::string_view text, std::vector<NoteCallout>* callouts) { return Reader(text).read_lines(callouts); }
bool note_block_around(std::string_view text, u32 line, NoteBlock* out) {
    if (text.size() >= (u64{1} << 31)) return false;
    const Note note = Reader(text, true).read();
    const NoteBlock* best = nullptr;
    for (const NoteBlock& b : note.blocks) {
        if (line < b.line || line >= b.end) continue;
        // (The one whose own text is nearest above; one that is an id's for all of it, over its paragraphs.)
        if (!best || b.apart || (!best->apart && b.line >= best->line)) best = &b;
    }
    // A cell, or math on lines of its own, with no id under it yet.
    const auto under = [&](u32 from, u32 end) {
        if (line < from || line >= end || (best && best->apart)) return false;
        *out = {};
        out->line = from, out->end = end, out->apart = true;
        size_t at = 0;
        for (u32 k = 0; k < end && at < text.size(); ++k) at = std::min(text.find('\n', at), text.size() - 1) + 1;
        if (at > 0 && text[at - 1] == '\n') --at;
        if (at > 0 && text[at - 1] == '\r') --at;
        out->from = out->to = static_cast<u32>(at);
        return true;
    };
    for (const NoteCell& c : note.cells)
        if (c.closed && under(c.line, c.end)) return out->text = c.lang, true;
    for (const NoteMath& m : note.math)
        if (m.block && under(m.line, m.line + 1 + static_cast<u32>(std::ranges::count(text.substr(m.from, m.to - m.from), '\n')))) return out->text = m.tex, true;
    if (!best) return false;
    *out = *best;
    return true;
}

bool note_requirement(std::string_view id) {
    const auto capital = [](char c) { return c >= 'A' && c <= 'Z'; };
    const size_t dash = id.rfind('-');
    if (dash == kNone || dash == 0 || !capital(id[0])) return false;
    for (size_t i = 0; i < dash; ++i)
        if (!capital(id[i]) && !digit(id[i]) && id[i] != '_' && (id[i] != '-' || id[i - 1] == '-')) return false;
    std::string_view n = id.substr(dash + 1);
    if (n.size() > 1 && n.back() >= 'a' && n.back() <= 'z') n.remove_suffix(1);  // ("REQ-7a")
    if (n.empty() || id[dash - 1] == '-') return false;
    for (size_t i = 0; i < n.size(); ++i)
        if (!digit(n[i]) && (n[i] != '.' || i == 0 || i + 1 == n.size() || !digit(n[i - 1]))) return false;
    return true;
}

std::string note_cell_code(std::string_view text, const NoteCell& cell) {
    std::string out;
    std::string_view code = text.substr(std::min<size_t>(cell.from, text.size()), cell.to - cell.from);
    while (!code.empty()) {
        const size_t nl = code.find('\n');
        std::string_view l = code.substr(0, nl);
        code = nl == kNone ? std::string_view() : code.substr(nl + 1);
        size_t rest = 0;
        quote_marks(l, cell.quote, 3 + cell.indent, &rest);
        l.remove_prefix(rest);
        u32 col = 0;
        while (col < cell.indent && !l.empty() && (l[0] == ' ' || l[0] == '\t')) col += l[0] == ' ' ? 1 : 4 - col % 4, l.remove_prefix(1);
        if (col > cell.indent) out.append(col - cell.indent, ' ');  // (a tab over the fence's column)
        out += l;
        if (nl != kNone) out += '\n';
    }
    return out;
}

std::vector<u32> note_cell_cuts(std::string_view text, const NoteCell& cell) {
    std::vector<u32> out;
    std::string_view code = text.substr(std::min<size_t>(cell.from, text.size()), cell.to - cell.from);
    for (u32 line = cell.line + 1; line < cell.end - (cell.closed ? 1 : 0); ++line) {
        const size_t nl = code.find('\n');
        const std::string_view l = code.substr(0, nl);
        code = nl == kNone ? std::string_view() : code.substr(nl + 1);
        size_t at = 0;
        quote_marks(l, cell.quote, 3 + cell.indent, &at);
        for (u32 col = 0; at < l.size() && (l[at] == ' ' || l[at] == '\t'); ++at) {
            col += l[at] == ' ' ? 1 : 4 - col % 4;
            if (col > cell.indent) break;
        }
        out.push_back(static_cast<u32>(at));
    }
    return out;
}

bool note_file(std::string_view path) {
    const std::string_view name = path_base(path);
    return name.size() > 3 && name[0] != '.' && str_lower(name.substr(name.size() - 3)) == ".md";
}

std::string_view note_title(std::string_view path) {
    std::string_view name = path_base(path);
    if (note_file(path)) name.remove_suffix(3);
    return name;
}

std::optional<NoteRepeat> note_repeat(std::string_view word) {
    const std::string all = str_lower(word);
    std::string_view s = all;
    NoteRepeat r;
    r.after = s.starts_with("after:");
    if (!r.after && !s.starts_with("every:")) return std::nullopt;
    s.remove_prefix(6);
    static constexpr std::string_view kDays[] = {"sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"};
    if (!r.after) {
        if (s == "weekday" || s == "weekdays") r.days = 0b0111110;
        else
            for (const std::string_view name : str_split(s, ',')) {
                const auto* const d = std::ranges::find_if(kDays, [&](std::string_view day) { return name == day || name == day.substr(0, 3); });
                if (d == std::end(kDays)) {
                    r.days = 0;
                    break;
                }
                r.days = static_cast<u8>(r.days | 1u << (d - std::begin(kDays)));
            }
        if (r.days) {
            r.unit = NoteRepeat::kNamed;
            return r;
        }
    }
    const auto number = [&](size_t most) -> std::optional<u32> {
        u32 v = 0;
        size_t n = 0;
        for (; n < s.size() && digit(s[n]); ++n)
            if (n < most) v = v * 10 + static_cast<u32>(s[n] - '0');
        if (n == 0 || n > most || v == 0) return std::nullopt;
        s.remove_prefix(n);
        return v;
    };
    if (!s.empty() && digit(s[0])) {
        const std::optional<u32> n = number(3);
        if (!n) return std::nullopt;
        r.n = *n;
    }
    static constexpr std::string_view kUnits[] = {"day", "week", "month", "year"};
    size_t u = 0;
    while (u < std::size(kUnits) && !s.starts_with(kUnits[u])) ++u;
    if (u == std::size(kUnits)) return std::nullopt;
    s.remove_prefix(kUnits[u].size());
    if (s.starts_with('s')) s.remove_prefix(1);
    r.unit = static_cast<NoteRepeat::Unit>(u);
    if (!r.after && u >= NoteRepeat::kMonth && s.starts_with('@')) {
        s.remove_prefix(1);
        const std::optional<u32> on = number(2);
        if (!on || *on > 31) return std::nullopt;
        r.on = *on;
    }
    if (!s.empty()) return std::nullopt;
    return r;
}

u32 note_effort(std::string_view s) {
    // (In hundredths of a minute, as "1.25h" may be.)
    u32 sum = 0;
    for (bool hours = false; !s.empty();) {
        u32 v = 0, part = 0;
        size_t n = 0;
        for (; n < s.size() && digit(s[n]); ++n)
            if (n < 4) v = v * 10 + static_cast<u32>(s[n] - '0');
        if (n == 0 || n > 4) return 0;
        s.remove_prefix(n);
        if (s.starts_with('.')) {
            for (n = 1; n < s.size() && digit(s[n]); ++n)
                if (n < 3) part += static_cast<u32>(s[n] - '0') * (n == 1 ? 10 : 1);
            if (n == 1 || n > 3) return 0;
            s.remove_prefix(n);
        }
        if (s.starts_with('h') && !hours) {
            sum += (v * 100 + part) * 60;
            hours = true;
            s.remove_prefix(1);
        } else if (s == "m" || s == "min") {
            sum += v * 100 + part;
            break;
        } else {
            return 0;
        }
    }
    return (sum + 50) / 100;
}

bool note_date(std::string_view s) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (size_t i = 0; i < 10; ++i)
        if (i != 4 && i != 7 && !digit(s[i])) return false;
    const auto num = [&](size_t at, size_t n) {
        int v = 0;
        for (size_t i = at; i < at + n; ++i) v = v * 10 + (s[i] - '0');
        return v;
    };
    static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const int y = num(0, 4), m = num(5, 2), d = num(8, 2);
    if (m < 1 || m > 12 || d < 1) return false;
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return d <= kDays[m - 1] + (m == 2 && leap ? 1 : 0);
}

size_t note_tag_length(std::string_view s) {
    size_t i = 0;
    bool letter = false;
    while (i < s.size()) {
        const char c = s[i];
        if (alpha(c)) {
            letter = true;
            ++i;
        } else if (digit(c) || c == '_' || c == '-') {
            ++i;
        } else if (c == '/') {
            if (i == 0 || i + 1 >= s.size() || s[i + 1] == '/') break;
            ++i;
        } else if (static_cast<unsigned char>(c) >= 0x80) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data() + i), s.size() - i);
            // (not spaces, dashes, quotes and the like, nor what is no character)
            if (d.cp < 0xC0 || d.cp == 0xD7 || d.cp == 0xF7 || d.cp == 0xFFFD || (d.cp >= 0x2000 && d.cp < 0x2070) || (d.cp >= 0x3000 && d.cp < 0x3004) ||
                (d.cp >= 0x3008 && d.cp < 0x3021) || (d.cp >= 0xFF00 && d.cp < 0xFF10))
                break;
            letter = true;
            i += d.len;
        } else {
            break;
        }
    }
    while (i > 0 && s[i - 1] == '/') --i;
    return letter ? i : 0;
}

}  // namespace blit
