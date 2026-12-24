// blit.build, blit.tests and blit.project: build systems, test runners and
// project templates a script adds, and the build's tasks it reads and runs.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "appclang.hpp"
#include "apptest.hpp"
#include "builds.hpp"

namespace blit {

namespace {
struct BuildLua;
}  // namespace

template <>
struct ScriptApi::Area<BuildLua> : ScriptApi {
    // ------------------------------------------------ blit.build
    static void push_task(lua_State* L, const BuildTask& t) {
        lua_createtable(L, 0, 16);
        lua_pushlstring(L, t.system.data(), t.system.size());
        lua_setfield(L, -2, "system");
        lua_pushlstring(L, t.name.data(), t.name.size());
        lua_setfield(L, -2, "name");
        lua_pushlstring(L, t.cmd.data(), t.cmd.size());
        lua_setfield(L, -2, "cmd");
        lua_pushlstring(L, t.cwd.data(), t.cwd.size());
        lua_setfield(L, -2, "cwd");
        lua_pushboolean(L, t.def);
        lua_setfield(L, -2, "default");
        lua_pushlstring(L, t.kind.data(), t.kind.size());
        lua_setfield(L, -2, "kind");
        lua_pushboolean(L, t.lasting);
        lua_setfield(L, -2, "long");
        // (A run configuration's: what it runs, and how it is debugged; from another tool's files: foreign.)
        lua_pushlstring(L, t.program.data(), t.program.size());
        lua_setfield(L, -2, "program");
        lua_pushlstring(L, t.args.data(), t.args.size());
        lua_setfield(L, -2, "args");
        lua_pushlstring(L, t.debug.adapter.data(), t.debug.adapter.size());
        lua_setfield(L, -2, "adapter");
        lua_pushlstring(L, t.debug.request.data(), t.debug.request.size());
        lua_setfield(L, -2, "request");
        lua_pushlstring(L, t.before.data(), t.before.size());
        lua_setfield(L, -2, "before");
        lua_pushboolean(L, t.foreign);
        lua_setfield(L, -2, "foreign");
        lua_pushboolean(L, t.service);
        lua_setfield(L, -2, "service");
        for (const auto& [name, list] : {std::pair{"needs", &t.needs}, std::pair{"watch", &t.watch}}) {
            lua_createtable(L, static_cast<int>(list->size()), 0);
            for (size_t i = 0; i < list->size(); ++i) {
                lua_pushlstring(L, (*list)[i].data(), (*list)[i].size());
                lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
            }
            lua_setfield(L, -2, name);
        }
    }

    // blit.build.add(name, {detect = file(s) | function(root, files), tasks = list | function(root, files), first = bool})
    static int build_add(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.build.add: a name and a table are wanted");
        App::ScriptUi& s = ui(L);
        ScriptUi::BuildHook h;
        h.name = std::string(str_at(L, 1));
        const int dt = field(L, 2, "detect");
        if (dt == LUA_TFUNCTION) {
            h.detect = luaL_ref(L, LUA_REGISTRYINDEX);
        } else {
            if (dt == LUA_TSTRING) h.files.emplace_back(str_at(L, -1));
            else if (dt == LUA_TTABLE) h.files = strings_at(L, -1);
            lua_pop(L, 1);
        }
        const int tt = field(L, 2, "tasks");
        if (tt == LUA_TFUNCTION) {
            h.tasks_fn = luaL_ref(L, LUA_REGISTRYINDEX);
        } else {
            h.tasks = tasks_at(L, -1, h.name);
            lua_pop(L, 1);
        }
        h.first = field_bool(L, 2, "first", false);
        h.owner = owner(L);
        const char* wrong = h.detect == LUA_NOREF && h.files.empty() ? "blit.build.add: detect is a file's name, a list of them, or a function"
                            : h.tasks_fn == LUA_NOREF && h.tasks.empty() ? "blit.build.add: tasks is a list ({name =, cmd =} each) or a function"
                                                                         : nullptr;
        if (wrong) {
            s.unref(h.detect);
            s.unref(h.tasks_fn);
            return fail("%s", wrong);
        }
        std::erase(s.build_hidden, h.name);
        bool replaced = false;
        for (ScriptUi::BuildHook& have : s.build_hooks)
            if (have.name == h.name) {
                s.unref(have.detect);
                s.unref(have.tasks_fn);
                have = std::move(h);
                replaced = true;
                break;
            }
        if (!replaced) s.build_hooks.push_back(std::move(h));
        app(L).build_changed();
        return 0;
    }

    // blit.tests.add(name, {detect = file(s), contains = text, list = cmd, run = cmd, some = cmd, junit = file}): a test runner for the Tests tab (tests.hpp).
    static int tests_add(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.tests.add: a name and a table are wanted");
        App::ScriptUi& s = ui(L);
        TestRunner r;
        r.name = std::string(str_at(L, 1));
        const int dt = field(L, 2, "detect");
        if (dt == LUA_TSTRING) r.detect.emplace_back(str_at(L, -1));
        else if (dt == LUA_TTABLE) r.detect = strings_at(L, -1);
        lua_pop(L, 1);
        r.contains = field_str(L, 2, "contains");
        r.list = field_str(L, 2, "list");
        r.run = field_str(L, 2, "run");
        r.some = field_str(L, 2, "some");
        r.junit = field_str(L, 2, "junit");
        if (r.detect.empty()) return fail("blit.tests.add: detect is a file's name (or a glob), or a list of them");
        if (r.list.empty() || r.run.empty()) return fail("blit.tests.add: list and run are commands");
        if (r.junit.empty() && r.run.find("{junit}") == std::string::npos) return fail("blit.tests.add: run writes a JUnit report to {junit}, or junit names the one it writes");
        std::erase(s.test_hidden, r.name);
        std::erase_if(s.test_runners, [&](const TestRunner& have) { return have.name == r.name; });
        s.runner_owners[r.name] = owner(L);
        s.test_runners.push_back(std::move(r));
        app(L).testing().tests_changed();
        return 0;
    }

    // blit.tests.remove(name): one of init.lua's, or a built-in runner, no longer looked for.
    static int tests_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.tests.remove: a name is wanted");
        App::ScriptUi& s = ui(L);
        const std::string name(str_at(L, 1));
        std::erase_if(s.test_runners, [&](const TestRunner& have) { return have.name == name; });
        if (std::ranges::find(s.test_hidden, name) == s.test_hidden.end()) s.test_hidden.push_back(name);
        app(L).testing().tests_changed();
        return 0;
    }

    // blit.tests.runners() -> the names of the runners looked for (besides CTest's, pytest's and sby's).
    static int tests_runners(lua_State* L) {
        lua_newtable(L);
        lua_Integer i = 0;
        for (const TestRunner& r : app(L).test_runners()) lua_pushlstring(L, r.name.data(), r.name.size()), lua_rawseti(L, -2, ++i);
        return 1;
    }

    // blit.build.remove(name): one of init.lua's, or a built-in system, no longer looked for.
    static int build_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.build.remove: a name is wanted");
        App::ScriptUi& s = ui(L);
        const std::string name(str_at(L, 1));
        for (size_t i = 0; i < s.build_hooks.size(); ++i)
            if (s.build_hooks[i].name == name) {
                s.unref(s.build_hooks[i].detect);
                s.unref(s.build_hooks[i].tasks_fn);
                s.build_hooks.erase(s.build_hooks.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        if (std::find(s.build_hidden.begin(), s.build_hidden.end(), name) == s.build_hidden.end()) s.build_hidden.push_back(name);
        app(L).build_changed();
        return 0;
    }

    // blit.build.systems() -> the names of the systems looked for.
    static int build_list_systems(lua_State* L) {
        App::ScriptUi& s = ui(L);
        lua_newtable(L);
        lua_Integer i = 0;
        for (const ScriptUi::BuildHook& h : s.build_hooks)
            if (h.first) lua_pushlstring(L, h.name.data(), h.name.size()), lua_rawseti(L, -2, ++i);
        for (const std::string& n : build_systems())
            if (std::find(s.build_hidden.begin(), s.build_hidden.end(), n) == s.build_hidden.end()) lua_pushlstring(L, n.data(), n.size()), lua_rawseti(L, -2, ++i);
        for (const ScriptUi::BuildHook& h : s.build_hooks)
            if (!h.first) lua_pushlstring(L, h.name.data(), h.name.size()), lua_rawseti(L, -2, ++i);
        return 1;
    }

    // blit.build.tasks() -> the Build tab's tasks ({system, name, cmd, cwd, default, kind, long, program, args, adapter, request, before, foreign, service, needs, watch} each).
    // blit.build.compile_command(path): the command a C or C++ file is
    // compiled with (from the compile database; a header's, through its
    // context): its words, with dir, source (the file it compiles) and
    // header; nil and why for none.
    static int build_compile_command(lua_State* L) {
        App& a = app(L);
        ClangFeature::CppCommand c;
        std::string why;
        if (!a.clang_tools().cpp_command(full_path(std::string(luaL_checkstring(L, 1))), &c, &why, true)) {
            lua_pushnil(L);
            lua_pushstring(L, why.c_str());
            return 2;
        }
        lua_createtable(L, static_cast<int>(c.words.size()), 3);
        for (size_t i = 0; i < c.words.size(); ++i) {
            lua_pushstring(L, c.words[i].c_str());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        lua_pushstring(L, c.dir.c_str());
        lua_setfield(L, -2, "dir");
        lua_pushstring(L, c.source.c_str());
        lua_setfield(L, -2, "source");
        lua_pushboolean(L, c.header);
        lua_setfield(L, -2, "header");
        return 1;
    }

    static int build_list_tasks(lua_State* L) {
        const std::vector<BuildTask> tasks = app(L).builds().build_tasks();
        lua_createtable(L, static_cast<int>(tasks.size()), 0);
        for (size_t i = 0; i < tasks.size(); ++i) {
            push_task(L, tasks[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    // A pattern and its parts, from a table: {pattern =, file =, line =, col =,
    // severity =, message =, code =} (each part a capture's number; file and
    // severity may also be what every problem has: a file's name, "error"
    // or "warning").
    static bool pattern_at(lua_State* L, int t, BuildPattern* p, BuildMatcher* m, std::string* why) {
        if (field(L, t, "pattern") != LUA_TSTRING) {
            lua_pop(L, 1);
            return *why = "pattern is a Lua pattern", false;
        }
        std::string pattern(str_at(L, -1));
        lua_pop(L, 1);
        if (!build_pattern(std::move(pattern), p, why)) return *why = "its pattern is not one: " + *why, false;
        static const char* const kParts[] = {"file", "line", "col", "severity", "message", "code"};
        u8* const parts[] = {&p->file, &p->line, &p->col, &p->severity, &p->message, &p->code};
        for (size_t i = 0; i < std::size(kParts); ++i) {
            const int type = field(L, t, kParts[i]);
            i64 n = 0;
            if (type == LUA_TNUMBER && int_at(L, -1, &n) && n >= 1 && n <= p->captures) {
                *parts[i] = static_cast<u8>(n);
            } else if (type == LUA_TSTRING && m && i == 0) {
                m->file = std::string(str_at(L, -1));
            } else if (type == LUA_TSTRING && m && i == 3) {
                m->severity = build_severity(str_at(L, -1));
                if (!m->severity) *why = "severity is \"error\" or \"warning\", or a capture's number";
            } else if (type != LUA_TNIL) {
                *why = std::string(kParts[i]) + " is the number of one of its " + std::to_string(p->captures) + " captures" +
                       (m && (i == 0 || i == 3) ? std::string(i == 0 ? ", or a file's name" : ", or \"error\" or \"warning\"") : std::string());
            }
            lua_pop(L, 1);
            if (!why->empty()) return false;
        }
        return true;
    }

    // blit.build.matcher(name, {pattern =, file =, line =, col =, severity =, message =, code =, next = {...}})
    static int build_matcher(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.build.matcher: a name and a table are wanted");
        BuildMatcher m;
        m.name = std::string(str_at(L, 1));
        std::string why;
        bool ok = pattern_at(L, 2, &m.first, &m, &why);
        if (ok) {
            if (field(L, 2, "next") == LUA_TTABLE && !pattern_at(L, lua_gettop(L), &m.next, nullptr, &why)) ok = false, why = "next: " + why;
            lua_pop(L, 1);
        }
        if (ok && !m.first.file && !m.next.file && m.file.empty()) ok = false, why = "file is a capture's number, or a file's name";
        if (!ok) return fail("blit.build.matcher(\"%s\"): %s", m.name.c_str(), why.c_str());
        ui(L).matcher_owners[m.name] = owner(L);
        std::vector<BuildMatcher>& list = ui(L).build_matchers;
        const auto have = std::ranges::find_if(list, [&](const BuildMatcher& b) { return b.name == m.name; });
        if (have != list.end()) *have = std::move(m);
        else list.push_back(std::move(m));
        return 0;
    }

    // blit.build.run([name]): the task of that name ("Build", or "CMake: Build"), or the one the Run button runs.
    static int build_run(lua_State* L) {
        const std::string name = is_str(L, 1) ? std::string(str_at(L, 1)) : std::string();
        if (!app(L).font_) {  // (init.lua still runs: once the window is there)
            ui(L).later.emplace_back('b', name);
            lua_pushboolean(L, !app(L).opt_.headless);
            return 1;
        }
        lua_pushboolean(L, app(L).builds().build_run_named(name, true));  // (a script's run is chosen, as Space chooses one)
        return 1;
    }

    // ------------------------------------------------ blit.project
    // blit.project.add(name, {description =, fields = {...}, create = function(dir, values), build =, test =})
    // (build and test: the commands it builds and tests with, put in the
    // project's .blit/tasks.json as its Build and Test tasks.)
    static int project_add(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.project.add: a name and a table are wanted");
        App::ScriptUi& s = ui(L);
        ScriptUi::ProjectHook h;
        h.name = std::string(str_at(L, 1));
        h.description = field_str(L, 2, "description");
        h.build = field_str(L, 2, "build");
        h.test = field_str(L, 2, "test");
        if (field(L, 2, "fields") == LUA_TTABLE) {
            const int t = lua_gettop(L);
            const lua_Unsigned n = lua_rawlen(L, t);
            for (lua_Unsigned i = 1; i <= n; ++i) {
                if (lua_rawgeti(L, t, static_cast<lua_Integer>(i)) == LUA_TTABLE) {
                    ProjectField f;
                    f.key = field_str(L, -1, "key");
                    f.label = field_str(L, -1, "label", f.key);
                    const std::string kind = field_str(L, -1, "kind", "text");
                    f.kind = kind == "switch" || kind == "bool" ? ProjectField::kSwitch : kind == "choice" ? ProjectField::kChoice : ProjectField::kText;
                    if (field(L, -1, "choices") == LUA_TTABLE) f.choices = strings_at(L, -1);
                    lua_pop(L, 1);
                    const int dt = field(L, -1, "default");
                    if (dt == LUA_TBOOLEAN) f.def = lua_toboolean(L, -1) ? "true" : "false";
                    else if (dt == LUA_TSTRING || dt == LUA_TNUMBER) f.def = std::string(str_at(L, -1));
                    lua_pop(L, 1);
                    if (f.kind == ProjectField::kSwitch && f.def != "true") f.def = "false";
                    if (f.kind == ProjectField::kChoice && f.def.empty() && !f.choices.empty()) f.def = f.choices[0];
                    if (field(L, -1, "when") == LUA_TTABLE) {
                        lua_pushnil(L);
                        if (lua_next(L, -2)) {  // (its first pair: key = value, or key = {values})
                            if (lua_type(L, -2) == LUA_TSTRING) f.when_key = std::string(str_at(L, -2));
                            if (lua_type(L, -1) == LUA_TTABLE) f.when_values = strings_at(L, -1);
                            else if (lua_type(L, -1) == LUA_TBOOLEAN) f.when_values = {lua_toboolean(L, -1) ? "true" : "false"};
                            else if (lua_type(L, -1) == LUA_TSTRING) f.when_values = {std::string(str_at(L, -1))};
                            lua_pop(L, 2);
                        }
                    }
                    lua_pop(L, 1);
                    if (!f.key.empty() && (f.kind != ProjectField::kChoice || !f.choices.empty())) h.fields.push_back(std::move(f));
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        if (field(L, 2, "create") != LUA_TFUNCTION) {
            lua_pop(L, 1);
            return fail("blit.project.add: create = function(dir, values) is wanted");
        }
        h.create = luaL_ref(L, LUA_REGISTRYINDEX);
        h.owner = owner(L);
        std::erase(s.project_hidden, h.name);
        for (ScriptUi::ProjectHook& have : s.project_hooks)
            if (have.name == h.name) {
                s.unref(have.create);
                have = std::move(h);
                return 0;
            }
        s.project_hooks.push_back(std::move(h));
        return 0;
    }

    // blit.project.remove(name): one of init.lua's, or a built-in kind, no longer offered.
    static int project_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.project.remove: a name is wanted");
        App::ScriptUi& s = ui(L);
        const std::string name(str_at(L, 1));
        for (size_t i = 0; i < s.project_hooks.size(); ++i)
            if (s.project_hooks[i].name == name) {
                s.unref(s.project_hooks[i].create);
                s.project_hooks.erase(s.project_hooks.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        if (std::find(s.project_hidden.begin(), s.project_hidden.end(), name) == s.project_hidden.end()) s.project_hidden.push_back(name);
        return 0;
    }
};

namespace {
using Api = ScriptApi::Area<BuildLua>;
const luaL_Reg kBuild[] = {{"add", api<Api::build_add>},           {"remove", api<Api::build_remove>}, {"systems", api<Api::build_list_systems>},
                           {"tasks", api<Api::build_list_tasks>},  {"run", api<Api::build_run>},       {"matcher", api<Api::build_matcher>},
                           {"compile_command", api<Api::build_compile_command>}, {nullptr, nullptr}};
const luaL_Reg kProject[] = {{"add", api<Api::project_add>}, {"remove", api<Api::project_remove>}, {nullptr, nullptr}};
const luaL_Reg kTests[] = {{"add", api<Api::tests_add>}, {"remove", api<Api::tests_remove>}, {"runners", api<Api::tests_runners>}, {nullptr, nullptr}};

const LuaDocs kBuildDocs{
    "The Build tab's build systems and tasks ([Building](build-and-test.md#building)).",
    {
        {"add", "fun(name: string, spec: { detect: string|string[]|fun(root: string, files: string[]), tasks: table|fun(root: string, files: string[]): table, first?: boolean })",
         "Adds a build system: the files a project of it has (or a function that says so), and its tasks. `first` looks for it before blit's own."},
        {"remove", "fun(name: string)",
         "Looks for a build system no more, one of a script's or of blit's."},
        {"systems", "fun(): string[]",
         "The names of the build systems looked for."},
        {"tasks", "fun(): table[]",
         "The Build tab's tasks, each with `system`, `name`, `cmd`, `cwd`, `default`, `kind`, `long`, `service`, `needs`, `watch` and the rest that describes it."},
        {"run", "fun(name?: string): boolean",
         R"lua(Runs a task by its name (`"Build"`, or `"CMake: Build"`), or the one the Run button runs. False when there is none.)lua"},
        {"matcher", "fun(name: string, spec: { pattern: string, file?: integer, line?: integer, col?: integer, severity?: integer|string, message?: integer, code?: integer, next?: table })",
         "Reads a tool's messages as problems: a Lua pattern, and which of its captures is what. See [Patterns of your own](build-and-test.md#patterns-of-your-own)."},
        {"compile_command", "fun(path: string): table?, string?",
         "The command a C or C++ file is compiled with (a header's, through its context): its words, and `dir`, `source` and `header`; nil and why when there is none. See [One C or C++ file](c-cpp.md#one-c-or-c-file)."},
    }};
const LuaDocs kProjectDocs{
    "Kinds of project the New project tab offers ([New projects](build-and-test.md#new-projects)).",
    {
        {"add", R"lua(fun(name: string, spec: { description?: string, fields?: { key: string, label?: string, kind?: "text"|"switch"|"choice"|"libraries", choices?: string[], default?: string|boolean, when?: table }[], create: fun(dir: string, values: table<string, string|boolean>): string?, string?, build?: string, test?: string }))lua",
         "Adds a kind of project: what it asks (`fields`), the function that writes its files, and the commands it builds and tests with."},
        {"remove", "fun(name: string)",
         "Offers a kind of project no more, one of a script's or of blit's."},
    }};
const LuaDocs kTestsDocs{
    "Test runners for the Tests tab ([HDL tests and formal runs](hdl.md#hdl-tests-and-formal-runs)).",
    {
        {"add", "fun(name: string, spec: { detect: string|string[], contains?: string, list?: string, run: string, some?: string, junit?: string })",
         "Adds a test runner: the files that show a project uses it, and the commands that list its tests, run them all and run some."},
        {"remove", "fun(name: string)",
         "Looks for a test runner no more, one of a script's or of blit's."},
        {"runners", "fun(): string[]",
         "The names of the runners looked for, besides those of CTest, pytest and sby."},
    }};
}  // namespace

BLIT_LUA(build, 300, kBuild, kBuildDocs)
BLIT_LUA(project, 400, kProject, kProjectDocs)
BLIT_LUA(tests, 500, kTests, kTestsDocs)

}  // namespace blit
