#include "datafile.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "archive.hpp"
#include "engine.hpp"
#include "missing.hpp"
#include "sql.hpp"

namespace blit {

namespace {

std::string lower_ext(std::string_view path) {
    const size_t slash = path.find_last_of('/');
    const std::string_view base = slash == std::string_view::npos ? path : path.substr(slash + 1);
    const size_t dot = base.find_last_of('.');
    if (dot == std::string_view::npos || dot == 0) return {};
    std::string e(base.substr(dot + 1));
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

template <class T>
T read_as(const char* p, bool swap) {
    T v;
    std::memcpy(&v, p, sizeof v);
    if (swap) {
        auto* b = reinterpret_cast<unsigned char*>(&v);
        std::reverse(b, b + sizeof v);
    }
    return v;
}

std::string number_text(double v) {
    if (std::isnan(v)) return "nan";
    if (std::isinf(v)) return v > 0 ? "inf" : "-inf";
    char b[40];
    std::snprintf(b, sizeof b, "%.9g", v);
    return b;
}

// A half-precision float's value.
float half_value(u16 h) {
    const u32 sign = (h >> 15) & 1, exp = (h >> 10) & 0x1f, man = h & 0x3ff;
    float v;
    if (exp == 0) v = std::ldexp(static_cast<float>(man), -24);
    else if (exp == 31) v = man ? NAN : INFINITY;
    else v = std::ldexp(static_cast<float>(man | 0x400), static_cast<int>(exp) - 25);
    return sign ? -v : v;
}

std::string sql_text(std::string_view s) {
    std::string q = "'";
    for (const char c : s) q += c == '\'' ? std::string("''") : std::string(1, c);
    return q + "'";
}

}  // namespace

// ---------------------------------------------------------------- .npy

u64 NpyHeader::count() const {
    u64 n = 1;
    for (const u64 d : shape) n *= d;
    return n;
}

std::string NpyHeader::shape_text() const {
    std::string s = "(";
    for (size_t i = 0; i < shape.size(); ++i) s += (i ? ", " : "") + std::to_string(shape[i]);
    return s + (shape.size() == 1 ? ",)" : ")");
}

bool npy_header(std::string_view b, NpyHeader* out, std::string* why, bool whole) {
    if (b.size() < 10 || std::memcmp(b.data(), "\x93NUMPY", 6) != 0) return *why = "not a NumPy array (.npy)", false;
    const int major = static_cast<u8>(b[6]);
    size_t hlen = 0, at = 0;
    if (major == 1) hlen = static_cast<u8>(b[8]) | static_cast<size_t>(static_cast<u8>(b[9])) << 8, at = 10;
    else if (b.size() >= 12) hlen = static_cast<u8>(b[8]) | static_cast<size_t>(static_cast<u8>(b[9])) << 8 | static_cast<size_t>(static_cast<u8>(b[10])) << 16 | static_cast<size_t>(static_cast<u8>(b[11])) << 24, at = 12;
    if (!at || at + hlen > b.size()) return *why = "the .npy's header is cut short", false;
    const std::string header(b.substr(at, hlen));
    // {'descr': '<f4', 'fortran_order': False, 'shape': (480, 640, 3), }
    auto value_of = [&](const char* key) -> std::string {
        const size_t k = header.find(key);
        if (k == std::string::npos) return {};
        size_t s = header.find(':', k);
        if (s == std::string::npos) return {};
        ++s;
        while (s < header.size() && header[s] == ' ') ++s;
        if (s >= header.size()) return {};
        if (header[s] == '\'') return header.substr(s + 1, header.find('\'', s + 1) - s - 1);
        if (header[s] == '(') return header.substr(s + 1, header.find(')', s) - s - 1);
        if (header[s] == '[') return "[";  // (a structured type: a list of fields)
        return header.substr(s, header.find_first_of(",}", s) - s);
    };
    NpyHeader h;
    h.descr = value_of("'descr'");
    if (h.descr == "[") return *why = "an array of named fields (a structured type), which is not read", false;
    h.fortran = value_of("'fortran_order'").starts_with("True");
    const std::string shape = value_of("'shape'");
    for (size_t s = 0; s < shape.size();) {
        while (s < shape.size() && (shape[s] == ' ' || shape[s] == ',')) ++s;
        if (s >= shape.size()) break;
        h.shape.push_back(std::strtoull(shape.c_str() + s, nullptr, 10));
        while (s < shape.size() && shape[s] != ',') ++s;
    }
    if (h.descr.size() < 2) return *why = "the .npy's header names no type", false;
    const char order = h.descr[0];
    h.kind = h.descr[1];
    h.size = static_cast<u32>(std::atoi(h.descr.c_str() + 2));
    const bool little = std::endian::native == std::endian::little;
    h.swap = (order == '>' && little) || (order == '<' && !little);
    if (h.kind == 'U') h.size *= 4;  // (UCS-4: a character's four bytes)
    switch (h.kind) {
        case 'f':
            if (h.size != 2 && h.size != 4 && h.size != 8) return *why = "an array of " + h.descr + ", which is not read", false;
            break;
        case 'i':
        case 'u':
            if (h.size != 1 && h.size != 2 && h.size != 4 && h.size != 8) return *why = "an array of " + h.descr + ", which is not read", false;
            break;
        case 'b':
            if (h.size != 1) return *why = "an array of " + h.descr + ", which is not read", false;
            break;
        case 'c':
            if (h.size != 8 && h.size != 16) return *why = "an array of " + h.descr + ", which is not read", false;
            break;
        case 'U':
        case 'S':
            if (!h.size) return *why = "an array of " + h.descr + ", which is not read", false;
            break;
        default: return *why = "an array of " + h.descr + " (Python objects, dates or another type that is not read)", false;
    }
    h.data_at = at + hlen;
    const u64 n = h.count();
    if (whole && n && (b.size() - h.data_at) / h.size < n) return *why = "the .npy is cut short", false;
    *out = std::move(h);
    return true;
}

std::unique_ptr<NpyTable> NpyTable::open(std::shared_ptr<const std::string> bytes, std::string name, u64 page, std::string* why) {
    std::unique_ptr<NpyTable> t(new NpyTable());
    if (!npy_header(*bytes, &t->h_, why)) return nullptr;
    t->bytes_ = std::move(bytes);
    t->name_ = std::move(name);
    const std::vector<u64>& s = t->h_.shape;
    const size_t nd = s.size();
    t->strides_.assign(nd, 1);
    if (t->h_.fortran)
        for (size_t k = 1; k < nd; ++k) t->strides_[k] = t->strides_[k - 1] * s[k - 1];
    else
        for (size_t k = nd; k-- > 1;) t->strides_[k - 1] = t->strides_[k] * s[k];
    if (nd == 0) {
        t->rows_ = 1, t->ncols_ = 1;
        t->cols_.push_back({"value"});
    } else if (nd == 1) {
        t->rows_ = s[0], t->ncols_ = 1;
        t->cols_.push_back({"value"});
    } else {
        t->rows_ = s[nd - 2], t->ncols_ = s[nd - 1];
        if (t->ncols_ > 100000) return *why = "an array of " + std::to_string(t->ncols_) + " columns: too many to show as a table", nullptr;
        for (u64 c = 0; c < t->ncols_; ++c) t->cols_.push_back({std::to_string(c)});
        // (its leading axes' index, from the slice's place among them, last axis fastest)
        const u64 pages = t->pages();
        t->page_ = std::min(page, pages ? pages - 1 : 0);
        u64 rest = t->page_;
        for (size_t k = nd - 2; k-- > 0;) {
            t->base_ += (rest % s[k]) * t->strides_[k];
            rest /= s[k];
        }
    }
    const ColType type = t->h_.kind == 'f' ? ColType::kFloat : (t->h_.kind == 'i' || t->h_.kind == 'u') ? ColType::kInt : ColType::kText;
    for (TableColumn& c : t->cols_) {
        c.type = type;
        u32 w = static_cast<u32>(c.name.size());
        for (u64 r = 0; r < std::min<u64>(t->rows_, 200); ++r) w = std::max<u32>(w, static_cast<u32>(t->cell(r, static_cast<u32>(&c - t->cols_.data())).size()));
        c.width = std::clamp<u32>(w, 3, 32);
    }
    return t;
}

u64 NpyTable::pages() const {
    u64 n = 1;
    for (size_t k = 0; k + 2 < h_.shape.size(); ++k) n *= h_.shape[k];
    return n;
}

std::string NpyTable::page_name() const {
    if (h_.shape.size() <= 2) return {};
    std::vector<u64> idx(h_.shape.size() - 2);
    u64 rest = page_;
    for (size_t k = idx.size(); k-- > 0;) {
        idx[k] = rest % h_.shape[k];
        rest /= h_.shape[k];
    }
    std::string s = "[";
    for (const u64 i : idx) s += std::to_string(i) + ", ";
    return s + ":, :] of " + h_.shape_text();
}

std::string NpyTable::kind() const {
    const std::string p = page_name();
    return "npy " + h_.descr + " " + h_.shape_text() + (p.empty() ? "" : " " + p.substr(0, p.find(" of ")));
}

std::string NpyTable::value(u64 index) const {
    const char* p = bytes_->data() + h_.data_at + index * h_.size;
    const bool sw = h_.swap;
    switch (h_.kind) {
        case 'f':
            if (h_.size == 2) return number_text(half_value(read_as<u16>(p, sw)));
            if (h_.size == 4) return number_text(read_as<float>(p, sw));
            return number_text(read_as<double>(p, sw));
        case 'i':
            if (h_.size == 1) return std::to_string(static_cast<signed char>(*p));
            if (h_.size == 2) return std::to_string(read_as<std::int16_t>(p, sw));
            if (h_.size == 4) return std::to_string(read_as<i32>(p, sw));
            return std::to_string(read_as<i64>(p, sw));
        case 'u':
            if (h_.size == 1) return std::to_string(static_cast<u8>(*p));
            if (h_.size == 2) return std::to_string(read_as<u16>(p, sw));
            if (h_.size == 4) return std::to_string(read_as<u32>(p, sw));
            return std::to_string(read_as<u64>(p, sw));
        case 'b': return *p ? "True" : "False";
        case 'c': {
            const double re = h_.size == 8 ? read_as<float>(p, sw) : read_as<double>(p, sw);
            const double im = h_.size == 8 ? read_as<float>(p + 4, sw) : read_as<double>(p + 8, sw);
            return number_text(re) + (im < 0 || std::signbit(im) ? "-" : "+") + number_text(std::fabs(im)) + "j";
        }
        case 'S': {
            std::string s(p, h_.size);
            s.resize(std::strlen(s.c_str()));
            return s;
        }
        case 'U': {
            std::string s;
            for (u32 i = 0; i < h_.size / 4; ++i) {
                const u32 cp = read_as<u32>(p + 4 * i, sw);
                if (!cp) break;
                if (cp < 0x80) s += static_cast<char>(cp);
                else if (cp < 0x800) s += static_cast<char>(0xC0 | cp >> 6), s += static_cast<char>(0x80 | (cp & 0x3f));
                else if (cp < 0x10000) s += static_cast<char>(0xE0 | cp >> 12), s += static_cast<char>(0x80 | ((cp >> 6) & 0x3f)), s += static_cast<char>(0x80 | (cp & 0x3f));
                else s += static_cast<char>(0xF0 | cp >> 18), s += static_cast<char>(0x80 | ((cp >> 12) & 0x3f)), s += static_cast<char>(0x80 | ((cp >> 6) & 0x3f)), s += static_cast<char>(0x80 | (cp & 0x3f));
            }
            return s;
        }
        default: return {};
    }
}

std::string NpyTable::cell(u64 r, u32 c) const {
    if (r >= rows_ || c >= ncols_) return {};
    const size_t nd = h_.shape.size();
    if (nd == 0) return value(0);
    if (nd == 1) return value(r * strides_[0]);
    return value(base_ + r * strides_[nd - 2] + c * strides_[nd - 1]);
}

void NpyTable::row(u64 r, std::vector<std::string>& out) const {
    out.resize(ncols_);
    for (u32 c = 0; c < ncols_; ++c) out[c] = cell(r, c);
}

// ---------------------------------------------------------------- .npz

std::unique_ptr<TableSource> npz_listing(const std::string& bytes, std::string* why) {
    Archive a;
    if (!archive_read(bytes, "x.zip", &a, why)) return nullptr;
    auto t = std::make_unique<SqlTable>(std::vector<std::string>{"array", "type", "shape"}, "npz");
    for (const ArchiveEntry& e : a.entries) {
        if (e.dir || !e.path.ends_with(".npy")) continue;
        std::string body, w;
        NpyHeader h;
        std::string type = "?", shape = "?";
        if (archive_take(a, e, &body, &w) && npy_header(body, &h, &w)) type = h.descr, shape = h.shape_text();
        else type = w;
        t->add({e.path.substr(0, e.path.size() - 4), type, shape});
    }
    t->done();
    if (!t->rows()) return *why = "no arrays in it (.npy files in a zip)", nullptr;
    return t;
}

bool npz_member(const std::string& bytes, const std::string& name, std::string* out, std::string* why) {
    Archive a;
    if (!archive_read(bytes, "x.zip", &a, why)) return false;
    for (const ArchiveEntry& e : a.entries)
        if (!e.dir && e.path == name + ".npy") return archive_take(a, e, out, why);
    return *why = "no array " + name + " in it", false;
}

// ---------------------------------------------------------------- kinds

DataKind data_kind(std::string_view path) {
    const std::string e = lower_ext(path);
    if (e == "npy") return DataKind::kNpy;
    if (e == "npz") return DataKind::kNpz;
    if (e == "parquet" || e == "feather" || e == "arrow" || e == "ipc") return DataKind::kColumnar;
    if (e == "xlsx" || e == "xlsm") return DataKind::kSheet;
    if (e == "h5" || e == "hdf5" || e == "he5" || e == "nc4") return DataKind::kHdf5;
    return DataKind::kNone;
}

bool is_data_table_path(std::string_view path) {
    const DataKind k = data_kind(path);
    return k != DataKind::kNone && k != DataKind::kNpy;
}

// ---------------------------------------------------------------- engines

bool engine_capture(const std::string& host, std::vector<std::string> argv, const std::string& input, u32 timeout_ms, std::stop_token stop, std::string* out, std::string* err,
                    int* code, std::string* why) {
    EngineSpec es;
    es.host = host;
    es.argv = std::move(argv);
    es.input = input;
    es.timeout_ms = timeout_ms;
    std::mutex mu;
    EngineExit ex;
    auto e = Engine::run(
        std::move(es),
        [&](std::string_view line, Engine::Stream st) {
            std::lock_guard l(mu);
            std::string* to = st == Engine::kErr ? err : out;
            if (to) to->append(line).push_back('\n');
        },
        [&](const EngineExit& x) {
            std::lock_guard l(mu);
            ex = x;
        });
    while (!e->wait(50))
        if (stop.stop_requested()) e->cancel();
    std::lock_guard l(mu);
    if (code) *code = ex.code;
    if (ex.cancelled) return *why = {}, false;
    if (!ex.started) return *why = ex.error.empty() ? "it could not be started" : ex.error, false;
    if (ex.timed_out) return *why = "it took too long", false;
    return true;
}

const char* data_helper_py() {
    return R"PY(import sys, csv, json
op, path = sys.argv[1], sys.argv[2]
w = csv.writer(sys.stdout, lineterminator="\n")
def text(v):
    if v is None: return ""
    if isinstance(v, bytes):
        try: return v.decode("utf-8")
        except Exception: return v.hex()
    if isinstance(v, float) and v != v: return "nan"
    return str(v)
def missing(what):
    print("blit-missing " + what, file=sys.stderr); sys.exit(3)
if op == "columnar":
    most = int(sys.argv[3]); t = None
    try:
        import pyarrow as pa
        if path.lower().endswith(".parquet"):
            import pyarrow.parquet as pq
            f = pq.ParquetFile(path); total = f.metadata.num_rows
            t = f.read_row_groups(list(range(f.num_row_groups))) if total <= most else None
            if t is None:
                bs = []; n = 0
                for b in f.iter_batches(batch_size=65536):
                    bs.append(b); n += b.num_rows
                    if n >= most: break
                t = pa.Table.from_batches(bs).slice(0, most)
        else:
            import pyarrow.feather as pf
            t = pf.read_table(path); total = t.num_rows; t = t.slice(0, most)
        print("blit-total %d" % total)
        w.writerow(t.column_names)
        cols = [c.to_pylist() for c in t.columns]
        for r in range(t.num_rows): w.writerow([text(c[r]) for c in cols])
        sys.exit(0)
    except ImportError: pass
    try:
        import polars as pl
        df = pl.read_parquet(path) if path.lower().endswith(".parquet") else pl.read_ipc(path)
        print("blit-total %d" % df.height); df = df.head(most)
        w.writerow(df.columns)
        for row in df.iter_rows(): w.writerow([text(v) for v in row])
        sys.exit(0)
    except ImportError: pass
    try:
        import pandas as pd
        df = pd.read_parquet(path) if path.lower().endswith(".parquet") else pd.read_feather(path)
        print("blit-total %d" % len(df)); df = df.head(most)
        w.writerow([str(c) for c in df.columns])
        for row in df.itertuples(index=False): w.writerow([text(v) for v in row])
        sys.exit(0)
    except ImportError: missing("pyarrow")
elif op == "sheets":
    try: import openpyxl
    except ImportError: missing("openpyxl")
    wb = openpyxl.load_workbook(path, read_only=True, data_only=True)
    print("blit-listing"); w.writerow(["sheet", "rows", "columns"])
    for ws in wb.worksheets: w.writerow([ws.title, ws.max_row or 0, ws.max_column or 0])
elif op == "sheet":
    try: import openpyxl
    except ImportError: missing("openpyxl")
    most = int(sys.argv[4])
    wb = openpyxl.load_workbook(path, read_only=True, data_only=True)
    ws = wb[sys.argv[3]]
    print("blit-total %d" % max(0, (ws.max_row or 1) - 1))
    for i, row in enumerate(ws.iter_rows(values_only=True)):
        if i > most: break
        w.writerow([text(v) for v in row])
elif op in ("h5list", "h5read", "h5npy"):
    try:
        import h5py, numpy as np
    except ImportError: missing("h5py")
    f = h5py.File(path, "r")
    def attrs(o):
        out = []
        for k, v in o.attrs.items():
            if isinstance(v, np.ndarray) and v.size > 8: v = "%s %s" % (v.dtype, v.shape)
            out.append("%s=%s" % (k, text(v.tolist() if hasattr(v, "tolist") else v)))
        return "; ".join(out)
    # A MAT-file of MATLAB 7.3 is HDF5 with MATLAB's ways: its arrays kept
    # column by column (HDF5's shape is MATLAB's size reversed: shown as
    # MATLAB has them), its class in an attribute, a cell's items and a
    # string's text behind references in #refs#, and its newer objects
    # (string, table, datetime, categorical) in #subsystem#, which is not read.
    try:
        with open(path, "rb") as h: mat = h.read(19) == b"MATLAB 7.3 MAT-file"
    except Exception: mat = False
    def mclass(o):
        c = o.attrs.get("MATLAB_class")
        if c is None: return ""
        return c.decode() if isinstance(c, bytes) else str(c)
    def msize(shape): return "x".join(str(s) for s in reversed(shape)) if len(shape) else "1x1"
    def mobject(o):
        if not isinstance(o, h5py.Dataset) or "MATLAB_object_decode" not in o.attrs: return None
        size = ""
        try:
            d = np.asarray(o[()]).ravel()
            if d.size >= 4 and int(d[0]) == 0xDD000000 and 2 <= int(d[1]) <= 8 and d.size >= 2 + int(d[1]):
                size = "x".join(str(int(x)) for x in d[2:2 + int(d[1])])
        except Exception: pass
        return (mclass(o) or "object"), size
    def mempty(o): return isinstance(o, h5py.Dataset) and bool(o.attrs.get("MATLAB_empty", 0))
    def mchars(a):
        try: return "".join(chr(int(c)) for c in np.asarray(a).ravel(order="F"))
        except Exception: return text(a)
    def mvalue(v, c):
        # One element as MATLAB would write it: a cell's item from where its reference points.
        if isinstance(v, h5py.Reference):
            if not v: return ""
            o = f[v]
            k = mclass(o)
            ob = mobject(o)
            if ob is not None: return "MATLAB object: " + ob[0] + (" " + ob[1] if ob[1] else "")
            if isinstance(o, h5py.Group): return "<" + (k or "group") + ">"
            if mempty(o): return "[]" if k != "char" else "''"
            if k == "char": return mchars(np.transpose(o[()]))
            if o.size == 1: return mvalue(np.asarray(o[()]).ravel()[0], k)
            return "<" + msize(o.shape) + " " + (k or str(o.dtype)) + ">"
        if c == "logical": return "true" if v else "false"
        if isinstance(v, np.void) and v.dtype.names and len(v.dtype.names) == 2:
            re_, im = v[v.dtype.names[0]], v[v.dtype.names[1]]
            return "%s%s%si" % (text(re_.item()), "-" if im < 0 else "+", text(abs(im).item()))
        return text(v.item() if hasattr(v, "item") else v)
    if op == "h5list" and mat:
        print("blit-listing"); w.writerow(["name", "kind", "shape", "type", "attributes"])
        def each(name, o):
            if name.split("/")[0] in ("#refs#", "#subsystem#"): return
            c = mclass(o)
            if isinstance(o, h5py.Group):
                w.writerow(["/" + name, "group", "", c or "group", attrs(o)]); return
            ob = mobject(o)
            if ob is not None:
                w.writerow(["/" + name, "MATLAB object: " + ob[0], ob[1], ob[0], "its values are in the file's MATLAB-only part, which is not read"]); return
            size = msize(o.shape)
            if mempty(o):
                try: size = "x".join(str(int(x)) for x in np.asarray(o[()]).ravel())
                except Exception: size = "0x0"
            w.writerow(["/" + name, "dataset", size, c or str(o.dtype), attrs(o)])
        f.visititems(each)
        sys.exit(0)
    if op == "h5list":
        print("blit-listing"); w.writerow(["name", "kind", "shape", "type", "attributes"])
        w.writerow(["/", "group", "", "", attrs(f)])
        def each(name, o):
            if isinstance(o, h5py.Dataset): w.writerow(["/" + name, "dataset", "(" + ", ".join(str(s) for s in o.shape) + ("," if len(o.shape) == 1 else "") + ")", str(o.dtype), attrs(o)])
            else: w.writerow(["/" + name, "group", "", "", attrs(o)])
        f.visititems(each)
        sys.exit(0)
    ds = f[sys.argv[3]]
    if not isinstance(ds, h5py.Dataset):
        print("blit-why a group: its datasets are listed under it", file=sys.stderr); sys.exit(4)
    ob = mobject(ds) if mat else None
    if op == "h5npy":
        if ob is not None:
            print("blit-why a MATLAB object (%s): its values are in the file's MATLAB-only part, which is not read" % ob[0], file=sys.stderr); sys.exit(4)
        if ds.size * ds.dtype.itemsize > (512 << 20):
            print("blit-why larger than 512 MB", file=sys.stderr); sys.exit(4)
        np.save(sys.argv[4], np.transpose(ds[()]) if mat else ds[()]); sys.exit(0)
    page, most = int(sys.argv[4]), int(sys.argv[5])
    if mat:
        c = mclass(ds)
        if ob is not None:
            print("blit-pages 1"); print("blit-total 1")
            w.writerow(["MATLAB object", "size", "what is read"])
            w.writerow([ob[0], ob[1], "its class and size: its values are in the file's MATLAB-only part (#subsystem#), which is not read. In MATLAB, convert it (string to cellstr, table to struct, datetime to datenum, categorical to cellstr) and save it again to read it here"])
            sys.exit(0)
        if mempty(ds):
            print("blit-pages 1"); print("blit-total 0"); w.writerow(["value"]); sys.exit(0)
        shape = ds.shape; nd = len(shape)
        if nd < 2:
            print("blit-pages 1"); print("blit-total 1"); w.writerow(["value"]); w.writerow([mvalue(np.asarray(ds[()]).ravel()[0], c)]); sys.exit(0)
        # (MATLAB's rows are HDF5's last dimension, its columns the one before; its pages the ones before that.)
        pages = 1
        for s_ in shape[:-2]: pages *= s_
        page = min(page, max(pages - 1, 0))
        print("blit-pages %d" % pages)
        idx = []
        rest = page
        for s_ in reversed(shape[:-2]):
            idx.insert(0, rest % s_); rest //= s_
        rows, cols = shape[-1], shape[-2]
        if c == "char":  # (a row of text each)
            print("blit-total %d" % rows); w.writerow(["Text"])
            for r in np.transpose(ds[tuple(idx) + (slice(None), slice(0, most))]): w.writerow([mchars(r)])
            sys.exit(0)
        if nd == 2 and rows == 1 and cols > 1:  # (a row vector as a column: one row per element is easier to read)
            print("blit-total %d" % cols); w.writerow(["Value"])
            for v in ds[0:most, 0]: w.writerow([mvalue(v, c)])
            sys.exit(0)
        print("blit-total %d" % rows)
        shown = min(cols, 4096)
        w.writerow([str(k + 1) for k in range(shown)])
        for r in np.transpose(ds[tuple(idx) + (slice(0, shown), slice(0, most))]): w.writerow([mvalue(v, c) for v in r])
        sys.exit(0)
    shape = ds.shape; nd = len(shape)
    pages = 1
    for s in shape[:-2]: pages *= s
    page = min(page, max(pages - 1, 0))
    print("blit-pages %d" % pages)
    if nd == 0:
        print("blit-total 1"); w.writerow(["value"]); w.writerow([text(ds[()])]); sys.exit(0)
    idx = []
    rest = page
    for s in reversed(shape[:-2]):
        idx.insert(0, rest % s); rest //= s
    rows = shape[-2] if nd >= 2 else shape[0]
    print("blit-total %d" % rows)
    part = ds[tuple(idx) + (slice(0, most),)] if nd >= 2 else ds[0:most]
    if ds.dtype.names:
        w.writerow(list(ds.dtype.names))
        for r in part: w.writerow([text(r[n].tolist() if hasattr(r[n], "tolist") else r[n]) for n in ds.dtype.names])
    elif nd == 1:
        w.writerow(["value"])
        for v in part.tolist(): w.writerow([text(v)])
    else:
        w.writerow([str(c) for c in range(shape[-1])])
        for r in part.tolist(): w.writerow([text(v) for v in r])
)PY";
}

namespace {

// What the helper said: its leading "blit-" lines taken off.
struct Said {
    u64 total = 0, pages = 1;
    bool listing = false;
    std::string csv;
};

Said said(std::string out) {
    Said s;
    size_t at = 0;
    while (out.compare(at, 5, "blit-") == 0) {
        const size_t nl = out.find('\n', at);
        const std::string l = out.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        if (l.starts_with("blit-total ")) s.total = std::strtoull(l.c_str() + 11, nullptr, 10);
        else if (l.starts_with("blit-pages ")) s.pages = std::strtoull(l.c_str() + 11, nullptr, 10);
        else if (l == "blit-listing") s.listing = true;
        if (nl == std::string::npos) return s;
        at = nl + 1;
    }
    s.csv = out.substr(at);
    return s;
}

// Why the helper failed: the module it found missing (noted as a program
// that is not there), or its own words, or its last line.
std::string helper_why(const std::string& err, const std::string& host, const std::string& what) {
    for (size_t at = 0; at < err.size();) {
        size_t nl = err.find('\n', at);
        if (nl == std::string::npos) nl = err.size();
        const std::string l = err.substr(at, nl - at);
        if (l.starts_with("blit-missing ")) return what + " are read through Python's " + l.substr(13) + ", and " + not_installed(l.substr(13), host);
        if (l.starts_with("blit-why ")) return l.substr(9);
        at = nl + 1;
    }
    std::string last;
    for (size_t at = 0; at < err.size();) {
        size_t nl = err.find('\n', at);
        if (nl == std::string::npos) nl = err.size();
        if (nl > at) last = err.substr(at, nl - at);
        at = nl + 1;
    }
    return last.empty() ? "it could not be read" : last;
}

bool table_from_csv(Said s, std::string_view name, u64 most, std::stop_token stop, EngineRead* out, std::string* why) {
    std::string w;
    auto csv = CsvSource::from_bytes(std::move(s.csv), std::string(name) + ".csv", stop, {}, &w);
    if (!csv) return *why = w, false;
    out->listing = s.listing;
    out->total = s.total ? s.total : csv->rows();
    (void)most;
    out->src = std::move(csv);
    return true;
}

bool python_run(const std::string& host, const std::string& python, std::vector<std::string> args, std::stop_token stop, std::string* out, std::string* why, const std::string& what) {
    std::vector<std::string> argv = {python, "-I", "-c", data_helper_py()};
    for (std::string& a : args) argv.push_back(std::move(a));
    std::string err;
    int code = 0;
    if (!engine_capture(host, std::move(argv), {}, 300'000, stop, out, &err, &code, why)) {
        if (!stop.stop_requested() && why->find("No such file") != std::string::npos) *why = not_installed(python, host);
        return false;
    }
    if (code == 127 || (code != 0 && err.find("not found") != std::string::npos && out->empty() && err.find("blit-") == std::string::npos)) return *why = not_installed(python, host), false;
    if (code != 0) return *why = helper_why(err, host, what), false;
    return true;
}

}  // namespace

bool engine_read(DataKind kind, const std::string& host, const std::string& there, const std::string& python, u64 most, std::stop_token stop, EngineRead* out, std::string* why) {
    const std::string name = there.substr(there.find_last_of('/') + 1);
    std::string o;
    if (kind == DataKind::kColumnar) {
        // DuckDB's command line where it is there (Parquet: its own reader), then Python's.
        const bool parquet = lower_ext(there) == "parquet";
        if (parquet && !Engine::which(host, "duckdb").empty()) {
            const std::string from = "read_parquet(" + sql_text(there) + ")";
            std::string err;
            int code = 0;
            if (!engine_capture(host, {"duckdb", "-csv", "-c", "SELECT count(*) AS blit_total FROM " + from + "; SELECT * FROM " + from + " LIMIT " + std::to_string(most)}, {}, 300'000, stop,
                                &o, &err, &code, why))
                return false;
            if (code != 0) return *why = "duckdb: " + err.substr(0, err.find('\n')), false;
            // (two answers: the count's, then the rows')
            Said s;
            if (o.starts_with("blit_total\n")) {
                const size_t a = o.find('\n') + 1, b = o.find('\n', a);
                s.total = std::strtoull(o.c_str() + a, nullptr, 10);
                s.csv = b == std::string::npos ? std::string() : o.substr(b + 1);
            } else {
                s.csv = std::move(o);
            }
            out->engine = "duckdb";
            return table_from_csv(std::move(s), name, most, stop, out, why);
        }
        if (!python_run(host, python, {"columnar", there, std::to_string(most)}, stop, &o, why, parquet ? "Parquet files without duckdb" : "Feather and Arrow files")) {
            if (parquet && why->find("pyarrow") != std::string::npos) *why = "Parquet files are read through duckdb, or Python's pyarrow, polars or pandas: none is installed for " + python + " on " + machine_name(host);
            return false;
        }
        out->engine = "python";
        return table_from_csv(said(std::move(o)), name, most, stop, out, why);
    }
    if (kind == DataKind::kSheet) {
        if (!python_run(host, python, {"sheets", there}, stop, &o, why, "Spreadsheets")) {
            // (DuckDB's excel extension, if it is already installed: never fetched)
            if (why->find("openpyxl") == std::string::npos || Engine::which(host, "duckdb").empty()) return false;
            std::string err;
            int code = 0;
            o.clear();
            const std::string from = "read_xlsx(" + sql_text(there) + ")";
            if (!engine_capture(host, {"duckdb", "-csv", "-c", "SET autoinstall_known_extensions=false; LOAD excel; SELECT * FROM " + from + " LIMIT " + std::to_string(most)}, {}, 300'000,
                                stop, &o, &err, &code, why))
                return false;
            if (code != 0) return *why = "Spreadsheets are read through Python's openpyxl, or DuckDB's excel extension: neither is installed on " + machine_name(host), false;
            out->engine = "duckdb";
            Said s;
            s.csv = std::move(o);
            return table_from_csv(std::move(s), name, most, stop, out, why);
        }
        out->engine = "python";
        return table_from_csv(said(std::move(o)), name, most, stop, out, why);
    }
    if (kind == DataKind::kHdf5) {
        if (!python_run(host, python, {"h5list", there}, stop, &o, why, "HDF5 files")) return false;
        out->engine = "python";
        return table_from_csv(said(std::move(o)), name, most, stop, out, why);
    }
    return *why = "not a file read through an engine", false;
}

bool engine_member(DataKind kind, const std::string& host, const std::string& there, const std::string& python, const std::string& member, u64 page, u64 most, std::stop_token stop,
                   EngineRead* out, u64* pages, std::string* why) {
    std::string o;
    *pages = 1;
    if (kind == DataKind::kSheet) {
        if (!python_run(host, python, {"sheet", there, member, std::to_string(most)}, stop, &o, why, "Spreadsheets")) return false;
    } else if (kind == DataKind::kHdf5) {
        if (!python_run(host, python, {"h5read", there, member, std::to_string(page), std::to_string(most)}, stop, &o, why, "HDF5 files")) return false;
    } else {
        return *why = "it has no parts", false;
    }
    Said s = said(std::move(o));
    *pages = std::max<u64>(1, s.pages);
    out->engine = "python";
    return table_from_csv(std::move(s), member, most, stop, out, why);
}

bool engine_member_npy(const std::string& host, const std::string& there, const std::string& python, const std::string& member, const std::string& out_there, std::stop_token stop,
                       std::string* why) {
    std::string o;
    return python_run(host, python, {"h5npy", there, member, out_there}, stop, &o, why, "HDF5 files");
}

}  // namespace blit
