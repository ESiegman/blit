// Links between notes (src/editor/notelinks.hpp): the note a [[link]] or a
// Markdown link names, a name being typed and what completes it (of 10,000
// notes, in under a frame), headings gone to, mentions with no link, the
// edits that keep every link right when notes and folders move, and the
// rows of the Links and Tags tabs.
#include "notelinks.hpp"

#include <algorithm>
#include <cstdio>
#include <set>
#include <string>

#include "notesdb.hpp"
#include "slowdown.hpp"

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
}

NoteInfo note(std::string path, std::vector<std::string> aliases = {}, i64 modified = 0) {
    NoteInfo n;
    n.path = std::move(path);
    n.aliases = std::move(aliases);
    n.modified = modified;
    return n;
}

const std::vector<NoteInfo> kNotes = {note("Compilers.md", {"COP 4020", "PL"}, 5), note("Groups.md", {}, 1), note("classes/Parsing.md", {}, 9), note("math/Groups.md", {"Lagrange"}, 3),
                                      note("math/Rings.md", {}, 2),                note("old/C# basics.md"), note("old/a/Rings.md")};

// Where the first link of `text`, in the note `in`, goes.
std::string goes(const NoteNames& names, const std::string& text, const std::string& in) {
    const Note n = note_read(text);
    if (n.links.empty()) return "no link";
    const i32 i = names.find(n.links[0], in);
    return i < 0 ? "none" : names.notes()[static_cast<u32>(i)].path;
}

void test_names() {
    const NoteNames names(kNotes, "/n");
    const struct { const char *text, *in, *want; } cases[] = {
        {"[[Compilers]]", "math/Rings.md", "Compilers.md"},
        {"[[compilers#Parsing|x]]", "a.md", "Compilers.md"},
        {"[[Compilers.md]]", "a.md", "Compilers.md"},
        {"[[cop 4020]]", "a.md", "Compilers.md"},
        {"[[Groups]]", "math/Rings.md", "Groups.md"},  // (its path is just that)
        {"[[math/Groups]]", "a.md", "math/Groups.md"},
        {"[[a/Rings]]", "a.md", "old/a/Rings.md"},  // (the end of its path)
        {"[[Rings]]", "a.md", "math/Rings.md"},     // (the nearest the top)
        {"[[Rings]]", "old/a/x.md", "old/a/Rings.md"},  // (the one beside it)
        {"[[Nobody]]", "a.md", "none"},
        {"[[#Parsing]]", "math/Rings.md", "math/Rings.md"},
        {"[x](Groups.md)", "math/Rings.md", "math/Groups.md"},
        {"[x](../Groups.md)", "math/Rings.md", "Groups.md"},
        {"[x](../../Groups.md)", "math/Rings.md", "none"},
        {"[x](classes/Parsing.md#Trees)", "math/Rings.md", "classes/Parsing.md"},  // (from the top, where there is none beside it)
        {"[x](old/C%23%20basics.md)", "a.md", "old/C# basics.md"},
        {"[x](<old/C%23 basics.md>)", "a.md", "old/C# basics.md"},
        {"[x](/n/math/Rings.md)", "a.md", "math/Rings.md"},
        {"[x](/elsewhere/math/Rings.md)", "a.md", "none"},
        {"[x](https://a.b/Groups.md)", "a.md", "none"},
        {"![[tree.png]]", "a.md", "none"},
    };
    for (const auto& c : cases) check(std::string(c.text) + " in " + c.in, goes(names, c.text, c.in), c.want);
    const auto to = [&](const char* path, const char* in, const char* shown, bool table = false) { return names.link_to(static_cast<u32>(names.at(path)), in, shown, table); };
    check("a link to one", to("Compilers.md", "a.md", ""), "[[Compilers]]");
    check("as it is written", to("Compilers.md", "a.md", "compilers"), "[[compilers]]");
    check("by another name", to("Compilers.md", "a.md", "COP 4020"), "[[Compilers|COP 4020]]");
    check("in a table", to("Compilers.md", "a.md", "PL", true), "[[Compilers\\|PL]]");
    check("two of a name: by path", to("math/Groups.md", "a.md", ""), "[[math/Groups]]");
    check("one no [[ ]] can say", to("old/C# basics.md", "math/Rings.md", ""), "[C# basics](../old/C%23%20basics.md)");
}

std::string typing(const std::string& line) {  // (^ the cursor)
    const size_t at = line.find('^');
    std::string l = line;
    l.erase(at, 1);
    NoteTyping t;
    if (!note_typing(l, at, &t)) return "no";
    return l.substr(t.from, at - t.from) + "," + l.substr(at, t.tail) + (t.part ? " of " + l.substr(t.name, t.name_to - t.name) : "") + (t.more ? " more" : "");
}

void test_typed() {
    check("just opened", typing("see [[^"), ",");
    check("a name begun", typing("see [[Comp^"), "Comp,");
    check("its ]] there", typing("see [[Comp^]] and"), "Comp,]]");
    check("inside one", typing("see [[Comp^ilers]] and"), "Comp,ilers]]");
    check("its text", typing("[[Compilers|the ^]]"), "no");
    check("its heading", typing("[[Compilers#P^]]"), "P,]] of Compilers");
    check("just after the #", typing("see [[Papers:Groups#^"), ", of Papers:Groups");
    check("a heading of this note", typing("[[#Par^"), "Par, of ");
    check("one in another: the last", typing("![[Compilers#Parsing#Tr^ees#x]]"), "Tr,ees#x]] of Compilers");
    check("its heading, a text after it", typing("[[Compilers#P^ars|the class]]"), "P,ars of Compilers more");
    check("in a table", typing("| [[Compilers#P^ars\\|the class]] |"), "P,ars of Compilers more");
    check("a text no ]] ends", typing("| [[Compilers#P^ | b |"), "P, of Compilers");
    check("its text, after a heading", typing("[[Compilers#P|the ^]]"), "no");
    check("after it", typing("[[Compilers]] ^"), "no");
    check("another line's end, no ]]", typing("[[Comp^ and more"), "Comp,");
    check("escaped", typing("\\[[Comp^"), "no");
    check("in code", typing("`a[[^"), "no");
    check("one [", typing("[Comp^"), "no");

    const NoteNames names(kNotes, "/n");
    const auto listed = [&](const char* typed, size_t most = 10) {
        std::string out;
        for (const u32 i : note_complete(names, typed, most)) out += (out.empty() ? "" : ", ") + names.names()[i].text;
        return out;
    };
    check("nothing typed: the last changed", listed("", 3), "Parsing, Compilers, Groups");
    check("the start of a name first", listed("r"), "Rings, Rings, Groups, Groups, Parsing, Lagrange, Compilers");
    check("a word in one", listed("40"), "COP 4020");
    check("with a space", listed("cop 4"), "COP 4020");
    check("letters in order", listed("cmpl"), "Compilers");
    check("none", listed("zzz"), "");
}

void test_quick() {
    std::vector<NoteInfo> many;
    for (int i = 0; i < 10'000; ++i) many.push_back(note("topic " + std::to_string(i / 100) + "/A note on subject " + std::to_string(i) + ".md", {"alias " + std::to_string(i)}, i));
    const NoteNames names(many, "/n");
    double worst = 0;
    for (const char* typed : {"", "a", "note on", "subject 77", "sbj9", "alias 5", "no such thing"}) {
        double best = 1e30;
        for (int k = 0; k < 5; ++k) {
            const u64 t0 = now_ns();
            (void)note_complete(names, typed, 100);
            best = std::min(best, static_cast<double>(now_ns() - t0) * 1e-6);
        }
        worst = std::max(worst, best);
    }
    std::printf("completing among 10,000 notes: %.2f ms at most\n", worst);
    check("a name of 10,000 notes', within a frame (16 ms)", worst < 16 * kSlowdown ? "yes" : std::to_string(worst), "yes");
}

void test_headings() {
    const Note n = note_read("# Top\n\n## Parse trees\n\ntext\n\n### What is C++?\n");
    check("by its text", std::to_string(note_heading_line(n, "parse trees")), "2");
    check("one in another", std::to_string(note_heading_line(n, "Top#Parse trees")), "2");
    check("as an anchor", std::to_string(note_heading_line(n, "parse-trees")), "2");
    check("with signs in it", std::to_string(note_heading_line(n, "what-is-c")), "6");
    check("none", std::to_string(note_heading_line(n, "Rings")), "-1");
    const std::string text = "a [[B]] and [![p](q.png)](C.md)";
    const Note l = note_read(text);
    const auto at = [&](const char* where) {
        const NoteLink* k = note_link_at(l, text.find(where));
        return k ? k->target : std::string("none");
    };
    check("the link under the cursor", at("[[B") + " " + at("]] and") + " " + at(" and") + " " + at("q.png") + " " + at("C.md"), "B B none q.png C.md");
}

void test_blocks() {
    const Note n = note_read("# Top\n\nA rate of 16. ^rate\n\n- The first item of it\n\nx ^the-first-item-of-it\n");
    check("a block", std::to_string(note_heading_line(n, "^rate")) + std::to_string(note_heading_line(n, "^Rate")) + std::to_string(note_heading_line(n, "%5Erate")) + std::to_string(note_heading_line(n, "^rat")), "222-1");
    check("a name for one", note_block_name(n, "16 baud, a **Bit** long"), "baud-a-bit-long");
    check("one that is taken", note_block_name(n, "The first item of it, which is long"), "the-first-item-of-it-2");
    check("one with no words", note_block_name(n, "\xE2\x88\x91 12"), "block");
}

// What is offered after a # and after a ^ in it, each as its link says it.
void test_parts() {
    const std::string text = "# Top\n\n## Parse trees\n\nA rate of 16. ^rate\n\n## Is a[i] | b?\n\n## parse trees\n\n### C# and Go\n\n## Timing ^when\n\n- An item, *first* ^item-1\n\n## [|]\n\nx ^rate\n";
    const Note n = note_read(text);
    const std::vector<NotePart> parts = note_parts(n);
    const auto listed = [&](const char* typed, bool block, size_t most = 10) {
        std::string out;
        for (const u32 i : note_complete_part(parts, typed, block, most)) out += (out.empty() ? "" : ", ") + parts[i].said;
        return out;
    };
    check("every heading a link can go to, in order", listed("", false), "Top, Parse trees, is-ai--b, c-and-go, Timing");
    check("every block", listed("", true), "^rate, ^when, ^item-1");
    check("so many", listed("", false, 2), "Top, Parse trees");
    check("the start of one first, then of a word, then the rest", listed("t", false), "Top, Timing, Parse trees");
    check("of its words", listed("tre", false) + "; " + listed("pstr", false) + "; " + listed("go", false), "Parse trees; Parse trees; c-and-go");
    check("a block by its name, or what it says", listed("ITEM", true) + "; " + listed("rate", true) + "; " + listed("first", true), "^item-1; ^rate; ^item-1");
    check("none", listed("zzz", false) + listed("zzz", true), "");
    std::string lost;
    for (const NotePart& p : parts)
        if (note_heading_line(n, p.said) != static_cast<i64>(p.line)) lost += p.said + ";";
    check("each goes where it is", lost, "");
    check("put in a link", note_link_part("Compilers", "Parsing") + " " + note_link_part("Compilers|COP 4020", "^rate"), "Compilers#Parsing Compilers#^rate|COP 4020");
}

// Lines of a note with a mention, each made a link.
void test_mentions_linked() {
    const NoteNames names(kNotes, "/n");
    const std::string text = "On compilers, and COP 4020.\n\n| compilers | x |\n\nCompilers\n";
    const auto linked = [&](const std::vector<NoteMentionRow>& rows, size_t* gone) {
        std::string out = text;
        const std::vector<NoteLinkEdit> edits = note_mention_edits(text, rows, names, static_cast<u32>(names.at("Compilers.md")), "Inbox.md", gone);
        for (auto e = edits.rbegin(); e != edits.rend(); ++e) out.replace(e->from, e->to - e->from, e->text);
        return out;
    };
    size_t gone = 0;
    check("all of each line's", linked({{4, 0, "Compilers"}, {0, 3, "compilers"}, {2, 2, "compilers"}}, &gone), "On [[compilers]], and [[Compilers|COP 4020]].\n\n| [[compilers]] | x |\n\n[[Compilers]]\n");
    check("none gone", std::to_string(gone), "0");
    check("those not there now left out", linked({{0, 3, "compilers"}, {1, 0, "compilers"}, {4, 0, "COP 4020"}, {99, 0, "Compilers"}}, &gone), "On [[compilers]], and [[Compilers|COP 4020]].\n\n| compilers | x |\n\nCompilers\n");
    check("and counted", std::to_string(gone), "3");
}

void test_mentions() {
    const auto said = [](const std::string& text) {
        std::string out;
        for (const NoteMention& m : note_mentions(text, {"Compilers", "COP 4020", "PL"})) out += (out.empty() ? "" : " | ") + std::to_string(m.line) + ":" + text.substr(m.from, m.to - m.from);
        return out;
    };
    check("in text, a heading and a list", said("# On compilers\n\nIn COP 4020, Compilers.\n- compilers\xE2\x80\x94yes\n"), "0:compilers | 2:COP 4020 | 2:Compilers | 3:compilers");
    check("a whole word only", said("decompilers compilers_x Compilers2 PL\n"), "");
    check("not where there is a link", said("[[Compilers]] [compilers](x.md) ![[a|Compilers]] [[x|COP 4020]]\n"), "");
    check("nor in code, math, comments, tags, the front matter",
          said("---\naliases: [compilers]\n---\n`compilers` $compilers$ #compilers <!-- compilers -->\n\n```compilers\ncompilers\n```\n\n<!--\ncompilers\n-->\n\n    compilers\n\ncompilers\n"), "15:compilers");
}

// The text of the note now at `now` once the moves are made.
std::string after_move(const std::vector<NoteInfo>& notes, const NoteMoves& moves, const std::string& now, std::string text) {
    const NoteMoved how = note_moved(notes, moves, "/n");
    const Note n = note_read(text);
    std::vector<NoteLinkEdit> edits = note_move_edits(text, n, now, how, {[](const std::string& p) { return p.ends_with(".png"); }});
    for (size_t k = edits.size(); k-- > 0;) text.replace(edits[k].from, edits[k].to - edits[k].from, edits[k].text);
    return text;
}

// What puts a file into a note, with these files there; and what a move of
// a note or a picture does to it.
void test_files() {
    const std::set<std::string> files = {"attachments/a.png", "math/b.png", "attachments/c.png", "math/c.png", "attachments/d [1].png", "math/Rings.md", "pdf/x (1).pdf"};
    const auto there = [&](const std::string& p) { return files.contains(p); };
    const auto put = [&](const char* path, const char* in, bool embed) { return note_file_link(path, in, embed, "/n", there); };
    check("a picture by its name", put("attachments/a.png", "math/Groups.md", true), "![[a.png]]");
    check("one beside the note", put("math/b.png", "math/Groups.md", true), "![[b.png]]");
    check("one the note's folder has another of", put("attachments/c.png", "math/Groups.md", true), "![[attachments/c.png]]");
    check("one in another folder", put("math/b.png", "Compilers.md", true), "![[math/b.png]]");
    check("a name [[ ]] cannot say", put("attachments/d [1].png", "math/Groups.md", true), "![d \\[1\\].png](../attachments/d%20[1].png)");
    check("a file as a link", put("pdf/x (1).pdf", "math/Groups.md", false), "[x (1).pdf](../pdf/x%20%281%29.pdf)");
    check("one outside", put("/home/me/y.pdf", "math/Groups.md", false), "[y.pdf](/home/me/y.pdf)");
    check("a note", put("math/Rings.md", "Compilers.md", false), "[[math/Rings]]");

    const auto moved = [&](NoteMoves moves, std::set<std::string> now, const std::string& in, std::string text) {
        const NoteMoved how = note_moved(kNotes, std::move(moves), "/n");
        const Note n = note_read(text);
        std::string wants;
        for (const NoteLink& l : n.links) wants += note_link_moved(l, in, how) ? "" : "-";
        std::vector<NoteLinkEdit> edits = note_move_edits(text, n, in, how, {[&](const std::string& p) { return now.contains(p); }});
        for (auto e = edits.rbegin(); e != edits.rend(); ++e) text.replace(e->from, e->to - e->from, e->text);
        return text + wants;
    };
    const NoteMoves note_goes = {{"math/Groups.md", "old/Groups.md"}};
    check("moved: a picture in attachments stays", moved(note_goes, {"attachments/a.png"}, "old/Groups.md", "![[a.png|40]]"), "![[a.png|40]]");
    check("moved: one that was beside it", moved(note_goes, {"math/b.png"}, "old/Groups.md", "![[b.png|40]] ![](b.png)"), "![[math/b.png|40]] ![](../math/b.png)");
    check("moved: another of that name where it is now", moved(note_goes, {"attachments/a.png", "old/a.png"}, "old/Groups.md", "![[a.png]]"), "![[attachments/a.png]]");
    check("the picture moved", moved({{"math/b.png", "old/b.png"}}, {"old/b.png"}, "math/Groups.md", "![[b.png]]"), "![[old/b.png]]");
    check("the picture renamed", moved({{"x/y/tree.png", "x/y/leaf.png"}}, {"x/y/leaf.png"}, "math/Groups.md", "![[tree.png]] ![[Rings]]"), "![[x/y/leaf.png]] ![[Rings]]-");
    check("their folder moved", moved({{"math", "algebra"}}, {"algebra/b.png"}, "algebra/Groups.md", "![[b.png]]"), "![[b.png]]");
}

void test_moved() {
    const NoteMoves renamed = {{"Compilers.md", "classes/PL one.md"}};
    check("every kind of link", after_move(kNotes, renamed, "math/Rings.md",
                                          "[[Compilers]] [[compilers#Parsing|the class]] ![[Compilers]] [[Compilers.md]] [[COP 4020]] [a](../Compilers.md#x) [b](<../Compilers.md>)\n\n[r]: ../Compilers.md\n\n`[[Compilers]]`\n"),
          "[[PL one]] [[PL one#Parsing|the class]] ![[PL one]] [[PL one.md]] [[COP 4020]] [a](../classes/PL%20one.md#x) [b](<../classes/PL one.md>)\n\n[r]: ../classes/PL%20one.md\n\n`[[Compilers]]`\n");
    check("a table's", after_move(kNotes, renamed, "Groups.md", "| [[Compilers\\|x]] |\n"), "| [[PL one\\|x]] |\n");
    check("one written with its path", after_move(kNotes, {{"math/Groups.md", "algebra/Sets.md"}}, "Compilers.md", "[[math/Groups]] [[Groups]] [[Lagrange]]"), "[[algebra/Sets]] [[Groups]] [[Lagrange]]");
    check("the moved note's own", after_move(kNotes, {{"math/Rings.md", "old/deep/Rings 2.md"}}, "old/deep/Rings 2.md", "[a](Groups.md) [b](../Compilers.md) ![p](pics/a.png) ![q](gone.jpg) [[Rings]] [[#x]] [w](https://a.b)"),
          "[a](../../math/Groups.md) [b](../../Compilers.md) ![p](../../math/pics/a.png) ![q](gone.jpg) [[Rings 2]] [[#x]] [w](https://a.b)");
    check("a folder of them", after_move(kNotes, {{"math", "algebra"}}, "Compilers.md", "[[math/Groups]] [[Rings]] [c](math/Rings.md) ![[math/p.png]]"), "[[algebra/Groups]] [[Rings]] [c](algebra/Rings.md) ![[algebra/p.png]]");
    check("in the folder, each other's", after_move(kNotes, {{"math", "algebra"}}, "algebra/Rings.md", "[c](Groups.md) [d](../Compilers.md)"), "[c](Groups.md) [d](../Compilers.md)");
    check("a name another has already: both kept apart", after_move(kNotes, {{"classes/Parsing.md", "Rings.md"}}, "Compilers.md", "[[Rings]] [[Parsing]]"), "[[math/Rings]] [[Rings]]");
    check("a name no [[ ]] can say", after_move(kNotes, {{"Compilers.md", "C# (2).md"}}, "math/Rings.md", "![[Compilers]] [[Compilers#Order|g]]"), "![C# (2)](../C%23%20%282%29.md) [g](../C%23%20%282%29.md#Order)");
    // (The index read before the move was seen, after it, or half way.)
    std::vector<NoteInfo> now = kNotes, both = kNotes;
    now[0].path = "classes/PL one.md";
    both.push_back(now[0]);
    check("as the index has it after", after_move(now, renamed, "Groups.md", "[[Compilers]]"), "[[PL one]]");
    check("and in between", after_move(both, renamed, "Groups.md", "[[Compilers]]"), "[[PL one]]");

    // 50 links, and none broken.
    std::string text;
    for (int i = 0; i < 50; ++i) text += "see [[Compilers" + std::string(i % 2 ? "|it" : "") + "]] and [[Nobody]]\n";
    const std::string made = after_move(kNotes, renamed, "Groups.md", text);
    const NoteNames names(now, "/n");
    int right = 0;
    for (const NoteLink& l : note_read(made).links)
        if (const i32 i = names.find(l, "Groups.md"); i >= 0) right += names.notes()[static_cast<u32>(i)].path == "classes/PL one.md";
    check("50 links", std::to_string(right), "50");
}

// Notes of three folders: Papers may not link out, Notes and Work may.
const NoteFolders kFolders(std::vector<NoteFolder>{{"/n", "Notes", true, true, false, {}}, {"/shared/Papers", "Papers", false, false, true, {}}, {"/w", "Work", false, true, true, {}}});
const std::vector<NoteInfo> kPlaces = {note("Groups.md", {}, 9), note("math/Rings.md", {"R"}, 1), note("Papers:Groups.md", {"Sets"}, 3), note("Papers:x/Fields.md", {}, 4), note("Work:Groups.md", {}, 2)};

void test_folders() {
    const NoteNames names(kPlaces, kFolders);
    const struct { const char *text, *in, *want; } cases[] = {
        {"[[Groups]]", "math/Rings.md", "Groups.md"},
        {"[[Groups]]", "Papers:x/Fields.md", "Papers:Groups.md"},
        {"[[papers:groups#A|x]]", "Groups.md", "Papers:Groups.md"},
        {"[[Papers:Sets]]", "Groups.md", "Papers:Groups.md"},
        {"[[Papers:Fields]]", "Work:Groups.md", "Papers:x/Fields.md"},
        {"[[Rings]]", "Papers:Groups.md", "none"},        // (not looked for in the others)
        {"[[Notes:Rings]]", "Papers:Groups.md", "none"},  // (it may not)
        {"[[Papers:Groups]]", "Papers:x/Fields.md", "Papers:Groups.md"},
        {"[[Notes:R]]", "Work:Groups.md", "math/Rings.md"},
        {"[x](../shared/Papers/Groups.md)", "Groups.md", "Papers:Groups.md"},
        {"[x](/shared/Papers/x/Fields.md)", "Groups.md", "Papers:x/Fields.md"},
        {"[x](../../n/Groups.md)", "Papers:Groups.md", "none"},
        {"[x](/n/Groups.md)", "Papers:Groups.md", "none"},
        {"[x](x/Fields.md)", "Papers:Groups.md", "Papers:x/Fields.md"},
    };
    for (const auto& c : cases) check(std::string(c.text) + " in " + c.in, goes(names, c.text, c.in), c.want);
    const auto shut = [&](const char* text, const char* in) { return note_link_shut(note_read(text).links.at(0), in, kFolders); };
    check("why not", shut("[[Notes:Rings]]", "Papers:Groups.md"), "Papers may not link to Notes");
    check("nor by its path", shut("[x](/w/Groups.md)", "Papers:Groups.md"), "Papers may not link to Work");
    check("the others may", shut("[[Papers:Groups]]", "Groups.md") + shut("[[Rings]]", "Papers:Groups.md") + shut("[x](https://a.b)", "Papers:Groups.md"), "");
    check("a link to one of another", names.link_to(2, "Groups.md", "") + names.link_to(3, "Work:Groups.md", "f") + names.link_to(2, "Papers:x/Fields.md", ""), "[[Papers:Groups]][[Papers:Fields|f]][[Groups]]");
    const auto typed = [&](const char* text, const char* in) {
        std::string out;
        for (const u32 i : note_complete(names, text, 10, in)) out += names.notes()[names.names()[i].note].path + ";";
        return out;
    };
    check("offered: its own first", typed("gr", "Groups.md"), "Groups.md;Papers:Groups.md;Work:Groups.md;");
    check("none of theirs where it may not", typed("gr", "Papers:x/Fields.md") + typed("", "Papers:x/Fields.md") + typed("notes:", "Papers:x/Fields.md"), "Papers:Groups.md;Papers:x/Fields.md;Papers:Groups.md;");
    check("one folder's", typed("papers:", "Groups.md"), "Papers:x/Fields.md;Papers:Groups.md;");
    const auto places = [&](const char* text, const char* in) {
        std::string out;
        for (const std::string& p : note_file_places(note_read(text).links.at(0), in, kFolders)) out += p + ";";
        return out;
    };
    check("a picture of its own", places("![[a.png]]", "Papers:x/Fields.md"), "Papers:x/a.png;Papers:a.png;Papers:attachments/a.png;");
    check("of another", places("![[Papers:a.png]]", "Groups.md"), "Papers:a.png;Papers:attachments/a.png;");
    check("that it may not show", places("![[Notes:a.png]]", "Papers:Groups.md"), "");
}

void test_moved_between() {
    const auto moved = [&](const NoteMoves& moves, const char* now, std::string text, std::set<std::string> files = {}) {
        const NoteMoved how = note_moved(kPlaces, moves, kFolders);
        size_t shut = 0;
        const std::vector<NoteLinkEdit> edits = note_move_edits(text, note_read(text), now, how, {[&](const std::string& p) { return files.contains(p); }, [&](std::string_view name, size_t f) {
            for (const std::string& p : files)
                if (kFolders.of(p) == f && p.ends_with("/" + std::string(name))) return p;
            return std::string();
        }}, &shut);
        for (auto e = edits.rbegin(); e != edits.rend(); ++e) text.replace(e->from, e->to - e->from, e->text);
        return text + (shut ? " shut " + std::to_string(shut) : "");
    };
    const NoteMoves out = {{"math/Rings.md", "Papers:Rings.md"}};
    check("links to it name its folder", moved(out, "Groups.md", "[[Rings]] [[R|r]] [[math/Rings#A]] [x](math/Rings.md)"), "[[Papers:Rings]] [[Papers:Rings|r]] [[Papers:Rings#A]] [x](../shared/Papers/Rings.md)");
    check("its own go on to where they went", moved(out, "Papers:Rings.md", "[[Groups]] [[Papers:Groups]] [[Work:Groups]] [x](../Groups.md) [[#a]] [w](https://a.b)"), "[[Notes:Groups]] [[Papers:Groups]] [[Work:Groups]] [x](../../n/Groups.md) [[#a]] [w](https://a.b) shut 3");
    const NoteMoves back = {{"Papers:x/Fields.md", "math/Fields.md"}};
    check("a note left there is not told", moved(back, "Papers:Groups.md", "[[Fields]] [x](x/Fields.md)"), "[[Fields]] [x](x/Fields.md) shut 2");
    check("one that named it, plainly now", moved(back, "Groups.md", "[[Papers:Fields]] and [[Papers:Groups]]"), "[[Fields]] and [[Papers:Groups]]");
    check("a picture it left behind", moved(out, "Papers:Rings.md", "![[a.png|40]] ![[b.png]]", {"attachments/a.png", "far/off/b.png"}), "![[Notes:attachments/a.png|40]] ![[Notes:far/off/b.png]] shut 2");
    check("a file outside them all", moved(out, "Papers:Rings.md", "[x](../../src/a.cpp)", {"/src/a.cpp"}), "[x](../../src/a.cpp)");
}

std::string rows_said(const std::vector<NoteRow>& rows) {
    std::string out;
    for (const NoteRow& r : rows) out += (out.empty() ? "" : " | ") + std::string(r.depth, '>') + r.text + (r.note.empty() ? "" : " " + r.note);
    return out;
}

void test_rows() {
    NoteHit a, b;
    a.path = b.path = "math/Groups.md";
    a.text = "one", b.text = "two";
    const std::vector<NoteHeading> outline = note_read("## A\n### B\n## C\n").headings;
    check("the Links tab", rows_said(note_link_rows(outline, {a, b}, {}, false, {})), "Outline 3 | A | >B | C | Links here 2 | math/Groups | >one | >two | Mentioned, not linked 0");
    check("sections shut", rows_said(note_link_rows(outline, {a, b}, {a}, true, {kNoteOutline, kNoteBacklinks, kNoteMentions})), "Outline 3 | Links here 2 | Mentioned, not linked 1+");
    const std::vector<NoteTagAt> uses = {{"math", "A.md", 1, 0}, {"Math/algebra", "A.md", 2, 0}, {"math/algebra", "B.md", 0, 0}, {"pl", "C.md", 0, 0}, {"pl", "C.md", 4, 0}};
    check("the tags, shut", rows_said(note_tag_rows(uses, {})), "#math 2 | #pl 1");
    const std::vector<NoteRow> open = note_tag_rows(uses, {"math", "math/algebra"});
    check("open, as a tree", rows_said(open), "#math 2 | >algebra 2 | >>A | >>B | >A | #pl 1");
    a.path = "Papers:Groups.md";
    check("another folder's", rows_said(note_link_rows({}, {a}, {}, false, {}, kFolders)), "Outline 0 | Links here 1 | Papers:Groups | >one | Mentioned, not linked 0");
    check("a row's tag", note_tag_key(uses, open[1]) + " " + note_tag_key(uses, open[0]), "math/algebra math");
}

}  // namespace

int main() {
    test_names();
    test_typed();
    test_quick();
    test_headings();
    test_blocks();
    test_parts();
    test_mentions();
    test_mentions_linked();
    test_moved();
    test_files();
    test_folders();
    test_moved_between();
    test_rows();
    if (!failures) std::printf("notelinks ok\n");
    return failures ? 1 : 0;
}
