// What a script keeps between runs (src/editor/scriptstore.hpp): values and
// tables still there when it is opened again, each script's apart, the one
// cap over both, transactions in two halves, and all of it let go.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "scratch.hpp"
#include "scriptstore.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "true" : "false", "true"); }

static std::string said(ScriptStore::End e, const std::string& why) {
    return e == ScriptStore::End::kDone ? "done" : e == ScriptStore::End::kFull ? "full" : e == ScriptStore::End::kStopped ? "stopped" : why;
}
static std::string sql(ScriptStore& s, const std::string& text) {
    StateGuest g;
    g.sql = text;
    std::string why, out;
    g.row = [&](const StateRow& r) { return out += std::to_string(r[0].integer()) + " ", true; };
    const auto e = s.ask(g, &why);
    return out + said(e, why);
}
static std::string put(ScriptStore& s, const char* key, const std::string& bytes) {
    std::string why;
    const auto e = s.set(key, bytes, &why);
    return said(e, why);
}

int main() {
    check("init.lua's file", script_store_name(""), "init.db");
    check("a plugin's", script_store_name("demo"), "plugins/demo.db");
    check("one whose name has a / and a %", script_store_name("a/b%"), "plugins/a%2Fb%25.db");

    std::string name = scratch_name("blit-scriptstore-XXXXXX");
    if (!mkdtemp(name.data())) return std::perror("mkdtemp"), 1;
    const std::string dir = name, path = dir + "/lua/plugins/demo.db";
    std::string why, note;
    {
        const auto s = ScriptStore::open(path, 1 << 20, &why, &note);
        if (!s) return std::printf("FAIL: open: %s\n", why.c_str()), 1;
        check("nothing said of a new one", note, "");
        check("no such key", !s->get("a"));
        check("set", put(*s, "b", std::string("x\0y", 3)), "done");
        check("set again", put(*s, "b", std::string("\0z", 2)), "done");
        check("another", put(*s, "a", ""), "done");
        check("a table of its own", sql(*s, "CREATE TABLE t(n); INSERT INTO t VALUES (3)"), "done");
        check("the values' own table is not its to change", sql(*s, "DELETE FROM blit_store").contains("not authorized"));
    }
    const auto s = ScriptStore::open(path, 1 << 20, &why, &note);
    if (!s) return std::printf("FAIL: opened again: %s\n", why.c_str()), 1;
    check("opened again: the value", s->get("b").value_or("none"), std::string("\0z", 2));
    check("an empty one is one", s->get("a").value_or("none"), "");
    check("the table", sql(*s, "SELECT n FROM t"), "3 done");
    const std::vector<std::string> keys = s->keys();
    check("the keys, in order", keys.size() == 2 && keys[0] == "a" && keys[1] == "b");
    bool had = false;
    check("one deleted", said(s->remove("a", &had, &why), why) == "done" && had && !s->get("a"));
    check("one that is not there", said(s->remove("a", &had, &why), why) == "done" && !had);

    check("past the cap: refused, and the old value kept", put(*s, "b", std::string(2 << 20, 'x')) + " " + std::to_string(s->get("b")->size()), "full 2");
    check("the tables are under the same cap", sql(*s, "INSERT INTO t VALUES (zeroblob(2000000))"), "full");
    check("what is used is within it", s->used() <= s->cap());

    const u64 outer = s->begin(&why);
    check("in a transaction", outer != 0 && put(*s, "c", "1") == "done");
    const u64 inner = s->begin(&why);
    check("the outer cannot end before the inner", !s->end(outer, true, &why));
    check("both ended", s->end(inner, true, &why) && s->end(outer, false, &why) && !s->get("c"));
    check("one left open is undone", s->begin(&why) != 0 && put(*s, "c", "1") == "done" && s->leave() && !s->get("c") && !s->leave());

    check("tables that refer to each other, a view", sql(*s, "CREATE TABLE p(id INTEGER PRIMARY KEY); CREATE TABLE q(p REFERENCES p); INSERT INTO p VALUES (1); INSERT INTO q VALUES (1); CREATE VIEW v AS SELECT * FROM q"), "done");
    check("all let go", s->clear(&why) ? "" : why, "");
    check("no value and no table left", s->keys().empty() && sql(*s, "SELECT count(*) FROM sqlite_schema WHERE name NOT LIKE 'sqlite%'") == "1 done");

    const auto m = ScriptStore::open("", 1 << 20, &why, &note);
    check("one in memory", m && put(*m, "a", "1") == "done" && m->get("a") == "1");
    if (!failed) {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
    std::printf(failed ? "%d failed\n" : "scriptstore: all passed\n", failed);
    return failed ? 1 : 0;
}
