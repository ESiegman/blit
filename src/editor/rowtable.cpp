#include "rowtable.hpp"

#include <algorithm>

namespace blit {

namespace {

constexpr size_t kPartRows = 1024;  // (a part with fewer is copied with what is added to it, so that rows added one at a time make few parts)

}  // namespace

RowTable::RowTable(std::vector<TableColumn> columns, std::vector<TableRow> rows) : cols_(std::move(columns)), count_(rows.size()) {
    if (count_) parts_.push_back({0, std::make_shared<const std::vector<TableRow>>(std::move(rows))});
}

std::shared_ptr<RowTable> RowTable::with(std::vector<TableRow> more) const {
    auto out = std::make_shared<RowTable>(*this);
    if (more.empty()) return out;
    out->count_ += more.size();
    if (!parts_.empty() && parts_.back().rows->size() < kPartRows) {
        auto joined = std::make_shared<std::vector<TableRow>>(*parts_.back().rows);
        joined->insert(joined->end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
        out->parts_.back().rows = std::move(joined);
    } else {
        out->parts_.push_back({count_, std::make_shared<const std::vector<TableRow>>(std::move(more))});
    }
    return out;
}

const TableRow& RowTable::at(u64 r) const {
    const auto part = std::ranges::upper_bound(parts_, r, {}, &Part::first) - 1;
    return (*part->rows)[static_cast<size_t>(r - part->first)];
}

void RowTable::row(u64 r, std::vector<std::string>& out) const {
    out = at(r).cells;
    out.resize(cols_.size());
}

std::string RowTable::cell(u64 r, u32 c) const {
    const TableRow& of = at(r);
    return c < of.cells.size() && c < cols_.size() ? of.cells[c] : std::string();
}

}  // namespace blit
