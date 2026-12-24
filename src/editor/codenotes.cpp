#include "codenotes.hpp"

#include <algorithm>
#include <cstring>
#include <random>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr size_t kLongMark = 400;  // (a mark's bytes at most: how far back its [[ is looked for)

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }
bool id_char(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
std::string_view trimmed(std::string_view s) { return str_trim(s, " \t\r"); }

std::vector<std::string_view> lines_of(std::string_view s) {
    std::vector<std::string_view> out;
    for (size_t nl; (nl = s.find('\n')) != kNone; s.remove_prefix(nl + 1)) out.push_back(s.substr(0, nl));
    out.push_back(s);
    return out;
}

// A line that only draws: "-----", "=*=*=".
bool ruler(std::string_view line) {
    line = trimmed(line);
    return line.size() >= 3 && line.find_first_not_of("-=*~#_+/%") == kNone;
}

// A line comment's line without its marker, nor what documentation tools
// want after it ("///", "//!", "//!<", "##", "---").
std::string_view unmarked(std::string_view line, std::string_view marker) {
    line = trimmed(line);
    if (line.starts_with(marker)) line.remove_prefix(marker.size());
    while (line.starts_with(marker.back())) line.remove_prefix(1);
    const auto ends = [&](size_t at) { return at >= line.size() || blank(line[at]); };
    if (line.starts_with('!') && (ends(1) || line[1] == '<')) line.remove_prefix(1);
    if (line.starts_with('<') && ends(1)) line.remove_prefix(1);
    return line;
}

// The blanks all the lines from `first` on that say something start with, taken off.
void undent(std::vector<std::string_view>& lines, size_t first) {
    size_t least = kNone;
    for (size_t i = first; i < lines.size(); ++i)
        if (const size_t in = lines[i].find_first_not_of(" \t\r"); in != kNone && !ruler(lines[i])) least = std::min(least, in);
    if (least == kNone) return;
    for (size_t i = first; i < lines.size(); ++i) lines[i].remove_prefix(std::min(least, lines[i].size()));
}

// A line as Markdown: a word with a # in front (#include, #if) would be a tag there.
std::string untagged(std::string_view line, bool* fence) {
    if (trimmed(line).starts_with("```")) *fence = !*fence;
    if (*fence || line.starts_with("    ") || line.starts_with('\t')) return std::string(line);
    std::string out;
    bool code = false;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '`') code = !code;
        if (line[i] == '#' && !code && i + 1 < line.size() && letter(line[i + 1]) && (i == 0 || blank(line[i - 1]) || line[i - 1] == '(')) out += '\\';
        out += line[i];
    }
    return out;
}

std::string said(std::vector<std::string_view> lines) {
    std::string out;
    bool fence = false, gap = false;
    for (const std::string_view l : lines) {
        std::string kept;
        size_t from = 0;
        const std::vector<CodeNoteMark> marks = code_note_marks(l);
        for (const CodeNoteMark& m : marks) kept += l.substr(from, m.from - from), from = m.to;
        kept += l.substr(from);
        while (!kept.empty() && blank(kept.back())) kept.pop_back();
        if (kept.empty() || (!fence && ruler(kept))) {
            gap = gap || marks.empty();  // (a line that was only a link to a note is no gap)
            continue;
        }
        if (!out.empty()) out += gap ? "\n\n" : "\n";
        gap = false;
        out += untagged(kept, &fence);
    }
    return out;
}

std::string block_text(std::string_view body) {
    // ("/**", "/*!", and the last stars of "**/")
    size_t lead = body.find_first_not_of('*');
    if (lead == kNone) return {};
    if (body[lead] == '!') ++lead;
    if (lead < body.size() && (blank(body[lead]) || body[lead] == '\n' || body[lead] == '<')) body.remove_prefix(lead + (body[lead] == '<' ? 1 : 0));
    while (body.ends_with('*')) body.remove_suffix(1);
    std::vector<std::string_view> lines = lines_of(body);
    lines[0] = trimmed(lines[0]);
    // (A star down the left of every line is the comment's, not a list's.)
    bool stars = lines.size() > 1;
    for (size_t i = 1; i < lines.size(); ++i)
        if (const std::string_view t = trimmed(lines[i]); !t.empty()) stars = stars && t[0] == '*';
    if (stars)
        for (size_t i = 1; i < lines.size(); ++i)
            if (const size_t at = lines[i].find('*'); at != kNone) lines[i].remove_prefix(at + 1);
    undent(lines, 1);
    return said(std::move(lines));
}

std::string escaped_path(std::string_view path) {
    std::string out;
    for (const char c : path) out += c == '#' ? "%23" : c == '%' ? "%25" : c == '<' ? "%3C" : c == '>' ? "%3E" : std::string(1, c);
    return out;
}

std::string read_path(std::string_view s) {
    const auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) out += static_cast<char>(hex(s[i + 1]) * 16 + hex(s[i + 2])), i += 2;
        else out += s[i];
    }
    return out;
}

// Digits read, and taken off the front of s.
bool number(std::string_view* s, u64* out) {
    size_t n = 0;
    *out = 0;
    for (; n < s->size() && n < 12 && (*s)[n] >= '0' && (*s)[n] <= '9'; ++n) *out = *out * 10 + static_cast<u64>((*s)[n] - '0');
    s->remove_prefix(n);
    return n > 0;
}

}  // namespace

// ---------------------------------------------------------------- the comment

std::optional<CodeComment> code_comment_at(std::string_view text, const CodeStyle& style, u64 at) {
    if (!*style.line && !*style.open) return {};
    at = std::min<u64>(at, text.size());
    const size_t before = at ? text.rfind('\n', at - 1) : kNone;
    const u64 line_from = before == kNone ? 0 : before + 1, line_to = std::min(text.find('\n', at), text.size());
    struct Run {
        u64 from = 0, to = 0;
        u64 last = 0;  // (the line its last comment is on)
        u64 col = 0;
        bool block = false, code_before = false;
    };
    std::optional<Run> run, best;
    // Kept if it is the one: with the byte in it, else the first on the line.
    const auto done = [&] {
        if (run && run->from <= line_to && run->to >= line_from && (!best || (run->from <= at && at <= run->to))) best = run;
        run.reset();
    };
    CodeLexer lex(text, style);
    u64 line = 0, start = 0;
    bool code = false;
    for (CodeToken t; (t = lex.next()).kind != CodeToken::kEnd;) {
        const std::string_view all = text.substr(t.s, t.e - t.s);
        if (t.comment() && !(t.s == 0 && all.starts_with("#!"))) {
            const bool block = t.kind == CodeToken::kComment;
            if (run && !run->block && !block && !code && run->last + 1 == line && run->col == t.s - start) {
                run->to = t.e, run->last = line;
            } else {
                done();
                if (t.s > line_to) break;
                run = Run{t.s, t.e, line, t.s - start, block, code};
            }
        } else if (!t.blank()) {
            code = true;
        }
        if (const size_t nl = all.rfind('\n'); nl != kNone) {
            line += static_cast<u64>(std::ranges::count(all, '\n'));
            start = t.s + nl + 1;
            code = !t.blank() && nl + 1 < all.size();
        }
    }
    done();
    if (!best) return {};
    CodeComment c;
    c.from = best->from, c.to = best->to, c.block = best->block, c.code_before = best->code_before;
    c.code_after = c.block && !trimmed(text.substr(c.to, std::min(text.find('\n', c.to), text.size()) - c.to)).empty();
    std::string_view body = text.substr(c.from, c.to - c.from);
    if (c.block) {
        body.remove_prefix(std::strlen(style.open));
        if (body.ends_with(style.close)) body.remove_suffix(std::strlen(style.close));
        c.text = block_text(body);
    } else {
        std::vector<std::string_view> lines = lines_of(body);
        for (std::string_view& l : lines) l = unmarked(l, style.line);
        undent(lines, 0);
        c.text = said(std::move(lines));
    }
    return c;
}

// ---------------------------------------------------------------- the mark

std::string code_note_id() {
    static constexpr std::string_view kOf = "abcdefghijkmnpqrstuvwxyz23456789";  // (none that is taken for another)
    std::random_device random;
    std::string out;
    for (int i = 0; i < 6; ++i) out += kOf[random() % kOf.size()];
    return out;
}

std::string code_note_mark(std::string_view name, std::string_view id) { return "[[" + std::string(name) + "#^" + std::string(id) + "]]"; }

std::vector<CodeNoteMark> code_note_marks(std::string_view text) {
    std::vector<CodeNoteMark> out;
    size_t counted = 0;
    u32 line = 0;
    for (size_t at = text.find("#^"); at != kNone; at = text.find("#^", at + 2)) {
        size_t end = at + 2;
        while (end < text.size() && id_char(text[end])) ++end;
        if (end - at - 2 < 4 || end - at - 2 > 16 || !text.substr(end).starts_with("]]")) continue;
        const size_t from = at - std::min(at, kLongMark), open = text.substr(from, at - from).rfind("[[");
        if (open == kNone) continue;
        const std::string_view name = text.substr(from + open + 2, at - from - open - 2);
        if (name.find_first_of("[]\n") != kNone) continue;
        CodeNoteMark m;
        m.from = from + open, m.to = end + 2;
        line += static_cast<u32>(std::ranges::count(text.substr(counted, m.from - counted), '\n'));
        counted = m.from;
        m.line = line;
        m.name = name, m.id = text.substr(at + 2, end - at - 2);
        out.push_back(std::move(m));
    }
    return out;
}

std::optional<TextChange> code_note_edit(std::string_view text, const CodeStyle& style, const CodeComment& c, const std::string& mark, bool move) {
    // (Lua's --[[ ]] would end at the mark's own brackets.)
    const bool holds = *style.open && !style.own_lines && mark.find(style.close) == kNone;
    const std::string block = holds ? std::string(style.open) + " " + mark + " " + style.close : std::string();
    const std::string plain = *style.line ? std::string(style.line) + " " + mark : block;
    const size_t nl = c.from ? text.rfind('\n', c.from - 1) : kNone;
    const u64 start = nl == kNone ? 0 : nl + 1;
    const std::string_view before = text.substr(start, c.from - start);
    const std::string indent(before.substr(0, std::min(before.size(), before.find_first_not_of(" \t"))));
    const size_t first_end = text.find('\n', start);
    const std::string eol = first_end != kNone && first_end > 0 && text[first_end - 1] == '\r' ? "\r\n" : "\n";
    if (plain.empty()) return {};
    if (move) {
        if (!c.code_after) return TextChange{c.from, c.to, plain};
        if (holds) return TextChange{c.from, c.to, block};
        return TextChange{start, c.to, indent + plain + eol + std::string(before)};  // (on a line of its own, above)
    }
    if (!c.code_before && !c.code_after) return TextChange{c.to, c.to, eol + indent + plain};
    if (!c.block) return TextChange{c.to, c.to, " " + mark};
    const std::string_view all = text.substr(c.from, c.to - c.from);
    if (!holds || !all.ends_with(style.close)) return TextChange{start, start, indent + plain + eol};
    u64 end = c.to - std::strlen(style.close);
    while (end > c.from && blank(text[end - 1])) --end;
    return TextChange{end, end, " " + mark};
}

// ---------------------------------------------------------------- the note's side

std::string code_note_entry(std::string_view path, u64 line, std::string_view id, std::string_view text) {
    std::string name;
    for (const char c : path.substr(path.find_last_of('/') + 1)) {
        if (std::strchr("[]\\*_`<", c)) name += '\\';
        name += c;
    }
    std::string to = escaped_path(path) + "#L" + std::to_string(line + 1) + "&note=" + std::string(id);
    if (to.find_first_of(" ()\\") != std::string::npos) to = "<" + to + ">";
    return "[" + name + "](" + to + ")\n\n" + std::string(text) + "\n";
}

std::string note_part_after(std::string_view have, std::string_view part) {
    const std::string_view gap = have.empty() || have == "\n" || have.ends_with("\n\n") || have.ends_with("\n\r\n") ? "" : have.ends_with('\n') ? "\n" : "\n\n";
    return std::string(gap) + std::string(part);
}

bool code_note_place(std::string_view target, std::string_view heading, CodeNotePlace* out) {
    u64 line = 0;
    if (const size_t hash = target.rfind('#'); heading.empty() && hash != kNone) heading = target.substr(hash + 1), target = target.substr(0, hash);  // (another machine's: read as an address, whole)
    if (target.empty() || !heading.starts_with('L')) return false;
    heading.remove_prefix(1);
    if (!number(&heading, &line) || !heading.starts_with("&note=")) return false;
    heading.remove_prefix(6);
    if (heading.empty() || !std::ranges::all_of(heading, id_char)) return false;
    out->path = read_path(target);
    out->line = line ? line - 1 : 0;
    out->id = heading;
    return true;
}

// ---------------------------------------------------------------- the mark looked for

std::vector<std::string> code_note_search(const std::string& path, const std::string& id) {
    // (Not the home folder, nor the whole disk, read through for one line.)
    static constexpr const char* kScript = R"(f=$1 n=$2
if [ -f "$f" ]; then
  echo there
  l=$(grep -nF -e "$n" -- "$f" | head -n 1)
  if [ -n "$l" ]; then printf 'here\n%s\n' "$l"; exit; fi
fi
d=$(dirname -- "$f")
while [ ! -d "$d" ]; do d=$(dirname -- "$d"); done
cd -- "$d" || exit
if t=$(git rev-parse --show-toplevel 2>/dev/null) && [ -n "$t" ]; then
  cd -- "$t" || exit
  printf 'in %s\n' "$t"
  git -c core.quotePath=false grep -nIF --untracked --no-color -e "$n" | head -n 1
elif [ "$d" != / ] && [ "$d" != "$HOME" ]; then
  printf 'in %s\n' "$d"
  grep -rnIF -e "$n" . | head -n 1
fi
)";
    return {"sh", "-c", kScript, "sh", path, "#^" + id + "]]"};
}

CodeNoteFound code_note_found(std::string_view text, const std::string& path) {
    CodeNoteFound f;
    std::string root;
    bool here = false;
    for (std::string_view l : lines_of(text)) {
        if (here) {
            if (number(&l, &f.line) && f.line) f.path = path, --f.line;
            return f;
        }
        if (!root.empty()) {
            // PATH:LINE:TEXT
            const size_t mark = l.rfind("#^");
            if (mark == kNone) return f;
            for (size_t c = l.find(':'); c != kNone && c < mark; c = l.find(':', c + 1)) {
                std::string_view rest = l.substr(c + 1);
                u64 n = 0;
                if (!number(&rest, &n) || !n || !rest.starts_with(':')) continue;
                std::string_view name = l.substr(0, c);
                if (name.starts_with("./")) name.remove_prefix(2);
                f.path = root + (root.ends_with('/') ? "" : "/") + std::string(name), f.line = n - 1;
                break;
            }
            return f;
        }
        if (l == "there") f.there = true;
        else if (l == "here") here = true;
        else if (l.starts_with("in /")) root = l.substr(3);
    }
    return f;
}

}  // namespace blit
