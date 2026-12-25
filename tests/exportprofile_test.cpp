// Export profiles (exportprofile.hpp): read from and written into a front
// matter whose other lines stay as they are, parts of a text left out, and
// templates filled in.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "exportprofile.hpp"
#include "frontput.hpp"

using namespace blit;

static int failed = 0;
static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string joined(const std::vector<std::string>& all) {
    std::string out;
    for (const std::string& s : all) out += (out.empty() ? "" : "|") + s;
    return out;
}

static const char* const kDoc =
    "---\n"
    "title: Lab 3\n"
    "export:   # how it goes out\n"
    "  handout:\n"
    "    format: pdf\n"
    "    leave out: [code, \"# Draft notes\"]\n"
    "    template: report.md\n"
    "    paper: A4\n"
    "  # for the site\n"
    "  web:\n"
    "    format: html\n"
    "    to: site/lab3.html\n"
    "    leave out:\n"
    "      - \"#private\"\n"
    "tags: [lab]\n"
    "---\n"
    "Text.\n";

static void profiles() {
    std::vector<std::string> wrong;
    const std::vector<ExportProfile> all = export_profiles(kDoc, &wrong);
    check("two are read", all.size() == 2 && wrong.empty());
    if (all.size() != 2) return;
    check("the first", all[0].name + " " + all[0].format + " " + joined(all[0].leave_out) + " " + all[0].from + " " + all[0].paper, "handout pdf code|# Draft notes report.md a4");
    check("the second", all[1].name + " " + all[1].format + " " + joined(all[1].leave_out) + " " + all[1].to, "web html #private site/lab3.html");
    check("a file of its own", export_file("/n/Lab 3.md", all[0]), "/n/Lab 3-handout.pdf");
    check("the file it says", export_file("/n/Lab 3.md", all[1]), "/n/site/lab3.html");

    ExportProfile p;
    p.name = "draft: 2", p.format = "html", p.leave_out = {"code", "# A, b"};
    const std::string put = export_profile_put(kDoc, p);
    check("the others' lines stay", put.starts_with(std::string(kDoc).substr(0, std::string(kDoc).find("tags:"))));
    check("and what follows", put.ends_with("tags: [lab]\n---\nText.\n"));
    const std::vector<ExportProfile> three = export_profiles(put, &wrong);
    check("it is read back", three.size() == 3 && wrong.empty() && three[2].name == p.name && three[2].format == "html" && three[2].leave_out == p.leave_out);

    p = all[0], p.format = "html", p.leave_out.clear(), p.from.clear(), p.paper.clear();
    const std::vector<ExportProfile> changed = export_profiles(export_profile_put(kDoc, p), &wrong);
    check("one put in its own place", changed.size() == 2 && changed[0].name == "handout" && changed[0].format == "html" && changed[0].leave_out.empty() && changed[1].name == "web");

    check("a text with no front matter", export_profile_put("Text.\n", {"a", "pdf", {}, "", "", ""}), "---\nexport:\n  a:\n    format: pdf\n---\n\nText.\n");
    check("an empty one", export_profile_put("---\nexport:\ntags: x\n---\nText.\n", {"a", "pdf", {}, "", "", ""}), "---\nexport:\n  a:\n    format: pdf\ntags: x\n---\nText.\n");

    const auto said = [](const char* text) {
        std::vector<std::string> w;
        const size_t n = export_profiles(text, &w).size();
        return std::to_string(n) + ": " + joined(w);
    };
    check("no profiles", said("---\ntitle: x\n---\n"), "0: ");
    check("a format there is not", said("---\nexport:\n  a:\n    format: docx\n  b:\n---\n"), "1: the export profile \"a\": the format \"docx\" is not pdf or html");
    check("a file of another kind", said("---\nexport:\n  a:\n    to: x.md\n---\n"), "0: the export profile \"a\": \"x.md\" is to end in .pdf");
    check("a setting there is not", said("---\nexport:\n  a:\n    colour: red\n---\n"), "1: the export profile \"a\": \"colour\" is not one of its settings (format, leave out, template, to, paper)");
    check("no map", said("---\nexport: pdf\n---\n").starts_with("0: \"export\" in the front matter"));
    check("a name for a file", export_name_wrong("handout 2").empty() && !export_name_wrong("a/b").empty() && !export_name_wrong(" ").empty() && !export_name_wrong(".x").empty());
}

static void left_out() {
    const std::string text =
        "---\ntitle: x\n---\n"
        "# One\n\nText with `![[a.png]]` and ![a](b (1).png) here. #private\n\n"
        "```python run\nprint(1)  # not a heading\n```\n"
        "```output run:0011aabb\n1\n```\n"
        "![[cell-0011aabb-2233ccdd.png]]\n\n"
        "```mermaid\nflowchart LR\n  a --> b\n```\n\n"
        "| a | b |\n|---|---|\n| 1 | 2 |\n\n"
        "- [ ] do it\n  - more of it\n- plain\n- [x] done\n\n"
        "> [!solution] It is\n> 42.\n\n"
        "> a quote\n\n"
        "## Draft notes ##\n\nnot yet\n\n### Under it\n\nx\n\n## After #private/me\n\ny\n\n# Two\n\n![[photo.jpg|200]]\n\n![[Another note]]\n";
    std::vector<std::string> missing;
    const auto without = [&](std::vector<std::string> parts) {
        missing.clear();
        return export_leave_out(text, parts, &missing);
    };
    const auto gone = [&](const char* what, const std::vector<std::string>& parts, const std::vector<std::string>& lost) {
        const std::string left = without(parts);
        for (const std::string& l : lost) check(std::string(what) + " leaves out " + l, text.contains(l) && !left.contains(l));
        for (const char* k : {"title: x", "# One", "print(1)", "```output", "cell-0011aabb", "flowchart LR", "| 1 | 2 |", "do it", "more of it", "- plain", "[x] done", "It is", "42.", "> a quote", "Draft notes", "Under it", "## After", "# Two", "photo.jpg", "b (1).png",
                              "`![[a.png]]`", "Another note"})
            if (std::ranges::none_of(lost, [&](const std::string& l) { return l.contains(k); })) check(std::string(what) + " keeps " + k, left.contains(k));
        check(std::string(what) + " misses nothing", joined(missing), "");
    };
    check("nothing asked, nothing changed", without({}), text);
    gone("code", {"code"}, {"print(1)", "```python"});
    gone("outputs", {"Outputs"}, {"```output", "cell-0011aabb"});
    gone("diagrams", {"diagrams"}, {"flowchart LR"});
    gone("tables", {"tables"}, {"| 1 | 2 |", "|---|"});
    gone("tasks", {"tasks"}, {"do it", "more of it", "[x] done"});
    gone("pictures", {"pictures"}, {"photo.jpg", "b (1).png", "cell-0011aabb"});
    gone("callouts", {"callouts"}, {"It is", "42."});
    gone("a kind of them", {"[!Solution]"}, {"It is", "42."});
    gone("a section", {"# draft notes"}, {"Draft notes", "not yet", "Under it"});
    gone("a tag", {"#private"}, {"b (1).png", "`![[a.png]]`", "## After", "\ny\n"});
    check("another kind stays", without({"[!warning]"}), text);
    without({"# Nowhere", "cod", "title"});
    check("what is not there is said", joined(missing), "\"cod\" is not a part that can be left out|there is no heading \"nowhere\" to leave out");
    check("in a quote, to its end", export_leave_out("> # A\n> x\n>\n> # B\n> y\n\nz\n", {"# A"}), "> # B\n> y\n\nz\n");
    check("code by its indentation", export_leave_out("a\n\n    code\n\nb\n\n- c\n\n    d\n", {"code"}), "a\n\n\nb\n\n- c\n\n    d\n");
    check("a fence not closed", export_leave_out("a\n\n```c\nint x;\n", {"code"}), "a\n\n");
}

static void templates() {
    std::vector<std::string> unknown;
    check("filled in, once", export_fill("{{ Title }} by {{author}}, {{x}} {{", {{"title", "{{author}}"}, {"author", "A"}}, &unknown), "{{author}} by A, {{x}} {{");
    check("the rest is named", joined(unknown), "x");
    const std::string doc = "---\ntitle: Lab\n---\n# Part *one*\n\nx\n\n## Sub\n\n# Part one\n";
    check("a document in it", export_in_template(doc, "---\npaper: a4\n---\n# {{title}}\n\n{{contents}}\n{{body}}\n*End*\n", {{"title", "Lab"}}),
          "---\ntitle: Lab\n---\n\n# Lab\n\n- [Part one](#part-one)\n    - [Sub](#sub)\n- [Part one](#part-one-1)\n\n# Part *one*\n\nx\n\n## Sub\n\n# Part one\n\n*End*\n");
    check("one with no place for it", export_in_template("Text.\n", "Top\n", {}), "Top\n\nText.\n\n");
    check("its first heading", export_first_heading("## a\n\n# The `b`\n"), "The b");
    check("its headings", joined(export_headings("# A ##\n```sh\n# no\n```\n## The `b`\n## A\n> # C\n")), "# A|# The `b`");
    float v = 0;
    check("lengths", export_length("2.54cm", &v) && v > 71.9f && v < 72.1f && export_length("1 in", &v) && v == 72 && export_length("20", &v) && v == 20 && !export_length("wide", &v) && !export_length("9in", &v) && !export_length("", &v) && !export_length("-2cm", &v));
}

int main() {
    profiles();
    left_out();
    templates();
    if (!failed) std::puts("exportprofile: ok");
    return failed != 0;
}
