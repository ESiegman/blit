// A notebook's outputs as they are read and drawn: a terminal's colours
// (nb_ansi), an HTML table's cells and caption (nb_outputs), an output or a
// widget in a line (notebook.hpp), and a running cell's outputs, put in it
// as the whole list of them would be.
#include <algorithm>
#include <cstdio>
#include <string>

#include "json.hpp"
#include "nbview.hpp"
#include "notebook.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// The runs of a text: each with its ink ("text": none given), its style and that it has a background.
static std::string runs(const std::string& codes) {
    std::string out;
    for (const MdRun& r : nb_ansi("\x1b[" + codes + "mx", kMdText))
        out += r.text + (r.ink == kMdText ? " text" : " ink" + std::to_string(r.ink)) + (r.style & kMdItalic ? " italic" : "") + (r.style & kMdBold ? " bold" : "") + (r.tone == kMdNoTone ? "" : " back");
    return out;
}

static std::string html(const std::string& h) {
    std::string list = "[{\"output_type\": \"display_data\", \"metadata\": {}, \"data\": {\"text/html\": ";
    json::quote(list, h);
    list += "}}]";
    std::string out;
    for (const NbOutput& o : nb_outputs(list, {}))
        for (const NbPart& p : o.parts) {
            out += out.empty() ? "" : " / ";
            if (p.kind != NbPart::kTable) {
                out += p.text;
                continue;
            }
            for (const auto& row : p.cells) {
                out += "[";
                for (size_t i = 0; i < row.size(); ++i) out += (i ? "," : "") + row[i];
                out += "]";
            }
        }
    std::erase(out, '\n');
    return out;
}

static std::string note(const std::string& list) {
    NotebookCell c;
    return notebook_set_outputs(&c, list, 1) ? c.output : "not a list";
}

static std::string stream(const std::string& text) {
    std::string out = "{\"output_type\": \"stream\", \"name\": \"stdout\", \"text\": ";
    json::quote(out, text);
    return out + "}";
}

static std::string widgets(const std::string& state, const std::string& id) {
    return notebook_widgets("{\"cells\": [], \"metadata\": {\"widgets\": {\"application/vnd.jupyter.widget-state+json\": {\"state\": {" + state + "}}}}}")[id];
}

static void colours() {
    const std::string red = runs("38;2;255;0;0"), indexed = runs("38;5;196");
    check("a colour, as it always was", red == runs("0") ? "none" : "one", "one");
    check("with colons, a colour space's place empty", runs("38:2::255:0:0"), red);
    check("with colons and none", runs("38:2:255:0:0"), red);
    check("an indexed one with colons", runs("38:5:196"), indexed);
    check("and what comes after them", runs("38:2::255:0:0;1"), red + " bold");
    check("a background with colons", runs("48:2::255:0:0"), "x text back");
    check("a wavy underline is not italic", runs("4:3"), "x text");
    check("nor its colour a text's", runs("58:2::255:0:0"), "x text");
    check("nor its colour's numbers styles", runs("58;5;3;1"), "x text bold");
}

static void tables() {
    check("a < that begins no tag: text", html("<table><tr><td>a < b</td><td>1 <2 and <b>c</b></td></tr></table>"), "[,][a \\< b,1 \\<2 and c]");
    const std::string said = html("<table><caption>Losses</caption><tr><th>n</th></tr><tr><td>1</td></tr></table>");
    check("a table's caption, above it", said, "Losses / [n][1]");
}

static void lines() {
    check("a bar's last frame", note("[" + stream("start\n 10%\r 50%\r100%\n") + "]"), "100%");
    check("lines that end in \\r\\n", note("[" + stream("one\r\ntwo\r\n") + "]"), "two");
    check("HTML's < in a widget's line", widgets("\"a\": {\"model_name\": \"HTMLModel\", \"state\": {\"value\": \"1 < 2 <b>yes</b>\"}}", "a"), "1 < 2 yes");

    // Boxes each holding the next twice: 2^40 lines, were each made again.
    std::string state;
    for (int i = 0; i < 40; ++i) {
        const std::string kid = "\"IPY_MODEL_m" + std::to_string(i + 1) + "\"";
        state += "\"m" + std::to_string(i) + "\": {\"model_name\": \"VBoxModel\", \"state\": {\"children\": [" + kid + ", " + kid + "]}}, ";
    }
    state += "\"m40\": {\"model_name\": \"LabelModel\", \"state\": {\"value\": \"leaf\"}}";
    const std::string box = widgets(state, "m0");
    check("boxes in boxes: a line of a length to show", box.size() > 4 && box.size() < 1100 ? "yes" : std::to_string(box.size()), "yes");
    check("one that holds itself", widgets("\"a\": {\"model_name\": \"VBoxModel\", \"state\": {\"children\": [\"IPY_MODEL_a\"]}}", "a").size() < 20 ? "ends" : "does not", "ends");
}

// What a cell has once these outputs are put in it, against the whole list's.
static void put_as_listed(const std::string& what, const NotebookOutputs& outs, size_t most) {
    NotebookCell a, b;
    notebook_set_outputs(&a, outs.list(most), 3);
    outs.put(&b, 3, most);
    check(what + ": the note", b.output, a.output);
    check(what + ": the count", std::to_string(b.count), std::to_string(a.count));
    check(what + ": the outputs", b.outputs ? *b.outputs : "none", a.outputs ? *a.outputs : "none");
}

static void running() {
    NotebookOutputs outs;
    put_as_listed("nothing yet", outs, SIZE_MAX);
    outs.add(stream("hello\nworld\n"));
    put_as_listed("a stream", outs, SIZE_MAX);
    outs.add("{\"output_type\": \"display_data\", \"metadata\": {}, \"data\": {\"image/png\": \"AAAA\", \"text/plain\": [\"<Figure>\"]}}", "fig");
    put_as_listed("and a picture", outs, SIZE_MAX);
    outs.add("{\"output_type\": \"display_data\", \"metadata\": {\"k\": [1, {}]}, \"data\": {\"image/png\": \"BBBB\", \"text/plain\": [\"<Figure>\"]}}", "fig");
    put_as_listed("the picture drawn again", outs, SIZE_MAX);
    outs.add("{\"output_type\": \"execute_result\", \"execution_count\": 3, \"metadata\": {}, \"data\": {\"text/html\": \"<table></table>\", \"text/plain\": \"a\\nb\"}}");
    put_as_listed("a table", outs, SIZE_MAX);
    std::string many;
    for (int i = 0; i < 5000; ++i) many += "line " + std::to_string(i) + "\n";
    outs.add(stream(many));
    put_as_listed("a long stream, cut", outs, 4096);
    outs.add("{\"output_type\": \"error\", \"ename\": \"E\", \"evalue\": \"\\u001b[31mno\\u001b[0m\\tway\", \"traceback\": []}");
    put_as_listed("an error", outs, SIZE_MAX);

    // One long line: its start and, as it grows, its end.
    NotebookOutputs one;
    one.add(stream(std::string(10'000, 'a') + "THE END"));
    const std::string cut = one.list(1000);
    check("one long line: its end is there", cut.find("THE END") != std::string::npos ? "yes" : "no", "yes");
    check("cut", cut.size() < 1300 && cut.find("\xE2\x80\xA6") != std::string::npos ? "yes" : "no", "yes");
}

int main() {
    colours();
    tables();
    lines();
    running();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("nboutput: all passed\n");
    return failed ? 1 : 0;
}
