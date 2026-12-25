// A note's Markdown read (src/editor/notemd.hpp): its front matter, links,
// tags, tasks, math, callouts and cells, each where it is in the text; what
// is code, a comment or an address read as none of them; lists, quotes and
// what is not closed; and big notes made to be slow, read in time.
#include <cstdio>
#include <string>

#include "notemd.hpp"
#include "slowdown.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Each kind on one line, its places shown as the text there.
static std::string at(const std::string& s, u32 from, u32 to) { return from <= to && to <= s.size() ? s.substr(from, to - from) : "?"; }
static void add(std::string& out, const std::string& one) { out += (out.empty() ? "" : " | ") + one; }
static std::string links(const std::string& s) {
    std::string out;
    for (const NoteLink& l : note_read(s).links) {
        std::string one = std::to_string(l.line) + (l.embed ? "!" : l.wiki ? "" : "~") + l.target + (l.heading.empty() ? "" : "#" + l.heading) + (l.text.empty() ? "" : " (" + l.text + ")");
        if (at(s, l.name_from, l.name_to) != l.target) one += " NAME AT " + at(s, l.name_from, l.name_to);
        const std::string all = at(s, l.from, l.to);
        if (all.empty() || (all[0] != '[' && all[0] != '!') || all[0] != (l.embed ? '!' : '[')) one += " AT " + all;
        add(out, one);
    }
    return out;
}
static std::string tags(const std::string& s) {
    std::string out;
    for (const NoteTag& t : note_read(s).tags) {
        add(out, std::to_string(t.line) + t.name + (t.front ? "^" : ""));
        if (at(s, t.from, t.to) != (t.front ? "" : "#") + t.name) out += " AT " + at(s, t.from, t.to);
    }
    return out;
}
static std::string tasks(const std::string& s) {
    std::string out;
    for (const NoteTask& t : note_read(s).tasks) {
        add(out, std::to_string(t.line) + "+" + std::to_string(t.indent) + (t.done ? " x " : " o ") + t.text + (t.due.empty() ? "" : " @" + t.due));
        if (const std::string m = at(s, t.mark - 1, t.mark + 2); m != "[ ]" && m != "[x]" && m != "[X]") out += " AT " + m;
    }
    return out;
}
// What each word of a task's line says, and what is left of it.
static std::string words(const std::string& s) {
    std::string out;
    for (const NoteTask& t : note_read(s).tasks) {
        std::string says = t.text + " |";
        for (const NoteTaskWord& w : t.words) says += " " + std::to_string(w.kind) + "<" + at(s, w.from, w.to) + ">";
        for (const std::string& n : t.needs) says += " needs " + n;
        if (t.effort) says += " " + std::to_string(t.effort) + " min";
        if (!t.at.empty()) says += " at " + t.at;
        if (t.streak >= 0) says += " " + std::to_string(t.streak) + " in a row";
        add(out, says + " .." + at(s, t.end > 3 ? t.end - 3 : 0, t.end));
    }
    return out;
}
static std::string math(const std::string& s) {
    std::string out;
    for (const NoteMath& m : note_read(s).math) add(out, std::to_string(m.line) + (m.block ? "B " : " ") + m.tex + " <" + at(s, m.from, m.to) + ">");
    return out;
}
static std::string callouts(const std::string& s) {
    std::string out;
    for (const NoteCallout& c : note_read(s).callouts)
        add(out, std::to_string(c.line) + "-" + std::to_string(c.end) + " " + c.kind + (c.fold ? std::string(1, c.fold) : "") + (c.title.empty() ? "" : ": " + c.title));
    return out;
}
static std::string cells(const std::string& s) {
    std::string out;
    for (const NoteCell& c : note_read(s).cells)
        add(out, std::to_string(c.line) + "-" + std::to_string(c.end) + " " + c.lang + (c.closed ? "" : " open") + (c.output() ? " out" : "") + " {" + note_cell_code(s, c) + "}");
    return out;
}
static std::string verbatim(const std::string& s) {
    std::string out;
    for (const auto& [from, to] : note_read(s).verbatim) add(out, s.substr(from, to - from));
    return out;
}
static std::string headings(const std::string& s) {
    std::string out;
    for (const NoteHeading& h : note_read(s).headings) add(out, std::to_string(h.line) + " " + std::to_string(h.level) + " " + h.text);
    return out;
}
static std::string front(const std::string& s) {
    const NoteFront f = note_read(s).front;
    std::string out = std::to_string(f.lines) + " " + f.date;
    for (const std::string& a : f.aliases) out += " <" + a + ">";
    return out;
}

static void test_front() {
    const std::string one = "---\ntags: [math, \"linear algebra\", '#cs/pl'] # mine\naliases: [Compilers, \"COP 4020, notes\"]\ndate: 2026-12-18 # begun\ntitle: x\n---\n#tag\n";
    check("a list in brackets", front(one), "6 2026-12-18 <Compilers> <COP 4020, notes>");
    check("its tags, then the text's", tags(one), "1math^ | 1linear^ | 1algebra^ | 1cs/pl^ | 6tag");
    const std::string two = "---\r\ntags:\r\n  - one\r\n  - two/three\r\naliases:\r\n- A note, too\r\ndate: soon\r\n---\r\n\r\n[[x]]";
    check("a list of lines, and a CRLF file", front(two), "8  <A note, too>");
    check("their tags", tags(two), "2one^ | 3two/three^");
    check("the text after them", links(two), "9x");
    check("without brackets", tags("---\ntags: a, b c\n---\n"), "1a^ | 1b^ | 1c^");
    check("what another key holds is its own", tags("---\nplot:\n  tags: x\nother:\n  - y\n---\n"), "");
    check("a rule and another further down", front("---\nJust words\n---\n"), "0 ");
    check("not closed", front("---\ntags: a\n"), "0 ");
    check("not at the top", front("\n---\ntags: a\n---\n"), "0 ");
    check("empty", front("---\n---\n#a"), "2 ");
    check("a byte order mark", tags("\xEF\xBB\xBF---\ntags: a\n---\n"), "1a^");
}

static void test_links() {
    check("a note", links("See [[Compilers]] and [[a/b c]]."), "0Compilers | 0a/b c");
    check("its heading, and what it shows", links("[[Note#Some Heading|here]] [[Note|there]] [[#Below]]"), "0Note#Some Heading (here) | 0Note (there) | 0#Below");
    check("embedded", links("![[Note]] ![[pic.png|480]] a![[b]]"), "0!Note | 0!pic.png (480) | 0!b");
    check("in a table, its bar escaped", links("| a | b |\n|---|---|\n| [[Note\\|text]] | [[x]] |"), "2Note (text) | 2x");
    check("spaces inside", links("[[ Note # Head | t ]]"), "0Note#Head (t)");
    check("not links", links("[[]] [[ ]] [[a\nb]] [[a] [[|x]] \\[[no]] [a] (b)"), "");
    check("the inner of two", links("[[a [[b]]"), "0b");
    check("Markdown's", links("[text](a%20b.md#part \"title\") ![alt](pic.png) [w](https://x.org/#y)"), "0~a%20b.md#part (text) | 0!pic.png (alt) | 0~https://x.org/#y (w)");
    check("in < >, with brackets, a picture that is a link", links("[a](<b c.md>) [d](e_(f).md) [![i](j.png)](k.md)"), "0~b c.md (a) | 0~e_(f).md (d) | 0~k.md (![i](j.png)) | 0!j.png (i)");
    check("over two lines", links("> [two\n> lines](x.md)"), "0~x.md (two\nlines)");
    check("defined below", links("[a][r]\n\n[r]: other.md\n[^1]: not this\n"), "2~other.md (r)");
    check("in emphasis, a heading, a list, a quote", links("**[[a]]**\n# [[b]]\n- [[c]]\n  1. [[d]]\n> [[e]]\n"), "0a | 1b | 2c | 3d | 4e");
    check("not in code", links("`[[a]]` ``[[b]] ` `` [[c]]\n\n    [[d]]\n\n```\n[[e]]\n```\n~~~x\n[[f]]\n~~~\n[[g]]"), "0c | 10g");
    check("a ` alone is a `", links("a ` b [[c]]"), "0c");
    check("code over two lines", links("`a\n[[b]]` [[c]]"), "1c");
    check("not in comments or <pre>", links("a <!-- [[b]] --> [[c]]\n\n<!-- [[d]]\n\n[[e]] -->\n[[f]]\n<pre>\n[[g]]\n</pre>\n[[h]]"), "0c | 5f | 9h");
    check("not in math", links("$[[a]]$ [[b]]"), "0b");
    NoteLink l;
    l.target = "mailto:x@y.z";
    check("outside", l.outside() ? "yes" : "no", "yes");
    l.target = "c:/x.md";
    check("a drive is not", l.outside() ? "yes" : "no", "no");
}

static void test_tags() {
    check("in text", tags("#one and #two/three, (#four) #five."), "0one | 0two/three | 0four | 0five");
    check("not tags", tags("# Heading\nC# a#b #12 #2026-01 https://x.org/#frag \\#no `#no` #\n[t](#part) &#35;"), "");
    check("a letter somewhere", tags("#4020 #cop4020 #4k"), "0cop4020 | 0""4k");
    check("other languages", tags("#\xC3\xA9t\xC3\xA9 #\xE6\x95\xB0\xE5\xAD\xA6 #a\xE2\x80\x94""b"), "0\xC3\xA9t\xC3\xA9 | 0\xE6\x95\xB0\xE5\xAD\xA6 | 0a");
    check("slashes", tags("#a/ #a//b #/a #a/b/c"), "0a | 0a | 0a/b/c");
    check("in a heading, a list, a task", tags("## About #x\n- #y\n- [ ] do #z\n"), "0x | 1y | 2z");
    check("not in an HTML tag", tags("<a href=\"x\" title=\" #no\">#yes</a>"), "");
    check("not in a fence", tags("```sh\n#!/bin/sh\n#no\n```\n#yes"), "4yes");
}

static void test_tasks() {
    check("open and done", tasks("- [ ] Read chapter 4 due:2026-01-20\n- [x] Buy milk\n* [X] a\n1. [ ] b\n"), "0+0 o Read chapter 4 @2026-01-20 | 1+0 x Buy milk | 2+0 x a | 3+0 o b");
    check("one under another", tasks("- [ ] a\n  - [ ] b\n\t- [x] c\n\n  - [ ] d\n"), "0+0 o a | 1+2 o b | 2+4 x c | 4+2 o d");
    check("due in the middle", tasks("- [ ] a due:2026-02-28 #x b\n- [ ] (due:2026-02-28)\n- [ ] due:2026-02-28."), "0+0 o a #x b @2026-02-28 | 1+0 o (due:2026-02-28) | 2+0 o . @2026-02-28");
    check("not a day", tasks("- [ ] a due:2026-02-30\n- [ ] b due:tomorrow\n- [ ] overdue:2026-01-01"), "0+0 o a due:2026-02-30 | 1+0 o b due:tomorrow | 2+0 o overdue:2026-01-01");
    check("the words of one", words("- [ ] Scales every:day due:2026-01-20 done:2026-01-19 streak:12 effort:1h30m \r\n"), "Scales | 1<every:day> 0<due:2026-01-20> 2<done:2026-01-19> 3<streak:12> 6<effort:1h30m> 90 min 12 in a row ..30m");
    check("in the middle, and a full stop", words("- [ ] Write id:lexer the needs:a,B/2 lexer (effort:2h), after:3days."), "Write the lexer (effort:2h),. | 4<id:lexer> 5<needs:a,B/2> 1<after:3days> needs a needs B/2 ..ys.");
    check("the first of a kind, but all it needs", words("- [ ] a id:x id:y needs:p needs:q effort:5m effort:6m"), "a id:y effort:6m | 4<id:x> 5<needs:p> 5<needs:q> 6<effort:5m> needs p needs q 5 min ..:6m");
    check("a state, one of them", words("- [ ] a state:in-lab state:x b state:"), "a state:x b state: | 8<state:in-lab> ..te:");
    check("none of them", words("- [ ] every:fortnight every: after:monday needs:a,,b id:a+b effort:0m effort:long streak:-1 streak: done:today"), "every:fortnight every: after:monday needs:a,,b id:a+b effort:0m effort:long streak:-1 streak: done:today | ..day");
    check("when to work on it", words("- [ ] a at:2026-01-18T14:00 due:2026-01-20\n- [ ] b at:14:00.\n- [ ] c at:2026-01-18"),
          "a | 7<at:2026-01-18T14:00> 0<due:2026-01-20> at 2026-01-18T14:00 ..-20 | b. | 7<at:14:00> at 14:00 ..00. | c | 7<at:2026-01-18> at 2026-01-18 ..-18");
    check("no such time", words("- [ ] at:25:00 at:2026-02-30 at:home at: meet at:2026-01-18T9 x"), "at:25:00 at:2026-02-30 at:home at: meet at:2026-01-18T9 x | ..9 x");
    check("nothing else", words("- [ ] due:2026-01-20"), " | 0<due:2026-01-20> ..-20");
    std::string rules;
    for (const char* r : {"every:day", "every:2weeks", "Every:Month@31", "every:year@29", "every:mon,thu", "every:weekday", "after:10days", "every:sunday", "every:0days", "every:1000days", "every:month@32", "every:month@0", "every:day@3", "after:month@3", "every:mon,", "every:2mon", "every:weeksx", "every", "due:day"}) {
        const std::optional<NoteRepeat> n = note_repeat(r);
        rules += n ? std::to_string(n->n) + (n->after ? "a" : "e") + std::to_string(n->unit) + "/" + std::to_string(n->days) + "/" + std::to_string(n->on) + " " : "- ";
    }
    check("how they repeat", rules, "1e0/0/0 2e1/0/0 1e2/0/31 1e3/0/29 1e4/18/0 1e4/62/0 10a0/0/0 1e4/1/0 - - - - - - - - - - - ");
    std::string efforts;
    for (const char* e : {"45m", "2h", "1h30m", "1.5h", "0.25h", "90min", "1h30", "h", "1.h", "30m1h", "1h1h", "99999h", "", "-1h"}) efforts += std::to_string(note_effort(e)) + " ";
    check("efforts", efforts, "45 120 90 90 15 90 0 0 0 0 0 0 0 0 ");
    check("in a quote", tasks("> - [ ] a\n> - [x] b"), "0+0 o a | 1+0 x b");
    check("not tasks", tasks("- [] a\n- [y] b\n[ ] c\n- [ ](x)\n    \n```\n- [ ] d\n```"), "");
    check("empty", tasks("- [ ]\n- [x] "), "0+0 o  | 1+0 x ");
    check("days", std::string(note_date("2028-02-29") ? "y" : "n") + (note_date("2026-02-29") ? "y" : "n") + (note_date("2026-13-01") ? "y" : "n") + (note_date("2026-1-01") ? "y" : "n"), "ynnn");
}

static void test_math() {
    check("in the line", math("so $x^2$ and $$y$$ and \\(z\\)"), "0 x^2 <$x^2$> | 0 y <$$y$$> | 0 z <\\(z\\)>");
    check("not math", math("$5 and $6\n\n\\$x$\n\n$ y$\n\n`$a$` $b"), "");
    check("on lines of its own", math("a\n$$\n\\frac{a}{b}\n+ 1\n$$\n[[b]]"), "1B \\frac{a}{b}\n+ 1 <$$\n\\frac{a}{b}\n+ 1\n$$>");
    check("the text goes on after it", links("$$\n[[a]]\n$$\n[[b]]"), "3b");
    check("one line", math("$$ a $$\n\\[ b \\]"), "0B a <$$ a $$> | 1B b <\\[ b \\]>");
    check("not closed", math("$$\na\n\nb $$"), "");
    check("in a quote", math("> $$\n> a\n> $$\n"), "0B a <$$\n> a\n> $$>");
    check("in code's marks", math("$`a_b`$"), "0 a_b <$`a_b`$>");
}

static void test_callouts() {
    check("kinds", callouts("> [!note]\n> a\n\n> [!Definition] A *group*\n> b\n> c\nd\n\n> [!warning]- Shut\n"), "0-2 note | 3-6 definition: A *group* | 8-9 warning-: Shut");
    check("one in another", callouts("> [!note] a\n> > [!tip] b\n> > c\n> d\n"), "0-4 note: a | 1-3 tip: b");
    check("not callouts", callouts("> a\n> [!note]\n\n[!note]\n\n> [!note](x)\n\n> [!]\n"), "");
    check("what is in it is read", links("> [!note] [[a]]\n> [[b]]"), "0a | 1b");
}

static void test_cells() {
    check("a cell", cells("```python\nx = 1\n\nprint(x)\n```\na\n```\nplain\n```"), "0-5 python {x = 1\n\nprint(x)\n} | 6-9  {plain\n}");
    check("what follows its language", cells("~~~~ C++ {fast}\na\n~~~\n~~~~\n"), "0-4 c++ {a\n~~~\n}");
    check("not closed", cells("```r\na\nb"), "0-3 r open {a\nb}");
    check("its output", cells("```python\n1\n```\n```output\n1\n```\n"), "0-3 python {1\n} | 3-6 output out {1\n}");
    check("in a list", cells("- a\n  ```sh\n  ls\n    -l\n  ```\n- b\n"), "1-5 sh {ls\n  -l\n}");
    check("right after a bullet", cells("- ```sh\n  ls\n  ```\n"), "0-3 sh {ls\n}");
    check("in a quote", cells("> ```sh\n> ls\n> > x\n> ```\n"), "0-4 sh {ls\n> x\n}");
    check("ended by its quote", cells("> ```sh\n> ls\na"), "0-2 sh open {ls\n}");
    check("ended by its list", cells("- ```sh\n  ls\na\n"), "0-2 sh open {ls\n}");
    check("not a cell", cells("``` a ` b\n    ```\n"), "");
    check("empty", cells("```sh\n```"), "0-2 sh {}");
    check("at the end", cells("```sh"), "0-1 sh open {}");
}

static void test_headings() {
    check("with #s", headings("# One\n## Two ##\n###Three\n#### C#\n# #\n#"), "0 1 One | 1 2 Two | 3 4 C# | 4 1  | 5 1 ");
    check("underlined", headings("One\n===\nTwo\nlines\n---\n\n---\n- a\n---\n"), "0 1 One | 2 2 Two lines");
    check("not in code", headings("```\n# a\n```\n\n    # b\n# c"), "5 1 c");
}

// (A file made so that a reader that looks ahead again and again never ends.)
// What each line is: a letter for its kind (and a heading's level), its
// quotes, its depth in lists, what starts there, and where its text does.
static std::string lines(const std::string& s) {
    static const char* const kKinds[] = {"_", "t", "h", "=", "-", "f", "c", "F", "i", "m", "H", "d", "y"};
    std::string out;
    std::vector<NoteCallout> callouts;
    for (const NoteLine& l : note_lines(s, &callouts)) {
        std::string one = kKinds[l.kind] + (l.level ? std::to_string(l.level) : "") + std::string(l.quote, '>') + std::string(l.depth, '.') + (l.item ? "*" : "") + (l.box != ~0u ? "x" : "") + (l.title ? "!" : "");
        if (l.callout >= 0) one += callouts[static_cast<size_t>(l.callout)].kind;
        if (l.text) one += std::to_string(l.text);
        one += "@" + std::to_string(l.head);
        out += (out.empty() ? "" : " ") + one;
    }
    return out;
}
static void test_lines() {
    check("lines: a page", lines("# A\n\ntext\nmore\n---\n\n---\nB\n===\n"), "h1@0 _@1 h2@2 h2@2 =@2 _@5 -@6 h1@7 =@7 _@9");
    check("lines: front matter", lines("---\ntags: a\n---\nb"), "y@0 y@0 y@0 t@3");
    check("lines: lists", lines("- a\n  more\n  1. [x] b\n\n     c\n- d\ne"), "t.*2@0 t.2@0 t..*x9@2 _..@3 t..5@4 t.*2@5 t.@5");
    check("lines: a list's code", lines("- ```py\n  x\n  ```\n\n      code"), "f.*2@0 c.@0 F.@0 _.@3 i.6@4");
    check("lines: quotes and callouts", lines("> a\n>> b\n\n> [!tip] T\n> c\n>\n> - d\ne"), "t>2@0 t>>3@1 _@2 t>!tip2@3 t>tip2@4 _>tip@5 t>.*tip4@6 t@7");
    check("lines: math, HTML, a definition", lines("$$\nx\n\ny\n$$ z\n\n$$\na\n$$\n<!-- b\n\nc -->\n[r]: x.md"), "t@0 t@0 _@2 t@3 t@3 _@5 m@6 m@6 m@6 H@9 H@9 H@9 d@12");
    check("lines: nothing closed", lines("a\n<!-- b\n\nc"), "t@0 H@1 H@1 H@1");
    check("lines: nothing", lines("") + "|" + lines("\n") + "|" + lines("```\n"), "_@0|_@0 _@1|f@0 _@1");
    check("lines: an item just started", lines("- a\n  - \n- b\n  -"), "t.*2@0 t..*3@1 h2.*2@2 =.2@2");
}

static std::string blocks_of(std::string_view text) {
    std::string out;
    for (const NoteBlock& b : note_read(text).blocks) {
        add(out, b.id + " " + std::to_string(b.line) + "-" + std::to_string(b.end) + (b.apart ? " apart" : "") + (b.row ? " row" : "") + ": " + b.text);
        if (text.substr(b.from, b.to - b.from) != "^" + b.id) out += " (not at its place)";
    }
    return out;
}
static std::string around(std::string_view text, u32 line) {
    NoteBlock b;
    if (!note_block_around(text, line, &b)) return "none";
    return b.id + " " + std::to_string(b.line) + "-" + std::to_string(b.end) + (b.apart ? " apart" : "") + " at " + std::to_string(b.from) + ": " + b.text;
}

static void test_blocks() {
    check("a paragraph's, over its lines", blocks_of("a\n\none\ntwo ^x-1\n\nb\n"), "x-1 2-4: one two");
    check("an item's, with what is under it", blocks_of("- one ^a\n  - in\n\n  more\n- two ^b\n\nafter\n"), "a 0-4: one | b 4-5: two");
    check("a task's, and what it says", blocks_of("- [ ] Do it due:2026-01-20 ^t\n") + " / " + note_read("- [ ] Do it due:2026-01-20 ^t\n").tasks[0].text + " / " + std::to_string(note_read("- [ ] Do it ^t\n").tasks[0].end), "t 0-1: Do it due:2026-01-20 / Do it / 11");
    check("a heading's section, its name without it", blocks_of("# A ^h\n\ntext\n\n## B\n\n# C\n") + " / " + note_read("# A ^h\n").headings[0].text, "h 0-6: A / A");
    check("an underlined one's", blocks_of("A ^h\n===\nx\n"), "h 0-3: A");
    check("table rows", blocks_of("| a | b |\n|---|---|\n| one | two ^r |\n| three | ^s |\n|^u|\n"), "r 2-3 row: one \xC2\xB7 two | s 3-4 row: three | u 4-5 row: ");
    check("under a table", blocks_of("x\n\n| a |\n|---|\n| b |\n\n^t\n"), "t 2-5 apart: a --- b");
    check("under a cell, its blank lines too", blocks_of("```c\na\n\nb\n```\n\n^c\n"), "c 0-5 apart: ```c a b ```");
    check("a callout's, by its first line", blocks_of("> [!note] T ^q\n> x\n>\n> y\n\nz\n"), "q 0-4: T");
    check("under a quote", blocks_of("> [!note] T\n> x\n\n^q\n"), "q 0-2 apart: T x");
    check("under nothing", blocks_of("^a\n\n^b\n"), "a 0-1 apart:  | b 2-3 apart: ");
    check("not one", blocks_of("2 ^10\n\nx^a\n\n^a b\n\n`x ^a`\n\n$x ^a$\n\nnote[^a]\n\nx ^a.\n\n    x ^a\n\n```\nx ^a\n```\n"), "");
    std::string req;
    for (const char* id : {"REQ-7", "SYS-UART-012", "FR-2.1", "R2_D-3a", "x-1", "REQ-", "REQ", "-7", "REQ--7", "REQ-7.", "Req-7", "REQ-7ab"})
        if (note_requirement(id)) add(req, id);
    check("a requirement's", req, "REQ-7 | SYS-UART-012 | FR-2.1 | R2_D-3a");
    check("the block a line is in", around("one\ntwo\n\n- a\n  - b\n", 1), " 0-2 at 7: one two");
    check("the innermost item", around("one\ntwo\n\n- a\n  - b\n", 4), " 4-5 at 18: b");
    check("one that has an id", around("one ^x\n", 0), "x 0-1 at 4: one");
    check("a cell: a line for it", around("```c\na\n```\nb\n", 1), " 0-3 apart at 10: c");
    check("a table's id under it", around("| a |\n|---|\n\n^t\n", 0), "t 0-2 apart at 13: a ---");
    check("a blank line", around("a\n\nb\n", 1), "none");
    check("the projects it is for", [] {
        std::string out;
        for (const std::string& c : note_read("---\ncode: [~/Dev/uart, \"my lab\"]\n---\n").front.code) add(out, c);
        return out;
    }(), "~/Dev/uart | my lab");
}

static void test_verbatim() {
    check("code in a line", verbatim("a `b [[c]]` d ``e ` f``"), "`b [[c]]` | ``e ` f``");
    check("a comment, and one of many lines", verbatim("a <!-- b --> c\n\n<!-- d\n\ne -->\nf"), "<!-- b --> | <!-- d\n\ne -->\n");
    check("indented code", verbatim("a\n\n    b\n\nc"), "b");
    check("text", verbatim("a *b* [[c]] $d$\n\n```\ne\n```\n"), "");
}

static void test_slow() {
    const size_t n = 100'000;
    const auto many = [&](const char* s) {
        std::string out;
        while (out.size() < n) out += s;
        return out;
    };
    const u64 t0 = now_ns();
    size_t sum = 0;
    for (const char* s : {"[[", "[", "](", "[a](", "$x", "$$", "$$\n", "`", "` `` ", "<!--", "<a", "\\(", "> ", ">\n", "- ", "#a/", "![[a", "[![a](b)", "[a](b", "```\n", "$`", "\"' ,", "- [ ] due:", "a\n", "[x]: ", "[!a", "\xE2", "<pre>", "^a\n\n", "| ^a |\n^b\n", "- x ^a\n", "  - x ^a\n\n", "# a ^b\n", "```\n```\n^a\n", " ^a", "| x "}) {
        const Note a = note_read(many(s)), b = note_read("> [!a]\n> " + many(s)), c = note_read("---\ntags: " + many(s) + "\n---\n");
        sum += a.links.size() + b.links.size() + c.tags.size();
    }
    const u64 ms = (now_ns() - t0) / 1'000'000;
    if (ms > 10'000 * kSlowdown) check("big notes made to be slow", std::to_string(ms) + " ms", "under " + std::to_string(10 * kSlowdown) + " s");
    (void)sum;
}

int main() {
    test_front();
    test_links();
    test_tags();
    test_tasks();
    test_math();
    test_callouts();
    test_cells();
    test_headings();
    test_blocks();
    test_verbatim();
    test_lines();
    test_slow();
    check("names", std::string(note_title("a/b.c.md")) + " " + std::string(note_title("x.MD")) + (note_file(".md") ? " y" : " n") + (note_file("a.txt") ? "y" : "n") + (note_file(".hidden.md") ? "y" : "n"), "b.c x nnn");
    if (failed == 0) std::printf("notemd ok\n");
    return failed ? 1 : 0;
}
