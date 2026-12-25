// A note as it is shown (src/editor/noteembed.hpp): notes and sections of
// them embedded, in lists and quotes too, with their own pictures, links and
// footnotes; pictures set apart from the text they are among; a note that
// embeds itself, or another that embeds it, which ends; each line's own line
// in the note; and scrambled notes.
#include "noteembed.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <random>
#include <string>

#include "markdown.hpp"
#include "slowdown.hpp"

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:\n%s\n  want:\n%s\n", what.c_str(), got.c_str(), want.c_str());
}

std::map<std::string, std::string> notes = {
    {"Groups.md", "---\ntags: [math]\n---\n# Groups\n\nA group is a set.\n\n## Order\n\nIt divides.\n\n### Proof\n\nBy cosets.\n\n## Uses\n\nMany.\n"},
    {"math/Rings.md", "Two operations. ![](pics/r.png)\nSee [[Groups]] and [fields](Fields.md#top).\n"},
    {"Self.md", "Before\n\n![[Self]]\n"},
    {"A.md", "a ![[B]]\n"},
    {"B.md", "b ![[A]]\n"},
    {"Sections.md", "# One\n\n![[#Two]]\n\n# Two\n\ntwo\n"},
    {"Notes.md", "One[^1] and [a page][p] or [p].\n\n[^1]: Said there.\n[p]: https://b.org\n"},
    {"Cut.md", "# Top\n\nSee[^n].\n\n# End\n\n[^n]: At the end.\n    More.\n"},
    {"Empty.md", "\n"},
    {"Tex.md", "A picture ![[r.png]] here\n"},
};

NoteLookup lookup() {
    NoteLookup at;
    at.note = [](const NoteLink& l, const std::string& in) -> std::string {
        if (l.target.empty()) return in;
        std::string t = l.target;
        if (!note_file(t)) t += ".md";
        for (const std::string& p : {t, "math/" + t})
            if (notes.contains(p)) return p;
        return {};
    };
    at.read = [](const std::string& path, std::string* text) { return *text = notes[path], true; };
    at.file = [](const NoteLink& l, const std::string& in) -> std::string {
        if (l.target == "gone.png") return {};
        if (l.target.find('.') == std::string::npos || note_file(l.target)) return {};
        return l.wiki ? "/n/attachments/" + l.target : "/n/" + note_target_path(l.target, in, "/n");
    };
    at.picture = [](std::string_view p) { return p.ends_with(".png") || p.ends_with(".gif"); };
    return at;
}

std::string shown(const std::string& text, const std::string& in = "Here.md") { return note_shown(text, in, lookup()).text; }

void test_embeds() {
    check("a note, its front matter and its own name's heading gone", shown("Top\n\n![[Groups]]\n\nEnd"),
          "Top\n\n> [!embed]\n> **[Groups](note:Groups.md)**\n>\n> A group is a set.\n>\n> ## Order\n>\n> It divides.\n>\n> ### Proof\n>\n> By cosets.\n>\n> ## Uses\n>\n> Many.\n\nEnd");
    check("a section, with those in it", shown("![[Groups#Order]]"),
          "> [!embed]\n> **[Groups \xE2\x80\xBA Order](note:Groups.md#Order)**\n>\n> It divides.\n>\n> ### Proof\n>\n> By cosets.");
    check("in a sentence", shown("See ![[Empty]] there"), "See\n\n> [!embed]\n> **[Empty](note:Empty.md)**\n>\n> *(nothing in it yet)*\n\nthere");
    check("right under a line", shown("See\n![[Empty]]\nthere"), "See\n\n> [!embed]\n> **[Empty](note:Empty.md)**\n>\n> *(nothing in it yet)*\n\nthere");
    check("in a list", shown("- ![[Empty]]\n- [ ] do\n  1. x ![[Empty]]"),
          "- > [!embed]\n  > **[Empty](note:Empty.md)**\n  >\n  > *(nothing in it yet)*\n- [ ] do\n  1. x\n\n     > [!embed]\n     > **[Empty](note:Empty.md)**\n     >\n     > *(nothing in it yet)*");
    check("in a quote", shown("> a\n> ![[Empty]]"), "> a\n>\n> > [!embed]\n> > **[Empty](note:Empty.md)**\n> >\n> > *(nothing in it yet)*");
    check("in a table and a heading: a link", shown("| a | ![[Empty]] |\n# ![[Empty]]"), "| a | [Empty](note:Empty.md) |\n# [Empty](note:Empty.md)");
    check("its links and pictures are from its own folder", shown("![[Rings]]"),
          "> [!embed]\n> **[Rings](note:math/Rings.md)**\n>\n> Two operations.\n>\n> ![](/n/math/pics/r.png)\n>\n> See [Groups](note:Groups.md) and [fields](note:math/Fields.md#top).");
}

void test_no_end() {
    check("a note in itself", shown(notes["Self.md"], "Self.md"), "Before\n\n[Self](note:Self.md) *(it embeds itself)*\n");
    check("two in each other", shown(notes["A.md"], "A.md"), "a\n\n> [!embed]\n> **[B](note:B.md)**\n>\n> b [A](note:A.md) *(it embeds itself)*\n");
    check("from outside them: once each", shown("![[A]]"), "> [!embed]\n> **[A](note:A.md)**\n>\n> a\n>\n> > [!embed]\n> > **[B](note:B.md)**\n> >\n> > b [A](note:A.md) *(it embeds itself)*");
    check("another section of itself is no loop", shown(notes["Sections.md"], "Sections.md"), "# One\n\n> [!embed]\n> **[Sections \xE2\x80\xBA Two](note:Sections.md#Two)**\n>\n> two\n\n# Two\n\ntwo\n");
    const NoteShown s = note_shown("![[Self]] ![[Nobody]] ![[Groups#Nowhere]]", "Here.md", lookup());
    std::string all;
    for (const std::string& w : s.wrong) all += w + "\n";
    check("what is said of them", all, "Self is not shown in Self: it embeds itself\nthere is no note Nobody\nGroups \xE2\x80\xBA Nowhere is not shown in Here: it has no such heading\n");
    // Each of 30 notes twice in the next: a billion, if all were shown.
    std::map<std::string, std::string> was = notes;
    for (int k = 0; k < 30; ++k) notes["n" + std::to_string(k) + ".md"] = "![[n" + std::to_string(k + 1) + "]]\n\n![[n" + std::to_string(k + 1) + "]]\n";
    const std::string many = shown("![[n0]]");
    check("notes that would be billions", many.size() < 1'000'000 && many.contains("too much is embedded") ? "an end" : std::to_string(many.size()), "an end");
    notes = was;
}

void test_pictures() {
    check("a size", shown("![[a.png|480]]\n\n![[a.png|48x20]]\n\n![[a.png|A tree]]"),
          "<img src=\"/n/attachments/a.png\" width=\"480\" alt=\"a.png\">\n\n<img src=\"/n/attachments/a.png\" width=\"48\" height=\"20\" alt=\"a.png\">\n\n<img src=\"/n/attachments/a.png\" alt=\"A tree\">");
    check("in a sentence", shown("One ![[a b.gif]] two"), "One\n\n<img src=\"/n/attachments/a%20b.gif\" alt=\"a b.gif\">\n\ntwo");
    check("under a line, and over one", shown("One\n![[a.png]]\ntwo"), "One\n\n<img src=\"/n/attachments/a.png\" alt=\"a.png\">\n\ntwo");
    check("side by side", shown("![[a.png]] ![[b.png]]"), "<img src=\"/n/attachments/a.png\" alt=\"a.png\"> <img src=\"/n/attachments/b.png\" alt=\"b.png\">");
    check("Markdown's", shown("One ![x](p/a.png) two [![y](b.png)](Groups.md) ![w](https://a.b/c.png)"), "One\n\n![x](/n/p/a.png)\n\ntwo [![y](/n/b.png)](note:Groups.md) ![w](https://a.b/c.png)");
    check("not there: what it is called", shown("![[gone.png]]"), "<img src=\"gone.png\" alt=\"gone.png\">");
    check("and looked for again", note_shown("![[gone.png]]", "a.md", lookup()).missing ? "yes" : "no", "yes");
    check("no picture: a link", shown("![[x.pdf]] and [[x.pdf|the paper]] `![[a.png]]`"), "[x\\.pdf](/n/attachments/x.pdf) and [the paper](/n/attachments/x.pdf) `![[a.png]]`");
    NoteLookup beside = lookup();
    beside.home = "Mine";
    const auto title = [&](const std::string& in) {
        const std::string t = note_shown("![[Cut#Top]]", in, beside).text;
        const size_t from = t.find("**[");
        return from == std::string::npos ? t : t.substr(from, t.find('\n', from) - from);
    };
    check("in a note of another folder: with its own's name", title("Papers:x.md"), "**[Mine\\:Cut \xE2\x80\xBA Top](note:Cut.md#Top)**");
    check("and in one of its own: without", title("x.md"), "**[Cut \xE2\x80\xBA Top](note:Cut.md#Top)**");
    NoteLookup paper = lookup();
    paper.links = false;
    check("on paper", note_shown("See [[Groups|the groups]], [[#A b]] and ![[plot.png|480]] `[[x]]`", "a.md", paper).text,
          "See the groups, [A b](#a-b) and\n\n<img src=\"/n/attachments/plot.png\" width=\"480\" alt=\"plot.png\">\n\n`[[x]]`");
}

void test_labels() {
    check("its footnotes and labels are its own", shown("Mine[^1] [p]\n\n![[Notes]]\n\n[^1]: Here.\n[p]: https://a.org"),
          "Mine[^1] [p]\n\n> [!embed]\n> **[Notes](note:Notes.md)**\n>\n> One[^e1-1] and [a page][e1-p] or [p][e1-p].\n>\n> [^e1-1]: Said there.\n\n[^1]: Here.\n[p]: https://a.org\n\n[e1-p]: https://b.org\n");
    check("a section's footnote that is said under another", shown("![[Cut#Top]]"),
          "> [!embed]\n> **[Cut \xE2\x80\xBA Top](note:Cut.md#Top)**\n>\n> See[^e1-n].\n>\n> [^e1-n]: At the end.\n>     More.");
}

void test_lines() {
    const NoteShown s = note_shown("a\n\n![[Groups#Uses]]\nb", "Here.md", lookup());
    std::string lines;
    for (const u32 l : s.lines) lines += std::to_string(l) + " ";
    check("each line's own", lines, "0 1 2 2 2 2 2 3 ");
    NoteLink l;
    check("a link in it", note_shown_link("note:math/C%23%20basics.md#A%20b", &l) ? l.target + "|" + l.heading : "none", "math/C# basics.md|A b");
    std::string drawn;
    for (const MdRow& r : md_render("x\n\n> [!embed]\n> **y**\n>\n> z\n", 40)) drawn += md_row_text(r) + "\n";
    check("drawn in a frame", drawn, "x\n\n\xE2\x96\x8F y\n\xE2\x96\x8F\n\xE2\x96\x8F z\n");
}

void test_blocks() {
    notes["Spec.md"] = "# Spec\n\nThe rate is 16. ^rate\n\n- Out\n    - Far in ^in\n        - under\n\n| Id | Says |\n|---|---|\n| one | 1 ^one |\n| two | ^REQ-2 |\n\n## Rx ^REQ-3\n\nIt reads. ^REQ-1\n";
    check("a block", shown("![[Spec#^rate]]"), "> [!embed]\n> **[Spec \xE2\x80\xBA rate](note:Spec.md#%5Erate)**\n>\n> The rate is 16.");
    check("an item, from the edge", shown("![[Spec#^in]]"), "> [!embed]\n> **[Spec \xE2\x80\xBA in](note:Spec.md#%5Ein)**\n>\n> - Far in\n>     - under");
    check("a row, with its table", shown("![[Spec#^REQ-2]]"), "> [!embed]\n> **[Spec \xE2\x80\xBA REQ\\-2](note:Spec.md#%5EREQ-2)**\n>\n> | Id | Says |\n> |---|---|\n> | one | 1 |\n> | two | `REQ-2` |");
    check("none such", shown("![[Spec#^gone]]"), "[Spec \xE2\x80\xBA gone](note:Spec.md#%5Egone) *(it has no such block)*");
    check("a link to one", shown("[[Spec#^rate]] [[Spec#^rate|this]]"), "[Spec\\, rate](note:Spec.md#%5Erate) [this](note:Spec.md#%5Erate)");
    check("ids: a requirement's shown, another's not", shown("One. ^a\n\nTwo. ^REQ-1\n\n## Rx ^REQ-3"), "One.\n\nTwo. `REQ-1`\n\n## Rx <a id=\"rx\"></a>`REQ-3`");
    check("a link to one in the same note", shown("[[#^A]] [[#^t]]\n\nOne. ^a\n\n| x |\n|---|\n\n^t"),
          "[A](#^a) [t](#^t)\n\nOne. <a id=\"^a\"></a>\n\n<a id=\"^t\"></a>\n\n| x |\n|---|\n\n");
    std::string ids;
    for (const MdRow& r : md_render(shown("[[#^A]] [[#^t]]\n\nOne. ^a\n\n| x |\n|---|\n\n^t"), 40)) ids += r.id.empty() ? "" : r.id + "=" + md_row_text(r) + " ";
    check("(which is found there)", ids, "^a=One. ^t= ");
}

// A block that is worked out: a result's, and a query's with what says so.
void test_worked_out() {
    notes["Asks.md"] = "```query\ntasks:\n```\n";
    NoteLookup at = lookup();
    std::string asked;
    at.result = [&](const std::string& block, i64 line) {
        asked += std::to_string(line) + "[" + block + "]";
        return std::string("**2** of them");
    };
    check("shown as its answer", note_shown("A\n\n```query\nnotes: tag:a\nsort: due\n```\n\nB\n\n![[Asks]]", "Here.md", at).text,
          "A\n\n> [!embed]\n> **2** of them\n\nB\n\n> [!embed]\n> **[Asks](note:Asks.md)**\n>\n> > [!embed]\n> > **2** of them");
    check("what is asked", asked, "-1[```query\ntasks:\n]2[```query\nnotes: tag:a\nsort: due\n]");
    check("another language's is left", note_shown("```queryx\na\n```", "Here.md", at).text, "```queryx\na\n```");
}

void test_scrambled() {
    std::mt19937 rng(5);
    std::string seed;
    for (const auto& [name, text] : notes) seed += "- [ ] ![[" + name + "]]\n> 1. ![[a.png|40]] x\n" + text;
    for (int round = 0; round < 400; ++round) {
        std::string t = seed.substr(rng() % seed.size(), 600);
        for (int k = 0; k < 20 && !t.empty(); ++k) {
            const size_t at = rng() % t.size();
            if (rng() % 2) t.erase(at, rng() % 9);
            else t.insert(at, 1, "|`*_[]()<>#!^\n-> :"[rng() % 18]);
        }
        const NoteShown s = note_shown(t, "Self.md", lookup());
        const auto n = static_cast<size_t>(std::ranges::count(s.text, '\n')) + 1;
        if (n != s.lines.size() || !std::ranges::is_sorted(s.lines)) return check("scrambled, round " + std::to_string(round), t, "its lines in order");
        (void)md_render(s.text, 60);
    }
    std::string large;
    for (int k = 0; k < 20'000; ++k) large += "Some text with [[Groups|a link]] and ![[a.png]] in it.\n";
    const auto start = std::chrono::steady_clock::now();
    (void)note_shown(large, "Here.md", lookup());
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    check("a large note, in time", ms < 4000 * kSlowdown ? "yes" : std::to_string(ms) + " ms", "yes");
}

}  // namespace

int main() {
    test_embeds();
    test_no_end();
    test_pictures();
    test_labels();
    test_lines();
    test_blocks();
    test_worked_out();
    test_scrambled();
    if (failures) std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}
