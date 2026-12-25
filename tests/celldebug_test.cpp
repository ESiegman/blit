// A notebook's cells to the Debug tab and to their kernel
// (src/editor/celldebug.hpp): breakpoints of a document sent for the files
// its cells are named by, answers and stops said of the document, a cell
// with no breakpoint stopped at its first line. The kernel is played here.
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "celldebug.hpp"
#include "json.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

namespace {

// One line for a message: what matters of it here.
std::string brief(const std::string& text) {
    json::Doc doc;
    if (!doc.parse(text)) return "NOT JSON " + text;
    const json::Value m = doc.root();
    const json::Value a = m["type"].str() == "request" ? m["arguments"] : m["body"];
    std::string out(m["type"].str() == "event" ? m["event"].str() : m["command"].str());
    if (m["type"].str() == "response" && !m["success"].boolean()) out += " failed: " + std::string(m["message"].str());
    if (a["code"].is_string()) out += " <" + std::string(a["code"].str().substr(0, a["code"].str().find('\n'))) + ">";
    if (a["source"]["path"].is_string()) out += " " + std::string(a["source"]["path"].str());
    if (a["reason"].is_string()) out += " " + std::string(a["reason"].str());
    if (a["debugpy"].is_string()) out += " debugpy=" + std::string(a["debugpy"].str());
    if (a["line"].is_number()) out += ":" + std::to_string(a["line"].integer());
    for (const json::Value b : a["breakpoints"]) {
        out += " " + std::to_string(b["line"].integer());
        if (b["condition"].is_string()) out += "?" + std::string(b["condition"].str());
        if (m["type"].str() == "response") out += b["verified"].boolean() ? "+" : "-";
    }
    for (const json::Value f : a["stackFrames"]) out += " " + std::string(f["name"].str()) + "@" + std::string(f["source"]["path"].str()) + ":" + std::to_string(f["line"].integer());
    if (a["totalFrames"].is_number()) out += " of " + std::to_string(a["totalFrames"].integer());
    for (const json::Value t : a["targets"]) out += " " + std::to_string(t["id"].integer()) + "=" + std::to_string(t["line"].integer());
    if (a["description"].is_string() && m["event"].str() != "stopped") out += " " + std::string(a["description"].str());
    return out;
}

std::string brief(const std::vector<std::string>& all) {
    std::string out;
    for (const std::string& m : all) out += (out.empty() ? "" : " | ") + brief(m);
    return out;
}

struct Session {
    std::vector<DebugCell> cells;
    CellDap dap{"/w/a.ipynb", "/copy/debugpy", [this] { return cells; }};
    CellDap::Out out;
    i64 seq = 0;

    void tab(const std::string& command, const std::string& arguments = "{}") {
        json::Doc doc;
        if (!doc.parse("{\"type\":\"request\",\"seq\":" + std::to_string(++seq) + ",\"command\":\"" + command + "\",\"arguments\":" + arguments + "}")) return check("the test's JSON", command, "");
        dap.asked(doc.root(), &out);
    }
    void kernel(const std::string& message) {
        json::Doc doc;
        if (!doc.parse(message)) return check("the test's JSON", message, "");
        dap.said(doc.root(), &out);
    }
    void answer(i64 to, const std::string& command, const std::string& body = "{}", bool ok = true) {
        kernel("{\"type\":\"response\",\"seq\":9,\"request_seq\":" + std::to_string(to) + ",\"command\":\"" + command + "\",\"success\":" + (ok ? "true" : "false") + ",\"message\":" + (ok ? "\"\"" : "\"no\"") +
               ",\"body\":" + body + "}");
    }
    // What went to the kernel since, and to the tab. The kernel names the
    // files it is asked for, and takes every breakpoint but one on line 9.
    std::string sent() {
        const std::vector<std::string> now = std::exchange(out.kernel, {});
        for (const std::string& text : now) {
            json::Doc doc;
            if (!doc.parse(text)) continue;
            const json::Value r = doc.root(), a = r["arguments"];
            if (r["command"].str() == "dumpCell") {
                const std::string code(a["code"].str());
                answer(r["seq"].integer(), "dumpCell", "{\"sourcePath\":\"/k/" + code.substr(0, code.find_first_of(" \n=(")) + ".py\"}");
            }
            if (r["command"].str() == "setBreakpoints") {
                std::string list;
                for (const json::Value b : a["breakpoints"])
                    list += (list.empty() ? "" : ",") + ("{\"id\":" + std::to_string(++id) + ",\"verified\":" + (b["line"].integer() == 9 ? "false" : "true") + ",\"line\":" + std::to_string(b["line"].integer())) +
                            ",\"source\":{\"path\":\"" + std::string(a["source"]["path"].str()) + "\"}}";
                answer(r["seq"].integer(), "setBreakpoints", "{\"breakpoints\":[" + list + "]}");
            }
        }
        return brief(now);
    }
    i64 id = 0;
    std::string told() { return brief(std::exchange(out.tab, {})); }
};

const std::string kDoc = "{\"source\":{\"path\":\"/w/a.ipynb\"},\"breakpoints\":[";

}  // namespace

int main() {
    check("a cell's first line", std::to_string(cell_first_line("\n# note\n%time\nx = 1\n")), "3");
    check("a cell of comments", std::to_string(cell_first_line("# a\n# b")), "0");

    // Two cells: "a" at line 11 of the document (from 1), three lines; "b" at 21, two.
    {
        Session s;
        s.cells = {{"a = 1\ndef f():\n    return a\n", 10, false}, {"b = f()\nb\n", 20, true}};
        s.tab("initialize", "{\"clientID\":\"blit\"}");
        check("the copy of debugpy told", s.sent(), "initialize debugpy=/copy/debugpy");
        s.answer(1, "initialize", "{\"supportsX\":true}");
        check("initialize answered", s.told(), "initialize");
        s.kernel(R"({"type":"event","event":"terminated","seq":7,"body":{}})");
        check("the end of the session before, heard late", s.told(), "");
        s.tab("attach");
        s.tab("setBreakpoints", kDoc + "{\"line\":13,\"condition\":\"a > 0\"},{\"line\":15},{\"line\":22}]}");
        s.tab("setBreakpoints", "{\"source\":{\"path\":\"/w/lib.py\"},\"breakpoints\":[{\"line\":4}]}");
        s.tab("configurationDone");
        check("the cells' files asked for, the rest waits", s.sent(), "dumpCell <a = 1> | dumpCell <b = f()> | attach | setBreakpoints /w/lib.py 4");
        check("each cell's own breakpoints", s.sent(), "setBreakpoints /k/a.py 3?a > 0 | setBreakpoints /k/b.py 2 | configurationDone");
        check("the answers put together", s.told(), "setBreakpoints 4+ | setBreakpoints 13+ 15- 22+");
        check("not to be run before the debugger is there", s.dap.ready() ? "ready" : "not yet", "not yet");
        s.answer(5, "configurationDone");
        s.answer(2, "attach");
        check("then", s.dap.ready() ? "ready" : "not yet", "ready");
        s.told();

        s.kernel(R"({"type":"event","event":"stopped","seq":1,"body":{"reason":"breakpoint","threadId":1}})");
        check("a stop", s.told(), "stopped breakpoint");
        s.answer(7, "stackTrace", R"({"stackFrames":[{"id":1,"name":"f","line":3,"source":{"path":"/k/a.py"}},{"id":2,"name":"<module>","line":1,"source":{"path":"/k/b.py"}},{"id":3,"name":"run_code","line":88,"source":{"path":"/lib/ipython.py"}}],"totalFrames":3})");
        check("the frames of the document, the kernel's left out", s.told(), "stackTrace f@/w/a.ipynb:13 <module>@/w/a.ipynb:21 of 2");
        s.answer(8, "stackTrace", R"({"stackFrames":[{"id":3,"name":"g","line":88,"source":{"path":"/lib/x.py"}}],"totalFrames":1})");
        check("another thread's, as they are", s.told(), "stackTrace g@/lib/x.py:88 of 1");
        s.answer(9, "exceptionInfo", R"({"description":"File \"/k/a.py\", line 2, in f, then File \"/k/b.py\", line 1"})");
        check("a traceback", s.told(), "exceptionInfo File \"/w/a.ipynb\", line 12, in f, then File \"/w/a.ipynb\", line 21");
        const auto left = [&](const std::vector<std::string>& names) {
            std::string list, out;
            for (const std::string& n : names) list += (list.empty() ? "" : ",") + ("{\"name\":\"" + n + "\",\"value\":\"1\"}");
            s.answer(11, "variables", "{\"variables\":[" + list + "]}");
            json::Doc doc;
            if (doc.parse(s.out.tab.at(0)))
                for (const json::Value v : doc.root()["body"]["variables"]) out += (out.empty() ? "" : " ") + std::string(v["name"].str());
            s.out.tab.clear();
            return out;
        };
        check("a cell's names, without IPython's", left({"In", "Out", "exit", "x", "_mine", "_", "__", "_1", "_dh", "_i", "_i12", "_ih", "_oh", "_id"}), "x _mine _id");
        check("an object's members, all of them", left({"In", "Out", "_1", "x"}), "In Out _1 x");
        s.kernel(R"({"type":"event","event":"breakpoint","seq":1,"body":{"reason":"changed","breakpoint":{"id":1,"line":3,"source":{"path":"/k/a.py"}}}})");
        check("an event's place", s.out.tab.at(0).find(R"("line":13)") != std::string::npos ? "moved" : s.out.tab.at(0), "moved");
        s.told();

        // An output of three lines came under the first cell; a breakpoint is taken from it and one set.
        s.cells[1].line = 23;
        s.answer(10, "stackTrace", R"({"stackFrames":[{"id":2,"name":"<module>","line":1,"source":{"path":"/k/b.py"}}],"totalFrames":3})");
        check("the document moved", s.told(), "stackTrace <module>@/w/a.ipynb:24 of 1");
        s.tab("setBreakpoints", kDoc + "{\"line\":24}]}");
        check("none left in a cell", s.sent(), "setBreakpoints /k/a.py | setBreakpoints /k/b.py 1");
        check("answered", s.told(), "setBreakpoints 24+");
        s.tab("gotoTargets", "{\"source\":{\"path\":\"/w/a.ipynb\"},\"line\":25}");
        check("a jump asked for", s.sent(), "gotoTargets /k/b.py:2");
        s.answer(s.seq, "gotoTargets", R"({"targets":[{"id":5,"label":"b","line":2}]})");
        check("and answered", s.told(), "gotoTargets 5=25");
        s.tab("gotoTargets", "{\"source\":{\"path\":\"/w/a.ipynb\"},\"line\":2}");
        check("a jump outside the cells", s.sent() + s.told(), "gotoTargets failed: that line is in no cell of this kernel");

        // A cell written since has its file asked for first; all taken away.
        s.cells.push_back({"c = 3\n", 40, false});
        s.tab("setBreakpoints", kDoc + "{\"line\":41}]}");
        check("a new cell", s.sent(), "dumpCell <c = 3>");
        check("a new cell's breakpoint", s.sent(), "setBreakpoints /k/b.py | setBreakpoints /k/c.py 1");
        s.told();
        s.tab("setBreakpoints", kDoc + "]}");
        check("none", s.sent(), "setBreakpoints /k/c.py");
        check("none, answered", s.told(), "setBreakpoints");
        s.tab("setBreakpoints", kDoc + "]}");
        check("none and none before", s.sent() + s.told(), "setBreakpoints");
        check("the end", brief(s.dap.over()), "terminated");
    }

    // No breakpoint: stopped at the first line, once.
    {
        Session s;
        s.cells = {{"# first\nx = 1\n", 4, false}, {"# first\nx = 1\n", 14, true}};
        s.tab("initialize");
        s.sent();
        s.answer(1, "initialize");
        s.tab("configurationDone");
        check("one file for two cells of one text", s.sent(), "dumpCell <# first>");
        check("its first line", s.sent(), "setBreakpoints /k/#.py 2 | configurationDone");
        s.told();
        s.tab("setBreakpoints", kDoc + "{\"line\":17}]}");
        check("no line of a cell", s.sent(), "setBreakpoints /k/#.py 2");
        check("answered so", s.told(), "setBreakpoints 17-");
        s.tab("setBreakpoints", kDoc + "{\"line\":15}]}");
        check("one set before it stops", s.sent(), "setBreakpoints /k/#.py 2 1");
        check("the answer is of that one", s.told(), "setBreakpoints 15+");
        s.answer(2, "configurationDone");
        s.answer(1, "attach");
        s.told();
        s.kernel(R"({"type":"event","event":"stopped","seq":1,"body":{"reason":"breakpoint","threadId":1,"hitBreakpointIds":[1]}})");
        check("a stop at the start", s.told(), "stopped entry");
        check("which then is no breakpoint", s.sent(), "setBreakpoints /k/#.py 1");
        s.answer(7, "stackTrace", R"({"stackFrames":[{"id":2,"name":"<module>","line":2,"source":{"path":"/k/#.py"}}],"totalFrames":1})");
        check("of two alike, the one being run", s.told(), "stackTrace <module>@/w/a.ipynb:16 of 1");
        s.kernel(R"({"type":"event","event":"stopped","seq":1,"body":{"reason":"step","threadId":1}})");
        check("the next stop", s.told() + s.sent(), "stopped step");
    }

    // A note's cells that include a block (lines 31 and 32 of it): the cell
    // debugged is its line 11, the block, its line 13; the other the block
    // twice; and the block is a cell of its own.
    {
        Session s;
        s.cells = {{"b = [\nh = a\nh += 1\nh = a\nh += 1\n]", 20, false, {20, 30, 31, 30, 31, 22}}, {"a = 1\nh = a\nh += 1\nprint(h)", 10, true, {10, 30, 31, 12}}, {"h = a\nh += 1", 30, false}};
        s.tab("initialize");
        s.sent();
        s.answer(1, "initialize");
        s.told();
        s.tab("setBreakpoints", kDoc + "{\"line\":32},{\"line\":13},{\"line\":12}]}");
        check("the files of all three", s.sent(), "dumpCell <b = [> | dumpCell <a = 1> | dumpCell <h = a>");
        check("a block's breakpoint, in each that has it", s.sent(), "setBreakpoints /k/a.py 3 4 | setBreakpoints /k/b.py 3 5 | setBreakpoints /k/h.py 2");
        check("answered once each, the line that includes it is none", s.told(), "setBreakpoints 32+ 13+ 12-");
        s.answer(7, "stackTrace", R"({"stackFrames":[{"id":1,"name":"f","line":3,"source":{"path":"/k/a.py"}},{"id":2,"name":"<module>","line":4,"source":{"path":"/k/a.py"}}],"totalFrames":2})");
        check("its frames", s.told(), "stackTrace f@/w/a.ipynb:32 <module>@/w/a.ipynb:13 of 2");
        s.answer(9, "exceptionInfo", R"({"description":"File \"/k/a.py\", line 2, in f"})");
        check("its traceback", s.told(), "exceptionInfo File \"/w/a.ipynb\", line 31, in f");
        s.tab("gotoTargets", "{\"source\":{\"path\":\"/w/a.ipynb\"},\"line\":31}");
        check("a jump into a block: the one of the cell debugged", s.sent(), "gotoTargets /k/a.py:2");
        s.answer(s.seq, "gotoTargets", R"({"targets":[{"id":5,"label":"h","line":2}]})");
        check("and answered", s.told(), "gotoTargets 5=31");
    }

    // A kernel whose debugger takes nothing.
    {
        Session s;
        s.cells = {{"a = 1\n", 0, true}};
        s.tab("initialize");
        s.out.kernel.clear();
        s.answer(1, "initialize", "{}", false);
        check("no debugger", s.told() + s.sent(), "initialize failed: no");
        s.tab("setBreakpoints", kDoc + "{\"line\":1}]}");
        const std::string name = s.out.kernel.at(0);
        s.out.kernel.clear();
        json::Doc doc;
        if (doc.parse(name)) s.answer(doc.root()["seq"].integer(), "dumpCell", "{}", false);
        check("no file", s.sent() + s.told(), "setBreakpoints 1-");
    }
    std::printf(failed ? "%d failed\n" : "celldebug ok\n", failed);
    return failed != 0;
}
