-- Modules: the Verilog, SystemVerilog and VHDL modules of the folder worked
-- in. A sample of a plugin with a picker that previews, a plot in a panel,
-- and snippets that Lua fills in:
--
--   :Modules        a picker of the modules, the source of each beside it
--   \Dm             the panel: how many ports each has, plotted, then a list
--   inst Tab        a module's instance: type its name, and Tab puts in its
--                   parameters and ports, copied from where it is declared
local index = require("modules.index")

local function short(path)
  local dir = blit.workdir() .. "/"
  return path:sub(1, #dir) == dir and path:sub(#dir + 1) or path
end

local function go_to(m)
  blit.open(m.file)
  blit.set_cursor(m.line, 1)
end

-- ---------------------------------------------------------------- the picker

local function pick()
  local mods = index.all()
  if #mods == 0 then return blit.notify("No modules under " .. blit.workdir(), "warn") end
  blit.ui.select(mods, {
    prompt = "Module",
    format = function(m) return m.name .. "  " .. short(m.file) end,
    preview = function(m) return { file = m.file, line = m.line } end,
  }, function(m) if m then go_to(m) end end)
end

blit.command("Modules", pick, { desc = "go to a module, its source shown", title = "Go to a module" })

-- ---------------------------------------------------------------- the panel

local function rows()
  local mods = {}
  for _, m in ipairs(index.all()) do mods[#mods + 1] = m end
  if #mods == 0 then return {} end
  table.sort(mods, function(a, b)
    if #a.ports ~= #b.ports then return #a.ports > #b.ports end
    return a.name < b.name
  end)
  local ports, params = {}, {}
  for i, m in ipairs(mods) do ports[i], params[i] = #m.ports, #m.params end
  local out = {
    -- (What blit.plot takes: Enter on it opens the same plot in a tab.)
    { height = 9, plot = {
        { "ports", blit.buffer.new("u16", ports) }, { "parameters", blit.buffer.new("u16", params) },
        x = { start = 1, step = 1, name = "module" }, title = "Ports and parameters" } },
    { text = "Modules", heading = true },
  }
  for i, m in ipairs(mods) do
    out[#out + 1] = { text = i .. "  " .. m.name, detail = #m.ports .. (#m.ports == 1 and " port" or " ports"), icon = "chip", module = m }
  end
  return out
end

blit.panel.add("modules", {
  title = "Modules", icon = "chip", empty = "No modules in this folder", render = rows,
  open = function(row)
    if row.plot then blit.plot(row.plot) else go_to(row.module) end
  end,
  keys = { { "r", function() index.forget() blit.panel.refresh("modules") end, "read again" } },
})
blit.menu.add("Dm", "the project's modules", function() blit.panel.toggle("modules") end)

-- ---------------------------------------------------------------- the snippets

-- What goes in at a stop once the module's name has been typed at `of`.
local function copied(of, what, lang, indent, head, tail)
  return function(c)
    local m = index.named(c.stops[of])
    if not m then return what == "params" and "" or nil end  -- (not one of ours: the placeholder stays)
    if #m[what] == 0 then return "" end
    return head .. index.connect(m[what], lang, indent, c.plain) .. tail
  end
end

local function first_name() return (index.all()[1] or { name = "module" }).name end

-- fifo #(.DEPTH(16)) u_fifo (.clk(clk), ...);
blit.snippet("inst", function(c)
  return "${1:" .. c.plain(first_name()) .. "} $2${3:u_module} (\n\t${4:.port(signal)}\n);"
end, { lang = { "verilog", "systemverilog" }, desc = "an instance of a module, its ports copied from it", fill = {
  [2] = copied(1, "params", "verilog", "\t", "#(\n\t", "\n) "),
  [3] = function(c) return "u_" .. c.plain(c.stops[1]) end,
  [4] = copied(1, "ports", "verilog", "", "", ""),
} })

-- u_fifo : entity work.fifo generic map (...) port map (...);
blit.snippet("inst", function(c)
  return "${2:u_entity} : entity work.${1:" .. c.plain(first_name()) .. "}$3\n\tport map (\n\t\t${4:port => signal}\n\t);"
end, { lang = "vhdl", desc = "an instance of an entity, its ports copied from it", fill = {
  [2] = function(c) return "u_" .. c.plain(c.stops[1]) end,
  [3] = copied(1, "params", "vhdl", "\t\t", "\n\tgeneric map (\n\t\t", "\n\t)"),
  [4] = copied(1, "ports", "vhdl", "", "", ""),
} })

blit.on("BufWritePost", {}, function(e)
  if index.saved(e.file) then blit.panel.refresh("modules") end
end)
