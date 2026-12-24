-- The Modules plugin: its parsers alone, then its picker, its panel and its
-- snippets as they are used, with no window:
--   blit --clean --lua-test examples/plugins/modules
local here = debug.getinfo(1, "S").source:match("^@(.*)/tests/[^/]*$") or "."
if not here:find("^/") then here = blit.workdir() .. "/" .. here end
blit.set_workdir(here .. "/tests/design")
blit.plugin.load(here)
local parse = require("modules.parse")

local function names(list)
  local out = {}
  for i, e in ipairs(list) do out[i] = e.name end
  return out
end

describe("parse.verilog", function()
  it("reads parameters and ports, with what they are", function()
    local m = parse.verilog(blit.fs.read(here .. "/tests/design/fifo.sv"))
    assert_eq(#m, 1)
    assert_eq({ m[1].name, m[1].line, m[1].lines }, { "fifo", 2, 30 })
    assert_eq(m[1].params, { { name = "WIDTH", default = "8" }, { name = "DEPTH", default = "16" } })
    assert_eq(names(m[1].ports), { "clk", "rst_n", "din", "push", "pop", "dout", "full", "empty" })
    assert_eq(m[1].ports[3], { name = "din", dir = "in", type = "logic [WIDTH-1:0]" })
    assert_eq(m[1].ports[5], { name = "pop", dir = "in", type = "logic" })
    assert_eq(m[1].ports[8].dir, "out")
  end)

  it("reads Verilog-1995's ports, and the module after", function()
    local m = parse.verilog(blit.fs.read(here .. "/tests/design/blinky.v"))
    assert_eq(names(m), { "blinky", "top" })
    assert_eq(m[1].ports, { { name = "clk", dir = "in", type = "" }, { name = "led", dir = "out", type = "[3:0]" } })
    assert_eq(m[2].line, 11)
  end)

  it("takes interfaces, sizes after the name, attributes, strings and what is cut short", function()
    local m = parse.verilog('package p; endpackage\nmodule automatic a import p::*; #(parameter type T = logic, S = "),(") (bus_if.slave bus, (* keep *) input wire [3:0] d [0:7], ref int r);')
    assert_eq(m[1].name, "a")
    assert_eq(names(m[1].params), {})  -- (an import before the parameters: none are read)
    m = parse.verilog('module b #(parameter type T = logic, S = "),(") (bus_if.slave bus, (* keep *) input wire [3:0] d [0:7], inout z = 1);')
    assert_eq(names(m[1].params), { "T", "S" })
    assert_eq(m[1].ports, { { name = "bus", dir = "interface", type = "bus_if.slave" }, { name = "d", dir = "in", type = "wire [3:0]" }, { name = "z", dir = "inout", type = "" } })
    assert_eq(#parse.verilog("module c (input a"), 1)
    assert_eq(parse.verilog(""), {})
    assert_eq(parse.verilog('initial $display("module x (input y);");'), {})
  end)
end)

describe("parse.vhdl", function()
  it("reads generics and ports", function()
    local m = parse.vhdl(blit.fs.read(here .. "/tests/design/uart_tx.vhd"))
    assert_eq(#m, 1)
    assert_eq({ m[1].name, m[1].line, m[1].lines }, { "uart_tx", 5, 13 })
    assert_eq(m[1].params, { { name = "CLOCK_HZ", default = "50_000_000" }, { name = "BAUD", default = "115200" } })
    assert_eq(names(m[1].ports), { "clk", "rst", "data", "valid", "ready", "tx" })
    assert_eq(m[1].ports[3], { name = "data", dir = "in", type = "std_logic_vector(7 downto 0)" })
    assert_eq(m[1].ports[6].dir, "out")
  end)

  it("takes upper case, one with neither, and what is cut short", function()
    local m = parse.vhdl("ENTITY tb IS\nEND tb;\nEntity E2 Is Port (A : Buffer bit; B : bit); End;")
    assert_eq(names(m), { "tb", "E2" })
    assert_eq(m[1].ports, {})
    assert_eq(m[2].ports, { { name = "A", dir = "out", type = "bit" }, { name = "B", dir = "in", type = "bit" } })
    assert_eq(#parse.vhdl("entity x is port (a : in bit"), 1)
  end)
end)

describe("the picker", function()
  after_each(function() if ui.picker() then ui.cancel() end end)

  it("offers the modules, and shows the source of the one chosen", function()
    ui.command("Modules")
    local p = ui.picker()
    assert_eq(p.prompt, "Module")
    assert_eq(p.rows, { "blinky  blinky.v", "fifo  fifo.sv", "top  blinky.v", "uart_tx  uart_tx.vhd" })
    assert_eq(p.preview, { file = here .. "/tests/design/blinky.v", line = 3 })
    assert_eq(ui.move(4).preview, { file = here .. "/tests/design/uart_tx.vhd", line = 5 })
  end)

  it("follows what is typed", function()
    ui.command("Modules")
    local p = ui.type("fifo")
    assert_eq(p.rows, { "fifo  fifo.sv" })
    assert_eq(p.preview.line, 2)
    assert_nil(ui.type("nothing like it").preview)
  end)
end)

describe("the panel", function()
  it("plots each module's ports, most first, then lists them", function()
    local rows = ui.panel("modules")
    assert_eq(rows[1].plot, { series = { "ports", "parameters" }, x = "module", points = 4, height = 9 })
    assert_eq({ rows[3].text, rows[3].detail }, { "1  fifo", "8 ports" })
    assert_eq({ rows[4].text, rows[4].detail }, { "2  uart_tx", "6 ports" })
    assert_eq(#rows, 6)
  end)
end)

describe("the inst snippet", function()
  it("copies a module's parameters and ports, each to be typed over", function()
    assert_eq(ui.snippet("inst", { "fifo", false, "32", false, "clk_100" }, { filetype = "systemverilog" }), [[
fifo #(
    .WIDTH(8),
    .DEPTH(32)
) u_fifo (
    .clk  (clk_100),
    .rst_n(rst_n),
    .din  (din),
    .push (push),
    .pop  (pop),
    .dout (dout),
    .full (full),
    .empty(empty)
);]])
  end)

  it("passes over the parameters of a module with none", function()
    assert_eq(ui.snippet("inst", { "top", "dut" }, { filetype = "verilog", before = "    " }), "    top dut (\n        .clk(clk),\n        .led(led)\n    );")
  end)

  it("keeps the placeholder for a module it does not know", function()
    assert_eq(ui.snippet("inst", { "pll" }, { filetype = "verilog" }), "pll u_pll (\n    .port(signal)\n);")
  end)

  it("does the same in VHDL", function()
    assert_eq(ui.snippet("inst", { "uart_tx" }, { filetype = "vhdl" }), [[
u_uart_tx : entity work.uart_tx
    generic map (
        CLOCK_HZ => 50_000_000,
        BAUD     => 115200
    )
    port map (
        clk   => clk,
        rst   => rst,
        data  => data,
        valid => valid,
        ready => ready,
        tx    => tx
    );]])
  end)
end)
