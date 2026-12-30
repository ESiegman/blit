// A query as a table to work in (src/editor/noteview.hpp, noteoutline.hpp):
// its lines changed as columns are sorted, filtered, grouped and folded, the
// rest of it as it was; the views kept in a note; headings with properties
// of their own; and a cell changed, in the front matter, under a heading or
// in a task's line, with every other byte of the note as it was.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "noteoutline.hpp"
#include "noteview.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;
static const char* const kToday = "2026-12-24";  // (a Thursday)

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static std::string edited(std::string text, const NotePropEdit& e) { return text.replace(e.from, e.to - e.from, e.put); }

static NoteQuery query(const std::string& block) {
    NoteQuery q;
    NoteQueryWrong w;
    if (!note_query_read(block, &q, &w)) check("read: " + block, w.said, "");
    return q;
}
static NoteQuery::Name name(const std::string& said, const std::string& kind = "notes:") { return query(kind + "\nshow: " + note_view_name(said) + "\n").show[0]; }

static void test_lines() {
    const std::string b = "# mine\nnotes: tag:paper\nwhere: rating > 3\nshow: rating\n";
    check("a line said", note_view_line(b, "show") + "," + note_view_line(b, "group"), "rating,");
    check("one put where it goes", note_view_put(b, "sort", "rating down"), "# mine\nnotes: tag:paper\nwhere: rating > 3\nsort: rating down\nshow: rating\n");
    check("changed, taken out", note_view_put(note_view_put(b, "show", "year"), "where", ""), "# mine\nnotes: tag:paper\nshow: year\n");
    std::string bad;
    check("odd quotes typed", note_view_test(NoteQuery::Name{NoteQuery::kProp, "a", "a"}, "\"\"\"", &bad), "a = \"'''\"");
    check("all of them", note_view_put(b, "notes", ""), "# mine\nnotes:\nwhere: rating > 3\nshow: rating\n");
    check("a title first", note_view_put("tasks:\nsort: due\n", "title", "To do"), "tasks:\ntitle: To do\nsort: due\n");
    std::string f = note_view_where_add(b, "not read");
    check("one more test", f, "# mine\nnotes: tag:paper\nwhere: rating > 3\nwhere: not read\nshow: rating\n");
    check("both", str_trim(note_view_wheres(f)[0] + ";" + note_view_wheres(f)[1]).data(), "rating > 3;not read");
    check("one taken out", note_view_where_drop(f, 0), "# mine\nnotes: tag:paper\nwhere: not read\nshow: rating\n");

    std::string s = b;
    const NoteQuery::Name rating = name("rating"), odd = name("down time");
    std::string says;
    for (int k = 0; k < 3; ++k) s = note_view_sorted(s, rating, false), says += note_view_line(s, "sort") + ";";
    check("up, down, not", says, "rating;rating down;;");
    s = note_view_sorted(note_view_sorted(s, odd, false), rating, true);
    check("by two, one an odd name", note_view_line(s, "sort"), "\"down time\", rating");
    check("which is read as it was", query(s).sort[0].name.key + "," + query(s).sort[1].name.key, "down time,rating");
    check("by another alone", note_view_line(note_view_sorted(s, rating, false), "sort"), "rating");
    check("columns", note_view_line(note_view_columns(b, {odd, name("changed")}), "show"), "\"down time\", changed");
    s = note_view_fold(note_view_fold(b + "group: status\n", "to read, soon", true), "", true);
    check("folded", note_view_line(s, "folded"), "\"to read, soon\", \"\"");
    check("read so", query(s).folded[0] + ";" + query(s).folded[1] + ";" + std::to_string(query(s).folded.size()), "to read, soon;;2");
    check("and back", note_view_line(note_view_fold(note_view_fold(s, "", false), "To Read, soon", false), "folded"), "");
}

static void test_filter() {
    const auto test = [&](const std::string& of, const std::string& typed) {
        std::string why;
        const std::string t = note_view_test(name(of), typed, &why);
        if (!t.empty()) (void)query("notes:\nwhere: " + t + "\n");
        return t.empty() ? "(" + why + ")" : t;
    };
    check("more than", test("rating", ">3"), "rating > 3");
    check("a value", test("status", "to read"), "status = to read");
    check("several", test("status", "to read, done"), "status in to read, done");
    check("a part", test("authors", "~ lamp"), "authors contains lamp");
    check("none, any", test("rating", "none") + ";" + test("rating", "any"), "not rating;rating");
    check("a day", test("printed", "<= today + 7d"), "printed <= today + 7d");
    check("not one", test("status", "!= done"), "status != done");
    check("a link", test("after", "[[Groups, rings]]"), "after = [[Groups, rings]]");
    check("two links, not one", test("after", "!= [[A]] or [[B]]"), "after != \"[[A]] or [[B]]\"");
    check("in quotes where it must", test("title", "this and that") + ";" + test("is it", "a (b)"), "title = \"this and that\";\"is it\" = \"a (b)\"");
    check("a curly quote in it", test("title", "5\xE2\x80\x9D (wide)"), "title = \"5\xE2\x80\x9D (wide)\"");
    check("nothing", test("rating", ">"), "(What it is held against is missing)");
}

static void test_views() {
    const std::string one = edited("", note_view_keep("", "Papers", "notes: tag:paper\n"));
    check("a first one", one, "# Views\n\nThe tables of the notes that were kept, each by its title.\n\n```query\nnotes: tag:paper\ntitle: Papers\n```\n");
    std::string two = edited(one, note_view_keep(one, "To do", "tasks:\ntitle: other\n"));
    two += "\nMine to say.\n";
    check("a second", two.substr(one.size()), "\n```query\ntasks:\ntitle: To do\n```\n\nMine to say.\n");
    const std::string now = edited(two, note_view_keep(two, "papers", "notes: tag:paper\ntitle: Papers\nsort: year\n"));
    check("changed in its place", now.substr(now.find("notes:"), now.find("```\n") - now.find("notes:")) + std::to_string(now.size() - two.size()), "notes: tag:paper\ntitle: papers\nsort: year\n11");
    std::string titles;
    for (const NoteView& v : note_views(now + "\n```query\nnotes:\n```\n> ```query\n> notes:\n> title: Quoted\n> ```\n")) titles += v.title + "@" + std::to_string(v.line) + ";";
    check("those with a title", titles, "papers@5;To do@11;");
}

static const char* const kThesis =
    "---\nstatus: done\n---\n# Thesis\n\nWhy.\n\n## Method\n- status: writing  # soon\n- pages: 4\n\nText.\n\nData\n----\n\n* tags: [a, b]\n\n## Tasks\n- [ ] one: two\n- see: below\n  and more\n\n## Links\n- http://a.b\n\n## Last";

static std::string outline_said(const std::string& text) {
    std::string out;
    for (const NoteOutlineRow& r : note_outline(text)) {
        out += std::to_string(r.heading.level) + " " + r.heading.text + ":";
        for (const NoteProp& p : r.props) {
            out += " " + p.name + "=";
            for (const std::string& v : p.values) out += v + "+";
            out += "[" + text.substr(p.from, p.to - p.from) + "]";
        }
        out += "\n";
    }
    return out;
}

static void test_outline() {
    const std::string text = kThesis;
    check("each heading's", outline_said(text), "1 Thesis:\n2 Method: status=writing+[writing] pages=4+[4]\n2 Data: tags=a+b+[[a, b]]\n2 Tasks:\n2 Links:\n2 Last:\n");
    const auto rows = note_outline(text);
    const auto put = [&](size_t row, const std::string& n, const std::vector<std::string>& v) { return edited(text, note_outline_put(text, rows[row], n, v)); };
    const auto differs = [&](const std::string& now) {  // (what is another between the two)
        size_t a = 0, b = 0;
        while (a < now.size() && a < text.size() && now[a] == text[a]) ++a;
        while (b < now.size() - a && b < text.size() - a && now[now.size() - 1 - b] == text[text.size() - 1 - b]) ++b;
        return "-" + text.substr(a, text.size() - a - b) + "+" + now.substr(a, now.size() - a - b);
    };
    check("a value, its comment left", differs(put(1, "Status", {"done"})), "-writing+done");
    check("a second one", put(1, "due", {"2026-12-30"}).find("- pages: 4\n- due: 2026-12-30\n\nText.") != std::string::npos ? "yes" : put(1, "due", {"2026-12-30"}), "yes");
    check("a first one, over text", put(0, "status", {"a: b"}).find("# Thesis\n- status: \"a: b\"\n\nWhy.") != std::string::npos ? "yes" : put(0, "status", {"a: b"}), "yes");
    check("at the text's end", put(5, "pages", {"2"}).substr(text.size()), "\n- pages: 2\n");
    check("a list", differs(put(2, "tags", {"a"})), "-[a, b]+a");
    check("one with text right under it", edited("# A\nText\n", note_outline_put("# A\nText\n", note_outline("# A\nText\n")[0], "x", {"1"})), "# A\n- x: 1\n\nText\n");
    const std::string marked = "\xEF\xBB\xBF# A\n> B\n- c:";
    check("after a byte order mark", edited(marked, note_outline_put(marked, note_outline(marked)[0], "x", {"1"})), "\xEF\xBB\xBF# A\n- x: 1\n\n> B\n- c:");
    check("not those in a list or a quote", outline_said("- # A\n> # B\n1. # C\n2026\n===\n- x: 1\n"), "1 2026: x=1+[1]\n");
    check("one underlined with a -", edited("--\n-", note_outline_put("--\n-", note_outline("--\n-")[0], "x", {"1"})), "--\n-\n- x: 1\n");
    check("one of seven #s, underlined", edited("#######\n===", note_outline_put("#######\n===", note_outline("#######\n===")[0], "x", {"1"})), "#######\n===\n- x: 1\n");
    check("one further in is not its own", std::to_string(note_outline("  ## A\n- x: 1\n").size()), "0");
    check("a name it cannot have", note_outline_name_wrong("a*b") + note_outline_name_wrong("pages"), "A heading's property has no ` or * in its name");
    check("taken out", differs(edited(text, note_outline_drop(text, rows[1], "status"))), "-status: writing  # soon\n- +");
    check("found again", std::to_string(note_outline_find(rows, {"Data", 2, 2})) + std::to_string(note_outline_find(rows, {"Data", 2, 3})), "2-1");
}

// A cell given what was typed: what the note says then, or why not.
static std::string cell(const std::string& text, const NoteQueryAnswer::Row& row, const NoteQuery::Name& column, const std::string& typed, const NotePropTypes& types = {}, NotePropType::Kind like = NotePropType::kAny) {
    const NoteField f = note_field(text, row, column, types, like);
    NotePropEdit e;
    std::string why;
    if (!note_field_put(text, row, f, column, typed, kToday, &e, &why)) return "(" + why + ")";
    return edited(text, e);
}

static void test_cells() {
    const NotePropTypes types = note_prop_types("- status: choice (to read, reading, done)\n- printed: date\n- see: links\n");
    const std::string text = "---\nstatus: reading # now\nrating: 4\ntags: [paper, cs]\nmap:\n  a: b\n---\nText\n";
    NoteQueryAnswer::Row row;
    row.place = "a.md", row.said = "a";
    const auto one = [&](const std::string& column, const std::string& typed) {
        const std::string now = cell(text, row, name(column), typed, types);
        if (now.starts_with("(")) return now;
        std::string out;  // the lines that are others
        const std::vector<std::string_view> a = str_split(text, '\n'), b = str_split(now, '\n');
        for (const std::string_view l : a)
            if (std::ranges::find(b, l) == b.end()) out += "-" + std::string(l);
        for (const std::string_view l : b)
            if (std::ranges::find(a, l) == a.end()) out += "+" + std::string(l);
        return out;
    };
    check("a choice by its start", one("status", "d"), "-status: reading # now+status: done # now");
    check("none there is", one("status", "finished"), "(\xE2\x80\x9C" "finished\xE2\x80\x9D is not one to choose: to read, reading or done)");
    check("as it was", one("status", "reading"), "");
    check("a number where nothing says what it is", one("rating", "5"), "-rating: 4+rating: 5");
    check("text there too", one("rating", "high"), "-rating: 4+rating: high");
    check("a new one, a day by a word", one("printed", "fri"), "+printed: 2026-12-25");
    check("links", one("see", "Groups, [[Rings, fields]]"), "+see: [[[Groups]], \"[[Rings, fields]]\"]");
    check("tags", one("tags", "#cs, new"), "-tags: [paper, cs]+tags: [cs, new]");
    check("taken out", one("rating", " "), "-rating: 4");
    check("lines of its own", one("map", "x"), "(\xE2\x80\x9Cmap\xE2\x80\x9D has lines of its own that are no values: change it in the note)");
    check("not to be typed", one("changed", "x"), "(That is when the note was last written)");
    check("like the others in its column", cell("A\n", row, name("met"), "+1d", {}, NotePropType::kDate), "---\nmet: 2026-12-25\n---\n\nA\n");
    check("text among those", cell("A\n", row, name("met"), "never", {}, NotePropType::kDate), "---\nmet: never\n---\n\nA\n");
    const NoteField f = note_field(text, row, name("tags"), types);
    check("as it is typed", f.typed() + (f.type.many ? " many" : ""), "paper, cs many");
    check("what is wrong", note_field("---\nstatus: x\n---\n", row, name("status"), types).wrong, "\xE2\x80\x9Cx\xE2\x80\x9D is not one to choose: to read, reading or done");

    const std::string thesis = kThesis;
    NoteQueryAnswer::Row head;
    head.said = "Method", head.line = 2, head.level = 2;
    check("a heading's own", cell(thesis, head, name("status", "outline:"), "done").substr(thesis.find("- status"), 23), "- status: done  # soon\n");
    check("its note's", cell(thesis, head, name("note.status", "outline:"), "x").substr(0, 13), "---\nstatus: x");
    check("not the heading", cell(thesis, head, name("text", "outline:"), "x"), "(A heading is changed in the note's text)");
    head.said = "Gone";
    check("one gone", cell(thesis, head, name("status", "outline:"), "done"), "(That heading has changed in its note)");
}

static void test_task_cells() {
    const std::string line = "- [ ] Write it up due:2026-12-20 effort:1h30m #urgent";
    NoteQueryAnswer::Row row;
    row.said = "Write it up #urgent", row.due = "2026-12-20", row.task = row.line = 0;
    const auto one = [&](const std::string& column, const std::string& typed) { return cell(line, row, name(column, "tasks:"), typed); };
    check("due", one("due", "fri"), "- [ ] Write it up due:2026-12-25 effort:1h30m #urgent");
    check("not due", one("due", ""), "- [ ] Write it up effort:1h30m #urgent");
    check("no day", one("due", "soon"), "(\xE2\x80\x9Csoon\xE2\x80\x9D is no date: 2026-01-20, today, fri, +3d or jan 20)");
    check("effort", one("effort", "2h"), "- [ ] Write it up due:2026-12-20 effort:2h #urgent");
    check("a time", one("at", "14:00") + one("at", "fri 9:30").substr(line.size()), line + " at:14:00 at:2026-12-25T09:30");
    check("repeats", one("repeat", "every 2 weeks").substr(line.size()) + one("repeat", "after:month").substr(line.size()), " every:2weeks after:month");
    check("no way to", one("repeat", "sometimes"), "(\xE2\x80\x9Csometimes\xE2\x80\x9D is no way to repeat: every:week, every:mon,thu or after:2weeks)");
    check("an id", one("id", "up").substr(line.size()) + one("id", "two words"), " id:up(An id is one word, of letters, digits and - _ . /)");
    check("done", one("done", "y"), "- [x] Write it up due:2026-12-20 effort:1h30m #urgent");
    check("text around its words", one("text", "x"), "(Its text has words like due: in the middle: change it in the note)");
    NoteQueryAnswer::Row plain;
    plain.said = "Read", plain.due = "2026-12-20", plain.task = plain.line = 1;
    const std::string two = "---\nstatus: a\n---\n* [ ]  Read due:2026-12-20\n";
    check("its text", cell(two, plain, name("text", "tasks:"), "Read twice"), "---\nstatus: a\n---\n* [ ]  Read twice due:2026-12-20\n");
    check("its note's property", cell(two, plain, name("status", "tasks:"), "b"), "---\nstatus: b\n---\n* [ ]  Read due:2026-12-20\n");
    plain.said = "Red";
    check("changed since", cell(two, plain, name("due", "tasks:"), "fri"), "(That task has changed in its note)");
}

static void test_rows() {
    NoteQueryAnswer a;
    a.rows.resize(3);
    const auto said = [&](const std::vector<std::string>& folded) {
        std::string out;
        for (const NoteTableLine& l : note_table_lines(a, folded)) out += l.heading() ? "<" + a.groups[l.group].said + (l.folded ? ">+ " : "> ") : std::to_string(l.row) + " ";
        return out;
    };
    check("in no groups", said({"x"}), "0 1 2 ");
    a.groups = {{"To read", {0, 2}}, {"", {1, 2}}};
    check("under their groups", said({}), "<To read> 0 2 <> 1 2 ");
    check("one folded", said({"to read"}) + said({""}), "<To read>+ <> 1 2 <To read> 0 2 <>+ ");
    const NoteQuery::Name tags = name("tags"), any = name("x");
    check("cells", note_cell_text({note_value("2026-12-30")}, any, kToday) + ";" + note_cell_text({note_value("2027-01-02T14:30")}, any, kToday) + ";" + note_cell_text({note_value("on")}, any, kToday) + ";" + note_cell_text({note_value("[[Groups]]"), note_value("4")}, any, kToday) + ";" + note_cell_text({note_value("cs")}, tags, kToday),
          "Dec 30;Jan 2 2027, 14:30;yes;Groups, 4;#cs");
}

int main() {
    test_lines();
    test_filter();
    test_views();
    test_outline();
    test_cells();
    test_task_cells();
    test_rows();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}
