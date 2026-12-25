// The queries in notes (src/editor/notequery.hpp, notequeryrun.hpp): a block
// read, each mistake in one said with the bytes it is at; answered from an
// index of notes of its own, those not saved yet as they are; the values it
// holds against each other by what they are; what it passes over said; the
// answer as Markdown, its links read back; and what is wrong in a note, at
// its place.
#include <stdlib.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "noteembed.hpp"
#include "notequery.hpp"
#include "notequeryrun.hpp"
#include "notesall.hpp"
#include "scratch.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string top;
static const char* const kToday = "2026-12-24";

static void put(const std::string& rel, const std::string& text) {
    const std::string path = top + "/" + rel;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
    }
}

// The line of the block a mistake is in, what it marks and what it says.
static std::string wrong_said(const std::string& block, const NoteQueryWrong& w) {
    const std::vector<std::string_view> lines = str_split(block, '\n');
    return std::to_string(w.line) + " [" + std::string(lines[w.line].substr(w.from, w.to - w.from)) + "] " + w.said;
}
static std::string misread(const std::string& block) {
    NoteQuery q;
    NoteQueryWrong w;
    return note_query_read(block, &q, &w) ? "none" : wrong_said(block, w);
}

static void test_read() {
    check("a whole one", misread("notes: tag:paper lamport\ntitle: Papers\nwhere: rating >= 4 and not (read or status = \"to read\")\nwhere: year in 1980, 1982\nsort: rating down, name\nshow: rating, reading time\ngroup: status\nlimit: 20\n"), "none");
    check("no first line", misread("where: a\n"), "0 [where] A query starts with what it lists: notes:, tasks: or outline:");
    check("nothing", misread("\n"), "0 [] A query starts with what it lists: notes:, tasks: or outline:");
    check("one mistyped", misread("note: x\n"), "0 [note] A query starts with what it lists: notes:, tasks: or outline:. Did you mean notes:?");
    check("a line mistyped", misread("notes:\n  sorted: a\n"), "1 [sorted] A line starts with where:, sort:, show:, group:, folded:, limit: or title:. Did you mean sort:?");
    check("a : left out", misread("tasks:\nwhere due < today\n"), "1 [where due < today] A : is missing after where");
    check("two lists", misread("notes:\ntasks:\n"), "1 [tasks] It lists notes already: a second query is a block of its own");
    check("nothing said", misread("notes:\nwhere:\n"), "1 [where:] where: says nothing: rating >= 4, say");
    check("a bracket open", misread("notes:\nwhere: (a or b\n"), "1 [(] This bracket is not closed: a ) is missing");
    check("a bracket too many", misread("notes:\nwhere: a or b)\n"), "1 [)] This bracket closes none");
    check("no value", misread("notes:\nwhere: rating >=\n"), "1 [>=] What rating is held against is missing after \xE2\x80\x9C>=\xE2\x80\x9D");
    check("no comparison", misread("notes:\nwhere: status \"x\"\n"), "1 [\"x\"] What is between status and this is missing: =, <, contains");
    check("two at once", misread("notes:\nwhere: 1 < rating < 4\n"), "1 [<] One comparison at a time: and is to be between two (1 ... and 1 ...)");
    check("and nothing", misread("notes:\nwhere: a and\n"), "1 [] Something is missing after \xE2\x80\x9C" "and\xE2\x80\x9D");
    check("and at the start", misread("notes:\nwhere: and b\n"), "1 [and] \xE2\x80\x9C" "and\xE2\x80\x9D has nothing before it");
    check("quotes open", misread("notes:\nwhere: a = \"b\n"), "1 [\"b] The quotes are not closed: a \" is missing");
    check("a link open", misread("notes:\nwhere: a = [[b\n"), "1 [[[b] The link is not closed: ]] is missing");
    check("a limit", misread("notes:\nlimit: many\n"), "1 [many] A limit is a number of rows: 20, say");
    check("several with =", misread("notes:\nwhere: a = b, c\n"), "1 [,] One of several is written with in: a in b, ...");
    check("down in show", misread("notes:\nshow: a down\n"), "1 [down] Only sort: goes up or down");
    check("two groups", misread("notes:\ngroup: a, b\n"), "1 [b] It groups by one property, a already");
    check("no comma", misread("notes:\nshow: a \"b\"\n"), "1 [\"b\"] A comma is to be between two names");
    std::string deep = "notes:\nwhere: ";
    for (int k = 0; k < 5000; ++k) deep += "(";
    check("brackets without end", misread(deep).ends_with("That is too many brackets") ? "said" : "no", "said");
    for (const NoteQueryStart& s : note_query_starts()) check(s.said, misread(s.block), "none");
}

struct Index {
    explicit Index(const NoteFolders& f) : folders(f) {
        std::vector<NotesDb*> dbs;
        for (const NoteFolder& one : f.all()) {
            std::string why;
            open.push_back(NotesDb::open(one.path, notes_db_path(top + "/cache", one.path), &why));
            NotesDb::Look look;
            if (!open.back() || !open.back()->scan(&look)) check("the index", why + look.why, "read");
            dbs.push_back(open.back().get());
        }
        all = std::make_unique<NotesAll>(f, dbs);
    }
    NoteFolders folders;
    std::vector<std::unique_ptr<NotesDb>> open;
    std::unique_ptr<NotesAll> all;
    std::map<std::string, std::string> unsaved;

    NoteQueryAnswer ask(const std::string& block, const std::string& in = "Home.md") const {
        return note_query_ask(all.get(), {block, in, std::make_shared<const std::map<std::string, std::string>>(unsaved), kToday});
    }
    // The rows' names, with their cells; groups, what was passed over.
    std::string rows(const std::string& block, const std::string& in = "Home.md") const {
        const NoteQueryAnswer a = ask(block, in);
        if (!a.wrong.said.empty()) return wrong_said(block, a.wrong);
        std::string out;
        const auto row = [&](const NoteQueryAnswer::Row& r) {
            out += r.said;
            for (const std::vector<NoteValue>& c : r.cells) {
                out += "|";
                for (size_t k = 0; k < c.size(); ++k) out += (k ? "+" : "") + c[k].text;
            }
            out += "; ";
        };
        if (a.groups.empty())
            for (const NoteQueryAnswer::Row& r : a.rows) row(r);
        for (const NoteQueryAnswer::Group& g : a.groups) {
            out += "<" + g.said + "> ";
            for (const size_t k : g.rows) row(a.rows[k]);
        }
        if (a.rows.size() < a.total) out += "of " + std::to_string(a.total) + " ";
        for (const std::string& r : a.remarks) out += "(" + r + ") ";
        while (out.ends_with(' ')) out.pop_back();
        return out;
    }
};

static NoteFolders folders() { return NoteFolders({{top + "/Notes", "Notes", true, true, false}, {top + "/Papers", "Papers", false, false, true}}); }

static void notes_made() {
    put("Notes/Properties.md", "- status: choice (to read, reading, done)\n- due date: date\n- cost: number\n- [ ] Not a task of anyone's\n");
    put("Notes/Home.md", "# Home\n");
    put("Notes/cs/Byzantine.md", "---\ntags: [paper]\nstatus: done\nrating: 5\nyear: 1982\nauthors: [Lamport, Shostak]\nread: yes\nprinted: 1982-07-01\n---\nThe generals.\n- [ ] Write it up due:2026-12-20 effort:1h30m #urgent\n- [x] Read it due:2026-12-01\n");
    put("Notes/cs/Paxos.md", "---\ntags: [paper]\nstatus: reading\nrating: 4\nyear: 1998\nauthors: Lamport\nafter: [[Byzantine]]\nread: no\n---\n- [ ] Finish due:2026-12-30\n- [ ] Someday\n");
    put("Notes/cs/deep/Raft.md", "---\ntags: [paper/new]\nstatus: to read\nrating: high\nyear: 2014\nafter: [[cs/Paxos|it]]\n---\nLogs.\n");
    put("Notes/math/Groups.md", "---\ncost: 12\n---\nA set. #paper\n- [ ] Prove Lagrange\n");
    put("Notes/templates/paper.md", "---\nstatus: to read\nrating: 0\n---\n- [ ] Read\n");
    put("Notes/archive/2025/Old.md", "---\ntags: [paper]\nrating: 1\n---\n- [ ] Old\n");
    put("Notes/Thesis.md", "---\nstatus: done\n---\n# Thesis\n\nWhy.\n\n## Method\n- status: reading\n- pages: 4\n\n### Data\n\n- pages: many\n- due date: 2027-01-20\n\n## Results\n");
    put("Notes/Views.md", "```query\nnotes:\ntitle: All\n```\n");
    put("Papers/Quorum.md", "---\nstatus: whatever\nrating: 3\n---\n- [ ] Print due:2026-12-24\n");
}

static void test_notes(const Index& ix) {
    check("by a tag, one nested in it", ix.rows("notes: tag:paper"), "Byzantine; Groups; Paxos; Raft;");
    check("by a word and a path", ix.rows("notes: path:cs generals"), "Byzantine;");
    check("of another folder too", ix.rows("notes: folder:papers"), "Papers:Quorum;");
    check("which may see only itself", ix.rows("notes:", "Papers:Quorum.md"), "Quorum;");
    check("a number", ix.rows("notes:\nwhere: rating >= 4"), "Byzantine; Paxos; (1 note has a rating that is not a number, passed over: Raft)");
    check("a yes", ix.rows("notes:\nwhere: read"), "Byzantine;");
    check("and none", ix.rows("notes: tag:paper\nwhere: not read"), "Groups; Paxos; Raft;");
    check("a choice's order", ix.rows("notes: tag:paper\nwhere: status < done\nsort: status down"), "Paxos; Raft;");
    check("one of several", ix.rows("notes:\nwhere: authors = shostak"), "Byzantine;");
    check("in", ix.rows("notes:\nwhere: year in 1982, 2014"), "Byzantine; Raft;");
    check("in brackets", ix.rows("notes:\nwhere: year in (1982, 2014) and rating = 5"), "Byzantine;");
    check("contains", ix.rows("notes:\nwhere: authors contains lamp and name contains pax"), "Paxos;");
    check("a link, however it is written", ix.rows("notes:\nwhere: after = Byzantine") + ix.rows("notes:\nwhere: after = [[Paxos]]"), "Paxos;Raft;");
    check("is, is not", ix.rows("notes: tag:paper\nwhere: status is not done and status is reading"), "Paxos;");
    check("a date by its year", ix.rows("notes:\nwhere: printed < 1990-01-01"), "Byzantine;");
    check("a folder", ix.rows("notes: tag:paper\nwhere: folder = cs"), "Byzantine; Paxos; Raft;");
    check("changed", ix.rows("notes: path:groups\nwhere: changed > 2020-01-01"), "Groups;");
    check("in an order, those with none last", ix.rows("notes: tag:paper\nsort: year down\nshow: year, authors"), "Raft|2014|; Paxos|1998|Lamport; Byzantine|1982|Lamport+Shostak; Groups||;");
    check("as many as asked", ix.rows("notes: tag:paper\nlimit: 2"), "Byzantine; Groups; of 4");
    check("in groups", ix.rows("notes: tag:paper\ngroup: status"), "<to read> Raft; <reading> Paxos; <done> Byzantine; <> Groups;");
    check("in more than one", ix.rows("notes: tag:paper\nwhere: authors\ngroup: authors"), "<Lamport> Byzantine; Paxos; <Shostak> Byzantine;");
    check("the archive, asked for", ix.rows("notes: path:archive"), "Old;");
    check("nothing, and what there is", ix.rows("notes:\nwhere: year = 1983"), "(No note has year \xE2\x80\x9C" "1983\xE2\x80\x9D. There is: 1982, 1998, 2014)");
    check("a tag there is none of", ix.rows("notes: tag:papers"), "(No note has the tag #papers)");
}

static void test_mistakes(const Index& ix) {
    check("a name mistyped", ix.rows("notes:\nwhere: ratng > 3"), "1 [ratng] No note has a property \xE2\x80\x9Cratng\xE2\x80\x9D. Did you mean rating?");
    check("in show", ix.rows("notes:\nshow: year, autors"), "1 [autors] No note has a property \xE2\x80\x9C" "autors\xE2\x80\x9D. Did you mean authors?");
    check("a task's word of notes", ix.rows("notes:\nwhere: due < today"), "1 [due] No note has a property \xE2\x80\x9C" "due\xE2\x80\x9D, and only a task has that by itself: start with tasks: to list tasks");
    check("no such choice", ix.rows("notes:\nwhere: status = finished"), "1 [finished] status is never \xE2\x80\x9C" "finished\xE2\x80\x9D: it is to read, reading or done");
    check("no number", ix.rows("notes:\nwhere: cost > low"), "1 [low] cost is a number, and \xE2\x80\x9Clow\xE2\x80\x9D is not");
    check("no date", ix.rows("tasks:\nwhere: due < jan 20"), "1 [jan 20] \xE2\x80\x9Cjan 20\xE2\x80\x9D is no date as a query has it: 2026-01-20, or today + 7d");
    check("what the notes have", ix.rows("notes:\nwhere: year < today"), "1 [today] year is a number in the notes (in Byzantine, say), and \xE2\x80\x9Ctoday\xE2\x80\x9D is not one");
    check("no length of time", ix.rows("tasks:\nwhere: effort > long"), "1 [long] \xE2\x80\x9Clong\xE2\x80\x9D is no length of time: 45m, 2h or 1h30m");
}

static void test_tasks(const Index& ix) {
    check("the open ones, by due day", ix.rows("tasks:"), "Write it up #urgent; Print; Finish; Someday; Prove Lagrange;");
    check("due", ix.rows("tasks:\nwhere: due <= today\nshow: due, effort, note"), "Write it up #urgent|2026-12-20|1h 30m|Byzantine; Print|2026-12-24||Quorum;");
    check("this week", ix.rows("tasks:\nwhere: due > today and due <= today + 1 week"), "Finish;");
    check("done ones", ix.rows("tasks:\nwhere: done"), "Read it;");
    check("by their note's properties", ix.rows("tasks:\nwhere: rating = 5"), "Write it up #urgent;");
    check("by their own tags", ix.rows("tasks:\nwhere: tags = urgent"), "Write it up #urgent;");
    check("and their note's", ix.rows("tasks:\nwhere: tags = paper"), "Write it up #urgent; Finish; Someday;");
    check("effort", ix.rows("tasks:\nwhere: effort > 1h"), "Write it up #urgent;");
    check("by note", ix.rows("tasks: path:cs\ngroup: note"), "<Byzantine> Write it up #urgent; <Paxos> Finish; Someday;");
}

static void test_outline(Index& ix) {
    check("a note's headings, in its order", ix.rows("outline: [[Thesis]]\nshow: status, pages, level, note.status, name"), "Thesis|||1|done|Thesis; Method|reading|4|2|done|Thesis; Data||many|3|done|Thesis; Results|||2|done|Thesis;");
    check("of the note it is in", ix.rows("outline:\nwhere: level = 2", "Thesis.md"), "Method; Results;");
    check("by their own", ix.rows("outline: [[Thesis]]\nwhere: pages > 3"), "Method; (1 heading has a pages that is not a number, passed over: Data)");
    check("sorted, in groups", ix.rows("outline: [[Thesis]]\nsort: text\ngroup: status"), "<reading> Method; <> Data; Results; Thesis;");
    check("no such note", ix.rows("outline: [[Thesys]]"), "0 [[[Thesys]]] No note is called \xE2\x80\x9CThesys\xE2\x80\x9D");
    check("no such property", ix.rows("outline: [[Thesis]]\nshow: page"), "1 [page] No heading there has a property \xE2\x80\x9Cpage\xE2\x80\x9D. Did you mean pages?");
    check("which a folder that may not link sees none of", ix.rows("outline: [[Notes:Thesis]]", "Papers:Quorum.md"), "0 [[[Notes:Thesis]]] No note is called \xE2\x80\x9CNotes:Thesis\xE2\x80\x9D");
    check("no list of notes", misread("outline: tag:paper\n"), "0 [tag:paper] An outline is of one note: outline: [[Its name]]");
    ix.unsaved["Thesis.md"] = "# Thesis\n## New\n* status: done\n";
    check("not saved yet", ix.rows("outline: [[Thesis]]\nshow: status"), "Thesis|; New|done;");
    ix.unsaved.clear();
}

// The columns a table starts with, where the query names none.
static void test_shows(const Index& ix) {
    const auto shows = [&](const std::string& block) { return note_query_shows(ix.all.get(), {block, "Home.md", nullptr, kToday}); };
    check("the most used of theirs", shows("notes: tag:paper\n"), "notes: tag:paper\nshow: tags, rating, status, year, after, authors\n");
    check("those it has", shows("notes:\nshow: year\n"), "notes:\nshow: year\n");
    check("a task's", shows("tasks:\nsort: due\n"), "tasks:\nsort: due\nshow: due, effort, note\n");
    check("a heading's", shows("outline: [[Thesis]]\n"), "outline: [[Thesis]]\nshow: status, pages, due date\n");
    check("a mistake as it is", shows("notes:\nwhere: (\n"), "notes:\nwhere: (\n");
}

static void test_unsaved(Index& ix) {
    ix.unsaved["cs/Paxos.md"] = "---\nstatus: done\nrating: 9\nnew: 1\n---\n- [ ] Other due:2026-12-25\n";
    ix.unsaved["cs/Fresh.md"] = "#paper\n";
    check("as they are now", ix.rows("notes:\nwhere: rating > 4\nsort: rating down\nshow: rating"), "Paxos|9; Byzantine|5; (1 note has a rating that is not a number, passed over: Raft)");
    check("a tag gone, a new note", ix.rows("notes: tag:paper"), "Byzantine; Fresh; Groups; Raft;");
    check("a property only there", ix.rows("notes:\nwhere: new = 1"), "Paxos;");
    check("their tasks", ix.rows("tasks: path:cs"), "Write it up #urgent; Other;");
    check("by their words", ix.rows("notes: other"), "Paxos;");
    ix.unsaved["Properties.md"] = "- rating: choice (5, 9)\n";
    check("other types", ix.rows("notes:\nwhere: rating = 7"), "1 [7] rating is never \xE2\x80\x9C" "7\xE2\x80\x9D: it is 5 or 9");
    ix.unsaved.clear();
}

// (Without the \\ before what Markdown might read as its own.)
static std::string plain(std::string s) { return std::erase(s, '\\'), s; }

static void test_shown(const Index& ix) {
    const auto md = [&](const std::string& block, bool links) { return plain(note_query_markdown(ix.ask(block), block, ix.folders, kToday, links)); };
    check("a list", md("notes: tag:paper\nwhere: rating\nlimit: 1\n", false), "**3 notes**\n\n- Byzantine\n\n*The first 1 of 3*\n");
    check("a table", md("notes: path:cs\ntitle: Papers\nwhere: year < 2000\nshow: year, after, read\n", false),
          "**Papers** \xC2\xB7 2 notes\n\n| Note | Year | After | Read |\n|---|---:|---|---|\n| Byzantine | 1982 |  | \xE2\x9C\x93 |\n| Paxos | 1998 | Byzantine | no |\n");
    check("headings", md("outline: [[Thesis]]\nwhere: pages\nshow: pages\nfolded: done, \"\"\n", true),
          "**2 headings**\n\n| Heading | Pages |\n|---|---|\n| &nbsp;&nbsp;&nbsp;[Method](query:open:7:Thesis.md) | 4 |\n| &nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;[Data](query:open:11:Thesis.md) | many |\n");
    check("nothing", md("notes: nowhere\n", false), "**0 notes**\n\n*Nothing matches*\n");
    check("a mistake, marked", md("notes:\nwhere: ratng > 3\n", false), "**This query has a mistake in line 2**\n\n~~~~\nwhere: ratng > 3\n       ^^^^^\n~~~~\n\nNo note has a property \xE2\x80\x9Cratng\xE2\x80\x9D. Did you mean rating?");
    check("tasks by note: it is not said again", md("tasks: path:cs\nwhere: due\ngroup: note\n", false),
          "**2 tasks**\n\n**Byzantine** (1)\n\n\xE2\x96\xA1 Write it up #urgent \xC2\xB7 **Dec 20**\n\n**Paxos** (1)\n\n\xE2\x96\xA1 Finish \xC2\xB7 Dec 30\n");
    check("nor a day", md("tasks: path:cs\nwhere: due\ngroup: due\n", false),
          "**2 tasks**\n\n**Dec 20** (1)\n\n\xE2\x96\xA1 Write it up #urgent \xC2\xB7 *Byzantine*\n\n**Dec 30** (1)\n\n\xE2\x96\xA1 Finish \xC2\xB7 *Paxos*\n");
    const std::string tasks = md("tasks: path:cs\n", true);
    std::string all;
    for (size_t at = 0; (at = tasks.find("](", at)) != std::string::npos; ++at) {
        const std::string url = tasks.substr(at + 2, tasks.find(')', at) - at - 2);
        NoteQueryLink l;
        all += note_query_link(url, &l) ? std::to_string(l.kind) + " " + l.place + ":" + std::to_string(l.line) + (l.task == note_task_mark("Finish") ? " Finish" : "") + "; " : "not read: " + url;
    }
    check("its links", all, "1 cs/Byzantine.md:10; 0 cs/Byzantine.md:10; 1 cs/Paxos.md:9 Finish; 0 cs/Paxos.md:9; 1 cs/Paxos.md:10; 0 cs/Paxos.md:10; ");
    NoteQueryLink l;
    check("a link's", note_query_link("query:note:Groups%23Order", &l) && l.kind == NoteQueryLink::kNote ? l.place : "", "Groups#Order");
    check("no link of one", note_query_link("result:freeze:1:2", &l) || note_query_link("query:open:x:a.md", &l) || note_query_link("query:tick:1:a.md", &l) ? "yes" : "no", "no");
    check("without a window", plain(note_query_page({"notes: path:groups\n", "Home.md", nullptr, kToday}, ix.folders, top + "/cache", false)), "**1 note**\n\n- Groups\n");
}

static void test_in_a_note(const Index& ix) {
    const auto in = [&](const std::string& text, const std::string& place) {
        std::string out;
        for (const NoteMistake& m : note_mistakes(ix.all.get(), text, {{}, place, nullptr, kToday})) out += std::to_string(m.line) + ":" + std::to_string(m.col) + " " + m.said + "\n";
        return out;
    };
    check("properties and a query", in("---\nstatus: finished\ncost:  much\nrating: x\n---\n\n> ```query\n> notes:\n> where: ratng > 3\n> ```\n", "a.md"),
          "1:8 status: \xE2\x80\x9C" "finished\xE2\x80\x9D is not one to choose: to read, reading or done\n2:7 cost: \xE2\x80\x9Cmuch\xE2\x80\x9D is no number\n"
          "8:9 No note has a property \xE2\x80\x9Cratng\xE2\x80\x9D. Did you mean rating?\n");
    check("of a folder with no types", in("---\nstatus: finished\n---\n", "Papers:a.md"), "");
    check("the types themselves", in("- a: nmber\n", "Properties.md"), "0:0 \xE2\x80\x9Cnmber\xE2\x80\x9D is no type: one of text, list, number, date, yes/no, choice (a, b, c), link, links\n");
    check("one still open", in("```query\nnots\n", "a.md"), "");
}

int main() {
    std::string name = scratch_name("notequery.XXXXXX");
    if (!::mkdtemp(name.data())) return std::printf("FAIL: no folder for the notes\n"), 1;
    top = name;
    notes_made();
    test_read();
    {
        Index ix(folders());
        test_notes(ix);
        test_mistakes(ix);
        test_tasks(ix);
        test_outline(ix);
        test_shows(ix);
        test_unsaved(ix);
        test_shown(ix);
        test_in_a_note(ix);
    }
    std::filesystem::remove_all(top);
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}
