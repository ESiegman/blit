// Links between notes (notelinks.hpp).
#include "notelinks.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <map>
#include <tuple>

#include "fuzzy.hpp"
#include "notesdb.hpp"
#include "strutil.hpp"
#include "uri.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;

std::string_view no_md(std::string_view path) { return note_file(path) ? path.substr(0, path.size() - 3) : path; }

// A path with its "." and ".." and doubled slashes taken out; false: it
// leads out of the folder it is from.
bool plain(std::string_view path, std::string* out) {
    std::vector<std::string_view> parts;
    while (!path.empty()) {
        const size_t slash = path.find('/');
        const std::string_view p = path.substr(0, slash);
        path = slash == kNone ? std::string_view() : path.substr(slash + 1);
        if (p.empty() || p == ".") continue;
        if (p != "..") parts.push_back(p);
        else if (parts.empty()) return false;
        else parts.pop_back();
    }
    out->clear();
    for (const std::string_view p : parts) (*out += out->empty() ? "" : "/") += p;
    return true;
}

// The same between places: from one folder of notes to another, by where
// both are on the disk.
std::string relative_place(std::string_view place, std::string_view in, const NoteFolders& folders) {
    if (folders.of(place) == folders.of(in)) return link_relative(folders.inner(place), folders.inner(in));
    return link_relative(std::string_view(folders.whole(place)).substr(1), std::string_view(folders.whole(in)).substr(1));
}

// The file a Markdown link names, its whole path: "" for one of its own
// folder (by a path that stays in it), or where the folder is not known.
std::string target_out(std::string_view target, std::string_view in, const NoteFolders& folders) {
    const std::string t = note_target_text(target);
    std::string out;
    if (t.starts_with('/')) return plain(t, &out) ? "/" + out : std::string();
    const std::string_view inner = folders.inner(in), dir = path_dir(inner);
    if (folders.path().empty() || plain((dir.empty() ? std::string() : std::string(dir) + "/") + t, &out)) return {};
    const std::string whole = folders.whole(in);
    return plain(std::string(path_dir(whole)) + "/" + t, &out) ? "/" + out : std::string();
}

bool in_path(std::string_view path, std::string_view folder) { return path.size() > folder.size() && path.starts_with(folder) && path[folder.size()] == '/'; }

std::string moved(const NoteMoves& moves, const std::string& path, bool back) {
    std::string at = path;
    const auto one = [&](const std::string& from, const std::string& to) {
        if (at == from) at = to;
        else if (in_path(at, from)) at = to + at.substr(from.size());
    };
    if (back)
        for (auto m = moves.rbegin(); m != moves.rend(); ++m) one(m->second, m->first);
    else
        for (const auto& [from, to] : moves) one(from, to);
    return at;
}

// The move that gave a file of this name another, or put it in another
// folder of notes (null: none did): a link by its name alone lost it.
const std::pair<std::string, std::string>* renamed(const NoteMoves& moves, std::string_view target, const NoteFolders& folders) {
    const auto name = [&](std::string_view place) { return path_base(folders.inner(place)); };
    for (const auto& m : moves)
        if (str_lower(name(m.first)) == str_lower(path_base(target)) && (name(m.first) != name(m.second) || folders.of(m.first) != folders.of(m.second))) return &m;
    return nullptr;
}

bool word_byte_at(std::string_view s, size_t i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (std::isalnum(c) || c == '_') return true;
    if (c < 0x80) return false;
    // (Dashes, quotes and the ellipsis, U+2000 to U+206F, end a word as a comma does.)
    size_t start = i;
    while (start > 0 && i - start < 3 && (static_cast<unsigned char>(s[start]) & 0xC0) == 0x80) --start;
    return !(s.substr(start).starts_with("\xE2\x80") || s.substr(start).starts_with("\xE2\x81"));
}

// How well a name goes with what is typed (both in small letters): 0 it is
// that, 1 it starts so, 2 a word in it does, 3 it has it anywhere, -1 not.
int tier_of(std::string_view name, std::string_view typed) {
    size_t k = name.find(typed);
    if (k == kNone) return -1;
    if (k == 0) return name.size() == typed.size() ? 0 : 1;
    for (; k != kNone; k = name.find(typed, k + 1))
        if (!word_byte_at(name, k - 1)) return 2;
    return 3;
}

// How well its letters in order do (-1: they are not all there).
int letters_score(const std::vector<FuzzyTerm>& terms, std::string_view text) {
    int score = 0;
    for (const FuzzyTerm& t : terms) {
        const int s = fuzzy_score(t, text);
        if (s < 0) return -1;
        score += s;
    }
    return score;
}

// A heading as a web page's anchor: small letters and digits, - for each space.
std::string anchor_of(std::string_view s) {
    std::string out;
    for (const char c : str_lower(s))
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || (c & 0x80)) out += c;
        else if (c == ' ') out += '-';
    return out;
}

// Whether a [[link]] can say this name.
bool sayable(std::string_view name) { return !name.empty() && name.find_first_of("[]|#\\\n") == kNone; }

}  // namespace

std::string note_target_text(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (const std::string one = s[i] == '%' ? percent_decoded(s.substr(i, 3)) : ""; one.size() == 1 && i + 2 < s.size()) {
            out += one;
            i += 2;
        } else if (s[i] == '\\' && i + 1 < s.size() && std::ispunct(static_cast<unsigned char>(s[i + 1]))) {
            out += s[++i];
        } else {
            out += s[i];
        }
    }
    return out;
}

// A path as a Markdown link writes it (angled: between < and >).
std::string link_encoded(std::string_view path, bool angled) { return percent_escaped(path, angled ? "#<>\\" : " ()#<>\\\"'"); }

// `path` as a link in the note `in` names it: "../math/Groups.md".
std::string link_relative(std::string_view path, std::string_view in) {
    std::string_view dir = path_dir(in);
    while (!dir.empty()) {  // (the folders both are in)
        const std::string_view first = dir.substr(0, dir.find('/'));
        if (!path.starts_with(first) || path.size() <= first.size() || path[first.size()] != '/') break;
        path.remove_prefix(first.size() + 1);
        dir.remove_prefix(std::min(first.size() + 1, dir.size()));
    }
    std::string out;
    for (size_t up = dir.empty() ? 0 : static_cast<size_t>(std::ranges::count(dir, '/')) + 1; up > 0; --up) out += "../";
    return out + std::string(path);
}

// ---------------------------------------------------------------- names

NoteNames::NoteNames(const std::vector<NoteInfo>& notes, NoteFolders folders) : folders_(std::move(folders)) {
    notes_.reserve(notes.size());
    names_.reserve(notes.size());
    for (const NoteInfo& n : notes) {
        const u32 i = static_cast<u32>(notes_.size());
        notes_.push_back({n.path, n.aliases, n.modified, static_cast<u32>(folders_.of(n.path))});
        const std::string title(note_title(folders_.inner(n.path)));
        std::string low = str_lower(title);
        by_path_[str_lower(no_md(n.path))].push_back(i);
        by_title_[low].push_back(i);
        names_.push_back({title, std::move(low), i, false});
        for (const std::string& a : n.aliases) {
            std::string l = str_lower(a);
            if (l.empty()) continue;
            by_alias_[l].push_back(i);
            names_.push_back({a, std::move(l), i, true});
        }
    }
}

NoteNames NoteNames::all_linked() const {
    NoteNames out = *this;
    out.folders_ = folders_.all_linked();
    return out;
}

i32 NoteNames::at(std::string_view path) const {
    const auto it = by_path_.find(str_lower(no_md(path)));
    if (it == by_path_.end()) return -1;
    for (const u32 i : it->second)
        if (notes_[i].path == path) return static_cast<i32>(i);
    return static_cast<i32>(it->second.front());
}

i32 NoteNames::best(const std::vector<u32>& of, std::string_view in) const {
    const std::string_view dir = path_dir(in);
    const auto rank = [&](u32 i) {
        const std::string& p = notes_[i].path;
        return std::tuple<bool, i64, const std::string&>(path_dir(p) != dir, std::ranges::count(p, '/'), p);
    };
    i32 out = -1;
    for (const u32 i : of)
        if (out < 0 || rank(i) < rank(static_cast<u32>(out))) out = static_cast<i32>(i);
    return out;
}

std::vector<u32> NoteNames::of_folder(const std::vector<u32>& of, size_t folder) const {
    if (folders_.size() < 2) return of;
    std::vector<u32> out;
    std::ranges::copy_if(of, std::back_inserter(out), [&](u32 i) { return notes_[i].folder == folder; });
    return out;
}

i32 NoteNames::find(const NoteLink& link, std::string_view in) const {
    if (link.target.empty()) return at(in);
    if (link.outside()) return -1;
    if (!link.wiki) {
        const std::string path = note_target_path(link.target, in, folders_);
        if (!path.empty())
            if (const i32 i = at(path); i >= 0) return i;
        std::string top;
        return plain(note_target_text(link.target), &top) && !top.empty() && link.target[0] != '/' ? at(folders_.key(folders_.of(in)) + top) : -1;
    }
    const NoteFolders::Target to = folders_.target(link.target, in);
    if (!folders_.sees(folders_.of(in), to.folder)) return -1;
    std::string name;
    if (!plain(no_md(to.rest), &name) || name.empty()) return -1;
    name = str_lower(name);
    if (const auto it = by_path_.find(str_lower(folders_.key(to.folder)) + name); it != by_path_.end()) return best(it->second, in);
    if (const auto it = by_title_.find(std::string(path_base(name))); it != by_title_.end()) {
        std::vector<u32> of = of_folder(it->second, to.folder);
        if (name.find('/') != std::string::npos) std::erase_if(of, [&](u32 i) { return !str_lower(no_md(folders_.inner(notes_[i].path))).ends_with("/" + name); });
        if (!of.empty()) return best(of, in);
    }
    if (const auto it = by_alias_.find(name); it != by_alias_.end()) return best(of_folder(it->second, to.folder), in);
    return -1;
}

std::string NoteNames::link_name(u32 note, std::string_view in) const {
    const std::string_view path = folders_.inner(notes_[note].path);
    const std::string title(note_title(path));
    const auto it = by_title_.find(str_lower(title));
    const std::string out = it != by_title_.end() && of_folder(it->second, notes_[note].folder).size() > 1 ? std::string(no_md(path)) : title;
    if (!sayable(out) || folders_.target(out, in).named) return {};
    return folders_.from(folders_.key(notes_[note].folder) + out, in);
}

std::string NoteNames::link_to(u32 note, std::string_view in, std::string_view shown, bool in_table) const {
    const std::string name = link_name(note, in);
    if (name.empty()) {
        const std::string title(note_title(folders_.inner(notes_[note].path)));
        std::string text;
        for (const char c : shown.empty() ? std::string_view(title) : shown) {
            if (c == '[' || c == ']' || c == '\\') text += '\\';
            text += c;
        }
        return "[" + text + "](" + link_encoded(relative_place(notes_[note].path, in, folders_), false) + ")";
    }
    if (shown.empty() || str_lower(shown) == str_lower(name)) return "[[" + (shown.empty() ? name : std::string(shown)) + "]]";
    return "[[" + name + (in_table ? "\\|" : "|") + std::string(shown) + "]]";
}

std::string note_target_path(std::string_view target, std::string_view in, const NoteFolders& folders) {
    if (const std::string whole = target_out(target, in, folders); !whole.empty()) {
        std::string place = folders.place(whole);
        return folders.sees(folders.of(in), folders.of(place)) ? place : std::string();
    }
    const std::string t = note_target_text(target);
    if (t.starts_with('/')) return {};
    const std::string_view dir = path_dir(folders.inner(in));
    std::string out;
    return plain((dir.empty() ? std::string() : std::string(dir) + "/") + t, &out) && !out.empty() ? folders.key(folders.of(in)) + out : std::string();
}

std::string note_link_shut(const NoteLink& link, std::string_view in, const NoteFolders& folders) {
    if (link.target.empty() || link.outside() || folders.size() < 2) return {};
    const size_t own = folders.of(in);
    size_t to = own;
    if (const std::string whole = link.wiki && link.target[0] != '/' ? std::string() : target_out(link.target, in, folders); !whole.empty()) {
        if (const std::string place = folders.place(whole); !place.empty()) to = folders.of(place);
    } else if (link.wiki) {
        to = folders.target(link.target, in).folder;
    }
    return folders.sees(own, to) ? std::string() : folders.all()[own].name + " may not link to " + folders.all()[to].name;
}

std::vector<std::string> note_file_places(const NoteLink& link, std::string_view in, const NoteFolders& folders) {
    std::vector<std::string> out;
    if (link.target.empty() || link.outside()) return out;
    const auto add = [&](std::string p) {
        if (!p.empty() && std::ranges::find(out, p) == out.end()) out.push_back(std::move(p));
    };
    const size_t own = folders.of(in);
    const NoteFolders::Target to = link.wiki ? folders.target(link.target, in) : NoteFolders::Target{own, link.target, false};
    if (!folders.sees(own, to.folder)) return out;
    if (!to.named) add(note_target_path(link.target, in, folders));
    if (link.target[0] == '/') return out;
    std::string top;
    if (plain(link.wiki ? std::string(to.rest) : note_target_text(link.target), &top) && !top.empty()) {
        add(folders.key(to.folder) + top);
        if (link.wiki) add(folders.key(to.folder) + kNoteAttachments + "/" + top);
    }
    return out;
}

std::string note_file_link(std::string_view path, std::string_view in, bool embed, const NoteFolders& folders, const std::function<bool(const std::string&)>& there) {
    const bool inside = !path.starts_with('/');
    const std::string_view name = path_base(inside ? folders.inner(path) : path);
    const std::string from = inside ? folders.from(path, in) : std::string();
    if (embed && inside) {
        for (const std::string& say : {folders.from(folders.key(folders.of(path)) + std::string(name), in), from}) {
            NoteLink l;
            l.wiki = true, l.target = say;
            if (!sayable(say)) continue;
            for (const std::string& p : note_file_places(l, in, folders)) {
                if (p == path) return "![[" + say + "]]";
                if (there(p)) break;
            }
        }
    }
    if (!embed && inside && note_file(path) && sayable(no_md(from))) return "[[" + std::string(no_md(from)) + "]]";
    std::string said;
    for (const char c : name) {
        if (std::string_view("\\`*_[]<$&~=").contains(c)) said += '\\';
        said += c;
    }
    return (embed ? "![" : "[") + said + "](" + link_encoded(inside ? relative_place(path, in, folders) : std::string(path), false) + ")";
}

// ---------------------------------------------------------------- typed

bool note_typing(std::string_view line, size_t at, NoteTyping* out) {
    at = std::min(at, line.size());
    const std::string_view before = line.substr(0, at);
    const size_t open = before.rfind("[[");
    if (open == kNone) return false;
    const size_t name = open + 2;
    if (before.find_first_of("[]|", name) != kNone) return false;
    // (A backslash before it, or a ` still open: text, not a link.)
    if (open > 0 && line[open - 1] == '\\') return false;
    if (std::ranges::count(before.substr(0, open), '`') % 2) return false;
    *out = {};
    out->from = name;
    const std::string_view after = line.substr(at);
    if (const size_t hash = before.find('#', name); hash != kNone) {
        out->part = true;
        out->name = name, out->name_to = hash;
        out->from = before.rfind('#') + 1;  // ("Parsing#Trees": the last is the one it goes to)
    }
    const size_t end = after.find_first_of(out->part ? "[]|" : "[]|#");
    if (end == kNone) return true;
    if (after.substr(end).starts_with("]]")) {
        out->tail = end + 2;
    } else if (out->part && after[end] == '|') {
        const size_t shut = after.find_first_of("[]", end);
        if (shut == kNone || !after.substr(shut).starts_with("]]")) return true;
        out->more = true;
        out->tail = end > 0 && after[end - 1] == '\\' ? end - 1 : end;  // (a table's "\|")
    }
    return true;
}

std::vector<u32> note_complete(const NoteNames& names, std::string_view typed, size_t most, std::string_view in) {
    const std::vector<NoteNames::Name>& all = names.names();
    const NoteFolders& folders = names.folders();
    const size_t own = folders.of(in);
    const NoteFolders::Target to = folders.target(str_trim_left(typed), in);
    std::vector<bool> goes(std::max<size_t>(folders.size(), 1));  // (the folders whose notes are offered)
    for (size_t f = 0; f < goes.size(); ++f) goes[f] = folders.sees(own, f) && (!to.named || f == to.folder);
    const auto folder = [&](u32 name) { return names.notes()[all[name].note].folder; };
    std::vector<u32> out;
    const std::string low = str_lower(to.rest);
    if (low.empty()) {
        for (u32 i = 0; i < all.size(); ++i)
            if (!all[i].alias && goes[folder(i)]) out.push_back(i);
        const size_t n = std::min(most, out.size());
        std::ranges::partial_sort(out, out.begin() + static_cast<std::ptrdiff_t>(n), [&](u32 a, u32 b) {
            const NoteNames::One &x = names.notes()[all[a].note], &y = names.notes()[all[b].note];
            if ((x.folder == own) != (y.folder == own)) return x.folder == own;
            return x.modified != y.modified ? x.modified > y.modified : x.path < y.path;
        });
        out.resize(n);
        return out;
    }
    // (And a folder whose name starts so: its notes, after all of these.)
    std::vector<bool> begun(goes.size());
    for (size_t f = 0; f < folders.size(); ++f) begun[f] = goes[f] && f != own && !to.named && str_lower(folders.all()[f].name).starts_with(low);
    struct Match {
        int tier;  // (0 the best)
        int score;
        u32 name;
    };
    std::vector<Match> found;
    for (u32 i = 0; i < all.size(); ++i) {
        if (!goes[folder(i)]) continue;
        if (const int tier = tier_of(all[i].low, low); tier >= 0) found.push_back({tier, 0, i});
        else if (begun[folder(i)] && !all[i].alias) found.push_back({5, 0, i});
    }
    // (The letters in order only where little has them together: they are
    // looked for in every name.)
    if (found.size() < most) {
        std::vector<FuzzyTerm> terms;
        for (FuzzyTerm t : plain_terms(low)) terms.push_back(std::move(t));
        std::vector<bool> have(all.size());
        for (const Match& m : found) have[m.name] = true;
        for (u32 i = 0; i < all.size() && !terms.empty(); ++i) {
            if (have[i] || !goes[folder(i)]) continue;
            if (const int score = letters_score(terms, all[i].text); score >= 0) found.push_back({4, score, i});
        }
    }
    const size_t n = std::min(most, found.size());
    std::ranges::partial_sort(found, found.begin() + static_cast<std::ptrdiff_t>(n), [&](const Match& a, const Match& b) {
        if (a.tier != b.tier) return a.tier < b.tier;
        if (const bool x = folder(a.name) == own, y = folder(b.name) == own; x != y) return x;
        if (a.score != b.score) return a.score > b.score;
        const NoteNames::Name &x = all[a.name], &y = all[b.name];
        if (x.low.size() != y.low.size()) return x.low.size() < y.low.size();
        return x.low != y.low ? x.low < y.low : a.name < b.name;
    });
    for (size_t i = 0; i < n; ++i) out.push_back(found[i].name);
    return out;
}

std::vector<NotePart> note_parts(const Note& note) {
    std::vector<NotePart> out;
    std::set<std::string> texts, anchors, ids;  // (as note_heading_line compares them: any text before any anchor)
    for (const NoteHeading& h : note.headings) texts.insert(str_lower(h.text));
    std::set<std::string> had;
    for (const NoteHeading& h : note.headings) {
        const std::string low = str_lower(h.text), as = anchor_of(h.text);
        const bool first = had.insert(low).second, first_as = anchors.insert(as).second;
        if (first && sayable(h.text) && !h.text.starts_with('^')) out.push_back({h.text, h.text, h.line, std::max(h.level, 1u)});
        else if (first && first_as && !as.empty() && !texts.contains(as)) out.push_back({as, h.text, h.line, std::max(h.level, 1u)});
    }
    for (const NoteBlock& b : note.blocks)
        if (!b.id.empty() && ids.insert(str_lower(b.id)).second) out.push_back({"^" + b.id, b.text, b.line, 0});
    return out;
}

std::vector<u32> note_complete_part(const std::vector<NotePart>& parts, std::string_view typed, bool block, size_t most) {
    const std::string low = str_lower(str_trim_left(typed));
    const std::vector<FuzzyTerm> terms = plain_terms(low);
    struct Match {
        int tier, score;
        u32 part;
    };
    std::vector<Match> found;
    for (u32 i = 0; i < parts.size(); ++i) {
        const NotePart& p = parts[i];
        if (p.block() != block) continue;
        if (low.empty()) {
            found.push_back({0, 0, i});
            continue;
        }
        const int text = tier_of(str_lower(p.text), low);
        // (A block's name before what it says; a heading typed as its anchor.)
        const int said = tier_of(str_lower(block ? std::string_view(p.said).substr(1) : std::string_view(p.said)), low);
        int tier = block && text >= 0 ? text + 4 : text;
        if (said >= 0 && (tier < 0 || said < tier)) tier = said;
        if (tier >= 0) found.push_back({tier, 0, i});
        else if (const int score = terms.empty() ? -1 : letters_score(terms, block ? p.said + " " + p.text : p.text); score >= 0) found.push_back({8, score, i});
    }
    std::ranges::stable_sort(found, [](const Match& a, const Match& b) { return a.tier != b.tier ? a.tier < b.tier : a.score > b.score; });
    std::vector<u32> out;
    for (size_t i = 0; i < std::min(most, found.size()); ++i) out.push_back(found[i].part);
    return out;
}

std::string note_link_part(std::string_view link, std::string_view said) {
    const size_t bar = std::min(link.find('|'), link.size());
    return std::string(link.substr(0, bar)) + "#" + std::string(said) + std::string(link.substr(bar));
}

const NoteLink* note_link_at(const Note& note, size_t at) {
    const NoteLink* out = nullptr;  // (the innermost: a picture in a link's text)
    for (const NoteLink& l : note.links)
        if (at >= l.from && at < l.to && (!out || l.from >= out->from)) out = &l;
    return out;
}

const NoteBlock* note_block(const Note& note, std::string_view heading) {
    if (const size_t hash = heading.rfind('#'); hash != kNone) heading = heading.substr(hash + 1);
    const std::string want = str_lower(note_target_text(str_trim(heading)));
    if (!want.starts_with('^')) return nullptr;
    const auto it = std::ranges::find_if(note.blocks, [&](const NoteBlock& b) { return str_lower(b.id) == want.substr(1); });
    return it == note.blocks.end() ? nullptr : &*it;
}

std::string note_block_name(const Note& note, std::string_view text) {
    constexpr size_t kLong = 24;
    std::string name;
    for (size_t i = 0; i < text.size() && name.size() < kLong;) {
        if (!std::isalnum(static_cast<unsigned char>(text[i]))) {
            ++i;
            continue;
        }
        size_t end = i;
        while (end < text.size() && std::isalnum(static_cast<unsigned char>(text[end]))) ++end;
        // (A letter starts it; a word that would make it long ends it.)
        if (!name.empty() && name.size() + 1 + end - i > kLong) break;
        if (!name.empty() || std::isalpha(static_cast<unsigned char>(text[i]))) (name += name.empty() ? "" : "-") += str_lower(text.substr(i, std::min(end - i, kLong)));
        i = end;
    }
    if (name.empty()) name = "block";
    std::string id = name;
    for (int n = 2; note_block(note, "^" + id); ++n) id = name + "-" + std::to_string(n);
    return id;
}

i64 note_heading_line(const Note& note, std::string_view heading) {
    if (const NoteBlock* b = note_block(note, heading)) return b->line;
    if (const size_t hash = heading.rfind('#'); hash != kNone) heading = heading.substr(hash + 1);
    const std::string want = str_lower(str_trim(heading));
    for (const NoteHeading& h : note.headings)
        if (str_lower(h.text) == want) return h.line;
    const std::string as = anchor_of(note_target_text(want));
    for (const NoteHeading& h : note.headings)
        if (!as.empty() && anchor_of(h.text) == as) return h.line;
    return -1;
}

// ---------------------------------------------------------------- mentions

std::vector<NoteMention> note_mentions(std::string_view text, const std::vector<std::string>& names) {
    std::vector<NoteMention> found;
    const std::string low = str_lower(text);
    for (const std::string& name : names) {
        const std::string want = str_lower(str_trim(name));
        if (want.size() < 3) continue;  // (one or two letters are in everything)
        for (size_t k = low.find(want); k != kNone; k = low.find(want, k + 1)) {
            const size_t end = k + want.size();
            if ((k > 0 && word_byte_at(low, k - 1) && word_byte_at(low, k)) || (end < low.size() && word_byte_at(low, end) && word_byte_at(low, end - 1))) continue;
            found.push_back({0, static_cast<u32>(k), static_cast<u32>(end)});
        }
    }
    if (found.empty()) return found;
    // What is no plain text, in order.
    const Note note = note_read(text);
    std::vector<std::pair<u32, u32>> out_of = note.verbatim;
    for (const NoteLink& l : note.links) out_of.emplace_back(l.from, l.to);
    for (const NoteTag& t : note.tags) out_of.emplace_back(t.from, t.to);
    for (const NoteMath& m : note.math) out_of.emplace_back(m.from, m.to);
    for (const NoteCell& c : note.cells) out_of.emplace_back(c.from, c.to);
    std::vector<u32> starts{0};  // (each line's)
    for (size_t nl = text.find('\n'); nl != kNone; nl = text.find('\n', nl + 1)) starts.push_back(static_cast<u32>(nl + 1));
    if (note.front.lines) out_of.emplace_back(0, note.front.lines < starts.size() ? starts[note.front.lines] : static_cast<u32>(text.size()));
    for (const NoteCell& c : note.cells)  // (the fence's own line: "```python")
        if (c.line < starts.size()) out_of.emplace_back(starts[c.line], c.from);
    std::ranges::sort(out_of);
    std::ranges::sort(found, [](const NoteMention& a, const NoteMention& b) { return a.from != b.from ? a.from < b.from : a.to > b.to; });
    std::vector<NoteMention> out;
    size_t next = 0;
    u32 shut = 0, last = 0;  // (up to where the stretches met so far run, and the last mention)
    for (NoteMention& m : found) {
        for (; next < out_of.size() && out_of[next].first < m.to; ++next) shut = std::max(shut, out_of[next].second);
        if (m.from < shut || m.from < last) continue;
        m.line = static_cast<u32>(std::ranges::upper_bound(starts, m.from) - starts.begin() - 1);
        last = m.to;
        out.push_back(m);
    }
    return out;
}

std::vector<NoteLinkEdit> note_mention_edits(std::string_view text, const std::vector<NoteMentionRow>& rows, const NoteNames& names, u32 to, std::string_view in, size_t* gone) {
    std::vector<std::string> called{std::string(note_title(names.folders().inner(names.notes()[to].path)))};
    for (const std::string& a : names.notes()[to].aliases) called.push_back(a);
    std::map<u32, std::vector<NoteMention>> on;  // (by line)
    for (const NoteMention& m : note_mentions(text, called)) on[m.line].push_back(m);
    const auto line_start = [&](u32 at) {
        const size_t nl = at ? text.rfind('\n', at - 1) : kNone;
        return nl == kNone ? 0 : nl + 1;
    };
    *gone = 0;
    std::set<u32> lines;
    for (const NoteMentionRow& r : rows) {
        const auto it = on.find(r.line);
        const bool there = it != on.end() && std::ranges::any_of(it->second, [&](const NoteMention& m) { return m.from - line_start(m.from) == r.col && text.substr(m.from, m.to - m.from) == r.said; });
        if (there) lines.insert(r.line);
        else ++*gone;
    }
    std::vector<NoteLinkEdit> out;
    for (const u32 l : lines)
        for (const NoteMention& m : on[l]) {
            const bool table = str_trim_left(text.substr(line_start(m.from))).starts_with('|');
            out.push_back({m.from, m.to, names.link_to(to, in, text.substr(m.from, m.to - m.from), table)});
        }
    return out;
}

// ---------------------------------------------------------------- moved

std::string note_moved_to(const NoteMoves& moves, const std::string& path) { return moved(moves, path, false); }
std::string note_moved_back(const NoteMoves& moves, const std::string& path) { return moved(moves, path, true); }

NoteMoved note_moved(std::vector<NoteInfo> notes, NoteMoves moves, const NoteFolders& folders) {
    // (The index may have a moved note where it was, where it is, or both.)
    std::set<std::string> have;
    std::vector<NoteInfo> before, after;
    for (NoteInfo& n : notes) {
        std::string was = note_moved_back(moves, n.path);
        if (!have.insert(was).second) continue;
        NoteInfo b = n;
        n.path = note_moved_to(moves, was);
        b.path = std::move(was);
        before.push_back(std::move(b));
        after.push_back(std::move(n));
    }
    return {std::move(moves), NoteNames(before, folders), NoteNames(after, folders.all_linked())};
}

bool note_link_moved(const NoteLink& link, const std::string& now, const NoteMoved& how) {
    if (link.outside() || link.target.empty()) return false;
    const std::string was = note_moved_back(how.moves, now);
    const i32 i = how.before.find(link, was);
    if (i < 0) {
        // (No note: a picture that moved, or that a moved note names from its folder.)
        if (link.wiki) {
            // (Only the files say if it is another now: note_move_edits looks.)
            if (path_base(link.target).find('.') == std::string_view::npos) return false;
            if (was != now) return true;
            for (const std::string& p : note_file_places(link, was, how.before.folders()))
                if (note_moved_to(how.moves, p) != p) return true;
            return renamed(how.moves, how.before.folders().target(link.target, was).rest, how.before.folders()) != nullptr;
        }
        const std::string path = note_target_path(link.target, was, how.before.folders());
        if (path.empty()) return was != now && link.target[0] != '/' && target_out(link.target, was, how.before.folders()) != target_out(link.target, now, how.after.folders());
        return note_target_path(link.target, now, how.after.folders()) != note_moved_to(how.moves, path);
    }
    const std::string want = note_moved_to(how.moves, how.before.notes()[static_cast<u32>(i)].path);
    const i32 k = how.after.find(link, now);
    return k < 0 || how.after.notes()[static_cast<u32>(k)].path != want;
}

std::string note_target_whole(std::string_view target, std::string_view in, const NoteFolders& folders) {
    const std::string path = note_target_text(target);
    return path.starts_with('/') ? path : std::string(path_dir(folders.whole(in))) + "/" + path;
}

NoteLinkEdit note_link_aimed(std::string_view text, const NoteLink& l, std::string_view in, const NoteNames& names, u32 to, std::string_view heading) {
    if (!heading.empty() && heading != l.heading) {
        NoteLink there = l;
        there.heading = heading;
        NoteLinkEdit e = note_link_aimed(text, there, in, names, to);
        if (e.from != l.name_from) return e;  // (the whole link)
        // (The heading it has is from the # on, as it is written.)
        if (!l.heading.empty())
            if (const size_t at = text.find(l.heading, l.name_to); at != kNone && at < l.to) e.to = static_cast<u32>(at + l.heading.size());
        e.text += "#" + (l.wiki ? there.heading : link_encoded(heading, false));
        return e;
    }
    const std::string& want = names.notes()[to].path;
    const bool md = note_file(l.target);
    if (!l.wiki) {
        const std::string path = note_target_written(text, l, want, in, names.folders());
        return {l.name_from, l.name_to, md || l.target.empty() ? path : std::string(no_md(path))};
    }
    // (Written with its folder, it stays so.)
    std::string name = names.link_name(to, in);
    if (const std::string path = names.folders().from(want, in); !name.empty() && l.target.find('/') != std::string::npos && sayable(no_md(path))) name = no_md(path);
    if (!name.empty()) return {l.name_from, l.name_to, name + (md ? ".md" : "")};
    // (A name [[ ]] cannot say: the whole link as Markdown's.)
    std::string link = names.link_to(to, in, l.text);
    if (!l.heading.empty()) link.insert(link.size() - 1, "#" + link_encoded(l.heading, false));
    return {l.from + (l.embed ? 1 : 0), l.to, std::move(link)};
}

std::string note_target_written(std::string_view text, const NoteLink& l, std::string_view path, std::string_view in, const NoteFolders& folders) {
    const bool angled = l.name_from > 0 && l.name_from <= text.size() && text[l.name_from - 1] == '<';
    return l.target.starts_with('/') ? link_encoded(folders.whole(path), angled) : link_encoded(relative_place(path, in, folders), angled);
}

bool note_sayable(std::string_view name) { return sayable(name); }

// A link to a file that is no note: with an extension (".cpp"; not the
// ".2" of "Release 1.2", nor the "Smith" of "Dr. Smith").
bool note_names_file(std::string_view target) {
    const std::string_view name = path_base(target);
    const size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || note_file(name)) return false;
    const std::string_view ext = name.substr(dot + 1);
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    return !ext.empty() && ext.size() <= 5 && letter(ext[0]) && std::ranges::all_of(ext, [&](char c) { return letter(c) || (c >= '0' && c <= '9'); });
}

std::vector<NoteLinkEdit> note_move_edits(std::string_view text, const Note& note, const std::string& now, const NoteMoved& how, const NoteFiles& files, size_t* shut) {
    std::vector<NoteLinkEdit> out;
    if (shut) *shut = 0;
    const NoteFolders &folders = how.before.folders(), &linked = how.after.folders();
    const std::string was = note_moved_back(how.moves, now);
    // (Where a link goes from now on: false, not told, for a note that stays in a folder that may not link there.)
    const auto may = [&](const std::string& place) {
        if (folders.sees(folders.of(now), folders.of(place))) return true;
        if (shut) ++*shut;
        return was != now;
    };
    for (const NoteLink& l : note.links) {
        if (l.name_to > text.size()) continue;
        if (!note_link_moved(l, now, how)) {  // (as it should be; to another folder's, which the one it is in now may not link to?)
            if (shut && folders.of(was) != folders.of(now) && note_link_shut(l, was, folders).empty() && !note_link_shut(l, now, folders).empty()) ++*shut;
            continue;
        }
        const bool angled = l.name_from > 0 && text[l.name_from - 1] == '<';
        const i32 i = how.before.find(l, was);
        if (i < 0) {
            if (l.wiki) {
                // The file it was, where that is now; and what it names now,
                // the moved note beside other files, or the file gone from where it was.
                std::string file, names;
                const NoteFolders::Target t = folders.target(l.target, was);
                for (const std::string& p : note_file_places(l, was, folders))
                    if (const std::string at = note_moved_to(how.moves, p); file.empty() && files.there(at) && note_moved_back(how.moves, at) == p) file = at;
                if (file.empty())
                    if (const std::pair<std::string, std::string>* m = renamed(how.moves, t.rest, folders); m && folders.of(m->first) == t.folder && files.there(m->second)) file = m->second;
                // (By its name alone, from a folder the note has left: anywhere in that.)
                if (file.empty() && files.named && folders.of(was) != folders.of(now) && folders.sees(folders.of(was), t.folder)) file = files.named(path_base(t.rest), t.folder);
                for (const std::string& p : note_file_places(l, now, linked))
                    if (names.empty() && files.there(p)) names = p;
                if (const std::string to = file.empty() ? file : linked.from(file, now); !file.empty() && names != file && sayable(to) && may(file)) out.push_back({l.name_from, l.name_to, to});
                continue;
            }
            const std::string path = note_target_path(l.target, was, folders);
            if (path.empty()) {  // (one of no notes' folder, by a path from the note: from where that is now)
                const std::string file = target_out(l.target, was, folders);
                if (!file.empty() && folders.place(file).empty() && files.there(file)) out.push_back({l.name_from, l.name_to, link_encoded(link_relative(std::string_view(file).substr(1), std::string_view(linked.whole(now)).substr(1)), angled)});
                continue;
            }
            const std::string to = note_moved_to(how.moves, path);
            if (files.there(to) && may(to)) out.push_back({l.name_from, l.name_to, note_target_written(text, l, to, now, linked)});
            continue;
        }
        const std::string want = note_moved_to(how.moves, how.before.notes()[static_cast<u32>(i)].path);
        const i32 k = how.after.at(want);
        if (k >= 0 && may(want)) out.push_back(note_link_aimed(text, l, now, how.after, static_cast<u32>(k)));
    }
    return out;
}

// ---------------------------------------------------------------- rows

std::vector<NoteRow> note_link_rows(const std::vector<NoteHeading>& outline, const std::vector<NoteHit>& backlinks, const std::vector<NoteHit>& mentions, bool more_mentions, const std::set<u8>& shut, const NoteFolders& folders) {
    std::vector<NoteRow> out;
    const auto section = [&](u8 which, const char* name, size_t n, bool more) {
        const bool open = !shut.contains(which);
        out.push_back({NoteRow::kSection, which, open, 0, 0, name, std::to_string(n) + (more ? "+" : "")});
        return open;
    };
    if (section(kNoteOutline, "Outline", outline.size(), false)) {
        u32 top = 6;
        for (const NoteHeading& h : outline) top = std::min(top, h.level);
        for (u32 i = 0; i < outline.size(); ++i) out.push_back({NoteRow::kHeading, kNoteOutline, true, outline[i].level - top, i, outline[i].text, {}});
    }
    const auto hits = [&](u8 which, const char* name, const std::vector<NoteHit>& of, bool more) {
        if (!section(which, name, of.size(), more)) return;
        for (u32 i = 0; i < of.size(); ++i) {
            if (i == 0 || of[i].path != of[i - 1].path) out.push_back({NoteRow::kNote, which, true, 0, i, folders.shown(of[i].path), {}});
            out.push_back({NoteRow::kLine, which, true, 1, i, of[i].text, {}});
        }
    };
    hits(kNoteBacklinks, "Links here", backlinks, false);
    hits(kNoteMentions, "Mentioned, not linked", mentions, more_mentions);
    return out;
}

namespace {

struct TagNode {
    std::string name;  // (its last part, as first written)
    std::map<std::string, TagNode> in;
    std::vector<u32> uses;  // (one for each note, its first)
    std::set<std::string_view> own;    // (those notes)
    std::set<std::string_view> notes;  // (with those of the tags in it)
    u32 first = 0;
};

void tag_rows(const std::vector<NoteTagAt>& uses, const TagNode& at, const std::string& key, u32 depth, const std::set<std::string>& open, const NoteFolders& folders, std::vector<NoteRow>* out) {
    for (const auto& [part, n] : at.in) {
        const std::string mine = key.empty() ? part : key + "/" + part;
        const bool is_open = open.contains(mine);
        out->push_back({NoteRow::kTag, 0, is_open, depth, n.first, (depth ? "" : "#") + n.name, std::to_string(n.notes.size())});
        if (!is_open) continue;
        tag_rows(uses, n, mine, depth + 1, open, folders, out);
        for (const u32 u : n.uses) out->push_back({NoteRow::kNote, 0, true, depth + 1, u, folders.shown(uses[u].path), {}});
    }
}

}  // namespace

std::vector<NoteRow> note_tag_rows(const std::vector<NoteTagAt>& uses, const std::set<std::string>& open, const NoteFolders& folders) {
    TagNode top;
    for (u32 i = 0; i < uses.size(); ++i) {
        TagNode* at = &top;
        for (std::string_view rest = uses[i].name; !rest.empty();) {
            const size_t slash = rest.find('/');
            const std::string_view part = rest.substr(0, slash);
            rest = slash == kNone ? std::string_view() : rest.substr(slash + 1);
            if (part.empty()) continue;
            const auto [it, fresh] = at->in.try_emplace(str_lower(part));
            at = &it->second;
            if (fresh) at->name = part, at->first = i;
            at->notes.insert(uses[i].path);
        }
        if (at != &top && at->own.insert(uses[i].path).second) at->uses.push_back(i);
    }
    std::vector<NoteRow> out;
    tag_rows(uses, top, {}, 0, open, folders, &out);
    return out;
}

std::string note_tag_key(const std::vector<NoteTagAt>& uses, const NoteRow& row) {
    std::string out;
    u32 left = row.depth + 1;
    for (std::string_view rest = uses[row.index].name; !rest.empty() && left > 0;) {
        const size_t slash = rest.find('/');
        if (slash != 0) out += (out.empty() ? "" : "/") + str_lower(rest.substr(0, slash)), --left;
        rest = slash == kNone ? std::string_view() : rest.substr(slash + 1);
    }
    return out;
}

}  // namespace blit
