#pragma once
// The Report view: an FPGA tool's report read as its sections and tables,
// "Show the report's tables" (appreport.cpp): a feature of its own, through
// AppCore.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <utility>

#include "appcore.hpp"

namespace blit {

class ReportFeature {
public:
    explicit ReportFeature(AppCore& core) : core_(core) {}
    const struct Report* here();  // (the report in front, read again when its text has changed; null: no report)
    void tables();
    bool outline();  // gO in a report: its sections
    bool key(const SDL_KeyboardEvent& k);  // Enter: a table's line, its table; else the word's place in the design
    bool cell_source(u64 doc, const std::string& cell);  // gd on a cell of a report's table

private:
    void table(const struct ReportTable& t);
    AppCore& core_;
    std::map<u64, std::pair<u64, std::shared_ptr<struct Report>>> reports_;  // (each report's, read at its revision)
    u32 tables_made_ = 0;
};

}  // namespace blit
