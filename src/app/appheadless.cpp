// blit with no window (blit --headless, --lua, --lua-test): no GPU, no
// event loop, nothing of the desktop's. The settings, init.lua and the
// plugins run as they do at a start (not with --clean), so a script has
// init.lua's `blit` table; then --lua's script, or --lua-test's tests.
// What needs a window or a running blit (an open file's view, a timer,
// a background job's end) is there to call, but nothing comes of it.
//
// A script's print() goes to stdout; its errors, and blit's own messages
// (blit.notify among them), to stderr, each as "blit: ...". No
// script.timeout_ms here: a script runs as long as it needs.
#include "applua.hpp"
#include "luaapi.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace blit {

namespace {

// The tests' runner, in Lua: given the test files, each is run in a table
// of its own (over the globals) that has the tests' API in it, then each
// test it named, apart (pcall), with its describe blocks' before_each and
// after_each. A line per test; a summary; true when none failed.
constexpr const char* kTestRunner = R"LUA(
local files, ui = ...
local passed, failed, skipped = 0, 0, 0
local unpack = table.unpack

local function show(v)
  if type(v) == "string" then return string.format("%q", v) end
  if type(v) ~= "table" then return tostring(v) end
  local parts, n = {}, 0
  local count = 0
  for _ in pairs(v) do count = count + 1 end
  if count == #v then  -- (a list: its values alone)
    for i = 1, math.min(#v, 8) do parts[i] = show(v[i]) end
    if #v > 8 then parts[#parts + 1] = "..." end
    return "{" .. table.concat(parts, ", ") .. "}"
  end
  for k, x in pairs(v) do
    n = n + 1
    if n > 8 then parts[#parts + 1] = "..." break end
    parts[#parts + 1] = (type(k) == "string" and k or "[" .. show(k) .. "]") .. " = " .. show(x)
  end
  return "{" .. table.concat(parts, ", ") .. "}"
end

local function same(a, b, seen)
  if a == b then return true end
  if type(a) ~= "table" or type(b) ~= "table" then return false end
  seen = seen or {}
  if seen[a] == b then return true end
  seen[a] = b
  for k, v in pairs(a) do if not same(v, b[k], seen) then return false end end
  for k in pairs(b) do if a[k] == nil then return false end end
  return true
end

local function fail(msg, what, level) error((msg and msg .. ": " or "") .. what, level + 1) end

local function api(env, tests)
  local names, befores, afters = {}, {}, {}
  local function add(name, fn)
    if type(name) ~= "string" or type(fn) ~= "function" then error("test(name, fn): a name and a function", 2) end
    local full = #names > 0 and table.concat(names, " ") .. " " .. name or name
    tests[#tests + 1] = {name = full, fn = fn, before = {unpack(befores)}, after = {unpack(afters)}}
  end
  env.test, env.it = add, add
  env.ui = ui  -- (its picker, panels and snippets tried: luaapi_test.cpp)
  env.describe = function(name, fn)
    local nb, na = #befores, #afters
    names[#names + 1] = name
    fn()
    names[#names] = nil
    for i = #befores, nb + 1, -1 do befores[i] = nil end
    for i = #afters, na + 1, -1 do afters[i] = nil end
  end
  env.before_each = function(fn) befores[#befores + 1] = fn end
  env.after_each = function(fn) afters[#afters + 1] = fn end
  env.skip = function(why) error({skip = why or "skipped"}, 0) end
  env.assert_eq = function(got, want, msg)
    if not same(got, want) then fail(msg, "expected " .. show(want) .. ", got " .. show(got), 2) end
  end
  env.assert_ne = function(got, other, msg)
    if same(got, other) then fail(msg, "expected something other than " .. show(other), 2) end
  end
  env.assert_true = function(v, msg) if not v then fail(msg, "expected true, got " .. show(v), 2) end end
  env.assert_false = function(v, msg) if v then fail(msg, "expected false, got " .. show(v), 2) end end
  env.assert_nil = function(v, msg) if v ~= nil then fail(msg, "expected nil, got " .. show(v), 2) end end
  env.assert_match = function(s, pattern, msg)
    if type(s) ~= "string" or not s:find(pattern) then fail(msg, show(s) .. " does not match " .. show(pattern), 2) end
  end
  env.assert_near = function(got, want, eps, msg)
    eps = eps or 1e-9
    if type(got) ~= "number" or math.abs(got - want) > eps then fail(msg, "expected " .. show(want) .. " +- " .. eps .. ", got " .. show(got), 2) end
  end
  env.assert_error = function(fn, pattern, msg)
    local ok, err = pcall(fn)
    if ok then fail(msg, "expected an error", 2) end
    if pattern and not tostring(err):find(pattern) then fail(msg, "the error " .. show(tostring(err)) .. " does not match " .. show(pattern), 2) end
    return err
  end
end

local function trace(e)
  if type(e) == "table" and e.skip then return e end
  return debug.traceback(tostring(e), 2)
end

-- The message alone, and the traceback's lines in the test file (not the
-- runner's, nor the asserts').
local function said(e, path)
  local first, rest = tostring(e):match("^(.-)\nstack traceback:\n(.*)$")
  if not first then return tostring(e) end
  local lines = {first}
  for l in rest:gmatch("[^\n]+") do
    if l:find(path, 1, true) and not l:find("in function <", 1, true) then lines[#lines + 1] = "        " .. l:gsub("^%s+", "") end
  end
  return table.concat(lines, "\n")
end

local function run_all(list)
  for _, f in ipairs(list) do
    local ok, e = xpcall(f, trace)
    if not ok then return false, e end
  end
  return true
end

local clock = os.clock
for _, path in ipairs(files) do
  print(path)
  local tests = {}
  local env = setmetatable({}, {__index = _G})
  api(env, tests)
  local chunk, err = loadfile(path, "t", env)
  local ok, e = chunk ~= nil, err
  if chunk then ok, e = xpcall(chunk, trace) end
  if not ok then
    failed = failed + 1
    print("  FAIL  (the file) " .. said(e, path))
  elseif #tests == 0 then
    print("  (no tests)")
  end
  for _, t in ipairs(tests) do
    local began = clock()
    local good, why = run_all(t.before)
    if good then good, why = xpcall(t.fn, trace) end
    local after_ok, after_why = run_all(t.after)
    if good and not after_ok then good, why = false, after_why end
    local ms = (clock() - began) * 1000
    if not good and type(why) == "table" and why.skip then
      skipped = skipped + 1
      print(string.format("  skip  %s (%s)", t.name, tostring(why.skip)))
    elseif good then
      passed = passed + 1
      print(string.format("  ok    %s (%.1f ms)", t.name, ms))
    else
      failed = failed + 1
      print(string.format("  FAIL  %s\n        %s", t.name, said(why, path)))
    end
  end
end
print(string.format("\n%d passed, %d failed, %d skipped (%d file%s)", passed, failed, skipped, #files, #files == 1 and "" or "s"))
return failed == 0
)LUA";

bool is_test_file(const std::string& name) { return name.ends_with("_test.lua") && name.size() > 9; }

// The test files under a folder, every level (not in hidden folders, nor
// in build folders, which have copies). Each folder once, whatever links
// lead to it (`seen`): a link to a folder above goes round for ever.
void find_tests(const std::string& dir, std::set<std::pair<dev_t, ino_t>>* seen, std::vector<std::string>* out) {
    struct stat st{};
    if (::stat(dir.c_str(), &st) != 0 || !seen->insert({st.st_dev, st.st_ino}).second) return;
    std::vector<FsEntry> all = fs_list(dir, FsLinks::kWorking);
    // (The links last, so that a folder goes by its own name.)
    std::ranges::stable_partition(all, [&](const FsEntry& e) {
        struct stat own{};
        return ::lstat((dir + "/" + e.name).c_str(), &own) == 0 && !S_ISLNK(own.st_mode);
    });
    for (const FsEntry& e : all) {
        if (e.name.starts_with(".")) continue;
        const std::string path = dir == "." ? e.name : dir + "/" + e.name;
        if (e.dir) {
            if (!e.name.starts_with("build") && e.name != "node_modules") find_tests(path, seen, out);
        } else if (is_test_file(e.name)) {
            out->push_back(path);
        }
    }
}

// print() as lua's own: its arguments as tostring makes them, tab
// apart, a line on stdout (blit's own print says them as messages).
int print_out(lua_State* L) {
    const int n = lua_gettop(L);
    for (int i = 1; i <= n; ++i) {
        size_t len = 0;
        const char* s = luaL_tolstring(L, i, &len);
        if (i > 1) std::fputc('\t', stdout);
        std::fwrite(s, 1, len, stdout);
        lua_pop(L, 1);
    }
    std::fputc('\n', stdout);
    return 0;
}

// os.exit(code) as lua's own: the process ends now with that code (true:
// 0, false: 1), its output written out first. (blit's own os.exit closes
// a window.) Not through the App's destructors: its threads may be busy.
int exit_now(lua_State* L) {
    const int code = lua_isboolean(L, 1) ? (lua_toboolean(L, 1) ? 0 : 1) : static_cast<int>(luaL_optinteger(L, 1, 0));
    std::fflush(stdout);
    std::fflush(stderr);
    std::_Exit(code);
}

bool read_file(const std::string& path, std::string* text, std::string* why) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return *why = std::strerror(errno), false;
    char buf[16384];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text->append(buf, n);
    const bool ok = !std::ferror(f);  // (a folder opens on Linux, and fails to be read)
    if (!ok) *why = std::strerror(errno);
    std::fclose(f);
    return ok;
}

}  // namespace

int App::run_headless() {
    cfg_ = make_config();
    init_path_ = default_init_path();
    script_start();  // (init.lua and the plugins; none with --clean)
#if BLIT_DEV
    if (opt_.reference) {
        const std::string all = reference();
        std::fwrite(all.data(), 1, all.size(), stdout);
        return std::fflush(stdout) == 0 ? 0 : 1;
    }
#endif
    const u32 start_errors = script_ ? script_->errors : 0;
    cfg_.script_timeout_ms = 1e9f;  // (no time limit: nothing waits on a frame here)

    if (opt_.lua_script.empty() && !opt_.lua_test) {  // (--headless alone: whether init.lua and the plugins ran clean)
        std::fflush(stdout);
        return start_errors ? 1 : 0;
    }
    if (!script_ensure()) {
        std::fprintf(stderr, "blit: no Lua\n");
        return 2;
    }
    lua_State* L = script_->L;
    lua_pushcfunction(L, print_out);
    lua_setglobal(L, "print");
    lua_getglobal(L, "os");
    lua_pushcfunction(L, exit_now);
    lua_setfield(L, -2, "exit");
    lua_pop(L, 1);

    if (opt_.lua_test) {
        std::vector<std::string> files, paths = opt_.lua_args;
        if (paths.empty()) paths.push_back(fs_kind("tests/lua") ? "tests/lua" : ".");
        for (std::string p : paths) {
            while (p.size() > 1 && p.ends_with("/")) p.pop_back();
            const int kind = fs_kind(p);
            if (!kind) {
                std::fprintf(stderr, "blit: %s: no such file or folder\n", p.c_str());
                return 2;
            }
            if (kind == 2) {
                std::vector<std::string> found;
                std::set<std::pair<dev_t, ino_t>> seen;
                find_tests(p, &seen, &found);
                std::sort(found.begin(), found.end());
                files.insert(files.end(), found.begin(), found.end());
            } else {
                files.push_back(p);
            }
        }
        if (files.empty()) {
            std::fprintf(stderr, "blit: no *_test.lua files under %s\n", paths.size() == 1 ? paths[0].c_str() : "those folders");
            return 1;
        }
        if (luaL_loadbufferx(L, kTestRunner, std::strlen(kTestRunner), "=blit --lua-test", "t") != LUA_OK) {
            std::fprintf(stderr, "blit: %s\n", lua_tostring(L, -1));
            return 2;
        }
        lua_createtable(L, static_cast<int>(files.size()), 0);
        for (size_t i = 0; i < files.size(); ++i) {
            lua_pushlstring(L, files[i].data(), files[i].size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        ScriptApi::push_test_ui(L);
        const bool ran = script_call(2, 1, "blit --lua-test");
        const bool all = ran && lua_toboolean(L, -1);
        if (ran) lua_pop(L, 1);
        std::fflush(stdout);
        return all ? 0 : 1;
    }

    // --lua FILE ARG...: arg[0] the script, arg[1..] its arguments (as lua's
    // own command line has them), and the arguments as the chunk's `...`.
    const std::string& path = opt_.lua_script;
    std::string text, why;
    if (!read_file(path, &text, &why)) {
        std::fprintf(stderr, "blit: cannot read %s: %s\n", path.c_str(), why.c_str());
        return 2;
    }
    const std::vector<std::string>& args = opt_.lua_args;
    lua_createtable(L, static_cast<int>(args.size()), 1);
    lua_pushlstring(L, path.data(), path.size());
    lua_rawseti(L, -2, 0);
    for (size_t i = 0; i < args.size(); ++i) {
        lua_pushlstring(L, args[i].data(), args[i].size());
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    lua_setglobal(L, "arg");
    if (text.starts_with("#!")) text.insert(0, "--");  // (a script with a #! line, run as a program)
    if (luaL_loadbufferx(L, text.data(), text.size(), ("@" + path).c_str(), "t") != LUA_OK) {
        std::fprintf(stderr, "blit: %s\n", lua_tostring(L, -1));
        lua_pop(L, 1);
        return 1;
    }
    for (const std::string& a : args) lua_pushlstring(L, a.data(), a.size());
    const u32 errors = script_->errors;
    const bool ok = script_call(static_cast<int>(args.size()), 0, "");
    script_finish();  // (its tasks: blit.async)
    std::fflush(stdout);
    return ok && script_->errors == errors ? 0 : 1;
}

}  // namespace blit
