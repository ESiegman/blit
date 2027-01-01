#pragma once
// The Report view: an FPGA tool's report read as its sections and tables,
// "Show the report's tables" (appreport.cpp): a feature of its own, through
// the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <set>
#include <utility>

#include "bufferaccess.hpp"
#include "hdlaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

class ReportFeature {
public:
    ReportFeature(BufferAccess& docs, PanelHost& panels, Status& status, HdlAccess& hdl_tools, LspAccess& code)
        : docs_(docs), panels_(panels), status_(status), hdl_tools_(hdl_tools), code_(code) {}
    const struct Report* here();  // (the report in front, read again when its text has changed; null: no report)
    void tables();
    bool outline();  // gO in a report: its sections
    bool key(const SDL_KeyboardEvent& k);  // Enter: a table's line, its table; else the word's place in the design
    bool cell_source(u64 doc, const std::string& cell);  // gd on a cell of a report's table

private:
    void table(const struct ReportTable& t);
    void row(const std::string& path, u32 line, const std::string& cell);  // Enter on a row of one
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    HdlAccess& hdl_tools_;
    LspAccess& code_;
    std::map<u64, std::pair<u64, std::shared_ptr<struct Report>>> reports_;  // (each report's, read at its revision)
    std::set<u64> tables_;  // (the table tabs opened from one)
};

}  // namespace blit
