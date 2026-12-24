// The folders of notes open at once (NotesFeature, appnotes.hpp; what they
// are to each other: notefolders.hpp): the list of them, kept in blit's
// cache as `notes-folders` for every window of this account, "Notes
// folders…" and "Add a folder of notes…". One is allowed nothing until its
// user says so here: not by itself, nor by anything in the folder.
#include <algorithm>
#include <climits>
#include <cstdlib>

#include "appnotes.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "notesindex.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kAgain = 1'000'000'000;  // (ns: how long what the list said is gone by)

std::string list_file() { return cache_dir() + "/notes-folders"; }

std::string real_path(const std::string& path) {
    char real[PATH_MAX];
    return ::realpath(path.c_str(), real) ? std::string(real) : path;
}

std::string tilde(const std::string& path) {
    const char* h = std::getenv("HOME");
    const std::string home = h ? h : "";
    return home.size() > 1 && (path == home || path.starts_with(home + "/")) ? "~" + path.substr(home.size()) : path;
}

std::string allowed(const NoteFolder& f, bool alone) {
    if (alone) return f.runs ? "runs" : "may not run";
    return f.runs && f.links ? "runs, links" : f.runs ? "runs, may not link" : f.links ? "links, may not run" : "may not run or link";
}

}  // namespace

bool NotesFeature::alone() const {
    const std::string& own = workspace_.notes_window();
    if (own.empty()) return false;
    std::string f = workspace_.config().notes_folder;
    if (f == "~" || f.starts_with("~/"))
        if (const char* home = std::getenv("HOME")) f = home + f.substr(1);
    return !f.starts_with('/') || real_path(f) != real_path(own);
}

const NoteFolders& NotesFeature::folders() const {
    const std::string first = folder();
    const u64 now = now_ns();
    if (first == folders_.first && folders_.at && now - folders_.at < kAgain) return folders_.open;
    folders_.at = now;
    std::string text;
    (void)fs_read(list_file(), &text);  // (none yet: one folder)
    const bool there = std::ranges::all_of(folders_.kept, [&](const NoteFolder& f) { return !f.beside || std::ranges::any_of(folders_.open.all(), [&](const NoteFolder& o) { return o.path == f.path; }); });
    // (The same as it was, all of them there: nothing to look at again.)
    if (first == folders_.first && text == folders_.text && there && !folders_.open.all().empty() && !folders_.open.all()[0].real.empty()) return folders_.open;
    folders_.first = first;
    folders_.text = std::move(text);
    folders_.kept = note_folders_read(folders_.text);
    const bool usable = first.starts_with('/') && !is_remote(first), other = alone();
    folders_.open = usable ? note_folders_made(first, !other, other, folders_.kept) : NoteFolders();
    return folders_.open;
}

bool NotesFeature::may_run(const std::string& path, std::string* why) const {
    if (is_remote(path)) return true;
    const auto in = [&](const NoteFolder& f) {
        for (const std::string& top : {f.path, f.real})
            if (!top.empty() && path.starts_with(top.ends_with('/') ? top : top + "/")) return true;
        return false;
    };
    const NoteFolder* of = nullptr;
    for (const NoteFolder& f : folders().all())
        if (!of && in(f)) of = &f;
    for (const NoteFolder& f : folders_.kept)  // (one not open here, a window's of its own, or beside another first)
        if (!of && in(f)) of = &f;
    if (!of || of->runs) return true;
    if (why) *why = "The notes in " + of->name + " may not run anything yet: Notes folders\xE2\x80\xA6 lets them";
    return false;
}

std::string NotesFeature::folders_write(const std::vector<NoteFolder>& all) {
    std::string err;
    folders_.at = 0;  // (read again at once)
    if (!fs_mkdirs(cache_dir(), &err) || !fs_write(list_file(), note_folders_text(all), &err)) return "The list of notes folders could not be written: " + err;
    return {};
}

std::string NotesFeature::folder_keep(const std::string& path, const std::function<void(NoteFolder*)>& change) {
    std::string text;
    (void)fs_read(list_file(), &text);  // (as it is now: another window may have written it since)
    std::vector<NoteFolder> all = note_folders_read(text);
    const auto same = [&](const NoteFolder& f) { return f.path == path || real_path(f.path) == real_path(path); };
    auto it = std::ranges::find_if(all, same);
    if (it == all.end()) {
        NoteFolder f{path, {}, false, false, false, {}};
        for (const NoteFolder& o : folders().all())
            if (same(o)) f = o, f.beside = false;
        if (f.name.empty() || !note_folder_name_wrong(f.name, all).empty()) f.name = note_folder_name(path, all);
        all.push_back(std::move(f));
        it = all.end() - 1;
    }
    change(&*it);
    return folders_write(all);
}

std::string NotesFeature::folder_gone(const std::string& path) {
    std::string text;
    (void)fs_read(list_file(), &text);
    std::vector<NoteFolder> all = note_folders_read(text);
    std::erase_if(all, [&](const NoteFolder& f) { return f.path == path; });
    return folders_write(all);
}

void NotesFeature::folders_check() {
    if (!index_ && !own_window()) return;
    const u64 now = now_ns();
    if (folders_.at && now - checked_ < kAgain) return;
    checked_ = now;
    const NoteFolders& all = folders();
    // (The Files tab of the Notes window has every folder: they are all it
    // has beside its own, unless another folder has been opened there.)
    if (const std::string* open = workspace_.open_folder(); own_window() && open && *open == workspace_.notes_window()) {
        std::vector<std::string> beside;
        for (size_t i = 1; i < all.size(); ++i) beside.push_back(all.all()[i].path);
        if (workspace_.extra_folders() != beside) workspace_.set_extra_folders(beside, false);
    }
    if (all == used_) return;
    const bool first = used_.all().empty(), stops = std::ranges::any_of(all.all(), [&](const NoteFolder& f) { return !f.runs && std::ranges::any_of(used_.all(), [&](const NoteFolder& o) { return o.path == f.path && o.runs; }); });
    used_ = all;
    if (index_ && index_->folders().path() == all.path() && !(index_->folders() == all)) index_->set(all);
    if (first) return;
    if (index_) changed();
    if (on_folders) on_folders(stops);
    status_.redraw();
}

void NotesFeature::folders_choose() {
    if (std::string why; made_folder(&why).empty()) return status_.notify(why, 1);
    const NoteFolders& open = folders();
    const bool other = alone();
    std::vector<NoteFolder> all = open.all();
    std::vector<std::string> rows, notes;
    for (const NoteFolder& f : all) rows.push_back(f.name + " \xC2\xB7 " + tilde(f.path)), notes.push_back(allowed(f, other));
    // (Those not there now, a drive that is not mounted say: still in the
    // list, to be taken out of it.)
    for (const NoteFolder& f : folders_.kept)
        if (f.beside && !other && std::ranges::none_of(open.all(), [&](const NoteFolder& o) { return o.path == f.path; })) {
            const bool there = fs_kind(f.path) == 2;
            all.push_back(f), rows.push_back(f.name + " \xC2\xB7 " + tilde(f.path)), notes.emplace_back(there ? "in another of them" : "not there now");
        }
    if (!other) rows.emplace_back("Add a folder\xE2\x80\xA6"), notes.emplace_back();
    status_.choose("Notes folders", std::move(rows), [this, all](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) >= all.size()) return folder_add();
        folder_choose(all[static_cast<size_t>(i)]);
    });
    status_.find_notes(std::move(notes));
    status_.find_ask_footer("Choose one to change what its notes may do");
}

void NotesFeature::folder_choose(const NoteFolder& f) {
    const bool open = std::ranges::any_of(folders().all(), [&](const NoteFolder& o) { return o.path == f.path; });
    std::vector<std::string> rows;
    std::vector<int> what;  // (0 runs, 1 links, 2 out of the list)
    if (open) rows.emplace_back(f.runs ? "Stop its notes running anything" : "Let its notes run: their cells, and the tools for them"), what.push_back(0);
    if (open && !alone()) rows.emplace_back(f.links ? "Stop its notes linking to the other folders" : "Let its notes link to the other folders, and show their notes"), what.push_back(1);
    if (f.beside) rows.emplace_back("Take it out of the list (nothing in it is deleted)"), what.push_back(2);
    status_.choose(f.name + ", " + tilde(f.path), rows, [this, f, what](int i) {
        if (i < 0 || static_cast<size_t>(i) >= what.size()) return;
        std::string why, said;
        switch (what[static_cast<size_t>(i)]) {
            case 0:
                if (!f.runs && !status_.confirm("Let the notes in " + f.name + " run?\n\n" + tilde(f.path) + "\n\nThe code in their cells, and the language servers and formatters that read it, run as you, with all you may do. Let only a folder run whose notes you, or someone you trust, wrote.", "Let them run", "Cancel", false)) return;
                why = folder_keep(f.path, [on = !f.runs](NoteFolder* k) { k->runs = on; });
                said = f.runs ? "The notes in " + f.name + " run nothing now" : "The notes in " + f.name + " may run";
                break;
            case 1:
                why = folder_keep(f.path, [on = !f.links](NoteFolder* k) { k->links = on; });
                said = f.links ? "The notes in " + f.name + " see none of the other folders now" : "The notes in " + f.name + " may link to the other folders";
                break;
            default:
                why = folder_gone(f.path);
                said = f.name + " is no longer beside the notes: its files are as they were";
        }
        checked_ = 0;
        folders_check();
        status_.notify(why.empty() ? said : why, why.empty() ? 0 : 2);
    });
}

void NotesFeature::folder_add() {
    if (alone()) return status_.notify("This window has " + folders().all()[0].name + " by itself: folders are added beside the notes folder (notes.folder in Settings), in its window", 1);
    std::string none;
    const std::string first = made_folder(&none);
    if (first.empty()) return status_.notify(none, 1);
    status_.ask_folder("Folder of notes to open beside " + folders().all()[0].name, tilde(parent_of(first)) + "/", [this](const std::string& chosen) {
        if (chosen.empty()) return;
        std::string path = full_path(chosen);
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        if (is_remote(path)) return status_.notify(path + " is on another machine: notes are read from this one", 1);
        if (fs_kind(path) != 2) return status_.notify(tilde(path) + " is not a folder", 1);
        const std::string real = real_path(path);
        for (const NoteFolder& f : folders().all()) {
            const std::string theirs = real_path(f.path);
            if (theirs == real) return status_.notify(tilde(path) + " is open already, as " + f.name, 1);
            if ((real + "/").starts_with(theirs + "/")) return status_.notify(tilde(path) + " is in " + f.name + " already: its notes are among those", 1);
            if (theirs == "/" || real == "/" || (theirs + "/").starts_with(real + "/")) return status_.notify(tilde(path) + " has the folder " + f.name + " in it: choose one beside it", 1);
        }
        std::vector<NoteFolder> others = folders().all();
        for (const NoteFolder& f : folders_.kept)
            if (f.path != path) others.push_back(f);
        status_.ask("Its name, as links to its notes say it", note_folder_name(path, others), [this, path, others](const std::string& typed) {
            const std::string name(str_trim(typed));
            if (const std::string wrong = note_folder_name_wrong(name, others); !wrong.empty()) return status_.notify(wrong, 1);
            const NoteFolder home = folders().all()[0];
            std::string why = folder_keep(home.path, [&](NoteFolder* k) { k->name = home.name; });  // (its name kept too: links from the others say it)
            if (why.empty()) why = folder_keep(path, [&](NoteFolder* k) { k->name = name, k->beside = true, k->runs = k->links = false; });
            if (!why.empty()) return status_.notify(why, 2);
            checked_ = 0;
            folders_check();
            status_.notify(name + " is open beside " + home.name + ". Its notes may not run anything, or link to the other folders, until you let them: Notes folders\xE2\x80\xA6");
        });
        status_.find_ask_footer("[[" + note_folder_name(path, others) + ":Name]] is a link to a note in it");
    });
}

// (The tests.)
std::string NotesFeature::folders_dump() const {
    std::string out;
    for (const NoteFolder& f : folders().all()) out += (out.empty() ? "" : " | ") + f.name + " " + f.path + " " + allowed(f, false);
    return out.empty() ? "none" : out;
}

}  // namespace blit
