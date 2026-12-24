// What a note's cells said, saved in the note (src/editor/noteoutput.hpp,
// notesaid.hpp): which cells run and in which kernel, the outputs under
// each, when they are out of date, and new ones put in their place.
#include <cstdio>
#include <string>

#include "noteoutput.hpp"
#include "notesaid.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// The cells in a line each: kernel, which, lines, outputs.
static std::string cells(const std::string& text) {
    std::string out;
    for (const NoteRunCell& c : note_run_cells(text)) {
        out += (out.empty() ? "" : " | ") + c.kernel + std::to_string(c.nth) + " " + std::to_string(c.cell.line) + "-" + std::to_string(c.cell.end);
        for (const NoteSaid& s : c.said) out += " " + std::string(1, "TEMP"[s.kind]) + std::to_string(s.line) + "-" + std::to_string(s.end) + "[" + s.text + "]";
        if (!c.said.empty()) out += c.stale ? " stale" : " fresh";
    }
    return out;
}

static std::string link(const std::string& name, u32 width) { return "![[" + name + (width ? "|" + std::to_string(width) : "") + "]]"; }

// Its n-th cell given these outputs, as if it had just run.
static std::string put(std::string text, size_t n, const std::vector<NoteSaid>& said, bool* same = nullptr) {
    const std::vector<NoteRunCell> all = note_run_cells(text);
    NoteEdit e;
    const bool changed = note_said_put(text, all[n], said, all[n].now, link, &e);
    if (same) *same = !changed;
    return changed ? text.replace(e.from, e.to - e.from, e.text) : text;
}

// Of the last of cells of one kernel.
static std::string hash(const std::vector<std::string>& codes) {
    std::vector<NoteRunCell> all(codes.size());
    return note_run_hash(all, all.size() - 1, [&](size_t k) -> const std::string& { return codes[k]; });
}

static void kernels() {
    std::string all;
    for (const char* l : {"python", "py", "Python3", "{python}", "{r}", "sh", "bash", "zsh", "shell", "julia", "jl", "R", "js", "C++", "lua", "", "text", "json", "mermaid", "console", "output", "math", "dot"})
        all += note_kernel(l) + ",";
    check("each language's kernel", all, "python,python,python,python,r,bash,bash,zsh,bash,julia,julia,r,javascript,cpp,lua,,,,,,,,,");
}

static void saved() {
    const std::string note = "# A\n\n```python\nx = 5\n```\n\nText.\n\n```sh\necho hi\n```\n\n```py\nprint(x)\n```\n\nAfter.\n";
    check("cells, by kernel", cells(note), "python1 2-5 | bash1 8-11 | python2 12-15");
    const std::string one = put(note, 2, {{NoteSaid::kText, "5"}});
    check("a text saved", one, "# A\n\n```python\nx = 5\n```\n\nText.\n\n```sh\necho hi\n```\n\n```py\nprint(x)\n```\n```output run:" + hash({"x = 5", "print(x)"}) + "\n5\n```\n\nAfter.\n");
    check("and read", cells(one), "python1 2-5 | bash1 8-11 | python2 12-15 T15-18[5] fresh");
    bool same = false;
    check("the same again changes nothing", put(one, 2, {{NoteSaid::kText, "5"}}, &same), one);
    check("and says so", std::to_string(same), "1");
    std::string other = one;
    other.replace(other.find("print(x)"), 8, "print(y)");
    check("its code changed: out of date", cells(other), "python1 2-5 | bash1 8-11 | python2 12-15 T15-18[5] stale");
    other = one, other.replace(other.find("x = 5"), 5, "x = 6");
    check("a cell above it changed: out of date", cells(other), "python1 2-5 | bash1 8-11 | python2 12-15 T15-18[5] stale");
    other = one, other.replace(other.find("echo hi"), 7, "echo no");
    check("another kernel's did: it is not", cells(other), "python1 2-5 | bash1 8-11 | python2 12-15 T15-18[5] fresh");
    other = one, other.replace(other.find("x = 5"), 5, "x = 5  \n");
    check("spaces at its end alone: it is not", cells(other), "python1 2-6 | bash1 9-12 | python2 13-16 T16-19[5] fresh");
    check("nothing said: nothing is left", put(one, 2, {}), note);

    const std::string pic = note_said_picture(hash({"plot()"}), "PNG...", "png");
    check("a picture's name", std::to_string(note_said_picture(pic)) + std::to_string(note_said_picture("cell-of-mine.png")) + std::to_string(note_said_picture(pic + ".md")), "100");
    const std::string plot = "```python\nplot()\n```\nNext.\n";
    const std::string all = put(plot, 0, {{NoteSaid::kError, "E: ``` in it\n\nmore"}, {NoteSaid::kPicture, pic, 480}, {NoteSaid::kPicture, pic}, {NoteSaid::kMarkdown, "$$\nx\n$$"}, {NoteSaid::kPicture, pic}});
    check("each kind, one after another", all,
          "```python\nplot()\n```\n````output error run:" + hash({"plot()"}) + "\nE: ``` in it\n\nmore\n````\n![[" + pic + "|480]]\n\n![[" + pic + "]]\n```output md\n$$\nx\n$$\n```\n![[" + pic + "]]\n\nNext.\n");
    check("and read", cells(all), "python1 0-3 E3-8[E: ``` in it\n\nmore] P8-9[" + pic + "] P10-11[" + pic + "] M11-16[$$\nx\n$$] P16-17[" + pic + "] fresh");
    check("a picture first: the run is in its name", cells(put(plot, 0, {{NoteSaid::kPicture, pic}})), "python1 0-3 P3-4[" + pic + "] fresh");
    const std::string sized = "```python\nplot()\n```\n![[" + pic + "|300]]\n";
    check("a width given to a picture stays", put(sized, 0, {{NoteSaid::kPicture, pic}}), sized);
    check("one line of many changed: that alone", [] {
        const std::string t = "```python\na\n```\n```output run:00000000\n1\n2\n3\n```\n";
        NoteEdit e;
        note_said_put(t, note_run_cells(t)[0], {{NoteSaid::kText, "1\nh\xC3\xA9\n3"}}, "00000000", link, &e);
        return std::to_string(e.from) + "-" + std::to_string(e.to) + "[" + e.text + "]";
    }(), "41-42[h\xC3\xA9]");

    check("in a quote", put("> ```sh\n> ls\n> ```\n> Text\n", 0, {{NoteSaid::kText, "a\n\nb"}}), "> ```sh\n> ls\n> ```\n> ```output run:" + hash({"ls"}) + "\n> a\n>\n> b\n> ```\n> Text\n");
    const std::string list = put("- item\n\n  ```sh\n  ls\n  ```\n- two\n", 0, {{NoteSaid::kText, "a"}, {NoteSaid::kPicture, pic}});
    check("in a list", list, "- item\n\n  ```sh\n  ls\n  ```\n  ```output run:" + hash({"ls"}) + "\n  a\n  ```\n  ![[" + pic + "]]\n\n- two\n");
    check("and read there", cells(list), "bash1 2-5 T5-8[a] P8-9[" + pic + "] fresh");
    check("at the text's end", put("```sh\nls\n```", 0, {{NoteSaid::kText, "a"}}), "```sh\nls\n```\n```output run:" + hash({"ls"}) + "\na\n```");
    check("an output of someone's own is left", put("```sh\nls\n```\n```output\nmine\n```\n", 0, {{NoteSaid::kText, "a"}}), "```sh\nls\n```\n```output run:" + hash({"ls"}) + "\na\n```\n```output\nmine\n```\n");
    check("and is no cell of its own, nor is one not closed", cells("```output\nmine\n```\n\n```sh\nls\n"), "");
    check("one blank line between is no end", cells("```sh\nls\n```\n\n```output run:00000000\na\n```\n\n\n```output run:00000000\nb\n```\n"), "bash1 0-3 T4-7[a] stale");
}

// Each cell's code, or why there is none; in brackets what is on its own.
static std::string codes(const std::string& text) {
    std::string out;
    for (const NoteRunCell& c : note_run_cells(text)) out += (out.empty() ? "" : " | ") + std::string(c.apart ? "(" : "") + (c.wrong.empty() ? c.code : "! " + c.wrong) + (c.apart ? ")" : "");
    return out;
}

static void parts() {
    const std::string note = "```python name=add\ndef add(a, b):\n    return a + b\n```\n\n```python\nif True:\n    <<add>>\nprint(add(1, 2))\n```\n\n```python file=a.py\nx\n```\n\n```python\n@<<no>>\n```\n";
    check("a cell with another in it", codes(note), "(def add(a, b):\n    return a + b) | if True:\n    def add(a, b):\n        return a + b\nprint(add(1, 2)) | (x) | <<no>>");
    const std::vector<NoteRunCell> all = note_run_cells(note);
    std::string lines;
    for (size_t k = 0; k < 5; ++k) lines += std::to_string(all[1].note_line(k)) + " ";
    check("where in the note its lines are", lines + std::to_string(all[0].note_line(1)) + " " + std::to_string(all[0].note_line(9)), "6 1 2 8 8 2 3");
    const std::string ran = put(note, 1, {{NoteSaid::kText, "3"}});
    const auto stale = [](const std::string& t) {
        std::string out;
        for (const NoteRunCell& c : note_run_cells(t))
            if (!c.said.empty()) out += c.stale ? "stale " : "fresh ";
        return out;
    };
    const auto with = [](std::string t, const std::string& was, const std::string& now) { return t.replace(t.find(was), was.size(), now); };
    check("the block in it changed: out of date", stale(ran) + stale(with(ran, "a + b", "a - b")), "fresh stale ");
    check("a file's block above it did: it is not", stale(put(with(note, "\nx\n", "\ny\n"), 3, {{NoteSaid::kText, "3"}})), "fresh ");
    check("no such block", codes("```sh\n<<x>>\n```\n"), "! line 2: there is no block named x");
}

// What a cell says it uses.
static void uses() {
    const std::string note =
        "```python name=load\na = 1\n```\n\n```python\nb = 2\n```\n\n```json name=conf\n{}\n```\n\n```python uses=load,conf\nprint(a)\n```\n\n```python uses=data.csv\nread()\n```\n\n```python uses=\nprint(7)\n```\n";
    std::string text = note;
    for (size_t k = 5; k-- > 2;) text = put(text, k, {{NoteSaid::kText, "x"}});
    std::string data = "1";
    const NoteUsedFiles files = [&](const std::string& f) { return f == "data.csv" ? data : "-"; };
    {
        const std::vector<NoteRunCell> all = note_run_cells(text, files);
        text.replace(text.find(all[3].run), 8, all[3].now);
        check("a file's part of the hash", all[3].run.substr(4) + (all[3].run.substr(0, 4) == all[3].now.substr(0, 4) ? " same" : " another"), "???? same");
    }
    const auto stale = [&](const std::string& was, const std::string& now, bool read = true) {
        std::string t = text, out;
        if (!was.empty()) t.replace(t.find(was), was.size(), now);
        for (const NoteRunCell& c : note_run_cells(t, read ? files : NoteUsedFiles())) out += c.said.empty() ? "" : c.stale ? "s" : "f";
        return out;
    };
    check("nothing changed", stale("", ""), "fff");
    check("a cell above that none of them uses did", stale("b = 2", "b = 3"), "fff");
    check("the one it uses did", stale("a = 1", "a = 3"), "sff");
    check("the data it uses did", stale("{}", "{1}"), "sff");
    check("its own code did", stale("print(7)", "print(8)"), "ffs");
    data = "2";
    check("the file did", stale("", ""), "fsf");
    check("which is not known here", stale("", "", false), "fff");
    check("but its code is", stale("read()", "read(1)", false), "fsf");
    // One that uses another that uses it: no end to it.
    check("round in a circle", std::to_string(note_run_cells("```sh name=a uses=b\n1\n```\n\n```sh name=b uses=a\n2\n```\n").size()), "2");
    // The files are those of a cell above it too, and of a block that is in it.
    std::string of;
    for (const NoteRunCell& c : note_run_cells("```sh name=in uses=z\n1\n```\n\n```sh uses=x\n2\n```\n\n```sh\n<<in>>\n```\n")) {
        for (const std::string& f : c.files) of += f + " ";
        of += "| ";
    }
    check("the files it depends on", of, "z | x | x z | ");
}

static void due() {
    const std::string note = "```sh name=a\n1\n```\n\n```sh\n2\n```\n\n```sh uses=a\n3\n```\n\n```python\n4\n```\n\n```sh file=x.sh\n5\n```\n";
    const std::vector<NoteRunCell> all = note_run_cells(note);
    const auto cells = [&](const std::vector<bool>& done, const std::vector<bool>& live) {
        std::string out;
        for (const size_t k : note_cells_due(all, done, live)) out += std::to_string(k);
        return out;
    };
    check("nothing ran: all but a file's", cells({0, 0, 0, 0, 0}, {0, 0, 0, 0, 0}), "0123");
    check("all did: none", cells({1, 1, 1, 1, 0}, {0, 0, 0, 0, 0}), "");
    check("one changed, in a kernel that has the rest", cells({1, 0, 1, 1, 0}, {1, 1, 1, 1, 0}), "1");
    check("in a new kernel: with what is above it", cells({1, 0, 1, 1, 0}, {0, 0, 0, 0, 0}), "01");
    check("or with what it uses", cells({1, 1, 0, 1, 0}, {0, 0, 0, 0, 0}), "02");
}

static void marked() {
    const std::string pic = "cell-00000000-12345678.png";
    check("those out of date marked", note_outputs_marked("```sh\nls\n```\n```output run:00000000\na\n```\n![[" + pic + "]]\n\n![[" + pic + "|480]]\n![](attachments/" + pic + ")\n"),
          "```sh\nls\n```\n```output run:00000000 stale\na\n```\n![[" + pic + "|out of date]]\n\n![[" + pic + "|out of date|480]]\n![out of date](attachments/" + pic + ")\n");
    const std::string fresh = "```sh\nls\n```\n```output run:" + hash({"ls"}) + "\na\n```\n";
    check("those of the code now left", note_outputs_marked(fresh), fresh);
    CellOutput info;
    const bool its = cell_output("output error run:12 stale", &info);
    check("the words", std::to_string(its) + std::to_string(info.error) + std::to_string(info.markdown) + std::to_string(info.stale) + info.run, "110112");
    check("no output", std::to_string(cell_output("python", &info)), "0");
}

// Jupyter's outputs, as they are saved.
static std::string said(const std::string& json) {
    const std::vector<NbOutput> all = nb_outputs(json, [](std::string_view bytes, std::string_view kind) { return "/x/" + note_said_picture("11111111", bytes, kind); });
    std::string out;
    for (const NoteSaid& s : note_said(all, [](i64 n) { return n == 7 ? 2u : 0u; })) out += std::string(1, "TEMP"[s.kind]) + (s.width ? std::to_string(s.width) : "") + "[" + s.text + "]";
    return out;
}

static void outputs() {
    check("text, then the value", said(R"([{"output_type":"stream","name":"stdout","text":"a\u001b[31mred\u001b[0m\r\nb  \n\n"},{"output_type":"execute_result","execution_count":1,"data":{"text/plain":"42"}}])"), "T[ared\nb\n42]");
    check("an error, by the note's own cells",
          said(R"([{"output_type":"error","ename":"E","evalue":"v","traceback":["Traceback","Cell In[7], line 2","File \"<cell 7>\", line 3","Cell In[9], line 1"]}])"),
          "E[Traceback\nCell In[2], line 2\nFile \"<cell 2>\", line 3\nCell In[9], line 1]");
    check("what is written to stderr is no error", said(R"([{"output_type":"stream","name":"stderr","text":"warned"}])"), "T[warned]");
    check("a picture", said(R"([{"output_type":"display_data","data":{"image/png":"aGk="},"metadata":{"image/png":{"width":320}}}])"), "P320[" + note_said_picture("11111111", "hi", "png") + "]");
    check("an error of IPython's: without its rule", said(R"x([{"output_type":"error","ename":"E","evalue":"v","traceback":["------------------------------","E               Traceback (most recent call last)","E: v"]}])x"),
          "E[E  Traceback (most recent call last)\nE: v]");
    check("a number in a table", said(R"([{"output_type":"execute_result","data":{"text/html":"<table><tr><th>a</th></tr><tr><td>80.0</td></tr><tr><td>-1</td></tr></table>","text/plain":"x"}}])"),
          "M[| a |\n| ---: |\n| 80.0 |\n| -1 |]");
    check("a table", said(R"([{"output_type":"execute_result","data":{"text/html":"<table><tr><th></th><th>a|b</th></tr><tr><td>0</td><td align=\"right\">1</td></tr></table>","text/plain":"x"}}])"),
          "M[|  | a\\|b |\n| ---: | ---: |\n| 0 | 1 |]");
    check("math", said(R"([{"output_type":"execute_result","data":{"text/latex":"$\\displaystyle x^{2}$","text/plain":"x**2"}}])"), "M[$$\n\\displaystyle x^{2}\n$$]");
    std::string lines;
    for (int k = 1; k <= 3000; ++k) lines += std::to_string(k) + "\\n";
    const std::string cut = said(R"([{"output_type":"stream","name":"stdout","text":")" + lines + "\"}]");
    check("a long text without its middle", std::to_string(cut.find("\n500\n\xE2\x80\xA6 2000 lines left out\n2501\n") != std::string::npos), "1");
    const std::string wide = said(R"([{"output_type":"stream","name":"stdout","text":")" + std::string(200'000, 'x') + "\"}]");
    check("a long line cut", std::to_string(wide.size() < 70'000 && wide.ends_with("(134464 bytes left out)]")), "1");
}

int main() {
    kernels();
    saved();
    parts();
    uses();
    due();
    marked();
    outputs();
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
