// The notes folder checked (notehealth.hpp).
#include "notehealth.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <optional>
#include <set>
#include <tuple>

#include "notefiles.hpp"
#include "notesall.hpp"
#include "noteprops.hpp"
#include "notetemplate.hpp"
#include "noteview.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr int kDeepest = 32;
constexpr size_t kMostFiles = 500'000;
constexpr u64 kMentionsFor = 1'000'000'000;   // (ns) how long mentions of unlinked notes are looked for, at most
constexpr const char* kResults = "attachments/results/";  // (what is blit's own there: no note names it)

bool digit(char c) { return c >= '0' && c <= '9'; }
bool goes_on(char c) { return (static_cast<u8>(c) & 0xC0) == 0x80; }  // (a character's second byte on)

std::string no_md(const std::string& path) { return note_file(path) ? path.substr(0, path.size() - 3) : path; }

// A place as the list says it: with its folder's name where there are several.
std::string said_place(const NoteFolders& folders, const std::string& place) { return folders.size() > 1 ? folders.shown(place) : no_md(place); }
// A file's ending, in small letters: ".png".
std::string ending(std::string_view path) {
    const std::string_view name = path_base(path);
    const size_t dot = name.rfind('.');
    return dot == kNone ? std::string() : str_lower(name.substr(dot));
}
std::string counted(size_t n, const char* one, const char* many) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3;) s.insert(at -= 3, ",");
    return s + " " + (n == 1 ? one : many);
}

// ---------------------------------------------------------------- near names

// A name as it is compared: in small letters without its spaces, - and _;
// that without what makes it a plural; and the numbers in it.
struct Name {
    std::string same, stem, numbers;
};
Name name_of(std::string_view s) {
    Name n;
    bool in = false;
    for (const char c : s) {
        if (digit(c)) n.numbers += c;
        else if (in) n.numbers += ' ';
        in = digit(c);
        if (c != ' ' && c != '-' && c != '_') n.same += static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    if (in) n.numbers += ' ';
    n.stem = n.same;
    const auto ends = [&](const char* end) { return n.stem.ends_with(end); };
    if (n.stem.size() < 4 || ends("ss") || ends("us") || ends("is")) return n;
    if (ends("yses")) n.stem.replace(n.stem.size() - 2, 2, "is");  // (analyses)
    else if (n.stem.size() > 4 && ends("ies")) n.stem.replace(n.stem.size() - 3, 3, "y");
    else if (ends("sses") || ends("xes") || ends("ches") || ends("shes")) n.stem.resize(n.stem.size() - 2);
    else if (ends("s")) n.stem.pop_back();
    return n;
}

// Whether a becomes b with `most` letters at most put in, taken out, made
// another, or two changing places.
bool within(std::string_view a, std::string_view b, size_t most) {
    if (a.size() > b.size()) std::swap(a, b);
    if (b.size() - a.size() > most) return false;
    while (!a.empty() && a.front() == b.front()) a.remove_prefix(1), b.remove_prefix(1);
    while (!a.empty() && a.back() == b.back()) a.remove_suffix(1), b.remove_suffix(1);
    if (a.empty()) return b.size() <= most;
    std::vector<size_t> two(b.size() + 1), one(b.size() + 1), now(b.size() + 1);
    for (size_t k = 0; k <= b.size(); ++k) one[k] = k;
    for (size_t i = 1; i <= a.size(); ++i) {
        now[0] = i;
        size_t least = i;
        for (size_t k = 1; k <= b.size(); ++k) {
            now[k] = std::min({one[k] + 1, now[k - 1] + 1, one[k - 1] + (a[i - 1] != b[k - 1])});
            if (i > 1 && k > 1 && a[i - 1] == b[k - 2] && a[i - 2] == b[k - 1]) now[k] = std::min(now[k], two[k - 2] + 1);
            least = std::min(least, now[k]);
        }
        if (least > most) return false;
        two.swap(one);
        one.swap(now);
    }
    return one[b.size()] <= most;
}

// How near two names are: 3 the same, 2 but for a plural, 1 but for a slip, 0 not.
int nearness(const Name& a, const Name& b) {
    if (a.numbers != b.numbers || a.same.empty() || b.same.empty()) return 0;
    if (a.same == b.same) return 3;
    if (a.stem == b.stem) return 2;
    const size_t least = std::min(a.stem.size(), b.stem.size());
    return least >= 5 && a.stem[0] == b.stem[0] && within(a.stem, b.stem, least >= 12 ? 2 : 1) ? 1 : 0;
}

// Names to find the nearest one of: the only one as near as any.
class Nearest {
public:
    void add(std::string_view name, u32 of) {
        Name n = name_of(name);
        if (!n.same.empty()) by_[static_cast<u8>(n.same[0])].emplace_back(std::move(n), of);
    }
    std::optional<u32> find(std::string_view name) const {
        const Name n = name_of(name);
        if (n.same.empty()) return std::nullopt;
        int best = 0;
        std::optional<u32> out;
        for (const auto& [other, of] : by_[static_cast<u8>(n.same[0])]) {
            const int k = nearness(n, other);
            if (k > best) best = k, out = of;
            else if (k && k == best && out != of) out.reset();
        }
        return out;
    }

private:
    std::array<std::vector<std::pair<Name, u32>>, 256> by_;
};

// ---------------------------------------------------------------- texts

// Every name of a picture a text says, wherever: "plot.png" of
// <img src="a/plot.png">, "the plot.png" too. Each in small letters.
void names_said(std::string_view text, const std::function<bool(std::string_view)>& picture, std::unordered_map<std::string, u32>* said) {
    const auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; };
    for (size_t dot = text.find('.'); dot != kNone; dot = text.find('.', dot + 1)) {
        size_t end = dot + 1;
        while (end < text.size() && end - dot <= 5 && letter(text[end])) ++end;
        if (end - dot < 3 || (end < text.size() && letter(text[end])) || !picture(text.substr(dot, end - dot))) continue;
        size_t from = dot;
        while (from > 0 && dot - from < 255 && !std::strchr("/\\\"'()<>[]|=\n\r\t", text[from - 1])) --from;
        // (With what is before each space or mark, and without: a name can have them.)
        for (size_t at = from; at < dot;) {
            const std::string_view name = text.substr(at, end - at);
            if (name[0] != ' ' && name[0] != '`') ++(*said)[str_lower(note_target_whole(name, {}, {}).substr(1))];
            const size_t space = text.find_first_of(" `*_,;:!{}", at);
            if (space >= dot) break;
            at = space + 1;
        }
    }
}

// The bytes a link's heading has with its #, in the text (from == to: none).
std::pair<u32, u32> heading_at(std::string_view text, const NoteLink& l) {
    if (l.heading.empty() || l.to > text.size()) return {l.name_to, l.name_to};
    const size_t at = text.substr(0, l.to).find(l.heading, l.name_to);
    return at == kNone ? std::pair{l.name_to, l.name_to} : std::pair{l.name_to, static_cast<u32>(at + l.heading.size())};
}

bool links_alike(const NoteLink& a, const NoteLink& b) { return a.target == b.target && a.heading == b.heading && a.wiki == b.wiki && a.embed == b.embed; }

// A link that defines a [label] for others: its text is no text of the note's.
bool defines(std::string_view text, const NoteLink& l) { return !l.wiki && l.to <= text.size() && text[l.to - 1] != ')'; }

// What is left of a link taken away: its text, as it is written.
std::string left_of(std::string_view text, const NoteLink& l) {
    if (l.embed) return {};
    const std::string_view all = text.substr(l.from, l.to - l.from);
    if (!l.wiki) {
        const size_t close = all.substr(0, l.name_from - l.from).rfind("](");
        return close == kNone ? l.text : std::string(all.substr(1, close - 1));
    }
    return !l.text.empty() ? l.text : !l.target.empty() ? l.target : l.heading;
}

// A heading as a Markdown link names it: "parse-trees".
std::string anchor(std::string_view heading) {
    std::string out;
    for (const char c : str_lower(heading))
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || (c & 0x80)) out += c;
        else if (c == ' ') out += '-';
    return out;
}

// A link as it is written, as far as the index knows.
std::string written(const NoteLink& l) {
    const std::string to = l.target + (l.heading.empty() ? "" : "#" + l.heading), bang = l.embed ? "!" : "";
    if (l.wiki) return bang + "[[" + to + (l.text.empty() ? "" : "|" + l.text) + "]]";
    std::string text = l.text;
    std::ranges::replace(text, '\n', ' ');
    return bang + "[" + text + "](" + to + ")";
}

// The notes nobody has to link to: found by their day or their name.
bool stands_alone(std::string_view path) {
    const std::string name = str_lower(path_base(path));
    return note_is_template(path) || !note_day_of(path).empty() || path == kNotesInbox || path == kNotePropsFile || path == kNoteViewsFile || name == "readme.md" || name == "index.md";
}

const char* kind_name(int kind) {
    static constexpr const char* kNames[] = {"Broken links", "Notes nothing links to", "Unused pictures", "Nearly the same tags", "Empty notes"};
    return kNames[kind];
}

}  // namespace

bool note_near(std::string_view a, std::string_view b) { return nearness(name_of(a), name_of(b)) > 0; }

bool note_says_nothing(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    const std::vector<std::string_view> lines = str_split(text, '\n');
    size_t k = 0;
    if (str_trim(lines[0]) == "---") {
        const auto shut = std::find_if(lines.begin() + 1, lines.end(), [](std::string_view l) { return str_trim(l) == "---" || str_trim(l) == "..."; });
        if (shut != lines.end()) {
            k = static_cast<size_t>(shut - lines.begin()) + 1;
            bool known = true;  // (what a key blit has no use for says is kept: it is the note)
            for (size_t i = 1; i + 1 < k; ++i) {
                const std::string_view l = str_trim(lines[i]);
                if (l.empty() || l[0] == '#') continue;
                const size_t colon = l.find(':');
                const bool item = l[0] == '-' || lines[i][0] == ' ' || lines[i][0] == '\t';
                if (!item) {
                    const std::string key = str_lower(str_trim(l.substr(0, colon)));
                    known = key == "tags" || key == "aliases" || key == "date" || key == "title";
                }
                if (!known && (item || colon == kNone || !str_trim(l.substr(colon + 1)).empty())) return false;
            }
        }
    }
    bool heading = false;
    for (; k < lines.size(); ++k) {
        const std::string_view l = str_trim(lines[k]);
        if (const size_t n = l.find_first_not_of('#'); !l.empty() && n != 0 && n <= 6 && (n == kNone || l[n] == ' ')) {
            if (n != kNone && std::exchange(heading, true)) return false;
        } else if (l.find_first_not_of("-*+[]> \t") != kNone) {
            return false;
        }
    }
    return true;
}

std::vector<std::vector<std::string>> note_near_tags(const std::map<std::string, u32>& tags) {
    // Every tag and those it is nested in, with how many have it or one in it.
    std::map<std::string, u32> all;
    for (const auto& [tag, n] : tags)
        for (size_t to = tag.find('/');; to = tag.find('/', to + 1)) {
            all[tag.substr(0, to)] += n;
            if (to == kNone) break;
        }
    struct One {
        std::string last;               // its last part
        std::vector<std::string> tags;  // (more than one where those they are in are near)
        u32 n = 0;
        size_t with = 0;                // the first of its set
    };
    std::vector<std::vector<std::string>> out;
    std::map<std::string, std::string> as;  // (each tag as the most used of its set says it)
    const auto add = [&](std::vector<std::string> set) {
        std::ranges::stable_sort(set, [&](const std::string& a, const std::string& b) { return all[a] > all[b]; });
        if (std::ranges::find(out, set) == out.end()) out.push_back(std::move(set));
    };
    std::map<size_t, std::vector<std::string>> deep;
    for (const auto& [tag, n] : all) deep[static_cast<size_t>(std::ranges::count(tag, '/'))].push_back(tag);
    for (const auto& [_, level] : deep) {
        std::map<std::string, std::map<std::string, One>> under;  // (by what they are in, as that is said)
        for (const std::string& tag : level) {
            const size_t slash = tag.rfind('/');
            const std::string last = tag.substr(slash == kNone ? 0 : slash + 1);
            One& o = under[slash == kNone ? std::string() : as[tag.substr(0, slash)]][last];
            o.last = last;
            o.tags.push_back(tag);
            o.n += all[tag];
        }
        for (auto& [in, ones] : under) {
            std::vector<One*> at;
            std::vector<Name> names;
            for (auto& [last, o] : ones) o.with = at.size(), at.push_back(&o), names.push_back(name_of(last));
            const auto first = [&](size_t i) {
                while (at[i]->with != i) i = at[i]->with;
                return i;
            };
            std::map<char, std::vector<size_t>> letter;
            for (size_t i = 0; i < at.size(); ++i)
                if (!names[i].same.empty()) letter[names[i].same[0]].push_back(i);
            for (const auto& [c, some] : letter)
                for (size_t a = 0; a < some.size(); ++a)
                    for (size_t b = a + 1; b < some.size(); ++b)
                        if (nearness(names[some[a]], names[some[b]])) {
                            const size_t x = first(some[a]), y = first(some[b]);
                            at[std::max(x, y)]->with = std::min(x, y);
                        }
            std::map<size_t, std::vector<size_t>> sets;
            for (size_t i = 0; i < at.size(); ++i) sets[first(i)].push_back(i);
            for (const auto& [_, set] : sets) {
                const size_t top = *std::ranges::max_element(set, {}, [&](size_t i) { return at[i]->n; });
                std::vector<std::string> say;
                for (const size_t i : set)
                    for (const std::string& t : at[i]->tags) as[t] = (in.empty() ? "" : in + "/") + at[top]->last, say.push_back(t);
                if (set.size() > 1) add(std::move(say));
            }
        }
    }
    // "cs-pl" and "cs/pl".
    std::map<std::string, std::vector<std::string>> flat;
    for (const auto& [tag, n] : tags) {
        std::string s = name_of(tag).same;
        std::erase(s, '/');
        if (s.size() > 3) flat[s].push_back(tag);
    }
    for (auto& [_, set] : flat)
        if (std::ranges::any_of(set, [&](const std::string& t) { return std::ranges::count(t, '/') != std::ranges::count(set[0], '/'); })) add(std::move(set));
    return out;
}

std::string NoteProblem::key() const {
    std::string out = std::to_string(kind) + "\n" + path + "\n" + (kind == kLink ? what : std::string());
    for (const std::string& t : tags) out += "\n" + t;
    return out;
}

// ---------------------------------------------------------------- the folder

bool note_file_there(const std::string& path, u64* id) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return false;
    *id = static_cast<u64>(st.st_ino) ^ (static_cast<u64>(st.st_dev) << 48);
    return true;
}

namespace {

// (key: what the places of the folder's files start with.)
void files_in(const std::string& folder, const std::string& key, std::vector<NoteOtherFile>* out) {
    std::set<u64> seen;  // (a folder linked to from inside itself is not gone round)
    std::vector<std::pair<std::string, int>> todo{{std::string(), 0}};
    for (size_t k = 0; k < todo.size() && out->size() < kMostFiles; ++k) {
        const auto [dir, depth] = todo[k];
        const std::string at = dir.empty() ? folder : folder + "/" + dir;
        u64 id = 0;
        if (depth > kDeepest || !note_file_there(at, &id) || !seen.insert(id).second) continue;
        DIR* d = ::opendir(at.c_str());
        if (!d) continue;
        while (const dirent* e = ::readdir(d)) {
            const std::string_view name = e->d_name;
            if (name.starts_with('.') || note_file(name)) continue;
            struct stat st{};
            if (::fstatat(::dirfd(d), e->d_name, &st, 0) != 0) continue;
            std::string rel = dir.empty() ? std::string(name) : dir + "/" + std::string(name);
            if (S_ISDIR(st.st_mode)) todo.emplace_back(std::move(rel), depth + 1);
            else if (S_ISREG(st.st_mode)) out->push_back({key + rel, static_cast<u64>(st.st_ino) ^ (static_cast<u64>(st.st_dev) << 48)});
        }
        ::closedir(d);
    }
}

}  // namespace

std::vector<NoteOtherFile> note_other_files(const NoteFolders& folders) {
    std::vector<NoteOtherFile> out;
    for (size_t f = 0; f < folders.size(); ++f) files_in(folders.all()[f].path, folders.key(f), &out);
    std::ranges::sort(out, {}, &NoteOtherFile::path);
    return out;
}

// ---------------------------------------------------------------- checked

NoteHealth note_health(NotesAll& db, const std::map<std::string, std::string>& open, const std::vector<NoteOtherFile>& files, const std::string& today, const NoteDisk& disk) {
    NoteHealth out;
    const std::vector<NoteInfo> infos = db.notes();
    out.names = NoteNames(infos, db.folders());
    out.notes = static_cast<u32>(infos.size());
    const NoteNames& names = out.names;
    const NoteFolders& folders = names.folders();
    const auto is_template = [&](std::string_view path) { return note_is_template(folders.inner(path)); };
    const auto stopped = [&] { return disk.stop && disk.stop(); };

    // What each note says of the others.
    std::vector<std::pair<std::string, NoteLink>> links;
    std::vector<NoteTagAt> tags;
    std::unordered_map<std::string, u32> said;  // (pictures' names, wherever they are said)
    std::set<std::string> empty, unread;
    db.each_link([&](const std::string& path, const NoteLink& l) {
        if (!l.outside() && !is_template(path) && !open.contains(path)) links.emplace_back(path, l);
    });
    for (NoteTagAt& t : db.tags_at())
        if (!is_template(t.path) && !open.contains(t.path)) tags.push_back(std::move(t));
    db.each_text([&](const std::string& path, std::string_view text, i64 size) {
        if (open.contains(path)) return true;
        if (text.empty() && size > 0) unread.insert(path);
        else if (note_says_nothing(text)) empty.insert(path);
        names_said(text, disk.picture, &said);
        return !stopped();
    });
    for (const auto& [path, text] : open) {
        const Note note = note_read(text);
        names_said(text, disk.picture, &said);
        if (is_template(path)) continue;
        for (const NoteLink& l : note.links)
            if (!l.outside()) links.emplace_back(path, l);
        for (const NoteTag& t : note.tags) tags.push_back({t.name, path, t.line, 0});
        if (note_says_nothing(text) && names.at(path) >= 0) empty.insert(path);
    }
    out.unread.assign(unread.begin(), unread.end());

    // The folder a link names, and the note or the file in it.
    const auto target_of = [&](const NoteLink& l, const std::string& in) -> std::pair<size_t, std::string> {
        if (l.wiki && !l.target.starts_with('/')) {
            const NoteFolders::Target t = folders.target(l.target, in);
            return {t.folder, std::string(t.rest)};
        }
        const std::string at = note_target_path(l.target, in, folders);
        return {at.empty() ? folders.of(in) : folders.of(at), std::string(path_base(note_target_whole(l.target, {}, {})))};
    };
    const auto base = [&](const std::string& place) { return std::string(path_base(folders.inner(place))); };

    // Where a link goes: a note, a file of a folder, or somewhere else there is.
    std::unordered_map<std::string, u32> file_at, named;  // (by place; by name after the folder's key, the nearest the top)
    std::unordered_map<u64, u32> file_id;
    for (u32 i = 0; i < files.size(); ++i) {
        file_at.emplace(files[i].path, i);
        const auto [it, fresh] = named.emplace(folders.key(folders.of(files[i].path)) + base(files[i].path), i);
        if (!fresh && std::ranges::count(files[i].path, '/') < std::ranges::count(files[it->second].path, '/')) it->second = i;
        if (files[i].id) file_id.emplace(files[i].id, i);
    }
    struct Goes {
        enum : u8 { kNowhere, kNote, kFile, kElsewhere } to = kNowhere;
        u32 at = 0;
    };
    std::unordered_map<std::string, std::pair<bool, u64>> looked;
    const auto on_disk = [&](const std::string& whole, Goes* g) {
        const auto [it, fresh] = looked.try_emplace(whole);
        if (fresh) it->second.first = disk.there(whole, &it->second.second);
        if (!it->second.first) return false;
        const auto f = file_id.find(it->second.second);
        *g = f != file_id.end() ? Goes{Goes::kFile, f->second} : Goes{Goes::kElsewhere, 0};
        return true;
    };
    const auto goes = [&](const NoteLink& l, const std::string& in) -> Goes {
        if (const i32 i = names.find(l, in); i >= 0) return {Goes::kNote, static_cast<u32>(i)};
        if (l.target.empty()) return {Goes::kElsewhere, 0};
        const std::vector<std::string> places = note_file_places(l, in, folders);
        for (const std::string& p : places)
            if (const auto it = file_at.find(p); it != file_at.end()) return {Goes::kFile, it->second};
        if (const auto [f, name] = target_of(l, in); l.wiki)
            if (const auto it = named.find(folders.key(f) + std::string(path_base(name))); it != named.end()) return {Goes::kFile, it->second};
        Goes g;
        for (const std::string& p : places)
            if (on_disk(folders.whole(p), &g)) return g;
        if (!l.wiki || l.target[0] == '/') (void)on_disk(note_target_whole(l.target, in, folders), &g);
        return g;
    };

    // The nearest of what there is to what a broken link names, in the folder it names.
    std::vector<Nearest> near_note(folders.size()), near_file(folders.size());
    for (u32 i = 0; i < names.names().size(); ++i)
        if (const NoteNames::Name& n = names.names()[i]; !is_template(names.notes()[n.note].path)) near_note[folders.of(names.notes()[n.note].path)].add(n.text, n.note);
    std::unordered_map<std::string, std::vector<u32>> file_low;
    for (u32 i = 0; i < files.size(); ++i) {
        const size_t f = folders.of(files[i].path);
        near_file[f].add(base(files[i].path), i);
        file_low[folders.key(f) + str_lower(base(files[i].path))].push_back(i);
    }
    std::vector<bool> used(files.size()), linked(names.notes().size());
    const auto near_of = [&](const NoteLink& l, const std::string& in, bool file) -> std::optional<std::string> {
        const auto [f, said_as] = target_of(l, in);
        const std::string name(path_base(said_as));
        if (f >= folders.size()) return std::nullopt;
        if (file) {
            const auto it = file_low.find(folders.key(f) + str_lower(name));
            const std::optional<u32> i = it != file_low.end() && it->second.size() == 1 ? it->second[0] : near_file[f].find(name);
            // (Of the same sort: plot.png is not plot.pdf misspelt.)
            if (!i || ending(name) != ending(files[*i].path) || (l.wiki && !note_sayable(folders.inner(files[*i].path)))) return std::nullopt;
            return files[*i].path;
        }
        NoteLink leaf;
        leaf.wiki = true;
        leaf.target = folders.all()[f].name + ":" + std::string(note_title(name));
        const i32 k = names.find(leaf, in);
        const std::optional<u32> i = k >= 0 && !is_template(names.notes()[static_cast<u32>(k)].path) ? static_cast<u32>(k) : near_note[f].find(note_title(name));
        return i ? std::optional(names.notes()[*i].path) : std::nullopt;
    };
    std::unordered_map<u32, std::vector<NoteHeading>> headings;
    const auto headings_of = [&](u32 note) -> const std::vector<NoteHeading>& {
        const auto [it, fresh] = headings.try_emplace(note);
        const std::string& path = names.notes()[note].path;
        if (fresh) it->second = note_read(open.contains(path) ? open.at(path) : db.text(path)).headings;
        return it->second;
    };

    std::vector<NoteProblem>& all = out.problems;
    std::set<std::pair<std::string, std::string>> told;  // (a note's broken links that are written alike)
    std::unordered_map<u32, std::set<std::string>> to_empty;
    std::unordered_map<std::string, u32> links_said;
    size_t n = 0;
    for (const auto& [in, l] : links) {
        if (++n % 256 == 0 && stopped()) return out.wrong = "stopped", out;
        const bool file = note_names_file(l.target) || l.target.starts_with('/');
        if (file) ++links_said[str_lower(path_base(note_target_whole(l.target, {}, {})))];
        const Goes g = goes(l, in);
        if (g.to == Goes::kFile) used[g.at] = true;
        NoteProblem p;
        if (g.to == Goes::kNote) {
            const std::string& path = names.notes()[g.at].path;
            if (path != in) {
                linked[g.at] = true;
                if (empty.contains(path)) to_empty[g.at].insert(in);
            }
            if (l.heading.empty() || unread.contains(path)) continue;
            const std::vector<NoteHeading>& have = headings_of(g.at);
            Note only;
            only.headings = have;
            if (note_heading_line(only, l.heading) >= 0) continue;
            const std::string gone = l.heading.substr(l.heading.rfind('#') + 1);
            p.why = path == in ? "no such heading here" : "no such heading in " + folders.titled(path);
            Nearest near;
            for (u32 i = 0; i < have.size(); ++i) near.add(l.wiki ? have[i].text : anchor(have[i].text), i);
            if (const std::optional<u32> i = near.find(gone)) {
                const std::string to = l.wiki ? have[*i].text : anchor(have[*i].text);
                if (!l.wiki || note_sayable(to)) p.fixes.push_back({NoteFix::kHeading, to});
            }
            if (!l.target.empty()) p.fixes.push_back({NoteFix::kHeading, {}});
        } else if (p.why = note_link_shut(l, in, folders); !p.why.empty()) {
            // (Whether there is such a note is not said either.)
        } else if (g.to == Goes::kNowhere) {
            p.why = file ? "no such file" : "no such note";
            if (const std::optional<std::string> to = near_of(l, in, file)) {
                p.fixes.push_back({NoteFix::kAim, *to});
                if (file) used[file_at.at(*to)] = true;  // (what the fix would show is not to go)
            }
        } else {
            continue;
        }
        if (!told.emplace(in, (l.wiki ? "[" : "(") + std::string(l.embed ? "!" : " ") + l.target + "#" + l.heading).second) continue;
        p.kind = NoteProblem::kLink;
        p.path = in;
        p.line = l.line;
        p.what = written(l);
        p.link = l;
        const bool shut = !note_link_shut(l, in, folders).empty();
        if (!shut) p.fixes.push_back({NoteFix::kText, {}});
        if (g.to == Goes::kNowhere && !file && !shut) {
            std::string why, as = l.target;
            if (!l.wiki)
                if (as = note_target_path(l.target, in, folders); !as.empty()) as = folders.from(as, in);
            const std::string to = note_new_place(as, in, folders, &why);
            if (!to.empty()) p.fixes.push_back({NoteFix::kMake, to});
        }
        all.push_back(std::move(p));
    }

    // Notes nothing links to, and those with nothing in them.
    const u64 until = now_ns() + kMentionsFor;
    for (u32 i = 0; i < names.notes().size(); ++i) {
        const std::string& path = names.notes()[i].path;
        if (stopped()) return out.wrong = "stopped", out;
        NoteProblem p;
        p.path = path;
        p.what = said_place(folders, path);
        if (empty.contains(path)) {
            // (Today's is begun, and is to be written in yet.)
            if (is_template(path) || note_day_of(folders.inner(path)) == today) continue;
            p.kind = NoteProblem::kEmpty;
            if (const auto it = to_empty.find(i); it != to_empty.end()) {
                p.in.assign(it->second.begin(), it->second.end());
                p.why = "linked to in " + counted(p.in.size(), "note", "notes");
                p.fixes.push_back({NoteFix::kUnlink, {}});
            }
            p.fixes.push_back({NoteFix::kDelete, {}});
        } else {
            if (linked[i] || stands_alone(folders.inner(path))) continue;
            p.kind = NoteProblem::kOrphan;
            bool more = false;
            if (now_ns() < until)
                if (const std::vector<NoteHit> hits = db.mentions(path, names, 1, &more); !hits.empty() && !is_template(hits[0].path)) p.fixes.push_back({NoteFix::kMention, hits[0].path});
            p.fixes.push_back({NoteFix::kLinkIn, {}});
            p.fixes.push_back({NoteFix::kDelete, {}});
        }
        all.push_back(std::move(p));
    }

    // Pictures no note shows, nor says the name of anywhere else.
    for (u32 i = 0; i < files.size(); ++i) {
        const std::string& path = files[i].path;
        if (used[i] || !disk.picture(path) || folders.inner(path).starts_with(kResults)) continue;
        const std::string name = str_lower(base(path));
        const auto s = said.find(name), k = links_said.find(name);
        if (s != said.end() && s->second > (k == links_said.end() ? 0 : k->second)) continue;
        NoteProblem p;
        p.kind = NoteProblem::kPicture;
        p.path = path;
        p.what = said_place(folders, path);
        p.fixes.push_back({NoteFix::kDelete, {}});
        all.push_back(std::move(p));
    }

    // Tags.
    std::map<std::string, std::set<std::string>> in;  // (the notes with a tag, or one nested in it)
    std::map<std::string, u32> uses;
    std::map<std::string, const NoteTagAt*> first;
    for (const NoteTagAt& t : tags) {
        const std::string key = str_lower(t.name);
        for (size_t to = key.find('/');; to = key.find('/', to + 1)) {
            in[key.substr(0, to)].insert(t.path);
            first.try_emplace(key.substr(0, to), &t);
            if (to == kNone) break;
        }
        uses[key];
    }
    for (auto& [key, u] : uses) u = static_cast<u32>(in[key].size());
    for (std::vector<std::string>& set : note_near_tags(uses)) {
        NoteProblem p;
        p.kind = NoteProblem::kTag;
        std::ranges::stable_sort(set, [&](const std::string& a, const std::string& b) { return in[a].size() > in[b].size(); });
        std::set<std::string> notes;
        for (const std::string& t : set) {
            const std::string as = first[t]->name.substr(0, t.size());
            p.what += (p.what.empty() ? "#" : ", #") + as + " " + std::to_string(in[t].size());
            p.fixes.push_back({NoteFix::kTag, as});
            notes.insert(in[t].begin(), in[t].end());
        }
        const NoteTagAt& rare = *first[set.back()];
        p.path = rare.path;
        p.line = rare.line;
        p.in.assign(notes.begin(), notes.end());
        p.tags = std::move(set);
        all.push_back(std::move(p));
    }
    std::ranges::stable_sort(all, [](const NoteProblem& a, const NoteProblem& b) { return std::tie(a.kind, a.kind == NoteProblem::kTag ? a.what : a.path, a.line) < std::tie(b.kind, b.kind == NoteProblem::kTag ? b.what : b.path, b.line); });
    return out;
}

// ---------------------------------------------------------------- put right

NoteFixes note_health_fixes(const NoteHealth& health, const std::vector<const NoteProblem*>& of, const std::string& link_in, const std::function<bool(const std::string& path, std::string* text)>& read) {
    NoteFixes out;
    const NoteNames& names = health.names;
    const NoteFolders& folders = names.folders();
    std::map<std::string, std::vector<const NoteProblem*>> todo;  // (by the note that is changed)
    std::set<std::string> gone, made;
    for (const NoteProblem* p : of) {
        if (p->fix >= p->fixes.size()) continue;
        const NoteFix& f = p->fixes[p->fix];
        switch (f.how) {
            case NoteFix::kAim:
            case NoteFix::kHeading:
            case NoteFix::kText: todo[p->path].push_back(p); break;
            case NoteFix::kMake:
                if (made.insert(str_lower(f.to)).second) out.make.push_back(f.to);
                break;
            case NoteFix::kMention: todo[f.to].push_back(p); break;
            case NoteFix::kLinkIn:
                if (!link_in.empty() && link_in != p->path && folders.sees(folders.of(link_in), folders.of(p->path))) todo[link_in].push_back(p);
                break;
            case NoteFix::kUnlink:
                for (const std::string& n : p->in) todo[n].push_back(p);
                gone.insert(p->path);
                break;
            case NoteFix::kDelete: gone.insert(p->path); break;
            case NoteFix::kTag:
                for (const std::string& n : p->in) todo[n].push_back(p);
                break;
        }
    }
    out.remove.assign(gone.begin(), gone.end());
    for (const auto& [path, problems] : todo) {
        if (gone.contains(path)) continue;
        std::string text;
        if (!read(path, &text)) {
            out.unread.push_back(path);
            continue;
        }
        const Note note = note_read(text);
        std::vector<NoteLinkEdit> edits;
        std::string end;
        for (const NoteProblem* p : problems) {
            const NoteFix& f = p->fixes[p->fix];
            const size_t before = edits.size();
            const auto unlink = [&](const NoteLink& l) {
                if (!defines(text, l)) edits.push_back({l.from, l.to, left_of(text, l)});
            };
            const i32 me = f.how == NoteFix::kAim ? (note_file(f.to) ? names.at(f.to) : -1) : names.at(p->path);
            switch (f.how) {
                case NoteFix::kAim:
                    for (const NoteLink& l : note.links) {
                        if (!links_alike(l, p->link)) continue;
                        if (me >= 0) edits.push_back(note_link_aimed(text, l, path, names, static_cast<u32>(me)));
                        else edits.push_back({l.name_from, l.name_to, l.wiki ? folders.from(f.to, path) : note_target_written(text, l, f.to, path, folders)});
                    }
                    break;
                case NoteFix::kHeading:
                    for (const NoteLink& l : note.links) {
                        const auto [a, b] = heading_at(text, l);
                        if (links_alike(l, p->link) && a < b) edits.push_back({a, b, f.to.empty() ? std::string() : "#" + f.to});
                    }
                    break;
                case NoteFix::kText:
                    for (const NoteLink& l : note.links)
                        if (links_alike(l, p->link)) unlink(l);
                    break;
                case NoteFix::kUnlink:
                    for (const NoteLink& l : note.links)
                        if (me >= 0 && !l.outside() && names.find(l, path) == me) unlink(l);
                    break;
                case NoteFix::kMention: {
                    if (me < 0) break;
                    std::vector<std::string> as{std::string(note_title(folders.inner(p->path)))};
                    for (const std::string& a : names.notes()[static_cast<u32>(me)].aliases) as.push_back(a);
                    const std::vector<NoteMention> says = note_mentions(text, as);
                    if (says.empty()) break;
                    const NoteMention& m = says[0];
                    const size_t start = m.from ? text.rfind('\n', m.from - 1) : kNone;
                    const bool table = str_trim_left(std::string_view(text).substr(start == kNone ? 0 : start + 1)).starts_with('|');
                    edits.push_back({m.from, m.to, names.link_to(static_cast<u32>(me), path, std::string_view(text).substr(m.from, m.to - m.from), table)});
                    break;
                }
                case NoteFix::kLinkIn:
                    if (me >= 0) end += "- " + names.link_to(static_cast<u32>(me), path, {}) + "\n";
                    continue;
                case NoteFix::kTag: {
                    const std::string to = str_lower(f.to);
                    for (const NoteTag& t : note.tags) {
                        const std::string key = str_lower(t.name);
                        for (const std::string& was : p->tags) {
                            if (was == to || !(key == was || key.starts_with(was + "/"))) continue;
                            const u32 from = t.from + (text[t.from] == '#' ? 1 : 0);
                            edits.push_back({from, from + static_cast<u32>(was.size()), f.to});
                            break;
                        }
                    }
                    continue;  // (one of its tags alone, already right: nothing to change there)
                }
                case NoteFix::kMake:
                case NoteFix::kDelete: break;
            }
            if (edits.size() == before) ++out.passed;
        }
        if (!end.empty()) {
            // (A list of its own, after a line left empty, but for a list the note ends with.)
            const std::string_view body = std::string_view(text).substr(0, text.find_last_not_of("\r\n") + 1);
            const std::string_view last = str_trim_left(body.substr(body.rfind('\n') + 1));
            const bool list = last.size() > 1 && std::strchr("-*+", last[0]) && last[1] == ' ';
            const size_t ended = std::ranges::count(std::string_view(text).substr(body.size()), '\n'), wanted = body.empty() ? 0 : list ? 1 : 2;
            edits.push_back({static_cast<u32>(text.size()), static_cast<u32>(text.size()), std::string(wanted > ended ? wanted - ended : 0, '\n') + end});
        }
        std::ranges::stable_sort(edits, {}, &NoteLinkEdit::from);
        u32 floor = 0;
        std::erase_if(edits, [&](const NoteLinkEdit& e) {
            if (e.from < floor) return true;
            floor = e.to;
            return false;
        });
        if (!edits.empty()) out.edits.emplace_back(path, std::move(edits));
    }
    return out;
}

// ---------------------------------------------------------------- the list

namespace {

size_t wide(std::string_view s) { return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return !goes_on(c); })); }

// s in so many columns: cut (in a path, what is before its end), or blanks after it.
std::string in_columns(std::string_view s, size_t cols, bool path) {
    const size_t w = wide(s);
    if (w <= cols) return std::string(s) + std::string(cols - w, ' ');
    size_t at = 0;
    if (path) {
        for (size_t drop = w - cols + 1; drop; --drop)
            do ++at;
            while (at < s.size() && goes_on(s[at]));
        return "\xE2\x80\xA6" + std::string(s.substr(at));
    }
    for (size_t keep = cols - 1; keep; --keep)
        do ++at;
        while (at < s.size() && goes_on(s[at]));
    return std::string(s.substr(0, at)) + "\xE2\x80\xA6";
}

std::string fix_said(const NoteProblem& p, const NoteFolders& folders) {
    if (p.fixes.empty()) return "only by hand";
    const NoteFix& f = p.fixes[p.fix];
    switch (f.how) {
        case NoteFix::kAim: return "link to " + said_place(folders, f.to);
        case NoteFix::kHeading: return f.to.empty() ? "link to the whole note" : "link to #" + f.to;
        case NoteFix::kText: return p.link.embed ? "take it out" : "keep its text, not the link";
        case NoteFix::kMake: return "make the note " + said_place(folders, f.to);
        case NoteFix::kMention: return "link it where " + said_place(folders, f.to) + " names it";
        case NoteFix::kLinkIn: return "link it from a note you choose";
        case NoteFix::kDelete: return "delete it";
        case NoteFix::kUnlink: return "delete it, and the links to it";
        case NoteFix::kTag: return "all #" + f.to;
    }
    return {};
}

}  // namespace

NoteHealthPage note_health_page(const NoteHealth& health) {
    NoteHealthPage page;
    const auto put = [&](u8 style, std::string_view s) {
        if (s.empty()) return;
        if (page.style.empty() || page.style.back() != style) page.off.push_back(static_cast<u32>(page.text.size())), page.style.push_back(style);
        // (A note's own text in it: always one line.)
        for (const char c : s) page.text += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
    };
    const auto end = [&](NoteHealthRow row) { page.text += '\n', page.rows.push_back(row); };
    const std::vector<NoteProblem>& all = health.problems;
    const NoteFolders& folders = health.names.folders();
    const size_t on = static_cast<size_t>(std::ranges::count(all, true, &NoteProblem::on));
    put(3, all.empty() ? "Nothing wrong in " + counted(health.notes, "note", "notes") : counted(all.size(), "problem", "problems") + " in " + counted(health.notes, "note", "notes"));
    if (on) put(3, ", " + counted(on, "ticked", "ticked"));
    end({});
    put(4, all.empty() ? "r: check again" : "x: tick   a: all of its kind   c: another fix");
    end({});
    if (!all.empty()) put(4, "f: show the fixes, then make them   Enter: go there"), end({}), put(4, "] [: next kind, previous   r: check again"), end({});
    if (!health.unread.empty()) {
        std::string which;
        for (size_t i = 0; i < std::min<size_t>(health.unread.size(), 5); ++i) which += (i ? ", " : "") + said_place(folders, health.unread[i]);
        put(2, (health.unread.size() == 1 ? "This note is too large to be read, or no text, so what it links to is not known: " : "These notes are too large to be read, or no text, so what they link to is not known: ") + which + (health.unread.size() > 5 ? " and " + std::to_string(health.unread.size() - 5) + " more" : ""));
        end({});
    }
    for (size_t i = 0; i < all.size();) {
        size_t to = i;
        while (to < all.size() && all[to].kind == all[i].kind) ++to;
        const i32 kind = all[i].kind;
        const auto place = [&](const NoteProblem& p) { return p.kind == NoteProblem::kLink ? said_place(folders, p.path) + ":" + std::to_string(p.line + 1) : p.kind == NoteProblem::kTag ? std::string() : p.what; };
        const auto what = [](const NoteProblem& p) { return p.kind == NoteProblem::kLink || p.kind == NoteProblem::kTag ? p.what : std::string(); };
        size_t wide_place = 0, wide_what = 0, wide_why = 0;
        for (size_t k = i; k < to; ++k) {
            wide_place = std::max(wide_place, wide(place(all[k])));
            wide_what = std::max(wide_what, wide(what(all[k])));
            wide_why = std::max(wide_why, wide(all[k].why));
        }
        wide_place = std::min<size_t>(wide_place, 44), wide_what = std::min<size_t>(wide_what, 44), wide_why = std::min<size_t>(wide_why, 40);
        end({});
        put(3, kind_name(kind));
        put(4, "  " + std::to_string(to - i));
        end({-1, kind});
        for (; i < to; ++i) {
            const NoteProblem& p = all[i];
            put(p.on ? 1 : 0, p.on ? "  [x] " : "  [ ] ");
            if (wide_place) put(0, in_columns(place(p), wide_place, true) + "  ");
            if (wide_what) put(0, in_columns(what(p), wide_what, false) + "  ");
            if (wide_why) put(2, in_columns(p.why, wide_why, false) + "  ");
            put(p.fixes.empty() ? 4 : p.on ? 1 : 4, "\xE2\x86\x92 " + fix_said(p, folders));
            if (p.fixes.size() > 1) put(4, "  (" + std::to_string(p.fix + 1) + " of " + std::to_string(p.fixes.size()) + ")");
            end({static_cast<i32>(i), kind});
        }
    }
    page.text.pop_back();
    return page;
}

}  // namespace blit
