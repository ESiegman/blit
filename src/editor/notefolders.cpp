// The folders of notes open at once (notefolders.hpp).
#include "notefolders.hpp"

#include <algorithm>
#include <climits>
#include <cstdlib>

#include "fsio.hpp"
#include "notemd.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kNotInNames = "[]|#\\:/<>\"";

bool plain_byte(char c) { return static_cast<unsigned char>(c) >= 0x20 && c != 0x7F; }

std::string real_of(const std::string& path) {
    char real[PATH_MAX];
    return ::realpath(path.c_str(), real) ? std::string(real) : std::string();
}

bool has_name(const std::vector<NoteFolder>& all, std::string_view name) {
    return std::ranges::any_of(all, [low = str_lower(name)](const NoteFolder& f) { return str_lower(f.name) == low; });
}

}  // namespace

NoteFolders::NoteFolders(std::string path) {
    while (path.size() > 1 && path.ends_with('/')) path.pop_back();
    std::string name = note_folder_name(path, {});
    all_.push_back({std::move(path), std::move(name), true, true, false, {}});
}

const std::string& NoteFolders::path() const {
    static const std::string none;
    return all_.empty() ? none : all_[0].path;
}

size_t NoteFolders::of(std::string_view place) const {
    const size_t colon = all_.size() > 1 ? place.find(':') : std::string_view::npos;
    if (colon == std::string_view::npos) return 0;
    for (size_t i = 1; i < all_.size(); ++i)
        if (place.substr(0, colon) == all_[i].name) return i;
    return 0;
}

std::string NoteFolders::whole(std::string_view place) const {
    if (all_.empty()) return std::string(place);
    const std::string& top = all_[of(place)].path;
    return top + (top.ends_with('/') ? "" : "/") + std::string(inner(place));
}

std::string NoteFolders::place(std::string_view path) const {
    for (size_t i = 0; i < all_.size(); ++i)
        for (const std::string* top : {&all_[i].path, &all_[i].real})
            if (!top->empty() && path.size() > top->size() + 1 && path.starts_with(*top) && path[top->size()] == '/') return key(i) + std::string(path.substr(top->size() + 1));
    return {};
}

std::string NoteFolders::from(std::string_view place, std::string_view in) const {
    const size_t f = of(place);
    return (f == of(in) || f >= all_.size() ? std::string() : all_[f].name + ":") + std::string(inner(place));
}

std::string NoteFolders::shown(std::string_view place) const {
    std::string_view name = inner(place);
    if (note_file(name)) name.remove_suffix(3);
    return (all_.size() > 1 ? all_[of(place)].name + ":" : std::string()) + std::string(name);
}

std::string NoteFolders::titled(std::string_view place) const { return (all_.size() > 1 ? all_[of(place)].name + ":" : std::string()) + std::string(note_title(inner(place))); }

NoteFolders NoteFolders::all_linked() const {
    NoteFolders out = *this;
    for (NoteFolder& f : out.all_) f.links = true;
    return out;
}

NoteFolders::Target NoteFolders::target(std::string_view target, std::string_view in) const {
    Target out{of(in), target, false};
    const size_t colon = target.find(':');
    if (colon == std::string_view::npos || colon == 0) return out;
    const std::string low = str_lower(str_trim(target.substr(0, colon)));
    for (size_t i = 0; i < all_.size(); ++i)
        if (str_lower(all_[i].name) == low) return {i, str_trim_left(target.substr(colon + 1)), true};
    return out;
}

bool NoteFolders::operator==(const NoteFolders& o) const {
    return std::ranges::equal(all_, o.all_, [](const NoteFolder& a, const NoteFolder& b) { return a.path == b.path && a.name == b.name && a.runs == b.runs && a.links == b.links && a.real == b.real; });
}

std::vector<NoteFolder> note_folders_read(std::string_view text) {
    std::vector<NoteFolder> out;
    for (const std::string_view line : str_split(text, '\n')) {
        const size_t a = line.find('\t'), b = a == std::string_view::npos ? a : line.find('\t', a + 1);
        if (b == std::string_view::npos || !line.starts_with('/')) continue;
        NoteFolder f;
        f.path = line.substr(0, a);
        f.name = line.substr(a + 1, b - a - 1);
        for (const std::string_view word : str_split(line.substr(b + 1), ' ')) {
            f.runs = f.runs || word == "runs";
            f.links = f.links || word == "links";
            f.beside = f.beside || word == "beside";
        }
        // (One damaged, or written by hand: a name a link could not say, or
        // another's, is made anew. A path twice: the first.)
        if (std::ranges::any_of(out, [&](const NoteFolder& o) { return o.path == f.path; })) continue;
        if (!note_folder_name_wrong(f.name, out).empty()) f.name = note_folder_name(f.path, out);
        out.push_back(std::move(f));
    }
    return out;
}

std::string note_folders_text(const std::vector<NoteFolder>& all) {
    std::string out;
    for (const NoteFolder& f : all) {
        std::string words;
        for (const auto& [on, word] : {std::pair{f.beside, "beside"}, {f.runs, "runs"}, {f.links, "links"}})
            if (on) words += (words.empty() ? "" : " ") + std::string(word);
        if (std::ranges::all_of(f.path, plain_byte)) out += f.path + "\t" + f.name + "\t" + words + "\n";
    }
    return out;
}

std::string note_folder_name(std::string_view path, const std::vector<NoteFolder>& others) {
    while (path.size() > 1 && path.ends_with('/')) path.remove_suffix(1);
    std::string name;
    for (const char c : path_base(path))
        if (plain_byte(c) && !kNotInNames.contains(c)) name += c;
    name = std::string(str_trim(name));
    if (name.empty()) name = "Notes";
    std::string out = name;
    for (int n = 2; has_name(others, out); ++n) out = name + " " + std::to_string(n);
    return out;
}

std::string note_folder_name_wrong(std::string_view name, const std::vector<NoteFolder>& others) {
    if (str_trim(name).empty()) return "A folder of notes needs a name: links to its notes say it";
    if (str_trim(name) != name || name.find_first_of(kNotInNames) != std::string_view::npos || !std::ranges::all_of(name, plain_byte)) return "A folder's name cannot have any of [ ] | # \\ : / < > \" in it: a link to its notes could not say it";
    if (has_name(others, name)) return "Another folder of notes is called " + std::string(name) + " already";
    return {};
}

NoteFolders note_folders_made(const std::string& first, bool main, bool alone, const std::vector<NoteFolder>& kept) {
    if (first.empty()) return {};
    std::vector<NoteFolder> out;
    const std::string real = real_of(first);
    const auto same = [&](const NoteFolder& f) { return f.path == first || (!real.empty() && (f.path == real || real_of(f.path) == real)); };
    NoteFolder top{first, {}, main, main, false, real};
    for (const NoteFolder& f : kept)
        if (same(f)) {
            top.name = f.name, top.runs = f.runs, top.links = f.links;
            break;
        }
    if (top.name.empty()) top.name = note_folder_name(first, {});
    out.push_back(std::move(top));
    for (const NoteFolder& f : kept) {
        if (alone || !f.beside || same(f) || fs_kind(f.path) != 2) continue;
        NoteFolder one = f;
        one.real = real_of(f.path);
        // (One in the other, since notes.folder was changed say: its notes are there already.)
        const auto in = [](const std::string& a, const std::string& b) { return !a.empty() && !b.empty() && (a + "/").starts_with(b + "/"); };
        if (std::ranges::any_of(out, [&](const NoteFolder& o) { return in(one.real, o.real) || in(o.real, one.real); })) continue;
        if (has_name(out, one.name)) one.name = note_folder_name(one.name, out);
        out.push_back(std::move(one));
    }
    return NoteFolders(std::move(out));
}

}  // namespace blit
