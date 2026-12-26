// A notebook as one HTML file (notebookhtml.hpp): its cells in their order,
// each with its number and what it gave as Jupyter would show it, the
// pictures a Markdown cell keeps, links from cell to cell, nothing of one
// cell left open into the next; and all the outputs as one list and back.
#include <cstdio>
#include <memory>
#include <string>

#include "notebookhtml.hpp"

using namespace blit;

static int failed = 0;
static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static NotebookCell cell(const char* kind, const char* source, const char* outputs = nullptr, i64 count = -1) {
    NotebookCell c;
    c.kind = kind, c.source = source, c.count = count;
    if (outputs) c.outputs = std::make_shared<const std::string>(outputs);
    return c;
}

// The page's body, from its first cell on.
static std::string made(const NotebookPage& page, std::vector<std::string>* wrong = nullptr) {
    DocHtmlLook look;
    look.name = "Test";
    DocHtmlMade m;
    check("made", notebook_html(page, look, &m));
    if (wrong) *wrong = m.wrong;
    return m.bytes;
}
static std::string from(const std::string& page, const char* a) {
    const size_t at = page.find(a);
    return at == std::string::npos ? "none of " + std::string(a) : page.substr(at);
}
static bool in_order(const std::string& page, std::initializer_list<const char*> what) {
    size_t at = 0;
    for (const char* w : what) {
        const size_t next = page.find(w, at);
        if (next == std::string::npos) return std::printf("    not there, or not after the last: %s\n", w), false;
        at = next + 1;
    }
    return true;
}

static void cells() {
    NotebookPage p;
    p.cells = {cell("markdown", "# Orbits\n\nSee [the end](#The-end)."),
               cell("code", "print('a < b')", R"([{"name":"stdout","output_type":"stream","text":["a < b\n"]},{"name":"stderr","output_type":"stream","text":"careful\n"}])", 3),
               cell("code", "df", R"([{"data":{"text/html":["<table><tr><td>1</td></tr></table>"],"text/plain":"1"},"execution_count":4,"metadata":{},"output_type":"execute_result"}])", 4),
               cell("code", "plot()", R"([{"data":{"image/png":"aGk=\n","text/plain":"<Figure>"},"metadata":{},"output_type":"display_data"}])"),
               cell("code", "said()", R"([{"data":{"text/markdown":"**bold** words"},"metadata":{},"output_type":"display_data"}])", 5),
               cell("code", "1/0", R"([{"ename":"ZeroDivisionError","evalue":"division by zero","output_type":"error","traceback":["\u001b[0;31mZeroDivisionError\u001b[0m: division by zero"]}])", 6),
               cell("raw", "raw <b>text</b>"), cell("code", "  \n"), cell("markdown", "## The end")};
    std::vector<std::string> wrong;
    const std::string page = made(p, &wrong);
    check("nothing wrong", wrong.empty() ? "" : wrong[0], "");
    check("the title: its first heading", page.contains("<title>Orbits</title>"));
    check("each in its place", in_order(page, {"Orbits</h1>", "In [3]:", "a &lt; b\n", "careful", "In [4]:", "<table><tr><td>1</td></tr></table>", "In [ ]:", "data:image/png;base64,aGk=", "In [5]:", "<strong>bold</strong> words", "In [6]:", "division by zero", "raw &lt;b&gt;text&lt;/b&gt;", "The end</h2>"}));
    check("an empty cell with no output: nothing of it", !from(page, "raw &lt;b&gt;").contains("In ["));
    check("the terminal's colours are not codes", !page.contains("\x1b") && !page.contains("[0;31m"));
    check("Jupyter's name of a heading is there to go to", page.contains("href=\"#The-end\"") ? page.contains("id=\"The-end\"") : page.contains("href=\"#the-end\"") && page.contains("id=\"the-end\""));
}

static void apart() {
    NotebookPage p;
    p.cells = {cell("markdown", "<div>\n\nopen <b>bold"), cell("markdown", "```\nnever closed"), cell("code", "s = 1\n```\nt = 2"), cell("markdown", "a[^1]\n\n[^1]: one"), cell("markdown", "b[^1]\n\n[^1]: two"), cell("markdown", "# Same"), cell("markdown", "# Same")};
    const std::string page = made(p);
    size_t open = 0, close = 0;
    for (size_t at = from(page, "<body").size() ? page.find("<body") : 0; (at = page.find('<', at)) != std::string::npos; ++at) open += page.compare(at, 4, "<div") == 0, close += page.compare(at, 5, "</div") == 0;
    check("as many closed as opened", std::to_string(close), std::to_string(open));
    check("code with a fence in it, whole", from(page, "In [ ]").contains("```"));
    check("two notes of one name", in_order(page, {"one", "two"}));
    for (const char* id : {"id=\"same\"", "id=\"Same\""}) {
        const size_t first = page.find(id);
        check(std::string("no two of ") + id, first == std::string::npos || page.find(id, first + 1) == std::string::npos);
    }
}

static void attachments() {
    NotebookPage p;
    p.cells = {cell("markdown", "![it](attachment:my%20plot.png)"), cell("markdown", "![gone](attachment:my%20plot.png)")};
    p.attachments = {R"({"my plot.png":{"image/png":"aGk="}})", ""};
    std::vector<std::string> wrong;
    const std::string page = made(p, &wrong);
    check("a picture its cell keeps", page.contains("src=\"data:image/png;base64,aGk=\""));
    check("not another cell's", std::to_string(wrong.size()), "1");
}

static void one_list() {
    std::vector<NotebookCell> all = {cell("code", "a", R"([{"output_type":"stream","text":"1"},{"output_type":"stream","text":"2"}])"), cell("markdown", "x"), cell("code", "b"), cell("code", "c", R"([{"output_type":"stream","text":"3"}])")};
    const std::string joined = notebook_outputs_joined(all);
    std::vector<NotebookCell> back = {cell("code", "a"), cell("markdown", "x"), cell("code", "b"), cell("code", "c")};
    check("parted", notebook_outputs_parted(joined, &back));
    check("the first's", back[0].outputs ? *back[0].outputs : "", *all[0].outputs);
    check("one with none", !back[1].outputs && !back[2].outputs);
    check("the last's", back[3].outputs ? *back[3].outputs : "", *all[3].outputs);
    back.pop_back();
    check("not of these cells", !notebook_outputs_parted(joined, &back));
    check("no list at all", !notebook_outputs_parted("oops", &back) && !notebook_outputs_parted("[1]", &back));
}

int main() {
    cells();
    apart();
    attachments();
    one_list();
    if (!failed) std::puts("notebookhtml: ok");
    return failed != 0;
}
