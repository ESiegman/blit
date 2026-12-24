// The debugger of blit's own scripts (src/editor/luadebug.hpp) against a
// plain Lua state, asked as the Debug tab asks it: where breakpoints go,
// when they stop, steps in and out of calls and coroutines, what the
// variables are, and what is set and worked out.
#include "luadebug.hpp"

#include <cstdio>
#include <functional>
#include <lua.hpp>
#include <map>

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

namespace {

struct Scripts : LuaDebugHost {
    LuaDebugger dbg{*this};
    lua_State* L = luaL_newstate();
    std::map<std::string, std::string> files;
    std::vector<std::shared_ptr<json::Doc>> said;
    std::vector<std::function<void()>> at_stops;  // what is done at each stop, in turn (then: go on)
    std::vector<std::string> stops;
    std::vector<std::pair<lua_State*, std::string>> list;
    std::string busy;  // why no script can wait now
    bool waiting = false, again = false;
    i64 seq = 1;

    static Scripts*& self() {
        static Scripts* s = nullptr;
        return s;
    }
    static void hook(lua_State* l, lua_Debug* ar) {
        if (ar->event != LUA_HOOKCOUNT) self()->dbg.hook(l, ar);
    }
    static int handler(lua_State* l) {
        self()->dbg.error(l, lua_tostring(l, 1));
        return 1;
    }
    Scripts() {
        self() = this;
        luaL_openlibs(L);
        dbg.attach(L);
        hooks();
    }
    ~Scripts() override {
        dbg.attach(nullptr);
        lua_close(L);
    }

    void tell(std::string message) override {
        auto d = std::make_shared<json::Doc>();
        if (!d->parse(message)) check("a message is JSON", message, "");
        said.push_back(std::move(d));
    }
    std::string file_of(const std::string& chunk) override { return files.contains("/t/" + chunk.substr(1)) ? "/t/" + chunk.substr(1) : std::string(); }
    bool read(const std::string& path, std::string* text) override {
        const auto f = files.find(path);
        return f != files.end() && (*text = f->second, true);
    }
    void hooks() override { lua_sethook(L, hook, LUA_MASKCOUNT | (dbg.armed() ? LUA_MASKLINE | LUA_MASKCALL : 0), 1000); }
    bool can_hold(std::string* why) override { return *why = busy, busy.empty(); }
    void hold() override {
        waiting = true;
        const size_t n = stops.size();
        stops.push_back(event("stopped")["reason"].str() == "" ? "?" : std::string(event("stopped")["reason"].str()) + " " + dbg.held_at());
        if (n < at_stops.size() && at_stops[n]) at_stops[n]();
        if (waiting) ask("continue");
        check("let go of", waiting ? "no" : "yes", "yes");
    }
    void let_go() override { waiting = false; }
    void run_again() override { again = true; }
    std::vector<std::pair<lua_State*, std::string>> tasks() override { return list; }
    int call(lua_State* l, int nargs, int nres) override { return lua_pcall(l, nargs, nres, 0); }

    json::Value event(const char* name) {
        for (size_t i = said.size(); i-- > 0;)
            if (said[i]->root()["event"].str() == name) return said[i]->root()["body"];
        return {};
    }
    json::Value ask(const std::string& command, const std::string& arguments = "{}") {
        json::Doc d;
        d.parse("{\"seq\":" + std::to_string(seq) + ",\"type\":\"request\",\"command\":\"" + command + "\",\"arguments\":" + arguments + "}");
        dbg.serve(d.root());
        for (size_t i = said.size(); i-- > 0;)
            if (said[i]->root()["request_seq"].integer() == seq) return ++seq, said[i]->root();
        check("an answer", command, "answered");
        return {};
    }
    std::string breaks(const std::string& file, const std::string& list_) {
        std::string out;
        const json::Value a = ask("setBreakpoints", "{\"source\":{\"path\":\"/t/" + file + "\"},\"breakpoints\":[" + list_ + "]}");
        for (const json::Value b : a["body"]["breakpoints"]) out += (out.empty() ? "" : " | ") + (b["verified"].boolean() ? std::to_string(b["line"].integer()) : std::string(b["message"].str()));
        return out;
    }
    void session() {
        ask("initialize"), ask("attach");
    }
    std::string run(const std::string& file) {
        const std::string& code = files["/t/" + file];
        lua_pushcfunction(L, handler);
        std::string out;
        if (luaL_loadbuffer(L, code.data(), code.size(), ("@" + file).c_str()) != LUA_OK || lua_pcall(L, 0, 0, -2) != LUA_OK) out = lua_tostring(L, -1);
        lua_settop(L, 0);
        dbg.call_ended();
        return out;
    }
    std::string stack(int thread = 1) {
        std::string out;
        for (const json::Value f : ask("stackTrace", "{\"threadId\":" + std::to_string(thread) + "}")["body"]["stackFrames"])
            out += (out.empty() ? "" : " < ") + std::string(f["name"].str()) + (f["source"].exists() ? ":" + std::to_string(f["line"].integer()) : "");
        return out;
    }
    i64 scope(int frame, const char* name) {
        for (const json::Value s : ask("scopes", "{\"frameId\":" + std::to_string(frame) + "}")["body"]["scopes"])
            if (s["name"].str() == name) return s["variablesReference"].integer();
        return 0;
    }
    std::string vars(i64 ref, const std::string& more = "") {
        std::string out;
        for (const json::Value v : ask("variables", "{\"variablesReference\":" + std::to_string(ref) + more + "}")["body"]["variables"])
            out += (out.empty() ? "" : "; ") + std::string(v["name"].str()) + "=" + std::string(v["value"].str());
        return out;
    }
    i64 child(i64 ref, const char* name) {
        for (const json::Value v : ask("variables", "{\"variablesReference\":" + std::to_string(ref) + "}")["body"]["variables"])
            if (v["name"].str() == name) return v["variablesReference"].integer();
        return 0;
    }
    std::string eval(const std::string& text, int frame = 1, const char* context = "watch") {
        std::string a = "{\"frameId\":" + std::to_string(frame) + ",\"context\":\"" + context + "\",\"expression\":" + json::quoted(text) + "}";
        const json::Value r = ask("evaluate", a);
        return r["success"].boolean() ? std::string(r["body"]["result"].str()) : "failed: " + std::string(r["message"].str());
    }
    std::string set(i64 ref, const std::string& name, const std::string& value) {
        const json::Value r = ask("setVariable", "{\"variablesReference\":" + std::to_string(ref) + ",\"name\":" + json::quoted(name) + ",\"value\":" + json::quoted(value) + "}");
        return r["success"].boolean() ? std::string(r["body"]["value"].str()) : "failed: " + std::string(r["message"].str());
    }
    std::string stopped_at() {
        std::string out;
        for (const std::string& s : stops) out += (out.empty() ? "" : ", ") + s;
        return out;
    }
    std::string global(const char* name) {
        lua_getglobal(L, name);
        const char* s = luaL_tolstring(L, -1, nullptr);
        std::string out = s;
        lua_pop(L, 2);
        return out;
    }
};

void lines() {
    std::vector<int> l;
    std::string err, text = "-- a\nlocal function f(x)\n  -- b\n  return x + 1\nend\n\nlocal y = f(2)\nif y then\n  y = {\n    1,\n  }\nend\n";
    script_lines(text, "a.lua", &l, &err);
    std::string got;
    for (const int n : l) got += std::to_string(n) + " ";
    check("the lines with code", got, "4 5 7 8 9 11 12 ");
    check("a shell's line", script_lines("#!/bin/lua\nx = 1\n", "a.lua", &l, &err) && l.front() == 2 ? "yes" : "no", "yes");
    check("one that does not compile", script_lines("x = = 1", "a.lua", &l, &err) ? "yes" : err, "a.lua:1: unexpected symbol near '='");
}

void breakpoints() {
    Scripts s;
    s.files["/t/a.lua"] = "-- a comment\n"
                          "total = 0\n"
                          "local function add(n)\n"
                          "  local twice = n * 2\n"
                          "  total = total + twice\n"
                          "end\n"
                          "for i = 1, 5 do\n"
                          "  add(i)\n"
                          "end\n";
    s.files["/t/bad.lua"] = "x = 1\ny = = 2\n";
    s.session();
    check("told that it is ready", s.event("initialized").exists() ? "yes" : "no", "yes");
    check("where they go", s.breaks("a.lua", "{\"line\":1},{\"line\":5,\"condition\":\"n == 3\"},{\"line\":40},{\"line\":8,\"hitCondition\":\"> 2\"}"),
          "2 | 5 | no code from here to the end of the file | a hit count is a number: it stops from that hit on");
    check("a script that does not compile", s.breaks("bad.lua", "{\"line\":1}"), "it does not compile: line 2: unexpected symbol near '='");
    check("not a script", s.breaks("a.cpp", "{\"line\":1}"), "not a Lua script");
    s.run("a.lua");
    check("not before configurationDone", s.stopped_at(), "");
    s.ask("configurationDone");
    s.at_stops = {{}, [&] {
        check("the stack", s.stack(), "add:5 < a.lua:8");
        const i64 locals = s.scope(1, "Locals");
        check("the locals", s.vars(locals), "n=3; twice=6");
        check("the caller's", s.vars(s.scope(2, "Locals")), "add=function (a.lua:3); i=3");
        check("a local of the frame", s.eval("twice + total"), "12");
        check("in the caller", s.eval("i", 2), "3");
        check("two values", s.eval("n, twice"), "3, 6");
        check("one that fails", s.eval("nothing.here"), "failed: attempt to index a nil value (global 'nothing')");
        check("one that is none", s.eval("1 +"), "failed: unexpected symbol near <eof>");
        check("statements are the console's", s.eval("total = 100"), "failed: <eof> expected near '='");
        check("statements", s.eval("total = 100; n = 9", 1, "repl"), "");
        check("set by them", s.vars(locals), "n=9; twice=6");
        check("set", s.set(locals, "twice", "n + 1"), "10");
        check("set wrongly", s.set(locals, "gone", "1"), "failed: there is no gone here");
    }};
    s.run("a.lua");
    check("stops", s.stopped_at(), "breakpoint a.lua:2, breakpoint a.lua:5");
    check("what was set was used", s.global("total"), "128");

    s.stops.clear(), s.at_stops.clear();
    s.breaks("a.lua", "{\"line\":5,\"hitCondition\":\"4\"},{\"line\":8,\"logMessage\":\"i is {i}, {nope.x}\"}");
    s.run("a.lua");
    check("from the fourth hit on", s.stopped_at(), "breakpoint a.lua:5, breakpoint a.lua:5");
    std::string out;
    for (const auto& d : s.said)
        if (d->root()["event"].str() == "output" && out.empty()) out = d->root()["body"]["output"].str();
    check("a log message", out, "i is 1, <attempt to index a nil value (global 'nope')>\n");

    s.stops.clear();
    s.breaks("a.lua", "{\"line\":5,\"condition\":\"n..{}\"}");
    s.run("a.lua");
    check("a condition that fails stops", s.stops.empty() ? "" : s.stops[0], "breakpoint a.lua:5");
    s.stops.clear();
    s.busy = "blit was drawing";
    s.breaks("a.lua", "{\"line\":5}");
    s.run("a.lua");
    check("run through where none can wait", s.stopped_at() + std::string(s.event("output")["output"].str()), "not stopped at a.lua:5: blit was drawing\n");
    s.busy.clear();
    s.ask("disconnect");
    s.run("a.lua");
    check("none once it has ended", s.stopped_at(), "");
}

void steps() {
    Scripts s;
    s.files["/t/s.lua"] = "local function deep(x)\n"
                          "  local y = x + 1\n"
                          "  return y\n"
                          "end\n"
                          "local a = deep(1)\n"
                          "local b = deep(a)\n"
                          "local co = coroutine.wrap(function()\n"
                          "  local inside = 1\n"
                          "  coroutine.yield(inside)\n"
                          "  inside = 2\n"
                          "end)\n"
                          "co()\n"
                          "b = 7\n"
                          "co()\n"
                          "b = 8\n";
    s.session();
    s.breaks("s.lua", "{\"line\":5}");
    s.ask("configurationDone");
    auto go = [&](const char* how) { return [&s, how] { s.ask(how); }; };
    s.at_stops = {go("stepIn"), go("next"), go("stepOut"), go("next"), go("next"), go("next"), go("next"), go("stepIn"), [&] {
        check("a coroutine's stack goes on with what resumed it", s.stack(), "function at line 7:8 < co < s.lua:12");
        s.ask("next");
    }, go("next"), go("next"), go("stepIn"), go("next")};
    s.run("s.lua");
    check("steps", s.stopped_at(),
          "breakpoint s.lua:5, step s.lua:2, step s.lua:3, step s.lua:6, step s.lua:7, step s.lua:11, step s.lua:7, step s.lua:12, step s.lua:8, step s.lua:9, step s.lua:13, step s.lua:14, step s.lua:10, step s.lua:11");
    s.stops.clear(), s.at_stops = {go("stepOut")};
    s.breaks("s.lua", "{\"line\":8}");
    s.run("s.lua");
    check("out of a coroutine", s.stopped_at(), "breakpoint s.lua:8, step s.lua:13");

    // (A step is over with the call it was in; a pause stops at the next line run.)
    s.stops.clear(), s.at_stops = {go("next")};
    s.breaks("s.lua", "{\"line\":15}");
    s.run("s.lua");
    s.breaks("s.lua", "");
    s.run("s.lua");
    check("over at the end", s.stopped_at(), "breakpoint s.lua:15");
    s.stops.clear(), s.at_stops.clear();
    s.ask("pause");
    s.run("s.lua");
    check("paused", s.stopped_at(), "pause s.lua:4");
}

void values() {
    Scripts s;
    s.files["/t/v.lua"] = "local outer = 'up'\n"
                          "local function f(...)\n"
                          "  local list = {10, 20, name = 'x', ['a b'] = true, [2.5] = {}}\n"
                          "  local x = 1\n"
                          "  local x = 2\n"
                          "  local text = 'a\"b\\n\\xff'\n"
                          "  local object = setmetatable({}, {__index = function() error('read') end, __name = 'thing'})\n"
                          "  local many = {}\n"
                          "  for i = 1, 150 do many[i] = i end\n"
                          "  return list, x, text, object, many, outer\n"
                          "end\n"
                          "f(5, nil)\n";
    s.session();
    s.breaks("v.lua", "{\"line\":10}");
    s.ask("configurationDone");
    s.at_stops = {[&] {
        const i64 locals = s.scope((s.stack(), 1), "Locals");
        const std::string all = s.vars(locals);
        check("values", all.substr(0, all.find("; many")),
              "list={10, 20, [\"a b\"] = true, [2.5] = {\xE2\x80\xA6}, name = \"x\"}; x=2; text=\"a\\\"b\\n\\xFF\"; object={}");
        check("the rest of a call's values", all.substr(all.find("; ...")), "; ... [1]=5; ... [2]=nil");
        const i64 list = s.child(locals, "list");
        check("a table", s.vars(list), "[1]=10; [2]=20; [\"a b\"]=true; [2.5]={}; name=\"x\"");
        check("set in it", s.set(list, "[\"a b\"]", "outer .. '!'") + s.set(list, "[1]", "nil") + s.set(list, "name", "{1}"), "\"up!\"nil{1}");
        check("as it is now", s.eval("list[1], list['a b'], list.name[1], select('#', ...)"), "nil, \"up!\", 1, 2");
        check("an object, none of its functions called", s.vars(s.child(locals, "object")), "(metatable)={__index = function (v.lua:7), __name = \"thing\"}");
        const i64 many = s.child(locals, "many");
        check("some of many", s.vars(many, ",\"filter\":\"indexed\",\"start\":148,\"count\":10"), "[149]=149; [150]=150");
        const i64 up = s.scope(1, "Upvalues");
        check("upvalues", s.vars(up), "outer=\"up\"");
        s.set(up, "outer", "5");
        check("set too", s.eval("outer"), "5");
        const std::string globals = s.vars(s.scope(1, "Globals"));
        check("globals", globals.contains("print=function (built in)") ? "yes" : globals, "yes");
    }};
    s.run("v.lua");
    check("stopped once", s.stopped_at(), "breakpoint v.lua:10");
}

void errors() {
    Scripts s;
    s.files["/t/e.lua"] = "local function bad(t)\n"
                          "  return t.x.y\n"
                          "end\n"
                          "pcall(bad, {})\n"
                          "bad({})\n";
    s.session();
    s.ask("setExceptionBreakpoints", "{\"filters\":[\"error\"]}");
    s.ask("configurationDone");
    s.at_stops = {[&] {
        check("where it was raised", s.stack(), "bad:2 < e.lua:5");
        check("why", std::string(s.ask("exceptionInfo")["body"]["description"].str()), "e.lua:2: attempt to index a nil value (field 'x')");
        check("what it had", s.vars(s.scope(1, "Locals")), "t={}");
    }};
    check("raised all the same", s.run("e.lua"), "e.lua:2: attempt to index a nil value (field 'x')");
    check("only the one nothing catches", s.stopped_at(), "exception e.lua:2");
    s.stops.clear();
    s.ask("setExceptionBreakpoints", "{\"filters\":[]}");
    s.run("e.lua");
    check("not asked for", s.stopped_at(), "");
}

// A task (blit.async) is resumed from outside a script: another thread
// while it waits, and a step in it goes on after its wait.
void tasks() {
    Scripts s;
    s.files["/t/t.lua"] = "task = coroutine.create(function()\n"
                          "  local n = 1\n"
                          "  coroutine.yield()\n"
                          "  n = 2\n"
                          "end)\n"
                          "other = 1\n";
    s.files["/t/o.lua"] = "other = 2\nother = 3\n";
    s.run("t.lua");
    lua_getglobal(s.L, "task");
    lua_State* const co = lua_tothread(s.L, -1);
    lua_pop(s.L, 1);
    s.list = {{co, "a task of demo"}};
    auto resume = [&] {
        lua_getglobal(s.L, "coroutine");
        lua_getfield(s.L, -1, "resume");
        lua_getglobal(s.L, "task");
        lua_call(s.L, 1, 0);
        lua_settop(s.L, 0);
        s.dbg.call_ended();
    };
    s.session();
    s.breaks("t.lua", "{\"line\":3}");
    s.ask("configurationDone");
    s.at_stops = {[&] { s.ask("next"); }};
    resume();
    s.run("o.lua");
    resume();
    check("a step waits with its task", s.stopped_at(), "breakpoint t.lua:3, step t.lua:4");
    s.stops.clear();

    s.run("t.lua");
    lua_getglobal(s.L, "task");
    s.list = {{lua_tothread(s.L, -1), "a task of demo"}};
    lua_settop(s.L, 0);
    s.breaks("t.lua", "");
    s.breaks("o.lua", "{\"line\":2}");
    resume();
    s.at_stops = {[&] {
        std::string names;
        for (const json::Value t : s.ask("threads")["body"]["threads"]) names += std::string(t["name"].str()) + ";";
        check("the threads", names, "scripts;a task of demo;");
        check("where it waits", s.stack(2), "function at line 1:3");
    }};
    s.run("o.lua");
    s.ask("restart");
    check("run again", s.again ? "yes" : "no", "yes");
}

}  // namespace

int main() {
    lines();
    breakpoints();
    steps();
    values();
    errors();
    tasks();
    if (!failed) std::printf("luadebug: ok\n");
    return failed ? 1 : 0;
}
