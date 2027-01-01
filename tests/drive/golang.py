"""Go's tests in the Tests tab: listed, run, a failure and a panic at their
lines, asked for alone, debugged. By a stand-in for go that says what Go 1.27
said for the same files, and by the real one where it is installed.
"""

import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import debug  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"

GO_TEST = """package geo

import (
	"testing"
)

func TestAdds(t *testing.T) { t.Log("a note") }

func TestFails(t *testing.T) {
	t.Errorf("got %d,\\nwant %d", 2, 3)
}

func TestSkips(t *testing.T) { t.Skip("no network") }

func TestSub(t *testing.T) {
	t.Run("one two", func(t *testing.T) { t.Fatal("inner") })
	t.Run("fine", func(t *testing.T) {})
}
"""

BAD_TEST = """package bad

import "testing"

func TestBoom(t *testing.T) {
	var p *int
	*p = 1
}
"""

GO = r"""#!/bin/sh
printf '%s\n' "$*" >> "$FAKE_LOG"
geo() {
    printf '=== RUN   TestAdds\n    geo_test.go:7: a note\n--- PASS: TestAdds (0.00s)\n'
    [ -n "$1" ] && { printf 'PASS\nok  \texample.com/shapes/geo\t0.002s\n'; exit 0; }
    printf '=== RUN   TestFails\n    geo_test.go:10: got 2,\n        want 3\n--- FAIL: TestFails (0.00s)\n'
    printf '=== RUN   TestSkips\n    geo_test.go:13: no network\n--- SKIP: TestSkips (0.00s)\n'
    printf '=== RUN   TestSub\n=== RUN   TestSub/one_two\n    geo_test.go:16: inner\n=== RUN   TestSub/fine\n--- FAIL: TestSub (0.00s)\n    --- FAIL: TestSub/one_two (0.00s)\n    --- PASS: TestSub/fine (0.00s)\n'
    printf 'FAIL\nFAIL\texample.com/shapes/geo\t0.002s\n'
}
case "$1 $2 $3" in
    "env GOCACHE "*) echo "$HOME/go-build" ;;
    "list -f "*) printf 'blit-package example.com/shapes/bad %s/bad\nblit-package example.com/shapes/geo %s/geo\n' "$PWD" "$PWD" ;;
    "test -vet=off -list"*)
        printf 'TestBoom\nok  \texample.com/shapes/bad\t0.002s\nTestAdds\nTestFails\nTestSkips\nTestSub\nok  \texample.com/shapes/geo\t0.002s\n' ;;
    "test -v -count=1")
        case "$*" in *TestAdds*) geo alone ;; esac
        printf '=== RUN   TestBoom\n--- FAIL: TestBoom (0.00s)\npanic: runtime error: invalid memory address or nil pointer dereference [recovered, repanicked]\n[signal SIGSEGV: segmentation violation code=0x1 addr=0x0 pc=0x543902]\n\ngoroutine 18 [running]:\n'
        printf 'testing.tRunner.func1.2({0x6b8f20, 0x6f1050})\n\t/usr/local/go/src/testing/testing.go:2125 +0x232\nexample.com/shapes/bad.TestBoom(0x14e99bee2248?)\n\t%s/bad/bad_test.go:7 +0x2\nFAIL\texample.com/shapes/bad\t0.004s\n' "$PWD"
        geo
        echo FAIL
        exit 1 ;;
esac
"""


def module(t):
    t.init(INIT)
    t.write("go/go.mod", "module example.com/shapes\n\ngo 1.24\n")
    t.write("go/geo/geo_test.go", GO_TEST)
    t.write("go/bad/bad_test.go", BAD_TEST)
    return t.path("go")


def lines(t, script, P):
    return t.once("workdir:%s;buildsettle;frame;%s" % (P, script), P + "/geo/geo_test.go", size="1400x900")


def last(out):
    out = [l for l in out if not l.startswith("blit: ")]
    return out[-1] if out else ""


def tab(t, P, placed=True):
    """What the tab shows of them, whichever go ran them (placed: it knows where a test said something)."""
    t.check("each package's tests, how each went, and the marks where they are written", last(lines(t, "command:Run the tests;testdump", P)),
            "example.com/shapes/bad: xTestBoom | example.com/shapes/geo: +TestAdds xTestFails -TestSkips xTestSub | here: 7+ 9x 13. 15x")
    got = last(lines(t, "command:Run the tests;testdump;buildproblemsdump", P))
    said = last(lines(t, "command:Run the tests;testdump:said", P))
    t.check("what the failed ones said", [w for w in ("xTestFails (got 2, want 3)", "xTestSub (one_two: inner)") if w not in said], [])
    for what in ("geo/geo_test.go:10 got 2, want 3 (TestFails)", "geo/geo_test.go:16 inner (TestSub/one_two)")[: 2 if placed else 0] + ("bad/bad_test.go:7 panic: runtime error: invalid memory address or nil pointer dereference (TestBoom)",):
        t.check("a problem at its line: " + what, what in got, True)
    got = last(lines(t, "testdump;vim:7G;command:Run the test at the cursor;testdump", P))
    t.check("the one at the cursor", got, "example.com/shapes/bad: .TestBoom | example.com/shapes/geo: +TestAdds .TestFails .TestSkips .TestSub | here: 7+ 9. 13. 15.")


def test_a_files_tests_and_a_suites(t):
    P = module(t)
    t.write("bin/go", GO, 0o755)
    t.env.update({"PATH": t.path("bin") + ":" + os.environ["PATH"], "FAKE_LOG": t.path("go.txt")})
    def asked():
        with open(t.path("go.txt")) as f:
            return f.read().splitlines()[-1]
    lines(t, "testdump;command:Run the tests in this file;testdump", P)
    t.check("the file's", asked(), "test -v -count=1 -run ^(TestAdds|TestFails|TestSkips|TestSub)$ example.com/shapes/geo")
    got = lines(t, "testdump;vim:7G;command:Run the tests in this class", P)
    t.check("Go has no classes", [l for l in got if l.startswith("blit: ")][-1:], ["blit: No test class around the cursor"])
    t.write("go/geo/geo_test.go", "package geo\n\ntype ShapeSuite struct{ suite.Suite }\n\nfunc (s *ShapeSuite) TestArea() {\n\ts.Equal(4, 2*2)\n}\n\nfunc TestSub(t *testing.T) {\n\tsuite.Run(t, new(ShapeSuite))\n}\n")
    lines(t, "testdump;vim:6G;command:Run the tests in this class;testdump", P)
    t.check("a testify suite: the test that runs it", asked(), "test -v -count=1 -run ^(TestSub)$ example.com/shapes/geo")


def test_the_tests_tab(t):
    P = module(t)
    t.write("bin/go", GO, 0o755)
    t.env.update({"PATH": t.path("bin") + ":" + os.environ["PATH"], "FAKE_LOG": t.path("go.txt")})
    tab(t, P)
    with open(t.path("go.txt")) as f:
        t.check("asked for alone", f.read().splitlines()[-1], "test -v -count=1 -run ^(TestAdds)$ example.com/shapes/geo")


def test_modules_in_modules(t):
    # A module in another's folder is not in its list: listed by itself,
    # unless a go.work takes it in.
    P = module(t)
    t.write("bin/go", GO, 0o755)
    t.env.update({"PATH": t.path("bin") + ":" + os.environ["PATH"], "FAKE_LOG": t.path("go.txt")})
    t.write("go/tools/go.mod", "module example.com/tools\n\ngo 1.24\n")
    last(lines(t, "command:Run the tests;testdump", P))
    with open(t.path("go.txt")) as f:
        t.check("each listed", sum(l.startswith("test -vet=off -list") for l in f.read().splitlines()), 2)
    os.remove(t.path("go.txt"))
    t.write("go/go.work", "go 1.24\n\nuse (\n\t.\n\t./tools\n)\n")
    last(lines(t, "command:Run the tests;testdump", P))
    with open(t.path("go.txt")) as f:
        t.check("a workspace's: once", sum(l.startswith("test -vet=off -list") for l in f.read().splitlines()), 1)


def test_no_go(t):
    P = module(t)
    bare = t.path("bare")
    os.system('. "%s/without.sh" && without "%s" go' % (t.here, bare))
    sh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    t.env.update({"PATH": bare, "SHELL": sh})
    got = " ".join(lines(t, "command:Run the tests;testdump", P))
    t.check("go is not installed: said", "go is not installed" in got, True)


def test_a_real_module(t):
    if not shutil.which("go"):
        t.skip("no go")
    P = module(t)
    t.env.update({"GOFLAGS": "-mod=mod", "GOTOOLCHAIN": "local", "GOPROXY": "off"})
    # (Arch's gccgo has no debug information of its own library: "???:1: got 2".)
    tab(t, P, "???:1:" not in subprocess.run(["go", "test", "-v", "./geo"], cwd=P, env={**os.environ, **t.env}, capture_output=True, text=True).stdout)
    if sys.platform != "darwin" and debug.has_debugger():  # (a Mac's debugger runs only in the debugger's own suites)
        t.write("go/geo/geo_test.go", GO_TEST.replace('t.Errorf("got', 'got := 2\n\tt.Errorf("got').replace("2, 3)", "got, 3)"))
        out = lines(t, "testdump;break:11;vim:9G;command:Debug the test at the cursor;debugwait:stopped;debugdump", P)
        t.check("a test debugged: stopped in it", "TestFails@11" in last(out), True)
