// A note's properties (src/editor/noteprops.hpp): front matter read as they
// are written in it (notemd.hpp's part), the types Properties.md gives, a
// value held against its type, one typed in a few letters, and a property
// put into a note's text, changed there and taken out, with all else in it
// left as it was.
#include <cstdio>
#include <string>
#include <vector>

#include "noteprops.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// "name=value|value" of each; [] a list, {} nested, @line-end.
static std::string props(const std::string& text) {
    std::string out;
    for (const NoteProp& p : note_read(text).front.props) {
        out += (out.empty() ? "" : "; ") + p.name + "=";
        for (size_t k = 0; k < p.values.size(); ++k) out += (k ? "|" : "") + p.values[k];
        out += (p.list ? " []" : "") + std::string(p.nested ? " {}" : "") + " @" + std::to_string(p.line) + "-" + std::to_string(p.end);
    }
    return out;
}
static std::string fm(const std::string& lines) { return "---\n" + lines + "---\nText\n"; }

static void read() {
    check("plain ones", props(fm("status: reading\nrating: 4\nempty:\n")), "status=reading @1-2; rating=4 @2-3; empty= @3-4");
    check("a list", props(fm("authors: [Lamport, \"Shostak, R.\", 'Pease']\n")), "authors=Lamport|Shostak, R.|Pease [] @1-2");
    check("a list of lines", props(fm("authors:\n  - Lamport\n  - \"Pease: M.\"\n\nyear: 1982\n")), "authors=Lamport|Pease: M. [] @1-4; year=1982 @5-6");
    check("comments", props(fm("# of the paper\nyear: 1982  # printed\ncolour: \"#fff\"\nissue: C#\n")), "year=1982 @2-3; colour=#fff @3-4; issue=C# @4-5");
    check("a link, and several", props(fm("paper: [[Groups]]\nsee: [[A]], [[B|the b]]\nall: [[[A]], [[B]]]\n")), "paper=[[Groups]] @1-2; see=[[A]]|[[B|the b]] [] @2-3; all=[[A]]|[[B]] [] @3-4");
    check("quotes inside", props(fm("a: \"say \\\"x\\\"\"\nb: 'it''s'\nc: it's\n")), "a=say \"x\" @1-2; b=it's @2-3; c=it's @3-4");
    check("what is no value", props(fm("map:\n  a: 1\ntext: |\n  more\nflow: {a: 1}\nopen: [a\n")), "map= {} @1-3; text= {} @3-5; flow= {} @5-6; open= [] {} @6-7");
    check("tags, any way", props(fm("tags: #paper reading\naliases: BFT, Byzantine\n")), "tags=paper|reading [] @1-2; aliases=BFT|Byzantine [] @2-3");
    check("windows' lines", props("---\r\na: 1\r\nb: [x, y]\r\n---\r\n"), "a=1 @1-2; b=x|y [] @2-3");
    check("none", props("status: reading\n"), "");
    // Their links are the note's.
    std::string links;
    const std::string text = fm("paper: [[Groups#Order|o]]\nmore:\n  - \"[[Rings]]\"\n") + "[[Fields]]\n";
    for (const NoteLink& l : note_read(text).links) links += l.target + "#" + l.heading + "@" + std::to_string(l.line) + "=" + text.substr(l.name_from, l.name_to - l.name_from) + " ";
    check("links", links, "Groups#Order@1=Groups Rings#@3=Rings Fields#@6=Fields ");
}

static void types() {
    const std::string text = "# Properties\n\n- status: choice (to read, reading, done)\n- Rating: number\n- due date: date\n- read: yes/no\n- see: links\n- odd: nmber\n- pick: choice\n- rating: text\n";
    std::vector<NotePropMistake> wrong;
    std::string out;
    for (const auto& [name, t] : note_prop_types(text, &wrong)) out += name + ": " + note_prop_type_text(t) + "\n";
    check("types", out, "due date: date\nrating: number\nread: yes/no\nsee: links\nstatus: choice (to read, reading, done)\n");
    out.clear();
    for (const NotePropMistake& m : wrong) out += std::to_string(m.line) + " " + m.why + "\n";
    check("mistakes", out,
          "7 \xE2\x80\x9Cnmber\xE2\x80\x9D is no type: one of text, list, number, date, yes/no, choice (a, b, c), link, links\n"
          "8 a choice needs what there is to choose from: choice (to read, reading, done)\n9 rating has a type above\n");
    check("one changed", note_prop_types_put("- a: text\n- B: number\n\nMore\n", "b", {NotePropType::kDate, false, {}}), "- a: text\n- B: date\n\nMore\n");
    check("one added", note_prop_types_put("- a: text\n\nMore\n", "b", {NotePropType::kChoice, false, {"x", "y"}}), "- a: text\n- b: choice (x, y)\n\nMore\n");
    check("none there", note_prop_types_put("Words", "b", {NotePropType::kLink, true, {}}), "Words\n\n- b: links\n");
    const std::string fresh = note_prop_types_put("", "b", {NotePropType::kNumber, false, {}});
    check("a new one", std::to_string(note_prop_types(fresh).size()) + (fresh.ends_with("- b: number\n") ? " ends" : " no"), "1 ends");
}

static std::string kind(const std::string& s) {
    static const char* const kNames[] = {"any", "text", "number", "date", "yesno", "choice", "link"};
    const NoteValue v = note_value(s);
    return std::string(kNames[v.kind]) + (v.kind == NotePropType::kLink ? " " + v.text : "");
}
static std::string typed(const std::string& s, const NotePropType& t) {
    std::string out, why;
    return note_prop_typed(s, t, "2026-12-24", &out, &why) ? out : "no: " + why;
}
static std::string wrong(const std::vector<std::string>& values, const NotePropType& t) {
    NoteProp p;
    p.values = values;
    return note_prop_wrong(p, t);
}

static void values() {
    check("a number", kind("4.5") + " " + kind("-3") + " " + kind("1e3") + " " + kind("4 stars") + " " + kind("nan"), "number number number text text");
    check("a date", kind("2026-02-29") + " " + kind("2028-02-29") + " " + kind("2026-01-20T14:00") + " " + kind("2026-01-20 25:00"), "text date date text");
    check("yes and no", kind("yes") + " " + kind("False") + " " + kind("y"), "yesno yesno text");
    check("a link", kind("[[a/Groups#Order|o]]") + " " + kind("[[a]] and"), "link a/Groups#Order text");
    const NotePropType date{NotePropType::kDate, false, {}}, num{NotePropType::kNumber, false, {}}, yes{NotePropType::kYesNo, false, {}}, link{NotePropType::kLink, false, {}},
        pick{NotePropType::kChoice, false, {"to read", "reading", "done"}};
    check("days", typed("today", date) + " " + typed("tom", date) + " " + typed("fri", date) + " " + typed("thu", date) + " " + typed("+3", date) + " " + typed("+2w", date) + " " + typed("-1m", date),
          "2026-12-24 2026-12-25 2026-12-25 2026-12-31 2026-12-27 2027-01-07 2026-11-24");
    check("a day of a month", typed("jan 20", date) + " " + typed("20 january 2027", date) + " " + typed("2026-01-20", date), "2026-01-20 2027-01-20 2026-01-20");
    check("a month's end", note_months_after("2026-01-31", 1) + " " + note_months_after("2028-02-29", 12) + " " + note_months_after("2026-03-31", -13), "2026-02-28 2029-02-28 2025-02-28");
    check("no day", typed("someday", date), "no: \xE2\x80\x9Csomeday\xE2\x80\x9D is no date: 2026-01-20, today, fri, +3d or jan 20");
    check("a choice by its start", typed("d", pick) + " " + typed("READING", pick) + " " + typed("x", pick), "done reading no: \xE2\x80\x9Cx\xE2\x80\x9D is not one to choose: to read, reading or done");
    check("yes, and a link", typed("y", yes) + " " + typed("off", yes) + " " + typed("Groups", link) + " " + typed("[[Groups]]", link), "yes no [[Groups]] [[Groups]]");
    check("wrong ones", wrong({"high"}, num) + "; " + wrong({"soon"}, date) + "; " + wrong({"4"}, num) + "; " + wrong({"1", "2"}, num),
          "\xE2\x80\x9Chigh\xE2\x80\x9D is no number; \xE2\x80\x9Csoon\xE2\x80\x9D is no date (2026-01-20); ; It has one value, not 2 (number)");
    check("names", note_prop_name_wrong("due date") + "|" + (note_prop_name_wrong("a: b").empty() ? "" : "no") + "|" + (note_prop_name_wrong("- a").empty() ? "" : "no") + "|" + (note_prop_name_wrong("a'").empty() ? "" : "no"), "|no|no|no");
}

static std::string put(std::string text, const std::string& name, const std::vector<std::string>& v, bool list = false) {
    const NotePropEdit e = note_prop_put(text, name, v, list);
    return text.replace(e.from, e.to - e.from, e.put);
}
static std::string drop(std::string text, const std::string& name) {
    const NotePropEdit e = note_prop_drop(text, name);
    return text.replace(e.from, e.to - e.from, e.put);
}

static void edits() {
    check("changed", put(fm("a: 1  # one\nb: 2\n"), "A", {"3"}), fm("a: 3  # one\nb: 2\n"));
    check("given one", put(fm("a:\nb: 2\n"), "a", {"3"}), fm("a: 3\nb: 2\n"));
    check("given one before a comment", put(fm("a: # what\n"), "a", {"3"}), fm("a: 3 # what\n"));
    check("emptied", put(fm("a: 1\n"), "a", {}), fm("a:\n"));
    check("added at the end", put(fm("a: 1\n"), "b", {"x"}), fm("a: 1\nb: x\n"));
    check("with no front matter", put("# Title\n", "b", {"x"}), "---\nb: x\n---\n\n# Title\n");
    check("in an empty note", put("", "b", {"x"}), "---\nb: x\n---\n");
    check("a list made", put(fm("a: x\n"), "a", {"x", "y, z"}), fm("a: [x, \"y, z\"]\n"));
    check("a list of one", put(fm("a: 1\n"), "tags", {"x"}, true), fm("a: 1\ntags: [x]\n"));
    check("a list of lines kept so", put(fm("a:\n  - x\n  - y\nb: 1\n"), "a", {"x", "z"}), fm("a:\n  - x\n  - z\nb: 1\n"));
    check("and emptied", put(fm("a:\n  - x\nb: 1\n"), "a", {}), fm("a:\nb: 1\n"));
    check("quoted where it must be", put(fm("a: 1\n"), "a", {"x: \"y\" # z"}), fm("a: \"x: \\\"y\\\" # z\"\n"));
    check("a link as it is", put(fm("a: 1\n"), "a", {"[[Groups]]"}), fm("a: [[Groups]]\n"));
    check("windows' lines", put("---\r\na: 1\r\n---\r\n", "b", {"2"}), "---\r\na: 1\r\nb: 2\r\n---\r\n");
    // What is written is what is read.
    for (const char* v : {"plain", "a: b", "- x", "#tag", "it's", "\"q\"", "a # b", "[x]", "{y}", "back\\slash", "\\", "ends:", "*", "yes", "\xC3\xA9t\xC3\xA9", "a, b", "[[G]], x"}) {
        for (const bool list : {false, true}) {
            const std::vector<NoteProp> p = note_read(put(fm("z: 1\n"), "a", {v, "w"}, list)).front.props;
            check("read back in a list", p.size() == 2 && p[1].values.size() == 2 ? p[1].values[0] : "?", v);
            const std::vector<NoteProp> q = note_read(put(fm("a:\n  - 1\n"), "a", {v}, list)).front.props;
            check("read back on a line", q.size() == 1 && q[0].values.size() == 1 ? q[0].values[0] : "?", v);
        }
        const std::vector<NoteProp> p = note_read(put(fm("z: 1\n"), "a", {v})).front.props;
        check("read back", p.size() == 2 && p[1].values.size() == 1 ? p[1].values[0] : "?", v);
    }
    check("taken out", drop(fm("a: 1\nb:\n  - x\nc: 2\n"), "b"), fm("a: 1\nc: 2\n"));
    check("the last one, and the front matter with it", drop("---\na: 1\n---\n\n# T\n", "a"), "# T\n");
    check("but not a comment there", drop(fm("# why\na: 1\n"), "a"), fm("# why\n"));
    check("one that is not there", drop(fm("a: 1\n"), "b"), fm("a: 1\n"));
}

int main() {
    read();
    types();
    values();
    edits();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}
