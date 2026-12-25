// PostgreSQL as sqldb.hpp has databases, through its own psql: what an
// address says and how one signs in (~/.pgpass, pg_service.conf, SSL,
// Kerberos) are psql's, as in a terminal. Each statement is a -c of its own,
// all in one session, with a line of blit's between one's answer and the
// next's; what psql prints is read by psql_answer and psql_fault.
//
// A statement is checked by the server without being run: a query, INSERT,
// UPDATE, DELETE or MERGE by PREPARE, which looks its names up; any other
// sent with a word after its ; that is no SQL, so that the server reads it
// (a mistake in it comes first) and never comes to run it.
//
// What only reads is run in a READ ONLY transaction: the server refuses
// what writes (25006), and blit asks before it is run again to write.
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <csignal>

#include "lsp.hpp"  // (Lsp::find_program)
#include "paths.hpp"
#include "process.hpp"
#include "sqldb.hpp"
#include "utf8.hpp"

extern char** environ;

namespace blit {

namespace {

constexpr std::string_view kFunctions[] = {
    "abs", "age", "array_agg", "array_length", "avg", "bool_and", "bool_or", "btrim", "ceil", "char_length", "coalesce", "concat", "concat_ws", "count", "cume_dist", "current_date",
    "current_timestamp", "date_part", "date_trunc", "dense_rank", "extract", "first_value", "floor", "format", "gen_random_uuid", "generate_series", "greatest", "initcap",
    "json_agg", "json_build_object", "jsonb_agg", "jsonb_build_object", "lag", "last_value", "lead", "least", "left", "length", "lower", "lpad", "ltrim", "make_date", "max", "md5",
    "min", "mod", "now", "nth_value", "ntile", "nullif", "percent_rank", "position", "power", "random", "rank", "regexp_matches", "regexp_replace", "repeat", "replace", "right",
    "round", "row_number", "rpad", "rtrim", "sign", "split_part", "sqrt", "string_agg", "strpos", "substring", "sum", "to_char", "to_date", "to_json", "to_jsonb", "to_number",
    "to_timestamp", "trim", "trunc", "unnest", "upper", "width_bucket"};
constexpr std::string_view kStatements[] = {"SHOW", "EXPLAIN ANALYZE", "CREATE FUNCTION", "CREATE TRIGGER", "CREATE SCHEMA", "CREATE TYPE", "CREATE MATERIALIZED VIEW", "MERGE INTO",
                                            "TRUNCATE", "VACUUM", "ANALYZE", "GRANT", "SET"};

constexpr std::string_view kMark = "\x1e" "blit";     // the line between two statements' answers
constexpr size_t kArgMost = 100'000;                  // (Linux: 128 KB an argument)
constexpr size_t kArgsMost = 700'000;                 // (macOS: 1 MB for all of them and the environment)
constexpr size_t kOutMost = 1u << 30;

constexpr const char* kTables =
    "SELECT n.nspname, c.relname, CASE WHEN c.relkind IN ('v', 'm') THEN 'view' ELSE 'table' END, pg_catalog.pg_table_is_visible(c.oid), "
    "a.attname, pg_catalog.format_type(a.atttypid, a.atttypmod) FROM pg_catalog.pg_class c JOIN pg_catalog.pg_namespace n ON n.oid = c.relnamespace "
    "LEFT JOIN pg_catalog.pg_attribute a ON a.attrelid = c.oid AND a.attnum > 0 AND NOT a.attisdropped WHERE c.relkind IN ('r', 'p', 'v', 'm', 'f') "
    "AND n.nspname NOT IN ('pg_catalog', 'information_schema') AND n.nspname !~ '^pg_(toast|temp)' ORDER BY 1, 2, a.attnum";

bool owns(std::string_view a) {
    if (a.starts_with("postgresql://") || a.starts_with("postgres://")) return true;
    if (a.find('/') < a.find('=')) return false;  // (a path with an = in it)
    for (const std::string_view k : {"host", "hostaddr", "dbname", "service", "user", "port"})
        if (a.starts_with(k) && a.size() > k.size() && (a[k.size()] == '=' || a[k.size()] == ' ')) return a.find('=') != std::string_view::npos;
    return false;
}

// (key=value words: one's value)
std::string value_of(std::string_view a, std::string_view key) {
    for (size_t p = a.find(key); p != std::string_view::npos; p = a.find(key, p + 1)) {
        if ((p > 0 && a[p - 1] != ' ') || p + key.size() >= a.size() || a[p + key.size()] != '=') continue;
        const std::string_view v = a.substr(p + key.size() + 1);
        return std::string(v.starts_with('\'') ? v.substr(1, v.find('\'', 1) - 1) : v.substr(0, v.find(' ')));
    }
    return {};
}

std::string shown(std::string_view a) {
    std::string db, host;
    if (const size_t s = a.find("://"); s != std::string_view::npos) {
        std::string_view rest = a.substr(s + 3);
        rest = rest.substr(0, rest.find('?'));
        const size_t slash = rest.find('/');
        std::string_view at = rest.substr(0, slash);
        if (const size_t user = at.rfind('@'); user != std::string_view::npos) at.remove_prefix(user + 1);
        host = std::string(at);
        if (slash != std::string_view::npos) db = std::string(rest.substr(slash + 1));
    } else {
        db = value_of(a, "dbname"), host = value_of(a, "host");
        if (db.empty()) db = value_of(a, "service");
    }
    if (db.empty()) db = "PostgreSQL";
    return host.empty() || host.starts_with('/') || host.starts_with("localhost") || host.starts_with("127.0.0.1") ? db : db + " on " + host;
}

bool reaches(std::string_view) { return true; }

std::string find_psql() {
    if (std::string p = Lsp::find_program("psql"); !p.empty()) return p;
    // (Homebrew's libpq, which it leaves off the PATH, and Postgres.app's.)
    for (const char* p : {"/opt/homebrew/opt/libpq/bin/psql", "/usr/local/opt/libpq/bin/psql", "/Applications/Postgres.app/Contents/Versions/latest/bin/psql"})
        if (is_program(p)) return p;
    return {};
}

struct Said {
    int code = kProcessFailed;
    std::string out, err;
    bool over = false;  // more than was wanted: stopped
};

// psql with these commands, one after another. Stopped, or past `ms` (0: no
// limit), it is told as Ctrl+C tells it, so that the server stops too.
Said psql(const std::string& program, const SqlTarget& to, const std::vector<std::string>& commands, bool stop_at_error, int ms, std::stop_token stop) {
    ProcessSpec spec;
    spec.argv = {program, "-X", "-w", "--csv", "-v", "VERBOSITY=verbose", "-v", stop_at_error ? "ON_ERROR_STOP=1" : "ON_ERROR_STOP=0", "-d", to.address};
    for (const std::string& c : commands) spec.argv.insert(spec.argv.end(), {"-c", c});
    std::vector<std::string> env;
    for (char** e = environ; e && *e; ++e)
        if (const std::string_view v = *e; !v.starts_with("LC_ALL=") && !v.starts_with("LANGUAGE=") && !v.starts_with("PSQL_PAGER=") && !(v.starts_with("PGPASSWORD=") && !to.password.empty()) &&
                                           !v.starts_with("LC_MESSAGES="))
            env.emplace_back(v);
    env.insert(env.end(), {"LC_MESSAGES=C", "PGCLIENTENCODING=UTF8", "PGAPPNAME=blit"});
    if (std::ranges::none_of(env, [](const std::string& v) { return v.starts_with("PGCONNECT_TIMEOUT="); })) env.emplace_back("PGCONNECT_TIMEOUT=10");
    if (!to.password.empty()) env.push_back("PGPASSWORD=" + to.password);
    spec.env = &env;
    spec.err = Stdio::kPipe;
    spec.group = true;
    Said said;
    Process p;
    if (!process_start(spec, &p)) return said;
    const i64 until = ms > 0 ? process_now_ms() + ms : INT64_MAX;
    i64 told = 0;
    while (p.out >= 0 || p.err >= 0) {
        const i64 now = process_now_ms();
        if (!told && (now >= until || stop.stop_requested() || said.over)) {
            process_kill(p, SIGINT);
            told = now;
        } else if (told && now > told + 2000) {
            break;
        }
        pollfd fds[2];
        nfds_t n = 0;
        if (p.out >= 0) fds[n++] = {p.out, POLLIN, 0};
        if (p.err >= 0) fds[n++] = {p.err, POLLIN, 0};
        if (::poll(fds, n, 100) <= 0) continue;
        for (nfds_t k = 0; k < n; ++k) {
            if (!fds[k].revents) continue;
            const bool out = fds[k].fd == p.out;
            char buf[65536];
            const ssize_t got = ::read(fds[k].fd, buf, sizeof buf);
            if (got > 0) {
                std::string& s = out ? said.out : said.err;
                if (s.size() < kOutMost) s.append(buf, static_cast<size_t>(got));
                else said.over = true;
            } else if (got == 0 || (errno != EINTR && errno != EAGAIN)) {
                int& fd = out ? p.out : p.err;
                ::close(fd);
                fd = -1;
            }
        }
    }
    if (p.out >= 0) ::close(p.out);
    if (p.err >= 0) ::close(p.err);
    said.code = process_wait(p.pid, 2000);
    if (said.code == kProcessRunning) {
        process_kill(p, SIGKILL);
        (void)process_wait(p.pid);
        said.code = kProcessKilled;
    } else if (told && !said.over) {
        said.code = kProcessKilled;
    }
    return said;
}

// A text cut at blit's lines: what came before the first, then after each.
std::vector<std::string_view> parts_of(std::string_view s) {
    std::vector<std::string_view> out;
    size_t from = 0;
    for (;;) {
        const size_t mark = s.find(kMark, from);
        out.push_back(s.substr(from, mark == std::string_view::npos ? mark : mark - from));
        if (mark == std::string_view::npos) return out;
        const size_t nl = s.find('\n', mark);
        if (nl == std::string_view::npos) return out.emplace_back(), out;
        from = nl + 1;
    }
}

// Why it could not be asked, from what psql said.
std::string trouble(const Said& s, bool wanted_password) {
    std::string_view e = s.err;
    if (const size_t mark = e.rfind(kMark); mark != std::string_view::npos) e.remove_prefix(std::min(e.find('\n', mark), e.size() - 1) + 1);
    if (const size_t p = e.find("psql: error: "); p != std::string_view::npos) e.remove_prefix(p + 13);
    while (!e.empty() && (e.back() == '\n' || e.back() == ' ')) e.remove_suffix(1);
    std::string out;
    for (const char c : e) out += c == '\n' || c == '\t' ? ' ' : c;
    if (out.empty()) out = s.code == kProcessKilled ? "it did not answer in time" : "psql said nothing (" + std::to_string(s.code) + ")";
    if (!wanted_password && out.find("no password supplied") != std::string::npos) out += ". Put it in ~/.pgpass, or choose the database again with it in its address";
    return out;
}

bool prepared(std::string_view statement) {
    const std::string w = sql_first_word(statement);
    for (const char* k : {"select", "with", "values", "table", "insert", "update", "delete", "merge"})
        if (w == k) return true;
    return false;
}

// The names a statement makes, changes or drops, added to *names;
// *anything: it may change what any name means.
void names_changed(std::string_view s, std::vector<std::string>* names, bool* anything) {
    std::vector<std::string> w;
    for (const SqlToken& t : sql_tokens(s)) {
        if (t.kind == SqlToken::kComment) continue;
        std::string x(s.substr(t.a, t.b - t.a));
        if (t.kind == SqlToken::kQuoted && x.size() > 1) x = x.substr(1, x.size() - 2);
        else
            for (char& c : x) c = static_cast<char>(std::tolower(static_cast<u8>(c)));
        w.push_back(std::move(x));
    }
    if (w.empty()) return;
    const bool set = w[0] == "set", makes = w[0] == "create" || w[0] == "alter" || w[0] == "drop";
    if (set && std::ranges::find(w, std::string_view("search_path")) != w.end()) *anything = true;
    for (size_t i = 1; i < w.size(); ++i) {
        const bool kind = makes && i < 6 && (w[i] == "table" || w[i] == "view" || w[i] == "function" || w[i] == "procedure" || w[i] == "sequence" || w[i] == "type" || w[i] == "domain" ||
                                             w[i] == "aggregate");
        if (makes && i < 4 && (w[i] == "schema" || w[i] == "extension")) *anything = true;
        if (!kind && !(w[0] == "alter" && w[i] == "to") && !((w[0] == "select" || w[0] == "with") && w[i] == "into")) continue;
        size_t k = i + 1;
        while (k < w.size() && (w[k] == "if" || w[k] == "not" || w[k] == "exists" || w[k] == "only" || w[k] == "table")) ++k;
        while (k + 2 < w.size() && w[k + 1] == ".") k += 2;
        if (k < w.size()) names->push_back(w[k]);
        if (kind) i = k;
    }
}

std::string echo(const char* command) { return std::string(command) + " " + std::string(kMark); }

SqlLook look(const SqlTarget& to, std::string_view text, const std::vector<SqlStatement>& all, bool schema, std::stop_token stop) {
    SqlLook out;
    const std::string program = find_psql();
    if (program.empty()) return out.missing = true, out.why = "psql, PostgreSQL's own client, is not installed", out;
    // (Read only, and none of it kept, whatever is in it.)
    std::vector<std::string> commands = {"SET default_transaction_read_only = on", "BEGIN READ ONLY", "SAVEPOINT blit", echo("\\echo"), echo("\\warn")};
    if (schema) commands.emplace_back(kTables);
    commands.insert(commands.end(), {echo("\\echo"), echo("\\warn")});
    size_t size = 0;
    std::vector<size_t> asked;
    for (size_t i = 0; i < all.size(); ++i) {
        const std::string_view s = text.substr(all[i].from, all[i].to - all[i].from);
        if (s.starts_with('\\') || s.size() > kArgMost || size + s.size() + 200 > kArgsMost) continue;
        size += s.size() + 200;
        asked.push_back(i);
        commands.push_back(prepared(s) ? "PREPARE blit_check AS\n" + std::string(s) : "\n" + std::string(s) + "\n;blit_not_run");
        commands.insert(commands.end(), {"ROLLBACK TO SAVEPOINT blit", "DEALLOCATE ALL", echo("\\warn")});
    }
    commands.emplace_back("ROLLBACK");
    const Said said = psql(program, to, commands, false, 20'000, stop);
    if (stop.stop_requested()) return out;
    const std::vector<std::string_view> outs = parts_of(said.out), errs = parts_of(said.err);
    if (outs.size() < 3 || errs.size() < 3) return out.why = trouble(said, !to.password.empty()), out;
    if (schema) {
        const SqlAnswer a = psql_answer(outs[1], "select", ~0ull);
        auto found = std::make_shared<SqlSchema>();
        std::vector<std::string> r;
        for (u64 i = 0; a.rows && i < a.rows->rows(); ++i) {
            a.rows->row(i, r);
            if (r.size() < 6) break;
            if (found->tables.empty() || found->tables.back().name != r[1] || found->tables.back().schema != r[0]) found->tables.push_back({r[0], r[1], r[2], r[3] == "t", {}});
            if (!r[4].empty()) found->tables.back().columns.push_back({r[4], r[5]});
        }
        out.schema = found;
    }
    // (The names the file itself makes or changes before a statement are not
    // the server's yet: what it says of them is not said.)
    std::vector<std::string> changed;
    bool anything = false;  // (a schema, an extension, another search path: any name may be new)
    size_t seen = 0;
    auto note = [&](size_t upto) {
        for (; seen < upto; ++seen) names_changed(text.substr(all[seen].from, all[seen].to - all[seen].from), &changed, &anything);
    };
    auto same = [](std::string_view a, std::string_view b) {
        return std::ranges::equal(a, b, [](char x, char y) { return std::tolower(static_cast<u8>(x)) == std::tolower(static_cast<u8>(y)); });
    };
    for (size_t k = 0; k < asked.size() && k + 2 < errs.size(); ++k) {
        const std::string_view s = text.substr(all[asked[k]].from, all[asked[k]].to - all[asked[k]].from);
        SqlFault f;
        std::string state, notices;
        if (!psql_fault(errs[k + 2], s, 1, &f, &state, &notices)) continue;
        if (f.message.find("blit_not_run") != std::string::npos) continue;  // (the statement itself read well)
        f.at = asked[k];
        // (An unknown name, class 42, where the file has made or changed something this statement names: 42601 is a mistake in any case.)
        if (state.starts_with("42") && state != "42601") {
            note(asked[k]);
            bool own = anything;
            for (const SqlToken& t : sql_tokens(s)) {
                std::string_view w = s.substr(t.a, t.b - t.a);
                if (t.kind == SqlToken::kQuoted && w.size() > 2) w = w.substr(1, w.size() - 2);
                else if (t.kind != SqlToken::kWord) continue;
                own = own || std::ranges::any_of(changed, [&](const std::string& c) { return same(c, w); });
            }
            if (own) continue;
        }
        // (A statement that takes no PREPARE, a parameter whose type is not known: not a mistake of the text.)
        if (state == "42P18" || state == "0A000" || state == "25006") continue;
        out.faults.push_back(std::move(f));
    }
    return out;
}

SqlRun run(const SqlTarget& to, const std::vector<std::string>& statements, bool write, u64 most, std::stop_token stop) {
    SqlRun out;
    const std::string program = find_psql();
    if (program.empty()) return out.missing = true, out.why = "psql, PostgreSQL's own client, is not installed", out;
    size_t size = 0;
    for (size_t i = 0; i < statements.size(); ++i) {
        size += statements[i].size() + 40;
        if (statements[i].starts_with('\\')) return out.failed = true, out.fault = {i, 0, statements[i].find_first_of(" \n"), "a command of psql's own, not SQL: run the file with psql -f"}, out;
        if (statements[i].size() > kArgMost || size > kArgsMost) return out.failed = true, out.fault = {i, 0, 0, "too long for blit to send: run the file with psql -f"}, out;
    }
    std::vector<std::string> commands;
    if (!write) commands = {"SET default_transaction_read_only = on", "BEGIN READ ONLY"};
    commands.insert(commands.end(), {echo("\\echo"), echo("\\warn")});
    for (const std::string& s : statements) commands.insert(commands.end(), {s, echo("\\echo"), echo("\\warn")});
    const Said said = psql(program, to, commands, true, 0, stop);
    if (stop.stop_requested()) return out;
    const std::vector<std::string_view> outs = parts_of(said.out), errs = parts_of(said.err);
    if (outs.size() < 2 || errs.size() < 2) return out.why = trouble(said, !to.password.empty()), out;
    for (size_t i = 0; i < statements.size(); ++i) {
        const std::string_view err = i + 1 < errs.size() ? errs[i + 1] : std::string_view();
        std::string state, notices;
        SqlFault f;
        const bool bad = psql_fault(err, statements[i], 0, &f, &state, &notices);
        const bool done = i + 2 < outs.size();  // (the line after it came)
        if (!done) {
            out.failed = true;
            if (!bad) f.message = said.over ? "more than 1 GB of rows: ask for fewer (LIMIT)" : trouble(said, true);
            f.at = i;
            out.writes = !write && state == "25006";
            out.fault = std::move(f);
            return out;
        }
        SqlAnswer a = psql_answer(outs[i + 1], statements[i], most);
        a.said = std::move(notices);
        if (bad) a.said += (a.said.empty() ? "" : "\n") + f.message;  // (it was done: a notice after all)
        out.answers.push_back(std::move(a));
    }
    return out;
}

bool number(std::string_view s, bool* whole) {
    size_t i = s.starts_with('-') ? 1 : 0;
    if (i >= s.size()) return false;
    *whole = true;
    bool any = false;
    for (; i < s.size(); ++i) {
        if (s[i] >= '0' && s[i] <= '9') any = true;
        else if (any && (s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-')) *whole = false;
        else return false;
    }
    return any;
}

}  // namespace

SqlAnswer psql_answer(std::string_view out, std::string_view statement, u64 most) {
    SqlAnswer a;
    // What was done ("UPDATE 3", "CREATE TABLE"), on a line after the rows,
    // which a statement that only reads does not have.
    const std::string first = sql_first_word(statement);
    const bool reads = !sql_writes(statement) && (first == "select" || first == "values" || first == "table" || first == "with" || first == "show" || first == "explain" || first == "fetch");
    if (!out.empty() && out.back() == '\n') out.remove_suffix(1);
    if (!reads) {
        const size_t nl = out.rfind('\n');
        const std::string_view last = nl == std::string_view::npos ? out : out.substr(nl + 1);
        size_t words = 0;
        while (words < last.size() && ((last[words] >= 'A' && last[words] <= 'Z') || last[words] == ' ')) ++words;
        const std::string_view numbers = last.substr(words);
        if (words > 0 && last[0] != ' ' && numbers.find_first_not_of("0123456789 ") == std::string_view::npos) {
            if (!numbers.empty() && (last.starts_with("INSERT") || last.starts_with("UPDATE") || last.starts_with("DELETE") || last.starts_with("MERGE") || last.starts_with("COPY"))) {
                a.changed = 0;
                for (const char c : numbers.substr(numbers.rfind(' ') + 1)) a.changed = a.changed * 10 + (c - '0');
            }
            out = nl == std::string_view::npos ? std::string_view() : out.substr(0, nl);
        }
    }
    if (out.empty()) return a;
    // CSV, a cell with a line end in it included.
    std::vector<std::string> cells;
    std::vector<std::vector<u8>> kinds;
    auto record = [&](size_t* at) {
        cells.clear();
        std::string cell;
        bool in = false;
        size_t i = *at;
        for (; i < out.size(); ++i) {
            const char c = out[i];
            if (in) {
                if (c != '"') cell += c;
                else if (i + 1 < out.size() && out[i + 1] == '"') cell += '"', ++i;
                else in = false;
            } else if (c == '"') {
                in = true;
            } else if (c == ',') {
                cells.push_back(std::move(cell));
                cell.clear();
            } else if (c == '\n') {
                break;
            } else {
                cell += c;
            }
        }
        cells.push_back(std::move(cell));
        *at = i + 1;
    };
    size_t at = 0;
    record(&at);
    a.rows = std::make_shared<SqlTable>(cells, sql_shown(statement));
    const size_t n = cells.size();
    while (at < out.size() || (at == out.size() && out.back() == '\n')) {
        if (a.rows->rows() >= most) {
            a.cut = true;
            break;
        }
        record(&at);
        cells.resize(n);
        for (size_t c = 0; c < n; ++c) {
            bool whole = false;
            if (!cells[c].empty()) a.rows->saw(c, number(cells[c], &whole) ? (whole ? 1 : 2) : 4);
        }
        a.rows->add(cells);
    }
    a.rows->done();
    return a;
}

bool psql_fault(std::string_view err, std::string_view statement, int before, SqlFault* fault, std::string* state, std::string* said) {
    *fault = {};
    state->clear(), said->clear();
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < err.size();) {
        const size_t nl = std::min(err.find('\n', at), err.size());
        lines.push_back(err.substr(at, nl - at));
        at = nl + 1;
    }
    bool found = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        // "ERROR:  42703: column "nme" does not exist" (the word in the server's language)
        const std::string_view l = lines[i];
        const size_t colon = l.find(":  ");
        if (colon == std::string_view::npos || l.size() < colon + 10 || l[colon + 8] != ':' || l.substr(0, colon).find(' ') != std::string_view::npos) continue;
        const std::string_view code = l.substr(colon + 3, 5);
        if (code.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string_view::npos) continue;
        std::string message(l.substr(colon + 10));
        const std::string_view word = l.substr(0, colon);
        const bool notice = code.starts_with("00") || code.starts_with("01") || code.starts_with("02") || word == "NOTICE" || word == "WARNING" || word == "INFO" || word == "LOG" || word.starts_with("DEBUG");
        std::string hint;
        i64 line = -1;
        size_t quoted = 0, caret = 0;
        std::string_view shown;
        size_t k = i + 1;
        for (; k < lines.size(); ++k) {
            const std::string_view m = lines[k];
            if (m.starts_with("LINE ")) {
                line = 0;
                size_t p = 5;
                for (; p < m.size() && m[p] >= '0' && m[p] <= '9'; ++p) line = line * 10 + (m[p] - '0');
                quoted = p + 2;
                shown = m.substr(std::min(quoted, m.size()));
                if (k + 1 < lines.size() && lines[k + 1].find('^') != std::string_view::npos && lines[k + 1].find_first_not_of(" ^") == std::string_view::npos) caret = lines[++k].find('^');
            } else if (m.starts_with("HINT:  ")) {
                hint = std::string(m.substr(7));
            } else if (m.starts_with("DETAIL:  ") || m.starts_with("CONTEXT:  ") || m.starts_with("QUERY:  ") || m.starts_with("LOCATION:  ") || m.starts_with("SCHEMA NAME:") ||
                       m.starts_with("TABLE NAME:") || m.starts_with("COLUMN NAME:") || m.starts_with("DATATYPE NAME:") || m.starts_with("CONSTRAINT NAME:")) {
                if (m.starts_with("DETAIL:  ") && !notice) hint = std::string(m.substr(9)) + (hint.empty() ? "" : " " + hint);
            } else if (const size_t c = m.find(":  "); c != std::string_view::npos && m.size() > c + 9 && m[c + 8] == ':' && m.substr(0, c).find(' ') == std::string_view::npos) {
                break;
            }
        }
        i = k - 1;
        if (notice) {
            *said += (said->empty() ? "" : "\n") + message;
            continue;
        }
        // (A statement fails once, at its end: one before was a notice, its word in a language not known here.)
        if (found) *said += (said->empty() ? "" : "\n") + fault->message, *fault = {};
        found = true;
        *state = std::string(code);
        fault->message = message + (hint.empty() ? "" : ". " + hint);
        if (line < 0 || caret < quoted) continue;
        // Its line in the statement, and what psql shows of that line (cut to
        // 60 columns or so, "..." at the ends, tabs as spaces) found in it.
        line -= before + 1;
        size_t from = 0;
        while (line > 0 && from < statement.size()) {
            const size_t nl = statement.find('\n', from);
            if (nl == std::string_view::npos) break;
            from = nl + 1, --line;
        }
        if (line != 0) continue;
        std::string whole(statement.substr(from, statement.find('\n', from) - from));
        for (char& c : whole)
            if (c == '\t' || c == '\r') c = ' ';
        size_t cut = 0;  // (columns of "..." before)
        if (shown.starts_with("...") && !whole.starts_with(shown.substr(0, 4))) cut = 3;
        std::string_view piece = shown.substr(cut);
        if (piece.ends_with("...") && whole.find(piece) == std::string::npos) piece.remove_suffix(3);
        while (!piece.empty() && piece.back() == ' ') piece.remove_suffix(1);
        const size_t in = whole.find(piece);
        if (in == std::string::npos) continue;
        // (The caret counts columns: a wide character is two.)
        size_t cols = caret - quoted, b = 0;
        if (cols < cut) continue;
        cols -= cut;
        const std::string_view after = std::string_view(whole).substr(in);
        while (cols > 0 && b < after.size()) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(after.data()) + b, after.size() - b);
            b += d.len;
            cols -= std::min<size_t>(cols, cp_width(d.cp));
        }
        fault->from = from + in + b;
        if (fault->from >= statement.size())  // ("at end of input": its last word)
            for (const SqlToken& t : sql_tokens(statement))
                if (t.kind != SqlToken::kComment) fault->from = t.a;
        fault->to = sql_token_end(statement, fault->from);
    }
    return found;
}

constinit const SqlKind kPostgresKind = {
    .name = "PostgreSQL", .program = "psql", .pick = "A PostgreSQL database", .typed = "postgresql://", .example = "postgresql://user@host:5432/database", .dialect = {kFunctions, kStatements, true},
    .starter = "SELECT table_schema, table_name, table_type FROM information_schema.tables\nWHERE table_schema NOT IN ('pg_catalog', 'information_schema') ORDER BY 1, 2;",
    .owns = owns, .shown = shown, .reaches = reaches, .look = look, .run = run,
};

}  // namespace blit
