#include "noteshere.hpp"

#include <algorithm>
#include <cctype>

#include "codetext.hpp"
#include "fuzzy.hpp"
#include "notelinks.hpp"
#include "statedb.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr size_t kMostNames = 4;
constexpr u32 kMostLines = 3;  // of one reason, shown under a note

bool upper(char c) { return c >= 'A' && c <= 'Z'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || (c & 0x80); }

// Told from a word of plain text by how it is written: an underscore, a
// digit, a capital inside it, or no single word at all (a file's name).
bool telling(std::string_view s) {
    if (s.size() < 3) return false;
    bool letter = false, sign = false;
    for (size_t i = 0; i < s.size(); ++i) {
        letter |= word(s[i]) && !digit(s[i]) && s[i] != '_';
        sign |= !word(s[i]) || s[i] == '_' || digit(s[i]) || (i && upper(s[i]));
    }
    return letter && sign;
}

std::string without_ending(std::string_view name) {
    const size_t dot = name.rfind('.');
    return std::string(dot == kNone || dot == 0 ? name : name.substr(0, dot));
}

// The next place `name` is as a whole word, from `at`.
size_t find_word(std::string_view text, std::string_view name, bool any_case, size_t at) {
    while ((at = find_text(text, name, any_case, at)) != kNone) {
        const size_t end = at + name.size();
        if ((at == 0 || !word(text[at - 1]) || !word(name.front())) && (end >= text.size() || !word(text[end]) || !word(name.back()))) return at;
        ++at;
    }
    return kNone;
}

// Whether [at, end) is all that a `code` span in a line says, but for a
// call's brackets: `count`, `count()`, `count(n)`.
bool whole_code(const Note& note, std::string_view text, size_t at, size_t end) {
    for (const auto& [from, to] : note.verbatim) {
        if (at < from || end > to || text[from] != '`') continue;
        const std::string_view in = str_trim(str_trim(text.substr(from, to - from), "`"));
        if (in.data() != text.data() + at) return false;
        const std::string_view rest = in.substr(end - at);
        return rest.empty() || (rest.front() == '(' && rest.back() == ')');
    }
    return false;
}

// What a link says after its #: lines (L142, L10-L20, L10-20) or a page (page=47&...).
struct Fragment {
    u32 first = 0, last = 0, page = 0;  // (from 1; 0: none)
};
Fragment fragment(std::string_view s) {
    Fragment f;
    const auto number = [&](size_t* at) {
        u64 n = 0;
        while (*at < s.size() && digit(s[*at])) n = std::min<u64>(n * 10 + static_cast<u64>(s[(*at)++] - '0'), 0xffffffffu);
        return static_cast<u32>(n);
    };
    size_t at = 1;
    if (s.size() > 1 && s[0] == 'L' && digit(s[1])) {
        f.first = f.last = number(&at);
        if (at + 1 < s.size() && s[at] == '-') {
            at += s[at + 1] == 'L' ? 2 : 1;
            if (const u32 last = number(&at)) f.last = std::max(f.first, last);
        }
    } else if (const size_t p = s.starts_with("page=") ? 0 : s.find("&page="); p != kNone) {
        at = p + (p ? 6 : 5);
        f.page = number(&at);
    }
    return f;
}

std::string why_said(const NoteHereHit& h, const NotePlace& place) {
    switch (h.why) {
        case NoteWhy::kLinksHere: return "links to " + place.here();
        case NoteWhy::kLinksFile: return "links to " + place.title();
        case NoteWhy::kNames: return "names " + h.what;
        case NoteWhy::kNamesFile: return "names " + place.title();
        case NoteWhy::kTag: return "#" + h.what + (h.as.empty() ? "" : ", as in " + h.as);
    }
    return {};
}

std::string section_said(const NoteHereHit& h, const NotePlace& place) {
    if (h.why == NoteWhy::kTag) return "Share its tags";
    std::string s = why_said(h, place);
    const size_t space = s.find(' ');
    s.erase(space - 1, 1);  // ("links to", of several: "Link to")
    s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

}  // namespace

// ---------------------------------------------------------------- where

std::string NotePlace::title() const { return note.empty() ? std::string(path_base(path)) : std::string(note_title(note)); }

std::string NotePlace::here() const {
    if (page) return "page " + std::to_string(page);
    return within.empty() ? "line " + std::to_string(line + 1) : within;
}

void note_place_code(NotePlace* place, std::string_view line, size_t at, const std::vector<NotePlaceScope>& around, std::string_view lang) {
    place->any_case = code_style(lang).any_case;
    const auto add = [&](std::string_view name, bool type) {
        if (name.size() < 2 || digit(name[0]) || !std::ranges::all_of(name, word) || place->names.size() >= kMostNames) return;
        if (std::ranges::any_of(place->names, [&](const NotePlaceName& n) { return n.text == name; })) return;
        place->names.push_back({std::string(name), telling(name) || (type && name.size() > 3 && upper(name[0]))});
    };
    at = std::min(at, line.size());
    size_t from = at, to = at;
    while (from > 0 && word(line[from - 1])) --from;
    while (to < line.size() && word(line[to])) ++to;
    add(line.substr(from, to - from), false);
    place->first = place->last = place->line;
    for (size_t k = around.size(); k-- > 0;) {
        const NotePlaceScope& s = around[k];
        // (A namespace says little of where one is, and a block with no name
        // goes by the word that starts it: SystemVerilog's always_ff.)
        if (s.kind == 3 || s.name.empty() || word_in(s.name, code_style(lang).controls)) continue;
        // ("Lexer::next_token": the function, then what it is in.)
        std::string_view name = s.name;
        const auto last_part = [](std::string_view n) {
            const size_t c = n.find_last_of(":.");
            return c == kNone ? n : n.substr(c + 1);
        };
        if (place->within.empty()) place->within = last_part(name).empty() ? s.name : std::string(last_part(name)), place->first = s.first, place->last = s.last;
        for (bool type = s.kind != 12 && s.kind != 6 && s.kind != 9; !name.empty(); type = true) {
            const std::string_view part = last_part(name);
            add(part, type);
            name = str_trim_right(name.substr(0, name.size() - part.size()), ":.");
        }
    }
}

NotePlaceText note_place_read(std::string_view text, std::string_view lang, bool note) {
    NotePlaceText out;
    const auto add = [&](std::string_view tag) {
        std::string low = str_lower(tag);
        if (std::ranges::find(out.tags, low) == out.tags.end()) out.tags.push_back(std::move(low));
    };
    if (note) {
        auto self = std::make_shared<Note>(note_read(text));
        for (const NoteTag& t : self->tags) add(t.name);
        out.self = std::move(self);
        return out;
    }
    const CodeStyle& style = code_style(lang);
    if ((!*style.line && !*style.open) || text.find('#') == kNone) return out;
    CodeLexer lex(text, style);
    for (CodeToken t = lex.next(); t.kind != CodeToken::kEnd; t = lex.next()) {
        if (!t.comment()) continue;
        std::string_view s = text.substr(t.s, t.e - t.s);
        // (What starts the comment is no tag's #: Python's "#print(x)".)
        s.remove_prefix(std::min(s.size(), std::string_view(t.kind == CodeToken::kLineComment ? style.line : style.open).size()));
        while (s.starts_with('#')) s.remove_prefix(1);
        for (size_t at = s.find('#'); at != kNone; at = s.find('#', at + 1)) {
            if (at > 0 && !std::isspace(static_cast<unsigned char>(s[at - 1])) && s[at - 1] != '(' && s[at - 1] != ',') continue;
            if (at == 0 && *style.line == '#') continue;
            if (const size_t n = note_tag_length(s.substr(at + 1))) add(s.substr(at + 1, n));
        }
    }
    return out;
}

// ---------------------------------------------------------------- why

std::vector<std::string> note_place_file_names(const NotePlace& place) {
    std::vector<std::string> out;
    if (place.path.empty()) return out;
    out.push_back(place.title());
    if (!place.note.empty()) return out;
    if (std::string bare = without_ending(out[0]); bare != out[0] && telling(bare)) out.push_back(std::move(bare));
    return out;
}

int note_link_here(const NoteLink& link, std::string_view in, const NotePlace& place, const NoteNames& names) {
    if (place.path.empty() || link.target.empty() || link.outside()) return 0;
    if (!place.note.empty()) {
        const i32 me = names.at(place.note);
        if (me < 0 || names.find(link, in) != me) return 0;
        if (link.heading.empty() || !place.self || place.within.empty()) return 1;
        return note_heading_line(*place.self, link.heading) == static_cast<i64>(place.first) ? 2 : 1;
    }
    const std::string target = note_target_text(link.target);
    const std::string_view base = path_base(target);
    if (base != path_base(place.path)) return 0;
    bool same = target == place.path || place.page > 0;  // (a document is known by its name, wherever it is kept)
    if (!same && target[0] == '/') {
        // (The project in another folder: a clone, another machine's.)
        same = place.rel.find('/') != std::string::npos && target.ends_with("/" + place.rel);
    } else if (!same) {
        for (const std::string& p : note_file_places(link, in, names.folders())) same |= names.folders().size() && names.folders().whole(p) == place.path;
        // Named by the end of its path: "src/lexer.cpp".
        std::string_view end = target;
        while (end.starts_with("../") || end.starts_with("./")) end.remove_prefix(end.find('/') + 1);
        same |= (link.wiki || end.find('/') != kNone) && place.path.ends_with("/" + std::string(end));
    }
    if (!same) return 0;
    const Fragment f = fragment(link.heading);
    if (place.page) return f.page == place.page ? 2 : 1;
    if (f.first) return f.first <= place.last + 1 && f.last >= place.first + 1 ? 2 : 1;
    for (const NotePlaceName& n : place.names)
        if (!link.heading.empty() && (place.any_case ? str_lower(link.heading) == str_lower(n.text) : link.heading == n.text)) return 2;
    return 1;
}

std::vector<NoteReason> note_reasons(const Note& note, std::string_view text, std::string_view path, const NotePlace& place, const NoteNames& names) {
    std::vector<NoteReason> out;
    std::vector<std::pair<u32, u32>> taken;  // (links to the file, and what other links name: no mentions)
    for (const NoteLink& l : note.links) {
        const int how = note_link_here(l, path, place, names);
        taken.emplace_back(how ? l.from : l.name_from, how ? l.to : l.name_to);
        if (how) out.push_back({how == 2 ? NoteWhy::kLinksHere : NoteWhy::kLinksFile, {}, l.line, l.from, l.to});
    }
    const std::string_view title = note_title(names.folders().inner(path));
    size_t body = 0;
    for (u32 k = 0; k < note.front.lines && body < text.size(); ++k) body = std::min(text.find('\n', body), text.size() - 1) + 1;
    const auto look = [&](NoteWhy why, const std::string& name, const std::string& what, bool any_case, bool in_code) {
        if (find_word(title, name, any_case, 0) != kNone && (!in_code || title == name)) out.push_back({why, what, 0, 0, 0});
        else if (std::ranges::any_of(note.front.aliases, [&](const std::string& a) { return any_case ? str_lower(a) == str_lower(name) : a == name; })) out.push_back({why, what, 0, 0, 0});
        u32 line = note.front.lines;  // (after the front matter: its names have been looked at)
        size_t counted = body;
        for (size_t at = body; (at = find_word(text, name, any_case, at)) != kNone; at += name.size()) {
            if (std::ranges::any_of(taken, [&](const auto& t) { return at < t.second && at + name.size() > t.first; })) continue;
            if (in_code && !whole_code(note, text, at, at + name.size())) continue;
            line += static_cast<u32>(std::count(text.begin() + static_cast<std::ptrdiff_t>(counted), text.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
            counted = at;
            out.push_back({why, what, line, static_cast<u32>(at), static_cast<u32>(at + name.size())});
        }
    };
    // (A PDF's or a note's page has no names of code.)
    for (const NotePlaceName& n : place.names) look(NoteWhy::kNames, n.text, n.text, place.any_case, !n.telling);
    std::vector<std::string> files = note_place_file_names(place);
    if (!place.note.empty())
        if (const i32 me = names.at(place.note); me >= 0)
            for (const std::string& a : names.notes()[static_cast<u32>(me)].aliases) files.push_back(a);
    for (const std::string& f : files)
        if (f.size() >= 3 && std::ranges::none_of(place.names, [&](const NotePlaceName& n) { return n.text == f; })) look(NoteWhy::kNamesFile, f, {}, true, false);
    // By reason, then by name in the place's order, then by line, a line once.
    const auto rank = [&](const NoteReason& r) {
        size_t k = 0;
        while (k < place.names.size() && place.names[k].text != r.what) ++k;
        return std::pair(r.why, r.why == NoteWhy::kNames ? k : 0);
    };
    std::ranges::stable_sort(out, [&](const NoteReason& a, const NoteReason& b) { return std::pair(rank(a), a.from) < std::pair(rank(b), b.from); });
    const auto same = std::ranges::unique(out, [](const NoteReason& a, const NoteReason& b) { return a.why == b.why && a.what == b.what && a.line == b.line; });
    out.erase(same.begin(), same.end());
    return out;
}

// ---------------------------------------------------------------- the rows

std::vector<NoteHereRow> note_here_rows(const std::vector<NoteHere>& notes, const NotePlace& place, const NoteHidden& hidden, const std::set<std::string>& folded, const NoteFolders& folders) {
    struct Section {
        std::string key, said;
        std::pair<NoteWhy, size_t> rank;
        std::vector<u32> notes;
    };
    std::vector<Section> sections;
    std::vector<u32> off;
    const auto name = [&](const NoteHere& n) { return folders.titled(n.path); };
    for (u32 i = 0; i < notes.size(); ++i) {
        const NoteHere& n = notes[i];
        if (n.hits.empty()) continue;
        if (hidden.contains({n.path, place.path}) || hidden.contains({n.path, ""})) {
            off.push_back(i);
            continue;
        }
        const NoteHereHit& h = n.hits[0];
        size_t k = 0;
        while (h.why == NoteWhy::kNames && k < place.names.size() && place.names[k].text != h.what) ++k;
        const std::pair rank(h.why, k);
        auto it = std::ranges::find(sections, rank, &Section::rank);
        // (Shut by what it is, not by which name: shut, it stays so as the cursor moves on.)
        if (it == sections.end()) it = sections.insert(sections.end(), Section{std::to_string(static_cast<int>(h.why)), section_said(h, place), rank, {}});
        it->notes.push_back(i);
    }
    std::ranges::sort(sections, {}, &Section::rank);
    std::vector<NoteHereRow> rows;
    const auto section = [&](std::string key, std::string said, bool open, size_t many) {
        NoteHereRow r;
        r.key = std::move(key), r.text = std::move(said), r.open = open, r.count = std::to_string(many);
        rows.push_back(std::move(r));
    };
    const auto one = [&](NoteHereRow::Kind kind, u32 note, std::string text, bool is_hidden) -> NoteHereRow& {
        NoteHereRow r;
        r.kind = kind, r.note = note, r.text = std::move(text), r.hidden = is_hidden;
        return rows.emplace_back(std::move(r));
    };
    for (const Section& s : sections) {
        const bool open = !folded.contains(s.key);
        section(s.key, s.said, open, s.notes.size());
        if (!open) continue;
        for (const u32 i : s.notes) {
            const NoteHere& n = notes[i];
            const size_t row = rows.size();
            one(NoteHereRow::kNote, i, name(n), false);
            u32 lines = 0, all = 0;
            std::vector<std::string> also;
            for (u32 k = 0; k < n.hits.size(); ++k) {
                const NoteHereHit& h = n.hits[k];
                if (h.why == s.rank.first && h.what == n.hits[0].what && h.why != NoteWhy::kTag) {
                    if (h.at.text.empty() || ++all > kMostLines) continue;
                    ++lines;
                    one(NoteHereRow::kLine, i, h.at.text, false).hit = k;
                } else if (std::string said = why_said(h, place); std::ranges::find(also, said) == also.end()) {
                    also.push_back(std::move(said));
                }
            }
            if (all > lines) rows[row].count = std::to_string(all) + " lines";
            if (also.empty()) continue;
            std::string said = s.rank.first == NoteWhy::kTag ? "" : "also ";
            for (size_t k = 0; k < also.size(); ++k) said += (k ? "; " : "") + also[k];
            one(NoteHereRow::kAlso, i, std::move(said), false);
        }
    }
    if (!off.empty()) {
        const bool open = folded.contains(kNotesHidden);
        section(kNotesHidden, "Hidden", open, off.size());
        if (open)
            for (const u32 i : off) one(NoteHereRow::kNote, i, name(notes[i]), true).count = hidden.contains({notes[i].path, ""}) ? "everywhere" : "for this file";
    }
    return rows;
}

// ---------------------------------------------------------------- hidden

// (Kept by the folder a note is in, by its path from there: another folder
// opened beside it, or its name changed, changes nothing.)
NoteHidden notes_hidden_read(StateDb& db, const NoteFolders& folders) {
    NoteHidden out;
    for (size_t f = 0; f < folders.size(); ++f)
        (void)db.query("SELECT note, file FROM notes_hidden WHERE folder = ?", {folders.all()[f].path}, [&](const StateRow& r) {
            out.emplace(folders.key(f) + std::string(r[0].text()), r[1].text());
            return true;
        });
    return out;
}

bool notes_hidden_set(StateDb& db, const NoteFolders& folders, const std::string& note, const std::string& file, bool hide) {
    if (!folders.size()) return false;
    const std::string &folder = folders.all()[folders.of(note)].path, in(folders.inner(note));
    if (hide) return db.exec("INSERT OR IGNORE INTO notes_hidden(folder, note, file) VALUES(?, ?, ?)", {folder, in, file});
    return db.exec("DELETE FROM notes_hidden WHERE folder = ? AND note = ? AND file = ?", {folder, in, file});
}

bool notes_hidden_moved(StateDb& db, const NoteFolders& folders, const std::string& from, const std::string& to) {
    // (The thing itself, or what is in it, if it is a folder.)
    bool ok = db.exec("UPDATE OR REPLACE notes_hidden SET file = ? || substr(file, length(?) + 1) WHERE (file = ? OR substr(file, 1, length(?) + 1) = ? || '/')", {to, from, from, from, from});
    const std::string a = folders.place(from), b = folders.place(to);
    if (a.empty() || b.empty()) return ok;
    const std::string was(folders.inner(a)), now(folders.inner(b));
    ok &= db.exec("UPDATE OR REPLACE notes_hidden SET folder = ?, note = ? || substr(note, length(?) + 1) WHERE folder = ? AND (note = ? OR substr(note, 1, length(?) + 1) = ? || '/')",
                  {folders.all()[folders.of(b)].path, now, was, folders.all()[folders.of(a)].path, was, was, was});
    return ok;
}

}  // namespace blit
