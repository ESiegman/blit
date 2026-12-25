// The notes' index (notesdb.hpp): the folder walked, the notes that changed
// read and put in SQLite some hundreds at a time, and asked.
#include "notesdb.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "fsio.hpp"
#include "codenotes.hpp"
#include "notelinks.hpp"
#include "noteshere.hpp"
#include "statedb.hpp"
#include "strutil.hpp"
#include "vfs.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 32;
constexpr size_t kMostNotes = 500'000;
constexpr u64 kLargestNote = 8u << 20;  // a larger one is known by its name only
// How many notes (or bytes of them) are put in the index at once: a search
// sees them as they come, and a stop loses no more than these.
constexpr size_t kBatchNotes = 256, kBatchBytes = 4u << 20;
constexpr char kOpen = '\x01', kClose = '\x02';  // round what is found, in what SQLite gives back

// What is kept, and how it is read from a note: the index's file is named
// with this, so a change of either is a new number, and a new index.
constexpr int kVersion = 6;

StateSchema schema() {
    StateSchema s;
    s.name = "the notes' index";
    s.migrations.push_back({1,
                            "CREATE TABLE notes(id INTEGER PRIMARY KEY, path TEXT NOT NULL UNIQUE, dir TEXT NOT NULL, date TEXT NOT NULL, modified INTEGER NOT NULL, size INTEGER NOT NULL);"
                            "CREATE INDEX notes_dir ON notes(dir);"
                            "CREATE TABLE aliases(note INTEGER, n INTEGER, name TEXT NOT NULL, PRIMARY KEY(note, n)) WITHOUT ROWID;"
                            "CREATE TABLE codes(note INTEGER, n INTEGER, name TEXT NOT NULL, PRIMARY KEY(note, n)) WITHOUT ROWID;"
                            "CREATE TABLE requirements(note INTEGER, n INTEGER, line INTEGER, id TEXT NOT NULL, text TEXT NOT NULL, PRIMARY KEY(note, n)) WITHOUT ROWID;"
                            "CREATE TABLE links(note INTEGER, n INTEGER, line INTEGER, wiki INTEGER, embed INTEGER, target TEXT NOT NULL, heading TEXT NOT NULL, text TEXT NOT NULL,"
                            " PRIMARY KEY(note, n)) WITHOUT ROWID;"
                            "CREATE TABLE tags(note INTEGER, n INTEGER, line INTEGER, col INTEGER, name TEXT NOT NULL, key TEXT NOT NULL, front INTEGER, PRIMARY KEY(note, n)) WITHOUT ROWID;"
                            "CREATE INDEX tags_key ON tags(key);"
                            // (A row a value; one with none has one row, with no text.)
                            "CREATE TABLE props(note INTEGER, n INTEGER, name TEXT NOT NULL, key TEXT NOT NULL, value TEXT NOT NULL, PRIMARY KEY(note, n)) WITHOUT ROWID;"
                            "CREATE INDEX props_key ON props(key);"
                            "CREATE TABLE tasks(note INTEGER, n INTEGER, line INTEGER, mark INTEGER, indent INTEGER, done INTEGER, due TEXT NOT NULL, text TEXT NOT NULL,"
                            " repeat TEXT NOT NULL, last TEXT NOT NULL, id TEXT NOT NULL, needs TEXT NOT NULL, effort INTEGER, streak INTEGER, at TEXT NOT NULL,"
                            " PRIMARY KEY(note, n)) WITHOUT ROWID;"
                            "CREATE TABLE cards(note INTEGER, n INTEGER, line INTEGER, id_from INTEGER, id_to INTEGER, id TEXT NOT NULL, heading TEXT NOT NULL, question TEXT NOT NULL,"
                            " answer TEXT NOT NULL, PRIMARY KEY(note, n)) WITHOUT ROWID;"
                            "CREATE VIRTUAL TABLE words USING fts5(title, aliases, body, tokenize = 'unicode61 remove_diacritics 2');"
                            // (A word in a note's name counts for more than one in its text.)
                            "INSERT INTO words(words, rank) VALUES('rank', 'bm25(10.0, 8.0, 1.0)');",
                            {}});
    return s;
}

// The ids a task needs, as they are written (none has a comma in it).
std::string joined(const std::vector<std::string>& ids) {
    std::string out;
    for (const std::string& id : ids) out += (out.empty() ? "" : ",") + id;
    return out;
}

// s cut to at most n bytes, not inside a character.
size_t cut_at(std::string_view s, size_t n) {
    if (n >= s.size()) return s.size();
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return n;
}

// A line as a hit shows it: without the space round it, and, a long one,
// from a little before the first mark. (marks: bytes of the line.)
void show_line(std::string_view line, const std::vector<std::pair<u32, u32>>& marks, NoteHit* h) {
    constexpr size_t kBefore = 40, kMost = 240;
    const std::string_view trimmed = str_trim(line);
    if (trimmed.empty()) return;
    size_t from = static_cast<size_t>(trimmed.data() - line.data());
    const size_t end = from + trimmed.size();
    if (!marks.empty()) {
        h->col = marks[0].first;
        if (marks[0].first > from + kBefore && trimmed.size() > kMost / 2) {
            from = cut_at(line, marks[0].first - kBefore);
            h->text = "\xE2\x80\xA6";
        }
    }
    const size_t to = from + cut_at(line.substr(from, end - from), kMost), lead = h->text.size();
    h->text += line.substr(from, to - from);
    if (to < end) h->text += "\xE2\x80\xA6";
    for (const auto& [a, b] : marks)
        if (a >= from && b <= to) h->marks.emplace_back(static_cast<u32>(a - from + lead), static_cast<u32>(b - from + lead));
}

// The lines of a text with kOpen and kClose round what was found: those
// with the most different words, `most` of them at most, added to hits.
void marked_lines(const std::string& path, std::string_view text, u32 most, std::vector<NoteHit>* hits) {
    struct Line {
        u32 no = 0;
        std::string text;
        std::vector<std::pair<u32, u32>> marks;
        std::vector<std::string> words;
    };
    std::vector<Line> lines;
    size_t best = 0;
    u32 no = 0;
    bool in = false;  // (a phrase found can run over a line's end)
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        if (in || l.find(kOpen) != std::string_view::npos) {
            Line one;
            one.no = no;
            u32 from = 0;
            const auto mark = [&] {
                const u32 to = static_cast<u32>(one.text.size());
                if (to == from) return;
                one.marks.emplace_back(from, to);
                std::string w = str_lower(std::string_view(one.text).substr(from));
                if (std::ranges::find(one.words, w) == one.words.end()) one.words.push_back(std::move(w));
            };
            for (const char c : l) {
                if (c == kOpen) from = static_cast<u32>(one.text.size()), in = true;
                else if (c == kClose) mark(), in = false;
                else one.text += c;
            }
            if (in) mark();
            if (!one.marks.empty()) {
                best = std::max(best, one.words.size());
                lines.push_back(std::move(one));
            }
        }
        at = nl + 1;
        ++no;
    }
    for (const Line& l : lines) {
        if (l.words.size() < best) continue;
        if (most-- == 0) break;
        NoteHit h;
        h.path = path;
        h.line = l.no;
        show_line(l.text, l.marks, &h);
        hits->push_back(std::move(h));
    }
}

std::string_view line_of(std::string_view text, u32 line) {
    size_t at = 0;
    for (; line > 0; --line) {
        at = text.find('\n', at);
        if (at == std::string_view::npos) return {};
        ++at;
    }
    return text.substr(at, text.find('\n', at) - at);
}

}  // namespace

NotesQuery notes_query(std::string_view typed) {
    NotesQuery q;
    for (size_t i = 0; i < typed.size();) {
        if (std::strchr(" \t\r\n", typed[i])) {
            ++i;
            continue;
        }
        // One thing typed: to a space, those in quotes part of it.
        std::string one;
        const size_t from = i;
        bool quoted = false, ended = false;
        for (; i < typed.size() && (quoted || !std::strchr(" \t\r\n", typed[i])); ++i) {
            if (typed[i] == '"') quoted = !quoted, ended = !quoted;
            else if (typed[i] != '\0') one += typed[i], ended = false;
        }
        const bool last = i >= typed.size() && !ended;  // (no space, nor closing quote, after it: still being typed)
        const std::string low = str_lower(one);
        if (typed[from] != '"' && low.starts_with("tag:")) {
            std::string t = low.substr(4);
            while (t.starts_with('#')) t.erase(0, 1);
            while (t.ends_with('/')) t.pop_back();
            if (t.empty()) continue;
            q.tags.push_back(std::move(t));
            q.typing_tag = last;
            continue;
        }
        if (typed[from] != '"' && low.starts_with("path:")) {
            if (low.size() > 5) q.paths.push_back(low.substr(5));
            continue;
        }
        if (typed[from] != '"' && low.starts_with("folder:")) {
            if (low.size() > 7) q.folders.push_back(low.substr(7));
            continue;
        }
        // (With no letter or digit, there is nothing of it in the index.)
        if (std::ranges::none_of(one, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || (c & 0x80); })) continue;
        q.said.push_back(low);
        q.words += (q.words.empty() ? "\"" : " \"") + one + "\"";
        if (last) q.words += "*";
    }
    return q;
}

std::string notes_db_path(const std::string& cache, const std::string& folder) {
    if (cache.empty()) return {};
    u64 h = 0xcbf29ce484222325ull;  // (FNV-1a's)
    for (const char c : folder) h = (h ^ static_cast<u8>(c)) * 0x100000001b3ull;
    std::string name(path_base(folder));
    for (char& c : name)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_' && c != '.') c = '_';
    return cache + "/notes/" + (name.empty() ? "root" : name) + "-" + hex_u64(h, 16).substr(2) + ".v" + std::to_string(kVersion) + ".db";
}

NotesDb::~NotesDb() = default;

std::unique_ptr<NotesDb> NotesDb::open(const std::string& folder, const std::string& db_path, std::string* why) {
    if (db_path.empty()) {
        *why = "there is no cache folder to keep the notes' index in";
        return nullptr;
    }
    std::unique_ptr<NotesDb> n(new NotesDb());
    n->folder_ = folder;
    while (n->folder_.size() > 1 && n->folder_.ends_with('/')) n->folder_.pop_back();
    char real[PATH_MAX];
    n->real_ = ::realpath(n->folder_.c_str(), real) ? std::string(real) : n->folder_;
    n->db_ = StateDb::open(db_path, schema(), why);
    if (!n->db_) return nullptr;
    n->restarts_ = n->db_->restarts();
    struct stat st{};
    if (::stat(db_path.c_str(), &st) == 0) n->dev_ = static_cast<u64>(st.st_dev), n->ino_ = static_cast<u64>(st.st_ino);
    return n;
}

bool NotesDb::there() const {
    struct stat st{};
    return db_->restarts() == restarts_ && ::stat(db_->path().c_str(), &st) == 0 && static_cast<u64>(st.st_dev) == dev_ && static_cast<u64>(st.st_ino) == ino_;
}

// ---------------------------------------------------------------- the files

// A folder's notes and the folders in it (hidden ones left out). False:
// there is none, or it cannot be read.
bool NotesDb::list(const std::string& dir, std::vector<File>* files, std::vector<std::string>* dirs, Look* look) {
    const std::string path = whole(dir);
    if (look->dir) look->dir(path);
    DIR* d = ::opendir(path.c_str());
    if (!d) {
        if (errno != ENOENT && errno != ENOTDIR) {
            look->why = "cannot read " + path + ": " + errno_text(errno);
            shut_.push_back(dir);
        }
        return false;
    }
    while (const dirent* e = ::readdir(d)) {
        const std::string_view name = e->d_name;
        if (name.starts_with('.')) continue;
        const bool note = note_file(name);
        if (!note && e->d_type != DT_DIR && e->d_type != DT_LNK && e->d_type != DT_UNKNOWN) continue;
        std::string rel = dir.empty() ? std::string(name) : dir + "/" + std::string(name);
        struct stat st{};
        if (::fstatat(::dirfd(d), e->d_name, &st, 0) != 0) continue;
        if (S_ISDIR(st.st_mode)) dirs->push_back(std::move(rel));
        else if (note && S_ISREG(st.st_mode)) files->push_back({std::move(rel), dir, mtime_ns(st), static_cast<i64>(st.st_size)});
    }
    ::closedir(d);
    return true;
}

void NotesDb::walk(const std::string& dir, int depth, std::vector<File>* files, Look* look) {
    if (depth > kDeepest || files->size() >= kMostNotes || (look->stop && look->stop())) return;
    struct stat st{};
    if (::stat(whole(dir).c_str(), &st) != 0 || !seen_.emplace(static_cast<u64>(st.st_dev), static_cast<u64>(st.st_ino)).second) return;
    std::vector<std::string> dirs;
    if (!list(dir, files, &dirs, look)) return;
    dirs_.insert(dir);
    std::ranges::sort(dirs);
    for (const std::string& d : dirs) walk(d, depth + 1, files, look);
}

// What the index has: of the whole folder, or of one folder in it.
bool NotesDb::known(const std::string* dir, Known* out, std::string* why) {
    const auto row = [&](const StateRow& r) {
        (*out)[r[0].text()] = {r[1].integer(), r[2].integer()};
        return true;
    };
    if (dir) return db_->query("SELECT path, modified, size FROM notes WHERE dir = ?", {*dir}, row, why);
    return db_->query("SELECT path, modified, size FROM notes", {}, row, why);
}

bool NotesDb::scan(Look* look) {
    if (fs_kind(folder_) != 2) {
        look->why = "there is no folder " + folder_;
        return false;
    }
    dirs_.clear();
    shut_.clear();
    std::vector<File> files;
    walk("", 0, &files, look);
    seen_.clear();
    if (look->stop && look->stop()) return dirs_.clear(), false;
    Known have;
    return known(nullptr, &have, &look->why) && update(files, have, look);
}

bool NotesDb::scan_dirs(const std::vector<std::string>& dirs, Look* look) {
    for (const std::string& path : dirs) {
        std::string dir;
        if (path.starts_with(folder_ + "/")) dir = path.substr(folder_.size() + 1);
        else if (path != folder_) return scan(look);
        // (In a hidden folder: nothing of ours.)
        if (dir.starts_with('.') || dir.find("/.") != std::string::npos) continue;
        if (!dirs_.contains(dir)) return scan(look);
        std::vector<File> files;
        std::vector<std::string> in;
        if (!list(dir, &files, &in, look)) return scan(look);
        // The folders in it: the same as the last time?
        size_t same = 0, were = 0;
        for (const std::string& d : in) same += dirs_.contains(d);
        const std::string under = dir.empty() ? std::string() : dir + "/";
        for (auto it = dirs_.lower_bound(under); it != dirs_.end() && it->starts_with(under); ++it)
            were += !it->empty() && *it != dir && it->find('/', under.size()) == std::string::npos;
        if (same != in.size() || same != were) return scan(look);
        Known have;
        if (!known(&dir, &have, &look->why) || !update(files, have, look)) return false;
    }
    return true;
}

bool NotesDb::scan_file(const std::string& path, Look* look) {
    std::string rel;
    for (const std::string* top : {&folder_, &real_})
        if (rel.empty() && path.starts_with(*top + "/")) rel = path.substr(top->size() + 1);
    if (rel.empty() || !note_file(rel) || rel.starts_with('.') || rel.find("/.") != std::string::npos) return true;
    File f;
    f.path = rel;
    f.dir = path_dir(rel);
    if (!dirs_.contains(f.dir)) return scan(look);  // (a folder made for it, or one not looked at yet)
    struct stat st{};
    std::vector<File> files;
    if (::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
        f.modified = mtime_ns(st);
        f.size = static_cast<i64>(st.st_size);
        files.push_back(std::move(f));
    }
    Known have;
    const auto row = [&](const StateRow& r) {
        have[rel] = {r[0].integer(), r[1].integer()};
        return true;
    };
    return db_->query("SELECT modified, size FROM notes WHERE path = ?", {rel}, row, &look->why) && update(files, have, look);
}

// The index made to say what the files do: those of `have` not among
// `files` taken out, and those that differ read again.
bool NotesDb::update(const std::vector<File>& files, Known& have, Look* look) {
    std::vector<const File*> todo;
    for (const File& f : files) {
        const auto it = have.find(f.path);
        if (it == have.end() || it->second.modified != f.modified || it->second.size != f.size) todo.push_back(&f);
        if (it != have.end()) have.erase(it);
    }
    std::vector<StateRow> gone;
    for (const auto& [path, h] : have) {
        const bool shut = std::ranges::any_of(shut_, [&](const std::string& d) { return d.empty() || path.starts_with(d + "/"); });
        if (!shut) gone.push_back({path});
    }
    // (Each table's rows of a note, before the note itself.)
    const auto forget = [&](const std::vector<StateRow>& paths) {
        for (const char* t : {"aliases", "codes", "requirements", "links", "tags", "props", "tasks", "cards"})
            if (!db_->exec_each("DELETE FROM " + std::string(t) + " WHERE note = (SELECT id FROM notes WHERE path = ?)", paths, &look->why)) return false;
        return db_->exec_each("DELETE FROM words WHERE rowid = (SELECT id FROM notes WHERE path = ?)", paths, &look->why) &&
               db_->exec_each("DELETE FROM notes WHERE path = ?", paths, &look->why);
    };
    if (!gone.empty()) {
        if (!db_->transaction([&] { return forget(gone); }, &look->why)) return false;
        look->gone += static_cast<u32>(gone.size());
    }

    u32 read = 0;
    const u32 of = static_cast<u32>(todo.size());
    for (size_t k = 0; k < todo.size();) {
        if (look->stop && look->stop()) return false;
        // Some read and taken apart, before the index is held.
        struct One {
            const File* file = nullptr;
            std::string body;
            Note note;
        };
        std::vector<One> some;
        for (size_t bytes = 0; k < todo.size() && some.size() < kBatchNotes && bytes < kBatchBytes; ++k) {
            One o;
            o.file = todo[k];
            i64 modified = 0;
            const u8 how = read_whole(whole(o.file->path), kLargestNote, &o.body, &modified, true);
            if (how == kReadNone) continue;  // (gone since: its folder is told of again)
            if (how == kReadFailed) {
                look->why = "cannot read " + whole(o.file->path);
                continue;  // (what is known of it stays, and it is tried again)
            }
            if (how != kReadOk) o.body.clear();  // (too large, or no text: known by its name)
            std::ranges::replace_if(o.body, [](char c) { return c == kOpen || c == kClose || c == '\0'; }, ' ');
            o.note = note_read(o.body);
            bytes += o.body.size();
            some.push_back(std::move(o));
        }
        const bool ok = db_->transaction(
            [&] {
                std::vector<StateRow> paths, notes, words, aliases, codes, requirements, links, tags, props, tasks, cards;
                for (const One& o : some) paths.push_back({o.file->path});
                if (!forget(paths)) return false;
                const std::optional<StateValue> last = db_->one("SELECT coalesce(max(id), 0) FROM notes");
                if (!last) return false;
                i64 id = last->integer();
                for (One& o : some) {
                    ++id;
                    notes.push_back({id, o.file->path, o.file->dir, o.note.front.date, o.file->modified, o.file->size});
                    std::string names;
                    for (i64 n = 0; const std::string& a : o.note.front.aliases) {
                        aliases.push_back({id, n++, a});
                        names += a + "\n";
                    }
                    for (i64 n = 0; const std::string& c : o.note.front.code) codes.push_back({id, n++, c});
                    for (i64 n = 0; const NoteBlock& b : o.note.blocks)
                        if (note_requirement(b.id)) requirements.push_back({id, n++, i64{b.line}, b.id, b.text});
                    for (i64 n = 0; const NoteLink& l : o.note.links) links.push_back({id, n++, i64{l.line}, int{l.wiki}, int{l.embed}, l.target, l.heading, l.text});
                    for (i64 n = 0; const NoteTag& t : o.note.tags) {
                        const size_t nl = t.from ? o.body.rfind('\n', t.from - 1) : std::string::npos;
                        tags.push_back({id, n++, i64{t.line}, static_cast<i64>(t.from - (nl == std::string::npos ? 0 : nl + 1)), t.name, str_lower(t.name), int{t.front}});
                    }
                    for (i64 n = 0; const NoteProp& p : o.note.front.props) {
                        const std::string key = str_lower(p.name);
                        if (p.values.empty()) props.push_back({id, n++, p.name, key, std::string()});
                        for (const std::string& v : p.values) props.push_back({id, n++, p.name, key, v});
                    }
                    for (i64 n = 0; const NoteTask& t : o.note.front.runbook ? std::vector<NoteTask>() : o.note.tasks) tasks.push_back({id, n++, i64{t.line}, i64{t.mark}, i64{t.indent}, int{t.done}, t.due, t.text, t.repeat, t.last, t.id, joined(t.needs), i64{t.effort}, i64{t.streak}, t.at});
                    for (i64 n = 0; const NoteCard& c : note_cards(o.body, o.note)) cards.push_back({id, n++, i64{c.line}, i64{c.id_from}, i64{c.id_to}, c.id, c.heading, c.question, c.answer});
                    words.push_back({id, std::string(note_title(o.file->path)), std::move(names), std::move(o.body)});
                }
                return db_->exec_each("INSERT INTO notes(id, path, dir, date, modified, size) VALUES(?, ?, ?, ?, ?, ?)", notes, &look->why) &&
                       db_->exec_each("INSERT INTO words(rowid, title, aliases, body) VALUES(?, ?, ?, ?)", words, &look->why) &&
                       db_->exec_each("INSERT INTO aliases VALUES(?, ?, ?)", aliases, &look->why) &&
                       db_->exec_each("INSERT INTO codes VALUES(?, ?, ?)", codes, &look->why) &&
                       db_->exec_each("INSERT INTO requirements VALUES(?, ?, ?, ?, ?)", requirements, &look->why) &&
                       db_->exec_each("INSERT INTO links VALUES(?, ?, ?, ?, ?, ?, ?, ?)", links, &look->why) &&
                       db_->exec_each("INSERT INTO tags VALUES(?, ?, ?, ?, ?, ?, ?)", tags, &look->why) &&
                       db_->exec_each("INSERT INTO props VALUES(?, ?, ?, ?, ?)", props, &look->why) &&
                       db_->exec_each("INSERT INTO tasks VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)", tasks, &look->why) &&
                       db_->exec_each("INSERT INTO cards VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)", cards, &look->why);
            },
            &look->why);
        if (!ok) return false;
        look->changed += static_cast<u32>(some.size());
        read += static_cast<u32>(some.size());
        if (look->read) look->read(read, of);
    }
    return true;
}

// ---------------------------------------------------------------- asked

namespace {

std::string tag_is(bool starts) { return starts ? "substr(t.key, 1, length(?)) = ?" : "(t.key = ? OR substr(t.key, 1, length(?) + 1) = ? || '/')"; }
void tag_args(std::vector<StateValue>& to, const std::string& t, bool starts) {
    for (int k = 0; k < (starts ? 2 : 3); ++k) to.emplace_back(t);
}

// What a query asks as SQL, of notes n (and words, where it has any).
struct Where {
    std::string sql;  // " WHERE ...", "" all
    std::vector<StateValue> args;
    std::string tag;  // the last one asked for
    bool tag_starts = false;
};
Where where_of(StateDb& db, const NotesQuery& q) {
    Where out;
    auto& [where, args, tag, tag_starts] = out;
    if (!q.words.empty()) {
        where = " AND words MATCH ?";
        args.emplace_back(q.words);
    }
    for (size_t k = 0; k < q.tags.size(); ++k) {
        tag = q.tags[k];
        tag_starts = false;
        if (q.typing_tag && k + 1 == q.tags.size()) {
            std::vector<StateValue> a;
            tag_args(a, tag, false);
            tag_starts = !db.one("SELECT 1 FROM tags t WHERE " + tag_is(false) + " LIMIT 1", a);
        }
        where += " AND n.id IN (SELECT t.note FROM tags t WHERE " + tag_is(tag_starts) + ")";
        tag_args(args, tag, tag_starts);
    }
    for (const std::string& p : q.paths) {
        where += " AND instr(lower(n.path), ?)";
        args.emplace_back(p);
    }
    if (!where.empty()) where = " WHERE" + where.substr(4);
    return out;
}

}  // namespace

bool NotesDb::find(const NotesQuery& q, size_t most_notes, std::vector<NoteHit>* hits) {
    hits->clear();
    auto [where, args, tag, tag_starts] = where_of(*db_, q);  // (a note found by no words is shown at the last tag asked for)
    args.emplace_back(static_cast<i64>(most_notes));
    if (!q.words.empty()) {
        // (Each folder's best beside the others' best: how well two indexes say
        // a note fits cannot be compared.)
        i64 nth = 0;
        // (The words' table outermost: its order is the ranking's, and only
        // the texts of the notes given back are gone through for the marks.)
        return db_->query("SELECT n.path, highlight(words, 2, char(1), char(2)) FROM words CROSS JOIN notes n ON n.id = words.rowid" + where + " ORDER BY words.rank LIMIT ?", args,
                          [&](const StateRow& r) {
                              const size_t before = hits->size();
                              marked_lines(key_ + r[0].text(), r[1].text(), kHitLines, hits);
                              if (hits->size() == before) hits->push_back({key_ + r[0].text(), 0, 0, {}, {}});  // (its name has them)
                              for (size_t k = before; k < hits->size(); ++k) (*hits)[k].order = nth;
                              ++nth;
                              return true;
                          });
    }
    std::vector<i64> ids;
    if (!db_->query("SELECT n.id, n.path, n.modified FROM notes n" + where + " ORDER BY n.modified DESC, n.path LIMIT ?", args, [&](const StateRow& r) {
            ids.push_back(r[0].integer());
            hits->push_back({key_ + r[1].text(), 0, 0, {}, {}, -r[2].integer()});
            return true;
        }))
        return false;
    if (tag.empty()) return true;
    for (size_t k = 0; k < ids.size(); ++k) {
        std::vector<StateValue> a{ids[k]};
        tag_args(a, tag, tag_starts);
        const bool ok = db_->query("SELECT t.line, t.col, length(CAST(t.name AS BLOB)), w.body FROM tags t JOIN words w ON w.rowid = t.note WHERE t.note = ? AND " + tag_is(tag_starts) + " ORDER BY t.n LIMIT 1", a,
                                   [&](const StateRow& r) {
                                       NoteHit& h = (*hits)[k];
                                       h.line = static_cast<u32>(r[0].integer());
                                       const u32 col = static_cast<u32>(r[1].integer());
                                       const std::string_view line = line_of(r[3].text(), h.line);
                                       const bool hash = col < line.size() && line[col] == '#';  // (the front matter's have none)
                                       show_line(line, {{col, col + static_cast<u32>(r[2].integer()) + (hash ? 1 : 0)}}, &h);
                                       return true;
                                   });
        if (!ok) return false;
    }
    return true;
}

NoteRecord note_record(const std::string& path, const Note& note) {
    NoteRecord r;
    r.path = path;
    for (const NoteTag& t : note.tags) r.tags.push_back({str_lower(t.name), t.line, t.front});
    for (const NoteProp& p : note.front.props) r.props.push_back({str_lower(p.name), p.values});
    return r;
}

bool NotesDb::records(const NotesQuery& q, const std::vector<std::string>& props, bool tags, std::vector<NoteRecord>* out) {
    out->clear();
    const Where w = where_of(*db_, q);
    std::unordered_map<i64, size_t> of;
    if (!db_->query("SELECT n.id, n.path, n.modified FROM " + std::string(q.words.empty() ? "notes n" : "words JOIN notes n ON n.id = words.rowid") + w.sql + " ORDER BY n.path", w.args, [&](const StateRow& r) {
            of[r[0].integer()] = out->size();
            out->push_back({key_ + r[1].text(), r[2].integer(), {}, {}});
            return true;
        }))
        return false;
    for (const std::string& p : props) {
        const bool ok = db_->query("SELECT note, value FROM props WHERE key = ? ORDER BY note, n", {p}, [&](const StateRow& r) {
            const auto it = of.find(r[0].integer());
            if (it == of.end()) return true;
            std::vector<NoteRecord::Prop>& has = (*out)[it->second].props;
            if (has.empty() || has.back().key != p) has.push_back({p, {}});
            if (std::string v = r[1].text(); !v.empty()) has.back().values.push_back(std::move(v));
            return true;
        });
        if (!ok) return false;
    }
    return !tags || db_->query("SELECT note, key, line, front FROM tags ORDER BY note, n", {}, [&](const StateRow& r) {
        if (const auto it = of.find(r[0].integer()); it != of.end()) (*out)[it->second].tags.push_back({r[1].text(), static_cast<u32>(r[2].integer()), r[3].integer() != 0});
        return true;
    });
}

std::vector<NotePropUse> NotesDb::props() {
    std::vector<NotePropUse> out;
    db_->query("SELECT min(name), count(DISTINCT note) FROM props GROUP BY key ORDER BY key", {}, [&](const StateRow& r) {
        out.push_back({r[0].text(), static_cast<u32>(r[1].integer())});
        return true;
    });
    return out;
}

std::vector<NotePropUse> NotesDb::prop_values(const std::string& prop, size_t most) {
    std::vector<NotePropUse> out;
    db_->query("SELECT value, count(DISTINCT note) AS n FROM props WHERE key = ? AND value <> '' GROUP BY value ORDER BY n DESC, value LIMIT ?", {prop, static_cast<i64>(most)}, [&](const StateRow& r) {
        out.push_back({r[0].text(), static_cast<u32>(r[1].integer())});
        return true;
    });
    return out;
}

u32 NotesDb::count() {
    const std::optional<StateValue> n = db_->one("SELECT count(*) FROM notes");
    return n ? static_cast<u32>(n->integer()) : 0;
}

std::vector<NoteInfo> NotesDb::notes() {
    std::vector<NoteInfo> out;
    std::unordered_map<i64, size_t> of;
    db_->query("SELECT id, path, date, modified FROM notes ORDER BY path", {}, [&](const StateRow& r) {
        of[r[0].integer()] = out.size();
        out.push_back({key_ + r[1].text(), {}, r[2].text(), r[3].integer()});
        return true;
    });
    db_->query("SELECT note, name FROM aliases ORDER BY note, n", {}, [&](const StateRow& r) {
        if (const auto it = of.find(r[0].integer()); it != of.end()) out[it->second].aliases.push_back(r[1].text());
        return true;
    });
    return out;
}

std::vector<NoteTagUse> NotesDb::tags() {
    std::vector<NoteTagUse> out;
    // (One of the ways it is written, where there are more.)
    db_->query("SELECT min(name), count(DISTINCT note) FROM tags GROUP BY key ORDER BY key", {}, [&](const StateRow& r) {
        out.push_back({r[0].text(), static_cast<u32>(r[1].integer())});
        return true;
    });
    return out;
}

std::vector<NoteTaskIn> NotesDb::tasks(bool open_only) {
    std::vector<NoteTaskIn> out;
    db_->query("SELECT n.path, t.text, t.due, t.line, t.mark, t.indent, t.done, t.repeat, t.last, t.id, t.needs, t.effort, t.streak, t.at FROM tasks t JOIN notes n ON n.id = t.note WHERE t.done = 0 OR t.id <> '' OR ? = 0 ORDER BY t.due = '', t.due, n.path, t.n",
               {int{open_only}}, [&](const StateRow& r) {
                   NoteTaskIn t;
                   t.path = key_ + r[0].text();
                   t.task.text = r[1].text();
                   t.task.due = r[2].text();
                   t.task.line = static_cast<u32>(r[3].integer());
                   t.task.mark = static_cast<u32>(r[4].integer());
                   t.task.indent = static_cast<u32>(r[5].integer());
                   t.task.done = r[6].integer() != 0;
                   t.task.repeat = r[7].text();
                   t.task.last = r[8].text();
                   t.task.id = r[9].text();
                   if (const std::string needs = r[10].text(); !needs.empty())
                       for (const std::string_view id : str_split(needs, ',')) t.task.needs.emplace_back(id);
                   t.task.effort = static_cast<u32>(r[11].integer());
                   t.task.streak = static_cast<i32>(r[12].integer());
                   t.task.at = r[13].text();
                   out.push_back(std::move(t));
                   return true;
               });
    return out;
}

void NotesDb::each_pdf_link(const std::function<void(const std::string&, i64, const NoteLink&)>& each) {
    db_->query("SELECT n.path, n.modified, l.target, l.heading FROM links l JOIN notes n ON n.id = l.note WHERE l.target LIKE '%.pdf' AND l.heading LIKE 'page=%' ORDER BY n.path, l.n", {}, [&](const StateRow& r) {
        NoteLink l;
        l.target = r[2].text();
        l.heading = r[3].text();
        each(key_ + r[0].text(), r[1].integer(), l);
        return true;
    });
}

std::vector<NoteCardIn> NotesDb::cards() {
    std::vector<NoteCardIn> out;
    db_->query("SELECT n.path, c.line, c.id_from, c.id_to, c.id, c.heading, c.question, c.answer FROM cards c JOIN notes n ON n.id = c.note ORDER BY n.path, c.n", {}, [&](const StateRow& r) {
        NoteCardIn c;
        c.path = key_ + r[0].text();
        c.card.line = static_cast<u32>(r[1].integer());
        c.card.id_from = static_cast<u32>(r[2].integer());
        c.card.id_to = static_cast<u32>(r[3].integer());
        c.card.id = r[4].text();
        c.card.heading = r[5].text();
        c.card.question = r[6].text();
        c.card.answer = r[7].text();
        out.push_back(std::move(c));
        return true;
    });
    return out;
}

std::vector<NoteCoded> NotesDb::coded() {
    std::vector<NoteCoded> out;
    db_->query("SELECT n.path, c.name FROM codes c JOIN notes n ON n.id = c.note ORDER BY n.path, c.n", {}, [&](const StateRow& r) {
        if (std::string path = key_ + r[0].text(); out.empty() || out.back().path != path) out.push_back({std::move(path), {}, {}});
        out.back().code.push_back(r[1].text());
        return true;
    });
    db_->query("SELECT n.path, r.line, r.id, r.text FROM requirements r JOIN notes n ON n.id = r.note WHERE r.note IN (SELECT note FROM codes) ORDER BY n.path, r.n", {}, [&](const StateRow& r) {
        const auto it = std::ranges::find(out, key_ + r[0].text(), &NoteCoded::path);
        if (it == out.end()) return true;
        NoteBlock b;
        b.line = static_cast<u32>(r[1].integer());
        b.id = r[2].text();
        b.text = r[3].text();
        it->requirements.push_back(std::move(b));
        return true;
    });
    return out;
}

std::vector<NoteLink> NotesDb::links(const std::string& path) {
    std::vector<NoteLink> out;
    db_->query("SELECT l.target, l.heading, l.text, l.line, l.wiki, l.embed FROM links l JOIN notes n ON n.id = l.note WHERE n.path = ? ORDER BY l.n", {own(path)}, [&](const StateRow& r) {
        NoteLink l;
        l.target = r[0].text();
        l.heading = r[1].text();
        l.text = r[2].text();
        l.line = static_cast<u32>(r[3].integer());
        l.wiki = r[4].integer() != 0;
        l.embed = r[5].integer() != 0;
        out.push_back(std::move(l));
        return true;
    });
    return out;
}

void NotesDb::each_link(const std::function<void(const std::string& path, const NoteLink& link)>& each) {
    db_->query("SELECT n.path, l.target, l.wiki, l.embed, l.heading, l.text, l.line FROM links l JOIN notes n ON n.id = l.note ORDER BY l.note, l.n", {}, [&](const StateRow& r) {
        NoteLink l;
        l.target = r[1].text();
        l.wiki = r[2].integer() != 0;
        l.embed = r[3].integer() != 0;
        l.heading = r[4].text();
        l.text = r[5].text();
        l.line = static_cast<u32>(r[6].integer());
        each(key_ + r[0].text(), l);
        return true;
    });
}

void NotesDb::code_links(const std::function<void(const std::string& path, u32 line, const CodeNotePlace& to)>& each) {
    // (An address, ssh://, is kept whole: its place is in the target.)
    db_->query("SELECT n.path, l.line, l.target, l.heading FROM links l JOIN notes n ON n.id = l.note WHERE instr(l.heading, '&note=') OR instr(l.target, '&note=') ORDER BY n.path, l.n", {}, [&](const StateRow& r) {
        if (CodeNotePlace to; code_note_place(r[2].text(), r[3].text(), &to)) each(key_ + r[0].text(), static_cast<u32>(r[1].integer()), to);
        return true;
    });
}

void NotesDb::each_text(const std::function<bool(const std::string& path, std::string_view text, i64 size)>& each) {
    db_->query("SELECT n.path, w.body, n.size FROM notes n JOIN words w ON w.rowid = n.id ORDER BY n.id", {}, [&](const StateRow& r) { return each(key_ + r[0].text(), r[1].text(), r[2].integer()); });
}

std::string NotesDb::text(const std::string& path) {
    const std::optional<StateValue> body = db_->one("SELECT w.body FROM notes n JOIN words w ON w.rowid = n.id WHERE n.path = ?", {own(path)});
    return body ? body->text() : std::string();
}

std::vector<NoteTagAt> NotesDb::tags_at() {
    std::vector<NoteTagAt> out;
    db_->query("SELECT t.name, n.path, t.line, t.col FROM tags t JOIN notes n ON n.id = t.note ORDER BY t.key, n.path, t.n", {}, [&](const StateRow& r) {
        out.push_back({r[0].text(), key_ + r[1].text(), static_cast<u32>(r[2].integer()), static_cast<u32>(r[3].integer())});
        return true;
    });
    return out;
}

namespace {

// What is at [from, to) of a note's text, on its line, as a hit.
NoteHit hit_at(const std::string& path, std::string_view text, u32 line, u32 from, u32 to) {
    const size_t nl = from ? text.rfind('\n', from - 1) : std::string_view::npos, start = nl == std::string_view::npos ? 0 : nl + 1;
    const std::string_view l = text.substr(start, text.find('\n', start) - start);
    NoteHit h;
    h.path = path;
    h.line = line;
    const u32 a = static_cast<u32>(from - start);
    show_line(l, {{a, static_cast<u32>(std::min<size_t>(to - start, l.size()))}}, &h);
    return h;
}

}  // namespace

std::vector<NoteHit> NotesDb::links_to(const std::string& path, const NoteNames& names) {
    std::vector<NoteHit> out;
    const i32 me = names.at(path);
    if (me < 0) return out;
    // (The notes with a link that may be to it: one that has its name, or
    // another of its names, in it, or a %20 that may hide one.)
    std::string where = "instr(l.target, '%')";
    std::vector<StateValue> args{own(path)};
    const auto one = [&](const std::string& name) {
        where += " OR instr(lower(l.target), ?)";
        args.emplace_back(str_lower(name));
    };
    one(std::string(note_title(names.folders().inner(path))));
    for (const std::string& a : names.notes()[static_cast<u32>(me)].aliases) one(a);
    db_->query("SELECT n.path, w.body FROM notes n JOIN words w ON w.rowid = n.id WHERE n.path <> ? AND n.id IN (SELECT l.note FROM links l WHERE " + where + ") ORDER BY n.path", args,
               [&](const StateRow& r) {
                   const std::string in = key_ + r[0].text();
                   for (const NoteLink& l : note_read(r[1].text()).links)
                       if (names.find(l, in) == me && (out.empty() || out.back().line != l.line || out.back().path != in)) out.push_back(hit_at(in, r[1].text(), l.line, l.from, l.to));
                   return true;
               });
    return out;
}

std::vector<NoteHit> NotesDb::mentions(const std::string& path, const NoteNames& names, size_t most, bool* more) {
    std::vector<NoteHit> out;
    *more = false;
    const i32 me = names.at(path);
    if (me < 0) return out;
    std::vector<std::string> said{std::string(note_title(names.folders().inner(path)))};
    for (const std::string& a : names.notes()[static_cast<u32>(me)].aliases) said.push_back(a);
    std::string words;
    for (const std::string& s : said) {
        if (std::ranges::none_of(s, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || (c & 0x80); })) continue;
        std::string quoted;
        for (const char c : s) quoted += c == '"' ? "\"\"" : std::string(1, c);
        words += (words.empty() ? "\"" : " OR \"") + quoted + "\"";
    }
    if (words.empty()) return out;
    db_->query("SELECT n.path, w.body FROM words w CROSS JOIN notes n ON n.id = w.rowid WHERE words MATCH ? AND n.path <> ? ORDER BY w.rowid", {"body : (" + words + ")", own(path)}, [&](const StateRow& r) {
        const std::string in = key_ + r[0].text();
        for (const NoteMention& m : note_mentions(r[1].text(), said)) {
            if (!out.empty() && out.back().line == m.line && out.back().path == in) continue;  // (a line once, however often it says it)
            if (out.size() >= most) return *more = true, false;
            out.push_back(hit_at(in, r[1].text(), m.line, m.from, m.to));
        }
        return true;
    });
    std::ranges::stable_sort(out, {}, &NoteHit::path);
    return out;
}

bool NotesDb::here(const NotePlace& place, const NoteNames& names, std::vector<NoteHere>* out) {
    out->clear();
    TagsFrom tags;
    std::vector<NoteHere> tagged;
    if (place.path.empty()) return true;
    if (!here_named(place, names, out, &tags) || !here_tagged(place, names, tags, out, &tagged)) return false;
    here_sorted(out, std::move(tagged));
    return true;
}

bool NotesDb::here_named(const NotePlace& place, const NoteNames& names, std::vector<NoteHere>* out, TagsFrom* tags) {
    // The notes with a link that may be to it, then those with its names in
    // them, each read once.
    std::vector<std::string> called = place.note.empty() ? std::vector<std::string>{std::string(path_base(place.path))} : std::vector<std::string>{place.title()};
    std::vector<std::string> said = note_place_file_names(place);
    if (const i32 me = place.note.empty() ? -1 : names.at(place.note); me >= 0)
        for (const std::string& a : names.notes()[static_cast<u32>(me)].aliases) called.push_back(a), said.push_back(a);
    for (const NotePlaceName& n : place.names) said.push_back(n.text);
    std::string links = "instr(l.target, '%')", words;
    std::vector<StateValue> args{own(place.note)};
    for (const std::string& c : called) links += " OR instr(lower(l.target), ?)", args.emplace_back(str_lower(c));
    for (const std::string& s : said) {
        if (std::ranges::none_of(s, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || (c & 0x80); })) continue;
        std::string quoted;
        for (const char c : s) quoted += c == '"' ? "\"\"" : std::string(1, c);
        words += (words.empty() ? "\"" : " OR \"") + quoted + "\"";
    }
    for (const std::string& t : place.tags)
        if (std::ranges::none_of(*tags, [&](const auto& k) { return k.first == t; })) tags->emplace_back(t, std::string());
    std::set<i64> read;
    const auto one = [&](const StateRow& r) {
        if (!read.insert(r[0].integer()).second) return true;
        const std::string path = key_ + r[1].text();
        const std::string& body = r[3].text();
        const Note note = note_read(body);
        const std::vector<NoteReason> why = note_reasons(note, body, path, place, names);
        if (why.empty()) return true;
        NoteHere& h = out->emplace_back();
        h.path = path, h.modified = r[2].integer();
        for (const NoteReason& w : why) {
            NoteHit hit;
            hit.path = path;
            h.hits.push_back({w.why, w.what, {}, w.from == w.to ? hit : hit_at(path, body, w.line, w.from, w.to)});
        }
        if (place.note.empty() && why[0].why <= NoteWhy::kLinksFile)
            for (const NoteTag& t : note.tags)
                if (std::string low = str_lower(t.name); std::ranges::none_of(*tags, [&](const auto& k) { return k.first == low; })) tags->emplace_back(std::move(low), names.folders().titled(path));
        return true;
    };
    if (!db_->query("SELECT n.id, n.path, n.modified, w.body FROM notes n JOIN words w ON w.rowid = n.id WHERE n.path <> ? AND n.id IN (SELECT l.note FROM links l WHERE " + links + ")", args, one)) return false;
    if (!words.empty() &&
        !db_->query("SELECT n.id, n.path, n.modified, w.body FROM words w CROSS JOIN notes n ON n.id = w.rowid WHERE words MATCH ? AND n.path <> ? ORDER BY w.rank LIMIT ?", {words, own(place.note), static_cast<i64>(kMostNaming)}, one))
        return false;
    return true;
}

bool NotesDb::here_tagged(const NotePlace& place, const NoteNames& names, const TagsFrom& tags, std::vector<NoteHere>* out, std::vector<NoteHere>* tagged) {
    std::unordered_map<std::string, size_t> at;
    for (size_t k = 0; k < out->size(); ++k) at[(*out)[k].path] = k;
    std::unordered_map<std::string, size_t> tagged_at;
    for (const auto& [tag, from] : tags) {
        // (With the tag, or one nested in it; a note once for each.)
        const bool ok = db_->query("SELECT n.path, n.modified, min(t.name) FROM tags t JOIN notes n ON n.id = t.note WHERE (t.key = ? OR substr(t.key, 1, length(?) + 1) = ? || '/') AND n.path <> ? GROUP BY n.id", {tag, tag, tag, own(place.note)},
                                   [&](const StateRow& r) {
                                       const std::string path = key_ + r[0].text();
                                       NoteHereHit h{NoteWhy::kTag, r[2].text(), from, {}};
                                       h.at.path = path;
                                       if (const auto it = at.find(path); it != at.end()) {
                                           // (Not what the note itself gave.)
                                           if (from != names.folders().titled(path)) (*out)[it->second].hits.push_back(std::move(h));
                                           return true;
                                       }
                                       const auto [it, fresh] = tagged_at.try_emplace(path, tagged->size());
                                       if (fresh) tagged->push_back({path, r[1].integer(), {}});
                                       (*tagged)[it->second].hits.push_back(std::move(h));
                                       return true;
                                   });
        if (!ok) return false;
    }
    return true;
}

void NotesDb::here_sorted(std::vector<NoteHere>* out, std::vector<NoteHere> tagged) {
    std::ranges::stable_sort(tagged, [](const NoteHere& a, const NoteHere& b) { return std::tuple(b.hits.size(), b.modified, a.path) < std::tuple(a.hits.size(), a.modified, b.path); });
    if (tagged.size() > kMostTagged) tagged.resize(kMostTagged);
    std::ranges::move(tagged, std::back_inserter(*out));
    // The strongest reason first; of those, the notes changed last.
    std::ranges::stable_sort(*out, [](const NoteHere& a, const NoteHere& b) { return std::tuple(a.hits[0].why, b.modified, a.path) < std::tuple(b.hits[0].why, a.modified, b.path); });
}

}  // namespace blit
