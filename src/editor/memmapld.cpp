// An existing GNU ld script read as a memory map (memmap.hpp): MEMORY's
// regions, the output sections that name one, and every other statement kept
// word for word in its place, so that writing the map gives a script that
// links the same. What memmap_ld itself would fill in is taken back out.
#include <algorithm>
#include <cctype>

#include "memmap.hpp"

namespace blit {

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '$'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}

// Without its white space, to compare.
std::string bare(std::string_view s) {
    std::string out;
    for (const char c : s)
        if (!space(c)) out += c;
    return out;
}

class Reader {
public:
    Reader(std::string_view text, MemMap* m, std::vector<std::string>* left) : raw_(text), t_(text), m_(m), left_(left) {
        // (Comments blanked in a copy, so that offsets stay where they are;
        // a quote's own /* is none.)
        for (size_t i = 0; i < t_.size(); ++i) {
            if (t_[i] == '"') {
                const size_t e = t_.find('"', i + 1);
                if (e == std::string::npos) break;
                i = e;
            } else if (t_.compare(i, 2, "/*") == 0) {
                const size_t e = std::min(t_.find("*/", i + 2), t_.size() - 2) + 2;
                comments_.push_back({i, e});
                for (size_t k = i; k < e; ++k)
                    if (t_[k] != '\n') t_[k] = ' ';
                i = e - 1;
            }
        }
    }

    void read() { statements(0, t_.size(), false); }

private:
    struct Span {
        size_t from, to;
    };

    u32 line_of(size_t at) const { return 1 + static_cast<u32>(std::count(raw_.begin(), raw_.begin() + static_cast<std::ptrdiff_t>(std::min(at, raw_.size())), '\n')); }
    size_t skip(size_t i, size_t end) const {
        while (i < end && space(t_[i])) ++i;
        return i;
    }
    size_t name_end(size_t i, size_t end) const {
        while (i < end && ident(t_[i])) ++i;
        return i;
    }
    // Past the bracket that closes the one at `open` (quotes stepped over).
    size_t past(size_t open, size_t end) const {
        const char a = t_[open], b = a == '(' ? ')' : '}';
        int depth = 0;
        for (size_t i = open; i < end; ++i) {
            if (t_[i] == '"') {
                const size_t e = t_.find('"', i + 1);
                if (e == std::string::npos) return end;
                i = e;
            } else if (t_[i] == a) {
                ++depth;
            } else if (t_[i] == b && --depth == 0) {
                return i + 1;
            }
        }
        return end;
    }

    void lost(size_t at, size_t end, const char* what) {
        std::string s(trim(raw_.substr(at, std::min(end, raw_.find('\n', at)) - at)));
        if (left_) left_->push_back("line " + std::to_string(line_of(at)) + ", " + what + ": " + s);
    }
    MemItem item(u8 kind, size_t from, size_t to) const {
        MemItem it;
        it.kind = kind;
        it.line = line_of(from), it.last = line_of(to ? to - 1 : 0);
        it.at_byte = static_cast<u32>(from), it.end_byte = static_cast<u32>(to);
        return it;
    }
    // The comments up to `at`: a line of the map each line (blit's own first line left out).
    void comments(size_t at) {
        for (; next_ < comments_.size() && comments_[next_].from < at; ++next_) {
            const Span c = comments_[next_];
            const std::string_view in = raw_.substr(c.from + 2, c.to - c.from - (raw_.substr(c.from, c.to - c.from).ends_with("*/") ? 4 : 2));
            if (memmap_generated(raw_.substr(c.from, c.to - c.from))) continue;
            for (size_t p = 0; p <= in.size();) {
                const size_t nl = std::min(in.find('\n', p), in.size());
                std::string_view l = trim(in.substr(p, nl - p));
                while (!l.empty() && l.front() == '*') l = trim(l.substr(1));
                while (!l.empty() && l.back() == '*') l = trim(l.substr(0, l.size() - 1));
                p = nl + 1;
                if (l.empty()) continue;
                MemItem it = item(MemItem::kComment, c.from, c.to);
                it.body = std::string(l);
                m_->items.push_back(std::move(it));
            }
        }
    }
    void passed(size_t at) {  // (those inside what was kept word for word: with it)
        while (next_ < comments_.size() && comments_[next_].from < at) ++next_;
    }

    void script(size_t from, size_t to) {
        MemItem it = item(MemItem::kScript, from, to);
        // (Lines after the first lose what the first is indented by.)
        size_t col = 0;
        while (from > col && (raw_[from - col - 1] == ' ' || raw_[from - col - 1] == '\t')) ++col;
        const std::string_view s = trim(raw_.substr(from, to - from));
        for (size_t p = 0; p < s.size();) {
            const size_t nl = std::min(s.find('\n', p), s.size());
            std::string_view l = s.substr(p, nl - p);
            for (size_t k = 0; p && k < col && !l.empty() && (l.front() == ' ' || l.front() == '\t'); ++k) l.remove_prefix(1);
            while (!l.empty() && space(l.back())) l.remove_suffix(1);
            it.body += (p ? "\n" : "") + std::string(l);
            p = nl + 1;
        }
        m_->items.push_back(std::move(it));
        passed(to);
    }

    // From i to end: ld's statements, SECTIONS' own if `inside`.
    void statements(size_t i, size_t end, bool inside) {
        while ((i = skip(i, end)) < end) {
            comments(i);
            if (t_[i] == ';' || t_[i] == '}') {
                ++i;
                continue;
            }
            if (t_[i] == '#') {  // (the preprocessor's: its line)
                const size_t nl = std::min(t_.find('\n', i), end);
                script(i, nl);
                i = nl;
                continue;
            }
            const size_t w = name_end(i, end);
            const std::string_view word = std::string_view(t_).substr(i, w - i);
            size_t n = skip(w, end);
            const char c = n < end ? t_[n] : '\0';
            if (!inside && c == '{' && (word == "MEMORY" || word == "SECTIONS")) {
                const size_t close = past(n, end);
                if (word == "MEMORY") memory(n + 1, close - 1);
                else statements(n + 1, close - 1, true);
                i = close;
                continue;
            }
            const bool sets = !word.empty() && (c == '=' || (std::string_view("+-*/&|<>").find(c) != std::string_view::npos && t_.find('=', n) < std::min(n + 3, end)));
            if (sets) {
                const size_t semi = std::min(t_.find(';', n), end);
                if (c == '=' && word != ".") {
                    MemItem it = item(MemItem::kConst, i, semi);
                    it.name = std::string(word);
                    it.size.text = std::string(trim(std::string_view(t_).substr(n + 1, semi - n - 1)));
                    std::ranges::replace(it.size.text, '\n', ' ');
                    if (ld_expression(it.size.text) == it.size.text.size()) m_->items.push_back(std::move(it)), passed(semi);
                    else script(i, std::min(semi + 1, end));
                } else {
                    script(i, std::min(semi + 1, end));
                }
                i = std::min(semi + 1, end);
                continue;
            }
            if (word == "INCLUDE") {
                const size_t nl = std::min(t_.find('\n', n), end);
                script(i, nl);
                i = nl;
                continue;
            }
            if (c == '(') {  // a command: ASSERT(...), KEEP..., or a section with its type: .bss (NOLOAD) :
                const size_t after = past(n, end);
                size_t next = skip(after, end);
                if (!inside || next >= end || t_[next] != ':') {
                    if (next < end && t_[next] == ';') ++next;
                    else next = after;
                    script(i, next);
                    i = next;
                    continue;
                }
            }
            if (inside) {
                i = section(i, end);
                continue;
            }
            // Another block (PHDRS { ... }), or words up to a ;.
            size_t to = i;
            while (to < end && t_[to] != '{' && t_[to] != ';' && t_[to] != '\n') ++to;
            to = to < end && t_[to] == '{' ? past(to, end) : std::min(to + 1, end);
            script(i, to);
            i = to;
        }
        comments(end);
    }

    void memory(size_t i, size_t end) {
        while ((i = skip(i, end)) < end) {
            comments(i);
            if (t_[i] == ',' || t_[i] == ';') {
                ++i;
                continue;
            }
            const size_t from = i, w = name_end(i, end);
            const size_t nl = std::min(t_.find('\n', i), end);
            MemItem it;
            it.name = std::string(std::string_view(t_).substr(i, w - i));
            i = skip(w, end);
            if (i < end && t_[i] == '(') {
                const size_t close = past(i, end);
                it.attrs = bare(std::string_view(t_).substr(i + 1, close - i - 2));
                i = skip(close, end);
            }
            bool ok = !it.name.empty() && i < end && t_[i] == ':';
            for (const bool origin : {true, false}) {
                if (!ok) break;
                i = skip(i + 1, end);
                const size_t k = name_end(i, end);
                const std::string_view key = std::string_view(t_).substr(i, k - i);
                ok = origin ? key == "ORIGIN" || key == "org" || key == "o" : key == "LENGTH" || key == "len" || key == "l";
                i = skip(k, end);
                ok = ok && i < end && t_[i] == '=';
                if (!ok) break;
                i = skip(i + 1, end);
                const size_t n = ld_expression(std::string_view(t_).substr(i, end - i));
                ok = n != 0;
                (origin ? it.at : it.size).text = std::string(trim(std::string_view(t_).substr(i, n)));
                i += n;
                if (origin) i = skip(i, end), ok = ok && i < end && t_[i] == ',';
            }
            if (!ok) {
                lost(from, end, "not a region");
                i = nl;
                continue;
            }
            const MemItem place = item(MemItem::kRegion, from, i);
            it.kind = place.kind, it.line = place.line, it.last = place.last, it.at_byte = place.at_byte, it.end_byte = place.end_byte;
            // A comment on its own line is its note.
            const size_t eol = std::min(t_.find('\n', i), end);
            if (next_ < comments_.size() && comments_[next_].from >= i && comments_[next_].to <= eol) {
                it.note = std::string(trim(raw_.substr(comments_[next_].from + 2, comments_[next_].to - comments_[next_].from - 4)));
                std::ranges::replace(it.note, '"', '\'');
                ++next_;
            }
            m_->items.push_back(std::move(it));
        }
        comments(end);
    }

    // An output section at i: past it. One in no region (.comment 0 : ...,
    // /DISCARD/), or that is no such thing, is kept as it is written.
    size_t section(size_t i, size_t end) {
        size_t open = i;
        while (open < end && t_[open] != '{' && t_[open] != ';') ++open;
        if (open >= end || t_[open] == ';') {
            const size_t to = std::min(open + 1, end);
            script(i, to);
            return to;
        }
        const size_t close = past(open, end);
        size_t to = close;
        MemItem it = item(MemItem::kSection, i, close);
        size_t n = i;
        while (n < open && !space(t_[n]) && t_[n] != ':' && t_[n] != '(') ++n;
        it.name = std::string(std::string_view(t_).substr(i, n - i));
        size_t colon = n;
        for (int depth = 0; colon < open; ++colon) {
            if (t_[colon] == '(') ++depth;
            else if (t_[colon] == ')') --depth;
            else if (t_[colon] == ':' && !depth) break;
        }
        // After its }: > REGION, AT> REGION, then :header and =fill.
        size_t at = skip(to, end);
        auto region = [&](std::string* out) {
            at = skip(at + 1, end);
            const size_t e = name_end(at, end);
            *out = std::string(std::string_view(t_).substr(at, e - at));
            to = at = e;
            at = skip(at, end);
        };
        if (at < end && t_[at] == '>') region(&it.region);
        if (at + 1 < end && t_[at] == 'A' && t_[at + 1] == 'T') {
            const size_t gt = skip(at + 2, end);
            if (gt < end && t_[gt] == '>') at = gt, region(&it.load);
        }
        const size_t tail = at;
        while (at < end && (t_[at] == ':' || t_[at] == '=')) {
            const bool fill = t_[at] == '=';
            at = skip(at + 1, end);
            const size_t k = fill ? at + ld_expression(std::string_view(t_).substr(at, end - at)) : name_end(at, end);
            if (k == at) break;
            to = k, at = skip(k, end);
        }
        if (to > tail) it.tail = std::string(trim(std::string_view(t_).substr(tail, to - tail)));
        if (at < end && t_[at] == ',') to = at + 1;
        if (it.region.empty() || it.name.empty() || colon == open) {
            script(i, to);
            return to;
        }
        std::string_view before = trim(std::string_view(t_).substr(n, colon - n));
        if (before.ends_with(')')) {  // (its type, unless that is the end of its address: ALIGN(8))
            const size_t p = before.rfind('(');
            const std::string_view in = trim(before.substr(p + 1, before.size() - p - 2)), ahead = trim(before.substr(0, p));
            const bool type = in.starts_with("TYPE") || in.starts_with("READONLY") || in == "NOLOAD" || in == "DSECT" || in == "COPY" || in == "INFO" || in == "OVERLAY";
            if (type) it.type = std::string(in), before = ahead;
        }
        it.at.text = std::string(before);
        const std::string_view after = trim(std::string_view(t_).substr(colon + 1, open - colon - 1));
        if (after.starts_with("ALIGN(") && after.find(')') == after.size() - 1) it.align.text = std::string(trim(after.substr(6, after.size() - 7)));
        else it.head = std::string(after);
        // (What the map's words cannot say is kept as ld's.)
        const bool said = (it.at.text.empty() || ld_expression(it.at.text) == it.at.text.size()) && (it.head + it.tail + it.type).find_first_of("\"\n") == std::string::npos;
        if (!said) {
            script(i, to);
            return to;
        }
        it.has_body = true;
        it.body = lines(raw_.substr(open + 1, close - open - 2));
        it.last = line_of(to - 1), it.end_byte = static_cast<u32>(to);
        m_->items.push_back(std::move(it));
        passed(to);
        return to;
    }

    // A block's lines, without what they are all indented by.
    static std::string lines(std::string_view in) {
        std::vector<std::string_view> ls;
        for (size_t p = 0; p <= in.size();) {
            const size_t nl = std::min(in.find('\n', p), in.size());
            std::string_view l = in.substr(p, nl - p);
            while (!l.empty() && space(l.back())) l.remove_suffix(1);
            if (ls.empty()) l = trim(l);  // (beside the {)
            ls.push_back(l);
            p = nl + 1;
        }
        size_t by = std::string_view::npos;
        for (size_t k = 1; k < ls.size(); ++k)
            if (!ls[k].empty()) by = std::min(by, ls[k].find_first_not_of(" \t"));
        std::string out;
        for (size_t k = 0; k < ls.size(); ++k) {
            const std::string_view l = k && !ls[k].empty() ? ls[k].substr(by) : ls[k];
            if (l.empty() && (out.empty() || k + 1 == ls.size())) continue;
            out += (out.empty() ? "" : "\n") + std::string(l);
        }
        return out;
    }

    std::string_view raw_;
    std::string t_;
    MemMap* m_;
    std::vector<std::string>* left_;
    std::vector<Span> comments_;
    size_t next_ = 0;  // (the first of them not yet read)
};

// What memmap_ld writes of its own taken back out: a section's lines that
// its name gives, its load address's symbol, its size's ASSERT, OUTPUT_ARCH.
void fold(MemMap* m) {
    std::vector<bool> gone(m->items.size());
    auto scripts = [&](const std::string& want) {
        for (size_t k = 0; k < m->items.size(); ++k)
            if (m->items[k].kind == MemItem::kScript && !gone[k] && bare(m->items[k].body).starts_with(want)) return static_cast<int>(k);
        return -1;
    };
    for (const MemTarget& t : memmap_targets())
        if (const int k = scripts("OUTPUT_ARCH(" + std::string(t.arch) + ")"); k >= 0 && m->target.empty()) m->target = t.name, gone[static_cast<size_t>(k)] = true;
    for (MemItem& it : m->items) {
        if (it.kind != MemItem::kSection) continue;
        // ASSERT(SIZEOF(.text) <= 96K, "..."): its size.
        const std::string sized = "ASSERT(SIZEOF(" + it.name + ")<=";
        if (const int k = scripts(sized); k >= 0) {
            const std::string body = m->items[static_cast<size_t>(k)].body;
            const std::string_view rest = trim(std::string_view(body).substr(body.find("<=") + 2));
            if (const size_t n = ld_expression(rest); n && trim(rest.substr(n)).starts_with(',')) it.size.text = std::string(trim(rest.substr(0, n))), gone[static_cast<size_t>(k)] = true;
        }
    }
    for (MemItem& it : m->items) {
        if (it.kind != MemItem::kSection) continue;
        MemItem mine = it;
        mine.has_body = false, mine.body.clear();
        const bool room = it.name == ".stack" || it.name == ".heap" || it.body.find("*(") == std::string::npos;
        if (const size_t p = it.body.find(". += "); room && p != std::string::npos) {
            mine.size.text = std::string(trim(std::string_view(it.body).substr(p + 5, it.body.find(';', p) - p - 5)));
            mine.reserve = it.name != ".stack" && it.name != ".heap";
            if (mine.type == "NOLOAD") mine.type.clear();
        }
        bool same = false;
        for (const bool keep : {false, true}) {
            mine.keep = keep;
            if (same = bare(memmap_body(*m, mine)) == bare(it.body); same) break;
        }
        // (ALIGN(8), or none where it has an address, is what is written without one said.)
        if (!same || (it.align.text.empty() && it.at.text.empty() && it.head.empty())) continue;
        if (mine.align.text == memmap_body_align(mine)) mine.align = {};
        it = mine;
        for (size_t k = 0; k < m->items.size() && !it.load.empty(); ++k) {
            const MemItem& c = m->items[k];
            if (c.kind == MemItem::kConst && c.size.text == "LOADADDR(" + it.name + ")" && c.name.starts_with("__") && c.name.ends_with("_load")) gone[k] = true;
        }
    }
    for (size_t k = m->items.size(); k-- > 0;)
        if (gone[k]) m->items.erase(m->items.begin() + static_cast<std::ptrdiff_t>(k));
}

}  // namespace

MemMap memmap_from_ld(std::string_view text, std::vector<std::string>* left) {
    MemMap m;
    Reader(text, &m, left).read();
    fold(&m);
    memmap_evaluate(&m);
    return m;
}

}  // namespace blit
