// The language server client (src/lsp/lsp.cpp) against servers that say
// just what a case needs: this program itself, run as `--serve CASE LOG`,
// which writes each message it is sent to LOG. (A person's way through the
// window, with tests/fake_lsp.cpp behind it: tests/drive/lsp.py.)
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <unistd.h>

#include "editor.hpp"
#include "json.hpp"
#include "lsp.hpp"
#include "rpc.hpp"

using namespace blit;
using json::Value;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// ---------------------------------------------------------------- the server

static void send(const std::string& body) {
    const std::string s = rpc_frame(body);
    std::fwrite(s.data(), 1, s.size(), stdout);
    std::fflush(stdout);
}

static std::string error_at(int line, const char* source) {
    const std::string l = std::to_string(line);
    return R"({"range":{"start":{"line":)" + l + R"(,"character":0},"end":{"line":)" + l + R"(,"character":1}},"severity":1,"message":"wrong","source":")" + source + "\"}";
}

static void serve(const std::string& what, const std::string& log_path) {
    std::ofstream log(log_path, std::ios::app);
    FrameReader in;
    char buf[65536];
    for (ssize_t n; (n = ::read(0, buf, sizeof buf)) > 0;) {
        in.feed({buf, static_cast<size_t>(n)});
        for (FrameReader::Got m = in.next(); m.kind != FrameReader::Got::kNone; m = in.next()) {
            json::Doc d;
            if (m.kind != FrameReader::Got::kMessage || !d.parse(std::string(m.text))) continue;
            const std::string method(d.root()["method"].str()), id = std::to_string(d.root()["id"].integer(0));
            const Value params = d.root()["params"];
            log << method << ' ' << (method == "$/cancelRequest" ? std::to_string(params["id"].integer(0)) : method == "workspace/didChangeConfiguration" ? std::string(m.text) : id) << std::endl;
            if (method == "initialize") {
                send(rpc_answer(id, std::string(R"({"capabilities":{"textDocumentSync":{"openClose":true,"change":)") + (what == "stuck" ? "1" : "2") +
                                        R"(},"completionProvider":{"resolveProvider":true},"hoverProvider":true,"definitionProvider":true,"referencesProvider":true,"renameProvider":true,"workspaceSymbolProvider":true)" + (what == "bytes" ? R"(,"positionEncoding":"utf-8")" : "") + "}}"));
            } else if (method == "textDocument/didOpen") {
                const std::string uri(params["textDocument"]["uri"].str());
                if (what == "main" || what == "lint") {
                    std::string list = error_at(0, what.c_str());
                    if (what == "lint") list += "," + error_at(1, "lint");
                    send(rpc_notice("textDocument/publishDiagnostics", R"({"uri":")" + uri + R"(","diagnostics":[)" + list + "]}"));
                }
                if (what == "stuck")  // (nothing read until the test says so)
                    for (int i = 0; i < 2000 && !std::filesystem::exists(log_path + ".go"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            } else if (method == "textDocument/completion") {
                send(rpc_answer(id, R"([{"label":"one","data":1},{"label":"two","data":2}])"));
            } else if (method == "completionItem/resolve") {
                // (The first is answered only when it is asked for again.)
                static int first = 0;
                const std::string label(params["label"].str());
                if (label == "one" && first++ == 0) continue;
                send(rpc_answer(id, R"({"label":")" + label + R"(","documentation":"about )" + label + "\"}"));
            } else if (method == "textDocument/rename") {
                // A file with nothing to change in it, one made, and its text: a snippet's.
                const std::string dir = "file://" + log_path.substr(0, log_path.rfind('/'));
                const std::string none = R"({"textDocument":{"uri":")" + dir + R"(/a.cpp","version":null},"edits":[]})";
                const std::string text = R"({"textDocument":{"uri":")" + dir + R"(/new.hpp","version":null},"edits":[{"range":{"start":{"line":0,"character":0},"end":{"line":0,"character":0}},)"
                                         R"("insertTextFormat":2,"newText":"${TM_SELECTED_TEXT:kept} ${1:x} \\$1"}]})";
                send(rpc_answer(id, R"({"documentChanges":[)" + none + R"(,{"kind":"create","uri":")" + dir + R"(/new.hpp"},)" + text + "]}"));
            } else if (method == "workspace/symbol") {
                const std::string file = "file://" + log_path.substr(0, log_path.rfind('/')) + "/" + what + ".x";
                send(rpc_answer(id, R"([{"name":")" + what + R"(","kind":12,"location":{"uri":")" + file + R"(","range":{"start":{"line":0,"character":3},"end":{"line":0,"character":4}}}}])"));
            } else if (method == "shutdown") {
                send(rpc_answer(id, "null"));
            } else if (method == "exit") {
                return;
            }
        }
    }
}

// ---------------------------------------------------------------- the client

struct Case {
    std::string dir, self;
    Lsp lsp;
    Editor ed;

    Case(const std::string& name, const std::string& self_path) : dir((std::filesystem::temp_directory_path() / ("lspclient." + name)).string()), self(self_path) {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
        dir = std::filesystem::canonical(dir).string();
    }
    ~Case() {
        lsp.shutdown();
        std::filesystem::remove_all(dir);
    }
    LspServer server(const std::string& what) const {
        LspServer s;
        s.name = what;
        s.command = {self, "--serve", what, dir + "/" + what + ".log"};
        s.languages = {"cpp"};
        return s;
    }
    std::string log(const std::string& what) const {
        std::ifstream f(dir + "/" + what + ".log");
        return {std::istreambuf_iterator<char>(f), {}};
    }
    // Until `done`, or ten seconds; what poll() said meanwhile.
    bool until(const std::function<bool(u32 news)>& done) {
        for (int i = 0; i < 1000; ++i) {
            const u32 news = lsp.poll();
            if (done(news)) return true;
            lsp.wait(10);
        }
        return false;
    }
    void open(const std::string& text, const std::vector<LspServer>& servers) {
        const std::string lang = servers[0].languages[0], path = dir + "/a." + lang;
        std::ofstream(path) << text;
        ed.open_bytes(path, text);
        lsp.open(1, ed, path, lang, servers);
        lsp.follow(1);
        check("the server is up", std::to_string(until([&](u32) { return lsp.ready(); })), "1");
    }
};

static size_t count(const std::string& s, const std::string& what) {
    size_t n = 0;
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) ++n;
    return n;
}

static void problems_by_server(const std::string& self) {
    Case c("rows", self);
    LspServer lint = c.server("lint");
    lint.roles = {"diagnostics"};
    c.open("int a;\nint b;\n", {c.server("main"), lint});
    c.until([&](u32) { return c.lsp.diagnostics().size() == 3; });
    std::string got;
    for (const Lsp::ServerRow& r : c.lsp.server_rows()) got += r.name + " " + std::to_string(r.errors) + "; ";
    check("each server's errors are its own, in a file two servers read", got, "main 1; lint 2; ");
}

static void symbols_counted_as_their_server_does(const std::string& self) {
    Case c("symbols", self);
    c.open("int a;\n", {c.server("bytes")});
    LspServer other = c.server("units");
    other.languages = {"rust"};
    Editor ed;
    std::ofstream(c.dir + "/b.rs") << "b\n";
    ed.open_bytes(c.dir + "/b.rs", "b\n");
    c.lsp.open(2, ed, c.dir + "/b.rs", "rust", {other});
    c.until([&](u32) { bool ready = false; return c.lsp.server_of(2, &ready) && ready; });
    c.lsp.find_symbols("s");
    c.until([&](u32) { return c.lsp.found_symbols().size() == 2; });
    std::string got;
    for (const char* name : {"bytes", "units"})
        for (const LspSymbol& y : c.lsp.found_symbols())
            if (y.name == name) got += y.name + (y.utf16 ? " in UTF-16; " : " in UTF-8; ");
    check("a symbol's place is counted as the server that gave it counts", got, "bytes in UTF-8; units in UTF-16; ");
    c.lsp.close_doc(2);
}

static void resolved_after_moving_off(const std::string& self) {
    Case c("resolve", self);
    c.open("on\n", {c.server("list")});
    c.lsp.complete(2, 0);
    c.until([&](u32) { return c.lsp.completions().size() == 2; });
    c.lsp.resolve_completion(0);
    c.lsp.resolve_completion(1);  // (moved on before the first was answered)
    c.until([&](u32) { return !c.lsp.completions()[1].doc.empty(); });
    c.lsp.resolve_completion(0);
    c.until([&](u32) { return !c.lsp.completions()[0].doc.empty(); });
    check("an item come back to is asked about again", c.lsp.completions()[0].doc + ", " + c.lsp.completions()[1].doc, "about one, about two");
    const size_t asked = count(c.log("list"), "completionItem/resolve");
    c.lsp.resolve_completion(0);
    c.lsp.poll();
    check("and not once it is known", std::to_string(asked) + (c.lsp.completions()[0].resolve.empty() ? "" : " still to ask"), "3");
}

static void edits_in_their_places(const std::string& self) {
    Case c("rename", self);
    c.open("int a;\n", {c.server("edits")});
    c.lsp.rename(4, "b");
    c.until([](u32 news) { return (news & Lsp::kRename) != 0; });
    const LspWorkspaceEdit& e = c.lsp.rename_edit();
    std::string got;
    for (size_t i = 0; i <= e.files.size(); ++i) {
        for (const LspFileOp& op : e.ops)
            if (op.at == i) got += "make " + op.path.substr(op.path.rfind('/') + 1) + "; ";
        if (i < e.files.size()) got += "write " + e.files[i].path.substr(e.files[i].path.rfind('/') + 1) + " '" + e.files[i].edits.at(0).text + "'; ";
    }
    check("a file made before it is written to, after one with nothing to change; a snippet's names give their default", got, "make new.hpp; write new.hpp 'kept x $1'; ");
}

static void questions_let_go(const std::string& self) {
    Case c("inspect", self);
    c.open("int one;\nint two;\n", {c.server("silent")});
    c.lsp.inspect(4);
    c.until([&](u32) { return count(c.log("silent"), "textDocument/hover") == 1; });
    const size_t asked = c.lsp.inspected().waiting;
    c.lsp.inspect(13);
    c.until([&](u32) { return count(c.log("silent"), "textDocument/hover") == 2 && count(c.log("silent"), "$/cancelRequest") >= asked; });
    check("the questions about the name before are taken back", std::to_string(count(c.log("silent"), "$/cancelRequest")), std::to_string(asked));
}

static void a_server_that_stops_reading(const std::string& self) {
    Case c("stuck", self);
    c.open(std::string(400'000, 'x') + "\n", {c.server("stuck")});
    // (Forty keys while it reads nothing, each a whole new text to send.)
    for (int i = 0; i < 40; ++i) {
        c.ed.insert("y");
        c.lsp.refresh(1);
        c.lsp.tick();
        c.lsp.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::ofstream(c.dir + "/stuck.log.go") << "read again";
    c.lsp.hover(0);
    c.until([&](u32) { return c.log("stuck").find("textDocument/hover") != std::string::npos; });
    const size_t texts = count(c.log("stuck"), "textDocument/didChange");
    check("the newest text sent, not one for every key", texts >= 1 && texts <= 12 ? "few" : std::to_string(texts) + " of them", "few");
}

static void a_lua_library_kept(const std::string& self) {
    const auto told = [&](const std::string& name, const std::string& settings) {
        Case c(name, self);
        LspServer s = c.server("lua");
        s.languages = {"lua"};
        s.settings = settings;
        c.lsp.set_lua_library([](const std::string&) { return std::string("/blit/api"); });
        c.open("x\n", {s});
        c.until([&](u32) { return c.log("lua").find("didChangeConfiguration") != std::string::npos; });
        const std::string log = c.log("lua");
        const size_t at = log.find("\"library\":");
        return at == std::string::npos ? log : log.substr(at + 10, log.find_first_of("]}", at) - at - 9);
    };
    check("blit's library after the user's own", told("lua1", R"({"Lua":{"workspace":{"library":["/mine","/other"]}}})"), R"(["/mine","/other","/blit/api"])");
    check("alone where they name none", told("lua2", R"({"Lua":{"hint":{"enable":true}}})"), R"(["/blit/api"])");
    check("with theirs written as a table of folders", told("lua3", R"({"Lua":{"workspace":{"library":{"/mine":true}}}})"), R"({"/blit/api":true,"/mine":true})");
}

static std::string plain(const std::string& md) {
    std::vector<InfoLine> lines;
    Lsp::markdown_lines(md, true, &lines);
    std::string out;
    for (const InfoLine& l : lines) out += (out.empty() ? "" : "|") + l.text;
    return out;
}

static void stopped_by_hand(const std::string& self) {
    Case c("held", self);
    LspServer lint = c.server("lint");
    lint.roles = {"diagnostics"};
    const std::vector<LspServer> servers = {c.server("main"), lint};
    c.open("int a;\nint b;\n", servers);
    c.until([&](u32) { return c.lsp.diagnostics().size() == 3; });
    const std::string root = c.lsp.server_rows()[0].root;
    const auto again = [&] {
        const bool on = c.lsp.open(1, c.ed, c.dir + "/a.cpp", "cpp", servers);
        c.lsp.follow(1);
        return on;
    };
    const auto running = [&] {
        std::string out;
        for (const Lsp::ServerRow& r : c.lsp.server_rows()) out += (out.empty() ? "" : " ") + r.name;
        return out;
    };
    // The one beside the file's own: the file keeps its own, and has the other back when it is started again.
    check("one there", std::to_string(c.lsp.hold_server("lint", root)), "1");
    check("the other goes on", running(), "main");
    c.until([&](u32) { return c.lsp.diagnostics().size() == 1; });
    check("what it said is gone", std::to_string(c.lsp.diagnostics().size()), "1");
    c.lsp.close_doc(1);
    again();
    check("not started for a file opened later", running(), "main");
    check("started by hand", std::to_string(c.lsp.restart_server("lint", root)), "1");
    again();
    check("both again", running(), "main lint");
    check("and what it says", std::to_string(c.until([&](u32) { return c.lsp.diagnostics().size() == 3; })), "1");
    // The file's own.
    check("the file's own", std::to_string(c.lsp.hold_server("main", root)), "1");
    check("the file has none", std::to_string(again()), "0");
    const Lsp::Down* d = c.lsp.down_of(1);
    check("and why", d ? d->why + (d->held && d->by_hand ? ", held" : "") : "nothing", "main was stopped, held");
    check("nothing to wait for", std::to_string(c.lsp.next_tick_ns() == 0 || !c.lsp.tick()), "1");
    check("no such server", std::to_string(c.lsp.hold_server("other", root)), "0");
    check("restarted for the file", c.lsp.restart(1), "main");
    check("on it again", std::to_string(again()), "1");
}

static void markdown() {
    check("a code span as it is written", plain("Returns `a * b *c` and `x[i](y)`"), "Returns a * b *c and x[i](y)");
    check("a pointer's star in one", plain("Takes `char **argv`, `__init__` and `a &lt; b`"), "Takes char **argv, __init__ and a &lt; b");
    check("two marks around one with a mark in it", plain("``a`b``"), "a`b");
    check("emphasis taken out in pairs", plain("*one* **two** ***three*** __four__"), "one two three four");
    check("a star with no other stays", plain("2 *x and 5* 3"), "2 x and 5 3");
    check("a multiplication", plain("a * b, *p"), "a * b, *p");
    check("a name with two underscores", plain("my__name and __init"), "my__name and __init");
    check("a link's text, and what is in it", plain("[`std::sort`](https://x.y/a_(b) and [**bold**](u)"), "std::sort and bold");
    check("a backslash's own", plain("\\*not\\* it"), "*not* it");
}

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "--serve") return serve(argv[2], argv[3]), 0;
    const std::string self = std::filesystem::absolute(argv[0]).string();
    problems_by_server(self);
    symbols_counted_as_their_server_does(self);
    resolved_after_moving_off(self);
    edits_in_their_places(self);
    questions_let_go(self);
    a_server_that_stops_reading(self);
    a_lua_library_kept(self);
    stopped_by_hand(self);
    markdown();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("lspclient: all passed\n");
    return failed ? 1 : 0;
}
