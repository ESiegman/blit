#pragma once
// A table's view as it is kept for its file (keptviews.hpp): what it is
// sorted by, its filters as they were typed, and the columns hidden, all by
// the columns' names, so that what still fits comes back to a file whose
// columns are others now. JSON, with a version.
#include <string>
#include <string_view>
#include <vector>

#include "table.hpp"

namespace blit {

struct TableKept {
    TableSort sort;
    std::vector<TableFilter> filters;
    std::vector<bool> hidden;  // (one for each column)
    bool plain() const;  // (as the file is: nothing to keep)
};

// "" for a plain one. (A feature's own filters are left out.)
std::string table_kept_json(const std::vector<TableColumn>& cols, const TableKept& k);
// Read for the table `src`: what does not fit it is left out and named in
// *lost ("city", "score > 3"). False: no such text, or a newer blit's.
bool table_kept_parse(const TableSource& src, std::string_view text, TableKept* out, std::vector<std::string>* lost);

}  // namespace blit
