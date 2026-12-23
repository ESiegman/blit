#include "svchecks.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <map>

#include "json.hpp"
#include "strutil.hpp"
#include "svregress.hpp"
#include "svtrigger.hpp"

namespace blit {

namespace {

constexpr size_t kNone = static_cast<size_t>(-1);

std::string_view trimmed(std::string_view s) { return str_trim(s, " \t\r"); }

// The text's lines (Questa's transcript has "# " before each).
std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    for (size_t p = 0; p < text.size();) {
        size_t nl = text.find('\n', p);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(p, nl - p);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        if (l.starts_with("# ") || l == "#") l.remove_prefix(std::min<size_t>(2, l.size()));
        out.push_back(l);
        p = nl + 1;
    }
    return out;
}

std::vector<std::string_view> words_of(std::string_view s) {
    std::vector<std::string_view> out;
    for (size_t i = 0; i < s.size();) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
        const size_t b = i;
        while (i < s.size() && s[i] != ' ' && s[i] != '\t') ++i;
        if (i > b) out.push_back(s.substr(b, i - b));
    }
    return out;
}

bool count_of(std::string_view w, u32* n) {
    if (w.empty() || w.size() > 18 || !std::ranges::all_of(w, [](unsigned char c) { return std::isdigit(c) != 0; })) return false;
    *n = static_cast<u32>(std::min<unsigned long long>(std::strtoull(std::string(w).c_str(), nullptr, 10), 0xFFFFFFFFull));
    return true;
}

std::string last_name(std::string_view path) {
    // (the last dot outside an escaped name, "\a.b ")
    const size_t esc = path.rfind('\\');
    const size_t dot = path.rfind('.', esc == std::string_view::npos ? path.size() : esc);
    return std::string(trimmed(dot == std::string_view::npos ? path : path.substr(dot + 1)));
}

// "/tb/dut/a_ok" as "tb.dut.a_ok".
std::string dotted(std::string_view p) {
    if (p.starts_with("/")) p.remove_prefix(1);
    std::string out(trimmed(p));
    for (char& c : out)
        if (c == '/') c = '.';
    return out;
}

std::string place_key(const std::string& file, u32 line) { return std::string(path_base(file)) + ":" + std::to_string(line); }

// Rows by their paths, for the readers: the same one's counts are the most a table says (Questa prints some twice).
struct Rows {
    std::vector<AssertRow> rows;
    std::map<std::string, size_t, std::less<>> at;
    AssertRow& row(const std::string& path, const std::string& name) {
        const auto [it, fresh] = at.try_emplace(path + "\n" + name, rows.size());
        if (fresh) {
            rows.emplace_back();
            rows.back().path = path, rows.back().name = name;
        }
        return rows[it->second];
    }
};

void counts(AssertRow& r, u32 fails, u32 passes) {
    r.fails = std::max(r.fails, fails), r.passes = std::max(r.passes, passes), r.counted = true;
}

// ---------------------------------------------------------------- Verilator

// A name as Verilator writes one: "__05F" is a _, "__DOT__" a dot.
std::string unmangled(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s.substr(i).starts_with("__DOT__")) {
            out += '.', i += 7;
        } else if (s.substr(i).starts_with("__0") && i + 4 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 3])) && std::isxdigit(static_cast<unsigned char>(s[i + 4]))) {
            out += static_cast<char>(std::strtoul(std::string(s.substr(i + 3, 2)).c_str(), nullptr, 16)), i += 5;
        } else {
            out += s[i++];
        }
    }
    return out;
}

// coverage.dat's user points: "C '\1f\2tb.sv\1l\2 12 ... \1o\2 LABEL\1h\2 tb.u*.LABEL' 5".
void read_verilator(const std::vector<std::string_view>& lines, CheckResults* out) {
    if (lines.empty() || lines[0].find("SystemC::Coverage") == std::string_view::npos) return;
    Rows rows;
    for (const std::string_view l : lines) {
        const size_t close = l.rfind('\'');
        if (!l.starts_with("C '") || close <= 3) continue;
        const std::string_view body = l.substr(3, close - 3);
        std::map<std::string_view, std::string_view> kv;
        for (size_t i = 0; i < body.size();) {
            const size_t k = body.find('\x01', i), v = k == std::string_view::npos ? k : body.find('\x02', k);
            if (v == std::string_view::npos) break;
            const size_t e = std::min(body.size(), body.find('\x01', v));
            kv[body.substr(k + 1, v - k - 1)] = body.substr(v + 1, e - v - 1);
            i = e;
        }
        if (!kv["page"].starts_with("v_user")) continue;
        std::string label = unmangled(kv["o"]), scope = unmangled(kv["h"]);
        if (label.empty() || label.find('.') != std::string::npos) continue;
        if (scope.starts_with("TOP.")) scope.erase(0, 4);
        if (scope.ends_with("." + label)) scope.resize(scope.size() - label.size() - 1);
        u32 hits = 0, line = 0;
        count_of(trimmed(l.substr(close + 1)), &hits);
        count_of(kv["l"], &line);
        const std::string file(kv["f"]);
        const std::string place = place_key(file, line);
        std::string name = label;
        u32 last = 0;
        const bool named = label.starts_with(kTriggerLabel), nameless = label.starts_with(kTriggerNameless);
        if (named) {
            name = label.substr(kTriggerLabel.size());
            if (scope.ends_with("." + name)) scope.resize(scope.size() - name.size() - 1);  // (an immediate one's own block)
        } else if (nameless || label == "cover") {
            name = place;
            u32 more = 0;
            if (nameless && count_of(label.substr(label.rfind('_') + 1), &more) && more) last = line + more;
        }
        AssertRow& r = rows.row(name == place ? scope : scope.empty() ? name : scope + "." + name, name);
        r.file = file, r.line = line, r.last = last, r.counted = true;
        r.cover = !named && !nameless;
        r.every = r.path.find('*') != std::string::npos;
        r.passes += hits;
    }
    out->rows.insert(out->rows.end(), rows.rows.begin(), rows.rows.end());
}

// ---------------------------------------------------------------- Questa

// The tables of `coverage report -assert` and -directive (and `assertion
// report`): under "Name  File(Line)  Failure  Pass ..." and a line of
// dashes, "/tb/a_ok  tb.sv(12)  0  10 ..."; a long name or place has a line
// of its own, what follows it on the next. A cover's are "NAME UNIT TYPE
// LANG tb.sv(12) HITS Covered".
void read_questa(const std::vector<std::string_view>& lines, CheckResults* out) {
    Rows rows;
    bool table = false, covers = false;
    std::string name, file;
    u32 line = 0;
    bool placed = false;
    for (const std::string_view l : lines) {
        if (l.starts_with("Name ") && l.find("File(Line)") != std::string_view::npos) {
            table = true, placed = false, name.clear();
            covers = l.find("Hits") != std::string_view::npos;
            continue;
        }
        if (!table || l.starts_with("---")) continue;
        const std::string_view t = trimmed(l);
        if (t.empty() || t.starts_with("===") || t.starts_with("TOTAL ") || t.starts_with("Total ")) {
            table = false;
            continue;
        }
        if (name.empty() && l.starts_with(" ")) continue;  // (the heading's second line)
        std::string_view rest = t;
        if (!l.starts_with(" ")) {
            // (an escaped name has its space in it: "/\top#dut /a_ok")
            size_t e = 0;
            while (e < rest.size() && !(rest[e] == ' ' && !(e + 1 < rest.size() && rest[e + 1] == '/' && rest.substr(0, e).find('\\') != std::string_view::npos))) ++e;
            name = dotted(rest.substr(0, e));
            rest = trimmed(rest.substr(e));
            placed = false;
        }
        if (!placed && !rest.empty()) {
            // (the place: the word that ends "(12)", a path with spaces in it from the line's start)
            for (size_t open = rest.find('('); open != std::string_view::npos && !placed; open = rest.find('(', open + 1)) {
                const size_t close = rest.find(')', open);
                if (close == std::string_view::npos || !count_of(rest.substr(open + 1, close - open - 1), &line)) continue;
                std::string_view f = rest.substr(0, open);
                if (covers && f.find("  ") != std::string_view::npos) f = trimmed(f.substr(f.rfind("  ")));
                if (covers) {
                    const std::vector<std::string_view> w = words_of(f);
                    if (w.size() > 1) f = w.back();
                }
                file = std::string(trimmed(f));
                rest = trimmed(rest.substr(close + 1));
                placed = true;
            }
            if (!placed) continue;
        }
        const std::vector<std::string_view> w = words_of(rest);
        u32 a = 0, b = 0;
        if (name.empty() || w.empty() || !count_of(w[0], &a)) continue;
        if (!covers && (w.size() < 2 || !count_of(w[1], &b))) continue;
        AssertRow& r = rows.row(name, last_name(name));
        r.file = file, r.line = line, r.cover = covers;
        counts(r, covers ? 0 : a, covers ? a : b);
        name.clear(), placed = false;
    }
    out->rows.insert(out->rows.end(), rows.rows.begin(), rows.rows.end());
}

// ---------------------------------------------------------------- VCS, Xcelium

// VCS's `-assert summary`: "\"tb.dut.a_ok\", 60 attempts, 58 successes, 0 failures, 2 incompletes".
void read_vcs(const std::vector<std::string_view>& lines, CheckResults* out) {
    Rows rows;
    for (const std::string_view l : lines) {
        const size_t q = l.rfind("\", ");
        if (!l.starts_with("\"") || q == std::string_view::npos || q < 2 || l.find(" attempts, ", q) == std::string_view::npos) continue;
        const std::string path(l.substr(1, q - 1));
        u32 passes = 0, fails = 0;
        bool said = false;
        const std::vector<std::string_view> w = words_of(l.substr(q + 3));
        for (size_t k = 0; k + 1 < w.size(); k += 2) {
            u32 n = 0;
            if (!count_of(w[k], &n)) break;
            if (w[k + 1].starts_with("success")) passes = n, said = true;
            else if (w[k + 1].starts_with("match")) passes = n, said = true;
            else if (w[k + 1].starts_with("failure")) fails = n;
        }
        if (said) counts(rows.row(path, last_name(path)), fails, passes);
    }
    out->rows.insert(out->rows.end(), rows.rows.begin(), rows.rows.end());
}

// Xcelium's `assertion -summary`: under "Disabled Finish Failed   Assertion
// Name", "1  4  0   tb.dut.a_ok" (its columns in the heading's order).
void read_xcelium(const std::vector<std::string_view>& lines, CheckResults* out) {
    Rows rows;
    size_t finish = kNone, failed = kNone, columns = 0;
    for (const std::string_view l : lines) {
        const std::vector<std::string_view> w = words_of(l);
        if (l.find("Finish") != std::string_view::npos && l.find("Assertion Name") != std::string_view::npos) {
            finish = failed = kNone, columns = w.size() - 2;
            for (size_t k = 0; k < columns; ++k) {
                if (w[k].starts_with("Finish")) finish = k;
                if (w[k].starts_with("Fail")) failed = k;
            }
            continue;
        }
        if (finish == kNone || failed == kNone) continue;
        u32 passes = 0, fails = 0;
        if (w.size() <= columns || !count_of(w[finish], &passes) || !count_of(w[failed], &fails)) {
            finish = kNone;
            continue;
        }
        const std::string path(trimmed(l.substr(static_cast<size_t>(w[columns].data() - l.data()))));
        AssertRow& r = rows.row(path, last_name(path));
        counts(r, fails, passes);
        r.cover = r.name.starts_with("__cover");  // (as it names a cover without a label)
    }
    out->rows.insert(out->rows.end(), rows.rows.begin(), rows.rows.end());
}

// ---------------------------------------------------------------- GHDL

// --psl-report's JSON: {"details": [{"directive", "name", "file", "line",
// "finished-count", "started-count", "status"}]}. An assertion's
// started-count is the cycles it was looked at in, triggered or not: only
// one never looked at is known not to have been triggered.
void read_ghdl_psl(std::string_view text, CheckResults* out) {
    if (text.find("\"started-count\"") == std::string_view::npos) return;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return;
    for (const json::Value d : doc.root()["details"]) {
        AssertRow r;
        // (".tb(sim).dut@dut(rtl).a_ack": an entity's architecture and an instance's entity left off)
        int depth = 0;
        bool of = false;
        for (const char c : d["name"].str()) {
            if (c == '(') ++depth;
            else if (c == ')') --depth;
            else if (c == '@') of = true;
            else if (depth == 0) {
                if (c == '.') of = false;
                if (!of && !(c == '.' && r.path.empty())) r.path += c;
            }
        }
        r.name = last_name(r.path);
        r.file = std::string(d["file"].str());
        r.line = static_cast<u32>(std::max<i64>(0, d["line"].integer()));
        r.cover = d["directive"].str() == "cover";
        const u32 done = static_cast<u32>(std::max<i64>(0, d["finished-count"].integer())), started = static_cast<u32>(std::max<i64>(0, d["started-count"].integer()));
        if (r.cover) r.counted = true, r.passes = done;
        else if (d["status"].str() == "failed") r.fails = std::max(1u, done);
        else r.counted = started == 0;
        out->rows.push_back(std::move(r));
    }
}

// ---------------------------------------------------------------- OSVVM

// An AlertLogID's own counts: one with others under it has theirs in its
// errors, so what is left of them is its own; one that checks nothing of
// its own is only their parent.
void osvvm_row(Rows& rows, const std::string& path, u32 errors, u32 warnings, u32 passed, u32 under_errors, u32 under_warnings, bool parent) {
    const u32 fails = errors > under_errors ? errors - under_errors : 0, warns = warnings > under_warnings ? warnings - under_warnings : 0;
    if (!fails && !warns && !passed && (parent || path == "Default" || path == "OSVVM" || path == "Expected")) return;
    AssertRow& r = rows.row(path, last_name(path));
    counts(r, fails, passed);
    r.warns = std::max(r.warns, warns);
}

// WriteAlertYaml's file (NAME_alerts.yml): a tree of Name, Results
// {AlertCount: {Failure, Error, Warning}, PassedCount, AffirmCount} and Children.
void read_osvvm_yaml(std::string_view text, CheckResults* out) {
    if (text.find("AlertCount:") == std::string_view::npos || text.find("Children:") == std::string_view::npos) return;
    std::string js, why;
    json::Doc doc;
    if (!yaml_json(text, &js, &why) || !doc.parse(js)) return;
    Rows rows;
    auto number = [](json::Value v) { return static_cast<u32>(std::max<i64>(0, v.integer())); };
    const std::function<void(json::Value, const std::string&, int)> walk = [&](json::Value id, const std::string& above, int depth) {
        const json::Value res = id["Results"], n = res["AlertCount"];
        const std::string path = depth == 0 ? std::string() : above.empty() ? std::string(id["Name"].str()) : above + "." + std::string(id["Name"].str());
        u32 under_e = 0, under_w = 0;
        bool parent = false;
        if (depth < 64)
            for (const json::Value c : id["Children"]) {
                walk(c, path, depth + 1);
                parent = true;
                under_e += number(c["Results"]["AlertCount"]["Failure"]) + number(c["Results"]["AlertCount"]["Error"]);
                under_w += number(c["Results"]["AlertCount"]["Warning"]);
            }
        if (depth > 0 && !path.empty()) osvvm_row(rows, path, number(n["Failure"]) + number(n["Error"]), number(n["Warning"]), number(res["PassedCount"]), under_e, under_w, parent);
    };
    walk(doc.root(), {}, 0);
    out->rows.insert(out->rows.end(), rows.rows.begin(), rows.rows.end());
}

// OSVVM's log: "%% 20 ns  Alert  ERROR  in TB: Rx,  message" (and its older
// "%% Alert ERROR in Rx, message at 20 ns"), and the tree ReportAlerts
// prints after "DONE": "%%    TB  Failures: 0  Errors: 1  Warnings: 0  Passed: 6".
void read_osvvm_log(const std::vector<std::string_view>& lines, CheckResults* out) {
    struct Id {
        size_t indent;
        std::string path;
        u32 errors, warnings, passed;
    };
    std::vector<Id> tree;
    std::vector<AssertRow> alerts;
    bool done = false;
    auto after = [](std::string_view l, std::string_view key) {
        u32 n = 0;
        if (const size_t at = l.find(key); at != std::string_view::npos)
            if (const std::vector<std::string_view> w = words_of(l.substr(at + key.size())); !w.empty()) count_of(w[0], &n);
        return n;
    };
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string_view l = lines[i];
        if (!l.starts_with("%%")) continue;
        l.remove_prefix(2);
        const std::vector<std::string_view> w = words_of(l);
        const size_t alert = static_cast<size_t>(std::ranges::find(w, std::string_view("Alert")) - w.begin());
        if (alert <= 2 && alert + 2 < w.size()) {
            const std::string_view sev = w[alert + 1];
            if (sev != "ERROR" && sev != "FAILURE" && sev != "WARNING") continue;
            size_t from = static_cast<size_t>(w[alert + 1].data() - l.data()) + sev.size();
            std::string_view rest = trimmed(l.substr(from));
            AssertRow r;
            r.name = "Default";
            if (rest.starts_with("in ")) {
                const size_t comma = rest.find(',');
                std::string_view id = trimmed(rest.substr(3, comma == std::string_view::npos ? comma : comma - 3));
                rest = comma == std::string_view::npos ? std::string_view() : trimmed(rest.substr(comma + 1));
                r.name = std::string(id);
                if (const size_t colon = id.find(": "); colon != std::string_view::npos) r.name = std::string(id.substr(0, colon)) + "." + std::string(trimmed(id.substr(colon + 2)));
            }
            std::string time;
            if (alert == 2) time = std::string(w[0]) + " " + std::string(w[1]);
            else if (const size_t at = rest.rfind(" at "); at != std::string_view::npos) time = std::string(trimmed(rest.substr(at + 4))), rest = trimmed(rest.substr(0, at));
            r.path = r.name, r.name = last_name(r.path);
            const auto same = std::ranges::find(alerts, r.path, &AssertRow::path);
            AssertRow& to = same == alerts.end() ? alerts.emplace_back(r) : *same;
            if (sev == "WARNING") ++to.warns;
            else {
                if (!to.fails++) to.message = std::string(rest), to.at = static_cast<u32>(i + 1);
                to.times.push_back(time);
            }
            continue;
        }
        if (l.find(" DONE ") != std::string_view::npos) {
            done = true, tree.clear();
            continue;
        }
        const size_t counts_at = l.find("Failures: ");
        if (!done || counts_at == std::string_view::npos || l.find("Passed: ") == std::string_view::npos) continue;
        const size_t indent = l.find_first_not_of(' ');
        if (indent >= counts_at) continue;
        Id id{indent, std::string(trimmed(l.substr(0, counts_at))), after(l, "Failures: ") + after(l, "Errors: "), after(l, "Warnings: "), after(l, "Passed: ")};
        for (size_t k = tree.size(); k-- > 0;)
            if (tree[k].indent < indent) {
                id.path = tree[k].path + "." + id.path;
                break;
            }
        tree.push_back(std::move(id));
    }
    Rows rows;
    for (size_t k = 0; k < tree.size(); ++k) {
        u32 e = 0, warn = 0;
        bool parent = false;
        for (size_t c = k + 1; c < tree.size() && tree[c].indent > tree[k].indent; ++c)
            if (tree[c].indent == tree[k + 1].indent) e += tree[c].errors, warn += tree[c].warnings, parent = true;
        osvvm_row(rows, tree[k].path, tree[k].errors, tree[k].warnings, tree[k].passed, e, warn, parent);
    }
    // (an alert names its own and its parent alone: that of the tree whose path ends so)
    for (AssertRow& a : alerts) {
        AssertRow* to = nullptr;
        for (AssertRow& r : rows.rows)
            if (r.path == a.path || r.path.ends_with("." + a.path)) to = &r;
        if (!to) {
            rows.rows.push_back(std::move(a));
            continue;
        }
        to->message = a.message, to->times = a.times, to->at = a.at;
        to->fails = std::max(to->fails, a.fails), to->warns = std::max(to->warns, a.warns);
    }
    out->rows.insert(out->rows.end(), rows.rows.begin(), rows.rows.end());
}

// ---------------------------------------------------------------- UVVM

// UVVM's log: a check that held is "ID_POS_ACK  20.0 ns  SCOPE   check_value(...)
// => OK. ... 'message'"; an alert is "***  ERROR #1  ***", then its time and
// scope, then what failed, on lines of their own. A check is known by its
// scope and its message, as UVVM says neither its name nor its place.
void read_uvvm(const std::vector<std::string_view>& lines, CheckResults* out) {
    Rows rows;
    bool held = false;
    std::vector<std::string_view> ls(lines.begin(), lines.end());
    // (UVVM's own prefix, C_LOG_PREFIX, which a project may change)
    bool uvvm = false;
    for (std::string_view& l : ls)
        if (l.starts_with("UVVM:")) uvvm = true, l.remove_prefix(5);
    if (!uvvm) return;
    auto message = [](const std::string& text) {
        // (the last quoted part: "Value was '1'. 'the message'")
        if (!text.ends_with("'")) return std::string();
        size_t q = text.rfind(" '");
        for (size_t dot = text.rfind(". '"); dot != std::string::npos;) {
            q = dot + 1;
            break;
        }
        return q == std::string::npos ? std::string() : text.substr(q + 2, text.size() - q - 3);
    };
    // Its columns: words apart by two spaces or more.
    auto columns = [](std::string_view l) {
        std::vector<std::string_view> c;
        l = trimmed(l);
        while (!l.empty()) {
            const size_t gap = l.find("  ");
            c.push_back(trimmed(l.substr(0, gap)));
            if (gap == std::string_view::npos) break;
            l = trimmed(l.substr(gap));
        }
        return c;
    };
    for (size_t i = 0; i < ls.size(); ++i) {
        const std::string_view t = trimmed(ls[i]);
        if (t.starts_with("ID_POS_ACK")) {
            const std::vector<std::string_view> c = columns(ls[i]);
            if (c.size() < 4) continue;
            held = true;
            std::string text;
            for (size_t k = 3; k < c.size(); ++k) text += (k > 3 ? " " : "") + std::string(c[k]);
            if (text.find("=> OK") == std::string::npos) continue;
            for (size_t k = i + 1; k < ls.size() && k < i + 6 && !text.ends_with("'") && !trimmed(ls[k]).empty() && !trimmed(ls[k]).starts_with("ID_") && !trimmed(ls[k]).starts_with("***"); ++k) text += " " + std::string(trimmed(ls[k]));
            std::string name = message(text);
            if (name.empty()) name = text.substr(0, text.find("=>"));
            AssertRow& r = rows.row(std::string(c[2]), std::string(trimmed(name)));
            ++r.passes, r.counted = true, r.worded = true;
            continue;
        }
        if (!t.starts_with("*** ") || !t.ends_with("***") || t.find(" #") == std::string_view::npos) continue;
        const std::vector<std::string_view> w = words_of(t);
        const std::string_view sev = w.size() > 1 ? w[1] : std::string_view();
        const bool warns = sev == "WARNING" || sev == "TB_WARNING" || sev == "MANUAL_CHECK";
        if (!warns && sev != "ERROR" && sev != "TB_ERROR" && sev != "FAILURE" && sev != "TB_FAILURE") continue;
        if (i + 2 >= ls.size()) break;
        const std::vector<std::string_view> c = columns(ls[i + 1]);
        std::string text;
        for (size_t k = i + 2; k < ls.size() && !trimmed(ls[k]).empty() && !trimmed(ls[k]).starts_with("==="); ++k) text += (text.empty() ? "" : " ") + std::string(trimmed(ls[k]));
        std::string name = message(text);
        if (name.empty()) name = text;
        AssertRow& r = rows.row(c.size() > 1 ? std::string(c[1]) : std::string(), name);
        r.worded = true;
        if (warns) {
            ++r.warns;
        } else {
            if (!r.fails++) r.message = text, r.at = static_cast<u32>(i + 1);
            r.times.push_back(c.empty() ? std::string() : std::string(c[0]));
        }
        i += 2;
    }
    out->every = out->every || held;
    out->rows.insert(out->rows.end(), rows.rows.begin(), rows.rows.end());
}

// ---------------------------------------------------------------- all of them

void read_failures(std::string_view text, CheckResults* out) {
    for (AssertRow& r : assert_rows(text)) out->rows.push_back(std::move(r));
}

struct Reader {
    void (*text)(std::string_view, CheckResults*);
    void (*lines)(const std::vector<std::string_view>&, CheckResults*);
};
constexpr Reader kReaders[] = {
    {nullptr, read_verilator}, {nullptr, read_questa},      {nullptr, read_vcs},       {nullptr, read_xcelium}, {read_ghdl_psl, nullptr},
    {read_osvvm_yaml, nullptr}, {nullptr, read_osvvm_log}, {nullptr, read_uvvm}, {read_failures, nullptr},
};

bool part_matches(std::string_view pattern, std::string_view s) {
    // (* any run of characters)
    size_t p = 0, i = 0, star = kNone, mark = 0;
    while (i < s.size()) {
        if (p < pattern.size() && pattern[p] == '*') star = p++, mark = i;
        else if (p < pattern.size() && pattern[p] == s[i]) ++p, ++i;
        else if (star != kNone) p = star + 1, i = ++mark;
        else return false;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

}  // namespace

bool path_matches(std::string_view pattern, std::string_view path) {
    if (pattern.find('*') == std::string_view::npos) return pattern == path;
    return std::ranges::count(pattern, '.') == std::ranges::count(path, '.') && part_matches(pattern, path);
}

size_t CheckTable::find(const AssertRow& r) const {
    if (r.worded) {
        const auto it = paths_.find(r.path + "\n" + r.name);
        return it == paths_.end() ? npos : it->second;
    }
    // (at one place in the sources: the instance's own, else the one that stands for it, else one without a path)
    for (u32 line = r.line; line && !r.file.empty() && line <= std::max(r.line, r.last); ++line) {
        if (const auto at = places_.find(place_key(r.file, line)); at != places_.end()) {
            size_t loose = npos;
            for (const size_t i : at->second) {
                const AssertRow& o = rows[i];
                if (o.path == r.path && (o.path.empty() || o.name == r.name || o.every == r.every)) return i;
                if ((o.every && path_matches(o.path, r.path)) || (r.every && path_matches(r.path, o.path)) || ((o.path.empty() || r.path.empty()) && !(o.cover != r.cover && at->second.size() > 1))) loose = i;
            }
            if (loose != npos) return loose;
        }
    }
    if (r.path.empty()) return npos;
    // (The same path at another place: the line of its $error, not its own,
    // where one of the two is known to be by its label; else two assertions
    // without a label in one module.)
    auto labelled = [&](const AssertRow& o) { return o.name == r.name && (o.counted || r.counted); };
    if (const auto it = paths_.find(r.path); it != paths_.end()) {
        const AssertRow& o = rows[it->second];
        return o.line && r.line && o.line != r.line && !labelled(o) ? npos : it->second;
    }
    for (const size_t i : patterns_)
        if (labelled(rows[i]) && path_matches(rows[i].path, r.path)) return i;
    return npos;
}

void CheckTable::index(size_t i) {
    const AssertRow& r = rows[i];
    if (r.worded) {
        paths_.try_emplace(r.path + "\n" + r.name, i);
        return;
    }
    if (!r.path.empty() && paths_.try_emplace(r.path, i).second && r.every) patterns_.push_back(i);
    for (u32 line = r.line; line && !r.file.empty() && line <= std::max(r.line, r.last); ++line) {
        std::vector<size_t>& at = places_[place_key(r.file, line)];
        if (std::ranges::find(at, i) == at.end()) at.push_back(i);
    }
}

size_t CheckTable::add(const AssertRow& r) {
    const size_t i = find(r);
    if (i == npos) {
        rows.push_back(r);
        index(rows.size() - 1);
        return rows.size() - 1;
    }
    AssertRow& o = rows[i];
    if (o.path.empty() || (r.every && !o.every && !r.path.empty())) o.path = r.path, o.name = r.name, o.every = r.every;
    if (o.file.empty() || (r.counted && !o.counted && r.line)) o.file = r.file, o.line = r.line, o.last = r.last;
    o.fails = std::max(o.fails, r.fails), o.passes = std::max(o.passes, r.passes), o.warns = std::max(o.warns, r.warns);
    o.counted = o.counted || r.counted, o.cover = o.cover || r.cover;
    if (o.message.empty()) o.message = r.message;
    if (o.times.empty()) o.times = r.times;
    if (!o.at) o.at = r.at;
    index(i);
    return i;
}

CheckResults checks_read(std::string_view text) { return checks_read(std::vector<std::string>{std::string(text)}); }

CheckResults checks_read(const std::vector<std::string>& texts) {
    CheckResults all;
    for (const std::string& text : texts) {
        const std::vector<std::string_view> lines = lines_of(text);
        const size_t had = all.rows.size();
        for (const Reader& r : kReaders) r.text ? r.text(text, &all) : r.lines(lines, &all);
        if (&text != &texts.front())
            for (size_t i = had; i < all.rows.size(); ++i) all.rows[i].at = 0;  // (a line of the first's)
    }
    // Those that stand for every instance first: the instances' own failures are then theirs, added up.
    CheckTable t;
    std::ranges::stable_partition(all.rows, [](const AssertRow& r) { return r.every; });
    std::map<size_t, AssertRow> instances;
    for (const AssertRow& r : all.rows) {
        const size_t i = r.every ? CheckTable::npos : t.find(r);
        if (i == CheckTable::npos || !t.rows[i].every) {
            t.add(r);
            continue;
        }
        AssertRow& sum = instances.try_emplace(i, t.rows[i]).first->second;
        if (!sum.fails) sum.message = r.message, sum.at = r.at;
        sum.fails += r.fails, sum.warns += r.warns;
        sum.times.insert(sum.times.end(), r.times.begin(), r.times.end());
    }
    for (auto& [i, sum] : instances) t.rows[i] = std::move(sum);
    all.rows = std::move(t.rows);
    std::ranges::stable_partition(all.rows, [](const AssertRow& r) { return r.fails > 0; });
    return all;
}

}  // namespace blit
