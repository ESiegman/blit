// Claude Code's IDE integration (ideserver.hpp has the wire and the lock
// file): `claude` run in a terminal of blit's finds blit through
// CLAUDE_CODE_SSE_PORT and the lock file, connects, and asks through MCP's
// tools what VS Code's and JetBrains' extensions answer, as
// claudecode.nvim's PROTOCOL.md lists them ("Available MCP Tools"): the
// files open, the selection (and selection_changed as it changes), the
// problems, a file opened, a proposed change shown as a diff whose answer
// waits until it is accepted (a) or rejected (r) in blit, a file's unsaved
// state and its saving, the diff tabs closed. Positions are as
// claudecode.nvim gives them (PROTOCOL.md, "Selection Updates"): lines and
// characters from 0, a character a byte of its line, the end just after.
//
// A terminal on another machine (ssh://) gets a server of its own: blit's
// agent there listens on a port of that machine's loopback, each connection
// joined to that server here (Reverse: the agent's --accept, as ssh -R), and
// the lock file is written there, so that `claude` there finds it as it
// would a local IDE. Its paths are that machine's; blit's are ssh://host/...
//
// Nothing here runs anything: Claude Code asks, and blit opens, shows,
// saves or answers. The server listens on 127.0.0.1 only and takes only a
// connection with the lock file's token (ideserver.cpp).
#include <SDL3/SDL.h>

#include <dirent.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <functional>
#include <set>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "builds.hpp"
#include "gitpanel.hpp"
#include "scripthooks.hpp"
#include "buildscan.hpp"
#include "forward.hpp"
#include "fsio.hpp"
#include "ideserver.hpp"
#include "json.hpp"
#include "lsp.hpp"
#include "netlog.hpp"
#include "remote.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

struct App::IdeUi {
    // A server: this machine's (host ""), or one for another machine's
    // terminals, reached from there through blit's agent.
    struct End {
        std::string host;
        std::string token;
        std::vector<std::string> folders;  // as its lock file names them (that machine's paths)
        std::string written;               // the lock file's JSON as last written ("" none)
        std::shared_ptr<Reverse> reverse;  // (another machine's: the port there that reaches the server here)
        u16 there = 0;                     // (another machine's: the port its lock file is written for; 0 none)
        bool writing = false;              // (a worker is writing or removing it there)
        IdeServer server;                  // (last: stopped first)
    };
    struct Event {
        u8 kind = 0;  // 0 opened, 1 a message, 2 gone
        u64 client = 0;
        End* end = nullptr;
        std::string text;
    };
    // A change Claude Code proposed (openDiff), in a tab until it is
    // answered and the tab closed.
    struct Diff {
        u64 client = 0;
        std::string id;    // the request's id, as JSON (its answer waits)
        std::string tab;   // its tab_name, as Claude Code named it
        u64 doc = 0;
        std::string path;  // blit's
        std::string contents;
        u8 state = 0;      // 0 waiting, 1 accepted, 2 rejected
    };

    std::mutex mu;
    std::vector<Event> in;                                // (mu)
    std::vector<std::function<void(App&)>> done;          // (mu) a worker's work, finished on the main thread
    std::map<u64, End*> clients;                          // connected, by number
    std::vector<Diff> diffs;
    std::set<std::string> failed;  // hosts whose server could not be started
    std::string sel_key;   // the selection last told (its file and bytes)
    std::string latest;    // its JSON, for getLatestSelection
    std::string latest_host;
    std::vector<std::jthread> workers;
    std::vector<std::unique_ptr<End>> ends;  // (last: their servers stopped before the rest goes)

    ~IdeUi() {
        for (const std::unique_ptr<End>& e : ends)
            if (e->host.empty() && e->server.port()) ide_lock_remove(ide_lock_dir(), e->server.port());
    }

    void post(std::function<void(App&)> f) {
        {
            std::lock_guard lock(mu);
            done.push_back(std::move(f));
        }
        post_wake(Wake::kIde);
    }

    // ------------------------------------------------------------ paths

    // A path Claude Code gave (or a file:// URI) as blit names it.
    static std::string ours(const End& e, std::string p) {
        if (p.starts_with("file://")) {
            p.erase(0, 7);
            std::string out;  // (%XX undone)
            for (size_t i = 0; i < p.size(); ++i) {
                if (p[i] == '%' && i + 2 < p.size() && std::isxdigit(static_cast<unsigned char>(p[i + 1])) && std::isxdigit(static_cast<unsigned char>(p[i + 2]))) {
                    out += static_cast<char>(std::stoi(p.substr(i + 1, 2), nullptr, 16));
                    i += 2;
                } else {
                    out += p[i];
                }
            }
            p = std::move(out);
        }
        if (e.host.empty()) return p.empty() || is_remote(p) ? std::string() : full_path(p);
        return p.starts_with("/") ? remote_path(e.host, p) : std::string();
    }
    // A path of blit's as that machine names it ("" when it is another machine's).
    static std::string theirs(const std::string& host, const std::string& path) {
        std::string h, there;
        if (host == "*") return path;
        if (!split_remote(path, &h, &there)) return host.empty() ? path : std::string();
        return h == host ? there : std::string();
    }
    static std::string uri(const std::string& p) { return "file://" + p; }

    // ------------------------------------------------------------ replies

    static void reply(End& e, u64 client, const std::string& id, const std::string& result) {
        e.server.send(client, R"({"jsonrpc":"2.0","id":)" + id + R"(,"result":)" + result + "}");
    }
    static void fail(End& e, u64 client, const std::string& id, int code, std::string_view message) {
        json::Writer w;
        w.begin_object().member("jsonrpc", "2.0").key("id").raw(id.empty() ? "null" : id).key("error").begin_object().member("code", code).member("message", message).end_object().end_object();
        e.server.send(client, w.out);
    }
    // A tool's answer: its text, as MCP's content.
    static std::string text_result(std::string_view text, bool error = false) {
        json::Writer w;
        w.begin_object().key("content").begin_array().begin_object().member("type", "text").member("text", text).end_object().end_array();
        if (error) w.member("isError", true);
        w.end_object();
        return w.out;
    }

    // ------------------------------------------------------------ the tools

    struct Tool {
        const char* name;
        const char* description;
        const char* schema;
    };
    // (As the VS Code extension declares them: PROTOCOL.md, "Available MCP Tools".)
    static const std::vector<Tool>& tools() {
        static const std::vector<Tool> list = {
            {"openFile", "Open a file in the editor and optionally select a range of text",
             R"({"type":"object","properties":{"filePath":{"type":"string","description":"Path to the file to open"},"preview":{"type":"boolean","default":false},"startText":{"type":"string","description":"Text pattern to find selection start"},"endText":{"type":"string","description":"Text pattern to find selection end"},"selectToEndOfLine":{"type":"boolean","default":false},"makeFrontmost":{"type":"boolean","default":true}},"required":["filePath"],"additionalProperties":false})"},
            {"openDiff", "Open a git diff for the file (blocking: answered once the user accepts or rejects it)",
             R"({"type":"object","properties":{"old_file_path":{"type":"string"},"new_file_path":{"type":"string"},"new_file_contents":{"type":"string"},"tab_name":{"type":"string"}},"required":["old_file_path","new_file_path","new_file_contents","tab_name"],"additionalProperties":false})"},
            {"getCurrentSelection", "Get the current text selection in the active editor", R"({"type":"object","properties":{},"additionalProperties":false})"},
            {"getLatestSelection", "Get the most recent text selection (even if not in the active editor)", R"({"type":"object","properties":{},"additionalProperties":false})"},
            {"getOpenEditors", "Get information about currently open editors", R"({"type":"object","properties":{},"additionalProperties":false})"},
            {"getWorkspaceFolders", "Get all workspace folders currently open in the IDE", R"({"type":"object","properties":{},"additionalProperties":false})"},
            {"getDiagnostics", "Get language diagnostics (the problems the language servers and the build found)",
             R"({"type":"object","properties":{"uri":{"type":"string","description":"File URI to get diagnostics for. If not provided, gets diagnostics for all files."}},"additionalProperties":false})"},
            {"checkDocumentDirty", "Check if a document has unsaved changes (is dirty)", R"({"type":"object","properties":{"filePath":{"type":"string"}},"required":["filePath"],"additionalProperties":false})"},
            {"saveDocument", "Save a document with unsaved changes", R"({"type":"object","properties":{"filePath":{"type":"string"}},"required":["filePath"],"additionalProperties":false})"},
            {"close_tab", "Close a tab by name", R"({"type":"object","properties":{"tab_name":{"type":"string"}},"required":["tab_name"],"additionalProperties":false})"},
            {"closeAllDiffTabs", "Close all diff tabs in the editor", R"({"type":"object","properties":{},"additionalProperties":false})"},
        };
        return list;
    }

    static void message(App& app, End& e, u64 client, const std::string& text) {
        json::Doc doc;
        if (!doc.parse(text) || !doc.root().is_object()) return fail(e, client, {}, -32700, "Parse error");
        const json::Value root = doc.root();
        std::string id;
        if (root["id"].exists()) json::dump(id, root["id"]);
        const std::string method(root["method"].str());
        if (method.empty()) return;  // (an answer: blit asks nothing of it)
        const bool request = !id.empty() && id != "null";
        if (method == "initialize") {
            // (The version it asked for, which is the one it speaks: claudecode.nvim answers 2024-11-05, the SDK its own.)
            std::string version(root["params"]["protocolVersion"].str());
            if (version.empty()) version = "2025-03-26";
            json::Writer w;
            w.begin_object().member("protocolVersion", version).key("capabilities").begin_object();
            w.key("logging").begin_object().end_object();
            w.key("prompts").begin_object().member("listChanged", true).end_object();
            w.key("tools").begin_object().member("listChanged", true).end_object();
            w.end_object().key("serverInfo").begin_object().member("name", "blit").member("version", "1").end_object().end_object();
            return reply(e, client, id, w.out);
        }
        if (!request) return;  // (notifications/initialized, ide_connected: nothing to answer)
        if (method == "ping") return reply(e, client, id, "{}");
        if (method == "prompts/list") return reply(e, client, id, R"({"prompts":[]})");
        if (method == "resources/list") return reply(e, client, id, R"({"resources":[]})");
        if (method == "tools/list") {
            json::Writer w;
            w.begin_object().key("tools").begin_array();
            for (const Tool& t : tools()) w.begin_object().member("name", t.name).member("description", t.description).key("inputSchema").raw(t.schema).end_object();
            w.end_array().end_object();
            return reply(e, client, id, w.out);
        }
        if (method == "tools/call") {
            const json::Value params = root["params"];
            const json::Value args = params["arguments"];
            if (!params.is_object() || !params["name"].is_string() || (args.exists() && !args.is_object())) return fail(e, client, id, -32602, "Invalid params");
            return call(app, e, client, id, std::string(params["name"].str()), args);
        }
        fail(e, client, id, -32601, "Method not found: " + method);
    }

    static std::string str(const json::Value& args, const char* key) { return args.is_object() ? std::string(args[key].str()) : std::string(); }

    static void call(App& app, End& e, u64 client, const std::string& id, const std::string& name, const json::Value& args) {
        if (name == "getCurrentSelection") {
            const std::string sel = selection(app, e.host);
            return reply(e, client, id, text_result(sel.empty() ? R"({"success":false,"message":"No active editor found"})" : R"({"success":true,)" + sel.substr(1)));
        }
        if (name == "getLatestSelection") {
            IdeUi& u = *app.ide_;
            const bool have = !u.latest.empty() && u.latest_host == e.host;
            return reply(e, client, id, text_result(have ? R"({"success":true,)" + u.latest.substr(1) : R"({"success":false,"message":"No selection available"})"));
        }
        if (name == "getOpenEditors") return reply(e, client, id, text_result(open_editors(app, e.host)));
        if (name == "getWorkspaceFolders") {
            json::Writer w;
            w.begin_object().member("success", true).key("folders").begin_array();
            for (const std::string& f : e.folders) w.begin_object().member("name", f.substr(f.rfind('/') + 1)).member("uri", uri(f)).member("path", f).end_object();
            w.end_array().member("rootPath", e.folders.empty() ? std::string() : e.folders.front()).end_object();
            return reply(e, client, id, text_result(w.out));
        }
        if (name == "getDiagnostics") {
            std::string only = str(args, "uri");
            if (!only.empty()) only = ours(e, only);
            return reply(e, client, id, text_result(app.problems_json(e.host, only)));
        }
        if (name == "checkDocumentDirty" || name == "saveDocument") {
            const std::string given = str(args, "filePath");
            const std::string path = ours(e, given);
            Pane* where = nullptr;
            size_t at = 0;
            if (path.empty() || !app.find_open(path, &where, &at)) return reply(e, client, id, text_result(R"({"success":false,"message":"Document not open: )" + json_text(given) + R"("})"));
            Doc& d = *where->docs[at];
            json::Writer w;
            if (name == "checkDocumentDirty") {
                w.begin_object().member("success", true).member("filePath", given).member("isDirty", d.ed.modified()).member("isUntitled", d.ed.path.empty()).end_object();
                return reply(e, client, id, text_result(w.out));
            }
            bool saved = !d.ed.modified();
            if (!saved) {  // (saved as Cmd+S saves it: shown for the moment, and the split and tab in front then given back)
                Pane* const keep = app.pane_;
                const size_t keep_tab = keep->tab;
                app.focus_pane(where);
                app.tab_show(at);
                saved = app.save();
                if (app.pane_alive(keep)) {
                    app.focus_pane(keep);
                    if (keep_tab < keep->docs.size()) app.tab_show(keep_tab);
                }
            }
            w.begin_object().member("success", saved).member("filePath", given).member("saved", saved).member("message", saved ? "Document saved successfully" : "Document could not be saved").end_object();
            return reply(e, client, id, text_result(w.out, !saved));
        }
        if (name == "openFile") return reply(e, client, id, open_file(app, e, args));
        if (name == "openDiff") return open_diff(app, e, client, id, args);
        if (name == "close_tab" || name == "closeAllDiffTabs") {
            const std::string tab = str(args, "tab_name");
            if (name == "close_tab" && tab.empty()) return fail(e, client, id, -32602, "Missing or invalid parameter: tab_name");
            IdeUi& u = *app.ide_;
            size_t closed = 0;
            for (size_t i = 0; i < u.diffs.size();) {
                Diff& df = u.diffs[i];
                if (df.client != client || (name == "close_tab" && df.tab != tab)) {
                    ++i;
                    continue;
                }
                if (df.state == 0) answer(app, df, false);
                app.ide_close_doc(df.doc);
                u.diffs.erase(u.diffs.begin() + static_cast<std::ptrdiff_t>(i));
                ++closed;
            }
            return reply(e, client, id, text_result(name == "close_tab" ? "TAB_CLOSED" : "CLOSED_" + std::to_string(closed) + "_DIFF_TABS"));
        }
        fail(e, client, id, -32602, "Unknown tool: " + name);
    }

    static std::string json_text(std::string_view s) {
        std::string q;
        json::quote(q, s);
        return q.substr(1, q.size() - 2);
    }

    // The tab in front's selection (the cursor, when nothing is selected) as
    // selection_changed carries it; "" when the tab in front is not a file
    // of that machine's.
    static std::string selection(App& app, const std::string& host, std::string* key = nullptr) {
        if (!app.pane_ || !app.pane_->doc) return {};
        const Doc& d = *app.pane_->doc;
        if (d.ed.path.empty() || d.term || d.loading) return {};
        const std::string path = theirs(host, d.ed.path);
        if (path.empty()) return {};
        const Buffer& b = d.ed.buf;
        u64 lo = d.ed.cursor(), hi = lo;
        if (app.cfg_.modal && app.vim_->visual()) app.vim_->visual_range(d.ed, &lo, &hi);
        else if (d.ed.has_selection()) lo = d.ed.sel_min(), hi = d.ed.sel_max();
        lo = std::min(lo, b.size()), hi = std::clamp(hi, lo, b.size());
        if (key) {
            *key = d.ed.path + "\n" + std::to_string(lo) + "," + std::to_string(hi);
            return "?";
        }
        auto pos = [&](json::Writer& w, u64 off) {
            const u64 line = b.line_of(off);
            w.begin_object().member("line", line).member("character", off - b.line_start(line)).end_object();
        };
        json::Writer w;
        w.begin_object().member("text", b.text(lo, std::min<u64>(hi - lo, 4ull << 20))).member("filePath", path).member("fileUrl", uri(path)).key("selection").begin_object();
        w.key("start"), pos(w, lo);
        w.key("end"), pos(w, hi);
        w.member("isEmpty", lo == hi).end_object().end_object();
        return w.out;
    }

    static std::string open_editors(App& app, const std::string& host) {
        json::Writer w;
        w.begin_object().key("tabs").begin_array();
        std::vector<const Doc*> seen;
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (const std::shared_ptr<Doc>& dp : p->docs) {
                const Doc& d = *dp;
                if (d.ed.path.empty() || d.term || std::ranges::find(seen, &d) != seen.end()) continue;
                const std::string path = theirs(host, d.ed.path);
                if (path.empty()) continue;
                seen.push_back(&d);
                w.begin_object().member("uri", uri(path)).member("isActive", app.pane_->doc == &d).member("isPinned", false).member("isPreview", false);
                w.member("isDirty", d.ed.modified()).member("label", path.substr(path.rfind('/') + 1)).member("fileName", path).member("languageId", d.syntax.language().empty() ? std::string("plaintext") : d.syntax.language());
                w.member("isUntitled", false).end_object();
            }
        w.end_array().end_object();
        return w.out;
    }

    static std::string open_file(App& app, End& e, const json::Value& args) {
        const std::string given = str(args, "filePath");
        const std::string path = ours(e, given);
        if (path.empty()) return text_result("Not a path on this machine: " + given, true);
        const bool front = !args["makeFrontmost"].exists() || args["makeFrontmost"].boolean(true);
        Pane* const keep = app.pane_;
        const size_t keep_tab = keep->tab;
        if (!app.open_place({path})) return text_result("Cannot open " + given, true);
        Doc& d = *app.pane_->doc;
        const std::string start = str(args, "startText"), end = str(args, "endText");
        if (!start.empty() && !d.loading) {
            const std::string text = d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), 64ull << 20));
            if (const size_t a = text.find(start); a != std::string::npos) {
                u64 hi = a + start.size();
                if (!end.empty())
                    if (const size_t z = text.find(end, a); z != std::string::npos) hi = z + end.size();
                if (args["selectToEndOfLine"].boolean(false)) hi = d.ed.line_end(d.ed.buf.line_of(hi > a ? hi - 1 : hi));
                d.ed.move_to(a, false);
                d.ed.move_to(hi, true);
                app.scroll_to_cursor(true);
            }
        }
        app.dirty_ = true;
        if (front) return text_result("Opened file: " + given);
        const std::string language = d.syntax.language();
        const u64 lines = d.ed.buf.line_count();
        if (app.pane_alive(keep)) {
            app.focus_pane(keep);
            if (keep_tab < keep->docs.size()) app.tab_show(keep_tab);
        }
        json::Writer w;
        w.begin_object().member("success", true).member("filePath", given).member("languageId", language.empty() ? std::string("plaintext") : language).member("lineCount", lines).end_object();
        return text_result(w.out);
    }

    // openDiff: its answer waits for a or r on the diff (or the tab closed).
    static void open_diff(App& app, End& e, u64 client, const std::string& id, const json::Value& args) {
        const std::string old_given = str(args, "old_file_path"), new_given = str(args, "new_file_path"), tab = str(args, "tab_name");
        if (!args["new_file_contents"].is_string() || tab.empty() || (old_given.empty() && new_given.empty())) return fail(e, client, id, -32602, "Invalid params");
        const std::string path = ours(e, !old_given.empty() ? old_given : new_given);
        if (path.empty()) return fail(e, client, id, -32602, "Not a path on this machine: " + old_given);
        IdeUi& u = *app.ide_;
        Diff df;
        df.client = client, df.id = id, df.tab = tab, df.path = path, df.contents = std::string(args["new_file_contents"].str());
        // (One of that name open already: replaced, the one before rejected.)
        for (size_t i = 0; i < u.diffs.size(); ++i)
            if (u.diffs[i].client == client && u.diffs[i].tab == tab) {
                if (u.diffs[i].state == 0) answer(app, u.diffs[i], false);
                df.doc = u.diffs[i].doc;
                u.diffs.erase(u.diffs.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        // What it is now: the tab's text where the file is open (unsaved
        // changes and all), else the file's, read on a worker.
        Pane* where = nullptr;
        size_t at = 0;
        if (app.find_open(path, &where, &at) && !where->docs[at]->loading) {
            const Doc& d = *where->docs[at];
            show_diff(app, std::move(df), d.ed.buf.text(0, d.ed.buf.size()), true);
            return;
        }
        std::erase_if(u.workers, [](std::jthread& t) { return !t.joinable(); });
        u.workers.emplace_back([ui = &u, df = std::move(df)](std::stop_token stop) mutable {
            std::string bytes, why;
            const bool there = fs_read_whole(df.path, &bytes, &why, IdeServer::kMost, stop);
            ui->post([df = std::move(df), bytes = std::move(bytes), there](App& a) mutable { show_diff(a, std::move(df), std::move(bytes), there); });
        });
    }

    static void show_diff(App& app, Diff df, std::string was, bool exists) {
        IdeUi& u = *app.ide_;
        if (!u.clients.contains(df.client)) return app.ide_close_doc(df.doc);  // (it went meanwhile)
        std::string body;
        std::vector<u32> off;
        std::vector<u8> style;
        i64 first = 0;
        diff_text(was, df.contents, &body, &off, &style, &first);
        const std::string shown = theirs("*", df.path);
        const std::string first_line = "Claude Code proposes " + std::string(exists ? "a change to " : "a new file, ") + shown + "\n";
        const std::string head = first_line + "a accepts it (Claude Code then writes it), r rejects it; closing the tab rejects it too.\n" +
                                 (body.empty() ? std::string("(no change)\n") : std::string()) + "\n";
        const u32 shift = static_cast<u32>(head.size());
        for (u32& o : off) o += shift;
        off.insert(off.begin(), {0, static_cast<u32>(first_line.size())});
        style.insert(style.begin(), {3, 4});
        const i64 head_lines = static_cast<i64>(std::count(head.begin(), head.end(), '\n'));
        const std::string title = base_name(df.path) + " (proposed by Claude Code)";
        u64 doc = df.doc && app.find_doc(df.doc) ? df.doc : 0;
        Doc* d = app.debug_tab(doc, title.c_str());
        d->title = title;
        df.doc = doc;
        app.debug_tab_fill(*d, head + body, std::move(off), std::move(style), first < 0 ? 0 : first + head_lines, 0);
        u.diffs.push_back(std::move(df));
        app.pick_theme();
        app.dirty_ = true;
    }

    static void answer(App& app, Diff& df, bool accept) {
        IdeUi& u = *app.ide_;
        df.state = accept ? 1 : 2;
        const auto it = u.clients.find(df.client);
        if (it != u.clients.end()) {
            json::Writer w;
            w.begin_object().key("content").begin_array().begin_object().member("type", "text").member("text", accept ? "FILE_SAVED" : "DIFF_REJECTED").end_object();
            if (accept) w.begin_object().member("type", "text").member("text", df.contents).end_object();  // (the text it is to write: PROTOCOL.md, openDiff)
            w.end_array().end_object();
            reply(*it->second, df.client, df.id, w.out);
        }
        if (Doc* d = app.find_doc(df.doc)) d->title = base_name(df.path) + (accept ? " (accepted: Claude Code writes it)" : " (rejected)");
        app.dirty_ = true;
    }

    // ------------------------------------------------------------ servers

    static End* end_for(App& app, const std::string& host) {
        IdeUi& u = *app.ide_;
        for (const std::unique_ptr<End>& e : u.ends)
            if (e->host == host) return e.get();
        if (u.failed.contains(host)) return nullptr;  // (said once)
        auto e = std::make_unique<End>();
        e->host = host;
        e->token = ide_token();
        IdeServer::Events ev;
        End* raw = e.get();
        IdeUi* ui = &u;
        auto push = [ui, raw](u8 kind, u64 client, std::string text) {
            {
                std::lock_guard lock(ui->mu);
                ui->in.push_back({kind, client, raw, std::move(text)});
            }
            post_wake(Wake::kIde);
        };
        ev.opened = [push](u64 c) { push(0, c, {}); };
        ev.message = [push](u64 c, std::string t) { push(1, c, std::move(t)); };
        ev.closed = [push](u64 c) { push(2, c, {}); };
        std::string why;
        if (!e->server.start(e->token, std::move(ev), &why)) {
            u.failed.insert(host);
            app.notify("Claude Code's IDE connection could not be started: " + why, 1);
            return nullptr;
        }
        if (!host.empty()) {
            e->reverse = Reverse::open(host, 0, "127.0.0.1:" + std::to_string(e->server.port()));
            e->reverse->told = [] { post_wake(Wake::kIde); };
        }
        u.ends.push_back(std::move(e));
        return raw;
    }

    // The lock file written again where what it says has changed (another
    // machine's on a worker: through its agent).
    static void write_lock(App& app, End& e) {
        if (e.host.empty()) {
            const std::string j = ide_lock_json(static_cast<long>(::getpid()), e.folders, e.token);
            if (j == e.written) return;
            std::string why;
            if (ide_lock_write(ide_lock_dir(), e.server.port(), j, &why)) e.written = j;
            else app.notify("Claude Code cannot find blit: " + why, 1);
            return;
        }
        const u16 bound = e.reverse ? e.reverse->bound() : 0;
        const std::string j = ide_lock_json(0, e.folders, e.token);
        if (e.writing || !bound || (bound == e.there && j == e.written)) return;
        e.writing = true;
        IdeUi& u = *app.ide_;
        const u16 old = e.there != bound ? e.there : 0;
        std::erase_if(u.workers, [](std::jthread& t) { return !t.joinable(); });
        u.workers.emplace_back([ui = &u, end = &e, host = e.host, bound, old, j](std::stop_token) {
            // (The agent's own process id is its pid: it lives as long as the
            // port there does, and a Claude Code that looks whether the IDE
            // is still running finds it is.)
            std::string why;
            const bool ok = remote_lock(host, bound, old, j.substr(std::string_view(R"({"pid":0,)").size()), &why);
            ui->post([end, bound, j, ok, why](App& a) {
                end->writing = false;
                if (ok) end->there = bound, end->written = j;
                else a.notify("Claude Code on " + end->host + " cannot find blit: " + why, 1);
                IdeUi::write_lock(a, *end);  // (what changed meanwhile)
            });
        });
    }

    // On another machine, through its agent: PORT.lock written there (its
    // JSON after the pid, which is the agent's), the lock file of OLD
    // taken away; with no JSON, PORT's taken away alone.
    static bool remote_lock(const std::string& host, u16 port, u16 old, const std::string& rest, std::string* why, int wait_ms = 5000) {
        std::string there;
        std::shared_ptr<Remote> c = remote_for(remote_prefix(host) + "/", &there, wait_ms);
        if (!c) return *why = "not connected", false;
        const std::string script = rest.empty()
            ? R"(d="${CLAUDE_CONFIG_DIR:-$HOME/.claude}/ide"; rm -f "$d/$1.lock")"
            : R"(umask 077; d="${CLAUDE_CONFIG_DIR:-$HOME/.claude}/ide"; mkdir -p "$d" && chmod 700 "$d" || exit 1; )"
              R"([ "$2" = 0 ] || rm -f "$d/$2.lock"; { printf '{"pid":%s,' "$PPID"; cat; } > "$d/$1.lock.new" && mv -f "$d/$1.lock.new" "$d/$1.lock")";
        RemoteProc p;
        std::string err;
        if (!c->spawn({"/bin/sh", "-c", script, "sh", std::to_string(port), std::to_string(old)}, {}, {}, &p, &err)) return *why = err, false;
        for (size_t done = 0; done < rest.size();) {  // (the token goes on stdin, never in a command line there that others may list)
            const ssize_t k = ::write(p.in, rest.data() + done, rest.size() - done);
            if (k < 0 && errno == EINTR) continue;
            if (k <= 0) break;
            done += static_cast<size_t>(k);
        }
        ::close(p.in);
        char buf[512];
        std::string said;
        for (const int fd : {p.out, p.err}) {
            if (fd < 0) continue;
            for (const u64 until = now_ns() + static_cast<u64>(wait_ms) * 1'000'000ull; now_ns() < until;) {
                pollfd q{fd, POLLIN, 0};
                if (::poll(&q, 1, 100) <= 0) continue;
                const ssize_t k = ::read(fd, buf, sizeof buf);
                if (k <= 0) break;
                said.append(buf, static_cast<size_t>(k));
            }
            ::close(fd);
        }
        const int status = c->wait(p.id, wait_ms);
        if (status == -2) c->kill(p.id, SIGKILL), c->wait(p.id, 1000);
        if (status != 0) return *why = said.empty() ? "it could not be written there" : said.substr(0, said.find('\n')), false;
        return true;
    }

    // A folder for its lock file to name (the project's, a terminal's).
    static void add_folder(App& app, End& e, const std::string& path) {
        const std::string f = theirs(e.host, path);
        if (f.empty() || std::ranges::find(e.folders, f) != e.folders.end()) return;
        e.folders.push_back(f);
        if (e.folders.size() > 16) e.folders.erase(e.folders.begin() + 1);
        write_lock(app, e);
    }
};

// ---------------------------------------------------------------- App's

namespace {

// Claude Code is here: `claude` on the PATH, or its folder in the home.
bool claude_here() {
    if (!Lsp::find_program("claude").empty()) return true;
    if (const char* c = std::getenv("CLAUDE_CONFIG_DIR"); c && *c) return fs_kind(c) == 2;
    const char* home = std::getenv("HOME");
    return home && *home && fs_kind(std::string(home) + "/.claude") == 2;
}

// The lock files a blit left when it went without tidying up (it crashed,
// or was killed): those whose process is gone.
void stale_locks_remove() {
    const std::string dir = ide_lock_dir();
    DIR* d = ::opendir(dir.c_str());
    if (!d) return;
    while (const dirent* ent = ::readdir(d)) {
        const std::string name = ent->d_name;
        if (!name.ends_with(".lock")) continue;
        std::string text;
        if (!fs_read(dir + "/" + name, &text, 1u << 16)) continue;
        json::Doc j;
        if (!j.parse(text) || j.root()["ideName"].str() != "blit") continue;
        const i64 pid = j.root()["pid"].integer(0);
        if (pid > 0 && ::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH) ::unlink((dir + "/" + name).c_str());
    }
    ::closedir(d);
}

}  // namespace

void App::ide_start() {
    if (cfg_.claude_code == "off" || ide_) return;
    if (cfg_.claude_code == "auto" && (!win_ || !claude_here())) return;  // (a scripted run: only where a setting asks)
    stale_locks_remove();
    ide_ = std::make_shared<IdeUi>();
    IdeUi::End* e = IdeUi::end_for(*this, "");
    if (!e) {
        ide_.reset();
        return;
    }
    const std::string* root = panel_root();
    IdeUi::add_folder(*this, *e, root && !is_remote(*root) ? *root : default_workdir());
}

void App::ide_stop() {
    if (!ide_) return;
    IdeUi& u = *ide_;
    // (Another machine's lock files taken away, a second given for it.)
    std::vector<std::jthread> gone;
    for (const std::unique_ptr<IdeUi::End>& e : u.ends)
        if (!e->host.empty() && e->there)
            gone.emplace_back([host = e->host, port = e->there] {
                std::string why;
                IdeUi::remote_lock(host, port, 0, {}, &why, 1000);
            });
    gone.clear();  // (joined: each gives up within its second)
    for (std::jthread& t : u.workers) t.request_stop();
    ide_.reset();  // (the servers stopped, this machine's lock file gone)
}

void App::ide_take() {
    if (!ide_) return;
    IdeUi& u = *ide_;
    std::vector<IdeUi::Event> in;
    std::vector<std::function<void(App&)>> done;
    {
        std::lock_guard lock(u.mu);
        in.swap(u.in);
        done.swap(u.done);
    }
    for (auto& f : done) f(*this);
    for (IdeUi::Event& ev : in) {
        IdeUi::End& e = *ev.end;
        if (ev.kind == 0) {
            u.clients[ev.client] = &e;
            net_log("Claude Code connected", e.host.empty() ? "127.0.0.1:" + std::to_string(e.server.port()) : e.host);
            notify(e.host.empty() ? "Claude Code is connected" : "Claude Code on " + e.host + " is connected");
            u.sel_key.clear();  // (it is told the selection at once)
        } else if (ev.kind == 1) {
            if (u.clients.contains(ev.client)) IdeUi::message(*this, e, ev.client, ev.text);
        } else {
            u.clients.erase(ev.client);
            // (Its diffs: nobody is left to answer, or to close them.)
            for (size_t i = 0; i < u.diffs.size();) {
                if (u.diffs[i].client != ev.client) {
                    ++i;
                    continue;
                }
                ide_close_doc(u.diffs[i].doc);
                u.diffs.erase(u.diffs.begin() + static_cast<std::ptrdiff_t>(i));
            }
        }
    }
    // Another machine's port there: its lock file written once it listens (again).
    for (const std::unique_ptr<IdeUi::End>& e : u.ends) {
        if (e->host.empty() || !e->reverse) continue;
        for (const std::string& why : e->reverse->take_errors()) notify("Claude Code on " + e->host + ": " + why, 1);
        IdeUi::write_lock(*this, *e);
    }
    dirty_ = true;
}

void App::ide_tick() {
    IdeUi& u = *ide_;
    // A diff whose tab was closed: rejected.
    for (size_t i = 0; i < u.diffs.size();) {
        if (find_doc(u.diffs[i].doc)) {
            ++i;
            continue;
        }
        if (u.diffs[i].state == 0) IdeUi::answer(*this, u.diffs[i], false);
        u.diffs.erase(u.diffs.begin() + static_cast<std::ptrdiff_t>(i));
    }
    // The project's folder, named in the lock file once there is one.
    if (const std::string* root = panel_root()) {
        std::string host, there;
        split_remote(*root, &host, &there);
        if (IdeUi::End* e = IdeUi::end_for(*this, host)) IdeUi::add_folder(*this, *e, *root);
    }
    if (u.clients.empty()) return;
    // The selection, told as it changes (claudecode.nvim's
    // selection_changed); kept while the tab in front is not a file (the
    // terminal Claude Code runs in).
    std::string key;
    if (IdeUi::selection(*this, "*", &key).empty() || key == u.sel_key) return;
    u.sel_key = key;
    const Doc& d = *pane_->doc;
    std::string host, there;
    split_remote(d.ed.path, &host, &there);
    const std::string sel = IdeUi::selection(*this, host);
    if (sel.empty()) return;
    u.latest = sel, u.latest_host = host;
    const std::string note = R"({"jsonrpc":"2.0","method":"selection_changed","params":)" + sel + "}";
    for (const auto& [client, e] : u.clients)
        if (e->host == host) e->server.send(client, note);
}

bool App::ide_key(const SDL_KeyboardEvent& k) {
    if (!ide_ || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT))) return false;
    if (k.key != SDLK_A && k.key != SDLK_R) return false;
    for (IdeUi::Diff& df : ide_->diffs)
        if (df.doc == pane_->doc->id) {
            if (df.state != 0) {
                notify(df.state == 1 ? "Already accepted" : "Already rejected");
                return true;
            }
            IdeUi::answer(*this, df, k.key == SDLK_A);
            notify(k.key == SDLK_A ? "Accepted: Claude Code writes " + base_name(df.path) : "Rejected the change to " + base_name(df.path));
            return true;
        }
    return false;
}

void App::ide_decide(bool accept) {
    if (!ide_) return notify("Claude Code is not connected (agents.claude_code)");
    IdeUi::Diff* pick = nullptr;
    for (IdeUi::Diff& df : ide_->diffs)
        if (df.state == 0 && (df.doc == pane_->doc->id || !pick)) pick = &df;
    for (IdeUi::Diff& df : ide_->diffs)
        if (df.state == 0 && df.doc == pane_->doc->id) pick = &df;
    if (!pick) return notify("No change proposed by Claude Code is waiting");
    IdeUi::answer(*this, *pick, accept);
    notify(accept ? "Accepted: Claude Code writes " + base_name(pick->path) : "Rejected the change to " + base_name(pick->path));
}

void App::ide_mention() {
    if (!ide_ || ide_->clients.empty()) return notify("Claude Code is not connected: run claude in a terminal of blit's");
    const Doc& d = *pane_->doc;
    if (d.ed.path.empty() || d.term) return notify("The tab in front is not a file");
    std::string host, there;
    split_remote(d.ed.path, &host, &there);
    u64 lo = d.ed.cursor(), hi = lo;
    if (cfg_.modal && vim_->visual()) vim_->visual_range(d.ed, &lo, &hi);
    else if (d.ed.has_selection()) lo = d.ed.sel_min(), hi = d.ed.sel_max();
    const Buffer& b = d.ed.buf;
    lo = std::min(lo, b.size()), hi = std::clamp(hi, lo, b.size());
    const u64 l0 = b.line_of(lo), l1 = hi > lo ? b.line_of(hi - 1) : l0;
    json::Writer w;
    w.begin_object().member("jsonrpc", "2.0").member("method", "at_mentioned").key("params").begin_object();
    w.member("filePath", IdeUi::theirs(host, d.ed.path)).member("lineStart", l0).member("lineEnd", l1).end_object().end_object();
    size_t sent = 0;
    for (const auto& [client, e] : ide_->clients)
        if (e->host == host) e->server.send(client, w.out), ++sent;
    notify(sent ? "Sent to Claude Code: " + base_name(d.ed.path) + ":" + std::to_string(l0 + 1) + (l1 > l0 ? "-" + std::to_string(l1 + 1) : std::string())
                : "Claude Code is not connected on that file's machine");
}

void App::ide_show() {
    if (!ide_) return notify(cfg_.claude_code == "off" ? "Claude Code's IDE integration is off (agents.claude_code = false)" : "Claude Code's IDE integration is not running: Claude Code was not found");
    std::string text;
    for (const std::unique_ptr<IdeUi::End>& e : ide_->ends) {
        size_t n = 0;
        for (const auto& [c, end] : ide_->clients) n += end == e.get();
        text += (text.empty() ? "" : "; ") + (e->host.empty() ? "here on 127.0.0.1:" + std::to_string(e->server.port()) : e->host + (e->there ? " on localhost:" + std::to_string(e->there) : std::string(" (waiting for its port)"))) +
                ", " + std::to_string(n) + (n == 1 ? " connection" : " connections");
    }
    notify("Claude Code: " + text);
}

void App::ide_term_env(const std::string& dir, std::vector<std::string>* env) {
    if (!ide_) return;
    std::string host, there;
    split_remote(dir, &host, &there);
    IdeUi::End* e = IdeUi::end_for(*this, host);
    if (!e) return;
    IdeUi::add_folder(*this, *e, dir);
    // (Another machine's port is the one its agent listens on, once it does:
    // a terminal opened before then finds blit with /ide in Claude Code.)
    const u16 port = host.empty() ? e->server.port() : e->there;
    if (port) env->push_back("CLAUDE_CODE_SSE_PORT=" + std::to_string(port));
    env->push_back("ENABLE_IDE_INTEGRATION=true");
}

void App::ide_close_doc(u64 id) {
    Pane* p = nullptr;
    size_t at = 0;
    if (!id || !find_doc(id, &p, &at)) return;
    Pane* const keep = pane_;
    pane_ = p;
    tab_close(at, true);
    if (pane_alive(keep)) pane_ = keep;
    dirty_ = true;
}

bool App::pane_alive(const Pane* p) const {
    for (const std::unique_ptr<Pane>& q : panes_)
        if (q.get() == p) return true;
    return false;
}

std::string App::problems_json(const std::string& host, const std::string& only) {
    struct Item {
        u32 line, col;
        u8 severity;
        std::string message, source;
    };
    std::map<std::string, std::vector<Item>> by_path;
    for (const ProblemFile& f : lsp_->problems())
        for (const ProblemFile::Item& x : f.items) by_path[f.path].push_back({x.line, x.col, x.severity, x.message, x.source});
    for (const BuildProblem& p : builds().build_problems())
        if (!p.path.empty()) by_path[p.path].push_back({p.line ? p.line - 1 : 0, p.col ? p.col - 1 : 0, p.severity, p.message, p.code.empty() ? std::string("build") : "build: " + p.code});
    static const char* const kSeverity[] = {"Error", "Error", "Warning", "Information", "Hint"};
    json::Writer w;
    w.begin_array();
    for (const auto& [path, items] : by_path) {
        if (!only.empty() && path != only) continue;
        const std::string p = IdeUi::theirs(host, path);
        if (p.empty()) continue;
        w.begin_object().member("uri", host == "*" && is_remote(p) ? p : IdeUi::uri(p)).key("diagnostics").begin_array();
        for (const Item& x : items) {
            w.begin_object().member("message", x.message).member("severity", kSeverity[x.severity <= 4 ? x.severity : 1]);
            w.key("range").begin_object();
            w.key("start").begin_object().member("line", x.line).member("character", x.col).end_object();
            w.key("end").begin_object().member("line", x.line).member("character", x.col).end_object();
            w.end_object();
            if (!x.source.empty()) w.member("source", x.source);
            w.end_object();
        }
        w.end_array().end_object();
    }
    w.end_array();
    return w.out;
}

std::string App::ide_dump() {
    if (!ide_) return "off";
    std::string out;
    for (const std::unique_ptr<IdeUi::End>& e : ide_->ends) out += (out.empty() ? "" : " ") + (e->host.empty() ? std::string("here") : e->host) + ":" + std::to_string(e->server.port());
    out += " clients " + std::to_string(ide_->clients.size());
    for (const IdeUi::Diff& df : ide_->diffs) out += " | " + base_name(df.path) + (df.state == 0 ? " waiting" : df.state == 1 ? " accepted" : " rejected");
    return out;
}

}  // namespace blit
