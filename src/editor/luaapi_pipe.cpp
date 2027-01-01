// blit.pipe: text or data through a chain of steps, each a function or a
// program. A pipe is a name, and any script may add a step to it; "save"
// and "paste" are blit's own (App::script_pipe), the rest are the scripts'.
// The steps are run in Lua (kPipeLua, below); what is here in C++ is the
// list of them and whose each is, so that a plugin's go with it.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "apptable.hpp"
#include "luabuffer.hpp"

namespace blit {

namespace {
struct PipeLua;
}  // namespace

template <>
struct ScriptApi::Area<PipeLua> : ScriptApi {
    // _add(pipe, step, order, name) -> its number
    static int add(lua_State* L) {
        App::ScriptUi& s = ui(L);
        ScriptUi::PipeStep p;
        p.id = s.next_pipe_step++;
        p.pipe = std::string(str_at(L, 1));
        p.name = std::string(str_at(L, 4));
        p.owner = owner(L);
        p.order = lua_tonumber(L, 3);
        lua_pushvalue(L, 2);
        p.step = luaL_ref(L, LUA_REGISTRYINDEX);
        lua_pushinteger(L, static_cast<lua_Integer>(p.id));
        s.pipe_steps.insert(std::ranges::upper_bound(s.pipe_steps, p.order, {}, &ScriptUi::PipeStep::order), std::move(p));
        return 1;
    }

    // blit.pipe.remove(id) -> whether it was there
    static int remove(lua_State* L) {
        App::ScriptUi& s = ui(L);
        i64 id = 0;
        if (!int_at(L, 1, &id)) return fail("blit.pipe.remove: a step's number is wanted (what blit.pipe.add gave)");
        const auto it = std::ranges::find(s.pipe_steps, static_cast<u64>(id), &ScriptUi::PipeStep::id);
        lua_pushboolean(L, it != s.pipe_steps.end());
        setups::take_out(s.pipe_steps, who(L), [&](const ScriptUi::PipeStep& p) { return p.id == static_cast<u64>(id); }, true);
        return 1;
    }

    // blit.pipe.list([pipe]) -> {{id =, pipe =, name =, order =, plugin =}, ...}, in the order they run
    static int list(lua_State* L) {
        lua_newtable(L);
        lua_Integer n = 0;
        for (const ScriptUi::PipeStep& p : ui(L).pipe_steps) {
            if (is_str(L, 1) && str_at(L, 1) != p.pipe) continue;
            lua_createtable(L, 0, 5);
            lua_pushinteger(L, static_cast<lua_Integer>(p.id));
            lua_setfield(L, -2, "id");
            lua_pushnumber(L, p.order);
            lua_setfield(L, -2, "order");
            for (const auto& [name, v] : {std::pair{"pipe", &p.pipe}, {"name", &p.name}, {"plugin", &p.owner}}) {
                lua_pushlstring(L, v->data(), v->size());
                lua_setfield(L, -2, name);
            }
            lua_rawseti(L, -2, ++n);
        }
        return 1;
    }

    // _steps(pipe) -> {id, step, id, step, ...}; _at(id): that one runs now
    static int steps(lua_State* L) {
        lua_newtable(L);
        lua_Integer n = 0;
        for (const ScriptUi::PipeStep& p : ui(L).pipe_steps) {
            if (p.pipe != str_at(L, 1)) continue;
            lua_pushinteger(L, static_cast<lua_Integer>(p.id));
            lua_rawseti(L, -2, ++n);
            lua_rawgeti(L, LUA_REGISTRYINDEX, p.step);
            lua_rawseti(L, -2, ++n);
        }
        return 1;
    }
    static int at(lua_State* L) {
        ui(L).pipe_at = static_cast<u64>(lua_tointeger(L, 1));
        return 0;
    }

    // _offer(pipe, title or false, to)
    static int offer(lua_State* L) {
        App::ScriptUi& s = ui(L);
        const std::string name(str_at(L, 1)), who = owner(L);
        const auto it = std::ranges::find_if(s.pipe_offers, [&](const ScriptUi::PipeOffer& p) { return p.pipe == name && p.owner == who; });
        if (!is_str(L, 2)) {
            if (it != s.pipe_offers.end()) s.pipe_offers.erase(it);
            return 0;
        }
        ScriptUi::PipeOffer p{name, std::string(str_at(L, 2)), std::string(str_at(L, 3)), who};
        if (it != s.pipe_offers.end()) *it = std::move(p);
        else s.pipe_offers.push_back(std::move(p));
        return 0;
    }

    // _give(to, title, value, buf, revision, lo, hi): what an offered pipe gave
    static int give(lua_State* L) {
        App& a = app(L);
        const std::string to(str_at(L, 1)), title(str_at(L, 2));
        std::string text;
        if (const LuaBuf* b = script::buf_at(L, 3)) {
            if (to == "plot") {
                std::vector<NumColumn> cols(1);
                cols[0].name = "value";
                cols[0].span = b->span();
                const u64 id = a.tables().plot_numbers(title, std::make_unique<NumTable>(std::move(cols)), -1, false, 0);
                ui(L).docs.emplace_back(id, owner(L));
                return 0;
            }
            for (size_t i = 0; i < b->size(); ++i) text += num_text(b->data(), b->of->type(), i) + "\n";
        } else if (lua_type(L, 3) == LUA_TSTRING || lua_type(L, 3) == LUA_TNUMBER) {
            text = std::string(str_at(L, 3));
        } else {
            return fail("%s: its last step gave a %s, and text or a buffer is wanted", title.c_str(), luaL_typename(L, 3));
        }
        const auto n = [&](int i) { return static_cast<u64>(lua_tointeger(L, i)); };
        a.pipe_result(to, title, text, n(4), n(5), n(6), n(7));
        return 0;
    }
};

namespace {
using Api = ScriptApi::Area<PipeLua>;
const luaL_Reg kPipe[] = {{"_add", api<Api::add>},     {"remove", api<Api::remove>}, {"list", api<Api::list>}, {"_steps", api<Api::steps>},
                          {"_at", api<Api::at>},       {"_offer", api<Api::offer>},  {"_give", api<Api::give>}, {nullptr, nullptr}};

const LuaDocs kPipeDocs{
    "Text or data through a chain of functions and programs, what is saved and pasted too ([Pipes](plugins.md#pipes)).",
    {
        {"", "fun(value: any, ...: blit.PipeStep|string): any",
         "Puts a value through the steps, one after another, and gives what comes out."},
        {"add", "fun(pipe: string, step: blit.PipeStep, opts?: { name?: string, order?: number }): integer",
         "Adds a step to a pipe: `save` and `paste` are blit's own. Its number is for `blit.pipe.remove`."},
        {"remove", "fun(id: integer): boolean",
         "Takes a step away. False when it was not there."},
        {"run", "fun(pipe: string, value: any, ctx?: table): any",
         "Puts a value through a pipe's steps."},
        {"list", "fun(pipe?: string): { id: integer, pipe: string, name: string, order: number, plugin: string }[]",
         "The steps of a pipe, or of every one."},
        {"offer", R"lua(fun(pipe: string, title: string|false, opts?: { to?: "replace"|"tab"|"plot" }))lua",
         R"lua(Offers a pipe in "Pipe the selection to…"; `to` says where what comes out goes.)lua"},
    },
    R"lua(---@alias blit.PipeStep string[]|fun(value: any, ctx: table): any
)lua"};
}  // namespace

BLIT_LUA(pipe, 3400, kPipe, kPipeDocs)

namespace script {

// (Run with the table `blit`, its lines left out: open_table, luaapi.cpp.)
extern const char* const kPipeLua = R"lua(
local blit = ...
local P, A = blit.pipe, blit.async
local add, steps, at, offer, give, system = P._add, P._steps, P._at, P._offer, P._give, blit.system
local type, error, tostring, getmetatable, setmetatable, unpack = type, error, tostring, getmetatable, setmetatable, table.unpack

local function is_step(s)
  if type(s) == "function" then return true end
  if type(s) ~= "table" or #s == 0 then return false end
  for _, w in ipairs(s) do if type(w) ~= "string" then return false end end
  return true
end

-- What a program is given and gives: text (a buffer's are its bytes).
local function program(argv, value)
  local kind = type(value)
  if kind == "userdata" and value.bytes then value = value:bytes()
  elseif kind == "number" then value = tostring(value)
  elseif kind ~= "string" then error("blit.pipe: " .. argv[1] .. " reads text, and was given a " .. kind, 0) end
  local r, why = (A.current() and A.system or system)(argv, { stdin = value })
  if not r then error("blit.pipe: " .. argv[1] .. ": " .. tostring(why), 0) end
  if r.code ~= 0 then
    local said = (r.stderr or ""):gsub("%s+$", "")
    error("blit.pipe: " .. argv[1] .. ": " .. (said ~= "" and said or "it ended with code " .. tostring(r.code)), 0)
  end
  return r.stdout
end

-- A step's: what it gives back, or what it was given if it gives nothing.
local function one(step, value, ctx)
  if type(step) == "table" then return program(step, value) end
  local new = step(value, ctx)
  if new == nil then return value end
  return new
end

local function run(name, value, ctx)
  local list = steps(name)
  for i = 1, #list, 2 do
    at(list[i])
    value = one(list[i + 1], value, ctx)
    if ctx.stop then ctx.stop = nil break end
  end
  return value
end

local function name_of(what, name)
  if type(name) ~= "string" or name == "" then error(what .. ": a pipe's name is wanted", 3) end
end
local function ctx_of(what, ctx)
  if ctx == nil then return {} end
  if type(ctx) ~= "table" then error(what .. ": what the steps are told (ctx) is a table", 3) end
  return ctx
end

function P.add(name, step, opts)
  name_of("blit.pipe.add", name)
  if not is_step(step) then error("blit.pipe.add: a step is a function, or a program and its arguments ({\"sort\", \"-u\"})", 2) end
  opts = ctx_of("blit.pipe.add", opts)
  if opts.order ~= nil and type(opts.order) ~= "number" then error("blit.pipe.add: order is a number (0; the lowest runs first)", 2) end
  local id = add(name, step, opts.order or 0, tostring(opts.name or (type(step) == "table" and table.concat(step, " ")) or ""))
  return id
end

function P.run(name, value, ctx)
  name_of("blit.pipe.run", name)
  value = run(name, value, ctx_of("blit.pipe.run", ctx))
  return value
end

function P.offer(name, title, opts)
  name_of("blit.pipe.offer", name)
  if title ~= false and (type(title) ~= "string" or title == "") then error("blit.pipe.offer: its name in the list is wanted (false takes it out)", 2) end
  local to = opts and opts.to or "replace"
  if to ~= "replace" and to ~= "tab" and to ~= "plot" then error("blit.pipe.offer: to is \"replace\", \"tab\" or \"plot\"", 2) end
  offer(name, title, to)
end

-- blit.pipe(value, step, ...): the steps given here, one after another; a
-- text is another pipe's name.
setmetatable(P, { __call = function(_, value, ...)
  local ctx = {}
  for i, step in ipairs({ ... }) do
    if type(step) == "string" then value = run(step, value, ctx)
    elseif is_step(step) then value = one(step, value, ctx)
    else error("blit.pipe: step " .. i .. " is a " .. type(step) .. ": a function, a program and its arguments, or a pipe's name is wanted", 2) end
    if ctx.stop then break end
  end
  return value
end })

-- Those of blit's own, whose answer is text (App::script_pipe).
function P._text(name, value, ctx)
  value = run(name, value, ctx)
  if type(value) == "number" then value = tostring(value) end
  if type(value) ~= "string" then error("its last step gave a " .. type(value) .. ", and text is wanted", 0) end
  return value
end

-- One picked in "Pipe the selection to…" (App::pipe_offered): a task, so that a slow program keeps nobody waiting.
function P._offered(name, to, title, value, ctx, revision, lo, hi)
  A(function()
    value = run(name, value, ctx)
    give(to, title, value, ctx.buf, revision, lo, hi)
  end)
end
)lua";

}  // namespace script

}  // namespace blit
