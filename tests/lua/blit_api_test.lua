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

test("blit.json: values as JSON, and back", function()
  assert_eq(blit.json.encode({ 1, "two", true, { x = 0.5 } }), '[1,"two",true,{"x":0.5}]')
  assert_eq(blit.json.encode("a\"b\n"), [["a\"b\n"]])
  assert_eq(blit.json.encode(nil), "null")
  local v = blit.json.decode('{"a": [1, 2.5, "x"], "id": 9007199254740993, "no": null}')
  assert_eq(table.concat(v.a, " "), "1 2.5 x")
  assert_eq(tostring(v.id), "9007199254740993")
  assert_nil(v.no)
end)

test("blit.json: empty lists and nulls", function()
  assert_eq(blit.json.encode({}), "{}")
  assert_eq(blit.json.encode(blit.json.array()), "[]")
  assert_eq(blit.json.encode(blit.json.array({ 1 })), "[1]")
  assert_eq(blit.json.encode(blit.json.decode("[[], {}]")), "[[],{}]")
  assert_eq(blit.json.encode({ parent = blit.json.null }), '{"parent":null}')
  assert_eq(blit.json.encode(blit.json.decode("[1, null, 3]", true)), "[1,null,3]")
  assert_true(blit.json.decode("[null]", true)[1] == blit.json.null)
end)

test("blit.json: what is no JSON, and what JSON cannot say", function()
  local v, why = blit.json.decode('{"a": 1,\n oops}')
  assert_nil(v)
  assert_match(why, "not JSON: line 2")
  local loop = {}
  loop.self = loop
  for _, bad in ipairs({ { print }, { 1, 2, name = "x" }, { [1] = 1, [3] = 3 }, 0 / 0, 1 / 0, loop }) do
    v, why = blit.json.encode(bad)
    assert_nil(v)
    assert_match(why, "^JSON cannot say it")
  end
end)

test("blit.clipboard: set and read", function()
  blit.clipboard.set("copied\0whole")
  assert_eq(blit.clipboard.get(), "copied\0whole")
  assert_eq(blit.clipboard_history()[1], "copied\0whole")
end)
