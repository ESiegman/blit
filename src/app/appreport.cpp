// The Report view: an FPGA tool's report (Vivado's and Radiant's .rpt,
// Diamond's and Radiant's .twr and .mrp, nextpnr's and yosys's output kept
// as a file) read as its sections and tables (report.hpp). In the report's
// tab, gO lists its sections; Enter on a table's line opens that table in
// the table view (to sort and filter), Enter elsewhere goes to what the
// word under the cursor names in the design's sources (the HDL path map: a
// cell, a net, a register), as gd does on a cell of such a table; "Show the
// report's tables" (and Cmd+Shift+V) lists them all.
#include <SDL3/SDL.h>

#include <cctype>
#include <map>
#include <memory>

#include "appreport.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "report.hpp"
#include "vim.hpp"

namespace blit {

namespace {

std::string csv_field(const std::string& s) {
    if (s.find_first_of(",\"\n") == std::string::npos) return s;
    std::string o = "\"";
    for (const char c : s) o += c == '"' ? std::string("\"\"") : std::string(1, c);
    return o + "\"";
}

// A cell's or a net's name as the report writes it, as the design names it: a cell's pin off (.../C, .../Q).
std::string design_name(std::string word) {
    if (const size_t pin = word.rfind('/'); pin != std::string::npos && pin + 1 < word.size() && word.size() - pin <= 3) word.resize(pin);
    return word;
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

// A table of the report in the table view (a CSV of it in blit's cache), named by the report and its section.
void ReportFeature::table(const ReportTable& t) {
    std::string csv;
    for (size_t k = 0; k < t.header.size(); ++k) csv += (k ? "," : "") + csv_field(t.header[k].empty() ? "column " + std::to_string(k + 1) : t.header[k]);
    csv += "\n";
    for (const auto& row : t.rows) {
        for (size_t k = 0; k < t.header.size(); ++k) csv += (k ? "," : "") + csv_field(k < row.size() ? row[k] : std::string());
        csv += "\n";
    }
    const std::string dir = cache_dir() + "/reports";
    std::string err;
    if (!fs_mkdirs(dir, &err)) return status_.notify(err, 1);
    const std::string file = docs_.front_doc()->ed.path.substr(docs_.front_doc()->ed.path.find_last_of('/') + 1);
    const std::string out = dir + "/table-" + std::to_string(++tables_made_) + ".csv";
    if (!fs_write(out, csv, &err)) return status_.notify(err, 1);
    if (!docs_.open_file(out.c_str())) return;
    docs_.front_doc()->title = "Report: " + file + (t.name.empty() ? std::string() : " \xC2\xB7 " + t.name);
    status_.redraw();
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

// gd on a cell of a report's table (one report_table wrote): what it names in the design's sources.
bool ReportFeature::cell_source(u64 doc, const std::string& cell) {
    const Doc* d = docs_.find_doc(doc);
    if (!d || !d->ed.path.starts_with(cache_dir() + "/reports/table-")) return false;
    const size_t a = cell.find_first_not_of(" \t"), b = cell.find_last_not_of(" \t");
    if (a == std::string::npos) return false;
    std::string word = cell.substr(a, b - a + 1);
    if (word.find_first_of(" \t") != std::string::npos) return false;  // (words, not a name)
    hdl_tools_.hdl_go_path(design_name(std::move(word)));
    return true;
}

}  // namespace blit
