// A Jupyter notebook made a note and the note a notebook again
// (src/editor/notebooknote.hpp): every cell, what it gave and their order
// kept, whatever its Markdown has in it; what changed in the note changed
// there, and nothing else; a note that was never a notebook made one.
#include <cstdio>
#include <map>
#include <string>

#include "base64.hpp"
#include "json.hpp"
#include "notebook.hpp"
#include "notebooknote.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string wiki(const std::string& name, u32 width) { return "![[" + name + (width ? "|" + std::to_string(width) : "") + "]]"; }
static std::string beside(const std::string& name, u32) {
    std::string at;
    for (const char c : name) at += c == ' ' ? std::string("%20") : std::string(1, c);
    return "![](" + at + ")";
}

static std::map<std::string, std::string> files;
static bool read_file(const std::string& name, std::string* bytes) {
    const auto it = files.find(name.substr(name.rfind('/') + 1));
    if (it == files.end()) return false;
    *bytes = it->second;
    return true;
}

static std::string replaced(std::string s, const std::string& a, const std::string& b) {
    const size_t at = s.find(a);
    if (at == std::string::npos) return "(not there: " + a + ")";
    return s.replace(at, a.size(), b);
}

static std::string imported(const std::string& json, const NoteLinkFn& link = wiki) {
    NotebookNote n;
    if (!note_of_notebook(json, "Lab 3.ipynb", link, &n)) return "(not a notebook)";
    files.clear();
    for (const NotebookNote::Picture& p : n.pictures) files[p.name] = p.bytes;
    return n.text;
}

static std::string exported(const std::string& note, const std::string& original, const NoteLinkFn& link = wiki) { return notebook_of_note(note, original, "Lab 3.ipynb", link, read_file); }

// A notebook's cells, a line each: kind, source, outputs' types, count.
static std::string cells(const std::string& text) {
    json::Doc doc;
    if (!doc.parse(text)) return "(not JSON)";
    std::string out;
    for (const json::Value c : doc.root()["cells"]) {
        std::string source;
        if (c["source"].is_array())
            for (const json::Value l : c["source"]) source += l.str();
        else source = c["source"].str();
        for (size_t at = 0; (at = source.find('\n', at)) != std::string::npos;) source.replace(at, 1, "/");
        out += std::string(c["cell_type"].str().substr(0, 1)) + "[" + source + "]";
        for (const json::Value o : c["outputs"]) out += " " + std::string(o["output_type"].str());
        if (c["execution_count"].is_number()) out += " " + std::to_string(c["execution_count"].integer());
        if (c["id"].exists() && c["id"].str().starts_with("id")) out += " " + std::string(c["id"].str());
        out += "\n";
    }
    return out;
}

static const std::string kPng = to_base64("\x89PNG\r\n\x1a\nnot much of a picture"), kOther = to_base64("\x89PNG\r\n\x1a\nanother");

static std::string code(const std::string& id, const std::string& source, const std::string& count, const std::string& outputs, const std::string& meta = "{}") {
    std::string q;
    json::quote(q, source);
    return R"({"cell_type":"code","id":")" + id + R"(","metadata":)" + meta + R"(,"execution_count":)" + count + R"(,"source":)" + q + R"(,"outputs":[)" + outputs + "]}";
}
static std::string markdown(const std::string& id, const std::string& source, const std::string& more = "") {
    std::string q;
    json::quote(q, source);
    return R"({"cell_type":"markdown","id":")" + id + R"(","metadata":{"tags":["x"]},"source":)" + q + more + "}";
}
static std::string notebook(const std::string& all, const std::string& meta = R"({"kernelspec":{"name":"python3","language":"python","display_name":"Python 3"},"mine":[1,2.5,null]})") {
    return R"({"nbformat":4,"nbformat_minor":5,"metadata":)" + meta + R"(,"cells":[)" + all + "]}";
}
static std::string stream(const std::string& text) {
    std::string q;
    json::quote(q, text);
    return R"({"output_type":"stream","name":"stdout","text":)" + q + "}";
}

static const std::string kFull = notebook(
    markdown("id1", "# Filters\n\nWhat a *filter* does: $y = x$") + "," + code("id2", "print(6 * 7)", "3", stream("42\n")) + "," +
    code("id3", "plot()", "4", R"({"output_type":"display_data","metadata":{},"data":{"image/png":")" + kPng + R"(","text/plain":"<Figure size 640x480>"}})") + "," + markdown("id4", "one") + "," +
    markdown("id5", "two") + "," + markdown("id6", "") + "," + markdown("id7", "How it is run:\n\n```python\nprint(1)\n```\n\nand so on") + "," + code("id8", "", "null", "") + "," +
    code("id9", "1 / 0", "5",
         R"({"output_type":"error","ename":"ZeroDivisionError","evalue":"division by zero","traceback":["\u001b[31mTraceback\u001b[0m","Cell In[3], line 1","ZeroDivisionError: division by zero"]})") + "," +
    R"({"cell_type":"raw","id":"id10","metadata":{"format":"text/latex"},"source":["\\newpage\n","```\n","x"]})" + "," +
    code("id11", "df", "6", R"({"output_type":"execute_result","execution_count":6,"metadata":{"k":1},"data":{"text/html":["<table><tr><th>a</th></tr>","<tr><td>1</td></tr></table>"],"text/plain":"   a\n0  1"}})") + "," +
    code("id12", "slider", "7", R"J({"output_type":"display_data","metadata":{},"data":{"application/vnd.jupyter.widget-view+json":{"model_id":"m1","version_major":2},"text/plain":"IntSlider()"}})J") + "," +
    markdown("id13", "See ![the plot](attachment:image.png) and <img src=\"attachment:b c.png\" width=\"120\"/>", R"(,"attachments":{"image.png":{"image/png":")" + kPng + R"("},"b c.png":{"image/png":")" + kOther + R"("}})") + "," +
    markdown("id14", "An opened fence:\n```python\nx") + "," + markdown("id15", "<!-- a comment\nthat does not end") + "," + markdown("id16", "\n\nroom above and below\n  ") + "," +
    code("id17", "s = '''\n```\n'''\n# %% not a cell\n", "8", "") + "," + markdown("id18", "---\ntitle: x\n---") + "," + markdown("id19", "```output run:12345678\nno output\n```") + "," +
    code("id20", "SELECT 1", "null", "", R"({"vscode":{"languageId":"sql"}})"));

static void kept() {
    for (const auto& [name, link] : {std::pair<const char*, NoteLinkFn>{"in the notes folder", wiki}, {"beside", beside}}) {
        const std::string note = imported(kFull, link);
        check(std::string("the same notebook back, byte for byte, ") + name, exported(note, kFull, link), kFull);
        // Without what it was made of: its cells and what they gave, in order.
        const std::string again = exported(note, "", link);
        check(std::string("and from the note alone, its cells, ") + name, cells(again),
              "m[# Filters//What a *filter* does: $y = x$]\nc[print(6 * 7)] stream\nc[plot()] display_data\nm[one]\nm[two]\nm[]\nm[How it is run://```python/print(1)/```//and so on]\nc[]\nc[1 / 0] error\n"
              "r[\\newpage/```/x]\nc[df] display_data\nc[slider] stream\n" +
                  std::string(link == nullptr ? "" : cells(again).substr(cells(again).find("m[See "), cells(again).find("m[An opened") - cells(again).find("m[See "))) +
                  "m[An opened fence:/```python/x]\nm[<!-- a comment/that does not end]\nm[//room above and below/  ]\nc[s = '''/```/'''/# %% not a cell]\nm[---/title: x/---]\nm[```output run:12345678/no output/```]\nc[SELECT 1]\n");
        check(std::string("its pictures in the cell, ") + name, again.find("\"Lab 3-image.png\": {") != std::string::npos && again.find(kOther) != std::string::npos ? "both" : again, "both");
        check(std::string("a second time, the same, ") + name, cells(exported(imported(again, link), "", link)), cells(again));
    }
}

static void as_a_note() {
    const std::string note = imported(kFull);
    check("its front matter names it", note.substr(0, 61), "---\nnotebook: Lab 3.ipynb\n---\n\n# Filters\n\nWhat a *filter* doe");
    check("and is read", note_notebook(note), "Lab 3.ipynb");
    int fresh = 0, stale = 0;
    for (const NoteRunCell& c : note_run_cells(note)) (c.stale ? stale : fresh) += !c.said.empty();
    check("what they gave is not out of date", std::to_string(fresh) + " " + std::to_string(stale), "5 0");
    check("a cell and its output", note.substr(note.find("```python\nprint(6"), 31), "```python\nprint(6 * 7)\n```\n```o");
    check("a traceback says its cell by its place in the note", note.find("Cell In[1], line 1") != std::string::npos ? "1" : note, "1");
    check("one Markdown cell after another", note.find("\none\n\n<!-- cell -->\ntwo\n<!-- /cell -->\n\n<!-- cell -->\n\n<!-- /cell -->\n") != std::string::npos ? "marked" : note, "marked");
    check("another language", note.find("```sql cell\nSELECT 1\n```") != std::string::npos ? "cell" : note, "cell");
    check("a cell's own picture is a file", note.find("See ![[Lab 3-image.png]] and ![[Lab 3-b c.png|120]]") != std::string::npos ? "file" : note, "file");
    check("not a notebook", imported("{\"a\": 1}"), "(not a notebook)");
    check("no cells", exported(imported(notebook("")), notebook("")), notebook(""));
}

static void changed() {
    const std::string note = imported(kFull);
    const auto line = [](const std::string& text, int n) {
        size_t at = 0;
        while (n--) at = text.find('\n', at) + 1;
        return text.substr(at, text.find('\n', at) - at);
    };
    // One Markdown cell changed: it alone, its id and tags kept.
    std::string back = exported(replaced(note, "\none\n", "\none, and more\n"), kFull);
    check("a Markdown cell changed", line(cells(back), 3), "m[one, and more] id4");
    check("the others as they were", replaced(cells(back), "one, and more", "one"), cells(kFull));
    check("its metadata stays", std::to_string(back.find("\"mine\": [") != std::string::npos), "1");
    // A cell run again: its new output, no count of the old run.
    back = exported(replaced(note, "\n42\n", "\n43\n"), kFull);
    check("a new output", line(cells(back), 1) + (back.find("43\\n") != std::string::npos ? " 43" : ""), "c[print(6 * 7)] stream id2 43");
    // A cell more, one moved, one gone.
    back = exported(replaced(note, "\n```python\nplot()", "\n```python\nnew()\n```\n\n```python\nplot()"), kFull);
    check("a cell more", line(cells(back), 2) + "; " + line(cells(back), 3), "c[new()]; c[plot()] display_data 4 id3");
    back = exported(replaced(note, "````raw\n", "Between.\n\n````raw\n"), kFull);
    check("text more", line(cells(back), 9), "m[Between.]");
    // What was cleared stays cleared.
    back = exported(replaced(note, "```output run:" + note.substr(note.find("```output run:") + 14, 8) + "\n42\n```\n", ""), kFull);
    check("an output cleared", line(cells(back), 1), "c[print(6 * 7)] id2");
    // A shell's cell in Python's notebook.
    back = exported(replaced(note, "\none\n", "\none\n\n```bash\nls\n```\n"), kFull);
    check("a shell's cell", line(cells(back), 4), "c[%%bash/ls]");
    check("is one again", imported(back).find("\n```bash\nls\n```\n") != std::string::npos ? "bash" : imported(back), "bash");
    back = exported(replaced(note, "\none\n", "\none\n\n```sql\nSELECT 2\n```\n"), kFull);
    check("a query's cell", line(cells(back), 4), "c[%%sql/SELECT 2]");
    check("is one again", imported(back).find("\n```sql\nSELECT 2\n```\n") != std::string::npos ? "sql" : imported(back), "sql");
    back = exported(replaced(note, "\none\n", "\none\n\n```sql\n-- blit: query shop.db\nSELECT 2\n```\n"), kFull);
    check("one on a database: the same", line(cells(back), 4), "c[%%sql/-- blit: query shop.db/SELECT 2]");
    check("is one again, a block of sql", imported(back).find("\n```sql\n-- blit: query shop.db\nSELECT 2\n```\n") != std::string::npos ? "sql" : imported(back), "sql");
    // The note's own front matter goes along, and comes back.
    back = exported(replaced(note, "---\nnotebook", "---\ntags: dsp\nnotebook"), kFull);
    check("the front matter", imported(back).substr(0, 40), "---\ntags: dsp\nnotebook: Lab 3.ipynb\n---\n");
    check("the notebook's own metadata too", back.find("\"display_name\": \"Python 3\"") != std::string::npos ? "kept" : back, "kept");
}

static void from_a_note() {
    files = {{"plot.png", "\x89PNG\r\n\x1a\nplot"}};
    const std::string note =
        "---\ntags: [dsp, lab]\n---\n# Lab\n\n![[plot.png]] and ![[gone.png]]\n\n```python\nx = 1\n```\n\n```c\nint a;\n```\n\n```json\n{}\n```\n\n```lua\nprint(1)\n```\n```output run:1234abcd\n1\n```\n\n> ```python\n> quoted\n> ```\n";
    std::vector<std::string> lost;
    const std::string made = notebook_of_note(note, "", "", wiki, read_file, &lost);
    check("a note's cells", cells(made),
          "m[# Lab//![plot.png](attachment:plot.png) and ![[gone.png]]]\nc[x = 1]\nm[```c/int a;/```//```json/{}/```]\nc[print(1)] stream\nm[> ```python/> quoted/> ```]\n");
    check("the picture not found", lost.size() == 1 ? lost[0] : std::to_string(lost.size()), "gone.png");
    check("its language", notebook_language(made), "python");
    check("a C++ note's", notebook_language(notebook_of_note("```c++\nint a = 1;\n```\n\n```cpp\na\n```\n\n```python\n1\n```\n", "", "", wiki, read_file)), "c++");
    std::string script;
    std::vector<NotebookCell> read;
    check("Jupyter's own shape", notebook_read(made, &read, &script) ? std::to_string(read.size()) : "no", "5");
    // Named blocks: in the cells that include them, and themselves as text.
    check("a block in another", cells(notebook_of_note("```python\n<<sizes>>\nprint(sizes)\n```\n\n```python name=sizes\nsizes = [1, 2]\n```\n", "", "", wiki, read_file)),
          "c[sizes = [1, 2]/print(sizes)]\nm[```python name=sizes/sizes = [1, 2]/```]\n");
    // Read back by its own copy.
    NotebookNote again;
    (void)note_of_notebook(made, "Lab.ipynb", wiki, &again);
    check("its tags", again.text.substr(0, 43), "---\ntags: [dsp, lab]\nnotebook: Lab.ipynb\n--");
    check("nothing in it", cells(notebook_of_note("", "", "", wiki, read_file)), "");
}

int main() {
    kept();
    as_a_note();
    changed();
    from_a_note();
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
