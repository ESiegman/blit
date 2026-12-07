#include "matfile.hpp"

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <cstdio>
#include <cstring>

namespace blit {

namespace {

// The file's data types (miINT8 ...) and MATLAB's classes (mxCELL_CLASS ...).
enum : u32 {
    miINT8 = 1, miUINT8 = 2, miINT16 = 3, miUINT16 = 4, miINT32 = 5, miUINT32 = 6, miSINGLE = 7, miDOUBLE = 9,
    miINT64 = 12, miUINT64 = 13, miMATRIX = 14, miCOMPRESSED = 15, miUTF8 = 16, miUTF16 = 17, miUTF32 = 18,
};
enum : u8 {
    mxCELL = 1, mxSTRUCT = 2, mxOBJECT = 3, mxCHAR = 4, mxSPARSE = 5, mxDOUBLE = 6, mxSINGLE = 7, mxINT8 = 8, mxUINT8 = 9,
    mxINT16 = 10, mxUINT16 = 11, mxINT32 = 12, mxUINT32 = 13, mxINT64 = 14, mxUINT64 = 15, mxFUNCTION = 16, mxOPAQUE = 17,
};

constexpr int kMostDepth = 64;  // (cells in cells in ...: a damaged file does not recurse without end)

// Bytes read in the file's order (swapped where it is the other endian).
struct Reader {
    std::string_view b;
    bool swap = false;
    u32 u32_at(size_t at) const {
        u32 v;
        std::memcpy(&v, b.data() + at, 4);
        return swap ? __builtin_bswap32(v) : v;
    }
};

size_t type_size(u32 t) {
    switch (t) {
        case miINT8: case miUINT8: case miUTF8: return 1;
        case miINT16: case miUINT16: case miUTF16: return 2;
        case miINT32: case miUINT32: case miSINGLE: case miUTF32: return 4;
        case miDOUBLE: case miINT64: case miUINT64: return 8;
        default: return 0;
    }
}

// One data element: its type and its bytes (a small one's packed into its tag).
struct Element {
    u32 type = 0;
    std::string_view data;
    size_t next = 0;  // where the element after it starts
};

bool element(const Reader& r, size_t at, Element* e, std::string* why) {
    if (at + 8 > r.b.size()) return *why = "the file ends in the middle of a value", false;
    const u32 first = r.u32_at(at);
    if (first >> 16) {  // (small: the size in the tag's upper half, the bytes in its second word)
        e->type = first & 0xFFFF;
        const u32 n = first >> 16;
        if (n > 4) return *why = "a value's tag is damaged", false;
        e->data = r.b.substr(at + 4, n);
        e->next = at + 8;
        return true;
    }
    e->type = first;
    const u64 n = r.u32_at(at + 4);
    if (at + 8 + n > r.b.size()) return *why = "the file ends in the middle of a value", false;
    e->data = r.b.substr(at + 8, n);
    // (padded to 8 bytes, but a compressed one: its zlib stream is followed by the next at once)
    e->next = at + 8 + (e->type == miCOMPRESSED ? n : (n + 7) / 8 * 8);
    e->next = std::min<size_t>(e->next, r.b.size());
    return true;
}

// An element's numbers as doubles (or, for int64 and uint64 kept exactly, as
// their 64 bits), whatever type the file stored them in.
bool numbers(const Reader& r, const Element& e, std::vector<double>* out, std::vector<i64>* exact, u64 want, std::string* why) {
    const size_t sz = type_size(e.type);
    if (!sz) return *why = "a value's numbers are of an unknown type", false;
    const u64 n = e.data.size() / sz;
    if (n < want) return *why = "a value has fewer numbers than its size says", false;
    const char* p = e.data.data();
    auto get = [&](size_t i, auto x) {
        std::memcpy(&x, p + i * sizeof x, sizeof x);
        if (r.swap) {
            if constexpr (sizeof x == 2) x = static_cast<decltype(x)>(__builtin_bswap16(static_cast<uint16_t>(x)));
            else if constexpr (sizeof x == 4) {
                u32 bits;
                std::memcpy(&bits, &x, 4);
                bits = __builtin_bswap32(bits);
                std::memcpy(&x, &bits, 4);
            } else if constexpr (sizeof x == 8) {
                u64 bits;
                std::memcpy(&bits, &x, 8);
                bits = __builtin_bswap64(bits);
                std::memcpy(&x, &bits, 8);
            }
        }
        return x;
    };
    if (exact) exact->resize(want);
    out->resize(want);
    for (u64 i = 0; i < want; ++i) {
        double d = 0;
        i64 x = 0;
        switch (e.type) {
            case miINT8: x = get(i, int8_t{}); d = static_cast<double>(x); break;
            case miUINT8: case miUTF8: x = get(i, uint8_t{}); d = static_cast<double>(x); break;
            case miINT16: x = get(i, int16_t{}); d = static_cast<double>(x); break;
            case miUINT16: case miUTF16: x = get(i, uint16_t{}); d = static_cast<double>(x); break;
            case miINT32: x = get(i, int32_t{}); d = static_cast<double>(x); break;
            case miUINT32: case miUTF32: x = get(i, uint32_t{}); d = static_cast<double>(x); break;
            case miSINGLE: d = get(i, float{}); x = static_cast<i64>(d); break;
            case miDOUBLE: d = get(i, double{}); x = std::isfinite(d) && std::fabs(d) < 9.2e18 ? static_cast<i64>(d) : 0; break;
            case miINT64: x = get(i, int64_t{}); d = static_cast<double>(x); break;
            case miUINT64: {
                const u64 u = get(i, uint64_t{});
                x = static_cast<i64>(u);
                d = static_cast<double>(u);
                break;
            }
            default: break;
        }
        (*out)[i] = d;
        if (exact) (*exact)[i] = x;
    }
    return true;
}

std::string text_of(std::string_view s) {
    const size_t nul = s.find('\0');
    return std::string(nul == std::string_view::npos ? s : s.substr(0, nul));
}

bool matrix(const Reader& r, std::string_view body, MatValue* v, int depth, u64 most, std::string* why);

// A miMATRIX element (or a compressed one holding one) at `e`.
bool value(const Reader& r, const Element& e, MatValue* v, int depth, u64 most, std::string* why) {
    if (e.type == miMATRIX) return matrix(r, e.data, v, depth, most, why);
    if (e.type != miCOMPRESSED) return *why = "a value of an unknown kind", false;
    // Unpacked a piece at a time, up to `most`.
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return *why = "zlib could not start", false;
    auto own = std::make_shared<std::string>();
    std::string& out = *own;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(e.data.data()));
    z.avail_in = static_cast<uInt>(e.data.size());
    int rc = Z_OK;
    while (rc == Z_OK) {
        if (out.size() >= most) {
            inflateEnd(&z);
            return *why = "a compressed value is larger than can be read here", false;
        }
        const size_t had = out.size();
        out.resize(had + std::max<size_t>(1u << 16, std::min<size_t>(had, 64u << 20)));
        z.next_out = reinterpret_cast<Bytef*>(out.data() + had);
        z.avail_out = static_cast<uInt>(out.size() - had);
        rc = inflate(&z, Z_NO_FLUSH);
        out.resize(out.size() - z.avail_out);
    }
    inflateEnd(&z);
    if (rc != Z_STREAM_END && out.size() < 8) return *why = "a compressed value is damaged", false;
    Reader inner{out, r.swap};
    Element ie;
    if (!element(inner, 0, &ie, why)) return false;
    if (ie.type != miMATRIX) return *why = "a compressed value holds no matrix", false;
    return matrix(inner, ie.data, v, depth, most, why);
}

bool matrix(const Reader& r, std::string_view body, MatValue* v, int depth, u64 most, std::string* why) {
    if (depth > kMostDepth) return *why = "values nested too deep", false;
    if (body.empty()) {  // (an empty cell's or field's: [])
        v->cls = mxDOUBLE;
        v->dims = {0, 0};
        return true;
    }
    // The element's own bytes as a reader of their own (offsets from 0).
    const Reader in{body, r.swap};
    Element flags, dims, name;
    if (!element(in, 0, &flags, why) || !element(in, flags.next, &dims, why) || !element(in, dims.next, &name, why)) return false;
    if (flags.data.size() < 8) return *why = "a value's flags are damaged", false;
    {
        std::vector<double> f;
        if (!numbers(in, flags, &f, nullptr, 2, why)) return false;
        const u32 word = static_cast<u32>(f[0]);
        v->cls = static_cast<u8>(word & 0xFF);
        v->complex = (word >> 8) & 0x08;
        v->logical = (word >> 8) & 0x02;
    }
    {
        std::vector<double> d;
        const u64 n = dims.data.size() / std::max<size_t>(1, type_size(dims.type));
        if (!numbers(in, dims, &d, nullptr, n, why)) return false;
        v->dims.clear();
        for (const double x : d) v->dims.push_back(x < 0 ? 0 : static_cast<u64>(x));
        while (v->dims.size() < 2) v->dims.push_back(1);
    }
    if (v->name.empty()) v->name = text_of(name.data);
    size_t at = name.next;
    const u64 n = v->count();
    if (n > (most / 8) && v->cls != mxSPARSE) return *why = "a value is larger than can be read here", false;
    switch (v->cls) {
        case mxDOUBLE: case mxSINGLE: case mxINT8: case mxUINT8: case mxINT16: case mxUINT16: case mxINT32: case mxUINT32:
        case mxINT64: case mxUINT64: case mxCHAR: {
            Element re;
            if (!element(in, at, &re, why)) return false;
            if (v->cls == mxCHAR && re.type == miUTF8) {  // (characters as UTF-8: each character's code)
                v->re.clear();
                for (size_t i = 0; i < re.data.size() && v->re.size() < n;) {
                    const unsigned char c = static_cast<unsigned char>(re.data[i]);
                    const size_t len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
                    u32 cp = len == 1 ? c : c & (0x3F >> (len - 1));
                    for (size_t k = 1; k < len && i + k < re.data.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(re.data[i + k]) & 0x3F);
                    v->re.push_back(cp);
                    i += len;
                }
                v->re.resize(n, ' ');
                return true;
            }
            const bool exact = v->cls == mxINT64 || v->cls == mxUINT64;
            if (!numbers(in, re, &v->re, exact ? &v->ints : nullptr, n, why)) return false;
            if (v->complex) {
                Element im;
                if (!element(in, re.next, &im, why) || !numbers(in, im, &v->im, nullptr, n, why)) return false;
            }
            return true;
        }
        case mxSPARSE: {
            // ir (each value's row), jc (where each column's values start), then the values.
            Element ir, jc, pr;
            if (!element(in, at, &ir, why) || !element(in, ir.next, &jc, why) || !element(in, jc.next, &pr, why)) return false;
            std::vector<double> rows, starts;
            std::vector<i64> irs, jcs;
            const u64 cols = v->dims.size() > 1 ? v->dims[1] : 1;
            if (!numbers(in, jc, &starts, &jcs, cols + 1, why)) return false;
            const u64 nz = static_cast<u64>(std::max<i64>(0, jcs.back()));
            if (!numbers(in, ir, &rows, &irs, nz, why)) return false;
            if (!numbers(in, pr, &v->re, nullptr, nz, why)) return false;  // (a logical sparse matrix has its ones here too)
            if (v->complex) {
                Element pi;
                if (!element(in, pr.next, &pi, why) || !numbers(in, pi, &v->im, nullptr, nz, why)) return false;
            }
            v->ints = std::move(irs);
            v->ints.insert(v->ints.end(), jcs.begin(), jcs.end());
            return true;
        }
        case mxCELL: {
            v->kids.resize(n);
            for (u64 i = 0; i < n; ++i) {
                Element c;
                if (!element(in, at, &c, why)) return false;
                MatValue& k = v->kids[i];
                // ("{i,j}" by where it is, column by column)
                const u64 rows = v->dims[0] ? v->dims[0] : 1;
                k.name = v->dims.size() == 2 ? "{" + std::to_string(i % rows + 1) + "," + std::to_string(i / rows + 1) + "}" : "{" + std::to_string(i + 1) + "}";
                const std::string named = k.name;
                if (!value(in, c, &k, depth + 1, most, why)) return false;
                k.name = named;
                at = c.next;
            }
            return true;
        }
        case mxSTRUCT: case mxOBJECT: {
            if (v->cls == mxOBJECT) {
                Element cn;
                if (!element(in, at, &cn, why)) return false;
                v->class_name = text_of(cn.data);
                at = cn.next;
            }
            Element len, names;
            if (!element(in, at, &len, why) || !element(in, len.next, &names, why)) return false;
            std::vector<double> l;
            if (!numbers(in, len, &l, nullptr, 1, why)) return false;
            const size_t each = static_cast<size_t>(l[0]);
            if (each == 0 || each > 4096) return *why = "a struct's field names are damaged", false;
            const size_t nf = names.data.size() / each;
            for (size_t f = 0; f < nf; ++f) v->fields.push_back(text_of(names.data.substr(f * each, each)));
            at = names.next;
            v->kids.resize(n * nf);
            for (u64 i = 0; i < n * nf; ++i) {
                Element c;
                if (!element(in, at, &c, why)) return false;
                MatValue& k = v->kids[i];
                k.name = v->fields[i % nf];
                const std::string named = k.name;
                if (!value(in, c, &k, depth + 1, most, why)) return false;
                k.name = named;
                at = c.next;
            }
            return true;
        }
        case mxFUNCTION:
            v->note = "a function handle";
            return true;
        case mxOPAQUE: {
            // (MATLAB's newer objects: their class's name, the rest in the subsystem's data)
            Element a, b;
            if (element(in, at, &a, why) && element(in, a.next, &b, why)) v->class_name = text_of(b.data);
            why->clear();
            v->note = "MATLAB object: " + (v->class_name.empty() ? std::string("of a class not named") : v->class_name) + " (its values are in the file's MATLAB-only part, which is not read)";
            return true;
        }
        default:
            v->note = "of a class not read (" + std::to_string(v->cls) + ")";
            return true;
    }
}

// A number as a table or a glance shows it: whole numbers as such, others to
// as many digits as they need (up to 15, a single's 7), NaN, Inf, -Inf.
std::string num(double d, bool single = false) {
    if (std::isnan(d)) return "NaN";
    if (std::isinf(d)) return d < 0 ? "-Inf" : "Inf";
    char buf[40];
    if (d == std::floor(d) && std::fabs(d) < 1e15) std::snprintf(buf, sizeof buf, "%.0f", d);
    else std::snprintf(buf, sizeof buf, single ? "%.7g" : "%.15g", d);
    return buf;
}

std::string complex_num(double re, double im, bool single) {
    std::string s = num(re, single);
    s += im < 0 || std::signbit(im) ? " - " : " + ";
    return s + num(std::fabs(im), single) + "i";
}

void utf8(std::string& out, u32 cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Element i of a numeric value, as text.
std::string element_text(const MatValue& v, u64 i) {
    if (i >= v.re.size()) return {};
    if (v.cls == mxCHAR) {
        std::string s;
        utf8(s, static_cast<u32>(v.re[i]));
        return s;
    }
    if (v.logical) return v.re[i] != 0 ? "true" : "false";
    if (v.cls == mxINT64 && i < v.ints.size()) return std::to_string(v.ints[i]);
    if (v.cls == mxUINT64 && i < v.ints.size()) return std::to_string(static_cast<u64>(v.ints[i]));
    if (v.complex && i < v.im.size()) return complex_num(v.re[i], v.im[i], v.cls == mxSINGLE);
    return num(v.re[i], v.cls == mxSINGLE);
}

// Row r of a char matrix, as text (its columns, every page; UTF-16's
// surrogate pairs, as MATLAB keeps characters past the first 65536, joined).
std::string char_row(const MatValue& v, u64 r) {
    const u64 rows = v.dims[0] ? v.dims[0] : 1;
    std::string s;
    u32 high = 0;
    for (u64 i = r; i < v.re.size(); i += rows) {
        const u32 c = static_cast<u32>(v.re[i]);
        if (c >= 0xD800 && c < 0xDC00) {
            high = c;
            continue;
        }
        if (c >= 0xDC00 && c < 0xE000 && high) utf8(s, 0x10000 + ((high - 0xD800) << 10) + (c - 0xDC00));
        else utf8(s, c);
        high = 0;
    }
    return s;
}

bool numeric(const MatValue& v) { return v.cls >= mxDOUBLE && v.cls <= mxUINT64; }

u32 width_of_text(std::string_view s) {
    u32 w = 0;
    for (const char c : s)
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++w;
    return w;
}

void fit_widths(std::vector<TableColumn>& cols, const TableSource& src) {
    std::vector<std::string> cells;
    for (TableColumn& c : cols) c.width = std::max<u32>(c.width, width_of_text(c.name));
    for (u64 r = 0; r < std::min<u64>(src.rows(), 200); ++r) {
        src.row(r, cells);
        for (size_t c = 0; c < cols.size() && c < cells.size(); ++c) cols[c].width = std::max<u32>(cols[c].width, std::min<u32>(width_of_text(cells[c]), 40));
    }
}

// A list of values (a file's variables, a struct's fields, a cell array's
// cells, a struct array's elements): each opens.
class MatList final : public TableSource {
public:
    MatList(std::shared_ptr<const MatFile> file, std::vector<const MatValue*> items) : file_(std::move(file)), items_(std::move(items)) {
        cols_ = {{"Name"}, {"Class"}, {"Size"}, {"Value"}};
        fit_widths(cols_, *this);
    }
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return items_.size(); }
    void row(u64 r, std::vector<std::string>& out) const override {
        out.assign(4, {});
        if (r >= items_.size()) return;
        const MatValue& v = *items_[r];
        out[0] = v.name;
        out[1] = mat_class_name(v);
        out[2] = mat_size(v);
        out[3] = mat_glance(v);
    }
    std::shared_ptr<TableSource> open_row(u64 r, std::string* where) const override;
    std::string kind() const override { return "mat"; }

    std::shared_ptr<const MatFile> file_;
    std::vector<const MatValue*> items_;
    std::vector<TableColumn> cols_;
};

// A numeric, logical or char matrix: its rows, its columns (an N-D array's
// later pages to the right, named by where they are: "1", "(:,:,2) 1").
class MatMatrix final : public TableSource {
public:
    MatMatrix(std::shared_ptr<const MatFile> file, const MatValue* v) : file_(std::move(file)), v_(v) {
        const MatValue& m = *v_;
        rows_ = m.dims[0];
        if (m.cls == mxCHAR) {
            cols_ = {{"Text"}};
        } else {
            u64 per = 1;
            for (size_t i = 1; i < m.dims.size(); ++i) per *= m.dims[i];
            // (a row vector as a column: one row per element is easier to read)
            if (rows_ == 1 && m.dims.size() == 2 && per > 1) {
                flipped_ = true;
                rows_ = per;
                per = 1;
            }
            cols_n_ = std::min<u64>(per, kMostCols);
            const ColType type = m.complex ? ColType::kText : m.cls == mxDOUBLE || m.cls == mxSINGLE ? ColType::kFloat : ColType::kInt;
            for (u64 c = 0; c < cols_n_; ++c) {
                TableColumn col;
                col.type = type;
                if (m.dims.size() > 2) {
                    // (:,j,k,...): j, and the page's subscripts after it
                    std::string page;
                    u64 rest = c / m.dims[1];
                    for (size_t d = 2; d < m.dims.size(); ++d) {
                        page += "," + std::to_string(rest % m.dims[d] + 1);
                        rest /= m.dims[d];
                    }
                    col.name = (c % m.dims[1] == 0 || c == 0 ? "(:,:" + page + ") " : std::string()) + std::to_string(c % m.dims[1] + 1);
                } else {
                    col.name = flipped_ ? std::string("Value") : std::to_string(c + 1);
                }
                cols_.push_back(std::move(col));
            }
        }
        fit_widths(cols_, *this);
    }
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return rows_; }
    void row(u64 r, std::vector<std::string>& out) const override {
        const MatValue& m = *v_;
        out.assign(cols_.size(), {});
        if (r >= rows_) return;
        if (m.cls == mxCHAR) {
            out[0] = char_row(m, r);
            return;
        }
        if (flipped_) {
            out[0] = element_text(m, r);
            return;
        }
        for (u64 c = 0; c < cols_n_; ++c) out[c] = element_text(m, c * rows_ + r);
    }
    std::string kind() const override { return "mat"; }

    static constexpr u64 kMostCols = 4096;
    std::shared_ptr<const MatFile> file_;
    const MatValue* v_;
    std::vector<TableColumn> cols_;
    u64 rows_ = 0, cols_n_ = 0;
    bool flipped_ = false;
};

// A sparse matrix: its values, by row and column.
class MatSparse final : public TableSource {
public:
    MatSparse(std::shared_ptr<const MatFile> file, const MatValue* v) : file_(std::move(file)), v_(v) {
        cols_ = {{"Row", ColType::kInt}, {"Column", ColType::kInt}, {"Value", v->complex ? ColType::kText : v->logical ? ColType::kText : ColType::kFloat}};
        nz_ = v->re.size();
        // (each value's column, from where each column starts)
        const u64 ncols = v->dims.size() > 1 ? v->dims[1] : 1;
        col_of_.resize(nz_);
        for (u64 c = 0; c < ncols; ++c) {
            const i64 from = v->ints[nz_ + c], to = v->ints[nz_ + c + 1];
            for (i64 k = std::max<i64>(from, 0); k < to && static_cast<u64>(k) < nz_; ++k) col_of_[static_cast<size_t>(k)] = c;
        }
        fit_widths(cols_, *this);
    }
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return nz_; }
    void row(u64 r, std::vector<std::string>& out) const override {
        out.assign(3, {});
        if (r >= nz_) return;
        out[0] = std::to_string(v_->ints[r] + 1);
        out[1] = std::to_string(col_of_[r] + 1);
        out[2] = element_text(*v_, r);
    }
    std::string kind() const override { return "mat"; }

    std::shared_ptr<const MatFile> file_;
    const MatValue* v_;
    std::vector<TableColumn> cols_;
    std::vector<u64> col_of_;
    u64 nz_ = 0;
};

std::shared_ptr<TableSource> open_value(const std::shared_ptr<const MatFile>& file, const MatValue& v) {
    if (!v.note.empty()) return nullptr;
    if (v.cls == mxSPARSE) return std::make_shared<MatSparse>(file, &v);
    if (numeric(v) || v.cls == mxCHAR) return v.count() > (v.cls == mxCHAR ? 0u : 1u) ? std::make_shared<MatMatrix>(file, &v) : nullptr;  // (a number alone: its row says it)
    if (v.cls == mxCELL) {
        std::vector<const MatValue*> items;
        for (const MatValue& k : v.kids) items.push_back(&k);
        return std::make_shared<MatList>(file, std::move(items));
    }
    if (v.cls == mxSTRUCT || v.cls == mxOBJECT) {
        const size_t nf = v.fields.size();
        const u64 n = v.count();
        if (n == 1 || nf == 0) {  // (one element: its fields)
            std::vector<const MatValue*> items;
            for (size_t f = 0; f < nf && f < v.kids.size(); ++f) items.push_back(&v.kids[f]);
            return std::make_shared<MatList>(file, std::move(items));
        }
        // A struct array: its elements, each a struct of one (made here, kept with the list).
        auto list = std::make_shared<MatList>(file, std::vector<const MatValue*>{});
        auto elements = std::make_shared<std::vector<MatValue>>();
        elements->resize(n);
        for (u64 i = 0; i < n; ++i) {
            MatValue& e = (*elements)[i];
            e.name = "(" + std::to_string(i + 1) + ")";
            e.cls = v.cls;
            e.class_name = v.class_name;
            e.dims = {1, 1};
            e.fields = v.fields;
            for (size_t f = 0; f < nf; ++f) e.kids.push_back(v.kids[i * nf + f]);
        }
        // (the elements live as long as the file does: put beside it)
        struct Held : MatFile {
            std::shared_ptr<const MatFile> file;
            std::shared_ptr<std::vector<MatValue>> elements;
        };
        auto held = std::make_shared<Held>();
        held->file = file;
        held->elements = elements;
        for (const MatValue& e : *elements) list->items_.push_back(&e);
        list->file_ = held;
        fit_widths(list->cols_, *list);
        return list;
    }
    return nullptr;
}

std::shared_ptr<TableSource> MatList::open_row(u64 r, std::string* where) const {
    if (r >= items_.size()) return nullptr;
    const MatValue& v = *items_[r];
    auto src = open_value(file_, v);
    if (src && where) *where = v.name;
    return src;
}

}  // namespace

u64 MatValue::count() const {
    u64 n = 1;
    for (const u64 d : dims) n *= d;
    return dims.empty() ? 0 : n;
}

bool is_mat_path(std::string_view path) {
    if (path.size() < 4) return false;
    std::string end(path.substr(path.size() - 4));
    for (char& c : end) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return end == ".mat";
}

bool mat_is_hdf5(std::string_view head) {
    constexpr std::string_view kHdf5("\x89HDF\r\n\x1a\n", 8);
    return head.starts_with(kHdf5) || head.starts_with("MATLAB 7.3 MAT-file") || (head.size() >= 520 && head.substr(512, 8) == kHdf5);
}

namespace {

// MATLAB 4's: matrices one after another, each a header of five 32-bit
// numbers (its type MOPT, rows, columns, whether it has imaginary parts,
// its name's length), its name, its values column by column (real, then
// imaginary). M: 0 little-endian, 1 big-endian; P: double, single, int32,
// int16, uint16, uint8; T: 0 numbers, 1 text, 2 sparse (rows of i, j,
// value; its last row its size).
bool v4_header(std::string_view bytes, size_t at, bool swap, i32 h[5]) {
    if (at + 20 > bytes.size()) return false;
    for (int k = 0; k < 5; ++k) {
        u32 x = 0;
        std::memcpy(&x, bytes.data() + at + 4 * k, 4);
        if (swap) x = __builtin_bswap32(x);
        h[k] = static_cast<i32>(x);
    }
    const i32 type = h[0];
    const int m = type / 1000, o = type / 100 % 10, p = type / 10 % 10, t = type % 10;
    return type >= 0 && m <= 1 && o == 0 && p <= 5 && t <= 2 && h[1] >= 0 && h[2] >= 0 && (h[3] == 0 || h[3] == 1) && h[4] > 0 && h[4] < 4096;
}

bool mat_read_v4(std::string_view bytes, MatFile* out, std::string* why, u64 most) {
    // (Its byte order from its first header: the one that reads as one.)
    i32 h[5];
    bool swap = false;
    if (!v4_header(bytes, 0, false, h)) {
        if (!v4_header(bytes, 0, true, h)) return *why = "not a MAT-file", false;
        swap = true;
    }
    out->header = "MATLAB 4 MAT-file";
    static constexpr u32 kSize[] = {8, 4, 4, 2, 2, 1};
    for (size_t at = 0; at < bytes.size();) {
        if (!v4_header(bytes, at, swap, h)) return *why = "a MAT-file of MATLAB 4 damaged at byte " + std::to_string(at), false;
        const int p = h[0] / 10 % 10, t = h[0] % 10;
        const u64 rows = static_cast<u64>(h[1]), cols = static_cast<u64>(h[2]), n = rows * cols, size = kSize[p];
        const bool complex = h[3] == 1;
        at += 20;
        const u64 name_len = static_cast<u64>(h[4]);
        if (at + name_len > bytes.size()) return *why = "a MAT-file of MATLAB 4 cut short", false;
        MatValue v;
        v.name = std::string(bytes.substr(at, name_len));
        if (const size_t nul = v.name.find('\0'); nul != std::string::npos) v.name.resize(nul);
        at += name_len;
        const u64 parts = complex ? 2 : 1;
        if (n > most / size / parts || at + n * size * parts > bytes.size()) return *why = "a MAT-file of MATLAB 4 cut short (" + v.name + ")", false;
        auto read = [&](std::vector<double>* to) {
            to->resize(n);
            for (u64 i = 0; i < n; ++i) {
                const char* b = bytes.data() + at + i * size;
                u64 raw = 0;
                std::memcpy(&raw, b, size);
                if (swap) raw = size == 8 ? __builtin_bswap64(raw) : size == 4 ? __builtin_bswap32(static_cast<u32>(raw)) : size == 2 ? __builtin_bswap16(static_cast<u16>(raw)) : raw;
                double x = 0;
                switch (p) {
                    case 0: std::memcpy(&x, &raw, 8); break;
                    case 1: { float f; const u32 r32 = static_cast<u32>(raw); std::memcpy(&f, &r32, 4); x = f; break; }
                    case 2: x = static_cast<i32>(static_cast<u32>(raw)); break;
                    case 3: x = static_cast<int16_t>(static_cast<u16>(raw)); break;
                    case 4: x = static_cast<u16>(raw); break;
                    default: x = static_cast<u8>(raw); break;
                }
                (*to)[i] = x;
            }
            at += n * size;
        };
        std::vector<double> re, im;
        read(&re);
        if (complex) read(&im);
        if (t == 2) {  // (sparse: i, j, value[, imaginary] columns; the last row says its size)
            v.cls = mxSPARSE;
            const u64 nz = rows ? rows - 1 : 0;
            const u64 width = cols;
            if (width < 3 || !rows) return *why = "a MAT-file of MATLAB 4 with a sparse matrix not read (" + v.name + ")", false;
            v.dims = {static_cast<u64>(std::max(0.0, re[nz])), static_cast<u64>(std::max(0.0, re[rows + nz]))};
            v.complex = width >= 4;
            std::vector<u64> order(nz);
            for (u64 k = 0; k < nz; ++k) order[k] = k;
            std::ranges::stable_sort(order, [&](u64 a, u64 b) { return re[rows + a] < re[rows + b]; });  // (by column)
            std::vector<i64> irs, jcs(v.dims[1] + 1, 0);
            for (const u64 k : order) {
                irs.push_back(static_cast<i64>(re[k]) - 1);
                v.re.push_back(re[2 * rows + k]);
                if (v.complex) v.im.push_back(re[3 * rows + k]);
                const u64 c = static_cast<u64>(std::max(1.0, re[rows + k])) - 1;
                if (c < v.dims[1]) ++jcs[c + 1];
            }
            for (size_t c = 1; c < jcs.size(); ++c) jcs[c] += jcs[c - 1];
            v.ints = std::move(irs);
            v.ints.insert(v.ints.end(), jcs.begin(), jcs.end());
        } else {
            v.cls = t == 1 ? mxCHAR : mxDOUBLE;
            v.dims = {rows, cols};
            v.complex = complex;
            v.re = std::move(re);
            v.im = std::move(im);
        }
        out->vars.push_back(std::move(v));
    }
    return true;
}

}  // namespace

bool mat_read(std::string_view bytes, MatFile* out, std::string* why, u64 most) {
    out->vars.clear();
    if (mat_is_hdf5(bytes.substr(0, std::min<size_t>(bytes.size(), 520)))) return *why = "a MAT-file of MATLAB 7.3 (HDF5): read as HDF5 (Python's h5py)", false;
    if (bytes.size() < 128 || !bytes.starts_with("MATLAB")) {
        if (mat_read_v4(bytes, out, why, most)) return true;
        return *why = "not a MAT-file", false;
    }
    out->header = text_of(bytes.substr(0, 116));
    while (!out->header.empty() && out->header.back() == ' ') out->header.pop_back();
    // ("MI" written as a 16-bit number: read as "IM", the file is little-endian)
    Reader r{bytes};
    bool little = false;
    if (bytes[126] == 'I' && bytes[127] == 'M') little = true;
    else if (bytes[126] == 'M' && bytes[127] == 'I') little = false;
    else return *why = "a MAT-file of a kind not read (" + out->header.substr(0, 40) + ")", false;
    r.swap = little != (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__);
    for (size_t at = 128; at + 8 <= bytes.size();) {
        Element e;
        if (!element(r, at, &e, why)) return false;
        MatValue v;
        if (e.type == miMATRIX || e.type == miCOMPRESSED) {
            if (!value(r, e, &v, 0, most, why)) return false;
            out->vars.push_back(std::move(v));
        }
        if (e.next <= at) break;
        at = e.next;
    }
    return true;
}

std::string mat_class_name(const MatValue& v) {
    if (v.logical) return "logical";
    static const char* const kNames[] = {"", "cell", "struct", "object", "char", "sparse", "double", "single", "int8", "uint8", "int16", "uint16", "int32", "uint32", "int64", "uint64", "function_handle", "opaque"};
    if (v.cls == mxSPARSE) return "sparse double";
    if ((v.cls == mxOBJECT || v.cls == mxOPAQUE) && !v.class_name.empty()) return v.class_name;
    if (v.cls < std::size(kNames)) return std::string(kNames[v.cls]) + (v.complex ? " complex" : "");
    return "class " + std::to_string(v.cls);
}

std::string mat_size(const MatValue& v) {
    std::string s;
    for (size_t i = 0; i < v.dims.size(); ++i) s += (i ? "x" : "") + std::to_string(v.dims[i]);
    return s;
}

std::string mat_glance(const MatValue& v) {
    if (!v.note.empty()) return v.note;
    const u64 n = v.count();
    if (v.cls == mxCHAR && v.dims.size() == 2 && v.dims[0] <= 1) {
        std::string s = char_row(v, 0);
        if (width_of_text(s) > 60) s = s.substr(0, 60) + "\xE2\x80\xA6";
        return "'" + s + "'";
    }
    if (numeric(v) && n == 1) return element_text(v, 0);
    if (numeric(v) && n == 0) return "[]";
    if (numeric(v) && v.dims.size() == 2 && (v.dims[0] == 1 || v.dims[1] == 1) && n <= 10) {
        std::string s = "[";
        for (u64 i = 0; i < n; ++i) s += (i ? (v.dims[0] == 1 ? " " : "; ") : "") + element_text(v, i);
        return s + "]";
    }
    if ((v.cls == mxSTRUCT || v.cls == mxOBJECT) && n == 1) {
        std::string s = "fields: ";
        for (size_t f = 0; f < v.fields.size(); ++f) {
            if (s.size() > 60) return s + ", \xE2\x80\xA6";
            s += (f ? ", " : "") + v.fields[f];
        }
        return s;
    }
    return mat_size(v) + " " + mat_class_name(v);
}

std::unique_ptr<TableSource> mat_table(std::shared_ptr<const MatFile> file) {
    std::vector<const MatValue*> items;
    for (const MatValue& v : file->vars) items.push_back(&v);
    return std::make_unique<MatList>(std::move(file), std::move(items));
}

}  // namespace blit
