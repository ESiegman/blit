// A note as it is shown (noteembed.hpp).
#include "noteembed.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <set>
#include <utility>

#include "fsio.hpp"
#include "markdown.hpp"
#include "noteoutput.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr size_t kDeepest = 8;             // embeds in each other, at most
constexpr size_t kMostEmbeds = 400;        // and in one note, with all in those
constexpr size_t kMostText = 4u << 20;     // and as much text of them
constexpr u64 kLargestNote = 8u << 20;     // a note larger than this is not embedded
constexpr std::string_view kFrame = "[!embed]";  // (the quote it is drawn as: markdown.cpp)

bool digit(char c) { return c >= '0' && c <= '9'; }

// A path or a heading as a link's address: nothing in it that means
// something to a Markdown link, a table or an HTML attribute.
std::string address(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : s) {
        const u8 u = static_cast<u8>(c);
        if (std::isalnum(u) || u >= 0x80 || std::string_view("/-_.~").contains(c)) {
            out += c;
        } else {
            out += '%';
            out += kHex[u >> 4];
            out += kHex[u & 15];
        }
    }
    return out;
}

std::string unaddress(std::string_view s) {
    const auto hex = [](char c) { return digit(c) ? c - '0' : (c | 0x20) - 'a' + 10; };
    std::string out;
    for (size_t k = 0; k < s.size(); ++k) {
        if (s[k] == '%' && k + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[k + 1])) && std::isxdigit(static_cast<unsigned char>(s[k + 2]))) {
            out += static_cast<char>(hex(s[k + 1]) * 16 + hex(s[k + 2]));
            k += 2;
        } else {
            out += s[k];
        }
    }
    return out;
}

std::string note_address(const std::string& place, const std::string& heading) { return "note:" + address(place) + (heading.empty() ? "" : "#" + address(heading)); }
// The same of a note there is none of, by what it was called.
std::string unknown_address(const std::string& target, const std::string& heading) { return "note:?" + note_address(target, heading).substr(5); }

// The name of a place's folder with its ':' ("" the first's).
std::string_view folder_of(std::string_view place) {
    const size_t end = place.find_first_of(":/");
    return end == kNone || place[end] == '/' ? std::string_view() : place.substr(0, end + 1);
}

// A note's name as one in the note `in` is told it: with its folder's where
// that is another (`home`: the first's name).
std::string named(std::string_view place, std::string_view in, const std::string& home = {}) {
    const std::string_view folder = folder_of(place);
    const std::string title(note_title(place.substr(folder.size())));
    if (folder == folder_of(in)) return title;
    return (folder.empty() && !home.empty() ? home + ":" : std::string(folder)) + title;
}

// A heading as the preview and the pages find it by a link in the text.
std::string anchor(std::string_view heading) {
    std::string out;
    for (const char c : heading) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<u8>(c) >= 0x80) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        else if (c == ' ' || c == '-') out += '-';
    }
    return out;
}

// What links in the text call a block (a heading's anchor has no ^).
std::string block_place(std::string_view id) { return "^" + str_lower(id); }

// What a link says of the heading, or the block ("^sampling"), it names.
std::string heading_said(const std::string& heading) { return heading.starts_with('^') ? heading.substr(1) : heading; }

// "480" or "480x300": the size a picture is to have, as an <img> has it.
bool sized(std::string_view s, std::string* attributes) {
    size_t n = 0;
    while (n < s.size() && digit(s[n])) ++n;
    if (n == 0 || n > 5) return false;
    std::string out = " width=\"" + std::string(s.substr(0, n)) + "\"";
    if (n < s.size()) {
        const std::string_view tall = s.substr(n + 1);
        if (s[n] != 'x' || tall.empty() || tall.size() > 5 || !std::ranges::all_of(tall, digit)) return false;
        out += " height=\"" + std::string(tall) + "\"";
    }
    *attributes = out;
    return true;
}

// What a line is in before its own text: quotes' >s and lists' marks.
struct Inside {
    size_t text = 0;    // where its text starts
    bool mark = false;  // it starts a list's item
    std::string next;   // the same place on a line after it
};
Inside inside_of(std::string_view s) {
    Inside in;
    size_t p = 0;
    for (;;) {
        size_t q = p;
        while (q < s.size() && (s[q] == ' ' || s[q] == '\t')) ++q;
        size_t e = q;
        if (e < s.size() && s[e] == '>') {
            p = e + 1;
            continue;
        }
        if (e < s.size() && (s[e] == '-' || s[e] == '*' || s[e] == '+')) {
            ++e;
        } else {
            while (e < s.size() && digit(s[e]) && e - q < 9) ++e;
            if (e == q || e >= s.size() || (s[e] != '.' && s[e] != ')')) e = q;
            else ++e;
        }
        if (e == q || e >= s.size() || s[e] != ' ') {
            p = q;
            break;
        }
        p = e + 1;
        in.mark = true;
    }
    for (const char c : s.substr(0, p)) in.next += c == '>' || c == '\t' ? c : ' ';
    if (in.mark && p + 3 < s.size() && s[p] == '[' && s[p + 2] == ']' && s[p + 3] == ' ') p += 4;  // (a task's box)
    in.text = p;
    return in;
}

struct Writer {
    const NoteLookup& at;
    NoteShown out;
    std::vector<std::string> tail = {};  // the embedded notes' [label]: address lines, for the end (they are only read there)
    // The embeds being written, one in the other: the note each is in, and
    // where in it. One that would show that place again is not followed.
    struct Site {
        std::string path;
        u32 at = 0;
    };
    std::vector<Site> sites = {};
    size_t embeds = 0, bytes = 0;

    struct Body {
        std::vector<std::string> text;
        std::vector<u32> nos;
        void add(std::string line, u32 no) { text.push_back(std::move(line)), nos.push_back(no); }
    };
    // Something in the text written otherwise.
    struct Edit {
        enum Kind : u8 { kInLine, kPicture, kEmbed } kind = kInLine;
        u32 from = 0, to = 0;
        std::string text;  // (an embed's: what it is where it cannot be drawn, in a table)
        Body body;
    };

    void wrong(std::string what) {
        if (std::ranges::find(out.wrong, what) == out.wrong.end()) out.wrong.push_back(std::move(what));
    }
    std::string link(const std::string& said, const std::string& to) const { return at.links ? "[" + md_escape(said) + "](" + to + ")" : md_escape(said); }

    // What an embed of the note `path` shows, in its frame. False, and
    // *instead of it, when it cannot be.
    bool embed(const NoteLink& l, const std::string& path, const std::string& in, Body* body, std::string* instead) {
        const std::string name = named(path, in, at.home);
        const std::string said = name + (l.heading.empty() ? "" : " \xE2\x80\xBA " + heading_said(l.heading));
        const auto no = [&](const char* why) {
            *instead = link(said, note_address(path, l.heading)) + " *(" + why + ")*";
            wrong(said + " is not shown in " + named(in, in) + ": " + why);
            return false;
        };
        if (sites.size() > kDeepest || embeds >= kMostEmbeds || bytes > kMostText) return no("too much is embedded here to show it too");
        std::string text;
        if (!at.read(path, &text)) return no("it cannot be read");
        text = note_outputs_marked(text);
        const Note note = note_read(text);
        std::vector<u32> starts{0};
        for (size_t nl = text.find('\n'); nl != kNone; nl = text.find('\n', nl + 1)) starts.push_back(static_cast<u32>(nl + 1));
        const auto start = [&](size_t line) { return line < starts.size() ? starts[line] : static_cast<u32>(text.size()); };
        size_t first = note.front.lines, end = starts.size();
        const NoteBlock* const block = note_block(note, l.heading);
        if (block) {
            first = block->line, end = block->end;
            // (A row alone is no table: with the rest of it.)
            const auto row = [&](size_t k) { return str_trim(std::string_view(text).substr(start(k), start(k + 1) - start(k))).starts_with('|'); };
            while (block->row && first > 0 && row(first - 1)) --first;
            while (block->row && end < starts.size() && row(end)) ++end;
        } else if (!l.heading.empty()) {
            const i64 line = note_heading_line(note, l.heading);
            if (line < 0) return no(l.heading.starts_with('^') ? "it has no such block" : "it has no such heading");
            first = static_cast<size_t>(line);
            u32 level = 6;
            for (const NoteHeading& h : note.headings)
                if (h.line == first) level = h.level;
            for (const NoteHeading& h : note.headings)
                if (h.line > first && h.level <= level) end = std::min<size_t>(end, h.line);
        }
        for (const Site& s : sites)
            if (s.path == path && s.at >= start(first) && s.at < start(end)) return no("it embeds itself");
        // (Its name is over it: a heading that only says that again goes.)
        const auto line_text = [&](size_t k) { return str_trim(std::string_view(text).substr(start(k), start(k + 1) - start(k))); };
        while (first < end && line_text(first).empty()) ++first;
        for (const NoteHeading& h : note.headings)
            if (h.line == first && line_text(first).starts_with('#') && (!l.heading.empty() || str_lower(h.text) == str_lower(named(path, path)))) {
                ++first;
                break;
            }
        ++embeds, bytes += start(end) - std::min(start(first), start(end));
        if (std::ranges::find(out.embeds, path) == out.embeds.end()) out.embeds.push_back(path);
        body->add(std::string(kFrame), 0);
        body->add("**" + link(said, note_address(path, l.heading)) + "**", 0);
        body->add("", 0);
        Body of = write(text, note, path, first, end, "e" + std::to_string(embeds) + "-");
        while (!of.text.empty() && str_trim(of.text.back()).empty()) of.text.pop_back(), of.nos.pop_back();
        while (!of.text.empty() && str_trim(of.text.front()).empty()) of.text.erase(of.text.begin()), of.nos.erase(of.nos.begin());
        if (of.text.empty()) of.add("*(nothing in it yet)*", 0);
        // (An item far in, in lists that are not here, starts at the edge.)
        if (block)
            if (const size_t far = std::min(of.text[0].find_first_not_of(' '), of.text[0].size()))
                for (std::string& s : of.text) s.erase(0, std::min(far, std::min(s.find_first_not_of(' '), s.size())));
        for (std::string& s : of.text) body->add(std::move(s), 0);
        return true;
    }

    // The end of a Markdown link's address (its #heading with it).
    static u32 address_end(std::string_view text, const NoteLink& l) {
        const bool angled = l.name_from > 0 && text[l.name_from - 1] == '<';
        u32 e = std::max(l.name_from, l.name_to);
        while (e < text.size() && e < l.to && text[e] != '\n' && (angled ? text[e] != '>' : text[e] != ' ' && text[e] != '\t' && text[e] != ')')) ++e;
        return e;
    }

    // One link of the note `path` as it is shown (`mine`: of the note shown,
    // not of one embedded in it). False: it stays as it is.
    bool link_edit(std::string_view text, const NoteLink& l, const std::string& path, bool mine, Edit* e) {
        e->from = l.from, e->to = l.to;
        const std::string note = l.outside() ? std::string() : at.note(l, path);
        const bool picture = l.embed && note.empty() && !l.target.empty() && at.picture(l.target);
        const std::string file = note.empty() && !l.outside() && !l.target.empty() ? at.file(l, path) : std::string();
        const bool a_file = !l.target.empty() && !note_file(l.target) && path_base(l.target).find('.') != kNone;  // (a file's name, not a note's)
        if (picture && file.empty()) out.missing = true;
        if (l.embed && !note.empty()) {
            std::string instead;
            sites.push_back({path, l.from});
            e->kind = embed(l, note, path, &e->body, &instead) ? Edit::kEmbed : Edit::kInLine;
            sites.pop_back();
            e->text = e->kind == Edit::kEmbed ? link(named(note, path, at.home) + (l.heading.empty() ? "" : " \xE2\x80\xBA " + heading_said(l.heading)), note_address(note, l.heading)) : instead;
            return true;
        }
        if (l.wiki) {
            std::string size;
            const bool has_size = sized(l.text, &size);
            if (picture) {
                std::string alt = has_size || l.text.empty() ? l.target : l.text;
                if (const size_t bar = l.text.rfind('|'); bar != kNone && sized(std::string_view(l.text).substr(bar + 1), &size)) alt = l.text.substr(0, bar);  // (|what it shows|480)
                std::erase_if(alt, [](char c) { return std::string_view("\"<>&").contains(c); });
                e->kind = Edit::kPicture;
                e->text = "<img src=\"" + address(file.empty() ? l.target : file) + "\"" + size + " alt=\"" + alt + "\">";
                return true;
            }
            const std::string said = !l.text.empty() && !(l.embed && has_size) ? l.text : l.target.empty() ? heading_said(l.heading) : l.target + (l.heading.empty() ? "" : ", " + heading_said(l.heading));
            if (l.target.empty() && mine) e->text = "[" + md_escape(said) + "](#" + (l.heading.starts_with('^') ? block_place(heading_said(l.heading)) : anchor(l.heading)) + ")";
            else if (!file.empty()) e->text = link(said, address(file) + (l.heading.empty() ? "" : "#" + address(l.heading)));
            else e->text = link(said, note.empty() ? unknown_address(l.target, l.heading) : note_address(note, l.heading));
            if (const std::string shut = l.embed && note.empty() && file.empty() && at.shut ? at.shut(l, path) : std::string(); !shut.empty()) {
                e->text += " *(" + md_escape(shut) + ")*";
                wrong(l.target + " is not shown in " + named(path, path) + ": " + shut);
            } else if (l.embed && note.empty() && file.empty() && at.sure) {
                e->text += a_file ? " *(there is no such file)*" : " *(there is no such note)*";
                wrong((a_file ? "there is no file " : "there is no note ") + l.target);
            }
            return true;
        }
        // Markdown's own: its address alone, where it is another now.
        if (l.outside() || l.name_from < l.from) return false;
        const u32 end = address_end(text, l);
        std::string to;
        if (!note.empty()) {
            if (!at.links || (mine && l.target.empty())) return false;
            to = note_address(note, l.heading);
        } else if (const std::string folder(folder_of(path)), come = note_file(l.target) && !mine && at.links ? note_target_path(l.target, path.substr(folder.size()), {}) : std::string(); !come.empty()) {
            to = note_address(folder + come, l.heading);  // (one for a note to come)
        } else if (!file.empty()) {
            if (mine && !picture) return false;
            to = address(file) + (l.heading.empty() ? "" : "#" + address(l.heading));
        }
        if (picture) {
            e->kind = Edit::kPicture;
            const u32 from = to.empty() ? l.to : l.name_from;
            e->text = std::string(text.substr(l.from, from - l.from)) + to + std::string(to.empty() ? std::string_view() : text.substr(end, l.to - end));
            return true;
        }
        if (to.empty()) return false;
        e->from = l.name_from, e->to = end, e->text = to;
        return true;
    }

    // An embedded note's [labels] and [^footnotes] as its own: `mark` put
    // before each, so that another note's of the same name are others.
    void labels(std::string_view text, const Note& note, u32 from, u32 to, const std::string& mark, std::vector<Edit>* edits, std::string* more) {
        std::vector<std::pair<u32, u32>> shut = note.verbatim;
        for (const NoteCell& c : note.cells) shut.emplace_back(c.from, c.to);
        for (const NoteMath& m : note.math) shut.emplace_back(m.from, m.to);
        std::ranges::sort(shut);
        // Those defined, and where: a line "[label]: address".
        std::set<std::string> defined;
        std::vector<std::pair<u32, u32>> lines;
        for (size_t s = 0; s < text.size();) {
            const size_t nl = std::min(text.find('\n', s), text.size());
            const std::string_view l = str_trim(text.substr(s, nl - s));
            const bool code = std::ranges::any_of(shut, [&](const auto& r) { return s >= r.first && s < r.second; });
            if (const size_t close = l.find("]:"); !code && l.starts_with('[') && close != kNone && close > 1 && l[1] != '^') {
                defined.insert(str_lower(l.substr(1, close - 1)));
                lines.emplace_back(static_cast<u32>(s), static_cast<u32>(nl));
                // (Its address as any link's, in write; but one right under other text is no link of the note's.)
                if (std::ranges::none_of(note.links, [&](const NoteLink& k) { return k.from >= s && k.from < nl; })) tail.push_back("[" + mark + std::string(l.substr(1)));
            }
            s = nl + 1;
        }
        for (const auto& [a, b] : lines)  // (their lines go to the end, to be read there)
            if (a >= from && a < to) edits->push_back({Edit::kInLine, a, b, "", {}});
        std::vector<std::string> notes;  // the footnotes it refers to
        const auto scan = [&](u32 a, u32 b, bool keep) {
            size_t next = 0;
            for (size_t i = text.find('[', a); i != kNone && i < b; i = text.find('[', i + 1)) {
                while (next < shut.size() && shut[next].second <= i) ++next;
                if (next < shut.size() && i >= shut[next].first) continue;
                if (i > 0 && (text[i - 1] == '\\' || text[i - 1] == '[')) continue;
                const size_t close = text.find_first_of("]\n", i + 1);
                if (close == kNone || text[close] != ']' || close == i + 1) continue;
                const std::string_view label = text.substr(i + 1, close - i - 1);
                const char after = close + 1 < text.size() ? text[close + 1] : '\0';
                if (label[0] == '^') {
                    if (label.size() < 2) continue;
                    notes.push_back(str_lower(label.substr(1)));
                    if (keep) edits->push_back({Edit::kInLine, static_cast<u32>(i + 2), static_cast<u32>(i + 2), mark, {}});
                } else if (keep && after != '(' && after != ':') {
                    if (after == '[') {  // ([text][label], or [label][])
                        const size_t end = text.find_first_of("]\n", close + 2);
                        if (end == kNone || text[end] != ']') continue;
                        const std::string_view named = end == close + 2 ? label : text.substr(close + 2, end - close - 2);
                        if (defined.contains(str_lower(named)))
                            edits->push_back({Edit::kInLine, static_cast<u32>(close + 2), static_cast<u32>(end), mark + std::string(named), {}});
                        i = end;
                    } else if (defined.contains(str_lower(label))) {
                        edits->push_back({Edit::kInLine, static_cast<u32>(close + 1), static_cast<u32>(close + 1), "[" + mark + std::string(label) + "]", {}});
                    }
                }
            }
        };
        scan(from, to, true);
        // What the footnotes of a section say, when that is outside it.
        for (size_t k = 0; k < notes.size() && k < 1000; ++k) {
            for (size_t s = 0; s < text.size();) {
                const size_t nl = std::min(text.find('\n', s), text.size());
                std::string_view l = text.substr(s, nl - s);
                const size_t here = s;
                s = nl + 1;
                if (here >= from && here < to) continue;
                if (!str_lower(l.substr(0, notes[k].size() + 4)).starts_with("[^" + notes[k] + "]:")) continue;
                *more += "\n[^" + mark + std::string(l.substr(2)) + "\n";
                while (s < text.size()) {  // (and its lines indented under it)
                    const size_t e = std::min(text.find('\n', s), text.size());
                    l = text.substr(s, e - s);
                    if (!l.starts_with("  ") && !l.starts_with('\t')) break;
                    *more += std::string(l) + "\n";
                    s = e + 1;
                }
                break;
            }
            for (size_t j = k + 1; j < notes.size();) notes[j] == notes[k] ? void(notes.erase(notes.begin() + static_cast<std::ptrdiff_t>(j))) : void(++j);
        }
    }

    // The result block, or the query, that starts on a line, shown in a frame: the line
    // after it (0: none does). `under`: right under other text.
    size_t result(std::string_view text, const Note& note, size_t line, bool mine, std::string_view whole, const Inside& in, bool under, Body* body) {
        if (!at.result) return 0;
        const auto c = std::ranges::find_if(note.cells, [&](const NoteCell& k) { return k.line == line && (k.lang == "result" || k.lang == "query"); });
        if (c == note.cells.end()) return 0;
        const std::string block = (c->lang == "query" ? kNoteQueryFence : "") + note_cell_code(text, *c);
        const std::string md = at.result(block, mine ? static_cast<i64>(line) : -1);
        if (md.empty()) return 0;
        if (std::ranges::find(out.results, block) == out.results.end()) out.results.push_back(block);
        const u32 no = static_cast<u32>(line);
        if (under && !in.mark) body->add(std::string(str_trim_right(in.next)), no);
        body->add(std::string(whole.substr(0, in.text)) + "> " + std::string(kFrame), no);
        for (const std::string_view l : str_split(md, '\n')) body->add(in.next + (l.empty() ? ">" : "> " + std::string(l)), no);
        return c->end;
    }

    // The lines [first, end) of a note's text, as they are shown (`mark`:
    // an embedded note's; "" the note shown itself).
    Body write(std::string_view text, const Note& note, const std::string& path, size_t first, size_t end, const std::string& mark) {
        std::vector<std::pair<u32, u32>> lines;  // (each with no line break)
        for (size_t s = 0;;) {
            const size_t nl = text.find('\n', s);
            size_t e = nl == kNone ? text.size() : nl;
            if (e > s && text[e - 1] == '\r') --e;
            lines.emplace_back(static_cast<u32>(s), static_cast<u32>(e));
            if (nl == kNone) break;
            s = nl + 1;
        }
        end = std::min(end, lines.size()), first = std::min(first, end);
        Body body;
        if (first == end) return body;
        const u32 from = lines[first].first, to = lines[end - 1].second;
        std::vector<Edit> edits;
        std::string more;
        if (!mark.empty()) labels(text, note, from, to, mark, &edits, &more);
        for (const NoteLink& l : note.links) {
            const bool definition = !l.wiki && !l.embed && l.name_from >= 2 && l.line < lines.size() && str_trim(text.substr(lines[l.line].first, l.name_from - lines[l.line].first)).ends_with("]:");
            const bool in = l.from >= from && l.to <= to;
            if (!in && !(definition && !mark.empty())) continue;
            Edit e;
            const bool other = link_edit(text, l, path, mark.empty(), &e);
            if (definition && !mark.empty()) {
                const std::string_view line = str_trim(text.substr(lines[l.line].first, lines[l.line].second - lines[l.line].first));
                const size_t close = line.find("]:");
                if (line.starts_with('[') && line.size() > 1 && line[1] != '^' && close != kNone)
                    tail.push_back("[" + mark + std::string(line.substr(1, close + 1)) + " " + (other ? e.text : std::string(text.substr(l.name_from, address_end(text, l) - l.name_from))));
                continue;
            }
            if (!other) continue;
            // (One that is a link's text, "[![a](b)](c)", stays in it.)
            if (e.kind != Edit::kInLine && l.from > 0 && text[l.from - 1] == '[') e.kind = Edit::kInLine;
            edits.push_back(std::move(e));
        }
        // The blocks' ids: a requirement's is part of what it says, any other
        // only a name for links; a place where a link here goes to it.
        std::vector<std::pair<u32, std::string>> places;  // (put above the block, by its line)
        for (const NoteBlock& b : note.blocks) {
            if (b.from < from || b.to > to) continue;
            std::string shown = note_requirement(b.id) ? "`" + b.id + "`" : "";
            if (mark.empty() && std::ranges::any_of(note.links, [&](const NoteLink& l) { return l.target.empty() && note_block(note, l.heading) == &b; })) {
                const std::string place = "<a id=\"" + block_place(b.id) + "\"></a>";
                const u32 top = lines[b.line].first;
                if (b.apart && top < text.size() && !std::strchr(" \t>", text[top])) places.emplace_back(b.line, place);
                else shown = place + shown;
            } else if (!shown.empty() && std::ranges::any_of(note.headings, [&](const NoteHeading& h) { return h.line == b.line; })) {
                shown = "<a id=\"" + anchor(b.text) + "\"></a>" + shown;  // (links to the heading go by what it says without it)
            }
            u32 start = b.from;
            if (shown.empty())
                while (start > from && (text[start - 1] == ' ' || text[start - 1] == '\t')) --start;
            edits.push_back({Edit::kInLine, start, b.to, std::move(shown), {}});
        }
        std::ranges::stable_sort(places, {}, &std::pair<u32, std::string>::first);
        size_t placed = 0;
        std::ranges::stable_sort(edits, [](const Edit& a, const Edit& b) { return a.from != b.from ? a.from < b.from : a.to > b.to; });

        // Each line: its text with what is written otherwise in it; and
        // what is to be on lines of its own (a picture, a note embedded)
        // set apart from the text it is among by an empty line.
        struct Line {
            size_t edit = 0, edits = 0;
            Inside in;
            bool empty = false, pictures = false;  // (pictures and nothing else)
        };
        std::vector<Line> of(end - first);
        size_t next = 0;
        for (size_t k = 0; k < of.size(); ++k) {
            const auto [a, b] = lines[first + k];
            Line& l = of[k];
            l.in = inside_of(text.substr(a, b - a));
            l.empty = str_trim(text.substr(a + std::min<size_t>(l.in.text, b - a), b - a - std::min<size_t>(l.in.text, b - a))).empty();
            while (next < edits.size() && edits[next].from < a) ++next;
            l.edit = next;
            u32 done = a + static_cast<u32>(l.in.text);
            bool any = false, only = true;
            for (; next < edits.size() && edits[next].from <= b; ++next) {
                Edit& e = edits[next];
                ++l.edits;
                if (e.to > b || e.from < done) continue;
                any = any || e.kind == Edit::kPicture;
                only = only && e.kind == Edit::kPicture && str_trim(text.substr(done, e.from - done)).empty();
                done = e.to;
            }
            l.pictures = any && only && str_trim(text.substr(done, b - std::min(done, b))).empty();
        }
        for (size_t k = 0; k < of.size(); ++k) {
            const auto [a, b] = lines[first + k];
            const u32 no = static_cast<u32>(first + k);
            const Line& l = of[k];
            for (; placed < places.size() && places[placed].first <= no; ++placed) body.add(places[placed].second, no), body.add("", no);
            if (const size_t past = result(text, note, first + k, mark.empty(), text.substr(a, b - a), l.in, k > 0 && !of[k - 1].empty, &body)) {
                k = std::min(past, end) - first - 1;
                if (k + 1 < of.size() && !of[k + 1].empty) body.add(std::string(str_trim_right(l.in.next)), static_cast<u32>(first + k));
                continue;
            }
            const std::string_view whole = text.substr(a, b - a), said = whole.substr(std::min(l.in.text, whole.size()));
            // (Not in a heading, nor in a table's row: there it is what stands for it.)
            const bool heading = said.starts_with('#') && said.find_first_not_of('#') != kNone && said[said.find_first_not_of('#')] == ' ';
            bool table = false;
            u32 done = a;
            std::string line;
            struct Part {
                Edit::Kind kind;
                std::string text;
                const Body* body = nullptr;
            };
            std::vector<Part> parts;
            for (const int pass : {0, 1}) {
                done = a;
                line.clear(), parts.clear();
                const auto plain = [&](u32 till) {
                    const std::string_view s = text.substr(done, till - done);
                    for (size_t bar = s.find('|'); pass == 0 && bar != kNone; bar = s.find('|', bar + 1)) table = table || bar == 0 || s[bar - 1] != '\\';
                    line += s;
                };
                for (size_t i = l.edit; i < l.edit + l.edits; ++i) {
                    const Edit& e = edits[i];
                    if (e.from < done || e.to > b) continue;
                    plain(e.from);
                    done = e.to;
                    if (e.kind == Edit::kInLine || heading || (pass && table)) {
                        line += e.text;
                    } else {
                        parts.push_back({Edit::kInLine, std::exchange(line, {})});
                        parts.push_back({e.kind, e.text, &e.body});
                    }
                }
                plain(b);
            }
            if (parts.empty()) {
                body.add(std::move(line), no);
                continue;
            }
            parts.push_back({Edit::kInLine, std::move(line)});
            // Its marks on the first of them, the place of that on the rest.
            std::string lead(whole.substr(0, l.in.text));
            parts[0].text.erase(0, std::min(l.in.text, parts[0].text.size()));
            const auto apart = [&] {
                std::string e = l.in.next;
                while (e.ends_with(' ') || e.ends_with('\t')) e.pop_back();
                body.add(std::move(e), no);
            };
            bool began = false, pictures = false;
            const auto begin = [&](bool block) {
                if (began || (block && !l.in.mark && k > 0 && !of[k - 1].empty && !(l.pictures && of[k - 1].pictures))) apart();
                began = true;
                return std::exchange(lead, l.in.next);
            };
            for (const Part& p : parts) {
                if (p.kind == Edit::kInLine) {
                    if (str_trim(p.text).empty()) continue;
                    body.add(begin(false) + std::string(str_trim(p.text)), no);
                    pictures = false;
                } else if (p.kind == Edit::kPicture) {  // (those side by side stay so)
                    if (pictures) body.text.back() += " " + p.text;
                    else body.add(begin(true) + p.text, no);
                    pictures = true;
                } else {
                    std::string before = begin(true);
                    for (const std::string& s : p.body->text) body.add(std::exchange(before, l.in.next) + (s.empty() ? ">" : "> " + s), no);
                    pictures = false;
                }
            }
            const bool text_last = !str_trim(parts.back().text).empty();
            if (!text_last && k + 1 < of.size() && !of[k + 1].empty && !of[k + 1].in.mark && !(l.pictures && of[k + 1].pictures)) apart();
        }
        while (!more.empty() && !body.text.empty() && str_trim(body.text.back()).empty()) body.text.pop_back(), body.nos.pop_back();
        for (size_t s = 0; s < more.size();) {
            const size_t nl = more.find('\n', s);
            body.add(more.substr(s, nl - s), static_cast<u32>(end - 1));
            s = nl + 1;
        }
        return body;
    }
};

}  // namespace

NoteShown note_shown(std::string_view as_written, const std::string& in, const NoteLookup& at) {
    Writer w{at, {}};
    const std::string text = note_outputs_marked(as_written);  // (what its cells said, and whether that is of their code now)
    const Note note = note_read(text);
    Writer::Body body = w.write(text, note, in, 0, kNone, {});
    if (!w.tail.empty()) {
        const u32 last = body.nos.empty() ? 0 : body.nos.back();
        body.add("", last);
        for (std::string& s : w.tail) body.add(std::move(s), last);
        body.add("", last);
    }
    NoteShown out = std::move(w.out);
    for (size_t k = 0; k < body.text.size(); ++k) (out.text += k ? "\n" : "") += body.text[k];
    out.lines = std::move(body.nos);
    return out;
}

std::string note_file_address(std::string_view path) { return address(path); }
std::string note_file_unaddress(std::string_view address) { return unaddress(address); }

bool note_shown_link(std::string_view url, NoteLink* out, bool* place) {
    if (!url.starts_with("note:")) return false;
    url.remove_prefix(5);
    if (place) *place = !url.starts_with('?');
    if (url.starts_with('?')) url.remove_prefix(1);
    const size_t hash = url.find('#');
    *out = {};
    out->wiki = true;
    out->target = unaddress(url.substr(0, hash));
    if (hash != kNone) out->heading = unaddress(url.substr(hash + 1));
    return true;
}

NoteLookup note_lookup(NoteSources of) {
    const auto s = std::make_shared<const NoteSources>(std::move(of));
    NoteLookup at;
    at.sure = s->sure;
    at.picture = s->picture;
    at.result = s->result;
    at.note = [s](const NoteLink& l, const std::string& in) -> std::string {
        if (l.target.empty()) return in;
        if (s->names) {
            if (const i32 i = s->names->find(l, in); i >= 0) return s->names->notes()[static_cast<u32>(i)].path;
        }
        NoteLink md = l;  // (one the notes' index has not read yet: where it most likely is)
        if (!note_file(l.target)) md.target += ".md";
        for (const std::string& p : note_file_places(md, in, s->folders))
            if (fs_kind(s->folders.whole(p)) == 1) return p;
        return {};
    };
    if (s->folders.size() > 1) at.home = s->folders.all()[0].name;
    at.shut = [s](const NoteLink& l, const std::string& in) { return note_link_shut(l, in, s->folders); };
    at.read = [s](const std::string& path, std::string* text) {
        if (const auto it = s->open.find(path); it != s->open.end()) return *text = it->second, true;
        std::string why;
        return fs_read_whole(s->folders.whole(path), text, &why, kLargestNote, {});
    };
    at.file = [s](const NoteLink& l, const std::string& in) -> std::string {
        if (!note_link_shut(l, in, s->folders).empty()) return {};
        if (l.target.starts_with('/') && fs_kind(l.target) == 1) return l.target;
        for (const std::string& p : note_file_places(l, in, s->folders))
            if (const std::string whole = s->folders.whole(p); fs_kind(whole) == 1) return whole;
        const NoteFolders::Target to = s->folders.target(l.target, in);
        return s->named && path_base(to.rest).find('.') != kNone && to.folder < s->folders.size() ? s->named(s->folders.all()[to.folder].path, path_base(to.rest)) : std::string();
    };
    return at;
}

}  // namespace blit
