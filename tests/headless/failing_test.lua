-- A test file that fails, for tests/headless_test.py (not run by ctest's luatest).
test("passes", function() assert_eq(1 + 1, 2) end)
test("fails", function() assert_eq({1, 2}, {1, 3}, "the lists") end)
test("errors", function() local t = nil; return t.field end)
