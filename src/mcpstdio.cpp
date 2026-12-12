// `blit --mcp`: an MCP server on stdin and stdout (MCP's stdio transport:
// a JSON-RPC message a line), for an agent (Claude Code: `claude mcp add
// blit -- blit --mcp`; any other MCP client the same way) to read what the
// running blit knows: its files and cursor, the problems, the debugger's
// state (threads, the stack, variables, watches, breakpoints), a fault's
// report, the peripherals' and the live watch's tabs, the wave tab's signals
// at a time, the timing paths. Each tool is one of --remote-query's
// questions, asked through the instance socket (instance.hpp): read only.
// With --mcp-commands, one tool more runs a command of blit's by its name
// (as --remote-command does), for an agent the user lets act.
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

#include "instance.hpp"
#include "json.hpp"

namespace blit {

namespace {

struct McpTool {
    const char* name;
    const char* description;
    const char* query;   // --remote-query's question ("" for the command tool)
    const char* arg;     // the argument it takes after "QUERY:", if any
    const char* schema;
};

const McpTool kTools[] = {
    {"blit_state", "The running blit's state: its folder, the open files, the cursor, what is working.", "state", nullptr,
     R"({"type":"object","properties":{}})"},
    {"blit_problems", "The problems the language servers and the build found, by file (optionally one file, as blit names it).", "problems", "path",
     R"({"type":"object","properties":{"path":{"type":"string","description":"Only this file's (a full path, or ssh://host/path)."}}})"},
    {"blit_debug_state", "The debugger's state: running or stopped and why, threads, the stack, the selected frame's variables, the watches, the breakpoints.", "debug", nullptr,
     R"({"type":"object","properties":{}})"},
    {"blit_fault_report", "A microcontroller's fault, decoded: the fault registers (CFSR, HFSR, MMFAR, BFAR; mcause, EXCCAUSE), the stacked registers and where it happened.", "fault", nullptr,
     R"({"type":"object","properties":{}})"},
    {"blit_peripherals", "The peripherals tab's registers and fields (from the board's SVD), as shown.", "peripherals", nullptr,
     R"({"type":"object","properties":{}})"},
    {"blit_live_watch", "The live watch's variables, read from the running board.", "live", nullptr,
     R"({"type":"object","properties":{}})"},
    {"blit_waves", "The wave tab's signals, each with its value at the cursor, or its bits at a time given (in the dump's units).", "waves", "time",
     R"({"type":"object","properties":{"time":{"type":"integer","description":"A time in the dump's units; the cursor's when not given."}}})"},
    {"blit_timing", "The timing paths of the last FPGA build, as the Timing tab shows them.", "timing", nullptr, R"({"type":"object","properties":{}})"},
    {"blit_network_log", "What blit has reached over the network, newest last.", "network", nullptr, R"({"type":"object","properties":{}})"},
};

const McpTool kCommand = {"blit_run_command", "Run one of blit's commands by its name, as the command search lists it (\"Build the project\"), or an Ex command (\":w\").", "", "name",
                          R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"]})"};

void send(const std::string& line) {
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

void result(const std::string& id, const std::string& r) { send(R"({"jsonrpc":"2.0","id":)" + id + R"(,"result":)" + r + "}"); }

void error(const std::string& id, int code, std::string_view message) {
    json::Writer w;
    w.begin_object().member("jsonrpc", "2.0").key("id").raw(id.empty() ? "null" : id).key("error").begin_object().member("code", code).member("message", message).end_object().end_object();
    send(w.out);
}

std::string text_result(std::string_view text, bool is_error) {
    json::Writer w;
    w.begin_object().key("content").begin_array().begin_object().member("type", "text").member("text", text).end_object().end_array().member("isError", is_error).end_object();
    return w.out;
}

}  // namespace

int mcp_stdio(bool commands) {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line == "\r") continue;
        json::Doc doc;
        if (!doc.parse(line) || !doc.root().is_object()) {
            error({}, -32700, "Parse error");
            continue;
        }
        const json::Value root = doc.root();
        std::string id;
        if (root["id"].exists()) json::dump(id, root["id"]);
        const std::string method(root["method"].str());
        if (id.empty() || method.empty()) continue;  // (a notification: notifications/initialized)
        if (method == "initialize") {
            std::string version(root["params"]["protocolVersion"].str());
            if (version.empty()) version = "2025-06-18";
            json::Writer w;
            w.begin_object().member("protocolVersion", version).key("capabilities").begin_object().key("tools").begin_object().end_object().end_object();
            w.key("serverInfo").begin_object().member("name", "blit").member("version", "1").end_object();
            w.member("instructions", "Read the state of the blit IDE running on this machine: its open files, problems, debugger, firmware fault report, peripherals, live watch, waves and timing paths. Read only" +
                                         std::string(commands ? ", except blit_run_command." : "."));
            w.end_object();
            result(id, w.out);
            continue;
        }
        if (method == "ping") {
            result(id, "{}");
            continue;
        }
        if (method == "tools/list") {
            json::Writer w;
            w.begin_object().key("tools").begin_array();
            auto add = [&](const McpTool& t) {
                w.begin_object().member("name", t.name).member("description", t.description).key("inputSchema").raw(t.schema);
                w.key("annotations").begin_object().member("readOnlyHint", t.query[0] != 0).end_object().end_object();
            };
            for (const McpTool& t : kTools) add(t);
            if (commands) add(kCommand);
            w.end_array().end_object();
            result(id, w.out);
            continue;
        }
        if (method == "prompts/list" || method == "resources/list") {
            result(id, method == "prompts/list" ? R"({"prompts":[]})" : R"({"resources":[]})");
            continue;
        }
        if (method != "tools/call") {
            error(id, -32601, "Method not found: " + method);
            continue;
        }
        const std::string name(root["params"]["name"].str());
        const json::Value args = root["params"]["arguments"];
        InstanceAsk ask;
        ask.remote = true;
        const McpTool* tool = nullptr;
        for (const McpTool& t : kTools)
            if (name == t.name) tool = &t;
        if (commands && name == kCommand.name) tool = &kCommand;
        if (!tool) {
            error(id, -32602, "Unknown tool: " + name);
            continue;
        }
        std::string arg;
        if (tool->arg && args.is_object()) {
            const json::Value v = args[tool->arg];
            if (v.is_string()) arg = v.str();
            else if (v.is_number()) arg = std::to_string(v.integer());
        }
        if (tool->query[0]) {
            ask.query = tool->query;
            if (!arg.empty()) ask.query += ":" + arg;
        } else {
            if (arg.empty()) {
                error(id, -32602, "name is needed");
                continue;
            }
            ask.command = arg;
        }
        std::string reply;
        if (!instance_remote(ask, &reply)) {
            result(id, text_result("No blit of this program is running to ask.", true));
            continue;
        }
        while (!reply.empty() && (reply.back() == '\n' || reply.back() == '\r')) reply.pop_back();
        result(id, text_result(reply, reply.find("\"ok\":true") == std::string::npos));
    }
    return 0;
}

}  // namespace blit
