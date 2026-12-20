-- The test runner's own API (blit --lua-test, src/app/appheadless.cpp).

test("assert_eq compares tables by what is in them", function()
  assert_eq({1, 2, {a = "x"}}, {1, 2, {a = "x"}})
  assert_ne({1, 2}, {1, 2, 3})
end)

test("assert_error gives the error, and checks its words", function()
  local err = assert_error(function() error("out of range") end, "range")
  assert_match(err, "out of range")
  assert_error(function() assert_eq(1, 2) end, "expected 2, got 1")
end)

test("assert_near, assert_true, assert_false, assert_nil", function()
  assert_near(0.1 + 0.2, 0.3, 1e-12)
  assert_true(1 < 2)
  assert_false(nil)
  assert_nil(({}).missing)
end)

describe("describe", function()
  local log = {}
  before_each(function() log[#log + 1] = "before" end)
  after_each(function() log[#log + 1] = "after" end)

  it("runs before_each first", function()
    assert_eq(log[#log], "before")
  end)

  it("and after_each after each test", function()
    assert_eq(log, {"before", "after", "before"})
  end)

  describe("nested", function()
    it("keeps the outer before_each", function()
      assert_eq(log[#log], "before")
    end)
  end)
end)

test("skip says why and fails nothing", function()
  skip("an example of a skipped test")
  error("not reached")
end)

-- Each file has its own globals: this one does not see another file's.
leaked_from_runner_test = true
