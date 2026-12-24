// The notes' index (src/editor/notesdb.hpp, notesindex.hpp), over a folder
// of notes of its own: read whole, then only what changed; notes
// moved and deleted, folders made and gone, one that cannot be read; found
// by words, "phrases", tag: and path:, with their lines; the tags, tasks,
// links and names it holds; kept current by watching the folder and by what
// blit saves; and made again when its file is damaged or deleted, in use
// and between runs.
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "scratch.hpp"
#include "notelinks.hpp"
#include "notesall.hpp"
#include "noteshere.hpp"
#include "notesindex.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, i64 got, i64 want) { check(what, std::to_string(got), std::to_string(want)); }

static std::string top, dir, cache, db_path;

static void put(const std::string& rel, const std::string& text) {
    const std::string path = dir + "/" + rel;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
    }
}
static void drop(const std::string& rel) { std::filesystem::remove_all(dir + "/" + rel); }
// A file's change time, so that "by when they changed" is not a race.
static void dated(const std::string& rel, i64 seconds) {
    const timespec t[2] = {{seconds, 0}, {seconds, 0}};
    ::utimensat(AT_FDCWD, (dir + "/" + rel).c_str(), t, 0);
}

static std::unique_ptr<NotesDb> open() {
    std::string why;
    std::unique_ptr<NotesDb> db = NotesDb::open(dir, db_path, &why);
    if (!db) check("opened", why, "");
    return db;
}
// A look, told as "changed gone why".
static std::string look(bool ok, const NotesDb::Look& l) { return std::string(ok ? "" : "not: ") + std::to_string(l.changed) + " " + std::to_string(l.gone) + (l.why.empty() ? "" : " " + l.why); }
static std::string scan(NotesDb& db) {
    NotesDb::Look l;
    const bool ok = db.scan(&l);
    return look(ok, l);
}
static std::string scan_dirs(NotesDb& db, const std::vector<std::string>& dirs) {
    NotesDb::Look l;
    const bool ok = db.scan_dirs(dirs, &l);
    return look(ok, l);
}
static std::string scan_file(NotesDb& db, const std::string& path) {
    NotesDb::Look l;
    const bool ok = db.scan_file(path, &l);
    return look(ok, l);
}

static std::string shown(const std::vector<NoteHit>& hits) {
    std::string out;
    for (const NoteHit& h : hits) {
        std::string text = h.text;
        for (size_t k = h.marks.size(); k-- > 0;) text.insert(h.marks[k].second, ">"), text.insert(h.marks[k].first, "<");
        out += (out.empty() ? "" : " | ") + h.path + (h.text.empty() ? "" : ":" + std::to_string(h.line) + ":" + std::to_string(h.col) + " " + text);
    }
    return out;
}
// The lines of other notes that link to one, and those that only say its name.
static std::string to(NotesDb& db, const std::string& path) { return shown(db.links_to(path, NoteNames(db.notes(), dir))); }
static std::string said(NotesDb& db, const std::string& path, size_t most = 50) {
    bool more = false;
    const std::string out = shown(db.mentions(path, NoteNames(db.notes(), dir), most, &more));
    return out + (more ? " +" : "");
}
template <class Db>
static std::string find(Db& db, const std::string& typed, size_t most = 50) {
    std::vector<NoteHit> hits;
    if (!db.find(notes_query(typed), most, &hits)) return "failed";
    return shown(hits);
}

static void notes_made() {
    put("Compilers.md", "---\ntags: [cs/pl]\naliases: [COP 4020]\ndate: 2026-12-18\n---\n# Compilers\n\nA *parser* turns tokens into a tree.\nThe lexer comes first: a parser reads its tokens.\n\n- [ ] Read chapter 4 due:2026-01-20\n- [x] Buy the book\nSee [[Grammars#LL(1)|LL]] and ![[tree.png|300]].\n");
    put("math/Groups.md", "A group is a set. #math/algebra\n\n```python\n# not a #tag\nparser = 1\n```\n- [ ] Prove Lagrange due:2026-01-05\n- [ ] Someday\n");
    put("math/deep/Er\xC3\xA9" "chet.md", "R\xC3\xA9sum\xC3\xA9 of the lecture #Math\n");
    put("Parser.md", "Nothing here.\n");
    put("tree.png", "\x89PNG");
    put(".hidden/no.md", "parser\n");
    put(".trash.md", "parser\n");
    put("todo.txt", "parser\n");
    dated("Compilers.md", 1000), dated("math/Groups.md", 3000), dated("math/deep/Er\xC3\xA9" "chet.md", 2000), dated("Parser.md", 500);
}

static void test_kept() {
    std::unique_ptr<NotesDb> db = open();
    if (!db) return;
    check("read whole", scan(*db), "4 0");
    check("nothing changed: nothing read", scan(*db), "0 0");
    db = open();
    check("nor by another run", db ? scan(*db) : "", "0 0");
    if (!db) return;
    std::string names;
    for (const NoteInfo& n : db->notes()) {
        names += n.path + " " + n.date;
        for (const std::string& a : n.aliases) names += "<" + a + ">";
        names += ";";
    }
    check("the notes", names, "Compilers.md 2026-12-18<COP 4020>;Parser.md ;math/Groups.md ;math/deep/Er\xC3\xA9" "chet.md ;");
    std::string tags;
    for (const NoteTagUse& t : db->tags()) tags += t.name + " " + std::to_string(t.notes) + ";";
    check("the tags", tags, "cs/pl 1;Math 1;math/algebra 1;");
    std::string tasks;
    for (const NoteTaskIn& t : db->tasks(true)) tasks += t.path + ":" + std::to_string(t.task.line) + " " + t.task.text + " " + t.task.due + ";";
    check("the open tasks, by when they are due", tasks, "math/Groups.md:6 Prove Lagrange 2026-01-05;Compilers.md:10 Read chapter 4 2026-01-20;math/Groups.md:7 Someday ;");
    check("the done ones too", static_cast<i64>(db->tasks(false).size()), 4);
    put("Words.md", "- [ ] Scales due:2025-01-05 every:week done:2024-12-29 streak:3 effort:90m id:scales needs:book,x at:09:30\n- [x] Buy the book id:book\n");
    (void)scan(*db);
    const std::vector<NoteTaskIn> open_ones = db->tasks(true);
    check("and one done that others may wait for", static_cast<i64>(open_ones.size()), 5);
    if (!open_ones.empty()) {
        const NoteTask& t = open_ones[0].task;
        check("all a task says", t.text + " " + t.repeat + " " + t.last + " " + std::to_string(t.streak) + " " + std::to_string(t.effort) + " " + t.id + " " + std::to_string(t.needs.size()) + " " + (t.needs.empty() ? "" : t.needs.back()) + " " + t.at, "Scales every:week 2024-12-29 3 90 scales 2 x 09:30");
    }
    std::filesystem::remove(dir + "/Words.md");
    put("Cards.md", "# Trees\n\nQ: What is a leaf? id:leaf\nA: A node with\nno child.\n");
    (void)scan(*db);
    std::string cards;
    for (const NoteCardIn& c : db->cards()) cards += c.path + ":" + std::to_string(c.card.line) + " " + c.card.heading + " " + c.card.id + " " + std::to_string(c.card.id_from) + "-" + std::to_string(c.card.id_to) + " " + c.card.question + " " + c.card.answer + ";";
    check("the cards", cards, "Cards.md:2 Trees leaf 28-35 What is a leaf? A node with\nno child.;");
    std::filesystem::remove(dir + "/Cards.md");
    put("Spec.md", "---\ncode: [~/Dev/uart, lab]\n---\n- Samples at 16x ^REQ-1\n- A name ^other\n\nDrops noise\n^REQ-2\n");
    put("Free.md", "For no project ^REQ-3\n");
    (void)scan(*db);
    std::string coded;
    for (const NoteCoded& n : db->coded()) {
        coded += n.path;
        for (const std::string& c : n.code) coded += " " + c;
        for (const NoteBlock& b : n.requirements) coded += "; " + b.id + ":" + std::to_string(b.line) + " " + b.text;
    }
    check("the requirements of a project's notes", coded, "Spec.md ~/Dev/uart lab; REQ-1:3 Samples at 16x; REQ-2:6 Drops noise");
    std::filesystem::remove(dir + "/Spec.md"), std::filesystem::remove(dir + "/Free.md");
    (void)scan(*db);
    std::string links;
    for (const NoteLink& l : db->links("Compilers.md")) links += (l.embed ? "!" : "") + l.target + "#" + l.heading + "|" + l.text + ";";
    check("a note's links", links, "Grammars#LL(1)|LL;!tree.png#|300;");
}

static void test_pdf_links() {
    std::unique_ptr<NotesDb> db = open();
    if (!db) return;
    put("Clocks.md", "> set\n>\n> [RM, page 4](/ds/RM.PDF#page=4&text=set%20by) and [all](/ds/RM.pdf), [[RM.pdf#Page]], [web](x.html#page=2)\n");
    dated("Clocks.md", 700);
    scan_file(*db, dir + "/Clocks.md");
    std::string got;
    db->each_pdf_link([&](const std::string& note, i64 modified, const NoteLink& l) { got += note + " " + (modified > 0 ? "" : "?") + l.target + "#" + l.heading + ";"; });
    check("links to a PDF's page, with their note", got, "Clocks.md /ds/RM.PDF#page=4&text=set%20by;");
    std::filesystem::remove(dir + "/Clocks.md");
    scan(*db);
}

static void test_found() {
    std::unique_ptr<NotesDb> db = open();
    if (!db) return;
    check("a word, in a name first", find(*db, "parser"), "Parser.md | math/Groups.md:4:0 <parser> = 1 | Compilers.md:7:3 A *<parser>* turns tokens into a tree. | Compilers.md:8:25 The lexer comes first: a <parser> reads its tokens.");
    check("words: the lines with the most of them", find(*db, "lexer tokens"), "Compilers.md:8:4 The <lexer> comes first: a parser reads its <tokens>.");
    check("the last as it is typed", find(*db, "tokens tre"), "Compilers.md:7:17 A *parser* turns <tokens> into a <tree>.");
    check("not once a space is after it", find(*db, "tokens tre "), "");
    check("a phrase", find(*db, "\"turns tokens\""), "Compilers.md:7:11 A *parser* <turns tokens> into a tree.");
    check("an accent or none", find(*db, "resume"), "math/deep/Er\xC3\xA9" "chet.md:0:0 <R\xC3\xA9sum\xC3\xA9> of the lecture #Math");
    check("an alias", find(*db, "\"cop 4020\"").substr(0, 12), "Compilers.md");
    check("a tag, and those in it: the last changed first", find(*db, "tag:math "), "math/Groups.md:0:18 A group is a set. <#math/algebra> | math/deep/Er\xC3\xA9" "chet.md:0:24 R\xC3\xA9sum\xC3\xA9 of the lecture <#Math>");
    check("with its #, in any case", find(*db, "tag:#MATH/Algebra "), "math/Groups.md:0:18 A group is a set. <#math/algebra>");
    check("in the front matter", find(*db, "tag:cs "), "Compilers.md:1:7 tags: [<cs/pl>]");
    check("one being typed", find(*db, "tag:c"), "Compilers.md:1:7 tags: [<cs/pl>]");
    check("not once it is typed", find(*db, "tag:c "), "");
    check("a path, in any case", find(*db, "path:MATH/d"), "math/deep/Er\xC3\xA9" "chet.md");
    check("all of them", find(*db, "tag:math path:math parser"), "math/Groups.md:4:0 <parser> = 1");
    check("nothing typed: the last changed", find(*db, "", 2), "math/Groups.md | math/deep/Er\xC3\xA9" "chet.md");
    check("none", find(*db, "nothinglikethis"), "");
    check("what is FTS5's own is only words", find(*db, "NOT ( * ^ : \" AND") + find(*db, "lexer NEAR(") + find(*db, "body:lexer") + find(*db, "\xE2\x80\x94"), "");
    const NotesQuery q = notes_query("a  \"b c\" tag:\"x y\" path:\"My Notes\" tag: path: -- d");
    check("taken apart", q.words + " / " + q.tags.at(0) + " / " + q.paths.at(0) + (q.typing_tag ? " typing" : ""), "\"a\" \"b c\" \"d\"* / x y / my notes");
    check("a filter in quotes is words", notes_query("\"tag:x\"").words, "\"tag:x\"");
}

static void test_changes() {
    std::unique_ptr<NotesDb> db = open();
    if (!db) return;
    scan(*db);
    put("Parser.md", "It reads zebras.\n");
    check("one file", scan_file(*db, dir + "/Parser.md"), "1 0");
    check("its new text found", find(*db, "zebras"), "Parser.md:0:9 It reads <zebras>.");
    check("the old is not", find(*db, "nothing"), "");
    check("the same again: not read", scan_file(*db, dir + "/Parser.md"), "0 0");
    check("no note", scan_file(*db, dir + "/todo.txt") + scan_file(*db, "/elsewhere/x.md") + scan_file(*db, dir + "/.hidden/no.md"), "0 00 00 0");
    put("math/New.md", "quagga\n");
    drop("math/Groups.md");
    check("a folder: one made, one gone", scan_dirs(*db, {dir + "/math"}), "1 1");
    check("found", find(*db, "quagga") + find(*db, "Lagrange"), "math/New.md:0:0 <quagga>");
    check("its tasks gone with it", static_cast<i64>(db->tasks(false).size()), 2);
    put("a/b/c.md", "okapi\n");
    check("folders made", scan_dirs(*db, {dir}), "1 0");
    std::filesystem::rename(dir + "/a", dir + "/z");
    check("a folder moved", scan_dirs(*db, {dir}), "1 1");
    check("found there", find(*db, "okapi"), "z/b/c.md:0:0 <okapi>");
    drop("z");
    check("a folder gone", scan_dirs(*db, {dir, dir + "/z", dir + "/z/b"}), "0 1");
    put("binary.md", std::string("ab\0cd", 5));
    put("Big.md", std::string(9u << 20, 'x'));
    dated("binary.md", 4000), dated("Big.md", 3500);
    check("no text, or too much of it", scan(*db), "2 0");
    check("known by their names", find(*db, "path:bi"), "binary.md | Big.md");
    check("and found by them", find(*db, "big"), "Big.md");
    drop("binary.md"), drop("Big.md");
    put("ctl.md", "a\x01gnu\x02 b\r\ngnu\r\n");
    scan(*db);
    check("bytes that mark what is found, in a note", find(*db, "gnu"), "ctl.md:0:2 a <gnu>  b | ctl.md:1:0 <gnu>");
    drop("ctl.md");
    put("long.md", std::string(300, 'x') + " \xC3\xA9 emu " + std::string(400, 'y') + "\n");
    scan(*db);
    std::vector<NoteHit> hits;
    db->find(notes_query("emu"), 5, &hits);
    check("a long line is cut round it", hits.size() == 1 && hits[0].text.size() < 260 && hits[0].col == 304 ? hits[0].text.substr(hits[0].marks[0].first, 3) : shown(hits), "emu");
    drop("long.md");
    std::filesystem::create_directory_symlink(dir, dir + "/math/loop");
    check("a link to a folder it is in: not gone round", scan(*db), "0 1");
    drop("math/loop");
    if (::geteuid() != 0) {
        ::chmod((dir + "/math").c_str(), 0);
        check("a folder that cannot be read", scan(*db), "0 0 cannot read " + dir + "/math: Permission denied");
        check("what is known of it kept", find(*db, "quagga"), "math/New.md:0:0 <quagga>");
        ::chmod((dir + "/math").c_str(), 0755);
    }
    std::filesystem::rename(dir, dir + "-away");
    check("the whole folder away", scan(*db), "not: 0 0 there is no folder " + dir);
    check("its index kept", db->count() > 0 ? "yes" : "no", "yes");
    std::filesystem::rename(dir + "-away", dir);
    NotesDb::Look l;
    int left = 3;
    l.stop = [&] { return --left < 0; };
    put("stopped.md", "x");
    check("stopped", db->scan(&l) ? "no" : "yes", "yes");
    check("and taken up again", scan(*db), "1 0");
    drop("stopped.md");
}

// The index asked, the answer waited for.
static std::string asked(NotesIndex& ix, const std::string& typed) {
    std::mutex mu;
    std::condition_variable cv;
    std::string out;
    bool done = false;
    ix.ask([&](NotesAll* db) {
        std::lock_guard lock(mu);
        out = db ? find(*db, typed) : "no index";
        done = true;
        cv.notify_all();
    });
    std::unique_lock lock(mu);
    if (!cv.wait_for(lock, std::chrono::seconds(20), [&] { return done; })) return "no answer";
    return out;
}
// Asked again until it says so (10 s at most).
static void comes(const char* what, NotesIndex& ix, const std::string& typed, const std::string& want) {
    std::string got;
    for (const u64 until = now_ns() + 10'000'000'000ull; now_ns() < until;) {
        got = asked(ix, typed);
        if (got == want) return;
        ::usleep(10'000);
    }
    check(what, got, want);
}
static void settled(NotesIndex& ix) {
    for (const u64 until = now_ns() + 20'000'000'000ull; ix.busy() && now_ns() < until;) ::usleep(2'000);
}

// Links the other way: from a folder of its own.
static void test_linked() {
    const std::string was_dir = dir, was_db = db_path;
    dir = top + "/Linked", db_path = notes_db_path(top + "/cache", dir);
    put("Compilers.md", "---\naliases: [COP 4020]\n---\n# Compilers\n\nCompilers, and [[#Parsing]].\n#cs #math/algebra\n");
    put("math/Groups.md", "See [[compilers#Parsing|that]] and [[Compilers]]\n\n- [this](../Compilers.md)\n\nCOP 4020 is on. #Math\n");
    put("math/Compilers.md", "[[Compilers]] is this one.\n");
    put("Rings.md", "decompilers, `compilers`, [[Groups]] compilers and Compilers\n");
    std::unique_ptr<NotesDb> db = open();
    if (!db) return;
    check("read", scan(*db), "4 0");
    check("what links to a note", to(*db, "Compilers.md"), "math/Compilers.md:0:0 <[[Compilers]]> is this one. | math/Groups.md:0:4 See <[[compilers#Parsing|that]]> and [[Compilers]] | math/Groups.md:2:2 - <[this](../Compilers.md)>");
    check("by its path where two have its name", to(*db, "math/Compilers.md"), "");
    check("to one in a folder", to(*db, "math/Groups.md"), "Rings.md:0:26 decompilers, `compilers`, <[[Groups]]> compilers and Compilers");
    check("no note there", to(*db, "None.md") + said(*db, "None.md"), "");
    check("what only says its name", said(*db, "Compilers.md"), "Rings.md:0:37 decompilers, `compilers`, [[Groups]] <compilers> and Compilers | math/Groups.md:4:0 <COP 4020> is on. #Math");
    check("no more than asked for", said(*db, "Compilers.md", 1), "Rings.md:0:37 decompilers, `compilers`, [[Groups]] <compilers> and Compilers +");
    std::string tags, links;
    for (const NoteTagAt& t : db->tags_at()) tags += t.name + " " + t.path + ":" + std::to_string(t.line) + ";";
    check("each place of a tag", tags, "cs Compilers.md:6;Math math/Groups.md:4;math/algebra Compilers.md:6;");
    std::vector<std::string> every;  // (a note's together, the notes in any order)
    db->each_link([&](const std::string& path, const NoteLink& l) { every.push_back(path + ">" + l.target + ";"); });
    std::ranges::sort(every);
    for (const std::string& l : every) links += l;
    check("every link", links, "Compilers.md>;Rings.md>Groups;math/Compilers.md>Compilers;math/Groups.md>../Compilers.md;math/Groups.md>Compilers;math/Groups.md>compilers;");
    db.reset();
    // Looked up: each answered, though others are asked meanwhile.
    NotesIndex ix(dir, cache, {});
    settled(ix);
    std::atomic<int> answered{0};
    for (int k = 0; k < 20; ++k) ix.look_up([&](NotesAll* d) { answered += d != nullptr; });
    for (const u64 until = now_ns() + 20'000'000'000ull; answered < 20 && now_ns() < until;) ::usleep(1'000);
    check("each question answered", answered.load(), 20);
    dir = was_dir, db_path = was_db;
}

// Two folders asked as one: each note named with its folder, the best of
// each in turn, folder: for one of them; and what a note is shown of the
// other, by what they may see.
// What queries are answered from: the properties and tags of the notes found.
static void test_records() {
    const std::string was_dir = dir;
    dir = top + "/props";
    put("cs/Paxos.md", "---\ntags: [Paper]\nRating: 4\nauthors:\n  - Lamport\n  - \"[[Someone]]\"\n---\n# Paxos\n\n#Consensus\n");
    put("cs/Raft.md", "---\ntags: [paper]\nrating: 3\n---\n");
    put("Plain.md", "Nothing said, no rating\n");
    NotesIndex ix(dir, cache, {});
    settled(ix);
    const auto with = [&](const std::function<std::string(NotesAll&)>& ask) {
        std::atomic<bool> done{false};
        std::string out = "no answer";
        ix.look_up([&](NotesAll* all) { out = all ? ask(*all) : "no index", done = true; });
        for (const u64 until = now_ns() + 20'000'000'000ull; !done && now_ns() < until;) ::usleep(1'000);
        return done ? out : std::string("no answer");
    };
    const auto records = [&](const char* find, const std::vector<std::string>& props, bool tags) {
        return with([&](NotesAll& all) {
            std::string out;
            std::vector<NoteRecord> found;
            if (!all.records(notes_query(find), props, tags, 0, &found)) return std::string("not read");
            for (const NoteRecord& r : found) {
                out += (out.empty() ? "" : "; ") + r.path + (r.modified > 0 ? "" : " (when?)");
                for (const NoteRecord::Prop& p : r.props) {
                    out += " " + p.key + "=";
                    for (const std::string& v : p.values) out += "<" + v + ">";
                }
                for (const NoteRecord::Tag& t : r.tags) out += " #" + t.key + (t.front ? "^" : "");
            }
            return out;
        });
    };
    check("every note, by place", records("", {}, false), "Plain.md; cs/Paxos.md; cs/Raft.md");
    check("those of a tag, with what is asked of them", records("tag:paper", {"rating", "authors"}, false), "cs/Paxos.md rating=<4> authors=<Lamport><[[Someone]]>; cs/Raft.md rating=<3>");
    check("and their tags", records("path:Paxos", {}, true), "cs/Paxos.md #paper^ #consensus");
    const auto uses = [](const std::vector<NotePropUse>& all) {
        std::string out;
        for (const NotePropUse& u : all) out += (out.empty() ? "" : ", ") + u.name + " " + std::to_string(u.notes);
        return out;
    };
    check("which there are", with([&](NotesAll& all) { return uses(all.props(0)); }), "authors 1, Rating 2, tags 2");
    check("what one is", with([&](NotesAll& all) { return uses(all.prop_values("tags", 0, 9)); }), "Paper 2");
    put("cs/Raft.md", "---\ntags: [paper]\n---\n");
    ix.saved(dir + "/cs/Raft.md");
    settled(ix);
    check("one taken out", records("tag:paper", {"rating"}, false), "cs/Paxos.md rating=<4>; cs/Raft.md");
    dir = was_dir;
}

static void test_folders() {
    const std::string was_dir = dir;
    dir = top + "/home";
    put("Groups.md", "# Groups\n\nA yurt. See [[Papers:Rings]].\n#Math\n- [ ] Pitch it due:2026-01-02\n");
    put("Rings.md", "yurt\n");
    dir = top + "/shared";
    put("Rings.md", "The yurt, and Groups. [[Notes:Groups]] [[Fields]]\n#math #own\n");
    put("Fields.md", "yurt [[Rings]]\n- [ ] Read it due:2026-01-01\n");
    const auto folders = [&](bool links) { return NoteFolders(std::vector<NoteFolder>{{top + "/home", "Notes", true, true, false, {}}, {top + "/shared", "Papers", false, links, true, {}}}); };
    std::atomic<int> told{0};
    NotesIndex ix(folders(false), cache, [&] { ++told; });
    settled(ix);
    check("how many", ix.status(), "4 notes in 2 folders");
    const auto with = [&](const std::function<std::string(NotesAll&)>& ask) {
        std::atomic<bool> done{false};
        std::string out = "no answer";
        ix.look_up([&](NotesAll* all) { out = all ? ask(*all) : "no index", done = true; });
        for (const u64 until = now_ns() + 20'000'000'000ull; !done && now_ns() < until;) ::usleep(1'000);
        return done ? out : std::string("no answer");
    };
    const auto places = [](const std::vector<NoteHit>& hits) {
        std::string out;
        for (const NoteHit& h : hits) out += h.path + ":" + std::to_string(h.line) + ";";
        return out;
    };
    const auto found = [&](const std::string& typed, size_t most = 50) {
        return with([&](NotesAll& all) {
            std::vector<NoteHit> hits;
            return all.find(notes_query(typed), most, &hits) ? places(hits) : "failed";
        });
    };
    const std::string every = found("yurt");
    std::string both;  // (whichever is best in each: one of the one, one of the other)
    for (const char* p : {"Papers:Rings.md:0;", "Papers:Fields.md:0;", "Rings.md:0;", "Groups.md:2;"}) both += every.contains(p) ? "y" : "-";
    check("found in both", both, "yyyy");
    check("in turn", std::to_string(every.starts_with("Papers:") + (every.find("Papers:", every.find(';')) == every.find(';') + 1)), "1");
    check("folder:", found("yurt folder:pap").contains(";Rings") || found("yurt folder:pap").starts_with("Rings") ? "others" : "its own", "its own");
    check("no such folder", found("yurt folder:none"), "");
    const std::string one = found("yurt", 1);
    check("no more than asked for", std::to_string(std::ranges::count(one, ';')), "1");
    check("the tags, together", with([](NotesAll& all) {
              std::string out;
              for (const NoteTagUse& t : all.tags()) out += str_lower(t.name) + " " + std::to_string(t.notes) + ";";
              return out;
          }), "math 2;own 1;");
    check("the tasks", with([](NotesAll& all) {
              std::string out;
              for (const NoteTaskIn& t : all.tasks(true)) out += t.path + " " + t.task.text + ";";
              return out;
          }), "Groups.md Pitch it;Papers:Fields.md Read it;");
    const auto links = [&](const std::string& to) {
        return with([&](NotesAll& all) {
            const NoteNames names(all.notes(), all.folders());
            bool more = false;
            const std::string said = places(all.mentions(to, names, 50, &more));
            return places(all.links_to(to, names)) + (said.empty() ? "" : " said " + said);
        });
    };
    check("what links there, of its own folder alone", links("Papers:Rings.md"), "Papers:Fields.md:0;");
    check("nor is it told what the shared one says", links("Groups.md"), "");
    ix.set(folders(true));
    settled(ix);
    check("let link", links("Papers:Rings.md"), "Groups.md:2;Papers:Fields.md:0;");
    check("both ways", links("Groups.md"), "Papers:Rings.md:0; said Papers:Rings.md:0;");
    // (A note of its name in the other folder is another note, no part of itself.)
    dir = top + "/shared";
    put("Groups.md", "Groups, [[Notes:Groups]]\nQ: Which?\nA: These\n");
    ix.look();
    settled(ix);
    check("one of the same name", links("Groups.md"), "Papers:Groups.md:0;Papers:Rings.md:0; said Papers:Groups.md:0;Papers:Rings.md:0;");
    check("its cards", with([](NotesAll& all) {
              std::string out;
              for (const NoteCardIn& c : all.cards()) out += c.path + " " + c.card.question + ";";
              return out;
          }), "Papers:Groups.md Which?;");
    const auto here = [&](bool may) {
        ix.set(folders(may));
        settled(ix);
        return with([&](NotesAll& all) {
            NotePlace p;
            p.path = top + "/home/Groups.md", p.note = "Groups.md";
            std::vector<NoteHere> about;
            std::string out;
            if (!all.here(p, NoteNames(all.notes(), all.folders()), &about)) return std::string("failed");
            for (const NoteHere& n : about) out += n.path + ";";
            return out;
        });
    };
    check("the notes about it", here(true).contains("Papers:Groups.md;") ? "the other too" : here(true), "the other too");
    check("not those that may not link", here(false), "");
    dir = top + "/shared";
    put("Saved.md", "gerbil\n");
    ix.saved(dir + "/Saved.md");
    settled(ix);
    check("one saved in the other", found("gerbil"), "Papers:Saved.md:0;");
    ix.set(NoteFolders(top + "/home"));
    settled(ix);
    check("one let go of", ix.status() + " " + found("gerbil"), "2 notes ");
    dir = was_dir;
}

static void test_watched() {
    std::atomic<int> told{0};
    NotesIndex ix(dir + "/", cache, [&] { ++told; });
    settled(ix);
    check("ready", ix.status(), "4 notes");
    check("and said so", told > 0 ? "yes" : "no", "yes");
    put("Parser.md", "It reads yaks.\n");
    comes("a note written by another program", ix, "yaks", "Parser.md:0:9 It reads <yaks>.");
    put("new/deeper/Made.md", "ibex\n");
    comes("folders made, a note in them", ix, "ibex", "new/deeper/Made.md:0:0 <ibex>");
    put("new/deeper/Made.md", "ibex and lynx\n");
    comes("and changed there", ix, "lynx", "new/deeper/Made.md:0:9 ibex and <lynx>");
    drop("new");
    comes("gone", ix, "ibex", "");
    put("Saved.md", "civet\n");
    ix.saved(dir + "/Saved.md");
    settled(ix);
    check("one saved by blit, at once", asked(ix, "civet"), "Saved.md:0:0 <civet>");
    drop("Saved.md");
    comes("let go", ix, "civet", "");
    // The index's file deleted, and damaged, while it is in use.
    std::filesystem::remove(db_path);
    std::filesystem::remove(db_path + "-wal");
    std::filesystem::remove(db_path + "-shm");
    comes("deleted: made again", ix, "yaks", "Parser.md:0:9 It reads <yaks>.");
    settled(ix);
    check("all of it", ix.status(), "4 notes");
}

static void test_lost() {
    if (FILE* f = std::fopen(db_path.c_str(), "r+b")) {
        for (int k = 0; k < 4096; ++k) std::fputc('z', f);
        std::fclose(f);
    }
    std::filesystem::remove(db_path + "-wal");
    std::filesystem::remove(db_path + "-shm");
    NotesIndex ix(dir, cache, {});
    settled(ix);
    check("damaged between runs: made again", ix.status() + ", " + asked(ix, "yaks"), "4 notes, Parser.md:0:9 It reads <yaks>.");
}

int main() {
    top = scratch_name("blit-notesdb-XXXXXX");
    if (!::mkdtemp(top.data())) return 1;
    dir = top + "/My Notes";
    cache = top + "/cache";
    db_path = notes_db_path(cache, dir);
    check("where it is kept", db_path.substr(0, db_path.size() - 22), top + "/cache/notes/My_Notes-");
    notes_made();
    test_kept();
    test_pdf_links();
    test_found();
    test_changes();
    test_linked();
    test_records();
    test_folders();
    test_watched();
    test_lost();
    std::filesystem::remove_all(top);
    if (failed == 0) std::printf("notesdb ok\n");
    return failed ? 1 : 0;
}
