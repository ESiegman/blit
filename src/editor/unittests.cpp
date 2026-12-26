#include "unittests.hpp"

#include "strutil.hpp"

namespace blit {

constexpr std::string_view kUnittestModule = R"PY("""blit's: unittest's tests listed and run for blit's Tests tab, where pytest is not installed."""
import importlib
import os
import random
import re
import sys
import time
import traceback
import unittest
from xml.sax.saxutils import escape, quoteattr

_SKIP = {"node_modules", "__pycache__", "site-packages", "build", "dist", "venv"}


def _files():
    out = []
    for top, dirs, files in os.walk("."):
        dirs[:] = sorted(d for d in dirs if not d.startswith(".") and d not in _SKIP and not os.path.exists(os.path.join(top, d, "pyvenv.cfg")))
        for f in sorted(files):
            path = os.path.relpath(os.path.join(top, f), ".").replace(os.sep, "/")
            if not f.endswith(".py"):
                continue
            if f.startswith("test_") or f.endswith("_test.py"):
                out.append(path)
            elif f.startswith("test"):  # (unittest's own pattern takes testbench.py too: only one that uses unittest)
                try:
                    with open(path, "rb") as r:
                        if b"unittest" in r.read():
                            out.append(path)
                except OSError:
                    pass
    return out


def _why(err):
    lines = "".join(traceback.format_exception_only(type(err), err)).strip().split("\n")
    return lines[-1] if isinstance(err, SyntaxError) else lines[0]


def _tb(err):  # (from the file imported on: not how it was imported)
    tb = err.__traceback__
    while tb is not None and (tb.tb_frame.f_code.co_filename.startswith("<frozen ") or tb.tb_frame.f_globals.get("__name__") in (__name__, "importlib")):
        tb = tb.tb_next
    return tb


def _flat(suite):
    for t in suite:
        if isinstance(t, unittest.BaseTestSuite):
            for one in _flat(t):
                yield one
        else:
            yield t


def _load(path):
    """The tests of a file as (node id, test), and why it could not be imported."""
    top = os.path.dirname(os.path.abspath(path))
    names = [os.path.basename(path)[:-3]]
    while os.path.isfile(os.path.join(top, "__init__.py")) and os.path.dirname(top) != top:
        names.insert(0, os.path.basename(top))
        top = os.path.dirname(top)
    name = ".".join(names)
    if top not in sys.path:
        sys.path.insert(0, top)
    try:
        had = sys.modules.get(name)
        if had is not None and os.path.abspath(getattr(had, "__file__", None) or "") != os.path.abspath(path):
            del sys.modules[name]  # (another folder's file of the same name)
        module = importlib.import_module(name)
        tests = list(_flat(unittest.defaultTestLoader.loadTestsFromModule(module)))
    except unittest.SkipTest:
        return [], None
    except KeyboardInterrupt:
        raise
    except BaseException as e:  # (a script that ends as it is imported, too)
        return [], e
    out = []
    for t in tests:
        if type(t).__name__ == "_FailedTest":  # (its load_tests failed)
            return [], getattr(t, "_exception", None) or ImportError("load_tests failed")
        at = module
        for part in type(t).__qualname__.split("."):
            at = getattr(at, part, None)
        if at is type(t):
            out.append((path + "::" + type(t).__qualname__.replace(".", "::") + "::" + t._testMethodName, t))
        else:  # (one load_tests made: run with all of them, by no name of its own)
            out.append((None, t))
    return out, None


def _line(s):
    return " ".join(str(s).replace("\x1b", " ").replace("\x07", " ").split())[:500]


def _list(out):
    for path in _files():
        tests, err = _load(path)
        if err is not None:
            out.write("blit-wrong\t%s\t%s\n" % (path, _line(_why(err))))
        for i, _ in tests:
            if i:
                out.write("blit-test\t%s\n" % i)


def _seed():
    s = int(os.environ.get("BLIT_TEST_SEED") or 0)
    if s:
        random.seed(s)
        numpy = sys.modules.get("numpy")
        if numpy is not None and hasattr(numpy, "random"):
            numpy.random.seed(s)


class _Result(unittest.TextTestResult):
    ids = {}  # (id(test): its node id)

    def __init__(self, *a, **k):
        super().__init__(*a, **k)
        self.done = {}  # (node id: outcome, message, text, seconds)
        self.around = []  # (what a class or a module set up or cleared away: its name, outcome, message, text)
        self.began = time.time()

    def startTest(self, test):
        self.began = time.time()
        _seed()
        super().startTest(test)

    def _put(self, test, outcome, err=None, text="", message=""):
        if err is not None:
            message = _why(err[1])
        i = self.ids.get(id(test))
        if i is None:
            if not isinstance(test, unittest.TestCase):  # ("setUpClass (test_a.TestB)")
                m = re.match(r"\w+ \((.*)\)$", str(test))
                self.around.append((m.group(1) if m else "", outcome, message, text))
            return
        if self.done.get(i, ("",))[0] == "failed":  # (a subtest failed before)
            return
        path, line = "", 0
        if err is not None:
            own = os.path.abspath(i[:i.index("::")])
            for f, n in traceback.walk_tb(err[2]):
                if os.path.abspath(f.f_code.co_filename) == own:
                    path, line = own, n
        self.done[i] = (outcome, message, text, time.time() - self.began, path, line)

    def stopTest(self, test):
        super().stopTest(test)
        i = self.ids.get(id(test))
        if i in self.done:
            _say(i, self.done[i])

    def addSuccess(self, test):
        super().addSuccess(test)
        self._put(test, "passed")

    def addFailure(self, test, err):
        super().addFailure(test, err)
        self._put(test, "failed", err, self.failures[-1][1])

    def addError(self, test, err):
        super().addError(test, err)
        self._put(test, "failed", err, self.errors[-1][1])

    def addSkip(self, test, reason):
        super().addSkip(test, reason)
        self._put(test, "skipped", message=reason)

    def addExpectedFailure(self, test, err):
        super().addExpectedFailure(test, err)
        self._put(test, "passed")

    def addUnexpectedSuccess(self, test):
        super().addUnexpectedSuccess(test)
        self._put(test, "failed", message="Unexpected success")

    def addSubTest(self, test, subtest, err):
        super().addSubTest(test, subtest, err)
        if err is not None:
            failed = self.failures if issubclass(err[0], test.failureException) else self.errors
            self._put(test, "failed", err, str(subtest) + "\n" + (failed[-1][1] if failed else ""))


def _say(i, d):
    try:
        sys.__stdout__.write("\x1b]1337;blit-test;%s\t%s\t%s\t%d\t%.3f\t%s\x07" % (d[0], i, d[4], d[5], d[3], _line(d[1])))
        sys.__stdout__.flush()
    except Exception:
        pass


def _xml(s):
    return re.sub("[^\t\n\r\x20-\ud7ff\ue000-\ufffd\U00010000-\U0010ffff]", "?", str(s))


def _report(path, result, wrong):
    out = ['<?xml version="1.0" encoding="utf-8"?>\n<testsuites><testsuite name="unittest">']
    for f, e in wrong:
        text = "".join(traceback.format_exception(type(e), e, _tb(e)))
        out.append('<testcase classname="" name=%s time="0"><error message=%s>%s</error></testcase>' % (quoteattr(f[:-3].replace("/", ".")), quoteattr(_xml(_why(e))), escape(_xml(text))))
    for i, d in result.done.items():
        f, rest = i.split("::", 1)
        names = rest.split("::")
        head = "<testcase classname=%s name=%s time=\"%.3f\"" % (quoteattr(".".join([f[:-3].replace("/", ".")] + names[:-1])), quoteattr(names[-1]), d[3])
        if d[0] == "failed":
            out.append("%s><failure message=%s>%s</failure></testcase>" % (head, quoteattr(_xml(d[1])), escape(_xml(d[2]))))
        elif d[0] == "skipped":
            out.append("%s><skipped message=%s/></testcase>" % (head, quoteattr(_xml(d[1]))))
        else:
            out.append(head + "/>")
    out.append("</testsuite></testsuites>\n")
    with open(path, "w", encoding="utf-8") as w:
        w.write("\n".join(out))


def _run(args):
    named = [a for a in args if ".py" in a and not a.startswith("-")]
    report = next((a[11:] for a in args if a.startswith("--junitxml=")), "")
    files = _files()
    if named:
        files = list(dict.fromkeys(a.split("::")[0] for a in named))
    suite, wrong = unittest.TestSuite(), []
    where = {}  # (node id: the names a class's or a module's setting up goes by)
    for path in files:
        tests, err = _load(path)
        if err is not None:
            wrong.append((path, err))
            traceback.print_exception(type(err), err, _tb(err))
        for i, t in tests:
            if named and not (i and any(i == a or i.startswith(a + "::") for a in named)):
                continue
            suite.addTest(t)
            if i:
                _Result.ids[id(t)] = i
                where[i] = (type(t).__module__, type(t).__module__ + "." + type(t).__qualname__)
    result = unittest.TextTestRunner(verbosity=2, resultclass=_Result, failfast="-x" in args).run(suite)
    for name, outcome, message, text in result.around:
        its = [i for i, names in where.items() if name in names]
        # (Set up: none of its tests ran. Cleared away: its last one has it, as pytest's has.)
        for i in [i for i in its if i not in result.done] or (its[-1:] if outcome == "failed" else []):
            result.done[i] = (outcome, message, text, 0, "", 0)
            _say(i, result.done[i])
    if report:
        _report(report, result, wrong)
    return 0 if result.wasSuccessful() and not wrong else 1


def _main():
    for p in (os.path.abspath("src"), os.getcwd()):
        if os.path.isdir(p) and p not in sys.path:
            sys.path.append(p) if p.endswith("src") else sys.path.insert(0, p)
    if "--list" not in sys.argv:
        return _run(sys.argv[1:])
    out, sys.stdout = sys.stdout, sys.stderr  # (what a file prints as it is imported is no test)
    _list(out)
    out.flush()
    return 0


if __name__ == "__main__":
    sys.exit(_main())
)PY";

bool pytest_missing(std::string_view said) {
    return said.contains("No module named pytest") || said.contains("No module named 'pytest'") || said.contains("pytest: command not found") || said.contains("pytest: not found");
}

std::vector<TestCase> parse_unittest_list(std::string_view text, std::vector<std::string>* wrong) {
    std::string ids;
    for (const std::string_view line : str_split(text, '\n')) {
        const std::string_view l = str_trim(line);
        if (l.starts_with("blit-test\t")) {
            ids += std::string(l.substr(10)) + "\n";
        } else if (l.starts_with("blit-wrong\t")) {
            const std::string_view of = l.substr(11);
            const size_t tab = of.find('\t');
            wrong->push_back(std::string(of.substr(0, tab)) + (tab == std::string_view::npos ? std::string() : ": " + std::string(of.substr(tab + 1))));
        }
    }
    return parse_pytest_collect(ids);
}

}  // namespace blit
