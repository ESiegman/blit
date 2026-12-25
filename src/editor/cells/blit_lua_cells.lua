-- blit's kernel for Lua cells (src/editor/luakernel.hpp), run by blit's own
-- Lua, or by any from 5.1 on on another machine. BLIT_TOKEN is set before
-- it. What it reads and writes: src/editor/cells/blit_cellhost.c.
local token = BLIT_TOKEN
BLIT_TOKEN = nil
local asks = assert(io.open("/dev/fd/9", "rb"))
local out, load, unpack = io.stdout, loadstring or load, table.unpack or unpack
out:setvbuf("line")
local function mark(what) out:write("\30", token, what, "\30") out:flush() end
local G = _G

local function short(v, inside)
  if type(v) == "string" and inside then return (string.format("%q", v):gsub("\\\n", "\\n")) end
  return tostring(v)
end

-- A value as a cell shows it: a table's own fields, two deep.
local function shown(v, depth)
  local meta = type(v) == "table" and getmetatable(v)
  if type(v) ~= "table" or type(meta) == "table" and meta.__tostring then return short(v, depth > 0) end
  if depth == 2 then return next(v) == nil and "{}" or "{\226\128\166}" end
  local words, n = {}, #v
  for i = 1, math.min(n, 100) do words[i] = shown(rawget(v, i), depth + 1) end
  local more, keys = n > 100, {}
  for k in next, v do
    if not (type(k) == "number" and k >= 1 and k <= n and k % 1 == 0) then keys[#keys + 1] = k end
  end
  table.sort(keys, function(a, b)
    if type(a) == type(b) and (type(a) == "number" or type(a) == "string") then return a < b end
    return type(a) < type(b)
  end)
  for i, k in ipairs(keys) do
    if i > 100 then more = true break end
    local name = type(k) == "string" and k:match("^[%a_][%w_]*$") or "[" .. short(k, true) .. "]"
    words[#words + 1] = name .. " = " .. shown(rawget(v, k), depth + 1)
  end
  if more then words[#words + 1] = "\226\128\166" end
  return "{" .. table.concat(words, ", ") .. "}"
end

local own = {}
for k in pairs(G) do own[k] = G[k] end

local function look()
  local names = {}
  for k, v in next, G do
    if type(k) == "string" and own[k] ~= v then names[#names + 1] = k end
  end
  table.sort(names)
  for _, k in ipairs(names) do
    local v = rawget(G, k)
    local size = type(v) == "table" and #v or type(v) == "string" and #v or ""
    local value = shown(v, 0):gsub("[\29\31]", " ")
    out:write(k, "\31", math.type and math.type(v) or type(v), "\31", size, "\31", value, "\29")
  end
end

-- The error's text, then the calls that led to it, of the cells' own code.
local function failed(e)
  local text = type(e) == "string" and e or shown(e, 0)
  local lines = {}
  for line in debug.traceback("", 2):gmatch("[^\n]+") do
    if line:find("Cell In[", 1, true) then lines[#lines + 1] = "    " .. line:match("^%s*(.-)%s*$") end
  end
  return text .. (#lines > 1 and "\ncalled from\n" .. table.concat(lines, "\n") or "")
end

-- (`more`: a value of ours is before the cell's.)
local function finish(more, ok, ...)
  out:flush()
  if not ok then
    mark("!")
    out:write((...))
    return 1
  end
  local n = select("#", ...)
  if n > more then
    local words = {}
    for i = more + 1, n do words[#words + 1] = shown((select(i, ...)), 0) end
    out:write(table.concat(words, "\t"), "\n")
  end
  return 0
end

-- (The last lines may be a value to show: "return" is put before them where
-- that can be read, with a value of ours, or a call there would be a tail
-- call, whose errors do not say their line.)
local function run(name, code)
  local value = "return nil, "
  local chunk = load(value .. code, name)
  local at, more = #code, 1
  while not chunk and at do
    local head = code:sub(1, at):match("^.*()\n")
    at = head and head - 1
    if head and code:find("%S", head) then
      local try = load(code:sub(1, head) .. value .. code:sub(head + 1), name)
      if try and load(code:sub(1, head), name) then chunk = try end
      -- (No further back than where the end of it stands by itself.)
      if not chunk and load(code:sub(head + 1), name) then break end
    end
  end
  local why
  if not chunk then chunk, why = load(code, name) more = 0 end
  if not chunk then return finish(0, false, why) end
  return finish(more, xpcall(chunk, failed))
end

out:write(_VERSION, "\n", os.getenv("BLIT_CELL_PID") or "0", "\n")
mark(" 1 0")
while true do
  local line = asks:read()
  if not line then break end
  local what, n, bytes, cell = line:match("^%S+ (%S+) (%d+) (%d+) (%d+)")
  if not what then break end
  local code = tonumber(bytes) > 0 and asks:read(tonumber(bytes)) or ""
  if what == "look" then look() mark(" " .. n .. " 0")
  else mark(" " .. n .. " " .. run("=Cell In[" .. cell .. "]", code)) end
end
os.exit(0)
