-- The modules a hardware source declares, with their parameters and ports:
-- parse.verilog(text) for Verilog and SystemVerilog, parse.vhdl(text) for
-- VHDL's entities. Text in, tables out, nothing of blit's, so the tests
-- call them alone:
--   { { name =, line =, lines =, params = { { name =, default = } },
--       ports = { { name =, dir = "in"|"out"|"inout"|"interface", type = } } } }
local M = {}

-- The same text with comments and strings blanked, its line breaks kept, so
-- that places in it are places in the source.
local function blanked(text, line_comment, block)
  local out, i, n = {}, 1, #text
  local function blank(from, to)
    out[#out + 1] = text:sub(from, to):gsub("[^\n]", " ")
  end
  while i <= n do
    local c, two = text:sub(i, i), text:sub(i, i + 1)
    if two == line_comment then
      local stop = text:find("\n", i, true) or n + 1
      blank(i, stop - 1)
      i = stop
    elseif block and two == "/*" then
      local _, stop = text:find("*/", i + 2, true)
      blank(i, stop or n)
      i = (stop or n) + 1
    elseif c == '"' then
      local j = i + 1
      while j <= n and text:sub(j, j) ~= '"' and text:sub(j, j) ~= "\n" do
        j = j + (block and text:sub(j, j) == "\\" and 2 or 1)
      end
      blank(i, math.min(j, n))
      i = j + 1
    else
      local stop = text:find('[%-/"]', i + 1) or n + 1
      out[#out + 1] = text:sub(i, stop - 1)
      i = stop
    end
  end
  return table.concat(out)
end

local function trim(s) return (s:gsub("%s+", " "):match("^%s*(.-)%s*$")) end

local function lines_in(s)
  local _, n = s:gsub("\n", "")
  return n
end

-- What is between the bracket at `at` and its partner, and where that ends.
local function inside(text, at)
  local depth = 0
  for i, c in text:gmatch("()([%(%)])", at) do
    depth = depth + (c == "(" and 1 or -1)
    if depth == 0 then return text:sub(at + 1, i - 1), i end
  end
end

-- A list's parts at `sep`, those inside brackets of any kind left whole.
local function parts(s, sep)
  local out, depth, from = {}, 0, 1
  for i = 1, #s do
    local c = s:sub(i, i)
    if c:find("[%(%[{]") then depth = depth + 1
    elseif c:find("[%)%]}]") then depth = depth - 1
    elseif c == sep and depth == 0 then
      out[#out + 1] = trim(s:sub(from, i - 1))
      from = i + 1
    end
  end
  local last = trim(s:sub(from))
  if last ~= "" then out[#out + 1] = last end
  return out
end

-- ---------------------------------------------------------------- Verilog

local kDirs = { input = "in", output = "out", inout = "inout", ref = "inout" }

-- One declaration's words: "input wire [7:0] d [3:0] = 0" -> direction, type, name.
local function port_words(s)
  s = s:gsub("%(%*.-%*%)", "")          -- an attribute
  s = trim((s:gsub("=.*$", "")))
  while s:find("%]$") do                 -- an unpacked size after the name
    local cut = s:gsub("%s*%b[]$", "")
    if cut == s then break end
    s = cut
  end
  local before, name = s:match("^(.-)([%a_\\][^%s%[%]]*)$")
  if not name then return end
  local first, rest = before:match("^%s*(%a+)(.*)$")
  local dir = first and kDirs[first]
  return dir, trim(dir and rest or before), name
end

function M.verilog(text)
  local code = blanked(text, "//", true)
  local mods, at = {}, 1
  while true do
    local from, stop, word, name = code:find("%f[%w_](%l+)%s+([%a_][%w_$]*)", at)
    if not from then break end
    at = from + #word
    if word == "module" or word == "macromodule" then
      if name == "automatic" or name == "static" then
        _, stop, name = code:find("^%s+([%a_][%w_$]*)", stop + 1)
      end
      local m = { name = name, line = lines_in(code:sub(1, from)) + 1, params = {}, ports = {} }
      local i = code:find("[#%(;]", stop + 1) or #code
      if code:sub(i, i) == "#" then
        local list, close = inside(code, code:find("(", i, true) or #code)
        local own = false  -- (a localparam, and those after it: no instance sets them)
        for _, p in ipairs(parts(list or "", ",")) do
          local names, default = p:match("^(.-)=(.*)$")
          local word1 = p:match("^%s*([%a_]+)")
          if word1 == "localparam" or word1 == "parameter" then own = word1 == "localparam" end
          if not own then m.params[#m.params + 1] = { name = trim(names or p):match("([%w_$]+)$"), default = trim(default or "") } end
        end
        i = code:find("[%(;]", (close or i) + 1) or #code
      end
      local plain = {}
      if code:sub(i, i) == "(" then
        local list, close = inside(code, i)
        local dir, kind
        for _, p in ipairs(parts(list or "", ",")) do
          local d, k, port = port_words(p)
          if port then
            if d then dir, kind = d, k
            elseif k ~= "" then dir, kind = "interface", k end  -- (bus_if.slave bus)
            if not dir then plain[port] = true end              -- (a list of names: declared below)
            m.ports[#m.ports + 1] = { name = port, dir = dir or "in", type = kind or "" }
          end
        end
        i = close or i
      end
      local _, last = code:find("%f[%w_]endmodule%f[^%w_]", i)
      m.lines = lines_in(code:sub(from, last or #code)) + 1
      if next(plain) then  -- (Verilog-1995: input [7:0] a, b; in the body)
        for d, rest in code:sub(i, last):gmatch("%f[%w_](%l+put)%f[^%w_]([^;]*);") do
          local kind
          for _, p in ipairs(parts(rest, ",")) do
            local _, k, port = port_words(p)
            if k and k ~= "" then kind = k end
            for _, have in ipairs(m.ports) do
              if have.name == port and kDirs[d] then have.dir, have.type = kDirs[d], kind or "" end
            end
          end
        end
      end
      mods[#mods + 1] = m
      at = (last or #code) + 1
    end
  end
  return mods
end

-- ---------------------------------------------------------------- VHDL

-- "a, b : in std_logic := '0'" and the like, each name on its own.
local function vhdl_names(list, each)
  for _, p in ipairs(parts(list, ";")) do
    local names, rest = p:match("^(.-):%s*(.*)$")
    if names then
      local kind, default = rest:match("^(.-)%s*:=%s*(.*)$")
      names = names:gsub("^%s*[Ss][Ii][Gg][Nn][Aa][Ll]%s+", ""):gsub("^%s*[Cc][Oo][Nn][Ss][Tt][Aa][Nn][Tt]%s+", "")
      for name in names:gmatch("[%w_]+") do each(name, kind or rest, default or "") end
    end
  end
end

function M.vhdl(text)
  local code = blanked(text, "--", false)
  local low = code:lower()
  local mods, at = {}, 1
  while true do
    local from, stop = low:find("%f[%w_]entity%s+[%w_]+%s+is%f[^%w_]", at)
    if not from then break end
    local m = { name = code:match("%s([%w_]+)", from + 6), line = lines_in(code:sub(1, from)) + 1, params = {}, ports = {} }
    local last = select(2, low:find("%f[%w_]end%f[^%w_][^;]*;", stop)) or #code
    local g = low:find("%f[%w_]generic%s*%(", stop)
    if g and g < last then
      local list = inside(code, code:find("(", g, true))
      vhdl_names(list or "", function(name, _, default) m.params[#m.params + 1] = { name = name, default = trim(default) } end)
    end
    local p = low:find("%f[%w_]port%s*%(", stop)
    if p and p < last then
      local list = inside(code, code:find("(", p, true))
      vhdl_names(list or "", function(name, kind)
        local dir, rest = kind:match("^(%a+)%s+(.*)$")
        dir = dir and dir:lower()
        if dir == "buffer" then dir = "out" end
        if dir ~= "in" and dir ~= "out" and dir ~= "inout" then dir, rest = "in", kind end
        m.ports[#m.ports + 1] = { name = name, dir = dir, type = rest }
      end)
    end
    m.lines = lines_in(code:sub(from, last)) + 1
    mods[#mods + 1] = m
    at = last + 1
  end
  return mods
end

-- A file's, by its name: nil for a file of neither language.
function M.file(path, text)
  local ext = path:match("%.([%w]+)$")
  ext = ext and ext:lower()
  if ext == "v" or ext == "sv" then return M.verilog(text), "verilog" end
  if ext == "vhd" or ext == "vhdl" then return M.vhdl(text), "vhdl" end
end

return M
