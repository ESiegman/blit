// A file of arrays in the table view (arraytable.hpp).
#include "arraytable.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <limits>

namespace blit {

namespace {

constexpr u64 kTileCells = 256 << 10;      // cells read at once as a table is shown, at most (its chunks allowing)
constexpr u64 kWaitCells = 2 << 20;        // and by what goes through them all
constexpr u64 kTilesHeld = 64ull << 20;    // bytes of tiles kept
constexpr size_t kWantedMost = 32;

u64 up_to(u64 n, u64 by) { return by ? (n + by - 1) / by * by : n; }

}  // namespace

// ---------------------------------------------------------------- the tree

ArrayTree::ArrayTree(std::shared_ptr<ArrayStore> store, std::set<std::string> folded) : store_(std::move(store)), folded_(std::move(folded)) {
    for (const char* c : {"name", "shape", "dimensions", "type", "chunks", "packing", "attributes", "path"}) cols_.push_back({c});
    std::string under;  // (what is in a folded group is passed over)
    for (size_t i = 0; i < store_->nodes().size(); ++i) {
        const ArrayNode& n = store_->nodes()[i];
        if (!under.empty() && n.path.starts_with(under)) continue;
        under.clear();
        shown_.push_back(i);
        if (n.kind == ArrayNode::kGroup && folded_.contains(n.path)) under = n.path == "/" ? "/" : n.path + "/";
    }
}

void ArrayTree::row(u64 r, std::vector<std::string>& out) const {
    out.assign(cols_.size(), std::string());
    if (r >= shown_.size()) return;
    const ArrayNode& n = store_->nodes()[shown_[r]];
    const bool group = n.kind == ArrayNode::kGroup;
    // (No-break spaces: the table trims a cell's own.)
    if (n.path != "/")
        for (const char c : n.path)
            if (c == '/') out[0] += "\xC2\xA0\xC2\xA0";
    out[0] += (group ? folded_.contains(n.path) ? "\xE2\x96\xB8 " : "\xE2\x96\xBE " : "") + n.name();
    if (n.kind == ArrayNode::kDimension) out[1] = n.shape_text(), out[3] = "dimension";
    if (n.kind == ArrayNode::kArray) {
        out[1] = n.shape_text(), out[2] = n.dims_text(), out[3] = n.type.name;
        for (const u64 c : n.storage.chunk) out[4] += (out[4].empty() ? "" : " \xC3\x97 ") + std::to_string(c);
        if (n.storage.chunk.empty()) out[4] = n.storage.records ? "by record" : "one piece";
        if (!n.storage.filters.empty()) out[5] = n.storage.filters_text();
    }
    for (const auto& [k, v] : n.attrs) out[6] += (out[6].empty() ? "" : "; ") + k + "=" + v;
    out[7] = n.path;
}

std::shared_ptr<ArrayTree> ArrayTree::toggled(u64 r) const {
    std::set<std::string> f = folded_;
    const std::string& path = store_->nodes()[shown_[r]].path;
    if (!f.erase(path)) f.insert(path);
    return std::make_shared<ArrayTree>(store_, std::move(f));
}

// ---------------------------------------------------------------- a view

bool array_view(std::shared_ptr<ArrayStore> store, size_t node, u64 page, bool stored, ArrayView* out, std::string* why) {
    ArrayView v;
    v.store = std::move(store), v.node = node, v.stored = stored;
    const ArrayNode& n = v.of();
    if (n.kind == ArrayNode::kDimension) return *why = n.name() + " is a dimension: a length with a name, and no values of its own", false;
    if (n.kind != ArrayNode::kArray) return *why = n.path + " is a group: its arrays are listed under it", false;
    const size_t nd = n.shape.size();
    const bool record = !n.type.fields.empty();
    if (nd) v.row_axis = static_cast<int>(record || nd == 1 ? nd - 1 : nd - 2);
    if (!record && nd > 1) v.col_axis = static_cast<int>(nd - 1);
    v.rows = nd ? n.shape[static_cast<size_t>(v.row_axis)] : 1;
    const u64 across = v.col_axis >= 0 ? n.shape[static_cast<size_t>(v.col_axis)] : 1;
    const u64 widths = std::max<u64>(1, (across + kArrayColumns - 1) / kArrayColumns);
    const size_t leading = nd ? static_cast<size_t>(v.row_axis) : 0;
    u64 slices = 1;
    for (size_t k = 0; k < leading; ++k)
        if (__builtin_mul_overflow(slices, n.shape[k], &slices)) return *why = "an array of too many slices", false;
    if (__builtin_mul_overflow(slices, widths, &v.pages)) return *why = "an array of too many slices", false;
    if (!slices) v.rows = 0, v.pages = 1;
    v.page = std::min(page, v.pages - 1);
    v.col0 = v.page % widths * kArrayColumns;
    v.cols = std::min(across - std::min(across, v.col0), kArrayColumns);
    v.lead.assign(leading, 0);
    u64 rest = v.page / widths;
    for (size_t k = leading; k-- > 0;)
        if (n.shape[k]) v.lead[k] = rest % n.shape[k], rest /= n.shape[k];
    *out = std::move(v);
    return true;
}

ArrayBox ArrayView::box(u64 r, u64 rn, u64 c, u64 cn) const {
    ArrayBox b;
    b.start = lead;
    b.count.assign(lead.size(), 1);
    if (row_axis >= 0) b.start.push_back(r), b.count.push_back(rn);
    if (col_axis >= 0) b.start.push_back(col0 + c), b.count.push_back(cn);
    return b;
}

bool ArrayView::numbers_change() const { return of().packed || of().missing; }

std::string ArrayView::text(const ArrayCells& cells, u64 i, u32 field) const {
    const ArrayNode& n = of();
    if (double v = 0; !stored && numbers_change() && cells.number(i, &v)) {
        if (n.missing && v == *n.missing) return {};
        if (n.packed) {
            char b[40];
            std::snprintf(b, sizeof b, "%.12g", v * n.scale + n.offset);
            return b;
        }
    }
    return cells.cell(i, field);
}

std::string ArrayView::place() const {
    const ArrayNode& n = of();
    std::string s = n.path;
    if (!lead.empty() || cols == kArrayColumns || col0) {
        s += " [";
        for (size_t k = 0; k < lead.size(); ++k) s += (k ? ", " : "") + (k < n.dims.size() && !n.dims[k].empty() ? n.dims[k] + " " : std::string()) + std::to_string(lead[k]);
        s += std::string(lead.empty() ? "" : ", ") + ":";
        if (col_axis >= 0) s += cols == n.shape.back() ? ", :" : ", " + std::to_string(col0) + ":" + std::to_string(col0 + cols);
        s += "]";
    }
    if (const std::string* u = n.attr("units"); u && !u->empty()) s += " (" + *u + ")";
    return s;
}

// ---------------------------------------------------------------- a table

ArrayTable::Tiling ArrayTable::tiling(const ArrayView& v, u64 rows, u64 cols, u64 most) {
    const ArrayNode& n = v.of();
    const std::vector<u64>& chunk = n.storage.chunk;
    auto of_chunk = [&](int axis) { return axis >= 0 && static_cast<size_t>(axis) < chunk.size() ? chunk[static_cast<size_t>(axis)] : 1; };
    Tiling t{std::max<u64>(1, std::min(rows, v.rows)), std::max<u64>(1, std::min(cols, v.cols))};
    // Whole chunks, so that each is unpacked for one tile, where that is not many times what was asked.
    if (const u64 c = up_to(t.cols, of_chunk(v.col_axis)); v.col0 % std::max<u64>(1, of_chunk(v.col_axis)) == 0 && t.rows * c <= most) t.cols = c;
    if (const u64 r = up_to(t.rows, of_chunk(v.row_axis)); r * t.cols <= most) t.rows = r;
    return t;
}

std::unique_ptr<ArrayTable> ArrayTable::open(ArrayView view, std::function<void()> told, std::stop_token stop, std::string* why) {
    std::unique_ptr<ArrayTable> t(new ArrayTable(std::move(view)));
    t->told_ = std::move(told);
    const ArrayView& v = t->view_;
    const ArrayNode& n = v.of();
    t->tile_ = tiling(v, 256, 64, kTileCells);
    auto type_of = [](const ArrayType& a) { return a.kind == 'f' ? ColType::kFloat : a.kind == 'i' || a.kind == 'u' ? ColType::kInt : ColType::kText; };
    if (!n.type.fields.empty())
        for (const ArrayField& f : n.type.fields) t->cols_.push_back({f.name, type_of(f.type)});
    else if (v.col_axis < 0) t->cols_.push_back({"value", type_of(n.type)});
    else
        for (u64 c = 0; c < v.cols; ++c) t->cols_.push_back({std::to_string(v.col0 + c), type_of(n.type)});
    if (n.packed && !v.stored)
        for (TableColumn& c : t->cols_) c.type = ColType::kFloat;
    if (v.rows && !t->cols_.empty()) {
        Tile first;
        if (!t->fetch(0, 0, stop, &first, why)) return nullptr;
        // The columns' widths from their first cells; those not read yet as wide as the widest read.
        const u64 seen = std::min<u64>(v.rows, 200);
        u32 widest = 3;
        const size_t known = n.type.fields.empty() ? std::min<size_t>(t->cols_.size(), first.cols) : t->cols_.size();
        for (size_t c = 0; c < t->cols_.size(); ++c) {
            u32 w = 0;
            if (c < known)
                for (u64 r = 0; r < std::min(seen, t->tile_.rows); ++r) {
                    const std::string s = n.type.fields.empty() ? v.text(first.cells, r * first.cols + c, 0) : v.text(first.cells, r, static_cast<u32>(c));
                    w = std::max<u32>(w, static_cast<u32>(s.size()));
                }
            widest = std::max(widest, w);
            t->cols_[c].width = std::max(c < known ? w : widest, static_cast<u32>(t->cols_[c].name.size()) + 2);
        }
        std::lock_guard lock(t->mu_);
        t->keep(0, 0, std::move(first));
    }
    ArrayTable* raw = t.get();
    t->fetcher_ = std::jthread([raw](std::stop_token s) { raw->fetch_loop(s); });
    return t;
}

ArrayTable::~ArrayTable() {
    fetcher_.request_stop();
    wanted_cv_.notify_all();
    if (fetcher_.joinable()) fetcher_.join();
}

bool ArrayTable::fetch(u64 tr, u64 tc, std::stop_token stop, Tile* out, std::string* why) const {
    const u64 r = tr * tile_.rows, c = tc * tile_.cols;
    out->cols = std::min(tile_.cols, view_.cols - c);
    return view_.store->read(view_.node, view_.box(r, std::min(tile_.rows, view_.rows - r), c, out->cols), stop, &out->cells, why);
}

void ArrayTable::keep(u64 tr, u64 tc, Tile t) const {
    t.used = ++used_;
    tiles_[{tr, tc}] = std::move(t);
    auto weight = [](const Tile& x) {
        u64 n = x.cells.bytes.size();
        for (const std::string& s : x.cells.text) n += s.size() + sizeof s;
        return n;
    };
    u64 held = 0;
    for (const auto& [k, x] : tiles_) held += weight(x);
    while (tiles_.size() > 4 && held > kTilesHeld) {  // (a few whatever they weigh: those on show)
        const auto oldest = std::ranges::min_element(tiles_, {}, [](const auto& x) { return x.second.used; });
        held -= weight(oldest->second);
        tiles_.erase(oldest);
    }
}

void ArrayTable::fetch_loop(std::stop_token stop) {
    while (!stop.stop_requested()) {
        std::pair<u64, u64> at;
        {
            std::unique_lock lock(mu_);
            wanted_cv_.wait(lock, stop, [&] { return !wanted_.empty(); });
            if (stop.stop_requested()) return;
            at = wanted_.front();
            wanted_.pop_front();
            if (tiles_.contains(at)) continue;
            busy_ = true;
        }
        Tile t;
        std::string why;
        const bool ok = fetch(at.first, at.second, stop, &t, &why);
        if (stop.stop_requested()) return;
        if (!ok) t = Tile{};  // (kept, empty: not asked for again each frame)
        {
            std::lock_guard lock(mu_);
            busy_ = false;
            if (!ok) trouble_ = why;
            keep(at.first, at.second, std::move(t));
        }
        if (told_) told_();
    }
}

bool ArrayTable::fetching() const {
    std::lock_guard lock(mu_);
    return busy_ || !wanted_.empty();
}

std::string ArrayTable::trouble() const {
    std::lock_guard lock(mu_);
    return trouble_;
}

std::string ArrayTable::cell(u64 r, u32 c) const {
    if (r >= view_.rows || c >= cols_.size()) return {};
    const bool record = !view_.of().type.fields.empty();
    const std::pair<u64, u64> at{r / tile_.rows, record ? 0 : c / tile_.cols};
    std::lock_guard lock(mu_);
    if (const auto it = tiles_.find(at); it != tiles_.end()) {
        it->second.used = ++used_;
        const u64 i = r % tile_.rows;
        return record ? view_.text(it->second.cells, i, c) : view_.text(it->second.cells, i * it->second.cols + c % tile_.cols, 0);
    }
    if (std::ranges::find(wanted_, at) == wanted_.end()) {
        wanted_.push_front(at);
        if (wanted_.size() > kWantedMost) wanted_.pop_back();  // (scrolled past long ago)
        wanted_cv_.notify_one();
    }
    return {};
}

void ArrayTable::row(u64 r, std::vector<std::string>& out) const {
    out.resize(cols_.size());
    for (u32 c = 0; c < cols_.size(); ++c) out[c] = cell(r, c);
}

namespace {

// The same table for what goes through its cells on a thread of its own:
// rows whole when they are asked for, a column's few chunks when a cell is.
class ArrayWaiting final : public PartSource {
public:
    ArrayWaiting(ArrayView v, std::vector<TableColumn> cols, std::stop_token stop) : view_(std::move(v)), cols_(std::move(cols)), stop_(std::move(stop)) {
        whole_.at = ArrayTable::tiling(view_, std::max<u64>(1, kWaitCells / std::max<u64>(1, view_.cols)), view_.cols, kWaitCells);
        narrow_.at = ArrayTable::tiling(view_, kWaitCells / std::min<u64>(16, std::max<u64>(1, view_.cols)), 1, kWaitCells);
    }
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return view_.rows; }
    void row(u64 r, std::vector<std::string>& out) const override {
        out.resize(cols_.size());
        for (u32 c = 0; c < cols_.size(); ++c) out[c] = get(whole_, r, c);
    }
    std::string cell(u64 r, u32 c) const override { return get(narrow_, r, c); }
    std::shared_ptr<PartSource> waiting(std::stop_token stop) const override { return std::make_shared<ArrayWaiting>(view_, cols_, std::move(stop)); }
    std::string trouble() const override { return trouble_; }

private:
    struct Held {
        ArrayTable::Tiling at;
        u64 row = ~0ull, col = ~0ull, cols = 0;
        ArrayCells cells;
    };
    std::string get(Held& h, u64 r, u32 c) const {
        if (r >= view_.rows || c >= cols_.size()) return {};
        const bool record = !view_.of().type.fields.empty();
        const u64 tr = r / h.at.rows, tc = record ? 0 : c / h.at.cols;
        if (h.row != tr || h.col != tc) {
            if (stop_.stop_requested() || !trouble_.empty()) return {};
            const u64 r0 = tr * h.at.rows, c0 = tc * h.at.cols;
            h.row = h.col = ~0ull;
            h.cells = {};
            h.cols = std::min(h.at.cols, view_.cols - c0);
            if (!view_.store->read(view_.node, view_.box(r0, std::min(h.at.rows, view_.rows - r0), c0, h.cols), stop_, &h.cells, &trouble_)) return {};
            h.row = tr, h.col = tc;
        }
        const u64 i = r % h.at.rows;
        return record ? view_.text(h.cells, i, c) : view_.text(h.cells, i * h.cols + c % h.at.cols, 0);
    }
    ArrayView view_;
    std::vector<TableColumn> cols_;
    std::stop_token stop_;
    mutable Held whole_, narrow_;  // (one thread's, as all of it is)
    mutable std::string trouble_;
};

}  // namespace

std::shared_ptr<PartSource> ArrayTable::waiting(std::stop_token stop) const { return std::make_shared<ArrayWaiting>(view_, cols_, std::move(stop)); }

// ---------------------------------------------------------------- a picture

bool array_picture(const ArrayView& v, u64 row, u32 col, std::stop_token stop, std::string* npy, std::string* said, std::string* why) {
    const ArrayNode& n = v.of();
    const size_t nd = n.shape.size();
    if (!n.type.number() && n.type.kind != 'b') return *why = "its cells are " + n.type.name + ", not numbers: nothing to show as a picture", false;
    if (nd < 2) return *why = "one dimension: p plots it", false;
    if (!v.rows || !v.cols) return *why = "no cells: nothing to show as a picture", false;
    ArrayBox b;
    std::vector<u64> shape;
    said->clear();
    auto side = [&](size_t axis, u64 at) {  // (all of it, or as much as is shown, `at` in its middle)
        const u64 all = n.shape[axis], take = std::min(all, kArrayPicture), from = std::min(all - take, at > take / 2 ? at - take / 2 : 0);
        b.start.push_back(from), b.count.push_back(take), shape.push_back(take);
        if (take < all) *said += (said->empty() ? "" : ", ") + n.axis(axis) + " " + std::to_string(from) + " to " + std::to_string(from + take - 1) + " of " + std::to_string(all);
    };
    // (Red, green and blue along the last axis: a picture is the three last.)
    const bool colours = nd >= 3 && (n.shape[nd - 1] == 3 || n.shape[nd - 1] == 4) && n.shape[nd - 2] >= 16 && n.shape[nd - 3] >= 16 && (n.type.kind == 'f' || n.type.size == 1);
    b.start = v.lead;
    b.count.assign(v.lead.size(), 1);
    if (colours) {
        const u64 at = b.start.back();
        b.start.pop_back(), b.count.pop_back();
        side(nd - 3, at), side(nd - 2, row);
        b.start.push_back(0), b.count.push_back(n.shape[nd - 1]), shape.push_back(n.shape[nd - 1]);
    } else {
        side(nd - 2, row), side(nd - 1, v.col0 + col);
    }
    ArrayCells cells;
    if (!v.store->read(v.node, b, stop, &cells, why)) return false;
    std::string descr, body;
    if (!v.stored && v.numbers_change()) {  // (as they are shown: worked out, the missing ones no number)
        std::vector<float> f(b.cells());
        for (u64 i = 0; i < f.size(); ++i) {
            double x = 0;
            cells.number(i, &x);
            f[i] = n.missing && x == *n.missing ? std::numeric_limits<float>::quiet_NaN() : static_cast<float>(x * n.scale + n.offset);
        }
        descr = std::endian::native == std::endian::little ? "<f4" : ">f4";
        body.assign(reinterpret_cast<const char*>(f.data()), f.size() * sizeof(float));
    } else {
        const bool little = (std::endian::native == std::endian::little) != cells.type.swap;
        descr = std::string(cells.type.size == 1 ? "|" : little ? "<" : ">") + cells.type.kind + std::to_string(cells.type.size);
        body = std::move(cells.bytes);
    }
    std::string head = "{'descr': '" + descr + "', 'fortran_order': False, 'shape': (";
    for (size_t k = 0; k < shape.size(); ++k) head += (k ? ", " : "") + std::to_string(shape[k]);
    head += "), }";
    while ((10 + head.size() + 1) % 64) head += ' ';
    head += '\n';
    *npy = std::string("\x93NUMPY\x01\x00", 8) + static_cast<char>(head.size() & 0xff) + static_cast<char>(head.size() >> 8) + head + body;
    return true;
}

}  // namespace blit
