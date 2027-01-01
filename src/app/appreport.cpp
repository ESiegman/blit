// The Report view: an FPGA tool's report (Vivado's and Radiant's .rpt,
// Diamond's and Radiant's .twr and .mrp, nextpnr's and yosys's output kept
// as a file) read as its sections and tables (report.hpp). In the report's
// tab, gO lists its sections; Enter on a table's line opens that table in
// the table tab (rowtable.hpp: sorted, to filter and plot; Enter on a row
// there goes to what it names, else to its line in the report), Enter elsewhere goes to what the
// word under the cursor names in the design's sources (the HDL path map: a
// cell, a net, a register), as gd does on a cell of such a table; "Show the
// report's tables" (and Cmd+Shift+V) lists them all.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <memory>

#include "appreport.hpp"
#include "doc.hpp"
#include "lsp.hpp"
#include "report.hpp"
#include "reportrows.hpp"
#include "rowtable.hpp"
#include "strutil.hpp"
#include "vim.hpp"

namespace blit {

namespace {

// A cell's or a net's name as the report writes it, as the design names it: a cell's pin off (.../C, .../Q).
std::string design_name(std::string word) {
    if (const size_t pin = word.rfind('/'); pin != std::string::npos && pin + 1 < word.size() && word.size() - pin <= 3) word.resize(pin);
    return word;
}

// The name a table's cell is, "" for a number or several words.
std::string name_in(const std::string& cell) {
    const std::string_view s = str_trim(cell, " \t");
    if (s.find_first_of(" \t") != std::string_view::npos || std::ranges::none_of(s, [](unsigned char c) { return std::isalpha(c) || c == '_'; })) return {};
    return std::string(s);
}

}  // namespace

// The report in front, read (again, when its text has changed); null if the file is no report.
const Report* ReportFeature::here() {
    Doc* d = docs_.front_doc();
    if (!d || d->drawn_over() || !report_path(d->ed.path)) return nullptr;
    auto& [rev, rep] = reports_[d->id];
    if (rev != d->ed.revision() + 1) {
        rep = std::make_shared<Report>(report_read(d->ed.buf.text(0, d->ed.buf.size())));
        rev = d->ed.revision() + 1;
    }
    return rep.get();
}

// A table of the report in the table tab, named by the report and its section.
void ReportFeature::table(const ReportTable& t) {
    const std::string path = docs_.front_doc()->ed.path;
    TableRows rows = rows_of(t, "Report: " + std::string(path_base(path)) + (t.name.empty() ? std::string() : " \xC2\xB7 " + t.name));
    rows.enter = [this, path, lines = t.lines](u64 id, u32 col, const std::vector<std::string>& cells) {
        row(path, id < lines.size() ? lines[id] + 1 : 1, col < cells.size() ? cells[col] : std::string());
    };
    tables_.insert(panels_.table_show_rows(std::move(rows)));
    status_.redraw();
}

// What the cell names in the design's sources, else the row's own line in the report.
void ReportFeature::row(const std::string& path, u32 line, const std::string& cell) {
    const std::string word = name_in(cell);
    if (word.empty()) return (void)docs_.go_to(path, line, 1);
    hdl_tools_.hdl_go_path(design_name(word), path, line);
}

// "Show the report's tables": each (its section, how many rows), one chosen opened.
void ReportFeature::tables() {
    const Report* r = here();
    if (!r) return status_.notify("Not a report (.rpt, .twr, .mrp, .summary)", 1);
    if (r->tables.empty()) return status_.notify("No tables in this report", 1);
    std::vector<std::string> items;
    for (const ReportTable& t : r->tables)
        items.push_back((t.name.empty() ? "Table" : t.name) + "  \xC2\xB7 " + std::to_string(t.rows.size()) + (t.rows.size() == 1 ? " row" : " rows") + ", line " + std::to_string(t.first + 1));
    const std::vector<ReportTable> tables = r->tables;
    status_.choose("Tables of the report", std::move(items), [this, tables](int i) {
        if (i >= 0 && static_cast<size_t>(i) < tables.size()) table(tables[static_cast<size_t>(i)]);
    });
}

// gO in a report: its sections.
bool ReportFeature::outline() {
    const Report* r = here();
    if (!r) return false;
    if (r->sections.empty()) return (code_.outline_docked() ? code_.outline_show({}, ~0ull) : status_.notify("No sections in this report")), true;
    std::vector<LspSymbol> list;
    for (const ReportSection& s : r->sections) {
        LspSymbol y;
        y.name = s.title;
        y.depth = s.depth;
        y.line = s.line;
        y.offset = docs_.front_doc()->ed.buf.line_start(std::min<u64>(s.line, docs_.front_doc()->ed.buf.line_count() - 1));
        list.push_back(std::move(y));
    }
    code_.outline_show(std::move(list), ~0ull);
    return true;
}

// Enter in a report: a table's line, its table; else the word's place in the design.
bool ReportFeature::key(const SDL_KeyboardEvent& k) {
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    if (!panels_.view_keys()) return false;
    const Report* r = here();
    if (!r) return false;
    Doc& d = *docs_.front_doc();
    const u64 at = d.ed.cursor(), line = d.ed.buf.line_of(at);
    for (const ReportTable& t : r->tables)
        if (line >= t.first && line <= t.last) {
            table(t);
            panels_.key_taken();
            return true;
        }
    // (the word: a cell's or a net's name, as the report writes it: u_cnt/q_reg[3], led_OBUF_inst)
    const u64 start = d.ed.buf.line_start(line);
    const std::string text = d.ed.buf.text(start, d.ed.line_end(line) - start);
    auto part = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '/' || c == '.' || c == '[' || c == ']' || c == '$'; };
    size_t a = static_cast<size_t>(at - start), b = a;
    while (a > 0 && part(text[a - 1])) --a;
    while (b < text.size() && part(text[b])) ++b;
    if (b == a) return false;
    hdl_tools_.hdl_go_path(design_name(text.substr(a, b - a)));
    panels_.key_taken();
    return true;
}

// gd on a cell of a report's table (one table() opened): what it names in the design's sources.
bool ReportFeature::cell_source(u64 doc, const std::string& cell) {
    const Doc* d = docs_.find_doc(doc);
    if (!d || !d->table || !tables_.contains(doc)) return false;
    std::string word = name_in(cell);
    if (word.empty()) return false;
    hdl_tools_.hdl_go_path(design_name(std::move(word)));
    return true;
}

}  // namespace blit
