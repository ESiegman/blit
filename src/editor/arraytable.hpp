#pragma once
// A file of arrays (arraystore.hpp) in the table view: what is in it as a
// tree whose groups fold (ArrayTree), and an array as a table read a part at
// a time as it is shown (ArrayTable), however large it is.
//
// An array of one dimension is a column; of two, rows and columns; of more,
// a slice at a time, its last two axes; of records, their fields side by
// side. One of very many columns is cut into widths of kArrayColumns, which
// are stepped through as slices are.
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "arraystore.hpp"
#include "table.hpp"

namespace blit {

struct ArrayView;

// A table whose cells are read as they are shown. row() and cell() never
// wait: what is not here yet is empty until `told` says that it has come.
// What must have every cell (a sort, a search, a copy) asks waiting().
class PartSource : public TableSource {
public:
    // The same rows, whose row() and cell() wait for what they are asked,
    // on the thread that asks; empty once `stop` is asked to.
    virtual std::shared_ptr<PartSource> waiting(std::stop_token stop) const = 0;
    virtual const ArrayView* on_show() const { return nullptr; }  // (an ArrayTable's)
    // Why cells could not be read, if some could not ("": all could).
    virtual std::string trouble() const = 0;
    static constexpr std::string_view kKind = "array";  // (no other source's: what tells one)
    std::string kind() const final { return std::string(kKind); }
};

inline constexpr u64 kArrayColumns = 20'000;

class ArrayTree final : public TableSource {
public:
    explicit ArrayTree(std::shared_ptr<ArrayStore> store, std::set<std::string> folded = {});
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return shown_.size(); }
    void row(u64 r, std::vector<std::string>& out) const override;
    static constexpr std::string_view kKind = "array tree";
    std::string kind() const override { return std::string(kKind); }
    size_t node(u64 r) const { return shown_[r]; }
    // The tree with the group at r folded, or unfolded.
    std::shared_ptr<ArrayTree> toggled(u64 r) const;

private:
    std::shared_ptr<ArrayStore> store_;
    std::set<std::string> folded_;
    std::vector<size_t> shown_;
    std::vector<TableColumn> cols_;
};

// Which part of an array a table is.
struct ArrayView {
    std::shared_ptr<ArrayStore> store;
    size_t node = 0;
    u64 page = 0, pages = 1;
    bool stored = false;        // the numbers as they are kept (no scale, no missing ones)
    std::vector<u64> lead;      // the leading axes' index
    u64 rows = 0, col0 = 0, cols = 0;  // (cols: of the axis; a record's are its fields)
    int row_axis = -1, col_axis = -1;  // (-1: there is none)
    const ArrayNode& of() const { return store->nodes()[node]; }
    ArrayBox box(u64 r, u64 rn, u64 c, u64 cn) const;
    std::string text(const ArrayCells& cells, u64 i, u32 field) const;  // a cell as it is shown
    bool numbers_change() const;  // whether `stored` makes a difference
    std::string place() const;    // "/temp [time 3, :, :]"
};
bool array_view(std::shared_ptr<ArrayStore> store, size_t node, u64 page, bool stored, ArrayView* out, std::string* why);

class ArrayTable final : public PartSource {
public:
    // Its first cells are read here (a worker's call); null with *why.
    static std::unique_ptr<ArrayTable> open(ArrayView view, std::function<void()> told, std::stop_token stop, std::string* why);
    ~ArrayTable() override;
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return view_.rows; }
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;
    bool fetching() const override;
    std::shared_ptr<PartSource> waiting(std::stop_token stop) const override;
    std::string trouble() const override;
    const ArrayView& view() const { return view_; }
    const ArrayView* on_show() const override { return &view_; }

    // The part read at once: rows and columns of a tile, whole chunks where they are small.
    struct Tiling {
        u64 rows = 1, cols = 1;
    };
    static Tiling tiling(const ArrayView& v, u64 rows, u64 cols, u64 most);

private:
    struct Tile {
        ArrayCells cells;
        u64 cols = 0;
        u64 used = 0;
    };
    explicit ArrayTable(ArrayView v) : view_(std::move(v)) {}
    void fetch_loop(std::stop_token stop);
    bool fetch(u64 tr, u64 tc, std::stop_token stop, Tile* out, std::string* why) const;
    void keep(u64 tr, u64 tc, Tile t) const;  // (mu_ held)

    ArrayView view_;
    Tiling tile_;
    std::vector<TableColumn> cols_;
    std::function<void()> told_;
    mutable std::mutex mu_;
    mutable std::condition_variable_any wanted_cv_;
    mutable std::map<std::pair<u64, u64>, Tile> tiles_;     // (mu_)
    mutable std::deque<std::pair<u64, u64>> wanted_;        // (mu_) the latest asked for first
    mutable u64 used_ = 0;                                  // (mu_)
    bool busy_ = false;                                     // (mu_)
    std::string trouble_;                                   // (mu_)
    std::jthread fetcher_;                                  // (last: stopped first)
};

// What a table's rows are, where they are one of these (null: they are not).
inline const PartSource* part_source(const TableSource* s) { return s && s->kind() == PartSource::kKind ? static_cast<const PartSource*>(s) : nullptr; }
inline const ArrayTree* array_tree(const TableSource* s) { return s && s->kind() == ArrayTree::kKind ? static_cast<const ArrayTree*>(s) : nullptr; }

// The part on show as a .npy, for a picture: its slice whole up to
// kArrayPicture cells a side, else that much around (row, col), and *said so.
inline constexpr u64 kArrayPicture = 4096;
bool array_picture(const ArrayView& v, u64 row, u32 col, std::stop_token stop, std::string* npy, std::string* said, std::string* why);

}  // namespace blit
