// What is wrong in a folder of notes (src/editor/notehealth.hpp): links to
// notes, headings and files that are not there, with the nearest that is;
// notes nothing links to; pictures no note shows; tags that are nearly the
// same; notes with nothing in them; each fix as the text it leaves; the
// list; and 10,000 notes checked in time.
#include "notehealth.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "notesall.hpp"
#include "scratch.hpp"
#include "slowdown.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
}

std::string top, dir;

void put(const std::string& rel, const std::string& text) {
    const std::string path = dir + "/" + rel;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
bool read(const std::string& rel, std::string* text) {
    std::ifstream in(dir + "/" + rel, std::ios::binary);
    if (!in) return false;
    std::ostringstream s;
    s << in.rdbuf();
    *text = s.str();
    return true;
}

// The folder emptied, for the next test.
void fresh(const char* name) {
    dir = top + "/" + name;
    std::filesystem::create_directories(dir);
}

// (`several`: these folders, and not `dir` alone.)
NoteHealth health(const std::map<std::string, std::string>& open = {}, const NoteFolders& several = {}) {
    const NoteFolders folders = several.size() ? several : NoteFolders(dir);
    std::vector<std::unique_ptr<NotesDb>> dbs;
    std::vector<NotesDb*> of;
    for (const NoteFolder& f : folders.all()) {
        std::string why;
        NotesDb::Look look;
        of.push_back(dbs.emplace_back(NotesDb::open(f.path, f.path + ".db", &why)).get());
        if (of.back() && of.back()->scan(&look)) continue;
        check("the index", why + look.why, "");
        return {};
    }
    NotesAll all(folders, of);
    NoteDisk disk;
    disk.there = note_file_there;
    disk.picture = [](std::string_view p) { return p.ends_with(".png") || p.ends_with(".PNG") || p.ends_with(".svg"); };
    return note_health(all, open, note_other_files(folders), "2026-12-24", disk);
}

std::string how(const NoteFix& f) {
    static constexpr const char* kHow[] = {"aim", "heading", "text", "make", "mention", "link in", "delete", "unlink", "tag"};
    return kHow[f.how] + (f.to.empty() ? std::string() : ":" + f.to);
}
// The problems of a kind, "path:line what (why) fix, fix" a line each.
std::string said(const NoteHealth& h, NoteProblem::Kind kind) {
    std::string out;
    for (const NoteProblem& p : h.problems) {
        if (p.kind != kind) continue;
        out += (out.empty() ? "" : "; ") + p.path + ":" + std::to_string(p.line + 1) + (p.what.empty() || p.what + ".md" == p.path || p.what == p.path ? "" : " " + p.what) + (p.why.empty() ? "" : " (" + p.why + ")");
        for (const NoteFix& f : p.fixes) out += (&f == p.fixes.data() ? " " : ", ") + how(f);
    }
    return out.empty() ? "none" : out;
}

// The problem that says `what` put right in its way `fix`.
NoteFixes fixed(const NoteHealth& h, const std::vector<std::pair<std::string, u32>>& which, const std::string& link_in = {}) {
    static std::vector<NoteProblem> some;
    some.clear();
    for (const auto& [what, fix] : which) {
        const auto it = std::ranges::find_if(h.problems, [&, &w = what](const NoteProblem& p) { return p.what == w; });
        if (it == h.problems.end()) {
            check("a problem " + what, "none", "there");
            continue;
        }
        some.push_back(*it);
        some.back().fix = fix;
    }
    std::vector<const NoteProblem*> of;
    for (const NoteProblem& p : some) of.push_back(&p);
    return note_health_fixes(h, of, link_in, read);
}
// What the fixes leave of each note.
std::string left(const NoteFixes& f) {
    std::string out;
    for (const auto& [path, edits] : f.edits) {
        std::string text, now;
        read(path, &text);
        size_t at = 0;
        for (const NoteLinkEdit& e : edits) now += text.substr(at, e.from - at) + e.text, at = e.to;
        out += path + "=" + now + text.substr(at) + ";";
    }
    for (const std::string& m : f.make) out += "+" + m + ";";
    for (const std::string& r : f.remove) out += "-" + r + ";";
    return out;
}

void test_links() {
    fresh("links");
    put("Compilers.md", "# Compilers\n\n## Parse trees\n\nSee [[Groups]], [[Gruops]], [[compilers#Parse trees]] and [the web](https://example.com/x.md).\n");
    put("math/Groups.md", "Of [[Compilers#Parse tree|trees]], [[Compilers#Lexing]] and [here](#order).\n\n# Order\n\n[[#Oder]] [x](../Compilers.md#parse-tree)\n");
    put("a.md", "[[Nobody here|them]] ![[Nobody here]] [old](old/Groups.md) [up](gone.md) `[[code]]`\n\n[[Nobody here|again]]\n\n[ref]: gone2.md\n");
    put("b.md", "[[week 1]] [[week 3]] ![[plot.png]] ![p](files/Plot2.png) ![[missing.png|480]] [c](../out/main.cpp#L3) [d](/no/such/file.cpp#L3)\n");
    put("week 1.md", "x [[a]] [[b]]\n");
    put("week 2.md", "x [[week 1]]\n");
    put("attachments/plot.png", "p");
    put("pics/plot2.png", "p");
    put("templates/daily.md", "# {{title}}\n\n[[{{date}}]] #compilerz\n");
    std::filesystem::create_directories(top + "/out");
    std::ofstream(top + "/out/main.cpp") << "int main() {}\n";
    const NoteHealth h = health();
    check("links that go nowhere, and what each could be", said(h, NoteProblem::kLink),
          "Compilers.md:5 [[Gruops]] (no such note) aim:math/Groups.md, text, make:Gruops.md; "
          "a.md:1 [[Nobody here|them]] (no such note) text, make:Nobody here.md; "
          "a.md:1 ![[Nobody here]] (no such note) text, make:Nobody here.md; "
          "a.md:1 [old](old/Groups.md) (no such note) aim:math/Groups.md, text, make:old/Groups.md; "
          "a.md:1 [up](gone.md) (no such note) text, make:gone.md; "
          "a.md:5 [ref](gone2.md) (no such note) text, make:gone2.md; "
          "b.md:1 [[week 3]] (no such note) text, make:week 3.md; "
          "b.md:1 ![p](files/Plot2.png) (no such file) aim:pics/plot2.png, text; "
          "b.md:1 ![[missing.png|480]] (no such file) text; "
          "b.md:1 [d](/no/such/file.cpp#L3) (no such file) text; "
          "math/Groups.md:1 [[Compilers#Parse tree|trees]] (no such heading in Compilers) heading:Parse trees, heading, text; "
          "math/Groups.md:1 [[Compilers#Lexing]] (no such heading in Compilers) heading, text; "
          "math/Groups.md:5 [[#Oder]] (no such heading here) text; "
          "math/Groups.md:5 [x](../Compilers.md#parse-tree) (no such heading in Compilers) heading:parse-trees, heading, text");
    check("a picture a fix would show is not one to delete", said(h, NoteProblem::kPicture), "none");
    check("aimed at the nearest", left(fixed(h, {{"[[Gruops]]", 0}})), "Compilers.md=# Compilers\n\n## Parse trees\n\nSee [[Groups]], [[Groups]], [[compilers#Parse trees]] and [the web](https://example.com/x.md).\n;");
    check("the links alike, each its own text; the embed is another", left(fixed(h, {{"[[Nobody here|them]]", 0}, {"[old](old/Groups.md)", 0}, {"[up](gone.md)", 0}})),
          "a.md=them ![[Nobody here]] [old](math/Groups.md) up `[[code]]`\n\nagain\n\n[ref]: gone2.md\n;");
    const NoteFixes ref = fixed(h, {{"[ref](gone2.md)", 0}});
    check("what a label stands for is not text", left(ref) + std::to_string(ref.passed), "1");
    check("notes made, one of each", left(fixed(h, {{"[[Nobody here|them]]", 1}, {"![[Nobody here]]", 1}})), "+Nobody here.md;");
    check("a file by its path, an embed taken out", left(fixed(h, {{"![p](files/Plot2.png)", 0}, {"![[missing.png|480]]", 0}})),
          "b.md=[[week 1]] [[week 3]] ![[plot.png]] ![p](pics/plot2.png)  [c](../out/main.cpp#L3) [d](/no/such/file.cpp#L3)\n;");
    check("headings", left(fixed(h, {{"[[Compilers#Parse tree|trees]]", 0}, {"[[Compilers#Lexing]]", 0}, {"[[#Oder]]", 0}, {"[x](../Compilers.md#parse-tree)", 0}})),
          "math/Groups.md=Of [[Compilers#Parse trees|trees]], [[Compilers]] and [here](#order).\n\n# Order\n\nOder [x](../Compilers.md#parse-trees)\n;");
}

void test_orphans_and_empty() {
    fresh("orphans");
    put("Index.md", "[[Rings]] [[Hollow]] and ![[Hollow]]\n");
    put("Rings.md", "A ring is a group, as Galois fields are.\n");
    put("Galois.md", "He died young. [[Galois]]\n");
    put("Alone.md", "Nobody says so.\n");
    put("C# basics.md", "Of the language.\n");
    put("Hollow.md", "---\ntags: [x]\n---\n# Hollow\n\n- [ ] \n");
    put("Nothing.md", "");
    put("Kept.md", "---\nsource: https://example.com\n---\n# Kept\n");
    put("Two.md", "# One\n# Two\n");
    put("daily/2026-12-23.md", "# 2026-12-23\n");
    put("daily/2026-12-24.md", "# 2026-12-24\n");
    put("daily/2026-12-22.md", "Written.\n");
    put("templates/note.md", "# {{title}}\n");
    put("Inbox.md", "- a\n");
    put(".hidden/x.md", "");
    const NoteHealth h = health();
    check("notes nothing links to", said(h, NoteProblem::kOrphan),
          "Alone.md:1 link in, delete; C# basics.md:1 link in, delete; Galois.md:1 mention:Rings.md, link in, delete; Kept.md:1 link in, delete; Two.md:1 link in, delete");
    check("empty ones", said(h, NoteProblem::kEmpty), "Hollow.md:1 (linked to in 1 note) unlink, delete; Nothing.md:1 delete; daily/2026-12-23.md:1 delete");
    check("linked where it is named", left(fixed(h, {{"Galois", 0}})), "Rings.md=A ring is a group, as [[Galois]] fields are.\n;");
    check("all linked in one note", left(fixed(h, {{"Alone", 0}, {"C# basics", 0}, {"Galois", 1}}, "Inbox.md")), "Inbox.md=- a\n- [[Alone]]\n- [C# basics](C%23%20basics.md)\n- [[Galois]]\n;");
    check("a list of its own after text", left(fixed(h, {{"Alone", 0}}, "Rings.md")), "Rings.md=A ring is a group, as Galois fields are.\n\n- [[Alone]]\n;");
    check("in a note with nothing in it", left(fixed(h, {{"Alone", 0}}, "Nothing.md")), "Nothing.md=- [[Alone]]\n;");
    check("deleted with its links", left(fixed(h, {{"Hollow", 0}})), "Index.md=[[Rings]] Hollow and \n;-Hollow.md;");
    check("deleted alone", left(fixed(h, {{"Hollow", 1}, {"Nothing", 0}})), "-Hollow.md;-Nothing.md;");
    check("a note that goes is not changed too", left(fixed(h, {{"Galois", 0}, {"Alone", 1}}, "Alone.md")), "Rings.md=A ring is a group, as [[Galois]] fields are.\n;-Alone.md;");

    // As the tabs have them, not saved yet.
    const NoteHealth o = health({{"Hollow.md", "Something now, on [[Alone]].\n"}, {"Alone.md", ""}});
    check("open: no longer empty; now empty", said(o, NoteProblem::kEmpty), "Alone.md:1 (linked to in 1 note) unlink, delete; Nothing.md:1 delete; daily/2026-12-23.md:1 delete");
}

void test_pictures() {
    fresh("pictures");
    put("a.md", "![[one.png]] ![two](attachments/two%20b.png) <img src=\"pics/three.png\" width=3>\n\n`four.png`, **nine.png** and see five of six.png.\n");
    for (const char* p : {"attachments/one.png", "attachments/two b.png", "pics/three.png", "four.png", "nine.png", "deep/six.png", "seven.png", "deep/eight.svg", "attachments/results/a.png", "deep/notes.pdf", "other/one.png"}) put(p, "p");
    const NoteHealth h = health();
    // (attachments/one.png is the one shown.)
    check("those no note shows, nor names", said(h, NoteProblem::kPicture), "deep/eight.svg:1 delete; other/one.png:1 delete; seven.png:1 delete");
    check("deleted", left(fixed(h, {{"seven.png", 0}})), "-seven.png;");
    check("one in a note not saved yet is used", said(health({{"a.md", "![[seven.png]]"}}), NoteProblem::kPicture).find("seven.png") == std::string::npos ? "used" : "not", "used");
}

void test_tags() {
    const struct { const char *a, *b; bool near; } cases[] = {
        {"compiler", "compilers", true},  {"machine-learning", "machine_learning", true}, {"MachineLearning", "machine-learning", true}, {"category", "categories", true},
        {"class", "classes", true},       {"algorithms", "algorihtms", true},             {"week1", "week2", false},                     {"cop4020", "cop4021", false},
        {"math", "maths", true},          {"math", "path", false},                        {"lexer", "boxer", false},                     {"bus", "bu", false},
        {"parser", "parsing", false},     {"rust", "rest", false},                        {"analysis", "analyses", true},                {"week 1-2", "week 12", false}};
    for (const auto& c : cases) check(std::string(c.a) + " and " + c.b, note_near(c.a, c.b) ? "near" : "not", c.near ? "near" : "not");
    const auto sets = [](const std::map<std::string, u32>& tags) {
        std::string out;
        for (const std::vector<std::string>& s : note_near_tags(tags)) {
            for (const std::string& t : s) out += t + " ";
            out += "| ";
        }
        return out;
    };
    check("sets", sets({{"compiler", 2}, {"compilers", 5}, {"compilres", 1}, {"math", 9}}), "compilers compiler compilres | ");
    check("nested in near ones: once", sets({{"compiler/llvm", 2}, {"compilers/llvm", 5}, {"compilers/gcc", 1}}), "compilers compiler | ");
    check("nested in different ones: not", sets({{"math/groups", 2}, {"chem/group", 5}}), "");
    check("flat and nested", sets({{"cs-pl", 2}, {"cs/pl", 5}}), "cs/pl cs-pl | ");

    fresh("tags");
    put("a.md", "---\ntags: [Compiler, \"compilers\"]\n---\nOn #compiler/llvm and #compilers-other. `#compiler`\n");
    put("b.md", "#Compilers here\n");
    put("c.md", "#compilers there [[a]] [[b]]\n");
    const NoteHealth h = health();
    check("found", said(h, NoteProblem::kTag), "a.md:2 #compilers 3, #Compiler 1 tag:compilers, tag:Compiler");
    check("the rare one made the other, and those nested in it", left(fixed(h, {{"#compilers 3, #Compiler 1", 0}})), "a.md=---\ntags: [compilers, \"compilers\"]\n---\nOn #compilers/llvm and #compilers-other. `#compiler`\n;");
    check("or the other way", left(fixed(h, {{"#compilers 3, #Compiler 1", 1}})), "a.md=---\ntags: [Compiler, \"Compiler\"]\n---\nOn #compiler/llvm and #compilers-other. `#compiler`\n;b.md=#Compiler here\n;c.md=#Compiler there [[a]] [[b]]\n;");
}

void test_page() {
    fresh("page");
    put("A.md", "[[B]] [[Groops]]\n");
    put("B.md", "[[A]] #compiler #compilers\n");
    put("Groups.md", "[[A]]\n");
    NoteHealth h = health();
    h.problems[0].on = true;
    const NoteHealthPage p = note_health_page(h);
    check("the list", p.text,
          "3 problems in 3 notes, 1 ticked\n"
          "x: tick   a: all of its kind   c: another fix\n"
          "f: show the fixes, then make them   Enter: go there\n"
          "] [: next kind, previous   r: check again\n"
          "\n"
          "Broken links  1\n"
          "  [x] A:1  [[Groops]]  no such note  \xE2\x86\x92 link to Groups  (1 of 3)\n"
          "\n"
          "Notes nothing links to  1\n"
          "  [ ] Groups  \xE2\x86\x92 link it from a note you choose  (1 of 2)\n"
          "\n"
          "Nearly the same tags  1\n"
          "  [ ] #compiler 1, #compilers 1  \xE2\x86\x92 all #compiler  (1 of 2)");
    check("a row for each line", std::to_string(p.rows.size()), std::to_string(std::ranges::count(p.text, '\n') + 1));
    check("the row of the first problem", std::to_string(p.rows[6].problem) + " " + std::to_string(p.rows[5].problem) + " " + std::to_string(p.rows[5].kind), "0 -1 0");
    h.problems.clear();
    check("nothing wrong", note_health_page(h).text, "Nothing wrong in 3 notes\nr: check again");
}

// Two folders, checked as one: each problem named with its folder, and what
// one may not link to is told of, not offered, and neither fixed nor lost.
void test_folders() {
    fresh("two/home");
    put("Diary.md", "[[Papers:Groups]] [[Papers:Gruops]] [[Papers:Missing note]] ![[Papers:plot.png]] ![](../papers/used.png)\n#compilers\n");
    put("Rings.md", "Of the rings.\n");
    put("alone.png", "p");
    const std::string home = dir, shared = top + "/two/papers";
    fresh("two/papers");
    put("Groups.md", "[[Lemma]] [[Dairy]] [[Notes:Diary]] [[Notes:Nowhere]] [d](../home/Diary.md)\n#compiler\n");
    put("Lemma.md", "A lemma. Rings too.\n");
    put("Loose.md", "Nobody names it.\n");
    put("daily/2026-12-01.md", "Written.\n");
    for (const char* p : {"plot.png", "used.png", "spare.png", "attachments/results/a.png"}) put(p, "p");
    const auto folders = [&](bool links) { return NoteFolders(std::vector<NoteFolder>{{home, "Notes", true, true, false, {}}, {shared, "Papers", false, links, true, {}}}); };
    const NoteHealth h = health({}, folders(false));
    check("each in its folder, one shut out told of", said(h, NoteProblem::kLink),
          "Diary.md:1 [[Papers:Gruops]] (no such note) aim:Papers:Groups.md, text, make:Papers:Gruops.md; "
          "Diary.md:1 [[Papers:Missing note]] (no such note) text, make:Papers:Missing note.md; "
          "Papers:Groups.md:1 [[Dairy]] (no such note) text, make:Papers:Dairy.md; "
          "Papers:Groups.md:1 [[Notes:Diary]] (Papers may not link to Notes); "
          "Papers:Groups.md:1 [[Notes:Nowhere]] (Papers may not link to Notes); "
          "Papers:Groups.md:1 [d](../home/Diary.md) (Papers may not link to Notes)");
    check("notes nothing may link to", said(h, NoteProblem::kOrphan), "Diary.md:1 Notes:Diary link in, delete; Papers:Loose.md:1 link in, delete; Rings.md:1 Notes:Rings link in, delete");
    check("pictures", said(h, NoteProblem::kPicture), "Papers:spare.png:1 delete; alone.png:1 Notes:alone.png delete");
    check("tags of them all", said(h, NoteProblem::kTag).contains("#compiler 1") ? "one set" : "none", "one set");
    const auto edits = [&](const NoteHealth& of, const NoteFixes& f) {
        std::string out;
        for (const auto& [path, e] : f.edits)
            for (const NoteLinkEdit& x : e) out += of.names.folders().shown(path) + "<" + x.text + ">;";
        return out;
    };
    const auto fix = [&](const NoteHealth& of, const char* what, u32 which, const std::string& in = {}) {
        const auto it = std::ranges::find(of.problems, what, &NoteProblem::what);
        if (it == of.problems.end()) return std::string("no such problem");
        NoteProblem p = *it;
        p.fix = which;
        return edits(of, note_health_fixes(of, {&p}, in, [&](const std::string& path, std::string* text) {
                         std::ifstream f(of.names.folders().whole(path), std::ios::binary);
                         std::ostringstream s;
                         s << f.rdbuf();
                         return *text = s.str(), true;
                     }));
    };
    check("aimed, with its folder", fix(h, "[[Papers:Gruops]]", 0), "Notes:Diary<Papers:Groups>;");
    check("linked from a note that may", fix(h, "Papers:Loose", 0, "Diary.md"), "Notes:Diary<\n- [[Papers:Loose]]\n>;");
    check("not from one that may not", fix(h, "Notes:Rings", 0, "Papers:Lemma.md"), "");
    check("the list says whose", note_health_page(h).text.contains("Papers:Groups:1") && note_health_page(h).text.contains("link to Papers:Groups") ? "yes" : note_health_page(h).text, "yes");
    const NoteHealth l = health({}, folders(true));
    check("let: only what is not there", said(l, NoteProblem::kLink),
          "Diary.md:1 [[Papers:Gruops]] (no such note) aim:Papers:Groups.md, text, make:Papers:Gruops.md; "
          "Diary.md:1 [[Papers:Missing note]] (no such note) text, make:Papers:Missing note.md; "
          "Papers:Groups.md:1 [[Dairy]] (no such note) text, make:Papers:Dairy.md; "
          "Papers:Groups.md:1 [[Notes:Nowhere]] (no such note) text, make:Nowhere.md");
    check("let: linked where it is named", said(l, NoteProblem::kOrphan), "Papers:Loose.md:1 link in, delete; Rings.md:1 Notes:Rings mention:Papers:Lemma.md, link in, delete");
    check("with its folder there", fix(l, "Notes:Rings", 0), "Papers:Lemma<[[Notes:Rings|Rings]]>;");
}

// 10,000 notes, with some of everything: under 5 seconds with the index
// there, the files looked at and all.
void test_many() {
    fresh("many");
    constexpr int kNotes = 10'000;
    std::string filler;
    for (int k = 0; k < 400; ++k) filler += "word" + std::to_string(k % 97) + (k % 12 == 11 ? "\n" : " ");
    for (int k = 0; k < kNotes; ++k) {
        std::string t = "# Note " + std::to_string(k) + "\n\n" + (k % 50 ? filler : "");
        if (k % 50) t += "[[note " + std::to_string(k * 7 % (kNotes / 2)) + "]] [[note " + std::to_string(k / 2) + "#Nowhere]] #topic" + std::string(1, static_cast<char>('a' + k % 26)) + "word" + (k % 3 ? "" : "s") + "\n";
        if (k % 20 == 1) t += "[[missing thing " + std::to_string(k) + "]] ![[picture " + std::to_string(k) + ".png]]\n";
        put("topic " + std::to_string(k / 100) + "/note " + std::to_string(k) + ".md", t);
        if (k % 10 == 1) put("attachments/picture " + std::to_string(k) + ".png", "p");
    }
    (void)health();  // (the index made)
    const u64 t0 = now_ns();
    const NoteHealth h = health();
    const double ms = static_cast<double>(now_ns() - t0) * 1e-6;
    std::printf("%d notes checked in %.0f ms: %zu problems\n", kNotes, ms, h.problems.size());
    check("all kinds found", said(h, NoteProblem::kPicture) != "none" && said(h, NoteProblem::kEmpty) != "none" && said(h, NoteProblem::kTag) != "none" && said(h, NoteProblem::kOrphan) != "none" ? "yes" : "no", "yes");
    if (ms > 5000 * kSlowdown) check("in time", std::to_string(ms) + " ms", "under " + std::to_string(5000 * kSlowdown) + " ms");
}

}  // namespace

int main() {
    top = scratch_name("notehealth-XXXXXX");
    if (!::mkdtemp(top.data())) return std::printf("no folder to test in\n"), 1;
    test_links();
    test_orphans_and_empty();
    test_pictures();
    test_tags();
    test_page();
    test_folders();
    test_many();
    std::filesystem::remove_all(top);
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("ok\n");
}
