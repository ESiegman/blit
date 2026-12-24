-- Every module of a folder's sources, kept until told that one changed, and
-- what the snippets put in for one: its parameters' and its ports' lists.
local parse = require("modules.parse")

local M = {}

local kMost = 4000  -- files looked at (a sample: a real one would ask git)
local kSkip = { node_modules = true, build = true, obj_dir = true }
local cache = {}  -- by folder: { files = { [path] = modules }, list = sorted }

local function read(path)
  local text = blit.fs.read(path, 1 << 20)
  if not text then return end
  local mods = parse.file(path, text)
  for _, m in ipairs(mods or {}) do m.file = path end
  return mods
end

local function walk(dir, files, left)
  for _, e in ipairs(blit.fs.list(dir) or {}) do
    if left <= 0 then break end
    local path = dir .. "/" .. e.name
    if e.type == "dir" then
      if not e.name:find("^%.") and not kSkip[e.name] then left = walk(path, files, left) end
    elseif parse.file(path, "") then
      files[path] = read(path)
      left = left - 1
    end
  end
  return left
end

-- The folder's modules, by name.
function M.all(dir)
  dir = dir or blit.workdir()
  local c = cache[dir]
  if not c then
    c = { files = {} }
    walk(dir, c.files, kMost)
    cache[dir] = c
  end
  if not c.list then
    c.list = {}
    for _, mods in pairs(c.files) do
      for _, m in ipairs(mods) do c.list[#c.list + 1] = m end
    end
    table.sort(c.list, function(a, b)
      if a.name ~= b.name then return a.name < b.name end
      return a.file < b.file
    end)
  end
  return c.list
end

function M.named(name, dir)
  for _, m in ipairs(M.all(dir)) do
    if m.name == name then return m end
  end
  for _, m in ipairs(M.all(dir)) do  -- (VHDL's names are the same in any case)
    if m.name:lower() == name:lower() then return m end
  end
end

-- A file saved: read again, in each folder it is in.
function M.saved(path)
  if not parse.file(path, "") then return false end
  for dir, c in pairs(cache) do
    if path:sub(1, #dir + 1) == dir .. "/" then c.files[path], c.list = read(path), nil end
  end
  return true
end

function M.forget() cache = {} end

-- "a list, a line": each entry made by `each`, its name padded to one width.
local function list(entries, sep, each)
  local wide, out = 0, {}
  for _, e in ipairs(entries) do wide = math.max(wide, #e.name) end
  for i, e in ipairs(entries) do out[i] = each(e, e.name .. (" "):rep(wide - #e.name), i) end
  return table.concat(out, sep)
end

-- A port's or a parameter's list as a snippet's body, a line each (the lines
-- after the first `indent` in), each value a stop: ".clk  (${1:clk}),\n...".
-- `plain` makes text safe in a body: a snippet function's c.plain.
function M.connect(entries, lang, indent, plain)
  local form = lang == "vhdl" and "%s => ${%d:%s}" or ".%s(${%d:%s})"
  return list(entries, ",\n" .. indent, function(e, name, i)
    local value = e.default ~= "" and e.default or e.name
    return form:format(name, i, plain(value))
  end)
end

return M
