#pragma once
// An Arrow file (Feather version 2, .arrow, .ipc) as a table, read where it
// lies: the file is mapped, and a cell is written as text only when it is
// drawn, so a gigabyte of rows costs what is on the screen. It is what a SQL
// cell's result and a shared data frame are kept as (kerneldata.hpp), so a
// kernel and blit look at the same memory.
//
// The format (arrow.apache.org/docs/format/Columnar.html): a FlatBuffers
// footer at the end says the columns and where each batch of rows starts,
// and a batch is a few arrays a column. Nothing in it is trusted: an array
// that runs past the end reads as empty cells. Batches written compressed,
// and files written on a machine of the other byte order, are said, not read.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "table.hpp"

namespace blit {

class ArrowTable final : public TableSource {
public:
    // The file at `path`, here (mapped, for as long as the table lives: also
    // once its name is gone), or its bytes. Null with *why.
    static std::unique_ptr<ArrowTable> open_file(const std::string& path, std::string* why);
    static std::unique_ptr<ArrowTable> from_bytes(std::string bytes, std::string* why);
    ~ArrowTable() override;

    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return rows_; }
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;
    std::string kind() const override { return "arrow"; }
    const std::vector<std::string>& types() const { return types_; }  // each column's type, as Arrow names it ("int64", "list<utf8>")

    struct Field;  // (a column's type, and those inside it)
    struct Array;  // (one batch of it: where its values are)

private:
    ArrowTable();
    bool read(std::string* why);

    std::string owned_;
    std::string_view file_;
    const void* map_ = nullptr;
    size_t mapped_ = 0;
    u64 rows_ = 0;
    std::vector<TableColumn> cols_;
    std::vector<std::string> types_;
    std::vector<std::shared_ptr<const Field>> fields_;
    struct Batch {
        u64 first = 0, rows = 0;
        std::vector<Array> columns;
    };
    std::vector<Batch> batches_;
    std::map<i64, std::vector<Array>> dictionaries_;  // (a dictionary's pieces, in order)
};

}  // namespace blit
