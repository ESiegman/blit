#include "table.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

#include "csv.hpp"
#include "encoding.hpp"
#include "fieldfilter.hpp"
#include "fuzzy.hpp"
#include "mapguard.hpp"
#include "portable.hpp"
#include "protocol.hpp"

namespace blit {

namespace {

constexpr u64 kStepBytes = 64ull << 20;  // (progress said, and a stop looked for, this often while indexing)
constexpr u64 kDecodeMost = 512ull << 20;   // (a larger file is not decoded: EncodingFeature's limit for a text)
constexpr u64 kSampleRows = 4096;        // (rows a column's type is guessed from)
constexpr u64 kDistinctMost = 100'000;   // (distinct values counted up to this many)

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

bool cell_int(std::string_view s, i64* out = nullptr) {
    s = trim(s);
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    i64 v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || end != s.data() + s.size() || s.empty()) return false;
    if (out) *out = v;
    return true;
}

// Quotes, everywhere in this file: one opens only as the first character of
// a field (elsewhere, 3.5" say, it is text), and in a quoted field "" is a
// quote and a single one ends the quoting.

// Past the quote that ends a quoted text which goes on at i (npos: it does
// not end in s), its text put in *f if there is one.
size_t quote_end(std::string_view s, size_t i, std::string* f) {
    for (;;) {
        const size_t q = s.find('"', i);
        if (f) f->append(s.substr(i, q == std::string_view::npos ? q : q - i));
        if (q == std::string_view::npos) return q;
        i = q + 1;
        if (i >= s.size() || s[i] != '"') return i;
        if (f) f->push_back('"');
        ++i;
    }
}

// The field that starts at i: the place of the separator after it (npos:
// it is the line's last), its text, unquoted, put in *f if there is one.
size_t field_end(std::string_view line, char sep, size_t i, std::string* f) {
    if (i < line.size() && line[i] == '"') i = std::min(quote_end(line, i + 1, f), line.size());
    // (up to the separator: a field's text, or what follows a closing quote)
    const size_t s = line.find(sep, i);
    if (f) f->append(line.substr(i, s == std::string_view::npos ? s : s - i));
    return s;
}

// The fields of one line, unquoted, into out (as many as it has: a
// separator last has an empty field after it).
void split(std::string_view line, char sep, std::vector<std::string>& out) {
    out.clear();
    for (size_t i = 0;;) {
        std::string f;
        const size_t s = field_end(line, sep, i, &f);
        out.push_back(std::move(f));
        if (s == std::string_view::npos) return;
        i = s + 1;
    }
}

// Field c of a line, unquoted ("" past its last).
std::string field(std::string_view line, char sep, u32 c) {
    size_t i = 0;
    for (u32 k = 0; k < c; ++k) {
        const size_t s = field_end(line, sep, i, nullptr);
        if (s == std::string_view::npos) return {};
        i = s + 1;
    }
    std::string f;
    field_end(line, sep, i, &f);
    return f;
}

char sniff(std::string_view head) {
    const char cands[] = {',', '\t', ';', '|'};
    size_t counts[4] = {};
    bool starts = true;  // (a field may start here, whichever of them separates)
    for (size_t i = 0; i < head.size() && head[i] != '\n'; ++i) {
        if (head[i] == '"' && starts) {
            i = quote_end(head, i + 1, nullptr);
            if (i >= head.size() || head[i] == '\n') break;
        }
        starts = false;
        for (int k = 0; k < 4; ++k)
            if (head[i] == cands[k]) ++counts[k], starts = true;
    }
    int best = 0;
    for (int k = 1; k < 4; ++k)
        if (counts[k] > counts[best]) best = k;
    return cands[best];
}

bool ends_with_nocase(std::string_view s, std::string_view tail) {
    if (s.size() < tail.size()) return false;
    for (size_t i = 0; i < tail.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[s.size() - tail.size() + i])) != tail[i]) return false;
    return true;
}

}  // namespace

bool cell_number(std::string_view s, double* out) {
    s = trim(s);
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    if (s.empty()) return false;
    double v = 0;
    if (!whole_double(s, &v)) return false;
    if (out) *out = v;
    return true;
}

bool cell_null(std::string_view s) {
    s = trim(s);
    if (s.empty() || s == "NULL" || s == "null") return true;
    // (NaN, however a program writes it: nan, -nan, NAN, nan(0x1))
    if (s.front() == '-' || s.front() == '+') s.remove_prefix(1);
    double v = 0;
    return !s.empty() && (s.front() == 'n' || s.front() == 'N') && cell_number(s, &v) && std::isnan(v);
}

bool CellNumber::read(std::string_view s, CellNumber* out) {
    CellNumber n;
    if (!cell_number(s, &n.v) || std::isnan(n.v)) return false;
    if (std::fabs(n.v) >= 0x1p53) {  // (below it, a double is every whole number itself)
        s = trim(s);
        const bool minus = s.front() == '-';
        if (minus || s.front() == '+') s.remove_prefix(1);
        u64 whole = 0;
        if (const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), whole); ec == std::errc{} && end == s.data() + s.size()) {
            const double d = std::fabs(n.v);
            // (rounded up to 2^64, which a u64 does not hold: 0, as the subtraction wraps)
            n.rest = static_cast<i64>(whole - (d >= 0x1p64 ? 0 : static_cast<u64>(d)));
            if (minus) n.rest = -n.rest;
        }
    }
    *out = n;
    return true;
}

bool is_table_path(std::string_view path) { return ends_with_nocase(path, ".csv") || ends_with_nocase(path, ".tsv"); }

std::string TableSource::cell(u64 r, u32 c) const {
    std::vector<std::string> cells;
    row(r, cells);
    return c < cells.size() ? cells[c] : std::string();
}

TableStats TableSource::stats_there(u32 col, const std::stop_token&) const {
    TableStats s;
    s.col = col;
    return s;
}

CsvSource::~CsvSource() { unmap(); }

void CsvSource::unmap() {
    if (!mapped_ || !map_) return;
    unguard_mapping(map_);
    ::munmap(const_cast<char*>(map_), size_);
    map_ = nullptr, mapped_ = false;
}

// A file in another encoding (a spreadsheet's UTF-16 export, an old one in
// Latin-1 or Windows-1252) read as the UTF-8 text it says, as its text in a tab is; UTF-8 is
// left where it is, and so is one too large to hold twice.
void CsvSource::to_utf8() {
    const std::string_view all(map_, size_);
    const Encoding e = encoding_of(all);
    if (e == Encoding::kUtf8 || e == Encoding::kUtf8Bom || all.size() > kDecodeMost) return;
    std::string text;
    if (!encoding_decode(all, e, &text)) return;  // (not that after all: as its bytes are)
    unmap();
    owned_ = std::move(text);
    map_ = owned_.data();
    size_ = owned_.size();
}

std::unique_ptr<CsvSource> CsvSource::open_file(const std::string& path, std::stop_token stop, const std::function<void(u64, u64)>& progress, std::string* why) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);  // (never waiting for a named pipe's other end: it is refused below)
    if (fd < 0) return *why = std::strerror(errno), nullptr;
    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        *why = std::strerror(errno);
        ::close(fd);
        return nullptr;
    }
    if (!S_ISREG(st.st_mode)) {
        *why = "it is not a file";
        ::close(fd);
        return nullptr;
    }
    std::unique_ptr<CsvSource> s(new CsvSource);
    s->size_ = static_cast<size_t>(st.st_size);
    if (s->size_) {
        void* m = ::mmap(nullptr, s->size_, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m == MAP_FAILED) {
            *why = std::strerror(errno);
            ::close(fd);
            return nullptr;
        }
        guard_mapping(m, s->size_);  // (another program may cut the file short while its rows are read)
        ::madvise(m, s->size_, MADV_SEQUENTIAL);
        s->map_ = static_cast<const char*>(m);
        s->mapped_ = true;
    }
    ::close(fd);
    s->to_utf8();
    if (!s->index(path, stop, progress, why)) return nullptr;
    if (s->mapped_) ::madvise(const_cast<char*>(s->map_), s->size_, MADV_RANDOM);
    return s;
}

std::unique_ptr<CsvSource> CsvSource::from_bytes(std::string bytes, std::string_view name, std::stop_token stop, const std::function<void(u64, u64)>& progress, std::string* why, char sep) {
    std::unique_ptr<CsvSource> s(new CsvSource);
    s->owned_ = std::move(bytes);
    s->map_ = s->owned_.data();
    s->size_ = s->owned_.size();
    s->to_utf8();
    if (!s->index(name, stop, progress, why, sep)) return nullptr;
    return s;
}

bool CsvSource::index(std::string_view name, std::stop_token stop, const std::function<void(u64, u64)>& progress, std::string* why, char sep) {
    const char* const d = map_;
    const size_t n = size_;
    size_t at = n >= 3 && std::memcmp(d, "\xEF\xBB\xBF", 3) == 0 ? 3 : 0;  // (a byte order mark before the header)
    sep_ = sep ? sep : ends_with_nocase(name, ".tsv") ? '\t' : sniff(std::string_view(d + at, std::min<size_t>(n - at, 64 * 1024)));

    // The rows' starts: a line break ends one but in a quoted field.
    std::vector<u64> starts;
    starts.reserve(n / 64 + 16);
    bool quoted = false;
    u64 next_step = kStepBytes;
    size_t row_at = at;
    starts.push_back(row_at);
    while (at < n) {
        const char* nl = static_cast<const char*>(std::memchr(d + at, '\n', n - at));
        const size_t end = nl ? static_cast<size_t>(nl - d) : n;
        for (size_t q = at; q < end; ++q) {
            const char* const found = static_cast<const char*>(std::memchr(d + q, '"', end - q));
            if (!found) break;
            q = static_cast<size_t>(found - d);
            if (!quoted) quoted = q == row_at || d[q - 1] == sep_;
            else if (q + 1 < end && d[q + 1] == '"') ++q;
            else quoted = false;
        }
        at = end + 1;
        if (!quoted && end < n) {
            row_at = at;
            if (row_at < n) starts.push_back(row_at);
        }
        if (at >= next_step) {
            next_step += kStepBytes;
            if (stop.stop_requested()) return why->clear(), false;
            if (progress) progress(at, n);
        }
    }
    starts.push_back(n);  // (the end)
    if (starts.size() < 2 || starts.front() >= n) {  // (nothing in it: no columns)
        starts_.clear();
        return true;
    }

    // The header: the columns' names.
    starts_ = std::move(starts);
    std::vector<std::string> cells;
    split(line(~0ull), sep_, cells);
    starts_.erase(starts_.begin());  // (data rows from here on)
    u32 ncols = static_cast<u32>(cells.size());
    const u64 sample = std::min<u64>(rows(), kSampleRows);
    std::vector<std::vector<std::string>> first(sample);
    for (u64 r = 0; r < sample; ++r) {
        split(line(r), sep_, first[r]);
        ncols = std::max<u32>(ncols, static_cast<u32>(first[r].size()));
    }
    cols_.assign(ncols, {});
    for (u32 c = 0; c < ncols; ++c) {
        const std::string nm = c < cells.size() ? std::string(trim(cells[c])) : std::string();
        cols_[c].name = nm.empty() ? "column " + std::to_string(c + 1) : nm;
        bool any = false, ints = true, nums = true;
        for (u64 r = 0; r < sample && (ints || nums); ++r) {
            if (c >= first[r].size() || cell_null(first[r][c])) continue;
            any = true;
            if (ints && !cell_int(first[r][c])) ints = false;
            if (!ints && nums && !cell_number(first[r][c], nullptr)) nums = false;
        }
        cols_[c].type = !any ? ColType::kText : ints ? ColType::kInt : nums ? ColType::kFloat : ColType::kText;
    }
    if (progress) progress(n, n);
    return true;
}

// Data row r (~0: the header, while starts_ still has it first): its line,
// without its line break.
std::string_view CsvSource::line(u64 r) const {
    const u64 i = r == ~0ull ? 0 : r;
    const u64 b = starts_[i];
    u64 e = starts_[i + 1];
    while (e > b && (map_[e - 1] == '\n' || map_[e - 1] == '\r')) --e;
    return std::string_view(map_ + b, e - b);
}

void CsvSource::row(u64 r, std::vector<std::string>& out) const {
    if (r >= rows()) {
        out.assign(cols_.size(), {});
        return;
    }
    split(line(r), sep_, out);
    out.resize(cols_.size());
}

std::string CsvSource::cell(u64 r, u32 c) const {
    if (r >= rows() || c >= cols_.size()) return {};
    return field(line(r), sep_, c);
}

// ---------------------------------------------------------------- filters

bool TableFilter::parse(u32 col, std::string_view typed, TableFilter* out, std::string* why) {
    TableFilter f;
    f.col = col;
    std::string_view s = trim(typed);
    f.text = std::string(s);
    if (s.empty()) return *why = "nothing to filter by", false;
    static const struct {
        std::string_view sign;
        FilterTest::Op op;
        bool no;
    } signs[] = {{">=", FilterTest::kGe, false}, {"<=", FilterTest::kLe, false}, {"!=", FilterTest::kEq, true}, {"==", FilterTest::kEq, false}, {"!~", FilterTest::kMatch, true},
                 {">", FilterTest::kGt, false},  {"<", FilterTest::kLt, false},  {"~", FilterTest::kMatch, false}, {"=", FilterTest::kEq, false}};
    FilterTest t;
    t.op = FilterTest::kEq, t.field = col;
    bool no = s == "!null";
    if (no) s = "null";
    for (const auto& o : signs)
        if (s.starts_with(o.sign)) {
            t.op = o.op, no = o.no;
            s = trim(s.substr(o.sign.size()));
            break;
        }
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2), t.quoted = true;
    if (s.empty()) return *why = "nothing to compare with", false;
    t.value = std::string(s);
    if (!filter_value(&t, why)) return false;
    f.tree = std::make_shared<FieldFilter>(FieldFilter::of(std::move(t), no));
    *out = std::move(f);
    return true;
}

namespace {

class ColumnNames final : public FilterNames {
public:
    explicit ColumnNames(const std::vector<TableColumn>& columns) : columns_(columns) {}
    bool any_name() const override { return false; }
    bool known(std::string_view name) override { return find(name) < columns_.size(); }
    bool field(FilterTest* t, std::string* why) override {
        t->field = static_cast<u32>(find(t->name));
        if (t->field < columns_.size()) return true;
        *why = "No column is called " + t->name;
        for (size_t i = 0; i < columns_.size() && i < 8; ++i) *why += (i ? ", " : ". There are ") + columns_[i].name;
        if (columns_.size() > 8) *why += "\xE2\x80\xA6";
        return false;
    }

private:
    // (By its name as it is, else in any case.)
    size_t find(std::string_view name) const {
        size_t like = columns_.size();
        for (size_t i = 0; i < columns_.size(); ++i) {
            if (columns_[i].name == name) return i;
            if (like == columns_.size() && small_letters(columns_[i].name) == small_letters(name)) like = i;
        }
        return like;
    }
    const std::vector<TableColumn>& columns_;
};

}  // namespace

bool TableFilter::parse_rows(const std::vector<TableColumn>& columns, std::string_view typed, TableFilter* out, std::string* why) {
    TableFilter f;
    f.col = kRows;
    f.text = std::string(trim(typed));
    if (f.text.empty()) return *why = "nothing to filter by", false;
    ColumnNames names(columns);
    FieldFilter tree;
    if (!FieldFilter::read(f.text, names, &tree, why)) return false;
    f.tree = std::make_shared<FieldFilter>(std::move(tree));
    *out = std::move(f);
    return true;
}

bool TableFilter::pass(std::string_view cell) const {
    return tree && tree->pass([&](const FilterTest& t) { return t.holds(cell); });
}

bool TableFilter::pass_row(const std::vector<std::string>& cells) const {
    return tree && tree->pass([&](const FilterTest& t) {
        if (t.op == FilterTest::kText) return std::ranges::any_of(cells, [&](const std::string& c) { return t.in(c); });
        return t.holds(t.field < cells.size() ? std::string_view(cells[t.field]) : std::string_view());
    });
}

bool TableSource::number_of(u64 r, u32 c, CellNumber* out) const { return CellNumber::read(cell(r, c), out); }

std::string TableSource::filter_hint() const { return "a text, or columns: score>3 and not city=Rome"; }

bool TableSource::filter_read(std::string_view typed, TableFilter* out, std::string* why) const { return TableFilter::parse_rows(columns(), typed, out, why); }

void TableSource::passing(const std::vector<TableFilter>& filters, u64 from, u64 to, std::vector<u32>* out, const std::stop_token& stop) const {
    std::vector<std::string> cells;
    for (u64 r = from; r < to; ++r) {
        if ((r & 0xFFFF) == 0 && stop.stop_requested()) return;
        bool ok = true;
        if (filters.size() == 1 && filters[0].col != TableFilter::kRows) {
            ok = filters[0].pass(cell(r, filters[0].col));
        } else {
            row(r, cells);
            ok = std::ranges::all_of(filters, [&](const TableFilter& f) { return f.pass_row(cells); });
        }
        if (ok) out->push_back(static_cast<u32>(r));
    }
}

std::vector<u32> table_filter(const TableSource& src, const std::vector<TableFilter>& filters, std::stop_token stop) {
    std::vector<u32> out;
    src.passing(filters, 0, src.rows(), &out, stop);
    if (stop.stop_requested()) out.clear();
    return out;
}

namespace {

// By one column.
void sort_by(const TableSource& src, std::vector<u32>& rows, u32 col, bool ascending, const std::stop_token& stop) {
    if (col >= src.columns().size()) return;
    const bool numeric = src.by(col) != TableSource::By::kText;
    std::vector<u32> pos(rows.size());
    for (u32 i = 0; i < pos.size(); ++i) pos[i] = i;
    if (numeric) {
        std::vector<CellNumber> keys(rows.size());
        for (size_t i = 0; i < rows.size(); ++i) {
            if ((i & 0xFFFF) == 0 && stop.stop_requested()) return;
            if (!src.number_of(rows[i], col, &keys[i])) keys[i].v = std::nan("");
        }
        std::ranges::stable_sort(pos, [&](u32 a, u32 b) {
            const CellNumber &x = keys[a], &y = keys[b];
            if (std::isnan(x.v) || std::isnan(y.v)) return !std::isnan(x.v) && std::isnan(y.v);  // (empty ones last, either way)
            return ascending ? x.compare(y) < 0 : x.compare(y) > 0;
        });
    } else {
        std::vector<std::string> keys(rows.size());
        for (size_t i = 0; i < rows.size(); ++i) {
            if ((i & 0xFFFF) == 0 && stop.stop_requested()) return;
            keys[i] = src.cell(rows[i], col);
        }
        std::ranges::stable_sort(pos, [&](u32 a, u32 b) {
            const bool ea = cell_null(keys[a]), eb = cell_null(keys[b]);
            if (ea || eb) return !ea && eb;
            return ascending ? keys[a] < keys[b] : keys[a] > keys[b];
        });
    }
    if (stop.stop_requested()) return;
    std::vector<u32> sorted(rows.size());
    for (size_t i = 0; i < pos.size(); ++i) sorted[i] = rows[pos[i]];
    rows = std::move(sorted);
}

}  // namespace

void table_sort(const TableSource& src, std::vector<u32>& rows, const TableSort& keys, std::stop_token stop) {
    for (size_t i = keys.size(); i-- > 0 && !stop.stop_requested();) sort_by(src, rows, keys[i].col, keys[i].asc, stop);  // (each stable: the first one last)
}

namespace {

// Where a row goes by the sort, as sort_by has it: its keys read once.
struct RowPlace {
    std::vector<CellNumber> numbers;
    std::vector<std::string> texts;
    RowPlace(const TableSource& src, u32 row, const TableSort& keys) : numbers(keys.size()), texts(keys.size()) {
        for (size_t k = 0; k < keys.size(); ++k) {
            if (src.by(keys[k].col) == TableSource::By::kText) texts[k] = src.cell(row, keys[k].col);
            else if (!src.number_of(row, keys[k].col, &numbers[k])) numbers[k].v = std::nan("");
        }
    }
    bool before(const RowPlace& o, const TableSource& src, const TableSort& keys) const {
        for (size_t k = 0; k < keys.size(); ++k) {
            int c = 0;
            if (src.by(keys[k].col) == TableSource::By::kText) {
                const bool ea = cell_null(texts[k]), eb = cell_null(o.texts[k]);
                if (ea != eb) return eb;
                if (!ea) c = texts[k].compare(o.texts[k]);
            } else {
                const bool ea = std::isnan(numbers[k].v), eb = std::isnan(o.numbers[k].v);
                if (ea != eb) return eb;
                if (!ea) c = numbers[k].compare(o.numbers[k]);
            }
            if (c) return keys[k].asc ? c < 0 : c > 0;
        }
        return false;
    }
};

}  // namespace

void table_extend(const TableSource& src, std::vector<u32>& rows, u64 from, const std::vector<TableFilter>& filters, const TableSort& given, std::stop_token stop) {
    TableSort keys = given;
    std::erase_if(keys, [&](const TableSortKey& k) { return k.col >= src.columns().size(); });
    std::vector<u32> more;
    if (filters.empty())
        for (u64 r = from; r < src.rows(); ++r) more.push_back(static_cast<u32>(r));
    else src.passing(filters, from, src.rows(), &more, stop);
    if (stop.stop_requested() || more.empty()) return;
    const size_t had = rows.size();
    if (keys.empty() || more.size() > had / 8) {  // (as many as that: sorted together in less time)
        rows.insert(rows.end(), more.begin(), more.end());
        if (!keys.empty()) std::ranges::sort(rows), table_sort(src, rows, keys, stop);
        return;
    }
    table_sort(src, more, keys, stop);
    std::vector<size_t> at(more.size());  // (each after those there that are equal: they came before it)
    for (size_t i = 0; i < more.size(); ++i) {
        if (stop.stop_requested()) return;
        const RowPlace one(src, more[i], keys);
        size_t lo = i ? at[i - 1] : 0, hi = had;
        while (lo < hi) {
            const size_t mid = lo + (hi - lo) / 2;
            if (one.before(RowPlace(src, rows[mid], keys), src, keys)) hi = mid;
            else lo = mid + 1;
        }
        at[i] = lo;
    }
    rows.resize(had + more.size());
    size_t end = had;
    for (size_t i = more.size(); i-- > 0;) {
        std::copy_backward(rows.begin() + static_cast<std::ptrdiff_t>(at[i]), rows.begin() + static_cast<std::ptrdiff_t>(end), rows.begin() + static_cast<std::ptrdiff_t>(end + i + 1));
        rows[at[i] + i] = more[i];
        end = at[i];
    }
}

i64 table_find(const TableSource& src, const std::vector<u32>& rows, u64 count, u64 from, std::string_view needle, i64 col, bool forward, std::stop_token stop) {
    if (!count || needle.empty()) return -1;
    const bool exact = std::ranges::any_of(needle, [](char ch) { return ch >= 'A' && ch <= 'Z'; });
    std::string want(needle);
    if (!exact) std::ranges::transform(want, want.begin(), [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
    auto holds = [&](std::string s) {
        if (!exact) std::ranges::transform(s, s.begin(), [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
        return s.find(want) != std::string::npos;
    };
    std::vector<std::string> cells;
    for (u64 k = 1; k <= count; ++k) {
        if ((k & 0xFFFF) == 0 && stop.stop_requested()) return -1;
        const u64 at = forward ? (from + k) % count : (from + count - k % count) % count;
        const u64 r = rows.empty() ? at : rows[at];
        if (col >= 0) {
            if (holds(src.cell(r, static_cast<u32>(col)))) return static_cast<i64>(at);
            continue;
        }
        src.row(r, cells);
        for (std::string& c : cells)
            if (holds(std::move(c))) return static_cast<i64>(at);
    }
    return -1;
}

TableStats table_stats(const TableSource& src, const std::vector<u32>& rows, bool all, u32 col, std::stop_token stop) {
    TableStats s;
    s.col = col;
    if (col >= src.columns().size()) return s;
    s.numeric = src.columns()[col].type != ColType::kText;
    const u64 n = all ? src.rows() : rows.size();
    std::unordered_set<std::string> seen;
    std::vector<double> nums;
    double mean = 0, m2 = 0;
    for (u64 i = 0; i < n; ++i) {
        if ((i & 0xFFFF) == 0 && stop.stop_requested()) return s;
        std::string c = src.cell(all ? i : rows[i], col);
        ++s.count;
        if (cell_null(c)) {
            ++s.nulls;
            continue;
        }
        if (seen.size() < kDistinctMost) seen.insert(c);
        else if (!seen.contains(c)) s.distinct_more = true;
        if (s.numeric) {
            double v = 0;
            if (!cell_number(c, &v)) continue;
            if (!std::isfinite(v)) {  // (NaN is empty, above: an infinity, which would make the mean and the bins none)
                ++s.infinite;
                continue;
            }
            if (nums.empty()) s.min = s.max = v;
            s.min = std::min(s.min, v), s.max = std::max(s.max, v);
            nums.push_back(v);
            const double d = v - mean;
            mean += d / static_cast<double>(nums.size());
            m2 += d * (v - mean);
        } else {
            if (s.shortest.empty() || c.size() < s.shortest.size()) s.shortest = c;
            if (c.size() > s.longest.size()) s.longest = std::move(c);
        }
    }
    s.distinct = seen.size();
    if (s.numeric && !nums.empty()) {
        s.mean = mean;
        s.sd = nums.size() > 1 ? std::sqrt(m2 / static_cast<double>(nums.size() - 1)) : 0;
        s.bins.assign(16, 0);
        const double span = s.max - s.min;
        for (const double v : nums) {
            const size_t b = span > 0 ? std::min<size_t>(15, static_cast<size_t>((v - s.min) / span * 16)) : 0;
            ++s.bins[b];
        }
    }
    return s;
}

namespace {

// A column's cells added up: as whole numbers while all are and the sum
// fits, and beside it as a double, with what each step rounds off kept.
struct Sum {
    i64 whole = 0;
    bool exact = true, any = false;
    double v = 0, off = 0;
    void add(std::string_view cell) {
        double d = 0;
        if (cell_null(cell) || !cell_number(cell, &d)) return;
        any = true;
        if (i64 i = 0; exact) exact = cell_int(cell, &i) && !__builtin_add_overflow(whole, i, &whole);
        const double t = v + d;
        if (std::isfinite(t)) off += std::fabs(v) >= std::fabs(d) ? (v - t) + d : (d - t) + v;
        v = t;
    }
    std::string text() const {
        if (!any) return {};
        if (exact) return std::to_string(whole);
        char b[40];
        std::snprintf(b, sizeof b, "%.15g", std::isfinite(v) ? v + off : v);
        return b;
    }
};

}  // namespace

std::string table_groups_too_many() { return "More than " + std::to_string(kTableGroupsMost / 1000) + ",000 different values: filter the rows first"; }

bool table_group(const TableSource& src, const std::vector<u32>& rows, bool all, const std::vector<u32>& by, const std::vector<u32>& sum, TableGroups* out, std::string* why, std::stop_token stop) {
    const std::vector<TableColumn>& cols = src.columns();
    for (const std::vector<u32>* of : {&by, &sum})
        for (const u32 c : *of)
            if (c >= cols.size()) return *why = "no such column", false;
    out->by.clear(), out->sums.clear(), out->groups.clear();
    for (const u32 c : by) out->by.push_back(cols[c].name);
    for (const u32 c : sum) out->sums.push_back(cols[c].name);
    std::unordered_map<std::string, size_t> at;  // (its values, each after its length)
    std::vector<std::vector<Sum>> sums;
    std::vector<std::string> cells;
    std::string key;
    const u64 n = all ? src.rows() : rows.size();
    for (u64 i = 0; i < n; ++i) {
        if ((i & 0xFFFF) == 0 && stop.stop_requested()) return false;
        src.row(all ? i : rows[i], cells);
        cells.resize(cols.size());
        key.clear();
        for (const u32 c : by) {
            const std::string_view v = trim(cells[c]);
            key += std::to_string(v.size()) + ':';
            key += v;
        }
        const auto [it, fresh] = at.try_emplace(key, out->groups.size());
        if (fresh) {
            if (out->groups.size() >= kTableGroupsMost) return *why = table_groups_too_many(), false;
            TableGroups::Group& g = out->groups.emplace_back();
            for (const u32 c : by) g.values.emplace_back(trim(cells[c]));
            sums.emplace_back(sum.size());
        }
        ++out->groups[it->second].rows;
        for (size_t k = 0; k < sum.size(); ++k) sums[it->second][k].add(cells[sum[k]]);
    }
    for (size_t g = 0; g < sums.size(); ++g)
        for (const Sum& s : sums[g]) out->groups[g].sums.push_back(s.text());
    return !stop.stop_requested();
}

std::string table_groups_csv(TableGroups g) {
    // (Each value's place in the order, worked out once: numbers, then text, then empty.)
    struct Value {
        int kind = 0;
        CellNumber n;
    };
    std::vector<std::vector<Value>> values(g.groups.size());
    std::vector<size_t> order(g.groups.size());
    for (size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
        for (const std::string& s : g.groups[i].values) {
            Value v;
            v.kind = cell_null(s) ? 2 : CellNumber::read(s, &v.n) ? 0 : 1;
            values[i].push_back(v);
        }
    }
    std::ranges::stable_sort(order, [&](size_t a, size_t b) {
        const TableGroups::Group &x = g.groups[a], &y = g.groups[b];
        if (x.rows != y.rows) return x.rows > y.rows;
        for (size_t k = 0; k < x.values.size(); ++k) {
            const Value &p = values[a][k], &q = values[b][k];
            if (p.kind != q.kind) return p.kind < q.kind;
            const int c = p.kind ? x.values[k].compare(y.values[k]) : p.n.compare(q.n);
            if (c) return c < 0;
        }
        return false;
    });
    std::string out;
    for (const std::string& s : g.by) out += csv_field(s) + ',';
    out += "rows";
    for (const std::string& s : g.sums) out += ',' + csv_field("sum of " + s);
    out += '\n';
    for (const size_t i : order) {
        const TableGroups::Group& x = g.groups[i];
        for (const std::string& s : x.values) out += csv_field(s) + ',';
        out += std::to_string(x.rows);
        for (const std::string& s : x.sums) out += ',' + csv_field(s);
        out += '\n';
    }
    return out;
}

std::string table_stats_encode(const TableStats& s) {
    blit_wire::Writer w;
    w.u32(s.col).u64(s.count).u64(s.nulls).u64(s.distinct).u8(s.distinct_more).u8(s.numeric);
    for (const double d : {s.min, s.max, s.mean, s.sd}) w.u64(std::bit_cast<uint64_t>(d));
    w.str(s.shortest).str(s.longest).u32(static_cast<uint32_t>(s.bins.size()));
    for (const u64 b : s.bins) w.u64(b);
    w.u64(s.infinite);
    return w.b;
}

bool table_stats_decode(std::string_view bytes, TableStats* out) {
    blit_wire::Reader r(bytes.data(), bytes.size());
    TableStats s;
    s.col = r.u32(), s.count = r.u64(), s.nulls = r.u64(), s.distinct = r.u64();
    s.distinct_more = r.u8() != 0, s.numeric = r.u8() != 0;
    for (double* d : {&s.min, &s.max, &s.mean, &s.sd}) *d = std::bit_cast<double>(r.u64());
    s.shortest = r.str(), s.longest = r.str();
    for (uint32_t n = r.u32(); n > 0 && r.ok && s.bins.size() < 4096; --n) s.bins.push_back(r.u64());
    if (!r.ok) return false;
    if (r.n > 0) s.infinite = r.u64();  // (an agent from before it says nothing of them)
    *out = std::move(s);
    return true;
}

}  // namespace blit
