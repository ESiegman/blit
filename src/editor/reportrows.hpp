#pragma once
// A report's table (report.hpp) as rows for the table tab (rowtable.hpp): the
// type of each column, and what the table opens sorted by.
#include <string>
#include <vector>

#include "report.hpp"
#include "rowtable.hpp"

namespace blit {

// A report's table (report.hpp) as rows, the ID of each its place in the
// report: a column whose cells are numbers, or missing, is one of numbers. It
// opens with what needs looking at on top (rows_first_sort).
TableRows rows_of(const ReportTable& t, std::string title);

// What a table of a report opens sorted by: the least slack, else the most of
// a share ("%"), a latency or a count, whichever of these it has a column of;
// else the order the report has it in.
TableSort rows_first_sort(const std::vector<TableColumn>& columns);

}  // namespace blit
