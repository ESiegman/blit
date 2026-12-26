// blit's state in SQLite (statedb.hpp), in a folder of its own under /tmp:
// a new database in WAL mode, its migrations run in order and only once,
// one that fails leaving the file as it was, a newer blit's refused; the
// caps (rows, bytes, the whole file) dropping the oldest rows first;
// transactions and their nesting; a second connection reading while the
// first writes; a file that is not a database, and one damaged while in
// use, moved aside and started again; SQL that is not blit's own (a
// plugin's): what it may and may not do, its values, and the cap it is under.
#include <dirent.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "scratch.hpp"
#include "statedb.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, i64 got, i64 want) { check(what, std::to_string(got), std::to_string(want)); }
static void check(const char* what, bool got) { check(what, got ? "true" : "false", "true"); }

static std::string dir;

static i64 num(StateDb& db, const std::string& sql) {
    const std::optional<StateValue> v = db.one(sql);
    return v ? v->integer() : -1;
}
static std::string str(StateDb& db, const std::string& sql) {
    const std::optional<StateValue> v = db.one(sql);
    return v ? v->text() : std::string("(none)");
}

static int also_ran = 0;

static StateSchema schema(int upto) {
    StateSchema s;
    s.name = "the test's state";
    s.migrations.push_back({1, "CREATE TABLE a(id INTEGER PRIMARY KEY, written INTEGER NOT NULL, body BLOB NOT NULL)", [](StateDb& db, std::string* why) {
                                ++also_ran;
                                return db.exec("INSERT INTO a(written, body) VALUES (0, 'moved in')", {}, why);
                            }});
    if (upto >= 2) s.migrations.push_back({2, "ALTER TABLE a ADD COLUMN tag TEXT NOT NULL DEFAULT ''", {}});
    if (upto >= 3) s.migrations.push_back({3, "CREATE TABLE b(k TEXT PRIMARY KEY, v TEXT); CREATE INDEX a_written ON a(written)", {}});
    if (upto >= 4) s.migrations.push_back({4, "CREATE TABLE c(x); THIS IS NOT SQL", {}});
    return s;
}

static int count_broken(const std::string& name) {
    int n = 0;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d))
            if (std::string(e->d_name).starts_with(name + ".broken-") && !std::string(e->d_name).ends_with("-wal")) ++n;
        closedir(d);
    }
    return n;
}

static void test_open_and_migrate() {
    const std::string path = dir + "/sub/state.db";
    std::string why;
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, schema(2), &why);
        check("made, with its folder", db != nullptr);
        if (!db) return std::printf("    %s\n", why.c_str()), void();
        check("WAL", str(*db, "PRAGMA journal_mode"), "wal");
        check("synchronous NORMAL", num(*db, "PRAGMA synchronous"), 1);
        check("pages freed given back as asked", num(*db, "PRAGMA auto_vacuum"), 2);
        check("the WAL file kept small", num(*db, "PRAGMA journal_size_limit"), 8388608);
        check("up to version 2", db->version(), 2);
        check("both migrations ran: the column is there", db->exec("INSERT INTO a(written, body, tag) VALUES (1, 'x', 't')"));
        check("the first's data moved in", str(*db, "SELECT body FROM a WHERE written = 0"), "moved in");
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, schema(3), &why);
        check("opened again, one more migration", db && db->version() == 3);
        check("each migration ran once", also_ran, 1);
        check("what was kept is still there", db ? num(*db, "SELECT count(*) FROM a") : -1, 2);
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, schema(4), &why);
        check("a migration that fails: not opened", db == nullptr);
        check("and says which", why.find("version 4") != std::string::npos);
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, schema(3), &why);
        check("left as it was: still version 3, its rows there", db && db->version() == 3 && num(*db, "SELECT count(*) FROM a") == 2);
        check("nothing of the failed one kept", db ? num(*db, "SELECT count(*) FROM sqlite_schema WHERE name = 'c'") : -1, 0);
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, schema(2), &why);
        check("a newer blit's database: refused", db == nullptr);
        check("as a newer blit's", why.find("newer blit") != std::string::npos);
    }
}

// What a step moved in is taken away where it was only once that is kept: not
// where the step fails, nor what it says after `also` ran.
static void test_then() {
    const std::string path = dir + "/then/state.db";
    int gone = 0;
    auto with = [&](int v, bool sound) {
        StateSchema s = schema(v);
        StateMigration m{v + 1, "CREATE TABLE moved(x)", [&gone, sound](StateDb& db, std::string* why) {
                             if (!db.exec("INSERT INTO moved VALUES (1)", {}, why) || gone) return false;
                             if (!sound) *why = "one row of them is bad";
                             return sound;
                         }};
        m.then = [&gone] { ++gone; };
        s.migrations.push_back(std::move(m));
        return s;
    };
    std::string why;
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, with(3, false), &why);
        check("then: a step that fails, not opened", db == nullptr);
        check("then: nothing taken away", gone, 0);
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, with(3, true), &why);
        check("then: done, what was moved in is there", db ? num(*db, "SELECT count(*) FROM moved") : -1, 1);
        check("then: and taken away, once", gone, 1);
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, with(3, true), &why);
        check("then: not again", db && gone == 1);
    }
}

// A blit gone back to (keep_before): it opens the copy made before the newer
// one changed the file, whose own is left for it.
static void test_gone_back() {
    const std::string path = dir + "/back/state.db";
    auto keep = [](int v) {
        StateSchema s = schema(v);
        s.keep_before = true;
        return s;
    };
    std::string why;
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, keep(2), &why);
        check("back: made", db && db->exec("INSERT INTO a(written, body, tag) VALUES (7, 'mine', 't')"));
        check("back: no copy while nothing changed it", access(state_before_name(path, 1).c_str(), F_OK) != 0);
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, keep(3), &why);
        check("back: the newer blit's, with a copy from before", db && db->version() == 3 && access(state_before_name(path, 2).c_str(), F_OK) == 0);
        check("back: a row of the newer's", db && db->exec("INSERT INTO a(written, body, tag) VALUES (8, 'newer', 't')"));
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, keep(2), &why);
        check("back: opened by the older blit", db && db->version() == 2);
        check("back: what it had kept is there", db ? str(*db, "SELECT body FROM a WHERE written = 7") : why, "mine");
        check("back: and it can write", db && db->exec("INSERT INTO a(written, body, tag) VALUES (9, 'older', 't')"));
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, keep(2), &why);
        check("back: again, what it wrote is there", db ? str(*db, "SELECT body FROM a WHERE written = 9") : why, "older");
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, keep(3), &why);
        check("back: the newer's own is untouched", db ? str(*db, "SELECT body FROM a WHERE written = 8") : why, "newer");
    }
}

static void test_transactions() {
    std::string why;
    std::unique_ptr<StateDb> db = StateDb::open(dir + "/tx.db", schema(3), &why);
    if (!db) return check("opened", false);
    check("a transaction kept", db->transaction([&] { return db->exec("INSERT INTO b VALUES ('one', '1')"); }));
    check("one that says no: none of it", !db->transaction([&] {
        (void)db->exec("INSERT INTO b VALUES ('two', '2')");
        return false;
    }));
    check("only the first's row", num(*db, "SELECT count(*) FROM b"), 1);
    check("one that fails: none of it", !db->transaction([&] {
        (void)db->exec("INSERT INTO b VALUES ('three', '3')");
        return db->exec("INSERT INTO b VALUES ('one', 'again')");  // (the key is taken)
    }));
    check("still only the first's", num(*db, "SELECT count(*) FROM b"), 1);
    check("nested: the inner one undone, the outer kept", db->transaction([&] {
        (void)db->exec("INSERT INTO b VALUES ('outer', 'o')");
        (void)db->transaction([&] {
            (void)db->exec("INSERT INTO b VALUES ('inner', 'i')");
            return false;
        });
        return true;
    }));
    check("outer there, inner not", str(*db, "SELECT group_concat(k, ',') FROM (SELECT k FROM b ORDER BY k)"), "one,outer");
    check("a bound blob comes back whole", db->exec("INSERT INTO a(written, body) VALUES (?, ?)", {StateValue(7), StateValue::blob(std::string("a\0b", 3))}));
    std::string got;
    (void)db->query("SELECT body FROM a WHERE written = ?", {StateValue(7)}, [&](const StateRow& r) {
        got = r[0].text();
        return true;
    });
    check("its bytes, the zero too", got == std::string("a\0b", 3));

    // One statement run for many rows, each bound in turn.
    check("many rows, one statement", db->exec_each("INSERT INTO b VALUES (?, ?)", {{StateValue("r1"), StateValue("x")}, {StateValue("r2"), StateValue()}, {StateValue("r3"), StateValue("z")}}));
    check("each with its own values", str(*db, "SELECT group_concat(k || '=' || coalesce(v, 'none'), ',') FROM (SELECT k, v FROM b WHERE k LIKE 'r_' ORDER BY k)"), "r1=x,r2=none,r3=z");
    check("no rows: nothing to do", db->exec_each("INSERT INTO b VALUES (?, ?)", {}));
    why.clear();
    check("one that fails, in a transaction: none of them", !db->transaction([&] { return db->exec_each("INSERT INTO b VALUES (?, ?)", {{StateValue("r4"), StateValue("x")}, {StateValue("r1"), StateValue("again")}}, &why); }));
    check("and why", !why.empty());
    check("(the fourth is not there)", num(*db, "SELECT count(*) FROM b WHERE k LIKE 'r_'"), 3);
    check("taken out again", db->exec("DELETE FROM b WHERE k LIKE 'r_'"));

    // (A second connection reads what was there while the first writes.)
    std::unique_ptr<StateDb> other = StateDb::open(dir + "/tx.db", schema(3), &why);
    if (!other) return check("a second connection", false);
    i64 seen_during = -1;
    (void)db->transaction([&] {
        (void)db->exec("INSERT INTO b VALUES ('during', 'd')");
        seen_during = num(*other, "SELECT count(*) FROM b");
        return true;
    });
    check("WAL: the other reads the last commit while one writes", seen_during, 2);
    check("and the new row once it is committed", num(*other, "SELECT count(*) FROM b"), 3);
}

static void test_caps() {
    std::string why;
    StateSchema s = schema(3);
    s.caps.push_back({"a", "written", "length(body)", 10, 0});
    std::unique_ptr<StateDb> db = StateDb::open(dir + "/caps.db", s, &why);
    if (!db) return check("opened", false);
    (void)db->exec("DELETE FROM a");
    for (int i = 1; i <= 50; ++i) (void)db->exec("INSERT INTO a(written, body) VALUES (?, 'x')", {StateValue(i)});
    check("rows over the cap dropped", static_cast<i64>(db->trim()), 40);
    check("the newest ten kept", str(*db, "SELECT min(written) || '-' || max(written) || ':' || count(*) FROM a"), "41-50:10");

    StateSchema t = schema(3);
    t.caps.push_back({"a", "written", "length(body)", 0, 5000});
    db.reset();
    db = StateDb::open(dir + "/caps.db", t, &why);
    if (!db) return check("opened again", false);
    (void)db->exec("DELETE FROM a");
    for (int i = 1; i <= 20; ++i) (void)db->exec("INSERT INTO a(written, body) VALUES (?, ?)", {StateValue(i), StateValue::blob(std::string(1000, 'b'))});
    db->trim();
    check("bytes over the cap: the oldest dropped", str(*db, "SELECT min(written) || ':' || count(*) || ':' || sum(length(body)) FROM a"), "16:5:5000");

    StateSchema u = schema(3);
    u.caps.push_back({"a", "written", "length(body)", 0, 0});
    u.file_bytes = 1u << 20;
    db.reset();
    db = StateDb::open(dir + "/caps.db", u, &why);
    if (!db) return check("opened a third time", false);
    (void)db->exec("DELETE FROM a");
    for (int i = 1; i <= 40; ++i) (void)db->exec("INSERT INTO a(written, body) VALUES (?, ?)", {StateValue(i), StateValue::blob(std::string(100000, static_cast<char>('a' + i % 26)))});
    check("over the file's cap before", db->used_bytes() > (3u << 20));
    db->trim();
    check("under it after", db->used_bytes() <= (1u << 20));
    check("the newest kept", num(*db, "SELECT max(written) FROM a"), 40);
    check("the oldest gone", num(*db, "SELECT min(written) FROM a") > 30);
    check("pages given back: the file shrank", num(*db, "PRAGMA page_count") * num(*db, "PRAGMA page_size") <= (2 << 20));
}

static void test_damaged() {
    std::string why, note;
    const std::string path = dir + "/junk.db";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fputs("this is not a database, though it is named like one. ", f);
        for (int i = 0; i < 200; ++i) std::fputs("junk junk junk junk ", f);
        std::fclose(f);
    }
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, schema(3), &why, &note);
        check("a file that is not a database: opened anew", db && db->version() == 3);
        check("said", note.find("moved aside") != std::string::npos);
        check("the old one kept aside", count_broken("junk.db"), 1);
    }

    // Damaged while in use: its pages past the first overwritten.
    const std::string hurt = dir + "/hurt.db";
    {
        std::unique_ptr<StateDb> db = StateDb::open(hurt, schema(3), &why);
        if (!db) return check("opened", false);
        for (int i = 0; i < 400; ++i) (void)db->exec("INSERT INTO a(written, body) VALUES (?, ?)", {StateValue(i), StateValue::blob(std::string(300, 'z'))});
        db->checkpoint();
    }
    if (FILE* f = std::fopen(hurt.c_str(), "r+b")) {
        std::fseek(f, 4096 * 2, SEEK_SET);
        for (int i = 0; i < 4096 * 8; ++i) std::fputc(0xa5, f);
        std::fclose(f);
    }
    std::unique_ptr<StateDb> db = StateDb::open(hurt, schema(3), &why, &note);
    if (!db) return check("opened, damaged", false);
    i64 total = 0;
    const bool read = db->query("SELECT sum(length(body)) FROM a", {}, [&](const StateRow& r) {
        total = r[0].integer();
        return true;
    });
    check("reading damaged pages fails", !read || total != 400 * 300);
    if (!read) {
        check("and it is started again", db->restarts() >= 1);
        check("empty but for what its migrations put in", num(*db, "SELECT count(*) FROM a"), 1);
        check("the damaged one aside", count_broken("hurt.db"), 1);
        check("and it takes writes again", db->exec("INSERT INTO b VALUES ('after', 'it')"));
    }
}

// A new one opened by several at once (threads of this blit, or another
// blit): it is made once, and all have it.
static void test_opened_at_once() {
    StateSchema s;
    s.migrations.push_back({1, "CREATE TABLE a(x); INSERT INTO a VALUES (1)", {}});
    s.migrations.push_back({2, "CREATE TABLE b(x)", {}});
    std::string wrong;
    for (int round = 0; round < 40; ++round) {
        const std::string path = dir + "/once" + std::to_string(round) + ".db";
        std::string whys[6];
        {
            std::vector<std::jthread> all;
            for (std::string& why : whys)
                all.emplace_back([&] {
                    std::string w;
                    const std::unique_ptr<StateDb> db = StateDb::open(path, s, &w);
                    if (!db) why = w.empty() ? "failed" : w;
                    else if (const i64 n = num(*db, "SELECT count(*) FROM a"); n != 1) why = "rows: " + std::to_string(n);
                });
        }
        for (const std::string& w : whys)
            if (wrong.empty()) wrong = w;
    }
    check("opened by six at once: made once, all have it", wrong, "");
}

// SQL that is a guest's (StateGuest): what it may do, its values, the cap.
static std::unique_ptr<StateDb> guest_db(const char* name) {
    StateSchema s;
    s.name = "The test's";
    s.migrations.push_back({1, "CREATE TABLE mine(v INTEGER)", {}});
    std::string why;
    std::unique_ptr<StateDb> db = StateDb::open(dir + "/" + name, s, &why);
    check("a guest's database opened", why, "");
    return db;
}

static std::string asked(StateDb& db, StateGuest g) {
    std::string why, out;
    g.keep = "mine";
    g.columns = [&](const std::vector<std::string>& c) {
        for (const std::string& n : c) out += n + ",";
        out += ";";
    };
    if (!g.row) g.row = [&](const StateRow& r) {
        for (const StateValue& v : r) out += (v.kind == StateValue::kNull ? "null" : v.kind == StateValue::kInt ? std::to_string(v.i) : v.s) + ",";
        out += ";";
        return true;
    };
    switch (db.ask(g, &why)) {
        case StateGuest::kDone: return out + "done " + std::to_string(g.changes);
        case StateGuest::kFull: return "full";
        case StateGuest::kStopped: return "stopped";
        default: return why;
    }
}
static std::string asked(StateDb& db, const std::string& sql) {
    StateGuest g;
    g.sql = sql;
    return asked(db, g);
}

static void test_guest() {
    const std::unique_ptr<StateDb> db = guest_db("guest.db");
    if (!db) return;
    check("several statements at once", asked(*db, "CREATE TABLE t(a, b); INSERT INTO t VALUES (1, 'x'), (2, NULL); -- the end\n"), "done 2");
    check("its rows, by their columns", asked(*db, "SELECT a, b AS other FROM t"), "a,other,;1,x,;2,null,;done 0");
    StateGuest g;
    g.sql = "SELECT b FROM t WHERE a = ?";
    g.args = {StateValue(1)};
    check("a value for a ?", asked(*db, g), "b,;x,;done 0");
    g.args.clear();
    check("too few values", asked(*db, g), "it has 1 value to fill in, and 0 given");
    g.sql = "SELECT :one, :two";
    g.named = {{"one", StateValue(7)}};
    check("values by name; one not given is null", asked(*db, g), ":one,:two,;7,null,;done 0");
    check("words that are no SQL", asked(*db, "SELEC 1"), "near \"SELEC\": syntax error");
    for (const std::string& sql : {"ATTACH '" + dir + "/other.db' AS o", "VACUUM INTO '" + dir + "/other.db'", std::string("BEGIN"), std::string("COMMIT"), std::string("SAVEPOINT s"), std::string("PRAGMA max_page_count = 1000000"),
                                  std::string("PRAGMA journal_mode = DELETE"), std::string("CREATE TEMP TABLE x(a)"), std::string("DELETE FROM mine"), std::string("INSERT INTO mine VALUES (1)"), std::string("DROP TABLE mine"),
                                  std::string("ALTER TABLE mine RENAME TO yours"), std::string("CREATE TRIGGER r AFTER INSERT ON mine BEGIN SELECT 1; END")})
        check(("refused: " + sql.substr(0, 24)).c_str(), asked(*db, sql).starts_with("auth") || asked(*db, sql).starts_with("not auth"));
    check("no other file made", std::filesystem::exists(dir + "/other.db") ? "made" : "none", "none");
    check("what it may only read, read", asked(*db, "SELECT count(*) AS n FROM mine"), "n,;0,;done 0");
    check("a PRAGMA that only says what is there", asked(*db, "PRAGMA table_info(mine)").ends_with("done 0"));
    check("and blit's own use of it is as it was", db->exec("INSERT INTO mine VALUES (1)"));

    StateGuest slow;
    slow.sql = "WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n) SELECT max(i) FROM n";
    slow.until = now_ns() + 50'000'000;
    check("one that never ends, stopped", asked(*db, slow), "stopped");
    StateGuest first;
    first.sql = "SELECT a FROM t";
    int seen = 0;
    first.row = [&](const StateRow&) { return ++seen, false; };
    asked(*db, first);
    check("no more rows than are wanted", seen, 1);
}

static void test_guest_cap() {
    const std::unique_ptr<StateDb> db = guest_db("cap.db");
    if (!db) return;
    db->cap(256 << 10);
    check("made", asked(*db, "CREATE TABLE t(b)"), "done 0");
    StateGuest g;
    g.sql = "INSERT INTO t VALUES (zeroblob(?))";
    g.args = {StateValue(100'000)};
    check("within the cap", asked(*db, g), "done 1");
    g.args = {StateValue(300'000)};
    check("past it: refused", asked(*db, g), "full");
    check("and nothing changed", num(*db, "SELECT count(*) FROM t"), 1);
    check("the file's pages within it", db->used_bytes() <= (256u << 10));

    // In a transaction, all of it goes; and what follows is not written on its own.
    std::string why;
    check("begun", db->begin(&why));
    g.args = {StateValue(1000)};
    check("a small one", asked(*db, g), "done 1");
    g.args = {StateValue(300'000)};
    check("one past the cap", asked(*db, g), "full");
    const bool kept = asked(*db, "INSERT INTO t VALUES (1)") == "done 1" && db->end(true, &why);
    if (!kept && db->depth() > 0) (void)db->end(false);
    check("after it: all of the transaction or none", num(*db, "SELECT count(*) FROM t"), kept ? 3 : 1);
    db->cap(1 << 20);
    check("a larger cap: room again", asked(*db, g), "done 1");
}

static void test_halves() {
    const std::unique_ptr<StateDb> db = guest_db("halves.db");
    if (!db) return;
    std::string why;
    check("none open", db->end(true, &why) ? "ended" : why, "no transaction is open");
    check("begun", db->begin(&why) && db->exec("INSERT INTO mine VALUES (1)") && db->begin(&why) && db->exec("INSERT INTO mine VALUES (2)"));
    check("two deep", db->depth(), 2);
    check("the inner undone, the outer kept", db->end(false, &why) && db->end(true, &why));
    check("what is left", num(*db, "SELECT sum(v) FROM mine"), 1);
}

int main() {
    std::string tmpl_name = scratch_name("blit-statedb-XXXXXX");
    char* const tmpl = tmpl_name.data();
    if (!mkdtemp(tmpl)) return std::perror("mkdtemp"), 1;
    dir = tmpl;
    test_open_and_migrate();
    test_then();
    test_gone_back();
    test_transactions();
    test_caps();
    test_damaged();
    test_opened_at_once();
    test_guest();
    test_guest_cap();
    test_halves();
    if (!failed) {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
    std::printf(failed ? "%d failed\n" : "statedb: all passed\n", failed);
    return failed ? 1 : 0;
}
