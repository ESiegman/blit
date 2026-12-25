// The model of a file of arrays (arraystore.hpp): the formats' table, the
// tree's order.
#include "arraystore.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <set>

#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

// ---------------------------------------------------------------- the model

std::string ArrayStorage::filters_text() const {
    std::string s;
    for (const ArrayFilter& f : filters) s += (s.empty() ? "" : ", ") + f.text();
    return s.empty() ? "none" : s;
}

const std::string* ArrayNode::attr(std::string_view n) const {
    for (const auto& [k, v] : attrs)
        if (k == n) return &v;
    return nullptr;
}

u64 array_product(const std::vector<u64>& shape, u64 size) {
    u64 n = size;
    if (std::ranges::find(shape, 0ull) != shape.end()) return 0;
    for (const u64 d : shape)
        if (__builtin_mul_overflow(n, d, &n)) return ~0ull;
    return n;
}

u64 ArrayNode::cells() const { return array_product(shape); }
u64 ArrayBox::cells() const { return array_product(count); }

std::string ArrayNode::shape_text() const {
    std::string s = "(";
    for (size_t i = 0; i < shape.size(); ++i) s += (i ? ", " : "") + std::to_string(shape[i]);
    return s + (shape.size() == 1 ? ",)" : ")");
}

std::string ArrayNode::dims_text() const {
    if (std::ranges::all_of(dims, [](const std::string& d) { return d.empty(); })) return {};
    std::string s;
    for (size_t i = 0; i < dims.size(); ++i) s += (i ? ", " : "") + (dims[i].empty() ? std::string("-") : dims[i]) + (i < grows.size() && grows[i] ? " (grows)" : "");
    return s;
}

std::string ArrayNode::axis(size_t k) const { return k < dims.size() && !dims[k].empty() ? dims[k] : "axis " + std::to_string(k); }

std::string ArrayNode::name() const { return path == "/" ? path : path.substr(path.find_last_of('/') + 1); }

std::string ArrayCells::cell(u64 i, u32 field) const {
    if (type.kind == 'T' || !text.empty()) {
        const u64 at = i * std::max<u64>(1, type.fields.size()) + field;
        return at < text.size() ? text[at] : std::string();
    }
    if (!type.size || (i + 1) * type.size > bytes.size()) return {};
    const char* p = bytes.data() + i * type.size;
    if (type.kind != 'V') return array_value_text(type, p);
    if (field >= type.fields.size()) return {};
    return array_value_text(type.fields[field].type, p + type.fields[field].at);
}

bool ArrayCells::number(u64 i, double* out) const {
    return text.empty() && type.size && (i + 1) * type.size <= bytes.size() && array_value_number(type, bytes.data() + i * type.size, out);
}

void ArrayStore::nodes_done() {
    std::set<std::string> there;
    for (const ArrayNode& n : nodes_) there.insert(n.path);
    auto group = [&](const std::string& path) {
        if (!there.insert(path).second) return;
        ArrayNode g;
        g.kind = ArrayNode::kGroup;
        g.path = path;
        nodes_.push_back(std::move(g));
    };
    group("/");
    for (size_t i = 0, n = nodes_.size(); i < n; ++i) {
        const std::string path = nodes_[i].path;
        for (size_t at = path.find('/', 1); at != std::string::npos; at = path.find('/', at + 1)) group(path.substr(0, at));
    }
    // (Parents first, then by name, a part at a time: "/a/b" before "/a-b".)
    std::ranges::stable_sort(nodes_, [](const ArrayNode& a, const ArrayNode& b) {
        return std::ranges::lexicographical_compare(a.path == "/" ? std::string_view() : std::string_view(a.path), b.path == "/" ? std::string_view() : std::string_view(b.path),
                                                    [](char x, char y) { return (x == '/' ? 0 : static_cast<u8>(x)) < (y == '/' ? 0 : static_cast<u8>(y)); });
    });
    for (ArrayNode& n : nodes_) {
        if (n.kind != ArrayNode::kArray || !n.type.number()) continue;
        auto number = [&](std::string_view name, double* out) {
            const std::string* s = n.attr(name);
            if (!s || s->empty()) return false;
            char* end = nullptr;
            const double v = std::strtod(s->c_str(), &end);
            if (*end) return false;
            *out = v;
            return true;
        };
        double v = 0;
        if (number("scale_factor", &v)) n.scale = v, n.packed = true;
        if (number("add_offset", &v)) n.offset = v, n.packed = true;
        // (Zarr keeps _FillValue as the array's own fill value: it stands
        // for none only where the array is packed, as xarray writes one.)
        if (number("_FillValue", &v) || number("missing_value", &v)) n.missing = v;
        else if (n.packed && !n.fill.empty() && n.fill != "0") {
            char* end = nullptr;
            v = std::strtod(n.fill.c_str(), &end);
            if (!*end) n.missing = v;
        }
        if (n.missing && n.type.kind == 'f' && n.type.size == 4) n.missing = static_cast<float>(*n.missing);
    }
}

// ---------------------------------------------------------------- boxes

std::vector<i64> array_steps(const std::vector<u64>& shape, size_t size) {
    std::vector<i64> s(shape.size());
    i64 by = static_cast<i64>(size);
    for (size_t k = shape.size(); k-- > 0;) s[k] = by, by *= static_cast<i64>(shape[k]);
    return s;
}

void array_copy(const char* from, const std::vector<i64>& fs, char* to, const std::vector<i64>& ts, const std::vector<u64>& count, size_t size) {
    // (The axes at the end that both keep one after another go as one piece.)
    size_t nd = count.size(), run = size;
    while (nd && fs[nd - 1] == static_cast<i64>(run) && ts[nd - 1] == static_cast<i64>(run)) run *= count[--nd];
    if (!run || std::ranges::find(count, 0ull) != count.end()) return;
    if (!nd) return void(std::memcpy(to, from, run));
    std::vector<u64> i(nd, 0);
    const size_t last = nd - 1;
    for (;;) {
        for (u64 k = 0; k < count[last]; ++k) std::memcpy(to + static_cast<i64>(k) * ts[last], from + static_cast<i64>(k) * fs[last], run);
        size_t d = last;
        while (d > 0) {
            --d;
            from += fs[d], to += ts[d];
            if (++i[d] < count[d]) break;
            from -= fs[d] * static_cast<i64>(count[d]), to -= ts[d] * static_cast<i64>(count[d]);
            i[d] = 0;
            if (d == 0) return;
        }
        if (last == 0) return;
    }
}

bool array_file_size(const std::string& path, u64* size) {
    if (is_remote(path)) {
        std::string there;
        const std::shared_ptr<Remote> r = remote_for(path, &there, 30000);
        RemoteStat st;
        if (!r || !r->stat(there, &st) || st.kind != 1) return false;
        *size = st.size;
        return true;
    }
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
    *size = static_cast<u64>(st.st_size);
    return true;
}

// ---------------------------------------------------------------- the formats

const std::vector<ArrayFormat>& array_formats() {
    static const std::vector<ArrayFormat> kFormats = {
        {"netCDF", [](std::string_view h, bool folder) { return !folder && h.size() >= 4 && h.starts_with("CDF") && (h[3] == 1 || h[3] == 2 || h[3] == 5); }, netcdf_open, {}},
        {"HDF5",
         [](std::string_view h, bool folder) {  // (its first bytes, or after a block of the user's own of 512 bytes, 1024, 2048)
             constexpr std::string_view kSign("\x89HDF\r\n\x1a\n", 8);
             if (folder) return false;
             for (size_t at = 0; at < h.size(); at = at ? at * 2 : 512)
                 if (h.substr(at).starts_with(kSign)) return true;
             return false;
         },
         hdf_open, {}},
        {"Zarr", [](std::string_view h, bool folder) { return folder || h.starts_with("PK\x03\x04"); }, zarr_open, {"zarr.json", ".zgroup", ".zarray"}},
    };
    return kFormats;
}

const ArrayFormat* array_format_of(std::string_view head, bool folder) {
    for (const ArrayFormat& f : array_formats())
        if (f.is(head, folder)) return &f;
    return nullptr;
}

std::shared_ptr<ArrayStore> array_store_open(const ArrayAsk& ask, std::stop_token stop, std::string* why) {
    std::string head;
    const bool folder = fs_kind(ask.path) == 2;
    if (!folder && !fs_read_range(ask.path, 0, kArrayHead, kArrayHead, &head, why, stop)) return nullptr;
    if (const ArrayFormat* f = array_format_of(head, folder)) {
        std::shared_ptr<ArrayStore> s = f->open(ask, stop, why);
        if (s) why->clear();
        return s;
    }
    std::string names;
    for (const ArrayFormat& f : array_formats()) names += (names.empty() ? "" : &f == &array_formats().back() ? " or " : ", ") + std::string(f.name);
    return *why = "not a file of arrays: its first bytes are not those of " + names, nullptr;
}

}  // namespace blit
