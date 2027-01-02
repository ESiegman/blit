// Rows a feature hands to the table tab (src/editor/rowtable.hpp): a report's
// table given typed columns and an order to open in, missing values, IDs that
// stay a row's as rows are added and sorted; and where on a report the rows
// of an FPGA build's results are (fpgaresults.hpp). The tab itself:
// tests/drive/hdl.py.
#include "reportrows.hpp"
#include "rowtable.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>

#include "fpgaresults.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string types(const std::vector<TableColumn>& cols) {
    std::string out;
    for (const TableColumn& c : cols) out += (out.empty() ? "" : ",") + c.name + (c.type == ColType::kInt ? "#" : c.type == ColType::kFloat ? "." : "T");
    return out;
}

static std::string by(const std::vector<TableColumn>& cols, const TableSort& sort) {
    return sort.empty() ? "as given" : cols[sort[0].col].name + (sort[0].asc ? " up" : " down");
}

// The IDs of a table's rows in an order.
static std::string ids(const RowTable& t, const TableSort& sort, const std::string& filter = {}, u32 col = 0) {
    std::vector<u32> order;
    if (filter.empty()) {
        for (u32 r = 0; r < t.rows(); ++r) order.push_back(r);
    } else {
        TableFilter f;
        std::string why;
        if (!TableFilter::parse(col, filter, &f, &why)) return "error: " + why;
        order = table_filter(t, {f}, {});
    }
    table_sort(t, order, sort, {});
    std::string out;
    for (const u32 r : order) out += (out.empty() ? "" : " ") + std::to_string(t.id(r));
    return out;
}

static void typed() {
    ReportTable t;
    t.header = {"Site", "Used", "Util%", "Slack", ""};
    t.rows = {{"LUT", "7", "0.03", "-", "x"}, {"FF", "28", "<0.01", "NA"}, {"BRAM", "-", "", "-0.5", "y"}};
    const TableRows r = rows_of(t, "Report");
    check("columns typed by their cells, a missing one no text", types(r.columns), "SiteT,Used#,Util%.,Slack.,column 5T");
    check("opens by the least slack", by(r.columns, r.sort), "Slack up");
    const RowTable rows(r.columns, r.rows);
    check("a missing value and one that is no number: as written, last either way", rows.cell(1, 2) + " " + ids(rows, {{2, true}}) + " " + ids(rows, {{2, false}}) + " " + ids(rows, {{1, true}}), "<0.01 0 1 2 0 1 2 0 1 2");
    check("an empty cell is null", ids(rows, {}, "null", 2), "2");
    check("one that is no number passes no comparison", ids(rows, {}, "< 1", 2), "0");
    check("a filter that cannot be read says why", ids(rows, {}, ">", 2), "error: nothing to compare with");
    check("a row short of cells", "[" + rows.cell(1, 4) + "]", "[]");
    t.header = {"Resource", "Used", "%"};
    t.rows = {{"LUT", "1", "2.5"}};
    const TableRows share = rows_of(t, "");
    check("opens by the most of a share", by(share.columns, share.sort), "% down");
    t.header = {"name", "value"}, t.rows = {{"Tool", "Vivado"}};
    const TableRows words = rows_of(t, "");
    check("words: in the report's order", by(words.columns, words.sort), "as given");
}

static void added() {
    auto t = std::make_shared<RowTable>(std::vector<TableColumn>{{"n", ColType::kInt, 0}}, std::vector<TableRow>{{70, {"3"}}, {71, {"1"}}});
    const std::shared_ptr<RowTable> more = t->with({{72, {"2"}}, {90, {"9"}}});
    check("rows added: the table before as it was", ids(*t, {{0, true}}) + " | " + ids(*more, {{0, true}}), "71 70 | 71 72 70 90");
    auto none = std::make_shared<RowTable>(std::vector<TableColumn>{{"n", ColType::kInt, 0}}, std::vector<TableRow>{});
    std::shared_ptr<RowTable> many = none->with({});
    for (u64 k = 0; k < 5000; ++k) many = many->with({{k * 3, {std::to_string(k)}}});
    std::string wrong;
    for (u64 k = 0; k < many->rows(); ++k)
        if (many->id(k) != k * 3 || many->cell(k, 0) != std::to_string(k)) wrong += " " + std::to_string(k);
    check("one at a time, to an empty one", std::to_string(many->rows()) + wrong, "5000");
}

static void results(const std::string& dir) {
    FpgaResults r;
    std::map<std::string, FpgaPlace> places;
    const auto take = [&](const std::string& name) {
        std::ifstream f(dir + "/" + name);
        const std::string text(std::istreambuf_iterator<char>(f), {});
        if (fpga_results_take(name, text, &r)) fpga_results_places(name, text, r, &places);
    };
    const auto at = [&](const std::string& what) { return places.contains(what) ? places[what].file + ":" + std::to_string(places[what].line) : "nowhere"; };
    take("util.rpt"), take("timing.rpt"), take("cdc.rpt"), take("methodology.rpt"), take("power.rpt");
    check("Vivado's: a resource, the slacks, a clock", at("Slice LUTs") + " " + at("Design") + " " + at("sys_clk"), "util.rpt:35 timing.rpt:135 timing.rpt:154");
    std::vector<ReportTable> tables;
    const std::string page = fpga_results_markdown(r, nullptr, "Results", &tables);
    std::string got;
    for (const ReportTable& t : tables) {
        const TableRows rows = rows_of(t, t.name);
        got += t.name + " (" + by(rows.columns, rows.sort) + ")\n";
        if (t.header[0] != "Of")
            for (const std::vector<std::string>& row : t.rows)
                if (!places.contains(row[0])) got += "  nowhere: " + row[0] + "\n";
    }
    check("each table of the page, by what it opens, every row of it in a report", got, "Timing (WNS (ns) up)\nClocks (WNS (ns) up)\nResources (% down)\nPower (as given)\nPower by part (% down)\nClock domain crossings (Count down)\nMethodology (Count down)\n");
    // The page's entries as links, where there is something to open; the table tab's rows as they were.
    std::string asked;
    std::vector<ReportTable> plain;
    const std::string linked = fpga_results_markdown(r, nullptr, "Results", &plain, [&](std::string_view what) {
        asked += std::string(what) + " ";
        return what != "hold" && what != "use:DSP";
    });
    const auto line = [&](const std::string& start) {
        const size_t at_ = linked.find("\n" + start);
        std::string l = at_ == std::string::npos ? "none" : linked.substr(at_ + 1, linked.find('\n', at_ + 1) - at_ - 1);
        for (size_t p; (p = l.find("  ")) != std::string::npos;) l.erase(p, 1);
        return l;
    };
    check("the design's slacks", line("| Design"), "| Design | [+7.416](fpga:setup) | +0.000 | +0.280 | +0.000 | 0 |");
    check("a clock's", line("| sys_clk"), "| sys_clk | [+7.416](fpga:setup:1) | +0.000 | [+0.280](fpga:hold:1) | 100.000 | |");
    check("a resource, by its kind", line("| Slice LUTs").substr(0, 34), "| Slice LUTs | [7](fpga:use:LUT) |");
    check("one with none of its modules' use", line("| DSPs").substr(0, 12), "| DSPs | 0 |");
    check("a rule", line("| [CDC-3]"), "| [CDC-3](fpga:rule:CDC-3) | Info | 1-bit synchronized with ASYNC_REG property | 9 | |");
    check("no errors: nothing to open", linked.contains("0 errors, 0 warnings; the Problems tab has them.") ? "" : "not said", "");
    std::string rows_before, rows_after;
    for (const std::vector<ReportTable>* v : {&tables, &plain})
        for (const ReportTable& t : *v)
            for (const std::vector<std::string>& row : t.rows)
                for (const std::string& c : row) (v == &tables ? rows_before : rows_after) += c + "|";
    check("the table tab's rows have no links", rows_after, rows_before);
    check("a rule's first message, past the summary", at("rule:TIMING-18") + " " + at("rule:CDC-3") + " " + at("rule:CDC-9"), "methodology.rpt:65 cdc.rpt:27 cdc.rpt:26");
    FpgaResults bad = r;
    bad.errors = 1, bad.warnings = 3;
    bad.power = true, bad.watts = 1, bad.power_instances = {{"u_top/u_mul", 0.5, false}};
    const std::string some = fpga_results_markdown(bad, nullptr, "R", nullptr, [](std::string_view) { return true; });
    check("the run's errors and warnings", some.contains("\n[1 error](fpga:errors), [3 warnings](fpga:warnings); the Problems tab has them.") ? "" : some, "");
    check("an instance", some.contains("| [`u_top/u_mul`](fpga:module:1) |") ? "" : some, "");
    std::vector<ReportTable> named;
    (void)fpga_results_markdown(bad, nullptr, "R", &named);
    std::string names;
    for (const char* a : {"fpga:setup", "fpga:hold:1", "fpga:setup:2", "fpga:setup:0", "fpga:module:1", "fpga:module:x", "fpga:rule:CDC-3", "fpga:use:LUT"}) names += "[" + fpga_entry_named(a, named) + "]";
    check("a link's entry by its name, none for a row that is not there", names, "[setup][hold:sys_clk][][][module:u_top/u_mul][][rule:CDC-3][use:LUT]");
    size_t in_page = 0;
    for (size_t p = page.find("\n\n|"); p != std::string::npos; p = page.find("\n\n|", p + 1)) ++in_page;
    check("as many as the page has", std::to_string(tables.size()), std::to_string(in_page));
    r = {}, places.clear();
    take("nextpnr-report.json");
    check("nextpnr's", at("ICESTORM_LC") + " " + at("clk"), "nextpnr-report.json:3 nextpnr-report.json:29");
}

int main(int argc, char** argv) {
    typed();
    added();
    results(argc > 1 ? argv[1] : "tests/reports");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("rowtable: all passed\n");
    return failed ? 1 : 0;
}
