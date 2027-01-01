// The one filter language (src/agentcore/fieldfilter.hpp) in every view that
// has it: the same twenty filters over the same eight rows as a table, a
// JSON log, a capture's packets, an MPI rank's output and a recorded run
// held against a specification, which must all give the same rows; what each
// says of a wrong one; and what is each view's own.
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "fieldfilter.hpp"
#include "json.hpp"
#include "logtable.hpp"
#include "mpioutput.hpp"
#include "pcapfields.hpp"
#include "pcapfile.hpp"
#include "pcapfilter.hpp"
#include "rowtable.hpp"
#include "specrun.hpp"
#include "table.hpp"
#include "termblocks.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// ---------------------------------------------------------------- the rows

struct Row {
    char kind;  // u: UDP, t: TCP, a: ARP
    int ttl, port;
    const char* data;
};
static const std::vector<Row> kRows = {
    {'u', 64, 53, "login ada"},  {'u', 128, 53, "login bob"},     {'t', 64, 80, "GET /index"}, {'t', 255, 443, ""},
    {'u', 64, 5000, "error timeout"}, {'u', 32, 5001, "Timeout again"}, {'t', 1, 80, "POST /login"}, {'a', 0, 0, ""},
};
// Each row's fields, by the names a capture has for them ("": it has none).
static const std::vector<std::string> kNames = {"ip.src", "ip.ttl", "udp.dstport", "tcp.dstport", "data"};
static std::vector<std::string> values(const Row& r) {
    if (r.kind == 'a') return {"", "", "", "", ""};
    return {"192.0.2." + std::to_string(r.ttl), std::to_string(r.ttl), r.kind == 'u' ? std::to_string(r.port) : "", r.kind == 't' ? std::to_string(r.port) : "", r.data};
}

static std::string packet(const Row& r) {
    std::string b(12, '\2');
    const auto u16be = [&](int v) { b += static_cast<char>(v >> 8), b += static_cast<char>(v); };
    if (r.kind == 'a') {
        u16be(0x0806), u16be(1), u16be(0x0800), u16be(0x0604), u16be(1);
        return b + std::string(20, '\3');
    }
    const std::string data = r.data;
    const int head = r.kind == 'u' ? 8 : 20;
    u16be(0x0800), u16be(0x4500), u16be(20 + head + static_cast<int>(data.size())), u16be(1), u16be(0);
    b += static_cast<char>(r.ttl), b += static_cast<char>(r.kind == 'u' ? 17 : 6), u16be(0);
    b += std::string("\xC0\x00\x02", 3) + static_cast<char>(r.ttl), b += "\xC6\x33\x64\x14";
    u16be(40000), u16be(r.port);
    if (r.kind == 'u') u16be(8 + static_cast<int>(data.size())), u16be(0);
    else b += std::string(8, '\0'), u16be(0x5018), u16be(1000), u16be(0), u16be(0);
    return b + data;
}

// ---------------------------------------------------------------- each view's rows that pass

using View = std::function<std::string(const std::string& typed)>;

static void put(std::string* out, size_t row) { *out += (out->empty() ? "" : " ") + std::to_string(row); }

static std::string csv() {
    std::string s;
    for (const std::string& n : kNames) s += (s.empty() ? "" : ",") + n;
    for (const Row& r : kRows) {
        s += "\n";
        bool first = true;
        for (const std::string& v : values(r)) s += (std::exchange(first, false) ? "" : ",") + v;
    }
    return s + "\n";
}

static std::string in_table(const std::string& typed) {
    std::string why, out;
    const auto t = CsvSource::from_bytes(csv(), "t.csv", {}, {}, &why);
    TableFilter f;
    if (!TableFilter::parse_rows(t->columns(), typed, &f, &why)) return "error: " + why;
    for (const u32 r : table_filter(*t, {f}, {})) put(&out, r + 1);
    return out;
}

// As a feature hands them to the table tab (rowtable.hpp), some added later:
// the rows that pass, by their IDs.
static std::string in_given_rows(const std::string& typed) {
    std::vector<TableColumn> cols;
    for (size_t i = 0; i < kNames.size(); ++i) cols.push_back({kNames[i], i && i < 4 ? ColType::kInt : ColType::kText, 0});
    std::vector<TableRow> first, more;
    for (size_t i = 0; i < kRows.size(); ++i) (i < 5 ? first : more).push_back({100 + i, values(kRows[i])});
    const auto t = RowTable(cols, std::move(first)).with(std::move(more));
    TableFilter f;
    std::string why, out;
    if (!TableFilter::parse_rows(t->columns(), typed, &f, &why)) return "error: " + why;
    for (const u32 r : table_filter(*t, {f}, {})) put(&out, t->id(r) - 99);
    return out;
}

static std::string json_line(const Row& r) {
    std::string s = "{\"msg\":\"seen\"";
    const std::vector<std::string> v = values(r);
    for (size_t i = 0; i < v.size(); ++i)
        if (!v[i].empty()) s += ",\"" + kNames[i] + "\":" + (i == 0 || i == 4 ? json::quoted(v[i]) : v[i]);
    return s + "}";
}

static std::string in_log(const std::string& typed) {
    std::string why, out;
    LogFilter f;
    if (!log_filter_read(typed, &f, &why)) return "error: " + why;
    for (size_t i = 0; i < kRows.size(); ++i) {
        LogEntry e;
        if (!log_json_line(json_line(kRows[i]), &e)) return "no JSON";
        if (log_filter_takes(f, e)) put(&out, i + 1);
    }
    return out;
}

static std::string in_capture(const std::string& typed) {
    std::string why, out;
    const auto f = PcapFilter::read(typed, &why);
    if (!f) return "error: " + why;
    for (size_t i = 0; i < kRows.size(); ++i) {
        const std::string bytes = packet(kRows[i]);
        PcapPacket p;
        p.link = 1, p.len = static_cast<u32>(bytes.size()), p.bytes = bytes, p.timed = true;
        PcapLayers l;
        pcap_dissect(1, bytes, p.len, f->checks(), &l);
        if (f->pass(i, p, l, 0)) put(&out, i + 1);
    }
    return out;
}

// A row as a program prints it.
static std::string printed(const Row& r) {
    std::string s = "seen";
    const std::vector<std::string> v = values(r);
    for (size_t i = 0; i < v.size(); ++i)
        if (!v[i].empty()) s += " " + kNames[i] + (i == 4 ? "=\"" + v[i] + "\"" : "=" + v[i]);
    return s;
}

static std::string in_ranks(const std::string& typed) {
    std::string why, out;
    MpiFilter f;
    if (!mpi_filter(typed, &f, &why)) return "error: " + why;
    MpiOutput o;
    for (size_t i = 0; i < kRows.size(); ++i) o.add("[1," + std::to_string(i) + "]<stdout>: " + printed(kRows[i]), false);
    for (size_t i = 0; i < o.lines().size(); ++i)
        if (f.takes(o.lines()[i])) put(&out, i + 1);
    return out;
}

static std::string recorded(const std::string& typed, bool as_json) {
    SpecSteps steps;
    std::vector<BuildProblem> wrong;
    if (!spec_steps_read("spec = \"a.qnt\"\n[[step]]\nwhen = " + json::quoted(typed) + "\ndoes = \"seen\"\n", &steps, &wrong) || !wrong.empty()) return "error: " + (wrong.empty() ? std::string("not read") : wrong[0].message);
    std::string log, out;
    for (const Row& r : kRows) log += (as_json ? json_line(r) : printed(r)) + "\n";
    SpecRecorded got;
    spec_run_log(steps, "quint", log, &got);
    for (const SpecEvent& e : got.events) put(&out, e.is.at);
    return out;
}
static std::string in_run(const std::string& typed) { return recorded(typed, true); }
static std::string in_printed_run(const std::string& typed) { return recorded(typed, false); }

static const std::vector<std::pair<const char*, View>> kViews = {
    {"a table", in_table}, {"rows a feature gives", in_given_rows}, {"a log", in_log}, {"a capture", in_capture}, {"rank output", in_ranks}, {"a recorded run", in_run}, {"a recorded run's plain lines", in_printed_run}};

static void same_rows() {
    const std::vector<std::pair<const char*, const char*>> twenty = {
        {"udp.dstport == 53", "1 2"},
        {"udp.dstport!=53", "3 4 5 6 7 8"},
        {"ip.ttl > 64", "2 4"},
        {"ip.ttl<=64 and udp.dstport>=5000", "5 6"},
        {"udp.dstport=53 or tcp.dstport=80", "1 2 3 7"},
        {"not udp.dstport = 53", "3 4 5 6 7 8"},
        {"!(udp.dstport == 53 || tcp.dstport == 80) && ip.ttl > 0", "4 5 6"},
        {"udp.dstport != null", "1 2 5 6"},
        {"tcp.dstport = null", "1 2 5 6 8"},
        {"login", "1 2 7"},
        {"login !bob", "1 7"},
        {"\"login ada\"", "1"},
        {"TIMEOUT", "5 6"},
        {"data ~ ^login", "1 2"},
        {"data~Timeout", "6"},
        {"data !~ login", "3 4 5 6 8"},
        {"data contains LOG", "1 2 7"},
        {"data ~ ^(get|post)\\s/", "3 7"},
        {"(login or timeout) and ip.ttl < 64", "6 7"},
        {"udp.dstport == 0x35 ip.src == 192.0.2.64 or tcp.dstport < 100 and not ip.ttl >= 2", "1 7"},
    };
    check("twenty of them", std::to_string(twenty.size()), "20");
    for (const auto& [typed, rows] : twenty)
        for (const auto& [name, view] : kViews) check(std::string(typed) + " in " + name, view(typed), rows);
}

static void wrong_ones() {
    const std::vector<std::pair<const char*, const char*>> wrong = {
        {"ip.ttl >", "ip.ttl: no value to compare with"},
        {"(login", "A ( with no )"},
        {"login or", "Something is to come at the end"},
        {"or login", "Not expected here: or login"},
        {"&& login", "Not expected here: && login"},
        {"> 5", "> comes after a field's name"},
        {"data ~ (", "not a regular expression: ("},
        {"ip.ttl > null", "null is neither more nor less than a number"},
        {"\"\"", "Nothing in the quotes to look for"},
        {"data contains", "data contains what?"},
    };
    for (const auto& [typed, why] : wrong)
        for (const auto& [name, view] : kViews) check(std::string("wrong: ") + typed + " in " + name, view(typed), std::string("error: ") + (std::string_view(name).starts_with("a recorded") ? "when: " : "") + why);
    std::string deep(5000, '(');
    for (const auto& [name, view] : kViews) check(std::string("nested without end in ") + name, view(deep).ends_with("Too many brackets and nots") ? "said" : view(deep), "said");
    // Where the names are known, one that is none.
    check("no such column", in_table("ttl > 5"), "error: No column is called ttl. There are ip.src, ip.ttl, udp.dstport, tcp.dstport, data");
    check("no such field of a packet", in_capture("ip.tll > 5"), "error: No field is called ip.tll (ip.ttl?)");
    check("a bracket too many", in_table("(login))"), "error: Not expected here: )");
}

// ---------------------------------------------------------------- what is each view's own

static std::string csv_rows(const std::string& text, const std::string& typed) {
    std::string why, out;
    const auto t = CsvSource::from_bytes(text, "t.csv", {}, {}, &why);
    TableFilter f;
    if (!TableFilter::parse_rows(t->columns(), typed, &f, &why)) return "error: " + why;
    for (const u32 r : table_filter(*t, {f}, {})) put(&out, r + 1);
    return out;
}

static void tables() {
    const std::string text = "Level,unit price,id,note\nWARN,3,9007199254740993,a\ninfo,20,9007199254740992,null\nError,,1,\"say \"\"null\"\"\"\nfatal,x,2,\n";
    check("levels by how serious", csv_rows(text, "level >= warning"), "1 3 4");
    check("a level alone", csv_rows(text, "level = err"), "3");
    check("a name in quotes", csv_rows(text, "\"unit price\" > 2"), "1 2");
    check("a number asked for: text is neither", csv_rows(text, "\"unit price\" < 100"), "1 2");
    check("64-bit numbers one apart", csv_rows(text, "id = 9007199254740993"), "1");
    check("empty, null and NaN", csv_rows(text, "note = null"), "2 4");
    check("null in quotes is the word", csv_rows(text, "note = \"null\""), "2");
    check("words after a column", csv_rows(text, "id lt 3 and level is fatal"), "4");
}

static void ranks() {
    const auto said = [](const std::string& typed) {
        MpiFilter f;
        std::string why, out;
        if (!mpi_filter(typed, &f, &why)) return "error: " + why;
        MpiOutput o;
        for (const char* l : {"[1,0]<stdout>: step 1 loss = 0.5", "[1,1]<stdout>: step 1 loss = nan", "[1,2]<stdout>: Error at 3rd step", "prterun: note", "[1,12]<stdout>: loss=2e3, done"}) o.add(l, false);
        for (size_t i = 0; i < o.lines().size(); ++i)
            if (f.takes(o.lines()[i])) put(&out, i + 1);
        return out;
    };
    check("ranks, as ever", said("0,2-5"), "1 3");
    check("ranks and a text", said("rank 1-2 error"), "3");
    check("ranks and a field it prints", said("0-12 loss > 0.1"), "1 5");
    check("the rank as a field", said("rank >= 2 or loss = null"), "2 3 4 5");
    check("the launcher's lines are of no rank", said("rank = null"), "4");
    check("the line itself", said("text ~ ^step.*nan$"), "2");
    check("a number with letters is text", said("3rd step"), "3");
    check("ranks, then what cannot follow", said("1 or 2"), "error: Not expected here: or 2");
}

static void logs() {
    const auto takes = [](const char* typed, const char* line) {
        LogFilter f;
        std::string why;
        if (!log_filter_read(typed, &f, &why)) return "error: " + why;
        LogEntry e;
        if (!log_json_line(line, &e)) e.message = line, e.process = "sshd", e.pid = 7, e.level = kLogError;
        return std::string(log_filter_takes(f, e) ? "yes" : "no");
    };
    // What was typed before there was more than terms that all hold.
    check("a sentence is its words", takes("service is down", R"({"msg":"the service is down"})"), "yes");
    check("a call", takes("main() foo(a)", "in main() of foo(a)"), "yes");
    check("a face", takes(":)", "done :)"), "yes");
    check("a pattern with brackets", takes("(path~^/(api|v[0-9)]+)$)", R"j({"path":"/v2)"})j"), "yes");
    check("a backslash in quotes", takes("path=\"C:\\new\"", R"({"path":"C:\\new"})"), "yes");
    check("<init> is text", takes("<init>", "at Foo.<init>"), "yes");
    check("either case, by a pattern with no capital", takes("path~^/API", R"({"path":"/api"})"), "no");
    check("a pattern with none", takes("path~^/api", R"({"path":"/API"})"), "yes");
    // A system log's own, and what a plain line prints.
    check("a process", takes("process=sshd pid=7 level>=error", "refused"), "yes");
    check("a process by its name alone", takes("SSHD", "refused"), "yes");
    check("logfmt", takes("status>=500 path~^/api", "path=/api/v2 status=503"), "yes");
    check("and not", takes("status>=500 and not path~^/api", "path=/api/v2 status=503"), "no");
}

static void commands() {
    const auto takes = [](const char* typed, const char* line) {
        std::string why;
        const auto f = TermFilter::make(typed, &why);
        return !f ? "error: " + why : std::string(f->matches(line) ? "yes" : "no");
    };
    check("a command's output", takes("error and not size=0", "an Error, size=3"), "yes");
    check("and not", takes("error and not size=0", "an Error, size=0"), "no");
    check("a pattern between slashes", takes("/^\\s*(error|warning):/", "  Warning: x"), "yes");
    check("with a capital", takes("/Error/", "an error"), "no");
    check("one that is none", takes("/(/", ""), "error: not a regular expression: (");
}

static void patterns() {
    const auto is = [](const char* pattern, const char* text) { return Regex(pattern, Regex::kFilter).search(text) ? "yes" : "no"; };
    check("a word's ends", std::string(is("\\<ada\\>", "Ada l")) + is("\\<ada\\>", "madam ada1"), "yesno");
    check("an escape's letter is no capital", is("^\\S+$", "ABC"), "yes");
    check("a set, either case", is("^[a-c]+$", "ABC"), "yes");
    check("\\C: as it is typed", is("abc\\C", "ABC"), "no");
    check("\\c: either", is("ABC\\c", "abc"), "yes");
    check("elsewhere", regex_filter_elsewhere("\\<ada\\>\\d") + " " + regex_filter_elsewhere("A\\.b") + " " + regex_filter_elsewhere("ab\\C"), "(?is)\\bada\\b\\d (?s)A\\.b (?s)ab");
    check("a highlight query's are as they were", std::string(Regex("abc").search("ABC") ? "yes" : "no") + (Regex("\\<a").search("<a") ? "yes" : "no"), "noyes");
}

int main() {
    same_rows();
    wrong_ones();
    tables();
    ranks();
    logs();
    commands();
    patterns();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::puts("the filter language: all right");
    return 0;
}
