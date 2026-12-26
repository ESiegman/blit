#include "matfile.hpp"
#include "inflate.hpp"
#include "utf8.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <map>
#include <mutex>
#include <cstdio>
#include <cstring>

#include "utf8.hpp"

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

// Bytes read in the file's order (swapped where it is the other endian),
// and what the whole file may still take once read (shared by every reader
// of it: a few bytes of a damaged or hostile file never ask for gigabytes).
struct Reader {
    std::string_view b;
    bool swap = false;
    u64* left = nullptr;
    bool parts = false;  // some arrays have their size alone (mat_read_objects)
    u32 u32_at(size_t at) const {
        u32 v;
        std::memcpy(&v, b.data() + at, 4);
        return swap ? __builtin_bswap32(v) : v;
    }
    bool take(u64 bytes) const {
        if (!left) return true;
        if (bytes > *left) return false;
        *left -= bytes;
        return true;
    }
    void give(u64 bytes) const {
        if (left) *left += bytes;
    }
};

// A number the file gives as a count, a size or a code, as one: 0 for NaN
// or below 0, `most` past it (1e300 converted as it is would be undefined).
u64 whole(double d, u64 most = ~0ull) {
    if (!(d > 0)) return 0;
    if (d >= static_cast<double>(most)) return most;
    return static_cast<u64>(d);
}

// A number as an int64 (0 where it is none or past one's range).
i64 to_i64(double d) { return std::isfinite(d) && std::fabs(d) < 9.2e18 ? static_cast<i64>(d) : 0; }

constexpr u32 kMostCode = 0x10FFFF;  // (a character's code: Unicode's last)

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
    if (!r.take(want * (exact ? 16 : 8))) return *why = "the file holds more than can be read here", false;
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
            case miSINGLE: d = get(i, float{}); x = to_i64(d); break;
            case miDOUBLE: d = get(i, double{}); x = to_i64(d); break;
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
    auto own = std::make_shared<std::string>();
    std::string& out = *own;
    const Unpacked u = inflate_to(e.data, Packed::kZlib, r.left ? std::min(most, *r.left) : most, &out);
    if (u == Unpacked::kLarge) return *why = "a compressed value is larger than can be read here", false;
    if (u != Unpacked::kWhole && out.size() < 8) return *why = "a compressed value is damaged", false;
    // (The unpacked bytes count while they are read, and are given back after.)
    const u64 held = out.size();
    if (!r.take(held)) return *why = "the file holds more than can be read here", false;
    Reader inner{out, r.swap, r.left, r.parts};
    Element ie;
    bool ok = element(inner, 0, &ie, why);
    if (ok && ie.type != miMATRIX) ok = (*why = "a compressed value holds no matrix", false);
    if (ok) ok = matrix(inner, ie.data, v, depth, most, why);
    r.give(held);
    return ok;
}

bool matrix(const Reader& r, std::string_view body, MatValue* v, int depth, u64 most, std::string* why) {
    if (depth > kMostDepth) return *why = "values nested too deep", false;
    if (body.empty()) {  // (an empty cell's or field's: [])
        v->cls = mxDOUBLE;
        v->dims = {0, 0};
        return true;
    }
    // The element's own bytes as a reader of their own (offsets from 0).
    const Reader in{body, r.swap, r.left, r.parts};
    Element flags, dims, name;
    if (!element(in, 0, &flags, why) || !element(in, flags.next, &dims, why) || !element(in, dims.next, &name, why)) return false;
    if (flags.data.size() < 8) return *why = "a value's flags are damaged", false;
    {
        std::vector<double> f;
        if (!numbers(in, flags, &f, nullptr, 2, why)) return false;
        const u32 word = static_cast<u32>(whole(f[0], 0xFFFFFFFF));
        v->cls = static_cast<u8>(word & 0xFF);
        v->complex = (word >> 8) & 0x08;
        v->logical = (word >> 8) & 0x02;
    }
    if (v->cls == mxOPAQUE) {
        // (no size: its name, its type system's ("MCOS"), its class's, then
        // its reference into the subsystem, a uint32 column: 0xDD000000, the
        // objects' dims, each one's number, the class's)
        v->dims = {1, 1};
        if (v->name.empty()) v->name = text_of(dims.data);
        Element cls_name, inner;
        if (!element(in, name.next, &cls_name, why) || !element(in, cls_name.next, &inner, why)) return false;
        v->class_name = text_of(cls_name.data);
        MatValue ref;
        if (!value(in, inner, &ref, depth + 1, most, why)) return false;
        if (text_of(name.data) == "MCOS" && ref.cls == mxUINT32 && ref.re.size() >= 4 && ref.re[0] == 0xDD000000) {
            const u64 nd = whole(ref.re[1], ref.re.size());
            if (nd >= 2 && ref.re.size() >= 3 + nd) {
                v->dims.clear();
                for (u64 i = 0; i < nd; ++i) v->dims.push_back(whole(ref.re[2 + i]));
                for (size_t i = 2 + nd; i < ref.re.size(); ++i) v->object.push_back(static_cast<u32>(whole(ref.re[i], 0xFFFFFFFF)));
            }
        } else {
            v->kids.push_back(std::move(ref));  // (the subsystem's FileWrapper__: its cell)
        }
        v->note = "MATLAB object: " + (v->class_name.empty() ? std::string("of a class not named") : v->class_name) + " (its values are in the file's MATLAB-only part, which could not be read)";
        return true;
    }
    {
        std::vector<double> d;
        const u64 n = dims.data.size() / std::max<size_t>(1, type_size(dims.type));
        if (!numbers(in, dims, &d, nullptr, n, why)) return false;
        v->dims.clear();
        for (const double x : d) v->dims.push_back(whole(x));
        while (v->dims.size() < 2) v->dims.push_back(1);
    }
    if (v->name.empty()) v->name = text_of(name.data);
    size_t at = name.next;
    const u64 n = v->count();
    if (n > (most / 8) && v->cls != mxSPARSE && !in.parts) return *why = "a value is larger than can be read here", false;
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
                if (!in.take(n * 8)) return *why = "the file holds more than can be read here", false;
                v->re.resize(n, ' ');
                return true;
            }
            if (in.parts && n && re.data.empty()) {
                v->left_out = true;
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
            if (cols >= most / 8) return *why = "a value is larger than can be read here", false;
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
            // (each cell at least a tag's 8 bytes of the value's own)
            if (n > (body.size() - at) / 8) return *why = "a cell array has fewer cells than its size says", false;
            if (!in.take(n * sizeof(MatValue))) return *why = "the file holds more than can be read here", false;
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
            const size_t each = whole(l[0], 4097);
            if (each == 0 || each > 4096) return *why = "a struct's field names are damaged", false;
            const size_t nf = names.data.size() / each;
            at = names.next;
            // (each value at least a tag's 8 bytes of the struct's own)
            if (n * nf > (body.size() - at) / 8) return *why = "a struct has fewer values than its size says", false;
            if (!in.take(n * nf * sizeof(MatValue))) return *why = "the file holds more than can be read here", false;
            for (size_t f = 0; f < nf; ++f) v->fields.push_back(text_of(names.data.substr(f * each, each)));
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

// Element i of a numeric value, as text.
std::string element_text(const MatValue& v, u64 i) {
    if (i >= v.re.size()) return {};
    if (v.cls == mxCHAR) {
        std::string s;
        append_utf8(&s, static_cast<u32>(whole(v.re[i], kMostCode)));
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
        const u32 c = static_cast<u32>(whole(v.re[i], kMostCode));
        if (c >= 0xD800 && c < 0xDC00) {
            high = c;
            continue;
        }
        if (c >= 0xDC00 && c < 0xE000 && high) append_utf8(&s, 0x10000 + ((high - 0xD800) << 10) + (c - 0xDC00));
        else append_utf8(&s, c);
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

// A list of values (a file's variables, a struct's fields, a cell array's
// cells, a struct array's elements): each opens.
class MatList final : public TableSource {
public:
    MatList(std::shared_ptr<const MatFile> file, std::vector<const MatValue*> items) : file_(std::move(file)), items_(std::move(items)) {
        cols_ = {{"Name"}, {"Class"}, {"Size"}, {"Value"}};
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

// A newer object read as its elements' text (string, datetime, duration, categorical).
bool texty(const MatValue& v) { return v.cls == mxOPAQUE && v.object.empty() && v.note.empty() && v.class_name != "table"; }
bool is_table(const MatValue& v) { return v.cls == mxOPAQUE && v.object.empty() && v.note.empty() && v.class_name == "table"; }

// Row r of a table's variable: its columns' elements on that row.
std::string row_text(const MatValue& col, u64 r) {
    const u64 rows = col.dims.empty() ? 0 : col.dims[0];
    if (r >= rows) return {};
    if (col.cls == mxCHAR) return char_row(col, r);
    const u64 per = rows ? col.count() / rows : 0;
    std::string s;
    for (u64 k = 0; k < per; ++k) s += (k ? " " : "") + mat_cell_text(col, k * rows + r);
    return s;
}

// A string, datetime, duration or categorical array: its elements' text in
// its rows and columns (a row vector as a column).
class MatTexts final : public TableSource {
public:
    MatTexts(std::shared_ptr<const MatFile> file, const MatValue* v) : file_(std::move(file)), v_(v) {
        rows_ = v->dims[0];
        u64 per = 1;
        for (size_t i = 1; i < v->dims.size(); ++i) per *= v->dims[i];
        if (rows_ == 1 && per > 1) {
            flipped_ = true;
            rows_ = per;
            per = 1;
        }
        cols_n_ = std::min<u64>(per, 4096);
        for (u64 c = 0; c < cols_n_; ++c) cols_.push_back({flipped_ ? std::string("Value") : std::to_string(c + 1)});
    }
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return rows_; }
    void row(u64 r, std::vector<std::string>& out) const override {
        out.assign(cols_.size(), {});
        if (r >= rows_) return;
        if (flipped_) out[0] = mat_cell_text(*v_, r);
        else
            for (u64 c = 0; c < cols_n_; ++c) out[c] = mat_cell_text(*v_, c * rows_ + r);
    }
    std::string kind() const override { return "mat"; }

    std::shared_ptr<const MatFile> file_;
    const MatValue* v_;
    std::vector<TableColumn> cols_;
    u64 rows_ = 0, cols_n_ = 0;
    bool flipped_ = false;
};

// A table: its variables as columns (its row names first), a row each;
// Enter on a row opens that row's values.
class MatTableOf final : public TableSource {
public:
    MatTableOf(std::shared_ptr<const MatFile> file, const MatValue* v) : file_(std::move(file)), v_(v) {
        if (!v->texts.empty()) cols_.push_back({"Row"});
        for (const MatValue& c : v->kids) {
            TableColumn col{c.name};
            if (numeric(c) && !c.complex && !c.logical && c.count() == v->dims[0]) col.type = c.cls == mxDOUBLE || c.cls == mxSINGLE ? ColType::kFloat : ColType::kInt;
            cols_.push_back(std::move(col));
        }
    }
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return v_->dims[0]; }
    void row(u64 r, std::vector<std::string>& out) const override {
        out.assign(cols_.size(), {});
        if (r >= v_->dims[0]) return;
        size_t at = 0;
        if (!v_->texts.empty()) out[at++] = r < v_->texts.size() ? v_->texts[r] : std::string();
        for (const MatValue& c : v_->kids) out[at++] = row_text(c, r);
    }
    std::string kind() const override { return "mat"; }

    std::shared_ptr<const MatFile> file_;
    const MatValue* v_;
    std::vector<TableColumn> cols_;
};

// A struct array's elements, each a struct of one: read where they are, none copied.
class MatElements final : public TableSource {
public:
    MatElements(std::shared_ptr<const MatFile> file, const MatValue* v) : file_(std::move(file)), v_(v), n_(v->fields.empty() ? 0 : v->kids.size() / v->fields.size()) {
        cols_ = {{"Name"}, {"Class"}, {"Size"}, {"Value"}};
        MatValue one;  // (what each says of itself: they have the same fields)
        one.cls = v->cls, one.class_name = v->class_name, one.dims = {1, 1}, one.fields = v->fields;
        said_ = {std::string(), mat_class_name(one), mat_size(one), mat_glance(one)};
    }
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return n_; }
    void row(u64 r, std::vector<std::string>& out) const override {
        out.assign(4, {});
        if (r >= n_) return;
        out = said_;
        out[0] = name(r);
    }
    std::shared_ptr<TableSource> open_row(u64 r, std::string* where) const override {
        if (r >= n_) return nullptr;
        const size_t nf = v_->fields.size();
        std::vector<const MatValue*> items;
        for (size_t f = 0; f < nf; ++f) items.push_back(&v_->kids[r * nf + f]);
        if (where) *where = name(r);
        return std::make_shared<MatList>(file_, std::move(items));
    }
    std::string kind() const override { return "mat"; }

private:
    static std::string name(u64 r) { return "(" + std::to_string(r + 1) + ")"; }
    std::shared_ptr<const MatFile> file_;
    const MatValue* v_;
    u64 n_;
    std::vector<TableColumn> cols_;
    std::vector<std::string> said_;
};

// (`alone`: a single string or datetime too, whose row says it all otherwise)
std::unique_ptr<TableSource> open_value(const std::shared_ptr<const MatFile>& file, const MatValue& v, bool alone = false) {
    if (!v.note.empty()) return nullptr;
    if (texty(v)) return v.count() > (alone ? 0u : 1u) ? std::make_unique<MatTexts>(file, &v) : nullptr;
    if (is_table(v)) return std::make_unique<MatTableOf>(file, &v);
    if (v.cls == mxSPARSE) return std::make_unique<MatSparse>(file, &v);
    if (numeric(v) || v.cls == mxCHAR) return v.count() > (v.cls == mxCHAR ? 0u : 1u) ? std::make_unique<MatMatrix>(file, &v) : nullptr;  // (a number alone: its row says it)
    if (v.cls == mxCELL) {
        std::vector<const MatValue*> items;
        for (const MatValue& k : v.kids) items.push_back(&k);
        return std::make_unique<MatList>(file, std::move(items));
    }
    if (v.cls == mxSTRUCT || v.cls == mxOBJECT) {
        const size_t nf = v.fields.size();
        const u64 n = v.count();
        if (n == 1 || nf == 0) {  // (one element: its fields)
            std::vector<const MatValue*> items;
            for (size_t f = 0; f < nf && f < v.kids.size(); ++f) items.push_back(&v.kids[f]);
            return std::make_unique<MatList>(file, std::move(items));
        }
        return std::make_unique<MatElements>(file, &v);  // (a struct array: its elements)
    }
    return nullptr;
}

std::shared_ptr<TableSource> MatList::open_row(u64 r, std::string* where) const {
    if (r >= items_.size()) return nullptr;
    const MatValue& v = *items_[r];
    std::shared_ptr<TableSource> src = open_value(file_, v);
    if (src && where) *where = v.name;
    return src;
}

}  // namespace

u64 MatValue::count() const {
    // (past 2^64: as many as can be, so that a damaged size is too large
    // rather than wrapped round to a small one)
    if (dims.empty()) return 0;
    u64 n = 1;
    bool over = false;
    for (const u64 d : dims) {
        if (d == 0) return 0;
        if (n > ~0ull / d) over = true;
        else n *= d;
    }
    return over ? ~0ull : n;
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
    u64 left = most;  // (what the whole file may take once read)
    const Reader budget{bytes, swap, &left};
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
        const std::string too_large = "a MAT-file of MATLAB 4 that holds more than can be read here (" + v.name + ")";
        if (!budget.take(n * 8 * parts)) return *why = too_large, false;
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
            v.dims = {whole(re[nz]), whole(re[rows + nz])};
            // (Where each column starts: as many as the file says, however few
            // its values. A few bytes may ask for no more than an eighth of all.)
            if (v.dims[1] >= most / 64 || !budget.take((v.dims[1] + 1 + nz * 4) * 8)) return *why = too_large, false;
            v.complex = width >= 4;
            std::vector<u64> order(nz);
            for (u64 k = 0; k < nz; ++k) order[k] = k;
            std::ranges::stable_sort(order, [&](u64 a, u64 b) { return re[rows + a] < re[rows + b]; });  // (by column)
            v.ints.assign(nz + v.dims[1] + 1, 0);  // (each value's row, then where each column starts)
            i64* const starts = v.ints.data() + nz;
            for (u64 i = 0; i < nz; ++i) {
                const u64 k = order[i];
                v.ints[i] = to_i64(re[k]) - 1;
                v.re.push_back(re[2 * rows + k]);
                if (v.complex) v.im.push_back(re[3 * rows + k]);
                const u64 c = std::max<u64>(1, whole(re[rows + k])) - 1;
                if (c < v.dims[1]) ++starts[c + 1];
            }
            for (u64 c = 1; c <= v.dims[1]; ++c) starts[c] += starts[c - 1];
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

namespace {

// ---- Time zones, from the system's tz database (TZif files) ----

i64 days_from_civil(i64 y, unsigned m, unsigned d) {
    y -= m <= 2;
    const i64 era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<i64>(doe) - 719468;
}

void civil_from_days(i64 z, i64* y, unsigned* m, unsigned* d) {
    z += 719468;
    const i64 era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = static_cast<i64>(yoe) + era * 400 + (*m <= 2);
}

i64 floor_div(i64 a, i64 b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }

// A zone's offsets: its transitions, and the rule (POSIX's TZ string, the
// file's last line) for the times after them.
struct Zone {
    struct Type { i32 off = 0; bool dst = false; std::string abbr; };
    std::vector<i64> at;
    std::vector<u8> type_of;
    std::vector<Type> types;
    // The rule: standard and daylight offsets, names, and when daylight time starts and ends.
    bool has_rule = false, rule_dst = false;
    Type std_t, dst_t;
    struct When { int m = 0, w = 0, d = 0; i32 time = 7200; } start, end;
    bool ok = false;
};

bool posix_name(std::string_view& s, std::string* out) {
    if (!s.empty() && s[0] == '<') {
        const size_t e = s.find('>');
        if (e == std::string_view::npos) return false;
        *out = std::string(s.substr(1, e - 1));
        s.remove_prefix(e + 1);
        return true;
    }
    size_t n = 0;
    while (n < s.size() && std::isalpha(static_cast<unsigned char>(s[n]))) ++n;
    if (n < 3) return false;
    *out = std::string(s.substr(0, n));
    s.remove_prefix(n);
    return true;
}

bool posix_time(std::string_view& s, i32* out) {  // [+-]hh[:mm[:ss]]
    int sign = 1;
    if (!s.empty() && (s[0] == '+' || s[0] == '-')) {
        sign = s[0] == '-' ? -1 : 1;
        s.remove_prefix(1);
    }
    i32 parts[3] = {0, 0, 0};
    for (int k = 0; k < 3; ++k) {
        if (s.empty() || !std::isdigit(static_cast<unsigned char>(s[0]))) {
            if (k == 0) return false;
            break;
        }
        i32 x = 0;
        while (!s.empty() && std::isdigit(static_cast<unsigned char>(s[0]))) {
            x = x * 10 + (s[0] - '0');
            s.remove_prefix(1);
        }
        parts[k] = x;
        if (k < 2 && !s.empty() && s[0] == ':') s.remove_prefix(1);
        else break;
    }
    *out = sign * (parts[0] * 3600 + parts[1] * 60 + parts[2]);
    return true;
}

bool posix_when(std::string_view& s, Zone::When* w) {  // Mm.w.d[/time] (the others, Jn and n, are not read)
    if (s.empty() || s[0] != 'M') return false;
    s.remove_prefix(1);
    int v[3] = {0, 0, 0};
    for (int k = 0; k < 3; ++k) {
        if (s.empty() || !std::isdigit(static_cast<unsigned char>(s[0]))) return false;
        while (!s.empty() && std::isdigit(static_cast<unsigned char>(s[0]))) {
            v[k] = v[k] * 10 + (s[0] - '0');
            s.remove_prefix(1);
        }
        if (k < 2) {
            if (s.empty() || s[0] != '.') return false;
            s.remove_prefix(1);
        }
    }
    w->m = v[0], w->w = v[1], w->d = v[2];
    if (!s.empty() && s[0] == '/') {
        s.remove_prefix(1);
        if (!posix_time(s, &w->time)) return false;
    }
    return w->m >= 1 && w->m <= 12 && w->w >= 1 && w->w <= 5 && w->d >= 0 && w->d <= 6;
}

void read_rule(std::string_view s, Zone* z) {
    i32 off = 0;
    if (!posix_name(s, &z->std_t.abbr) || !posix_time(s, &off)) return;
    z->std_t.off = -off;  // (POSIX's are west of UTC)
    z->has_rule = true;
    if (s.empty()) return;
    if (!posix_name(s, &z->dst_t.abbr)) return;
    z->dst_t.off = z->std_t.off + 3600;
    z->dst_t.dst = true;
    if (!s.empty() && s[0] != ',') {
        if (!posix_time(s, &off)) return;
        z->dst_t.off = -off;
    }
    if (s.empty() || s[0] != ',') return;
    s.remove_prefix(1);
    if (!posix_when(s, &z->start) || s.empty() || s[0] != ',') return;
    s.remove_prefix(1);
    if (!posix_when(s, &z->end)) return;
    z->rule_dst = true;
}

u32 be32(std::string_view b, size_t at) {
    return (static_cast<u32>(static_cast<u8>(b[at])) << 24) | (static_cast<u32>(static_cast<u8>(b[at + 1])) << 16) | (static_cast<u32>(static_cast<u8>(b[at + 2])) << 8) | static_cast<u8>(b[at + 3]);
}

Zone read_zone(const std::string& name) {
    Zone z;
    // (a name of the database's own: letters, digits, "/", "_", "-", "+"; no "..")
    if (name.empty() || name.find("..") != std::string::npos || name[0] == '/') return z;
    for (const char c : name)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '/' && c != '_' && c != '-' && c != '+') return z;
    std::string bytes;
    for (const char* dir : {"/usr/share/zoneinfo/", "/var/db/timezone/zoneinfo/", "/usr/lib/zoneinfo/"}) {
        if (std::FILE* f = std::fopen((std::string(dir) + name).c_str(), "rb")) {
            char buf[65536];
            size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && bytes.size() < (1u << 20)) bytes.append(buf, n);
            std::fclose(f);
            break;
        }
    }
    std::string_view b = bytes;
    if (b.size() < 44 || !b.starts_with("TZif")) return z;
    auto counts = [&](size_t at, u32 c[6]) {
        for (int k = 0; k < 6; ++k) c[k] = be32(b, at + 20 + 4 * k);
    };
    u32 c[6];
    counts(0, c);
    size_t at = 44;
    int width = 4;
    auto block = [&](u32 cc[6], int w) {
        return static_cast<size_t>(cc[3]) * w + cc[3] + cc[4] * 6u + cc[5] + cc[2] * (w + 4u) + cc[1] + cc[0];
    };
    if (b[4] >= '2') {  // (the 64-bit part after the 32-bit one)
        at += block(c, 4);
        if (at + 44 > b.size() || b.substr(at, 4) != "TZif") return z;
        counts(at, c);
        at += 44;
        width = 8;
    }
    const size_t start = at;
    if (start + block(c, width) > b.size()) return z;
    const u32 timecnt = c[3], typecnt = c[4], charcnt = c[5];
    for (u32 i = 0; i < timecnt; ++i) {
        const size_t p = at + i * static_cast<size_t>(width);
        i64 t = width == 8 ? static_cast<i64>((static_cast<u64>(be32(b, p)) << 32) | be32(b, p + 4)) : static_cast<i32>(be32(b, p));
        z.at.push_back(t);
    }
    at += timecnt * static_cast<size_t>(width);
    for (u32 i = 0; i < timecnt; ++i) z.type_of.push_back(static_cast<u8>(b[at + i]));
    at += timecnt;
    const size_t chars = at + typecnt * 6u;
    for (u32 i = 0; i < typecnt; ++i) {
        Zone::Type t;
        t.off = static_cast<i32>(be32(b, at + 6 * i));
        t.dst = b[at + 6 * i + 4] != 0;
        const u8 ai = static_cast<u8>(b[at + 6 * i + 5]);
        if (ai < charcnt) t.abbr = text_of(b.substr(chars + ai, charcnt - ai));
        z.types.push_back(std::move(t));
    }
    if (z.types.empty()) return z;
    for (const u8 t : z.type_of)
        if (t >= z.types.size()) return z;
    if (width == 8) {
        const size_t end = start + block(c, 8);
        if (end < b.size() && b[end] == '\n') {
            const size_t nl = b.find('\n', end + 1);
            if (nl != std::string_view::npos) read_rule(b.substr(end + 1, nl - end - 1), &z);
        }
    }
    z.ok = true;
    return z;
}

// When daylight time starts or ends in `year`, in UTC (the rule's time is
// the wall clock's then, in the offset before it).
i64 rule_instant(i64 year, const Zone::When& w, i32 off_before) {
    const i64 first = days_from_civil(year, static_cast<unsigned>(w.m), 1);
    const int wd = static_cast<int>(((first % 7) + 11) % 7);  // (0 Sunday: 1970-01-01 was a Thursday)
    i64 day = 1 + (w.d - wd + 7) % 7 + (w.w - 1) * 7;
    static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    const int most = kDays[w.m - 1] + (w.m == 2 && leap);
    while (day > most) day -= 7;
    return (first + day - 1) * 86400 + w.time - off_before;
}

const Zone::Type* zone_type(const Zone& z, i64 t) {
    if (!z.at.empty() && t >= z.at.front() && (t < z.at.back() || !z.has_rule)) {
        const size_t i = static_cast<size_t>(std::upper_bound(z.at.begin(), z.at.end(), t) - z.at.begin()) - 1;
        return &z.types[z.type_of[i]];
    }
    if (!z.at.empty() && t < z.at.front()) {
        for (const Zone::Type& ty : z.types)
            if (!ty.dst) return &ty;
        return &z.types[0];
    }
    if (!z.has_rule) return z.at.empty() ? &z.types[0] : &z.types[z.type_of.back()];
    if (!z.rule_dst) return &z.std_t;
    i64 y;
    unsigned m, d;
    civil_from_days(floor_div(t + z.std_t.off, 86400), &y, &m, &d);
    const i64 s = rule_instant(y, z.start, z.std_t.off), e = rule_instant(y, z.end, z.dst_t.off);
    const bool in = s < e ? (t >= s && t < e) : (t >= s || t < e);
    return in ? &z.dst_t : &z.std_t;
}

// A time zone's offset east of UTC at `t` (seconds), and its abbreviation:
// a name of the tz database's, "UTC", or an offset ("+05:30", "-0800").
bool zone_offset(const std::string& tz, i64 t, i32* off, std::string* abbr) {
    if (tz == "UTC" || tz == "GMT" || tz == "Z") {
        *off = 0, *abbr = tz == "Z" ? "UTC" : tz;
        return true;
    }
    if (!tz.empty() && (tz[0] == '+' || tz[0] == '-')) {
        std::string digits;
        for (const char c : tz.substr(1))
            if (std::isdigit(static_cast<unsigned char>(c))) digits += c;
        if (digits.size() == 4 || digits.size() == 2) {
            const i32 h = std::stoi(digits.substr(0, 2)), mi = digits.size() == 4 ? std::stoi(digits.substr(2)) : 0;
            *off = (tz[0] == '-' ? -1 : 1) * (h * 3600 + mi * 60);
            *abbr = tz;
            return true;
        }
        return false;
    }
    static std::mutex mu;
    static std::map<std::string, Zone> zones;
    std::lock_guard lock(mu);
    auto it = zones.find(tz);
    if (it == zones.end()) it = zones.emplace(tz, read_zone(tz)).first;
    if (!it->second.ok) return false;
    const Zone::Type* ty = zone_type(it->second, t);
    *off = ty->off, *abbr = ty->abbr;
    return true;
}

// ---- Datetimes and durations as MATLAB shows them ----

constexpr const char* kMonths[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
constexpr const char* kDaysOfWeek[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

// (Milliseconds a datetime may be from 1970 to be shown as a date: some
// three million years; past that it is shown as Inf, as no clock is.)
constexpr double kMostMs = 1e17;
bool dated(double ms) { return std::isfinite(ms) && std::fabs(ms) < kMostMs; }

std::string padded(i64 x, int n) {
    std::string s = std::to_string(x < 0 ? -x : x);
    while (static_cast<int>(s.size()) < n) s.insert(s.begin(), '0');
    return (x < 0 ? "-" : "") + s;
}

std::string offset_text(i32 off, bool colon) {
    const i32 a = off < 0 ? -off : off;
    return std::string(off < 0 ? "-" : "+") + padded(a / 3600, 2) + (colon ? ":" : "") + padded(a / 60 % 60, 2);
}

// The format MATLAB gives a datetime with none of its own: the date alone
// when every one of them is at midnight.
std::string default_datetime_format(const std::vector<double>& wall_ms) {
    for (const double ms : wall_ms)
        if (dated(ms) && floor_div(static_cast<i64>(std::floor(ms)), 86400000) * 86400000 != static_cast<i64>(std::floor(ms))) return "dd-MMM-uuuu HH:mm:ss";
    return "dd-MMM-uuuu";
}

std::string datetime_at(double ms, std::string_view format, std::string_view tz, i32 off, const std::string& abbr) {
    if (std::isnan(ms)) return "NaT";
    if (!dated(ms)) return ms < 0 ? "-Inf" : "Inf";
    const i64 at = static_cast<i64>(std::floor(ms));
    const double frac_ms = ms - static_cast<double>(at);
    const i64 local = at + static_cast<i64>(off) * 1000;
    const i64 days = floor_div(local, 86400000);
    const i64 in_day = local - days * 86400000;
    i64 y;
    unsigned mo, d;
    civil_from_days(days, &y, &mo, &d);
    const i64 h = in_day / 3600000, mi = in_day / 60000 % 60, s = in_day / 1000 % 60, milli = in_day % 1000;
    const int wd = static_cast<int>(((days % 7) + 11) % 7);
    std::string out;
    for (size_t i = 0; i < format.size();) {
        const char c = format[i];
        if (c == '\'') {  // ('text' as it is; '' a quote)
            size_t j = i + 1;
            if (j < format.size() && format[j] == '\'') {
                out += '\'';
                i += 2;
                continue;
            }
            while (j < format.size()) {
                if (format[j] == '\'') {
                    if (j + 1 < format.size() && format[j + 1] == '\'') {
                        out += '\'';
                        j += 2;
                        continue;
                    }
                    break;
                }
                out += format[j++];
            }
            i = j + 1;
            continue;
        }
        if (!std::isalpha(static_cast<unsigned char>(c))) {
            out += c;
            ++i;
            continue;
        }
        int n = 0;
        while (i + n < format.size() && format[i + n] == c) ++n;
        i += n;
        switch (c) {
            case 'y': case 'u': out += n == 2 ? padded(((y % 100) + 100) % 100, 2) : padded(y, n); break;
            case 'Q': out += n >= 3 ? "Q" + std::to_string((mo - 1) / 3 + 1) : std::to_string((mo - 1) / 3 + 1); break;
            case 'M': case 'L': out += n >= 4 ? std::string(kMonths[mo - 1]) : n == 3 ? std::string(kMonths[mo - 1]).substr(0, 3) : padded(mo, n); break;
            case 'd': out += padded(d, n); break;
            case 'D': out += padded(days - days_from_civil(y, 1, 1) + 1, n); break;
            case 'E': case 'e': out += n >= 4 ? std::string(kDaysOfWeek[wd]) : c == 'e' && n <= 2 ? padded(wd + 1, n) : std::string(kDaysOfWeek[wd]).substr(0, 3); break;
            case 'H': out += padded(h, n); break;
            case 'h': out += padded(h % 12 == 0 ? 12 : h % 12, n); break;
            case 'k': out += padded(h == 0 ? 24 : h, n); break;
            case 'K': out += padded(h % 12, n); break;
            case 'm': out += padded(mi, n); break;
            case 's': out += padded(s, n); break;
            case 'S': {  // (the second's fraction to n digits, cut, not rounded)
                char buf[32];
                std::snprintf(buf, sizeof buf, "%09.0f", (static_cast<double>(milli) + frac_ms) * 1e6);
                std::string f = buf;
                if (n <= 9) f.resize(static_cast<size_t>(n));
                else f.append(static_cast<size_t>(n - 9), '0');
                out += f;
                break;
            }
            case 'a': out += h < 12 ? "AM" : "PM"; break;
            case 'z': out += tz.empty() ? std::string() : n >= 4 ? std::string(tz) : abbr; break;
            case 'Z': out += tz.empty() ? std::string() : n >= 4 ? "GMT" + offset_text(off, true) : offset_text(off, false); break;
            case 'x': case 'X': out += tz.empty() ? std::string() : c == 'X' && off == 0 ? "Z" : n == 1 ? offset_text(off, false).substr(0, 3) : offset_text(off, n >= 3); break;
            default: out.append(static_cast<size_t>(n), c); break;
        }
    }
    return out;
}

}  // namespace

std::string mat_datetime_text(double ms, std::string_view format, std::string_view tz) {
    i32 off = 0;
    std::string abbr;
    if (!tz.empty() && dated(ms) && !zone_offset(std::string(tz), floor_div(static_cast<i64>(std::floor(ms)), 1000), &off, &abbr)) abbr = std::string(tz);
    const std::string fallback = default_datetime_format({ms + off * 1000.0});
    return datetime_at(ms, format.empty() ? std::string_view(fallback) : format, tz, off, abbr);
}

std::string mat_duration_text(double ms, std::string_view format) {
    if (std::isnan(ms)) return "NaN";
    if (std::isinf(ms)) return ms < 0 ? "-Inf" : "Inf";
    if (format.size() == 1) {  // (a number of units: "1.5 hr")
        double x = ms / 1000;
        const char* unit = "sec";
        switch (format[0]) {
            case 'y': x /= 365.2425 * 86400, unit = std::fabs(x) == 1 ? "yr" : "yrs"; break;
            case 'd': x /= 86400, unit = std::fabs(x) == 1 ? "day" : "days"; break;
            case 'h': x /= 3600, unit = "hr"; break;
            case 'm': x /= 60, unit = "min"; break;
            default: break;
        }
        char buf[48];
        std::snprintf(buf, sizeof buf, "%.5g %s", x, unit);
        return buf;
    }
    // Digits: dd:hh:mm:ss, hh:mm:ss, mm:ss, hh:mm, with .S... after.
    const bool neg = ms < 0;
    double a = std::fabs(ms);
    const size_t dot = format.find('.');
    const int frac = dot == std::string_view::npos ? 0 : static_cast<int>(std::min<size_t>(format.size() - dot - 1, 9));  // (MATLAB's most)
    const std::string_view head = format.substr(0, dot);
    // (rounded to what is shown: the last field's unit, or the fraction's, of
    // which there are `per` in a second)
    u64 per = 1;
    for (int i = 0; i < frac; ++i) per *= 10;
    a = frac > 3 ? a * static_cast<double>(per / 1000) : a / (1000.0 / static_cast<double>(per));
    if (!frac && head.ends_with("mm")) a = std::round(a / 60) * 60;
    const u64 units = whole(std::round(a));
    std::string out = neg ? "-" : "";
    const u64 secs = units / per;
    if (head == "dd:hh:mm:ss") out += padded(static_cast<i64>(secs / 86400), 2) + ":" + padded(static_cast<i64>(secs / 3600 % 24), 2) + ":" + padded(static_cast<i64>(secs / 60 % 60), 2) + ":" + padded(static_cast<i64>(secs % 60), 2);
    else if (head == "mm:ss") out += padded(static_cast<i64>(secs / 60), 2) + ":" + padded(static_cast<i64>(secs % 60), 2);
    else if (head == "hh:mm") out += padded(static_cast<i64>(secs / 3600), 2) + ":" + padded(static_cast<i64>(secs / 60 % 60), 2);
    else out += padded(static_cast<i64>(secs / 3600), 2) + ":" + padded(static_cast<i64>(secs / 60 % 60), 2) + ":" + padded(static_cast<i64>(secs % 60), 2);
    if (frac) out += "." + padded(static_cast<i64>(units % per), frac);
    return out;
}

namespace {

// ---- MATLAB's newer objects (MCOS), from the file's subsystem ----
//
// Each object variable is a reference (0xDD000000, its dims, its objects'
// numbers, its class's) into the subsystem: an unnamed uint8 variable last
// in the file, itself a MAT-file's data, holding a FileWrapper__ object
// whose cell's first item says each object's class and properties (where
// each property's value is, by its place in that cell) and whose last
// holds each class's defaults.
struct Mcos {
    std::vector<std::string> names;
    std::vector<u32> class_names;  // each class's name's number (1 the first)
    struct Obj { u32 cls = 0, t1 = 0, t2 = 0; };
    std::vector<Obj> objects;
    struct Prop { u32 name = 0, flag = 0, value = 0; };
    std::vector<std::vector<Prop>> type1, type2;
    const std::vector<MatValue>* cells = nullptr;
    std::vector<const MatValue*> defaults;  // each class's: a struct of its properties, or none

    std::string name(u32 i) const { return i >= 1 && i <= names.size() ? names[i - 1] : std::string(); }

    bool read(const MatValue& blob) {
        std::string b;
        for (const double x : blob.re) b += static_cast<char>(static_cast<u8>(whole(x, 255)));
        auto u = [&](size_t at) {
            u32 v = 0;
            if (at + 4 <= b.size()) std::memcpy(&v, b.data() + at, 4);
            return v;
        };
        if (b.size() < 40) return false;
        const u32 n = u(4);
        u32 offs[8];
        for (int k = 0; k < 8; ++k) offs[k] = u(8 + 4 * static_cast<size_t>(k));
        for (int k = 0; k < 8; ++k)
            if (offs[k] > b.size() || (k && offs[k] < offs[k - 1]) || offs[0] < 40) return false;
        for (size_t at = 40; at < offs[0] && names.size() < n;) {
            const size_t nul = b.find('\0', at);
            const size_t end = nul == std::string::npos || nul > offs[0] ? offs[0] : nul;
            names.push_back(b.substr(at, end - at));
            at = end + 1;
        }
        for (size_t at = offs[0]; at + 16 <= offs[1]; at += 16) class_names.push_back(u(at + 4));
        for (size_t at = offs[2]; at + 24 <= offs[3]; at += 24) objects.push_back({u(at), u(at + 12), u(at + 16)});
        auto blocks = [&](size_t a, size_t z, std::vector<std::vector<Prop>>* out) {
            for (size_t at = a + 8; at + 4 <= z;) {
                const u32 k = u(at);
                if (k > 4096 || at + 4 + 12ull * k > z) return;
                std::vector<Prop> props;
                for (u32 i = 0; i < k; ++i) props.push_back({u(at + 4 + 12 * i), u(at + 8 + 12 * i), u(at + 12 + 12 * i)});
                at += 4 + 12ull * k;
                at += (8 - (at - a) % 8) % 8;
                out->push_back(std::move(props));
            }
        };
        blocks(offs[1], offs[2], &type1);
        blocks(offs[3], offs[4], &type2);
        return !objects.empty();
    }
};

bool is_reference(const MatValue& v) { return v.cls == mxUINT32 && v.re.size() >= 5 && v.re[0] == 0xDD000000; }

// A uint32 reference (a table's columns hold them so) as the object it names.
void as_object(MatValue& v, const std::string& class_name) {
    const u64 nd = whole(v.re[1], v.re.size() - 2);
    std::vector<u32> ids;
    for (size_t i = 2 + nd; i < v.re.size(); ++i) ids.push_back(static_cast<u32>(whole(v.re[i], 0xFFFFFFFF)));
    v.dims.clear();
    for (u64 i = 0; i < nd; ++i) v.dims.push_back(whole(v.re[2 + i]));
    v.re.clear();
    v.cls = mxOPAQUE;
    v.class_name = class_name;
    v.object = std::move(ids);
}

std::string chars_of(const MatValue& v) {
    if (v.cls != mxCHAR) return {};
    return char_row(v, 0);
}

// The objects made what they hold so far. Handle objects refer to each
// other, back and forth (a list's nodes, a tree's parents): each is shown
// whole where it is first met, one inside itself as the name it was first
// met by, and one met again somewhere else whole too while there is room.
struct Met {
    std::vector<std::string> first;  // by object: where it was first met ("list.head"; empty: not yet)
    std::vector<u8> open;            // by object: being shown now, around this one
    std::string at;                  // the name of what is being made
    std::vector<u32>* left_out = nullptr;  // the subsystem's cells read that have an array left out
    u64 room = u64{4} << 20;         // values that objects met again may still take
};

// About how many values it holds (counted no further than `most`).
u64 size_of(const MatValue& v, u64 most) {
    u64 n = 16 + v.re.size() + v.im.size() + v.ints.size();
    for (size_t i = 0; i < v.kids.size() && n < most; ++i) n += size_of(v.kids[i], most - n);
    return n;
}

bool has_left_out(const MatValue& v) { return v.left_out || std::ranges::any_of(v.kids, has_left_out); }

void decode(const Mcos& m, MatValue& v, int depth, Met& met);

void decode_all(const Mcos& m, MatValue& v, int depth, Met& met) {
    if (depth > kMostDepth) return;
    const size_t was = met.at.size();
    if (!v.name.empty()) met.at += (was && v.name[0] != '{' && v.name[0] != '(' ? "." : "") + v.name;
    if (v.cls == mxOPAQUE && !v.object.empty()) decode(m, v, depth, met);  // (what it holds too)
    else
        for (MatValue& k : v.kids) decode_all(m, k, depth + 1, met);
    met.at.resize(was);
}

void decode(const Mcos& m, MatValue& v, int depth, Met& met) {
    if (v.object.size() < 2) return;
    if (v.object.size() > 2) {
        v.note = "an array of " + std::to_string(v.object.size() - 1) + " " + v.class_name + " objects (not read)";
        return;
    }
    const u32 oid = v.object[0];
    if (oid >= m.objects.size()) return;
    const Mcos::Obj& o = m.objects[oid];
    if (v.class_name.empty() && o.cls < m.class_names.size()) v.class_name = m.name(m.class_names[o.cls]);
    const bool again = !met.first[oid].empty();
    if (met.open[oid] || (again && !met.room)) return void(v.note = "the same " + v.class_name + " object as " + met.first[oid]);
    if (!again) met.first[oid] = met.at.empty() ? "one above" : met.at;
    // Its properties: the class's defaults, then its own.
    std::vector<std::pair<std::string, MatValue>> props;
    auto set = [&](const std::string& name, MatValue val) {
        val.name = name;
        if (again) met.room -= std::min(met.room, size_of(val, met.room));
        for (auto& p : props)
            if (p.first == name) return void(p.second = std::move(val));
        props.emplace_back(name, std::move(val));
    };
    if (again) met.room -= std::min<u64>(met.room, 16);
    if (o.cls < m.defaults.size() && m.defaults[o.cls]) {
        const MatValue& d = *m.defaults[o.cls];
        for (size_t f = 0; f < d.fields.size() && f < d.kids.size(); ++f) set(d.fields[f], d.kids[f]);
    }
    const std::vector<Mcos::Prop>* block = o.t1 && o.t1 <= m.type1.size() ? &m.type1[o.t1 - 1] : o.t2 && o.t2 <= m.type2.size() ? &m.type2[o.t2 - 1] : nullptr;
    if (block)
        for (const Mcos::Prop& p : *block) {
            MatValue val;
            if (p.flag == 1 && m.cells && p.value + 2 < m.cells->size()) {
                val = (*m.cells)[p.value + 2];
                if (met.left_out && has_left_out(val) && !std::ranges::contains(*met.left_out, p.value + 2)) met.left_out->push_back(p.value + 2);
            } else if (p.flag == 0) {  // (a name: its text)
                const std::string s = m.name(p.value);
                val.cls = mxCHAR, val.dims = {1, s.size()};
                for (const char c : s) val.re.push_back(static_cast<unsigned char>(c));
            } else {
                val.cls = mxDOUBLE, val.dims = {1, 1}, val.re = {static_cast<double>(p.value)};
            }
            set(m.name(p.name), std::move(val));
        }
    auto prop = [&](std::string_view name) -> MatValue* {
        for (auto& p : props)
            if (p.first == name) return &p.second;
        return nullptr;
    };
    const std::string& cls = v.class_name;
    met.open[oid] = 1;
    struct Shut {
        u8& open;
        ~Shut() { open = 0; }
    } shut{met.open[oid]};
    v.object.clear();
    v.note.clear();
    v.texts.clear();
    v.kids.clear();
    v.fields.clear();
    if (cls == "string") {
        const MatValue* any = prop("any");
        if (!any || any->ints.size() < 2) return void(v.note = "a string damaged");
        const std::vector<i64>& a = any->ints;
        const u64 nd = static_cast<u64>(a[1]);
        if (nd < 2 || nd > a.size() - 2) return void(v.note = "a string damaged");
        v.dims.clear();
        for (u64 i = 0; i < nd; ++i) v.dims.push_back(static_cast<u64>(std::max<i64>(0, a[2 + i])));
        const u64 n = v.count();
        if (n > a.size() - 2 - nd) return void(v.note = "a string damaged");
        u64 unit = 0;  // (the UTF-16 units, four to a uint64, after the lengths)
        const size_t base = 2 + nd + n;
        for (u64 i = 0; i < n; ++i) {
            const u64 len = static_cast<u64>(a[2 + nd + i]);
            if (len == ~0ull) {
                v.texts.push_back("<missing>");
                continue;
            }
            std::string s;
            u32 high = 0;
            for (u64 k = 0; k < len; ++k, ++unit) {
                const size_t w = base + unit / 4;
                if (w >= a.size()) break;
                const u32 c = static_cast<u32>((static_cast<u64>(a[w]) >> (16 * (unit % 4))) & 0xFFFF);
                if (c >= 0xD800 && c < 0xDC00) {
                    high = c;
                    continue;
                }
                if (c >= 0xDC00 && c < 0xE000 && high) append_utf8(&s, 0x10000 + ((high - 0xD800) << 10) + (c - 0xDC00));
                else append_utf8(&s, c);
                high = 0;
            }
            v.texts.push_back("\"" + s + "\"");
        }
        return;
    }
    if (cls == "datetime") {
        const MatValue* data = prop("data");
        if (!data) return void(v.note = "a datetime damaged");
        const MatValue* fmt = prop("fmt");
        const MatValue* tz = prop("tz");
        const std::string format = fmt ? chars_of(*fmt) : std::string(), zone = tz ? chars_of(*tz) : std::string();
        v.dims = data->dims;
        const u64 n = std::min<u64>(data->count(), data->re.size());
        std::vector<double> ms(n), wall(n);
        for (u64 i = 0; i < n; ++i) {
            ms[i] = data->re[i] + (i < data->im.size() ? data->im[i] : 0.0);
            i32 off = 0;
            std::string abbr;
            if (!zone.empty() && dated(ms[i])) zone_offset(zone, floor_div(static_cast<i64>(std::floor(ms[i])), 1000), &off, &abbr);
            wall[i] = ms[i] + off * 1000.0;
        }
        const std::string use = format.empty() ? default_datetime_format(wall) : format;
        for (u64 i = 0; i < n; ++i) v.texts.push_back(mat_datetime_text(ms[i], use, zone));
        return;
    }
    if (cls == "duration") {
        const MatValue* millis = prop("millis");
        if (!millis) return void(v.note = "a duration damaged");
        const MatValue* fmt = prop("fmt");
        const std::string format = fmt ? chars_of(*fmt) : std::string("hh:mm:ss");
        v.dims = millis->dims;
        for (u64 i = 0; i < millis->count() && i < millis->re.size(); ++i) v.texts.push_back(mat_duration_text(millis->re[i], format.empty() ? "hh:mm:ss" : format));
        return;
    }
    if (cls == "categorical") {
        const MatValue* names = prop("categoryNames");
        const MatValue* codes = prop("codes");
        if (!names || !codes) return void(v.note = "a categorical damaged");
        v.dims = codes->dims;
        for (u64 i = 0; i < codes->count() && i < codes->re.size(); ++i) {
            const u64 c = whole(codes->re[i]);
            v.texts.push_back(c == 0 || c > names->kids.size() ? "<undefined>" : chars_of(names->kids[c - 1]));
        }
        return;
    }
    if (cls == "table" && prop("data") && prop("varnames")) {
        MatValue* data = prop("data");
        const MatValue* varnames = prop("varnames");
        const MatValue* rownames = prop("rownames");
        const MatValue* nrows = prop("nrows");
        const u64 rows = nrows && !nrows->re.empty() ? whole(nrows->re[0]) : 0;
        v.dims = {rows, data->kids.size()};
        for (size_t c = 0; c < data->kids.size(); ++c) {
            MatValue col = std::move(data->kids[c]);
            col.name = c < varnames->kids.size() ? chars_of(varnames->kids[c]) : "Var" + std::to_string(c + 1);
            v.fields.push_back(col.name);
            if (is_reference(col)) as_object(col, {});
            decode_all(m, col, depth + 1, met);
            v.kids.push_back(std::move(col));
        }
        if (rownames)
            for (const MatValue& r : rownames->kids) v.texts.push_back(chars_of(r));
        return;
    }
    // Another class's: its properties, as a struct's fields.
    v.cls = mxOBJECT;
    v.dims = {1, 1};
    for (auto& [name, val] : props) {
        if (is_reference(val)) as_object(val, {});
        decode_all(m, val, depth + 1, met);
        v.fields.push_back(name);
        v.kids.push_back(std::move(val));
    }
}

// Every object in the variables made what it holds, from the subsystem's cells.
void read_objects(MatFile* out, const std::vector<MatValue>& cells, std::vector<u32>* left_out = nullptr) {
    Mcos m;
    if (cells.empty() || !m.read(cells[0])) return;
    m.cells = &cells;
    const MatValue& defaults = cells.back();
    for (const MatValue& d : defaults.kids) m.defaults.push_back(d.cls == mxSTRUCT && d.count() == 1 ? &d : nullptr);
    Met met;
    met.first.resize(m.objects.size());
    met.open.resize(m.objects.size());
    met.left_out = left_out;
    for (MatValue& v : out->vars) decode_all(m, v, 0, met);
}

// The file's subsystem read, and every object in its variables made what it holds.
void read_objects(MatFile* out, bool swap, u64 most) {
    auto sub = std::find_if(out->vars.begin(), out->vars.end(), [](const MatValue& v) { return v.name.empty() && v.cls == mxUINT8; });
    bool any = false;
    for (const MatValue& v : out->vars) any = any || (v.cls == mxOPAQUE && !v.object.empty()) || !v.kids.empty();
    if (sub == out->vars.end()) return;
    std::string bytes;
    for (const double x : sub->re) bytes += static_cast<char>(static_cast<u8>(whole(x, 255)));
    out->vars.erase(sub);
    if (!any || bytes.size() < 16) return;
    // (its data as a MAT-file's after its header: 8 bytes, the last two "IM" or "MI")
    u64 left = most;
    Reader r{bytes, swap, &left};
    Element e;
    std::string why;
    MatValue wrap;
    if (!element(r, 8, &e, &why) || !value(r, e, &wrap, 0, most, &why)) return;
    const MatValue* fw = nullptr;
    for (size_t f = 0; f < wrap.fields.size() && f < wrap.kids.size(); ++f)
        if (wrap.fields[f] == "MCOS") fw = &wrap.kids[f];
    if (fw && !fw->kids.empty() && fw->kids[0].cls == mxCELL) read_objects(out, fw->kids[0].kids);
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
    u64 left = most;  // (what the whole file may take once read)
    Reader r{bytes, false, &left};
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
    read_objects(out, r.swap, most);
    return true;
}

bool mat_read_objects(std::string_view elements, MatFile* out, std::vector<u32>* left_out, std::string* why, u64 most) {
    out->vars.clear();
    u64 left = most;
    const Reader r{elements, __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__, &left, true};
    Element e;
    MatValue cells;
    if (!element(r, 0, &e, why)) return false;
    std::string none;  // (the subsystem damaged: each object says that its values could not be read)
    if (!value(r, e, &cells, 0, most, &none)) cells.kids.clear();
    for (size_t at = e.next; at + 8 <= elements.size(); at = e.next) {
        MatValue v;
        if (!element(r, at, &e, why) || !value(r, e, &v, 0, most, why)) return false;
        out->vars.push_back(std::move(v));
    }
    read_objects(out, cells.kids, left_out);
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
    if (texty(v) && n >= 1 && v.dims.size() == 2 && (v.dims[0] == 1 || v.dims[1] == 1) && n <= 10) {
        std::string s = n > 1 ? "[" : "";
        for (u64 i = 0; i < n; ++i) s += (i ? (v.dims[0] == 1 ? " " : "; ") : "") + mat_cell_text(v, i);
        if (n > 1) s += "]";
        if (width_of_text(s) <= 60) return s;
    }
    if (is_table(v)) {
        std::string s = "variables: ";
        for (size_t f = 0; f < v.fields.size(); ++f) {
            if (s.size() > 60) return s + ", \xE2\x80\xA6";
            s += (f ? ", " : "") + v.fields[f];
        }
        return s;
    }
    if (v.cls == mxCHAR && v.dims.size() == 2 && v.dims[0] <= 1) {
        std::string s = char_row(v, 0);
        if (width_of_text(s) > 60) s = std::string(utf8_head(s, 60)) + "\xE2\x80\xA6";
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

std::string mat_cell_text(const MatValue& v, u64 i) {
    if (texty(v)) return i < v.texts.size() ? v.texts[i] : std::string();
    if (is_table(v)) return mat_size(v) + " table";
    if (v.cls == mxCELL) return i < v.kids.size() ? "{" + mat_glance(v.kids[i]) + "}" : std::string();
    if (v.cls == mxCHAR) return element_text(v, i);
    if (numeric(v)) return element_text(v, i);
    return mat_glance(v);
}

std::unique_ptr<TableSource> mat_table(std::shared_ptr<const MatFile> file) {
    std::vector<const MatValue*> items;
    for (const MatValue& v : file->vars) items.push_back(&v);
    return std::make_unique<MatList>(std::move(file), std::move(items));
}

std::unique_ptr<TableSource> mat_value_table(const std::shared_ptr<const MatFile>& file, size_t var) {
    const MatValue& v = file->vars[var];
    auto t = open_value(file, v, true);
    return t && !t->columns().empty() ? std::move(t) : nullptr;
}

}  // namespace blit
