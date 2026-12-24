#include "fixturegraph.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <unordered_map>

#include "json.hpp"

namespace blit {

constexpr std::string_view kFixturePytest = R"PY("""blit's: the fixtures a run's tests use, and what each cost, for blit's Tests tab."""
import inspect
import json
import os
import time

import pytest

_seen = {}  # (a fixture's definition, by its id: itself, kept so that the id stays its own, and what is known of it)
_stack = []  # (the fixtures being set up or taken down now: the time of those inside each)
_workers = []  # (pytest-xdist's: what each wrote)
_total = [0]


def _place(func):
    try:
        code = inspect.unwrap(func).__code__
        return os.path.abspath(code.co_filename), code.co_firstlineno
    except Exception:
        return "", 0


def _entry(d):
    known = _seen.get(id(d))
    if known is None:
        # (A parametrised test's arguments are fixtures to pytest too, not to anyone else.)
        if getattr(d.func, "__name__", "") == "get_direct_param_fixture_func":
            return None
        path, line = _place(d.func)
        e = {"name": d.argname, "scope": str(d.scope), "file": path, "line": line, "in": d.baseid or "", "params": bool(d.params), "needs": [],
             "tests": 0, "where": {}, "setups": 0, "setup": 0.0, "teardown": 0.0}
        known = _seen[id(d)] = (d, e)
    return known[1]


def _key(e):
    return "%s\n%s\n%d\n%s" % (e["name"], e["file"], e["line"], e["in"])


def _need(e, other):
    if other is not None and other is not e and _key(other) not in e["needs"]:
        e["needs"].append(_key(other))


def _used(item, e):
    where = item.nodeid.split("::")[0]
    e["tests"] += 1
    e["where"][where] = e["where"].get(where, 0) + 1


def _asked(item, defs, name):
    """The fixtures of a name a test can see, the nearest last."""
    if name in defs or name == "request":
        return list(defs.get(name) or ())
    # (Not among the test's own: asked for by one that another takes the place of.)
    manager = getattr(item.session, "_fixturemanager", None)
    for node in (item, item.nodeid):  # (since pytest 8 the test, before it its id)
        try:
            return list(manager.getfixturedefs(name, node) or ())
        except Exception:
            pass
    return []


def pytest_collection_finish(session):
    _total[0] = len(session.items)
    for item in session.items:
        defs = getattr(getattr(item, "_fixtureinfo", None), "name2fixturedefs", None) or {}
        todo = [defs[n][-1] for n in getattr(item, "fixturenames", ()) if defs.get(n)]
        met = set()
        while todo:
            d = todo.pop()
            if id(d) in met:
                continue
            met.add(id(d))
            e = _entry(d)
            if e is None:
                continue
            _used(item, e)
            for arg in d.argnames:
                same = _asked(item, defs, arg)
                if arg == d.argname:  # (one that takes the place of another of its name, and asks for that one)
                    same = same[: same.index(d)] if d in same else []
                if same:
                    todo.append(same[-1])
                    _need(e, _entry(same[-1]))
        item._blit_fixtures = met


def _timed(e, what, began):
    took = time.perf_counter() - began
    e[what] += max(0.0, took - _stack.pop()[1])
    if _stack:
        _stack[-1][1] += took


@pytest.hookimpl(hookwrapper=True)
def pytest_fixture_setup(fixturedef, request):
    e = _entry(fixturedef)
    if e is None:
        yield
        return
    if _stack:  # (asked for by name as another is set up: request.getfixturevalue)
        _need(_stack[-1][0], e)
    item = getattr(request, "_pyfuncitem", None)
    met = getattr(item, "_blit_fixtures", None)
    if met is not None and id(fixturedef) not in met:
        met.add(id(fixturedef))
        _used(item, e)
    # (What takes it down is run last first: these two are around its own.)
    down = [0.0]
    fixturedef.addfinalizer(lambda: _timed(e, "teardown", down[0]) if down[0] else None)
    began = time.perf_counter()
    _stack.append([e, 0.0])
    yield
    _timed(e, "setup", began)
    e["setups"] += 1

    def going_down():
        _stack.append([e, 0.0])
        down[0] = time.perf_counter()

    fixturedef.addfinalizer(going_down)


@pytest.hookimpl(optionalhook=True)
def pytest_testnodedown(node, error):
    got = getattr(node, "workeroutput", {}).get("blit_fixtures")
    if got:
        _workers.append(json.loads(got))


def _said():
    return {"tests": _total[0], "workers": 0, "fixtures": [dict(e, key=_key(e)) for d, e in _seen.values() if e["tests"]]}


def _together(all_of_them):
    out = {"tests": 0, "workers": len(all_of_them), "fixtures": []}
    at = {}
    for w in all_of_them:
        out["tests"] = max(out["tests"], w["tests"])
        for f in w["fixtures"]:
            have = at.get(f["key"])
            if have is None:
                at[f["key"]] = f
                out["fixtures"].append(f)
                continue
            for k in ("setups", "setup", "teardown"):
                have[k] += f[k]
            have["needs"] += [n for n in f["needs"] if n not in have["needs"]]
            if f["tests"] > have["tests"]:
                have["tests"], have["where"] = f["tests"], f["where"]
    return out


@pytest.hookimpl(trylast=True)
def pytest_sessionfinish(session):
    output = getattr(session.config, "workeroutput", None)
    if output is not None:  # (a worker of pytest-xdist's: told to the one that started it)
        output["blit_fixtures"] = json.dumps(_said())
        return
    path = os.environ.get("BLIT_FIXTURES")
    if not path:
        return
    try:
        with open(path, "w") as f:
            json.dump(_together(_workers) if _workers else _said(), f)
    except Exception:
        pass
)PY";

namespace {

constexpr size_t kDrawn = 50;  // boxes on one diagram: more are too small to read

// pytest's names for what a class of unittest's or a module's setup function
// becomes: "_xunit_setup_module_fixture_test_a" is setup_module.
std::string shown_name(std::string_view name) {
    for (const std::string_view start : {"_xunit_", "_unittest_", "xunit_", "unittest_"})
        if (name.starts_with(start))
            if (const size_t at = name.find("_fixture"); at != std::string_view::npos && at > start.size()) return std::string(name.substr(start.size(), at - start.size()));
    return std::string(name);
}

// Words as a Mermaid label holds them.
std::string label(std::string_view s) {
    std::string out;
    for (const char c : s.substr(0, 60)) {
        if (c == '"') out += "#quot;";
        else if (c == '#') out += "#35;";
        else if (c == '<') out += "#lt;";
        else if (c == '>') out += "#gt;";
        else out += c;
    }
    return out + (s.size() > 60 ? "\xE2\x80\xA6" : "");
}

std::string cell(std::string_view s) {  // (in a Markdown table)
    std::string out;
    for (const char c : s) out += c == '|' ? std::string("\\|") : std::string(1, c);
    return out;
}

std::string count(u64 n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

double all_cost(const FixtureGraph& g) {
    double all = 0;
    for (const Fixture& f : g.fixtures) all += f.cost();
    return all;
}

int width(std::string_view scope) {
    static constexpr std::string_view kScopes[] = {"function", "class", "module", "package", "session"};
    const auto at = std::ranges::find(kScopes, scope);
    return at == std::end(kScopes) ? 5 : static_cast<int>(at - kScopes);
}

// What setting it up again and again cost over once ("": nothing worth
// saying, or it cannot be kept longer: what it needs is not).
std::string again(const FixtureGraph& g, const Fixture& f) {
    if (g.runner != "pytest" || f.setups < 2 || f.tests < 2 || f.params || !f.own || width(f.scope) >= 3 || !fixture_weight(g, f)) return {};
    if (std::ranges::any_of(f.needs, [&](size_t n) { return width(g.fixtures[n].scope) <= width(f.scope); })) return {};
    return "set up " + std::to_string(f.setups) + " times: shared by its tests, with a wider scope, it would cost up to " + fixture_time(f.cost() * (f.setups - 1) / f.setups) + " less";
}

}  // namespace

std::string fixture_time(double s) {
    char b[32];
    if (s >= 0.9995) std::snprintf(b, sizeof b, "%.2f s", s);
    else if (s >= 0.001) std::snprintf(b, sizeof b, "%.0f ms", s * 1000);
    else return "under 1 ms";
    return b;
}

int fixture_weight(const FixtureGraph& g, const Fixture& f) {
    const double all = all_cost(g);
    return f.cost() < 0.05 ? 0 : f.cost() * 5 >= all ? 2 : f.cost() * 20 >= all ? 1 : 0;
}

bool pytest_fixtures_read(std::string_view text, std::string_view root, FixtureGraph* g) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root()["fixtures"].is_array()) return false;
    const json::Value r = doc.root();
    *g = {};
    g->runner = "pytest";
    g->tests = static_cast<u32>(r["tests"].integer());
    g->workers = static_cast<u32>(r["workers"].integer());
    std::unordered_map<std::string, size_t> at;
    std::vector<std::vector<std::string>> needs;
    for (const json::Value v : r["fixtures"]) {
        Fixture f;
        f.name = shown_name(v["name"].str());
        f.scope = v["scope"].str();
        f.file = v["file"].str();
        f.line = static_cast<u32>(v["line"].integer());
        f.params = v["params"].boolean();
        f.tests = static_cast<u32>(v["tests"].integer());
        f.setups = static_cast<u32>(v["setups"].integer());
        f.setup = v["setup"].number(), f.teardown = v["teardown"].number();
        f.own = f.file.starts_with(std::string(root) + "/") && f.file.find("/site-packages/") == std::string::npos;
        for (const json::Value w : v["where"]) f.where.emplace_back(w.key(), static_cast<u32>(w.integer()));
        std::ranges::stable_sort(f.where, [](const auto& a, const auto& b) { return a.second > b.second; });
        needs.emplace_back();
        for (const json::Value n : v["needs"]) needs.back().emplace_back(n.str());
        g->ran = g->ran || f.setups;
        at.emplace(v["key"].str(), g->fixtures.size());
        g->fixtures.push_back(std::move(f));
    }
    for (size_t i = 0; i < needs.size(); ++i)
        for (const std::string& n : needs[i])
            if (const auto k = at.find(n); k != at.end() && k->second != i) g->fixtures[i].needs.push_back(k->second);
    return true;
}

FixtureGraph ctest_fixtures(const std::vector<TestCase>& tests) {
    FixtureGraph g;
    g.runner = "CTest";
    // (A fixture is a build folder's: two folders' of one name are two.)
    std::map<std::pair<std::string, std::string>, size_t> at;
    auto values = [](const TestCase& t, std::string_view property) {
        std::vector<std::string> out;
        for (const auto& [name, v] : t.ctest_shared)
            if (name == property) out.insert(out.end(), v.begin(), v.end());
        return out;
    };
    auto fixture = [&](const TestCase& t, const std::string& name) {
        const auto [it, fresh] = at.try_emplace({t.dir, name}, g.fixtures.size());
        if (fresh) {
            Fixture f;
            f.name = name, f.scope = "run";
            g.fixtures.push_back(std::move(f));
        }
        return it->second;
    };
    for (const TestCase& t : tests) {
        if (t.runner != TestCase::kCTest) continue;
        const std::vector<std::string> sets = values(t, "FIXTURES_SETUP"), clears = values(t, "FIXTURES_CLEANUP"), wants = values(t, "FIXTURES_REQUIRED");
        const bool ran = t.result == TestCase::kPassed || t.result == TestCase::kFailed;
        for (const std::string& s : sets) {
            const size_t f = fixture(t, s);
            for (const std::string& w : wants)
                if (const size_t n = fixture(t, w); n != f && std::ranges::find(g.fixtures[f].needs, n) == g.fixtures[f].needs.end()) g.fixtures[f].needs.push_back(n);
            if (ran) g.fixtures[f].setups = 1, g.fixtures[f].setup += t.seconds, g.ran = true;
        }
        for (const std::string& c : clears)
            if (const size_t f = fixture(t, c); ran) g.fixtures[f].teardown += t.seconds;
        if (!sets.empty() || !clears.empty()) continue;
        ++g.tests;
        // (Those it asks for, and those they need.)
        std::vector<size_t> todo, met;
        for (const std::string& w : wants) todo.push_back(fixture(t, w));
        while (!todo.empty()) {
            const size_t f = todo.back();
            todo.pop_back();
            if (std::ranges::find(met, f) != met.end()) continue;
            met.push_back(f);
            ++g.fixtures[f].tests;
            g.fixtures[f].where.emplace_back(t.name, 1);
            todo.insert(todo.end(), g.fixtures[f].needs.begin(), g.fixtures[f].needs.end());
        }
    }
    return g;
}

DiagramPage fixture_page(const std::vector<FixtureGraph>& graphs, const std::string& host) {
    DiagramPage page;
    page.title = "Fixtures";
    page.heading = "What the tests need set up first";
    std::string& md = page.details;
    md = "# What the tests need set up first\n";
    for (const FixtureGraph& g : graphs) {
        const double all = all_cost(g);
        const size_t part = page.diagrams.size();
        std::string about = count(g.fixtures.size(), "fixture") + " of " + count(g.tests, "test") + (g.workers ? " (" + std::to_string(g.workers) + " at once, each with fixtures of its own)" : "");
        about += g.ran ? ", " + fixture_time(all) + " setting them up and taking them down" : ". Run the tests to see what each costs";
        // The costly first, then those most tests use.
        std::vector<size_t> order(g.fixtures.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::ranges::stable_sort(order, [&](size_t a, size_t b) {
            const Fixture &x = g.fixtures[a], &y = g.fixtures[b];
            const int wx = fixture_weight(g, x), wy = fixture_weight(g, y);
            if ((wx || wy) && x.cost() != y.cost()) return x.cost() > y.cost();
            return x.own != y.own ? x.own : x.tests > y.tests;
        });
        std::vector<bool> drawn(g.fixtures.size());
        for (size_t k = 0; k < order.size() && k < kDrawn; ++k) drawn[order[k]] = true;
        DiagramPart d;
        d.name = g.runner;
        d.about = about + "." + (order.size() > kDrawn ? " The " + std::to_string(kDrawn) + " that cost most, or that most tests use, are drawn." : "") + (g.ran ? " Red: a fifth of that time or more. Amber: a twentieth." : "");
        d.source = "flowchart LR\n    classDef away stroke-dasharray:4 3\n    classDef bad stroke:#e5484d,stroke-width:3px\n    classDef warn stroke:#d29922,stroke-width:2px\n";
        md += "\n## " + g.runner + "\n\n" + about + ".\n\n| Fixture | Scope | Tests | Set up | Setup | Teardown | Share |\n|---|---|---:|---:|---:|---:|---:|\n";
        std::string advice;
        for (const size_t i : order) {
            const Fixture& f = g.fixtures[i];
            const int weight = fixture_weight(g, f);
            const std::string share = g.ran && all > 0 ? std::to_string(static_cast<int>(100 * f.cost() / all + 0.5)) + "%" : "";
            const std::string path = f.file.empty() ? std::string() : host + f.file;
            const std::string more = again(g, f);
            md += "| " + (path.empty() ? "`" + cell(f.name) + "`" : "[" + cell(f.name) + "](" + path + "#L" + std::to_string(f.line) + ")") + " | " + f.scope + (f.params ? ", with parameters" : "") + " | " + std::to_string(f.tests) + " | " +
                  (g.ran ? std::to_string(f.setups) : "") + " | " + (f.setups ? fixture_time(f.setup) : "") + " | " + (f.setups ? fixture_time(f.teardown) : "") + " | " + share + " |\n";
            if (!more.empty()) advice += "- **" + f.name + "** was " + more + ".\n";
            if (!drawn[i]) continue;
            const std::string id = "f" + std::to_string(i);
            d.source += "    " + id + (f.own ? "[\"" : "(\"") + label(f.name) + "<br/>" + label(f.scope) + " \xC2\xB7 " + count(f.tests, "test") + (f.setups ? "<br/>" + fixture_time(f.cost()) + (f.setups > 1 ? " in " + std::to_string(f.setups) + " setups" : "") : "") +
                        (f.own ? "\"]" : "\")") + (weight == 2 ? ":::bad" : weight == 1 ? ":::warn" : f.own ? "" : ":::away") + "\n";
            for (const size_t n : f.needs)
                if (drawn[n]) d.source += "    f" + std::to_string(n) + " --> " + id + "\n";
            std::string said = f.name + ": " + count(f.tests, "test");
            for (size_t k = 0; k < std::min<size_t>(f.where.size(), 3); ++k) said += (k ? ", " : " (") + f.where[k].first + (f.where[k].second > 1 ? " " + std::to_string(f.where[k].second) : "");
            if (!f.where.empty()) said += f.where.size() > 3 ? ", \xE2\x80\xA6)" : ")";
            if (f.setups) said += " \xC2\xB7 setup " + fixture_time(f.setup) + ", teardown " + fixture_time(f.teardown) + (share.empty() ? "" : ", " + share + " of all fixtures' time");
            if (!more.empty()) said += " \xC2\xB7 " + more;
            DiagramNode node;
            node.diagram = part, node.id = id, node.about = said, node.file = path, node.line = f.line;
            page.nodes.push_back(std::move(node));
        }
        if (!advice.empty()) md += "\n" + advice;
        page.diagrams.push_back(std::move(d));
    }
    return page;
}

}  // namespace blit
