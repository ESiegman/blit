-- blit's Lua API with no window (blit --headless): the table init.lua has.

test("blit is there, with its version", function()
  assert_eq(type(blit), "table")
  assert_match(blit.version, "^%d+%.%d+%.%d+")
  assert_match(blit.lua_version, "^Lua 5")
end)

test("blit.has says what the API has", function()
  assert_true(blit.has("notify"))
  assert_false(blit.has("no_such_function_at_all"))
end)

test("print and os.exit are lua's own", function()
  assert_eq(type(print), "function")
  assert_eq(type(os.exit), "function")
end)

test("a file's globals are its own", function()
  assert_nil(leaked_from_runner_test)
end)

test("the standard library is there", function()
  assert_eq(string.format("%05.1f", 3.14159), "003.1")
  assert_eq(table.concat({"a", "b"}, ","), "a,b")
  assert_eq(math.max(3, 9, 4), 9)
end)
