// MATLAB's own checker's messages and fixes read (mlcheck.hpp).
#include "mlcheck.hpp"

#include <algorithm>
#include <utility>

#include "mlargs.hpp"

namespace blit {

namespace {

// Reads a pattern of words and numbers off the front of a line.
struct Reader {
    std::string_view s;
    void space() {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    }
    bool word(std::string_view w) {
        space();
        if (!s.starts_with(w)) return false;
        s.remove_prefix(w.size());
        return true;
    }
    bool number(u64* n) {
        space();
        size_t i = 0;
        u64 v = 0;
        for (; i < s.size() && i < 12 && s[i] >= '0' && s[i] <= '9'; ++i) v = v * 10 + static_cast<u64>(s[i] - '0');
        if (i == 0) return false;
        s.remove_prefix(i);
        *n = v;
        return true;
    }
    bool place(u64* line, u64* col) { return word("L") && number(line) && word("(C") && number(col); }
};

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// The text's lines, and a place in it from the checker's line and column.
class Lines {
public:
    Lines(std::string_view text, bool points) : text_(text), points_(points) {
        at_.push_back(0);
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\n') at_.push_back(i + 1);
    }
    std::pair<u64, u64> line(u64 n) const {  // (from 0: its bytes, without its end)
        n = std::min<u64>(n, at_.size() - 1);
        const u64 a = at_[n];
        u64 b = n + 1 < at_.size() ? at_[n + 1] - 1 : text_.size();
        if (b > a && text_[b - 1] == '\r') --b;
        return {a, b};
    }
    // The byte `units` UTF-16 units (or characters) into a line (its end, if it has fewer).
    u64 at(u64 n, u64 units) const {
        auto [i, end] = line(n);
        while (units > 0 && i < end) {
            const u8 c = static_cast<u8>(text_[i]);
            const u64 bytes = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4, takes = bytes == 4 && !points_ ? 2 : 1;
            i = std::min(end, i + bytes);
            units -= std::min(units, takes);
        }
        return i;
    }
    u64 count() const { return at_.size(); }

private:
    std::string_view text_;
    bool points_;
    std::vector<u64> at_;
};

bool overlap(const TextChange& a, const TextChange& b) {
    if (a.at == b.at) return true;  // (two texts put in one place: which first is not said)
    return a.at < b.to && b.at < a.to;
}

}  // namespace

std::vector<MlFinding> matlab_check_read(std::string_view said, std::string_view text, bool points) {
    const Lines lines(text, points);
    std::vector<MlFinding> out;
    std::vector<std::string_view> rows;
    for (size_t at = 0; at < said.size();) {
        const size_t nl = std::min(said.find('\n', at), said.size());
        std::string_view l = said.substr(at, nl - at);
        if (l.ends_with('\r')) l.remove_suffix(1);
        rows.push_back(l);
        at = nl + 1;
    }
    bool open = false;  // (the finding last read can be fixed: its fix's lines may follow)
    for (size_t i = 0; i < rows.size(); ++i) {
        Reader r{rows[i]};
        u64 line = 0, c0 = 0, c1 = 0;
        if (r.word("----FIX MESSAGE")) {
            const size_t gt = r.s.find('>');
            if (!open || gt == std::string_view::npos) continue;
            const std::string_view t = trimmed(r.s.substr(gt + 1));
            if (t.size() >= 2 && t.front() == '<' && t.back() == '>') out.back().fix = t.substr(1, t.size() - 2 - (t[t.size() - 2] == '.'));  // (a title: without its full stop)
            continue;
        }
        if (r.word("----CHANGE MESSAGE")) {
            u64 l1 = 0;
            if (!open || !r.place(&line, &c0) || !r.word(")") || !r.word(";") || !r.place(&l1, &c1) || !r.word(")") || !r.word(":") || !r.word("<")) continue;
            // (Its text goes on over lines where it has ends of lines in it.)
            std::string with(r.s);
            size_t last = i;
            while (!trimmed(with).ends_with('>') && last + 1 < rows.size() && last - i < 50 && !rows[last + 1].starts_with("L ") && !rows[last + 1].starts_with("----")) with += "\n" + std::string(rows[++last]);
            const size_t gt = with.rfind('>');
            if (gt == std::string::npos) continue;
            i = last;
            with.resize(gt);
            if (line == 0 || l1 < line || line > lines.count() || l1 > lines.count()) {
                open = false, out.back().changes.clear();  // (no place in this text: the rest of the fix is no use without it)
                continue;
            }
            TextChange c;
            if (line == l1 && c1 < c0) c.at = c.to = lines.at(line - 1, c0);
            else c.at = lines.at(line - 1, c0 ? c0 - 1 : 0), c.to = std::max(c.at, lines.at(l1 - 1, c1));
            c.with = std::move(with);
            out.back().changes.push_back(std::move(c));
            continue;
        }
        if (!r.place(&line, &c0)) continue;
        c1 = c0;
        if (r.word("-") && !r.number(&c1)) continue;
        if (!r.word(")") || !r.word(":")) continue;
        r.space();
        const size_t colon = r.s.find(':');
        if (colon == std::string_view::npos) continue;
        MlFinding f;
        f.id = r.s.substr(0, colon);
        if (f.id.empty() || !std::ranges::all_of(f.id, [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; })) continue;
        r.s.remove_prefix(colon + 1);
        r.space();
        u64 level = 1;
        if (r.s.size() > 3 && r.s.starts_with("ML") && r.s[2] >= '0' && r.s[2] <= '9' && r.s[3] == ':') level = static_cast<u64>(r.s[2] - '0'), r.s.remove_prefix(4);
        f.severity = level == 0 ? 3 : level == 1 ? 2 : 1;
        std::string_view m = trimmed(r.s);
        open = m.ends_with("(CAN FIX)");
        if (open) m = trimmed(m.substr(0, m.size() - 9));
        f.message = m;
        f.line = std::min<u64>(line ? line - 1 : 0, lines.count() - 1);
        const u64 a = lines.line(f.line).first;
        f.from = lines.at(f.line, c0 ? c0 - 1 : 0);
        f.to = std::max(f.from, lines.at(f.line, c1));
        if (f.from == f.to && f.from > a) f.from = f.to - 1;  // (at a line's end: its last character)
        while (f.from > a && (static_cast<u8>(text[f.from]) & 0xC0) == 0x80) --f.from;
        out.push_back(std::move(f));
    }
    for (MlFinding& f : out) {
        std::ranges::stable_sort(f.changes, {}, &TextChange::at);
        for (size_t i = 1; i < f.changes.size(); ++i)
            if (f.changes[i].at < f.changes[i - 1].to) {
                f.changes.clear();
                break;
            }
        if (f.changes.empty()) f.fix.clear();
        else if (f.fix.empty()) f.fix = f.message;
    }
    std::ranges::stable_sort(out, {}, &MlFinding::from);
    return out;
}

std::vector<TextChange> matlab_fixes(std::span<const MlFinding> found, std::string_view id, size_t* count) {
    std::vector<TextChange> out;
    size_t n = 0;
    for (const MlFinding& f : found) {
        if (f.changes.empty() || (!id.empty() && f.id != id)) continue;
        if (std::ranges::any_of(f.changes, [&](const TextChange& c) { return std::ranges::any_of(out, [&](const TextChange& o) { return overlap(c, o); }); })) continue;
        out.insert(out.end(), f.changes.begin(), f.changes.end());
        ++n;
    }
    std::ranges::stable_sort(out, {}, &TextChange::at);
    if (count) *count = n;
    return out;
}

TextChange matlab_suppress(std::string_view text, u64 line, std::string_view id, bool whole_file) {
    const Lines lines(text, false);
    const auto [a, b] = lines.line(line);
    const std::string_view l = text.substr(a, b - a);
    const std::string name = (whole_file ? "*" : "") + std::string(id);
    const size_t note = std::min(matlab_code_end(l), l.size());
    TextChange c;
    if (const size_t ok = l.find("%#ok<", note); ok != std::string_view::npos)
        if (const size_t gt = l.find('>', ok); gt != std::string_view::npos) {
            c.at = c.to = a + gt;
            c.with = (gt == ok + 5 ? "" : ",") + name;
            return c;
        }
    // (Before the line's own comment: MATLAB reads the directive at a comment's start.)
    std::string_view rest = l.substr(note);
    size_t skip = 0;
    if (rest.starts_with("...")) skip = 3;
    while (note + skip < l.size() && (l[note + skip] == ' ' || l[note + skip] == '\t')) ++skip;
    if (note + skip < l.size()) {
        c.at = c.to = a + note + skip;
        c.with = "%#ok<" + name + "> ";
        if (l[note + skip] != '%') c.with += "% ";  // (words after a "...")
        return c;
    }
    size_t end = l.size();
    while (end > 0 && (l[end - 1] == ' ' || l[end - 1] == '\t')) --end;
    c.at = a + end, c.to = b;
    c.with = (end ? " " : "") + ("%#ok<" + name + ">");
    return c;
}

std::vector<std::string> matlab_check_programs(std::string_view root) {
    std::vector<std::string> out;
    if (root.empty()) return out;
#if defined(__APPLE__)
    static constexpr std::string_view kFolders[] = {"maca64", "maci64"};
#else
    static constexpr std::string_view kFolders[] = {"glnxa64"};
#endif
    for (const std::string_view f : kFolders) out.push_back(std::string(root) + "/bin/" + std::string(f) + "/mlint");
    return out;
}

std::vector<std::string> matlab_check_argv(const std::string& program, const std::string& file) { return {program, file, "-id", "-severity", "-fix"}; }

std::string matlab_check_statement(std::string_view text, std::string_view file) {
    auto quoted = [](std::string_view s) {
        std::string q = "'";
        for (const char c : s) {
            if (c == '\'') q += '\'';
            q += c;
        }
        return q + "'";
    };
    std::string s = "disp(checkcode('-text', [ ...\n";
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        if (l.ends_with('\r')) l.remove_suffix(1);
        s += quoted(l) + " 10 ...\n";
        at = nl + 1;
    }
    return s + "], " + quoted(file) + ", '-id', '-severity', '-fix', '-string'));";
}

}  // namespace blit
